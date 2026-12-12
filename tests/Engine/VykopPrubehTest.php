<?php

declare(strict_types=1);

namespace App\Tests\Engine;

use App\DTO\GameEvent;
use App\Engine\BallResolver;
use App\Engine\FixedDiceRoller;
use App\Engine\InjuryResolver;
use App\Engine\KickoffResolver;
use App\Engine\ScatterCalculator;
use App\Engine\TacklezoneCalculator;
use App\Enum\SkillName;
use App\Enum\TeamSide;
use App\ValueObject\Position;
use PHPUnit\Framework\TestCase;

/**
 * P339 (mutační testy KickoffResolver 10. 12. 2026): průběh výkopu — Kick (ř. 8205-8213), přijímající strana podle
 * kopající, záznam partie i při touchbacku (ř. 280-282) a Diving Catch přijímajícího z kopající poloviny (ř. 8065-8068).
 * Kostky výkopu: D8 směr, D6 vzdálenost, 2D6 tabulka (1+3 = 4 Perfect Defence, bez účinku).
 */
final class VykopPrubehTest extends TestCase
{
    private function resolver(FixedDiceRoller $dice): KickoffResolver
    {
        $scatter = new ScatterCalculator();

        return new KickoffResolver($dice, $scatter, new BallResolver($dice, new TacklezoneCalculator(), $scatter), new InjuryResolver(), new TacklezoneCalculator());
    }

    /**
     * @param list<GameEvent> $events
     * @return list<string>
     */
    private static function typy(array $events): array
    {
        return array_map(static fn(GameEvent $e): string => $e->getType(), $events);
    }

    /**
     * Kick: „halve the number of squares … rounding any fractions down (… 6 = 3)“ (ř. 8211-8213); záznam ukazuje, kdo
     * kopal. OPRAVENO 10. 12. 2026 — událost nesla hráče 0.
     */
    public function testKickPulisSestNaTriAZaznamNeseKopajiciho(): void
    {
        $s = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 3, 3, id: 1)
            ->addPlayer(TeamSide::AWAY, 18, 7, skills: [SkillName::Kick], id: 7)
            ->build();

        // D8 3 = východ, D6 6 ⇒ s Kick 3 pole: (6,7) → (9,7), prázdné ⇒ odraz D8 1 (sever) na (9,6)
        $r = $this->resolver(new FixedDiceRoller([3, 6, 1, 3, 1]))->resolveKickoff($s, new Position(6, 7));

        $kick = array_values(array_filter($r['events'], static fn(GameEvent $e): bool => $e->getType() === 'kick_skill'));
        self::assertCount(1, $kick);
        self::assertSame(['playerId' => 7, 'originalDistance' => 6, 'reducedDistance' => 3], $kick[0]->getData());
        $vykop = array_values(array_filter($r['events'], static fn(GameEvent $e): bool => $e->getType() === 'kickoff'));
        self::assertSame('(9,7)', $vykop[0]->getData()['landedAt']);
    }

    /** Kope domácí ⇒ přijímají hosté (polovina x 13-25); míč dopadlý u domácích = touchback pro hosty. */
    public function testPrijimaStranaProtiKopajici(): void
    {
        $s = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 7, id: 1)
            ->addPlayer(TeamSide::AWAY, 18, 7, id: 2)
            ->build()
            ->withKickingTeam(TeamSide::HOME);

        // cíl (14,7), D8 7 = západ, D6 3 ⇒ (11,7) v kopající polovině ⇒ touchback hostům
        $r = $this->resolver(new FixedDiceRoller([7, 3, 1, 3]))->resolveKickoff($s, new Position(14, 7));

        self::assertSame(2, $r['state']->getBall()->getCarrierId());
    }

    /** Touchback nesmaže záznam výkopu: kopnutí, tabulka i touchback jsou v událostech (výkop mimo polovinu). */
    public function testTouchbackZachovaZaznamVykopu(): void
    {
        $s = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 6, 5, id: 1)
            ->addPlayer(TeamSide::AWAY, 15, 7, id: 2)
            ->build();

        $r = $this->resolver(new FixedDiceRoller([3, 5, 1, 3]))->resolveKickoff($s, new Position(10, 7));
        $typy = self::typy($r['events']);

        self::assertContains('kickoff', $typy);
        self::assertContains('kickoff_table', $typy);
        self::assertContains('touchback', $typy);
    }

    /** Odraz za lajnu (ř. 280-282): touchback i se záznamem dopadu a odrazu. */
    public function testOdrazZaLajnuZachovaZaznam(): void
    {
        $s = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 6, 7, id: 1)
            ->addPlayer(TeamSide::AWAY, 18, 7, id: 2)
            ->build();

        $r = $this->resolver(new FixedDiceRoller([3, 1, 1, 3, 3]))->resolveKickoff($s, new Position(11, 7));
        $typy = self::typy($r['events']);

        self::assertContains('kickoff', $typy);
        self::assertContains('touchback', $typy);
        self::assertGreaterThan(array_search('kickoff', $typy, true), array_search('touchback', $typy, true));
    }

    /**
     * Přijímající hráč s Diving Catch v kopající polovině (po Quick Snap) skočí na míč dopadlý vedle za lajnou
     * (ř. 8065-8068 „as if it had landed in his own square“) ⇒ míč „dopadl“ do kopající poloviny ⇒ touchback.
     */
    public function testDivingCatchPrijimajicihoZKopajiciPolovinyJeTouchback(): void
    {
        $s = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 13, 7, skills: [SkillName::DivingCatch], id: 1)
            ->addPlayer(TeamSide::HOME, 3, 3, id: 3)
            ->addPlayer(TeamSide::AWAY, 20, 7, id: 2)
            ->build();

        // cíl (10,7), D8 3 = východ, D6 2 ⇒ (12,7) v přijímající polovině, vedle hráče 1 na (13,7)
        $r = $this->resolver(new FixedDiceRoller([3, 2, 1, 3]))->resolveKickoff($s, new Position(10, 7));
        $typy = self::typy($r['events']);

        self::assertContains('diving_catch', $typy);
        self::assertContains('touchback', $typy);
        self::assertContains('kickoff', $typy, 'touchback nesmaže záznam výkopu');
        self::assertSame(3, $r['state']->getBall()->getCarrierId(), 'touchback: míč dostane přijímající ve své polovině (3), stav po touchbacku se vrací');
    }

    /** Výkop bez kopající strany nedává smysl — chyba programu, ne tichý výchozí tým. */
    public function testVykopBezKopajiciStranyJeChyba(): void
    {
        $s = (new GameStateBuilder())->addPlayer(TeamSide::HOME, 3, 3, id: 1)->build()->withKickingTeam(null);

        $this->expectException(\LogicException::class);
        $this->resolver(new FixedDiceRoller([3, 2, 1, 3]))->resolveKickoff($s, new Position(6, 7));
    }
}
