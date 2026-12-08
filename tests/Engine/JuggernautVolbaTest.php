<?php

declare(strict_types=1);

namespace App\Tests\Engine;

use App\DTO\ActionResult;
use App\DTO\GameState;
use App\Engine\ActionResolver;
use App\Engine\FixedDiceRoller;
use App\Engine\RulesEngine;
use App\Enum\ActionType;
use App\Enum\PlayerState;
use App\Enum\SkillName;
use App\Enum\TeamSide;
use PHPUnit\Framework\TestCase;

/**
 * P309 (uživatel 20.11.2026: „ano“) — Juggernaut převádí Both Down na Pushed jen VOLBOU.
 *
 * `rules_bb2016.txt` ř. 8191-8195 (Juggernaut): "If this player takes a Blitz Action, then opposing players may not
 * use their Fend, Stand Firm or Wrestle skills against blocks, and he **may choose** to treat a 'Both Down' result as
 * if a 'Pushed' result has been rolled instead." Dřív se převádělo vždy. AI: nepřevede, má-li útočník Block a obránce
 * ne (Both Down srazí jen obránce; jeho Wrestle Juggernaut ruší), jinak převede. Kouče-člověka se zeptá
 * (`ActionType::RESOLVE_JUGGERNAUT`, přehrání akce jako u Diving Catch). Parita s C++ `aiJuggernautFace` /
 * `CoachQuestion::USE_JUGGERNAUT`.
 *
 * Kostka bloku: 1 lebka · 2 Both Down · 3-4 Pushed · 5 Defender Stumbles · 6 Defender Down.
 */
final class JuggernautVolbaTest extends TestCase
{
    /**
     * Útočník HOME (5,5) s Juggernautem → obránce AWAY (6,5).
     *
     * @param list<SkillName> $utocnik
     * @param list<SkillName> $obrance
     */
    private function stav(array $utocnik = [SkillName::Juggernaut, SkillName::Block], array $obrance = [], int $silaUtocnika = 3): GameState
    {
        return (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, strength: $silaUtocnika, skills: $utocnik, id: 1)
            ->addPlayer(TeamSide::AWAY, 6, 5, skills: $obrance, id: 2)
            ->withBallOffPitch()
            ->build();
    }

    /** @param list<int> $kostky */
    private function blitzAI(GameState $s, array $kostky): ActionResult
    {
        return (new ActionResolver(new FixedDiceRoller($kostky)))->resolve($s, ActionType::BLITZ, ['playerId' => 1, 'targetId' => 2]);
    }

    /** @return list<string> */
    private function typy(ActionResult $r): array
    {
        return array_map(static fn($e): string => $e->getType(), $r->getEvents());
    }

    /** @param list<int> $kostky */
    private function clovek(array $kostky): ActionResolver
    {
        $r = new ActionResolver(new FixedDiceRoller($kostky));
        $r->setInteractiveBlocks(true);
        $r->setHumanSides([TeamSide::HOME]);

        return $r;
    }

    /** @param list<int> $kostky */
    private function obaLide(array $kostky): ActionResolver
    {
        $r = new ActionResolver(new FixedDiceRoller($kostky));
        $r->setInteractiveBlocks(true);
        $r->setHumanSides([TeamSide::HOME, TeamSide::AWAY]);

        return $r;
    }

    /** Kouč-člověk zablitzuje, padne Both Down a zvolí ho. */
    private function clovekZvoliBothDown(GameState $s): ActionResult
    {
        $hod = $this->clovek([2])->resolve($s, ActionType::BLITZ, ['playerId' => 1, 'targetId' => 2]);
        self::assertNotNull($hod->getNewState()->getPendingBlock(), 'fixtura: čeká volba kostky');

        return $this->clovek([1, 1, 1, 1])->resolve($hod->getNewState(), ActionType::CHOOSE_BLOCK_DIE, ['faceIndex' => 0]);
    }

    public function testAiSBlockemNechaBothDownProtiObranciBezBlocku(): void
    {
        $r = $this->blitzAI($this->stav(), [2, 1, 1]);   // Both Down, zbroj obránce 1+1
        $s = $r->getNewState();

        self::assertFalse($r->isTurnover());
        self::assertSame(PlayerState::STANDING, $s->requirePlayer(1)->getState(), 'Block útočníka drží');
        self::assertSame(PlayerState::PRONE, $s->requirePlayer(2)->getState(), 'obránce sražen');
        self::assertSame(6, $s->requirePlayer(2)->requirePosition()->getX(), 'na svém poli, bez odtlačení');
        self::assertNotContains('juggernaut', $this->typy($r));
    }

    public function testAiProtiObranciSBlockemDalPrevede(): void
    {
        $r = $this->blitzAI($this->stav(obrance: [SkillName::Block]), [2]);
        $s = $r->getNewState();

        self::assertSame(PlayerState::STANDING, $s->requirePlayer(2)->getState());
        self::assertSame(7, $s->requirePlayer(2)->requirePosition()->getX(), 'odtlačen');
        self::assertContains('juggernaut', $this->typy($r));
    }

    /** Ponechaný Both Down nesmí oživit Wrestle obránce — Juggernaut ho v blitzu ruší (ř. 8192-8194). */
    public function testPonechanyBothDownObranceNesmiWrestle(): void
    {
        $r = $this->blitzAI($this->stav(obrance: [SkillName::Wrestle]), [2, 1, 1]);
        $s = $r->getNewState();

        self::assertFalse($r->isTurnover());
        self::assertSame(PlayerState::STANDING, $s->requirePlayer(1)->getState(), 'Wrestle by položil i útočníka');
        self::assertSame(PlayerState::PRONE, $s->requirePlayer(2)->getState());
        self::assertNotContains('wrestle', $this->typy($r));
    }

    /** Výběr kostky oceňuje Both Down tak, jak se vyhodnotí: proti obránci s Wrestle srazí jen obránce ⇒ lepší než Pushed. */
    public function testVyberKostkyDaPrednostPonechanemuBothDown(): void
    {
        $r = $this->blitzAI($this->stav(obrance: [SkillName::Wrestle], silaUtocnika: 4), [3, 2, 1, 1]);   // Pushed, Both Down
        $s = $r->getNewState();

        self::assertSame(PlayerState::PRONE, $s->requirePlayer(2)->getState());
        self::assertSame(6, $s->requirePlayer(2)->requirePosition()->getX());
        self::assertSame(PlayerState::STANDING, $s->requirePlayer(1)->getState());
    }

    public function testClovekDostaneOtazkuANicSeZatimNestane(): void
    {
        $s = $this->clovekZvoliBothDown($this->stav([SkillName::Juggernaut]))->getNewState();

        $otazka = $s->getPendingJuggernaut();
        self::assertNotNull($otazka, 'Both Down v blitzu s Juggernautem + kouč-člověk ⇒ otázka');
        self::assertSame(1, $otazka->getPlayerId());
        self::assertSame(2, $otazka->getDefenderId());
        self::assertSame(PlayerState::STANDING, $s->requirePlayer(1)->getState());
        self::assertSame(PlayerState::STANDING, $s->requirePlayer(2)->getState());
        self::assertSame([ActionType::RESOLVE_JUGGERNAUT->value], array_column((new RulesEngine())->getAvailableActions($s), 'type'));
        self::assertNotSame([], (new RulesEngine())->validate($s, ActionType::END_TURN, []), 'bez odpovědi nic jiného');
    }

    public function testClovekNeBothDownPlatiAUtocnikBezBlockuPada(): void
    {
        $q = $this->clovekZvoliBothDown($this->stav([SkillName::Juggernaut]))->getNewState();
        $r = $this->clovek([1, 1, 1, 1])->resolve($q, ActionType::RESOLVE_JUGGERNAUT, ['use' => false]);
        $s = $r->getNewState();

        self::assertNull($s->getPendingJuggernaut());
        self::assertTrue($r->isTurnover(), 'útočník bez Blocku padl');
        self::assertSame(PlayerState::PRONE, $s->requirePlayer(1)->getState());
        self::assertSame(PlayerState::PRONE, $s->requirePlayer(2)->getState());
    }

    public function testClovekAnoObranceOdtlacen(): void
    {
        $q = $this->clovekZvoliBothDown($this->stav())->getNewState();   // s Blockem by AI nepřevedla
        $r = $this->clovek([1, 1, 1, 1])->resolve($q, ActionType::RESOLVE_JUGGERNAUT, ['use' => true]);
        $s = $r->getNewState();

        self::assertNull($s->getPendingJuggernaut());
        self::assertFalse($r->isTurnover());
        self::assertSame(PlayerState::STANDING, $s->requirePlayer(2)->getState());
        self::assertSame(7, $s->requirePlayer(2)->requirePosition()->getX(), 'odtlačen');
        self::assertContains('juggernaut', $this->typy($r));
    }

    public function testBezBlitzuSeNeptaNikoho(): void
    {
        $hod = $this->clovek([2])->resolve($this->stav([SkillName::Juggernaut]), ActionType::BLOCK, ['playerId' => 1, 'targetId' => 2]);
        $s = $this->clovek([1, 1, 1, 1])->resolve($hod->getNewState(), ActionType::CHOOSE_BLOCK_DIE, ['faceIndex' => 0])->getNewState();

        self::assertNull($s->getPendingJuggernaut());
        self::assertSame(PlayerState::PRONE, $s->requirePlayer(1)->getState(), 'obyčejný blok: Both Down platí');
    }

    /**
     * Review P309 (1): hot-seat — po odpovědi na Juggernaut se v řetězu ptá kouč obránce na Stand Firm. Odpověď na
     * Juggernaut musí přežít `RESOLVE_STAND_FIRM` (dřív se blok vyhodnotil znovu bez ní a otázka přišla podruhé).
     */
    public function testOdpovedNaJuggernautPreziteOtazkuNaStandFirmVRetezu(): void
    {
        $s = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, skills: [SkillName::Juggernaut, SkillName::Block], id: 1)
            ->addPlayer(TeamSide::AWAY, 6, 5, id: 2)
            ->addPlayer(TeamSide::AWAY, 7, 4, skills: [SkillName::StandFirm], id: 3)
            ->addPlayer(TeamSide::AWAY, 7, 5, skills: [SkillName::StandFirm], id: 4)
            ->addPlayer(TeamSide::AWAY, 7, 6, skills: [SkillName::StandFirm], id: 5)
            ->withBallOffPitch()
            ->build();
        $hod = $this->obaLide([2])->resolve($s, ActionType::BLITZ, ['playerId' => 1, 'targetId' => 2])->getNewState();
        $q = $this->obaLide(array_fill(0, 12, 3))->resolve($hod, ActionType::CHOOSE_BLOCK_DIE, ['faceIndex' => 0])->getNewState();
        self::assertNotNull($q->getPendingJuggernaut(), 'fixtura: otázka na Juggernaut');
        $sf = $this->obaLide(array_fill(0, 12, 3))->resolve($q, ActionType::RESOLVE_JUGGERNAUT, ['use' => true])->getNewState();
        self::assertNotNull($sf->getPendingStandFirm(), 'fixtura: řetěz se ptá na Stand Firm');
        $po = $sf;
        for ($i = 0; $i < 3 && $po->getPendingStandFirm() !== null; $i++) {   // každý hráč řetězu se Stand Firm
            $po = $this->obaLide(array_fill(0, 12, 3))->resolve($po, ActionType::RESOLVE_STAND_FIRM, ['use' => true])->getNewState();
            self::assertNull($po->getPendingJuggernaut(), 'na Juggernaut už se neptá podruhé');
        }
        self::assertNull($po->getPendingStandFirm());
        self::assertNull($po->getPendingBlock());
        self::assertSame(6, $po->requirePlayer(2)->requirePosition()->getX(), 'Stand Firm v řetězu: nikdo se nehne');
        self::assertSame(PlayerState::STANDING, $po->requirePlayer(2)->getState(), 'převedeno na Pushed');
    }

    public function testValidaceOdpovediNaJuggernaut(): void
    {
        $e = new RulesEngine();
        self::assertNotSame([], $e->validate($this->stav(), ActionType::RESOLVE_JUGGERNAUT, ['use' => true]), 'bez otázky');
        $q = $this->clovekZvoliBothDown($this->stav([SkillName::Juggernaut]))->getNewState();
        foreach ([1, 'true', null] as $podvrh) {
            self::assertNotSame([], $e->validate($q, ActionType::RESOLVE_JUGGERNAUT, ['use' => $podvrh]), 'use=' . var_export($podvrh, true));
        }
        self::assertNotSame([], $e->validate($q, ActionType::RESOLVE_JUGGERNAUT, []));
        self::assertSame([], $e->validate($q, ActionType::RESOLVE_JUGGERNAUT, ['use' => false]));
    }

    public function testCekajiciOtazkaPrezijeUlozeniStavu(): void
    {
        $q = $this->clovekZvoliBothDown($this->stav([SkillName::Juggernaut]))->getNewState();
        $znovu = GameState::fromArray($q->toArray());
        $otazka = $znovu->getPendingJuggernaut();
        self::assertNotNull($otazka);
        self::assertSame([1, 2], [$otazka->getPlayerId(), $otazka->getDefenderId()]);
        self::assertSame(ActionType::CHOOSE_BLOCK_DIE, $otazka->getReplay()->action);
        self::assertSame(['playerId' => 1, 'defenderId' => 2], $q->toArray(false)['pendingJuggernaut'], 'klient: bez přehrání');

        // po uložení se odpověď přehraje stejně
        $s = $this->clovek([1, 1, 1, 1])->resolve($znovu, ActionType::RESOLVE_JUGGERNAUT, ['use' => true])->getNewState();
        self::assertSame(7, $s->requirePlayer(2)->requirePosition()->getX());
    }

    public function testReplayAnswersNesouOdpovedNaJuggernaut(): void
    {
        $a = (new \App\DTO\ReplayAnswers())->withJuggernaut(true)->withJuggernaut(false);
        self::assertSame([true, false], \App\DTO\ReplayAnswers::fromArray($a->toArray())->juggernaut);
        self::assertSame([], \App\DTO\ReplayAnswers::fromArray([])->juggernaut);
    }
}
