<?php

declare(strict_types=1);

namespace App\Tests\Engine;

use App\DTO\GameState;
use App\Engine\ActionResolver;
use App\Engine\FixedDiceRoller;
use App\Engine\RulesEngine;
use App\Enum\ActionType;
use App\Enum\PlayerState;
use App\Enum\TeamSide;
use PHPUnit\Framework\TestCase;

/**
 * P206 (b), uživatel 16.10.2026: „lékárník se má ptát hráče na vše“. `rules_bb2016.txt` ř. 1200-1210:
 * KO ⇒ „leave him on the pitch Stunned, or in the Reserves box if not on the pitch“; Casualty ⇒ soupeř
 * hodí znovu na tabulku a kouč vybere jeden z výsledků; Badly Hurt ⇒ rezervy. Lékárník jednou za zápas.
 * Volba se nabídne PO akci, ve které ke zranění došlo (akce doběhne celá), jen kouči-člověku.
 */
final class ApothecaryCoachChoiceTest extends TestCase
{
    private function state(): GameState
    {
        return (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 7, id: 1)
            ->addPlayer(TeamSide::AWAY, 6, 7, id: 2)
            ->withBallOffPitch()
            ->withNoRerolls()->build();
    }

    /** @param list<int> $dice @param array<string, mixed> $params */
    private function resolver(array $dice): ActionResolver
    {
        $r = new ActionResolver(new FixedDiceRoller($dice));
        $r->setHumanSides([TeamSide::HOME]);
        return $r;
    }

    public function testAKnockedOutPlayerIsOfferedTheApothecaryAndReturnsStunned(): void
    {
        // Attacker Down (1), brnění 6+6 = 12 > 8, zranění 4+4 = 8 ⇒ KO
        $r = $this->resolver([1, 6, 6, 4, 4])->resolve($this->state(), ActionType::BLOCK, ['playerId' => 1, 'targetId' => 2]);
        $s = $r->getNewState();
        self::assertSame(PlayerState::KO, $s->requirePlayer(1)->getState(), 'fixtura: KO');
        self::assertSame(1, $s->getPlayerAtPosition(new \App\ValueObject\Position(5, 7))?->getId(), 'do volby drží své pole — nikdo jiný tam nevstoupí');
        self::assertNotNull($s->getPendingApothecary(), 'lékárník se nabízí');
        self::assertSame([ActionType::RESOLVE_APOTHECARY->value], array_column((new RulesEngine())->getAvailableActions($s), 'type'));

        $u = $this->resolver([])->resolve($s, ActionType::RESOLVE_APOTHECARY, ['playerId' => 1]);
        $p = $u->getNewState()->requirePlayer(1);
        self::assertSame(PlayerState::STUNNED, $p->getState(), 'KO s lékárníkem ⇒ omráčený na hřišti');
        self::assertSame([5, 7], [$p->requirePosition()->getX(), $p->requirePosition()->getY()]);
        self::assertFalse($u->getNewState()->getTeamState(TeamSide::HOME)->canUseApothecary(), 'jednou za zápas');
        self::assertTrue($u->isTurnover(), 'turnover z akce platí až po volbě');
        self::assertTrue($p->isStunnedThisTurn(), 'review 16.10.: omráčený v tomto kole se na konci kola neotáčí (ř. 703-707)');
    }

    public function testDecliningKeepsTheKnockOutAndTheApothecary(): void
    {
        $s = $this->resolver([1, 6, 6, 4, 4])->resolve($this->state(), ActionType::BLOCK, ['playerId' => 1, 'targetId' => 2])->getNewState();
        $u = $this->resolver([])->resolve($s, ActionType::RESOLVE_APOTHECARY, ['playerId' => 0]);
        self::assertSame(PlayerState::KO, $u->getNewState()->requirePlayer(1)->getState());
        self::assertNull($u->getNewState()->requirePlayer(1)->getPosition(), 'nepoužito ⇒ teprve teď z hřiště');
        self::assertTrue($u->getNewState()->getTeamState(TeamSide::HOME)->canUseApothecary());
        self::assertNull($u->getNewState()->getPendingApothecary());
    }

    public function testACasualtyRollsAgainAndTheCoachChoosesTheResult(): void
    {
        // Attacker Down, brnění 12, zranění 6+6 = 12 ⇒ Casualty: 6/1 = DEAD
        $s = $this->resolver([1, 6, 6, 6, 6, 6, 1])->resolve($this->state(), ActionType::BLOCK, ['playerId' => 1, 'targetId' => 2])->getNewState();
        self::assertNotNull($s->getPendingApothecary());
        // použít: druhý hod 1/1 = Badly Hurt ⇒ volba ze dvou
        $s2 = $this->resolver([1, 1])->resolve($s, ActionType::RESOLVE_APOTHECARY, ['playerId' => 1])->getNewState();
        $pending = $s2->getPendingApothecary();
        self::assertNotNull($pending, 'druhá otázka: který výsledek');
        self::assertSame(['dead', 'badly_hurt'], $pending->getOptions());
        $u = $this->resolver([])->resolve($s2, ActionType::RESOLVE_APOTHECARY, ['result' => 'badly_hurt']);
        self::assertSame(PlayerState::OFF_PITCH, $u->getNewState()->requirePlayer(1)->getState(), 'Badly Hurt ⇒ rezervy');
        self::assertNull($u->getNewState()->getPendingApothecary());
    }

    public function testAnAiApothecaryUsedInTheSameActionIsStillRecorded(): void
    {
        // review 16.10.: Both Down bez Blocku — AI hráč (AWAY) Casualty a AI lékárníka použije, náš (HOME) KO.
        // Dřív návrat kvůli odložené volbě přeskočil zápis „AI lékárník použit“.
        // 2 = Both Down; napřed obránce AWAY: brnění 6+6, zranění 6+6, casualty 6/1 (Dead) ⇒ AI lékárník:
        // druhý hod 1/1 (Badly Hurt); pak útočník HOME: brnění 6+6, zranění 4+4 (KO)
        $r = $this->resolver([2, 6, 6, 6, 6, 6, 1, 1, 1, 6, 6, 4, 4])
            ->resolve($this->state(), ActionType::BLOCK, ['playerId' => 1, 'targetId' => 2]);
        $s = $r->getNewState();
        self::assertNotNull($s->getPendingApothecary(), 'fixtura: náš hráč čeká na volbu');
        self::assertFalse($s->getTeamState(TeamSide::AWAY)->canUseApothecary(), 'AI lékárník je zapsaný jako použitý');
    }

    /**
     * P221 (review P192): Regenerace se hází JEDNOU a až PO lékárníkovi — ř. 8406-8408: "roll a D6
     * for Regeneration after the roll on the Casualty table and after any Apothecary roll if
     * allowed"; ř. 8410-8411: "Regeneration rolls may not be re-rolled". Dřív ji BlockHandler hodil
     * hned po bloku (před volbou lékárníka) a ActionResolver po volbě znovu.
     */
    private function stateWithRegeneratingAttacker(): GameState
    {
        return (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 7, skills: [\App\Enum\SkillName::Regeneration], id: 1)
            ->addPlayer(TeamSide::AWAY, 6, 7, id: 2)
            ->withBallOffPitch()
            ->withNoRerolls()->build();
    }

    /** @param list<\App\DTO\GameEvent> $events */
    private function regenerationRolls(array $events): int
    {
        return count(array_filter($events, static fn($e) => $e->getType() === 'regeneration'));
    }

    public function testRegenerationWaitsForTheApothecaryDecisionAndIsRolledOnce(): void
    {
        // Attacker Down, brnění 6+6, zranění 6+6 ⇒ Casualty 6/1 = Dead; poslední 3 = (stará mechanika)
        //   Regenerace hned po bloku, neúspěšná
        $r = $this->resolver([1, 6, 6, 6, 6, 6, 1, 3])->resolve($this->stateWithRegeneratingAttacker(), ActionType::BLOCK, ['playerId' => 1, 'targetId' => 2]);
        self::assertNotNull($r->getNewState()->getPendingApothecary(), 'fixtura: lékárník se nabízí');
        self::assertSame(0, $this->regenerationRolls($r->getEvents()), 'Regenerace až po lékárníkovi (ř. 8407-8408)');
        self::assertSame(PlayerState::DEAD, $r->getNewState()->requirePlayer(1)->getState());

        // kouč lékárníka nepoužije ⇒ teď jediný hod na Regeneraci: 4 ⇒ rezervy
        $u = $this->resolver([4])->resolve($r->getNewState(), ActionType::RESOLVE_APOTHECARY, ['playerId' => 0]);
        self::assertSame(1, $this->regenerationRolls($u->getEvents()));
        self::assertSame(PlayerState::OFF_PITCH, $u->getNewState()->requirePlayer(1)->getState());
    }

    public function testRegenerationAfterTheChosenApothecaryResult(): void
    {
        // Casualty Dead; Regenerace se během bloku nehází (stará mechanika: 4 = úspěch, pak ji volba
        //   lékárníka přepsala a hodilo se znovu)
        $r = $this->resolver([1, 6, 6, 6, 6, 6, 1, 4])->resolve($this->stateWithRegeneratingAttacker(), ActionType::BLOCK, ['playerId' => 1, 'targetId' => 2]);
        self::assertSame(0, $this->regenerationRolls($r->getEvents()), 'během bloku se Regenerace nehází');
        $s = $r->getNewState();
        self::assertSame(PlayerState::DEAD, $s->requirePlayer(1)->getState(), 'do volby lékárníka platí výsledek tabulky Casualty');
        // lékárník: druhý hod 1/2 = Badly Hurt ⇒ volba Dead × Badly Hurt
        $s2 = $this->resolver([1, 2])->resolve($s, ActionType::RESOLVE_APOTHECARY, ['playerId' => 1])->getNewState();
        self::assertNotNull($s2->getPendingApothecary(), 'volba ze dvou výsledků');
        // kouč zvolí Dead ⇒ pak jediný hod na Regeneraci: 3 ⇒ mrtvý
        self::assertSame(['dead', 'badly_hurt'], $s2->getPendingApothecary()->getOptions());
        $u = $this->resolver([3])->resolve($s2, ActionType::RESOLVE_APOTHECARY, ['result' => 'dead']);
        self::assertSame(1, $this->regenerationRolls($u->getEvents()), 'Regenerace jednou, po volbě');
        self::assertSame(PlayerState::DEAD, $u->getNewState()->requirePlayer(1)->getState());
    }

    public function testWithoutInteractiveApothecaryNothingIsAsked(): void
    {
        $s = (new ActionResolver(new FixedDiceRoller([1, 6, 6, 4, 4])))
            ->resolve($this->state(), ActionType::BLOCK, ['playerId' => 1, 'targetId' => 2])->getNewState();
        self::assertNull($s->getPendingApothecary(), 'AI / simulace se neptá');
    }
}
