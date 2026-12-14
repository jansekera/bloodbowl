<?php

declare(strict_types=1);

namespace App\Tests\Engine;

use App\DTO\ActionResult;
use App\DTO\GameEvent;
use App\DTO\GameState;
use App\Engine\ActionResolver;
use App\Engine\FixedDiceRoller;
use App\Enum\ActionType;
use App\Enum\SkillName;
use App\Enum\TeamSide;
use App\ValueObject\Position;
use PHPUnit\Framework\TestCase;

/**
 * P366a (uživatel 14. 12. 2026 „2 a ano“): Ball & Chain smí po krocích MA jít GFI — ř. 7817-7819 „Repeat this process
 * for each and every square of normal movement the player has. You may then GFI using the same process if you wish“.
 * Dřív jen MA kroků. AI jde, jen když nejlepší natočení míří na stojícího soupeře a žádný spoluhráč už nemůže jednat
 * (pád = zranění B&C a turnover); kouče-člověka se ptá (`bnc_gfi`). Hod GFI před krokem, pád na poli B&C.
 * B&C domácí (5,7), pohyb 1; šablona: kostka 3 = rovně.
 */
final class BallAndChainGfiTest extends TestCase
{
    private static function stav(bool $spoluhracCeka = false, int $souperX = 7): GameState
    {
        $b = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 7, movement: 1, skills: [SkillName::BallAndChain, SkillName::NoHands], id: 1)
            ->addPlayer(TeamSide::AWAY, $souperX, 7, id: 2);
        if ($spoluhracCeka === true) {
            $b = $b->addPlayer(TeamSide::HOME, 1, 1, id: 3);
        }

        return $b->withBallOffPitch()->build();
    }

    /**
     * @param list<int> $kostky
     * @param list<TeamSide> $lide
     */
    private static function hrat(GameState $s, array $kostky, array $lide = []): ActionResult
    {
        $r = new ActionResolver(new FixedDiceRoller($kostky));
        $r->setHumanSides($lide);

        return $r->resolve($s, ActionType::BALL_AND_CHAIN, ['playerId' => 1]);
    }

    /** @param list<GameEvent> $events */
    private static function pocetGfi(array $events): int
    {
        return count(array_filter($events, static fn(GameEvent $e): bool => $e->getType() === 'gfi'));
    }

    /**
     * Krok na (6,7), soupeř na (7,7) ve směru ⇒ GFI (2), blok (Pushed), follow-up; znovu GFI na odtlačeného ⇒ B&C na
     * (8,7); víc než 2 GFI ne.
     */
    public function testAiJdeGfiNaSoupereDvakrat(): void
    {
        $r = self::hrat(self::stav(), [3, 2, 3, 3, 2, 3, 3]);

        self::assertSame(2, self::pocetGfi($r->getEvents()));
        self::assertEquals(new Position(8, 7), $r->getNewState()->requirePlayer(1)->requirePosition());
        self::assertFalse($r->isTurnover());
    }

    /** Spoluhráč ještě nejednal ⇒ turnover by mu vzal tah ⇒ AI GFI nejde. */
    public function testAiNejdeKdyzSpoluhracCeka(): void
    {
        $r = self::hrat(self::stav(spoluhracCeka: true), [3]);

        self::assertSame(0, self::pocetGfi($r->getEvents()));
        self::assertEquals(new Position(6, 7), $r->getNewState()->requirePlayer(1)->requirePosition());
    }

    /** Žádný soupeř v dosahu šablony ⇒ AI GFI nejde. */
    public function testAiNejdeBezCile(): void
    {
        $r = self::hrat(self::stav(souperX: 20), [3]);

        self::assertSame(0, self::pocetGfi($r->getEvents()));
        self::assertTrue($r->getNewState()->requirePlayer(1)->hasActed());
    }

    /** GFI 1, týmový přehoz 1 ⇒ B&C padá na svém poli, rovnou zranění (ř. 7826-7828), turnover. */
    public function testNepovedeneGfiJeZraneniATurnover(): void
    {
        $r = self::hrat(self::stav(), [3, 1, 1, 1, 1, 1]);

        self::assertSame(2, self::pocetGfi($r->getEvents()), 'hod a týmový přehoz');
        self::assertTrue($r->isTurnover());
        self::assertNotSame(\App\Enum\PlayerState::STANDING, $r->getNewState()->requirePlayer(1)->getState());
    }

    /** Kouč-člověk dostane otázku (AI by šla ⇒ doporučeno); „ne“ ⇒ pohyb končí bez GFI. */
    public function testKoucSeZeptaANeKonci(): void
    {
        $lide = [TeamSide::HOME];
        $r = new ActionResolver(new FixedDiceRoller([3]));
        $r->setHumanSides($lide);
        $q = $r->resolve(self::stav(), ActionType::BALL_AND_CHAIN, ['playerId' => 1])->getNewState();
        self::assertSame('bnc_smer', $q->getPendingVolba()?->getDruh(), 'fixtura: napřed natočení');

        $q = $r->resolve($q, ActionType::RESOLVE_VOLBA, ['use' => true, 'playerId' => 1, 'dx' => 1, 'dy' => 0])->getNewState();
        $otazka = $q->getPendingVolba();
        self::assertNotNull($otazka);
        self::assertSame('bnc_gfi', $otazka->getDruh());
        self::assertSame(['playerId' => 1], $otazka->getSuggested());
        self::assertTrue($otazka->smiOdmitnout());

        $ne = $r->resolve(GameState::fromArray($q->toArray()), ActionType::RESOLVE_VOLBA, ['use' => false]);
        self::assertNull($ne->getNewState()->getPendingVolba());
        self::assertSame(0, self::pocetGfi($ne->getEvents()));
        self::assertEquals(new Position(6, 7), $ne->getNewState()->requirePlayer(1)->requirePosition());
        self::assertTrue($ne->getNewState()->requirePlayer(1)->hasActed());
    }
}
