<?php

declare(strict_types=1);

namespace App\Tests\Engine;

use App\DTO\ActionResult;
use App\DTO\GameEvent;
use App\DTO\GameState;
use App\Engine\ActionResolver;
use App\Engine\FixedDiceRoller;
use App\Enum\ActionType;
use App\Enum\PlayerState;
use App\Enum\SkillName;
use App\Enum\TeamSide;
use App\ValueObject\Position;
use PHPUnit\Framework\TestCase;

/**
 * P363 (12. 12. 2026, uživatel „1 ano“): Pass Block podle `rules_bb2016.txt` ř. 8338-8360 — až 3 pole po změření a před
 * zachycením, jen do LEGÁLNÍHO cíle (pozice k zachycení, prázdné cílové pole, zóna na házeči / chytajícím), se ZÁKONNÝM
 * pohybem (úhyb ze zón soupeře); hráčů s Pass Block se smí pohnout víc. Dřív jeden hráč přímo k cíli bez úhybů.
 * Domácí házeč AG 3 na (5,5) hází krátkou přihrávku chytajícímu na (11,5); pravítko vede řadou y 4-6.
 */
final class PassBlockPravidlaTest extends TestCase
{
    /** @param list<array{int, int, int}> $obrana [x, y, id] hráči hostů s Pass Block */
    private static function stav(array $obrana, bool $hracVedle = false): GameState
    {
        $b = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, agility: 3, id: 1)
            ->addPlayer(TeamSide::HOME, 11, 5, agility: 3, id: 2)
            ->withBallCarried(1)
            ->withActiveTeam(TeamSide::HOME);
        foreach ($obrana as [$x, $y, $id]) {
            $b = $b->addPlayer(TeamSide::AWAY, $x, $y, agility: 3, skills: [SkillName::PassBlock], id: $id);
        }
        if ($hracVedle === true) {
            $b = $b->addPlayer(TeamSide::HOME, 9, 9, id: 3);   // domácí vedle hráče hostů na (8,8): jeho zóna
        }

        return $b->build();
    }

    /** @param list<int> $kostky */
    private static function prihraj(GameState $s, array $kostky): ActionResult
    {
        return (new ActionResolver(new FixedDiceRoller([...$kostky, ...array_fill(0, 30, 4)])))
            ->resolve($s, ActionType::PASS, ['playerId' => 1, 'targetX' => 11, 'targetY' => 5]);
    }

    /** @return list<string> */
    private static function typy(ActionResult $r): array
    {
        return array_map(static fn(GameEvent $e): string => $e->getType(), $r->getEvents());
    }

    /**
     * Hráč na (8,8) není v legálním cíli; dojde do pole, odkud může zachytit a má zónu na chytajícím (např. (10,6)),
     * a zachycení zkusí (hod 1 nevyjde). Pak přesná přihrávka (4) a chycení (4).
     */
    public function testDojdeDoLegalnihoCileAZkusiZachytit(): void
    {
        $r = self::prihraj(self::stav([[8, 8, 10]]), [1, 4, 4]);
        $kde = $r->getNewState()->requirePlayer(10)->requirePosition();

        self::assertContains('pass_block', self::typy($r));
        self::assertLessThanOrEqual(3, $kde->distanceTo(new Position(8, 8)));
        self::assertTrue(\App\Engine\PassResolver::smiZachytit($r->getNewState()->requirePlayer(10), new Position(5, 5), new Position(11, 5)), "z {$kde} smí zachytit");
        self::assertContains('interception', self::typy($r));
    }

    /** Hráčů s Pass Block se pohne víc (pravidlo počet neomezuje; dřív jen jeden). */
    public function testPohneSeKazdyHracSPassBlock(): void
    {
        $r = self::prihraj(self::stav([[8, 8, 10], [8, 2, 11]]), [1, 4, 4]);

        self::assertCount(2, array_filter(self::typy($r), static fn(string $t): bool => $t === 'pass_block'));
    }

    /** Legální cíl 4 pole daleko (řada y 6 z (8,10)) je mimo dosah 3 polí ⇒ hráč se nepohne. */
    public function testBezLegalnihoCileVDosahuSeNehybe(): void
    {
        $r = self::prihraj(self::stav([[8, 10, 10]]), [4, 4]);

        self::assertNotContains('pass_block', self::typy($r));
        self::assertEquals(new Position(8, 10), $r->getNewState()->requirePlayer(10)->requirePosition());
    }

    /**
     * Hráč v zóně domácího (9,9) musí při odchodu uhnout (ř. 8354-8356); hod 1 = srážen na poli, kam uhýbal, brnění 1+1.
     * V tahu soupeře bez týmového přehozu (ř. 929-933) a pro házeče to turnover není — přihrávka pokračuje.
     */
    public function testUhybZeZonyPriNeuspechuPad(): void
    {
        $s = self::stav([[8, 8, 10]], hracVedle: true);
        $prehozy = $s->getAwayTeam()->getRerolls();

        $r = self::prihraj($s, [1, 1, 1, 4, 4]);
        $po = $r->getNewState();

        self::assertContains('dodge', self::typy($r));
        self::assertSame(PlayerState::PRONE, $po->requirePlayer(10)->getState());
        self::assertSame(1, $po->requirePlayer(10)->requirePosition()->distanceTo(new Position(8, 8)), 'leží na poli, kam uhýbal');
        self::assertSame($prehozy, $po->getAwayTeam()->getRerolls(), 'v tahu soupeře bez týmového přehozu');
        self::assertFalse($r->isTurnover());
        self::assertSame(2, $po->getBall()->getCarrierId());
    }

    /** Pozice k zachycení mimo dosah, zóna na chytajícím ano ⇒ hráč z (14,8) skončí vedle chytajícího (11,5). */
    public function testZonaNaChytajicim(): void
    {
        $r = self::prihraj(self::stav([[14, 8, 10]]), [4, 4]);
        $kde = $r->getNewState()->requirePlayer(10)->requirePosition();

        self::assertSame(1, $kde->distanceTo(new Position(11, 5)), "na {$kde}");
        self::assertNotContains('interception', self::typy($r));
    }
    /**
     * Jen pozice k zachycení: dlouhá přihrávka na (13,5), hráč AG 4 z (8,9) dojde do řady y 6 (pravítko), k chytajícímu
     * ne (4 pole). Pole vedle házeče (6,6) je taky legální (zóna na házeči), ale tam by měl zónu házeče na sobě (horší
     * zachycení) ⇒ AI volí pole k zachycení mimo házeče. Zachycení AG 4: 5+ (hod 1 nevyjde), přesnost 5+, chycení 4.
     */
    public function testPoziceKZachyceni(): void
    {
        $s = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, agility: 3, id: 1)
            ->addPlayer(TeamSide::HOME, 13, 5, agility: 3, id: 2)
            ->addPlayer(TeamSide::AWAY, 8, 9, agility: 4, skills: [SkillName::PassBlock], id: 10)
            ->withBallCarried(1)
            ->withActiveTeam(TeamSide::HOME)
            ->build();

        $r = (new ActionResolver(new FixedDiceRoller([1, 5, 4, ...array_fill(0, 30, 4)])))
            ->resolve($s, ActionType::PASS, ['playerId' => 1, 'targetX' => 13, 'targetY' => 5]);
        $hrac = $r->getNewState()->requirePlayer(10);

        self::assertTrue(\App\Engine\PassResolver::smiZachytit($hrac, new Position(5, 5), new Position(13, 5)), "na {$hrac->requirePosition()}");
        self::assertGreaterThan(1, $hrac->requirePosition()->distanceTo(new Position(5, 5)), 'ne vedle házeče');
        self::assertContains('interception', self::typy($r));
    }
    /**
     * Proti Dump-Off (ř. 8356-8360): obránce hostů s míčem a Dump-Off na (11,7) hodí rychlou přihrávku na (13,7) před
     * blokem domácího z (10,7). Domácí s Pass Block (AG 4, Dodge) na (12,10) stojí v zóně hosta (13,11); úhyb nevyjde ani
     * s Dodge (1, 1) ⇒ srážen ve VLASTNÍM tahu ⇒ turnover, až se dohraje přihrávka i blok. Blokující se nehýbe.
     */
    public function testProtiDumpOffPadVeSvemTahuJeTurnover(): void
    {
        $s = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 10, 7, strength: 4, skills: [SkillName::PassBlock], id: 1)
            ->addPlayer(TeamSide::HOME, 12, 10, agility: 4, skills: [SkillName::PassBlock, SkillName::Dodge], id: 2)
            ->addPlayer(TeamSide::AWAY, 11, 7, skills: [SkillName::DumpOff], id: 10)
            ->addPlayer(TeamSide::AWAY, 13, 7, id: 11)
            ->addPlayer(TeamSide::AWAY, 13, 11, id: 12)
            ->withBallCarried(10)
            ->withActiveTeam(TeamSide::HOME)
            ->build();
        // úhyb 1, Dodge 1 · brnění 1+1 · přesnost 6 · chycení 6 · kostky bloku 3, 3 (Pushed) · další
        $r = new ActionResolver(new FixedDiceRoller([1, 1, 1, 1, 6, 6, 3, 3, ...array_fill(0, 30, 4)]));
        $blok = $r->resolve($s, ActionType::BLOCK, ['playerId' => 1, 'targetId' => 10, 'followUp' => false]);
        $typy = array_map(static fn(GameEvent $e): string => $e->getType(), $blok->getEvents());

        self::assertContains('dump_off', $typy);
        self::assertContains('dodge', $typy, 'fixtura: hráč 2 uhýbal (záznam pass_block jen po dokončeném pohybu)');
        self::assertSame(PlayerState::PRONE, $blok->getNewState()->requirePlayer(2)->getState());
        self::assertNotContains('pass_block', $typy, 'blokující se Pass Block nehýbe (po pádu hráče 2 už nikdo)');

        $po = $r->dohratAkci($s, ActionType::BLOCK, $blok);

        self::assertTrue($po['turnover']);
        self::assertSame(TeamSide::AWAY, $po['state']->getActiveTeam());
        self::assertFalse($po['state']->isTurnoverPoAkci());
    }
    /**
     * Hráč kouče-člověka (hosté): „is allowed to move“ ⇒ otázka — nabídka legálních cílů, doporučení AI; do odpovědi se
     * nikdo nehne. Odpověď (8,6) (pozice k zachycení, ne volba AI) ⇒ jde tam; „ne“ ⇒ stojí. Uživatel 12. 12. „2 ano“.
     */
    public function testKoucVoliCilNeboNepouzije(): void
    {
        $r = new ActionResolver(new FixedDiceRoller([]));
        $r->setHumanSides([TeamSide::AWAY]);
        $q = $r->resolve(self::stav([[8, 8, 10]]), ActionType::PASS, ['playerId' => 1, 'targetX' => 11, 'targetY' => 5])->getNewState();
        $otazka = $q->getPendingVolba();

        self::assertNotNull($otazka);
        self::assertSame('pass_block', $otazka->getDruh());
        self::assertContains(['playerId' => 10, 'x' => 8, 'y' => 6], $otazka->getOptions());
        self::assertNotContains(['playerId' => 10, 'x' => 8, 'y' => 7], $otazka->getOptions(), 'jen legální cíle');
        self::assertSame(10, $otazka->getSuggested()['playerId'] ?? null);
        self::assertEquals(new Position(8, 8), $q->requirePlayer(10)->requirePosition());

        self::assertEquals(new Position(8, 6), self::odpovedVolby($q, ['use' => true, 'playerId' => 10, 'x' => 8, 'y' => 6])->requirePlayer(10)->requirePosition());
        self::assertEquals(new Position(8, 8), self::odpovedVolby($q, ['use' => false])->requirePlayer(10)->requirePosition());
    }
    /**
     * Review 12. 12. 2026 (M2): zakořeněný (ř. 8578-8579) ani hráč po Bone Head / Hypnotic Gaze bez zón („may not …
     * voluntarily move“, ř. 7984-7986, 8186-8187) Pass Block nepoužije — z (8,8) by jinak šel do legálního cíle.
     */
    public function testZakorenenyABezZonSeNehnou(): void
    {
        foreach (['zakořeněný' => static fn(\App\DTO\MatchPlayerDTO $p) => $p->withRooted(true), 'bez zón' => static fn(\App\DTO\MatchPlayerDTO $p) => $p->withLostTacklezones(true)] as $co => $uprava) {
            $s = self::stav([[8, 8, 10]]);
            $s = $s->withPlayer($uprava($s->requirePlayer(10)));

            $r = self::prihraj($s, [4, 4]);

            self::assertEquals(new Position(8, 8), $r->getNewState()->requirePlayer(10)->requirePosition(), $co);
        }
    }

    /** @param array<string, mixed> $p */
    private static function odpovedVolby(GameState $q, array $p): GameState
    {
        $r = new ActionResolver(new FixedDiceRoller([1, ...array_fill(0, 30, 4)]));
        $r->setHumanSides([TeamSide::AWAY]);

        return $r->resolve(GameState::fromArray($q->toArray()), ActionType::RESOLVE_VOLBA, $p)->getNewState();
    }
}
