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
use App\Enum\PlayerState;
use App\Enum\SkillName;
use App\Enum\TeamSide;
use App\ValueObject\Position;
use PHPUnit\Framework\Attributes\DataProvider;
use PHPUnit\Framework\TestCase;

/**
 * P339 (mutační testy KickoffResolver K3, 12. 12. 2026): výkopové události — soutěž o přehoz (Cheering Fans ř. 1309-1314,
 * Brilliant Coaching ř. 1321-1326), Quick Snap (ř. 1327-1333), Throw a Rock (ř. 1342-1350) a rovnoměrný los oběti.
 * Přijímají domácí. D3 z D6: 1-2 = 1, 3-4 = 2, 5-6 = 3.
 */
final class VykopUdalostiTest extends TestCase
{
    /** @param list<int> $kostky */
    private function vykop(array $kostky): KickoffResolver
    {
        $dice = new FixedDiceRoller($kostky);
        $scatter = new ScatterCalculator();
        $tz = new TacklezoneCalculator();

        return new KickoffResolver($dice, $scatter, new BallResolver($dice, $tz, $scatter), new InjuryResolver(), $tz);
    }

    /**
     * @param list<GameEvent> $events
     * @return list<string>
     */
    private static function popisy(array $events): array
    {
        return array_map(static fn(GameEvent $e): string => $e->getDescription(), $events);
    }

    // --- soutěž o přehoz ---

    /** @return array<string, array{list<int>, bool, string, int, int}> kostky, vyhozený trenér domácích, text, +přehoz domácí, +hosté */
    public static function soutez(): array
    {
        return [
            'Cheering: domácí vyšší' => [[3, 3, 6, 4], false, 'Home team gets +1 reroll (3 vs 2)', 1, 0],
            'Cheering: hosté vyšší' => [[3, 3, 1, 5], false, 'Away team gets +1 reroll (1 vs 3)', 0, 1],
            'Cheering: shoda' => [[3, 3, 3, 4], false, 'Tie (2 vs 2) — both teams get +1 reroll', 1, 1],
            'Brilliant Coaching: vyhozený trenér −1 (ř. 1097-1099)' => [[4, 4, 3, 4], true, 'Away team gets +1 reroll (1 vs 2)', 0, 1],
        ];
    }

    /** @param list<int> $kostky */
    #[DataProvider('soutez')]
    public function testSoutezOPrehozAJejiZaznam(array $kostky, bool $vyhozeny, string $text, int $domaci, int $hoste): void
    {
        $s = (new GameStateBuilder())->build();
        if ($vyhozeny === true) {
            $s = $s->withHomeTeam($s->getHomeTeam()->withHeadCoachEjected());
        }
        $pred = [$s->getHomeTeam()->getRerolls(), $s->getAwayTeam()->getRerolls()];

        $r = $this->vykop($kostky)->resolveKickoffTable($s, TeamSide::HOME, new Position(6, 7));

        self::assertSame([$pred[0] + $domaci, $pred[1] + $hoste], [$r['state']->getHomeTeam()->getRerolls(), $r['state']->getAwayTeam()->getRerolls()]);
        self::assertNotSame([], array_filter(self::popisy($r['events']), static fn(string $p): bool => str_contains($p, $text)), $text);
    }

    // --- Quick Snap (4+5 = 9) ---

    /**
     * Bližší napřed: hráč 2 (8,7) uhne k míči (10,7) a uvolní své pole — vzdálenější hráč 1 (7,7), jehož ostatní bližší
     * pole jsou obsazená (ležící spoluhráči), na něj pak dojde. Kdo nemá kam blíž, stojí (ani do strany, ani na obsazené).
     */
    public function testQuickSnapBlizsiUvolniPoleAKdoNemaKamStoji(): void
    {
        $s = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 7, 7, id: 1)   // vzdálenější je v soupisce první — o pořadí rozhoduje řazení
            ->addPlayer(TeamSide::HOME, 8, 7, id: 2)
            ->addPronePlayer(TeamSide::HOME, 8, 6, id: 3)
            ->addPronePlayer(TeamSide::HOME, 8, 8, id: 4)
            ->addPlayer(TeamSide::HOME, 3, 12, id: 5)
            ->addPronePlayer(TeamSide::HOME, 4, 11, id: 6)
            ->addPronePlayer(TeamSide::HOME, 4, 12, id: 7)
            ->addPronePlayer(TeamSide::HOME, 4, 13, id: 8)
            ->addPlayer(TeamSide::AWAY, 20, 7, id: 9)
            ->build();

        $r = $this->vykop([4, 5])->resolveKickoffTable($s, TeamSide::HOME, new Position(10, 7));
        $po = $r['state'];

        self::assertSame(1, $po->requirePlayer(2)->requirePosition()->distanceTo(new Position(10, 7)));
        self::assertEquals(new Position(8, 7), $po->requirePlayer(1)->requirePosition(), 'vzdálenější na uvolněné pole');
        self::assertEquals(new Position(3, 12), $po->requirePlayer(5)->requirePosition(), 'bližší pole obsazená ⇒ stojí');
        self::assertNotSame([], array_filter(self::popisy($r['events']), static fn(string $p): bool => str_contains($p, 'moves 2 players')));
    }

    /** Přijímají hosté: jejich lajna je x 13 — ta drží. */
    public function testQuickSnapLajnaHostuDrzi(): void
    {
        $s = (new GameStateBuilder())
            ->addPlayer(TeamSide::AWAY, 13, 7, id: 1)
            ->addPlayer(TeamSide::AWAY, 18, 7, id: 2)
            ->addPlayer(TeamSide::HOME, 3, 7, id: 3)
            ->build();

        $po = $this->vykop([4, 5])->resolveKickoffTable($s, TeamSide::AWAY, new Position(16, 7))['state'];

        self::assertEquals(new Position(13, 7), $po->requirePlayer(1)->requirePosition());
        self::assertSame(1, $po->requirePlayer(2)->requirePosition()->distanceTo(new Position(16, 7)), 'hráč mimo lajnu krok k míči');
    }

    // --- Throw a Rock (5+6 = 11) ---

    /**
     * D6 + FAME (Fan Favourite +1, ř. 8107-8112): domácí 3 + 1 = 4, hosté 4 ⇒ shoda ⇒ kámen na oba (ř. 1347-1348).
     * Oběť losem dvěma D6 (1,1 ⇒ první hráč), zranění 2D6 (1,1 ⇒ omráčen).
     */
    public function testThrowARockSFameShodaZasahneOba(): void
    {
        $s = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 7, skills: [SkillName::FanFavourite], id: 1)
            ->addPlayer(TeamSide::AWAY, 18, 7, id: 2)
            ->build();

        $r = $this->vykop([5, 6, 3, 4, 1, 1, 1, 1, 1, 1, 1, 1])->resolveKickoffTable($s, TeamSide::HOME, new Position(6, 7));

        self::assertSame(PlayerState::STUNNED, $r['state']->requirePlayer(1)->getState());
        self::assertSame(PlayerState::STUNNED, $r['state']->requirePlayer(2)->getState());
        self::assertStringContainsString('Player 1 and Player 2 hit by a rock from the crowd', $r['events'][0]->getDescription());
    }

    /** Zrcadlově: FAME hostů (Fan Favourite) se k jejich hodu přičítá — domácí 4, hosté 3 + 1 ⇒ shoda ⇒ oba. */
    public function testThrowARockFameHostu(): void
    {
        $s = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 7, id: 1)
            ->addPlayer(TeamSide::AWAY, 18, 7, skills: [SkillName::FanFavourite], id: 2)
            ->build();

        $r = $this->vykop([5, 6, 4, 3, 1, 1, 1, 1, 1, 1, 1, 1])->resolveKickoffTable($s, TeamSide::HOME, new Position(6, 7));

        self::assertSame(PlayerState::STUNNED, $r['state']->requirePlayer(1)->getState());
        self::assertSame(PlayerState::STUNNED, $r['state']->requirePlayer(2)->getState());
    }

    /** Pitch Invasion (6+6, ř. 1351-1355): záznam uvádí počet omráčených — D6 6, 6, 1 (1 nikdy) ⇒ 2. */
    public function testPitchInvasionPocetVZaznamu(): void
    {
        $s = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 7, id: 1)
            ->addPlayer(TeamSide::HOME, 5, 9, id: 2)
            ->addPlayer(TeamSide::AWAY, 18, 7, id: 3)
            ->build();

        $r = $this->vykop([6, 6, 6, 6, 1])->resolveKickoffTable($s, TeamSide::HOME, new Position(6, 7));

        self::assertSame('Kickoff: Pitch Invasion! (rolled 12) - 2 player(s) stunned by pitch invasion', $r['events'][0]->getDescription());
    }

    /**
     * Los oběti je rovnoměrný: dvě D6 = číslo 0-35, nad nejvyšší násobek počtu hráčů se hází znovu. 11 hráčů ⇒ hranice 33:
     * (6,4) = 33 se zahodí, (1,2) = 1 ⇒ druhý hráč. 6 hráčů ⇒ hranice 36: (6,1) = 30 platí ⇒ 30 mod 6 = první hráč.
     *
     * @return array<string, array{int, list<int>, int}> hráčů hostí, kostky losu, kdo zasažen (pořadí 0…)
     */
    public static function los(): array
    {
        return ['11 hráčů, 33 znovu' => [11, [6, 4, 1, 2], 1], '6 hráčů, 30 platí' => [6, [6, 1], 0]];
    }

    /** @param list<int> $los */
    #[DataProvider('los')]
    public function testLosObetiJeRovnomerny(int $hracu, array $los, int $kdo): void
    {
        $b = (new GameStateBuilder())->addPlayer(TeamSide::HOME, 5, 7, id: 1);
        for ($i = 0; $i < $hracu; $i++) {
            $b = $b->addPlayer(TeamSide::AWAY, 14 + $i % 8, 2 + intdiv($i, 8) * 4, id: 10 + $i);
        }

        // 5+6 Throw a Rock · domácí 6 vs hosté 1 ⇒ kámen jen na hosty · los · zranění 1+1
        $po = $this->vykop([5, 6, 6, 1, ...$los, 1, 1])->resolveKickoffTable($b->build(), TeamSide::HOME, new Position(6, 7))['state'];

        self::assertSame(PlayerState::STUNNED, $po->requirePlayer(10 + $kdo)->getState());
    }
}
