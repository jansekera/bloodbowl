<?php

declare(strict_types=1);

namespace App\Tests\Engine;

use App\DTO\GameEvent;
use App\DTO\GameState;
use App\Engine\BallResolver;
use App\Engine\FixedDiceRoller;
use App\Engine\InjuryResolver;
use App\Engine\KickoffResolver;
use App\Engine\ScatterCalculator;
use App\Engine\TacklezoneCalculator;
use App\Enum\SkillName;
use App\Enum\TeamSide;
use App\Enum\Weather;
use App\ValueObject\Position;
use PHPUnit\Framework\TestCase;

/**
 * P357 (10. 12. 2026, převod C++ Ž5/Ž6/P91 z 2. 10.): výkopová tabulka zná místo dopadu míče. Přijímají domácí
 * (polovina x 0-12). Kostky tabulky: 1+4 = High Kick, 4+5 = Quick Snap, 3+4 = Changing Weather (+ 2D6 počasí).
 */
final class VykopTabulkaTest extends TestCase
{
    /** @param list<int> $kostky */
    private function vykop(array $kostky): KickoffResolver
    {
        $dice = new FixedDiceRoller($kostky);
        $scatter = new ScatterCalculator();
        $tz = new TacklezoneCalculator();

        return new KickoffResolver($dice, $scatter, new BallResolver($dice, $tz, $scatter), new InjuryResolver(), $tz);
    }

    /** @return array{int, int} */
    private static function pole(GameState $s, int $id): array
    {
        $p = $s->requirePlayer($id)->requirePosition();

        return [$p->getX(), $p->getY()];
    }

    // --- High Kick, ř. 1300-1306 ---

    /** Na místo dopadu jde nejlepší chytač mimo zóny soupeře (Catch před bližším), ne nejbližší (AI, jako C++). */
    public function testHighKickPresuneChytaceNaMistoDopadu(): void
    {
        $s = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 7, 7, id: 1)
            ->addPlayer(TeamSide::HOME, 3, 3, skills: [SkillName::Catch], id: 2)
            ->addPlayer(TeamSide::AWAY, 20, 7, id: 3)
            ->build();

        $po = $this->vykop([1, 4])->resolveKickoffTable($s, TeamSide::HOME, new Position(8, 7))['state'];

        self::assertSame([8, 7], self::pole($po, 2));
        self::assertSame([7, 7], self::pole($po, 1));
    }

    /** „who is not in an opposing player's tackle zone“; No Hands nechytá — ani ten nejde. */
    public function testHighKickNeHracVZoneANoHands(): void
    {
        $s = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 7, 7, skills: [SkillName::Catch], id: 1)
            ->addPlayer(TeamSide::AWAY, 8, 8, id: 3)
            ->addPlayer(TeamSide::HOME, 4, 4, skills: [SkillName::NoHands], id: 2)
            ->addPlayer(TeamSide::HOME, 2, 2, id: 4)
            ->build();

        $po = $this->vykop([1, 4])->resolveKickoffTable($s, TeamSide::HOME, new Position(9, 7))['state'];

        self::assertSame([9, 7], self::pole($po, 4), 'jediný způsobilý');
        self::assertSame([7, 7], self::pole($po, 1), 'v zóně soupeře zůstává');
        self::assertSame([4, 4], self::pole($po, 2), 'No Hands zůstává');
    }

    /** „as long as the square is unoccupied“; míč mířící do kopající poloviny = touchback, pod něj se nejde. */
    public function testHighKickJenNaVolnePoleVPrijimajiciPolovine(): void
    {
        $s = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 3, 3, id: 1)
            ->addPronePlayer(TeamSide::HOME, 8, 7, id: 2)   // ležící: pole obsazené, sám nejde
            ->addPlayer(TeamSide::AWAY, 20, 7, id: 3)
            ->build();

        $obsazeno = $this->vykop([1, 4])->resolveKickoffTable($s, TeamSide::HOME, new Position(8, 7))['state'];
        self::assertSame([3, 3], self::pole($obsazeno, 1));

        $zaLajnou = $this->vykop([1, 4])->resolveKickoffTable($s, TeamSide::HOME, new Position(14, 7))['state'];
        self::assertSame([3, 3], self::pole($zaLajnou, 1));
    }

    /** Celý výkop: hráč přesunutý pod míč ho chytá (ř. 1300-1302 „perfect position to catch it“). */
    public function testHighKickVeVykopuHracChyta(): void
    {
        $s = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 3, 3, id: 1)
            ->addPlayer(TeamSide::AWAY, 20, 7, id: 3)
            ->build();

        // cíl (6,7), D8 3 = východ, D6 2 ⇒ dopad (8,7) · tabulka 1+4 High Kick · chycení 6
        $r = $this->vykop([3, 2, 1, 4, 6])->resolveKickoff($s, new Position(6, 7));

        self::assertSame([8, 7], self::pole($r['state'], 1));
        self::assertSame(1, $r['state']->getBall()->getCarrierId());
    }

    // --- Quick Snap, ř. 1327-1333 ---

    /** Hráči mimo lajnu krok k místu dopadu, lajna (x 12) drží; hosté se nehýbou. */
    public function testQuickSnapKrokKMistuDopaduLajnaDrzi(): void
    {
        $s = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 4, 7, id: 1)
            ->addPlayer(TeamSide::HOME, 12, 7, id: 2)
            ->addPlayer(TeamSide::AWAY, 20, 7, id: 3)
            ->build();

        $po = $this->vykop([4, 5])->resolveKickoffTable($s, TeamSide::HOME, new Position(8, 9))['state'];

        self::assertSame(1, $po->requirePlayer(1)->requirePosition()->distanceTo(new Position(4, 7)), 'jeden krok (volný pohyb o pole)');
        self::assertSame(3, $po->requirePlayer(1)->requirePosition()->distanceTo(new Position(8, 9)), 'blíž k místu dopadu (dřív 4)');
        self::assertSame([12, 7], self::pole($po, 2), 'lajna drží');
        self::assertSame([20, 7], self::pole($po, 3));
    }

    // --- Changing Weather: poryv při „Nice“, ř. 1318-1320 ---

    public function testNiceRozptyliMicOJednoPole(): void
    {
        $s = (new GameStateBuilder())->withWeather(Weather::POURING_RAIN)->addPlayer(TeamSide::HOME, 3, 3, id: 1)->build();

        // tabulka 3+4 Changing Weather · počasí 3+3 = Nice · poryv D8 5 (jih)
        $r = $this->vykop([3, 4, 3, 3, 5])->resolveKickoffTable($s, TeamSide::HOME, new Position(8, 7));

        self::assertEquals(new Position(8, 8), $r['landing']);
        self::assertNotSame([], array_filter($r['events'], static fn(GameEvent $e): bool => str_contains($e->getDescription(), 'A gentle gust moves the ball from (8,7) to (8,8)')));
    }

    /** Jiné počasí poryv nemá; míč mířící mimo přijímající polovinu (touchback) také ne — kostka se nehází. */
    public function testPoryvJenPriNiceAJenVPrijimajiciPolovine(): void
    {
        $s = (new GameStateBuilder())->addPlayer(TeamSide::HOME, 3, 3, id: 1)->build();

        $blizzard = $this->vykop([3, 4, 6, 6])->resolveKickoffTable($s, TeamSide::HOME, new Position(8, 7));
        self::assertEquals(new Position(8, 7), $blizzard['landing']);

        $zaLajnou = $this->vykop([3, 4, 3, 3])->resolveKickoffTable($s, TeamSide::HOME, new Position(14, 7));
        self::assertEquals(new Position(14, 7), $zaLajnou['landing']);
    }
}
