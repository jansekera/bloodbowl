<?php

declare(strict_types=1);

namespace App\Tests\Engine;

use App\DTO\GameState;
use App\Engine\ActionResolver;
use App\Engine\FixedDiceRoller;
use App\Enum\ActionType;
use App\Enum\GamePhase;
use App\Enum\PlayerState;
use App\Enum\TeamSide;
use App\ValueObject\Position;
use PHPUnit\Framework\TestCase;

/**
 * P358 (12. 12. 2026, převod C++ Ž1 z 2. 10.; uživatel 12. 12. „4 ano“): Blitz! na výkopové tabulce (10), ř. 1334-1341:
 * „The kicking team receives a free 'bonus' turn: however, players that are in an enemy tackle zone at the
 * beginning of this free turn may not perform an Action. The kicking team may use team re-rolls during a Blitz. If any
 * player suffers a turnover then the bonus turn ends immediately.“ Míč je ve vzduchu (dopadne až po bonusovém kole, ř. 1242-1248).
 * Dřív PHP kopající jen šouplo o pole dopředu.
 *
 * Kopou hosté (přijímají domácí, polovina x 0-12). Kostky výkopu: D8 3 (východ), D6 1 ⇒ z cíle o pole; 4+6 = Blitz!.
 */
final class VykopBlitzTest extends TestCase
{
    private static function priprava(): GameState
    {
        $b = (new GameStateBuilder())->withPhase(GamePhase::SETUP)->withActiveTeam(TeamSide::AWAY);
        for ($i = 0; $i < 11; $i++) {
            $b = $b->addOffPitchPlayer(TeamSide::HOME)->addOffPitchPlayer(TeamSide::AWAY);
        }

        return $b->build();
    }

    /**
     * Rozestavení obou týmů a výkop s Blitz!.
     *
     * @param list<int> $dalsi kostky po výkopu
     * @return array{GameState, ActionResolver}
     */
    private static function blitz(array $dalsi = [], bool $kopajiciPrehozPouzil = false): array
    {
        $r = new ActionResolver(new FixedDiceRoller([3, 1, 4, 6, ...$dalsi, ...array_fill(0, 200, 4)]));
        // rozestavení končí přijímající (kopající se rozestavuje první, ř. 303-307): domácí na tahu, END_SETUP rozestaví
        //   i hosty a kope — po Blitz! musí být na tahu kopající
        $s = self::priprava()->withActiveTeam(TeamSide::HOME)->withKickingTeam(TeamSide::AWAY);
        $s = $r->resolve($s, ActionType::AUTO_SETUP, [])->getNewState();
        if ($kopajiciPrehozPouzil === true) {   // přehoz použitý v jejich posledním kole (např. tahu s touchdownem)
            $s = $s->withAwayTeam($s->getAwayTeam()->withRerollUsed(false));
        }

        return [$r->resolve($s, ActionType::END_SETUP, [])->getNewState(), $r];
    }

    /** První stojící hráč kopajících podle zón soupeře na začátku bonusového kola. */
    private static function hracKopajicich(GameState $s, bool $vZone): \App\DTO\MatchPlayerDTO
    {
        $tz = new \App\Engine\TacklezoneCalculator();
        foreach ($s->getPlayersOnPitch(TeamSide::AWAY) as $p) {
            if ($p->getState() === PlayerState::STANDING && ($tz->countTacklezones($s, $p->requirePosition(), TeamSide::AWAY) > 0) === $vZone) {
                return $p;
            }
        }
        self::fail('fixtura: chybí hráč ' . ($vZone ? 'v zóně' : 'mimo zónu'));
    }

    /**
     * Review 12. 12. 2026 (L7): zákaz ř. 1336-1338 „may not perform an Action“ hlídá validace akce — hráč v zóně soupeře
     * nesmí ani pohyb, ani blok; hráč mimo zónu týž pohyb smí (pozitivní kontrola).
     */
    public function testHracVZoneSoupereNesmiAkci(): void
    {
        [$s] = self::blitz();
        $pravidla = PravidlaHry::nove();
        $vZone = self::hracKopajicich($s, true);
        $volny = self::hracKopajicich($s, false);
        $soused = static fn(\App\DTO\MatchPlayerDTO $p): array => ['playerId' => $p->getId(), 'x' => $p->requirePosition()->getX() + 1, 'y' => $p->requirePosition()->getY()];
        $souper = array_values(array_filter(
            $s->getPlayersOnPitch(TeamSide::HOME),
            static fn($h): bool => $h->requirePosition()->distanceTo($vZone->requirePosition()) === 1,
        ))[0];

        self::assertNotSame([], $pravidla->validate($s, ActionType::MOVE, $soused($vZone)), 'pohyb v zóně');
        self::assertNotSame([], $pravidla->validate($s, ActionType::BLOCK, ['playerId' => $vZone->getId(), 'targetId' => $souper->getId()]), 'blok v zóně');
        self::assertSame([], $pravidla->validate($s, ActionType::MOVE, $soused($volny)), 'mimo zónu smí');
    }

    /**
     * Review 12. 12. 2026 (L7): ř. 1339 „The kicking team may use team re-rolls during a Blitz“ — i když přehoz použili
     * ve svém posledním kole. Hráč mimo zónu bez zbylého pohybu jde o pole (GFI): 1 = pád, týmový přehoz 4 ⇒ stojí.
     */
    public function testVBonusovemKoleSmiTymovyPrehoz(): void
    {
        [$s, $r] = self::blitz([1, 4], kopajiciPrehozPouzil: true);
        $hrac = self::hracKopajicich($s, false)->withMovementRemaining(0);
        $s = $s->withPlayer($hrac);
        $prehozu = $s->getAwayTeam()->getRerolls();
        self::assertGreaterThan(0, $prehozu, 'fixtura: přehoz k dispozici');
        $cil = ['playerId' => $hrac->getId(), 'x' => $hrac->requirePosition()->getX() + 1, 'y' => $hrac->requirePosition()->getY()];

        $tah = $r->resolve($s, ActionType::MOVE, $cil);

        self::assertFalse($tah->isTurnover(), 'GFI přehozen');
        self::assertSame($prehozu - 1, $tah->getNewState()->getAwayTeam()->getRerolls());
        self::assertEquals(new Position($cil['x'], $cil['y']), $tah->getNewState()->requirePlayer($hrac->getId())->requirePosition());
    }

    public function testBonusoveKoloKopajicichMicVeVzduchu(): void
    {
        [$s] = self::blitz();

        self::assertSame(GamePhase::PLAY, $s->getPhase());
        self::assertSame(TeamSide::AWAY, $s->getActiveTeam(), 'na tahu kopající');
        self::assertNotNull($s->getKickoffLanding(), 'míč ve vzduchu — místo dopadu známé');
        self::assertFalse($s->getBall()->isOnPitch(), 'míč ještě nedopadl');
        self::assertSame([1, 0], [$s->getHomeTeam()->getTurnNumber(), $s->getAwayTeam()->getTurnNumber()], 'bonusové kolo ukazatel nehýbe');
    }

    /** „players that are in an enemy tackle zone at the beginning of this free turn may not perform an Action“. */
    public function testHraciVZoneSoupereNehraji(): void
    {
        [$s] = self::blitz();

        $vZone = 0;
        foreach ($s->getPlayersOnPitch(TeamSide::AWAY) as $p) {
            $zona = (new \App\Engine\TacklezoneCalculator())->countTacklezones($s, $p->requirePosition(), TeamSide::AWAY) > 0;
            self::assertSame($zona, $p->hasActed(), "hráč {$p->getId()} na {$p->requirePosition()}");
            $vZone += $zona ? 1 : 0;
        }
        self::assertGreaterThan(0, $vZone, 'fixtura: lajna stojí v zónách soupeře');
    }

    /** Konec bonusového kola: tah přijímajícím, míč teprve teď dopadne; ukazatele kol beze změny. */
    public function testKonecBonusovehoKolaMicDopadne(): void
    {
        [$s, $r] = self::blitz();
        $dopad = $s->getKickoffLanding();

        $po = $r->resolve($s, ActionType::END_TURN, [])->getNewState();

        self::assertSame(TeamSide::HOME, $po->getActiveTeam());
        self::assertNull($po->getKickoffLanding());
        self::assertTrue($po->getBall()->isOnPitch(), 'míč dopadl');
        self::assertNotNull($dopad);
        self::assertSame([1, 0], [$po->getHomeTeam()->getTurnNumber(), $po->getAwayTeam()->getTurnNumber()]);
        self::assertSame(GamePhase::PLAY, $po->getPhase());
    }

    /** Stav hry s míčem ve vzduchu se uloží a načte (web ukládá stav mezi tahy). */
    public function testMistoDopaduPrezijeUlozeni(): void
    {
        [$s] = self::blitz();

        self::assertEquals($s->getKickoffLanding(), GameState::fromArray($s->toArray())->getKickoffLanding());
        self::assertInstanceOf(Position::class, $s->getKickoffLanding());
    }

    /** Stojící hráč kopajících, ne v zóně, smí v bonusovém kole jednat (pozitivní kontrola k zákazu výš). */
    public function testHracMimoZonuSmiJednat(): void
    {
        [$s] = self::blitz();

        $volni = array_filter($s->getPlayersOnPitch(TeamSide::AWAY), static fn($p): bool => $p->hasActed() === false && $p->getState() === PlayerState::STANDING);
        self::assertNotSame([], $volni);
    }
    /**
     * Bonusové kolo s míčem ve vzduchu nad (0,7) v koncové zóně domácích; kopají hosté (ukazatele: domácí 1, hosté 0).
     *
     * @param list<array{int, int, int}> $hoste [x, y, id] hráči hostů
     */
    private static function bonusoveKolo(array $hoste): GameState
    {
        $b = (new GameStateBuilder())->addPlayer(TeamSide::HOME, 5, 3, id: 1)->withActiveTeam(TeamSide::AWAY)->withNoRerolls();
        foreach ($hoste as [$x, $y, $id]) {
            $b = $b->addPlayer(TeamSide::AWAY, $x, $y, movement: 1, id: $id);
        }
        $s = $b->build()->withKickingTeam(TeamSide::AWAY)->withBall(\App\DTO\BallState::offPitch())->withKickoffLanding(new Position(0, 7));

        return $s->withHomeTeam($s->getHomeTeam()->withTurnNumber(1))->withAwayTeam($s->getAwayTeam()->withTurnNumber(0));
    }

    /**
     * Kopající hráč stojí pod místem dopadu v koncové zóně přijímajících a míč chytí ⇒ touchdown kopajících mimo jejich
     * kolo (ř. 997-1004): kopající +1, přijímajícím kolo nezačne ⇒ −1. Jako C++ `finishKickoff`.
     */
    public function testTouchdownKopajicichPoDopadu(): void
    {
        $s = self::bonusoveKolo([[0, 7, 10]]);
        $r = new ActionResolver(new FixedDiceRoller([6, ...array_fill(0, 60, 4)]));   // chycení 6

        $po = $r->dohratAkci($s, ActionType::END_TURN, $r->resolve($s, ActionType::END_TURN, []));

        self::assertTrue($po['touchdown']);
        self::assertSame(1, $po['state']->getAwayTeam()->getScore());
        self::assertSame([0, 1], [$po['state']->getHomeTeam()->getTurnNumber(), $po['state']->getAwayTeam()->getTurnNumber()]);
    }

    /** „If any player suffers a turnover then the bonus turn ends immediately“: pád při GFI ⇒ míč dopadne, na tahu přijímající. */
    public function testTurnoverUkonciBonusoveKolo(): void
    {
        $s = self::bonusoveKolo([[15, 7, 10]]);
        // dvě pole s MA 1: druhé GFI 1 = pád · brnění 1+1 · dopad (0,7): odraz D8 3 (východ) na (1,7)
        $r = new ActionResolver(new FixedDiceRoller([1, 1, 1, 3, ...array_fill(0, 60, 4)]));
        $tah = $r->resolve($s, ActionType::MOVE, ['playerId' => 10, 'x' => 15, 'y' => 9]);
        self::assertTrue($tah->isTurnover(), 'fixtura: pád při GFI');

        $po = $r->dohratAkci($s, ActionType::MOVE, $tah)['state'];

        self::assertSame(TeamSide::HOME, $po->getActiveTeam());
        self::assertNull($po->getKickoffLanding());
        self::assertTrue($po->getBall()->isOnPitch());
        self::assertSame([1, 0], [$po->getHomeTeam()->getTurnNumber(), $po->getAwayTeam()->getTurnNumber()]);
    }

    /** AI kopajících bonusové kolo odehraje a předá tah; míč pak leží na hřišti (tah AI s míčem ve vzduchu nespadne). */
    public function testAiOdehrajeBonusoveKolo(): void
    {
        [$s] = self::blitz();
        $s = $s->withAiTeam(TeamSide::AWAY);

        $po = (new \App\Service\AITurnService(new \App\AI\GreedyAICoach(), PravidlaHry::nove(), []))
            ->playTurn($s, new FixedDiceRoller(array_fill(0, 400, 4)))['state'];

        self::assertSame(TeamSide::HOME, $po->getActiveTeam());
        self::assertNull($po->getKickoffLanding());
        self::assertTrue($po->getBall()->isOnPitch());
    }
    /**
     * Review 12. 12. 2026 (M1): touchdown z dopadu po otázce kouči. Kopající kouč-člověk má hráče s Diving Catch na (0,6)
     * v koncové zóně přijímajících vedle místa dopadu (0,7); po konci bonusového kola se ho engine zeptá, kouč skočí, hráč chytí
     * ⇒ touchdown kopajících mimo jejich kolo: kopající +1, přijímajícím kolo nezačne −1 (jako bez otázky).
     */
    public function testTouchdownPoDopaduSOtazkouKouci(): void
    {
        $s = self::bonusoveKolo([[0, 6, 10]]);   // v koncové zóně vedle místa dopadu; chytá na svém poli (ř. 8068)
        $s = $s->withPlayer($s->requirePlayer(10)->withSkills([\App\Enum\SkillName::DivingCatch]));
        $r = new ActionResolver(new FixedDiceRoller(array_fill(0, 60, 6)));
        $r->setHumanSides([TeamSide::AWAY]);
        $q = $r->resolve($s, ActionType::END_TURN, []);
        self::assertNotNull($q->getNewState()->getPendingDivingCatch(), 'fixtura: otázka na Diving Catch');

        $odpoved = $r->resolve($q->getNewState(), ActionType::RESOLVE_DIVING_CATCH, ['use' => true]);
        $po = $r->dohratAkci($q->getNewState(), ActionType::RESOLVE_DIVING_CATCH, $odpoved);

        self::assertTrue($po['touchdown']);
        self::assertSame([0, 1], [$po['state']->getHomeTeam()->getTurnNumber(), $po['state']->getAwayTeam()->getTurnNumber()]);
    }
}
