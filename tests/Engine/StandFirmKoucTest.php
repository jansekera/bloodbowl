<?php

declare(strict_types=1);

namespace App\Tests\Engine;

use App\ValueObject\Raw;
use App\AI\AICoachInterface;
use App\DTO\ActionResult;
use App\DTO\GameState;
use App\Engine\ActionResolver;
use App\Engine\FixedDiceRoller;
use App\Engine\RulesEngine;
use App\Enum\ActionType;
use App\Enum\SkillName;
use App\Enum\TeamSide;
use App\Exception\ValidationException;
use App\Service\GameOrchestrator;
use PHPUnit\Framework\TestCase;

/**
 * P226 — PARITA S C++ P130 (`holdsGround` → `USE_STAND_FIRM`): webová hra se kouče-člověka
 * bránícího hráčem se Stand Firm ptá, jestli ho použije.
 *
 * `rules_bb2016.txt` ř. 8510-8516 (Stand Firm): "A player with this skill **may choose** to not be
 * pushed back as the result of a block … If a player is pushed back into a player with using Stand
 * Firm then neither player moves." Skill je volba (ř. 1820 "Skill use is not mandatory.").
 * Zakořeněný se neptá ("may not be pushed back for any reason", ř. 8578-8579). AI se neptá.
 */
final class StandFirmKoucTest extends TestCase
{
    /**
     * @param list<int> $kostky
     * @param list<TeamSide> $lide strany kouče-člověka (ptá se jich na Stand Firm)
     */
    private function resolver(array $kostky, array $lide = [TeamSide::HOME, TeamSide::AWAY]): ActionResolver
    {
        $r = new ActionResolver(new FixedDiceRoller($kostky));
        $r->setInteractiveBlocks(true);
        $r->setHumanSides($lide);

        return $r;
    }

    /**
     * Útočník HOME (5,7) → obránce AWAY (6,7) se Stand Firm; okolí prázdné.
     *
     * @param list<SkillName> $utocnik
     * @param list<SkillName> $obrance
     */
    private function stav(array $utocnik = [], array $obrance = [SkillName::StandFirm]): GameState
    {
        return (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 7, skills: $utocnik, id: 1)
            ->addPlayer(TeamSide::AWAY, 6, 7, skills: $obrance, id: 2)
            ->withBallOffPitch()
            ->build();
    }

    /**
     * Hodí blok (1 kostka = Pushed) a útočník zvolí první kostku.
     *
     * @param list<TeamSide> $lide
     * @param list<int> $kostky
     * @param array<string, mixed> $navic
     */
    private function zvolKostku(GameState $stav, array $lide = [TeamSide::HOME, TeamSide::AWAY], array $navic = [], ActionType $akce = ActionType::BLOCK, array $kostky = [3]): ActionResult
    {
        $hod = $this->resolver($kostky, $lide)->resolve($stav, $akce, ['playerId' => 1, 'targetId' => 2]);
        self::assertNotNull($hod->getNewState()->getPendingBlock(), 'fixtura: čeká volba kostky');

        return $this->resolver([3, 3, 3, 3, 3, 3], $lide)->resolve($hod->getNewState(), ActionType::CHOOSE_BLOCK_DIE, ['faceIndex' => 0] + $navic);
    }

    /**
     * @param array<string, mixed> $params
     * @param list<TeamSide> $lide
     */
    private function odpovez(GameState $s, array $params, array $lide = [TeamSide::HOME, TeamSide::AWAY]): ActionResult
    {
        return $this->resolver(array_fill(0, 12, 3), $lide)->resolve($s, ActionType::RESOLVE_STAND_FIRM, $params);
    }

    /**
     * Pohyb B&C až k první otázce: P366b (14. 12. 2026) — blok B&C je běžný čekající blok ⇒ v tahu kouče (dialogy)
     * napřed kouč B&C vybere kostku (`faceIndex` 0 = samé 3 = Pushed).
     *
     * @param list<TeamSide> $lide
     */
    private function bncKOtazce(GameState $s, array $lide, int $kostek = 20): GameState
    {
        $r = $this->resolver(array_fill(0, $kostek, 3), $lide);
        $q = $r->resolve($s, ActionType::BALL_AND_CHAIN, ['playerId' => 1])->getNewState();

        return $q->getPendingBlock() === null ? $q : $r->resolve($q, ActionType::CHOOSE_BLOCK_DIE, ['faceIndex' => 0])->getNewState();
    }

    /** @return array{0: int, 1: int} */
    private function pole(GameState $s, int $id): array
    {
        $p = $s->requirePlayer($id)->requirePosition();

        return [$p->getX(), $p->getY()];
    }

    public function testClovekObranceDostaneOtazkuANicSeZatimNehne(): void
    {
        $s = $this->zvolKostku($this->stav())->getNewState();

        $otazka = $s->getPendingStandFirm();
        self::assertNotNull($otazka, 'Pushed + Stand Firm + kouč-člověk ⇒ otázka');
        self::assertSame(2, $otazka->getPlayerId());
        self::assertSame([6, 7], $this->pole($s, 2));
        self::assertSame([5, 7], $this->pole($s, 1));
        self::assertSame([ActionType::RESOLVE_STAND_FIRM->value], array_column((PravidlaHry::nove())->getAvailableActions($s), 'type'));
    }

    public function testNeObranceOdtlacenAUtocnikNasleduje(): void
    {
        $q = $this->zvolKostku($this->stav())->getNewState();
        $s = $this->odpovez($q, ['use' => false])->getNewState();

        self::assertNull($s->getPendingStandFirm());
        self::assertNull($s->getPendingBlock());
        self::assertSame(7, $this->pole($s, 2)[0], 'bez Stand Firm odtlačen za (6,7)');
        self::assertSame([6, 7], $this->pole($s, 1), 'follow-up');
    }

    public function testAnoObranceDrziPole(): void
    {
        $q = $this->zvolKostku($this->stav())->getNewState();
        $s = $this->odpovez($q, ['use' => true])->getNewState();

        self::assertNull($s->getPendingStandFirm());
        self::assertNull($s->getPendingBlock());
        self::assertSame([6, 7], $this->pole($s, 2));
        self::assertSame([5, 7], $this->pole($s, 1));
        self::assertTrue($s->requirePlayer(1)->hasActed(), 'blok doběhl');
    }

    public function testFollowUpZKostkySeZachovaPresOtazku(): void
    {
        $q = $this->zvolKostku($this->stav(), navic: ['followUp' => false])->getNewState();
        $s = $this->odpovez($q, ['use' => false])->getNewState();

        self::assertSame(7, $this->pole($s, 2)[0]);
        self::assertSame([5, 7], $this->pole($s, 1), 'followUp=false z volby kostky platí i po otázce');
    }

    /** Obránce bez Stand Firm, za ním tři hráči se Stand Firm ⇒ řetěz (ř. 641-646, 8514-8516). */
    private function retez(): GameState
    {
        return (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 7, id: 1)
            ->addPlayer(TeamSide::AWAY, 6, 7, id: 2)
            ->addPlayer(TeamSide::AWAY, 7, 6, skills: [SkillName::StandFirm], id: 3)
            ->addPlayer(TeamSide::AWAY, 7, 7, skills: [SkillName::StandFirm], id: 4)
            ->addPlayer(TeamSide::AWAY, 7, 8, skills: [SkillName::StandFirm], id: 5)
            ->withBallOffPitch()
            ->build();
    }

    public function testRetezSeKouceZeptaANeUvolniPole(): void
    {
        // 1 kostka Pushed (hráči za obráncem útočníka nesousedí ⇒ žádné asistence)
        $q = $this->zvolKostku($this->retez(), kostky: [3, 3, 3])->getNewState();
        $otazka = $q->getPendingStandFirm();
        self::assertNotNull($otazka, 'řetěz do hráče se Stand Firm ⇒ otázka jeho kouči');
        $kdo = $otazka->getPlayerId();
        self::assertContains($kdo, [3, 4, 5]);
        $puvodni = $this->pole($q, $kdo);
        self::assertSame([6, 7], $this->pole($q, 2), 'do odpovědi se nikdo nehne');

        $s = $this->odpovez($q, ['use' => false])->getNewState();
        self::assertNull($s->getPendingStandFirm());
        self::assertSame($puvodni, $this->pole($s, 2), 'obránce na uvolněné pole');
        self::assertSame(8, $this->pole($s, $kdo)[0], 'hráč v řetězu odtlačen dál');
    }

    public function testRetezAnoUVsechNikdoSeNehne(): void
    {
        $s = $this->zvolKostku($this->retez(), kostky: [3, 3, 3])->getNewState();
        $tazani = [];
        while (($otazka = $s->getPendingStandFirm()) !== null) {
            $tazani[] = $otazka->getPlayerId();
            self::assertLessThan(4, count($tazani), 'každý se ptá jednou');
            $s = $this->odpovez($s, ['use' => true])->getNewState();
        }
        sort($tazani);
        self::assertSame([3, 4, 5], $tazani);
        self::assertSame([6, 7], $this->pole($s, 2), '"neither player moves"');
        self::assertNull($s->getPendingBlock());
    }

    public function testVolnePoleZaObrancemRetezNeniNepta(): void
    {
        // hráč se Stand Firm jen vedle -- odtlačení do volného pole ho nepotřebuje
        $s = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 7, id: 1)
            ->addPlayer(TeamSide::AWAY, 6, 7, id: 2)
            ->addPlayer(TeamSide::AWAY, 7, 7, skills: [SkillName::StandFirm], id: 4)
            ->withBallOffPitch()
            ->build();
        $r = $this->zvolKostku($s, kostky: [3, 3])->getNewState();

        self::assertNull($r->getPendingStandFirm());
        self::assertSame(7, $this->pole($r, 2)[0]);
    }

    public function testZakorenenySeNepta(): void
    {
        $s = $this->stav();
        $s = $s->withPlayer($s->requirePlayer(2)->withRooted(true));
        $r = $this->zvolKostku($s)->getNewState();

        self::assertNull($r->getPendingStandFirm());
        self::assertSame([6, 7], $this->pole($r, 2));
    }

    public function testAIObranceSeNeptaADrziPole(): void
    {
        // jen HOME je člověk ⇒ AWAY (AI) rozhoduje sám jako dosud
        $r = $this->zvolKostku($this->stav(), lide: [TeamSide::HOME])->getNewState();

        self::assertNull($r->getPendingStandFirm());
        self::assertSame([6, 7], $this->pole($r, 2));
    }

    public function testJuggernautVBlitzuSeNepta(): void
    {
        // Juggernaut ř. 8193-8196: v blitzu soupeř Stand Firm použít nesmí
        $r = $this->zvolKostku($this->stav(utocnik: [SkillName::Juggernaut]), akce: ActionType::BLITZ)->getNewState();

        self::assertNull($r->getPendingStandFirm());
        self::assertSame(7, $this->pole($r, 2)[0]);
    }

    public function testNeStandFirmPakOtazkaNaGrab(): void
    {
        // P224 se proti Stand Firm neptá; po odmítnutí Stand Firm se útočníka ptá na Grab
        $q = $this->zvolKostku($this->stav(utocnik: [SkillName::Grab]))->getNewState();
        self::assertNotNull($q->getPendingStandFirm());
        self::assertNull($q->getPendingGrab(), 'napřed Stand Firm');

        $g = $this->odpovez($q, ['use' => false])->getNewState();
        self::assertNull($g->getPendingStandFirm());
        self::assertNotNull($g->getPendingGrab(), 'obránce se odtlačit nechá ⇒ Grab');

        $s = $this->resolver([3, 3, 3])->resolve($g, ActionType::RESOLVE_GRAB, ['use' => true, 'x' => 6, 'y' => 6])->getNewState();
        self::assertNull($s->getPendingStandFirm(), 'na Stand Firm se znovu neptá');
        self::assertSame([6, 6], $this->pole($s, 2));
    }

    public function testAnoStandFirmGrabSeNepta(): void
    {
        $q = $this->zvolKostku($this->stav(utocnik: [SkillName::Grab]))->getNewState();
        $s = $this->odpovez($q, ['use' => true])->getNewState();

        self::assertNull($s->getPendingGrab());
        self::assertSame([6, 7], $this->pole($s, 2));
    }

    public function testValidace(): void
    {
        $q = $this->zvolKostku($this->stav())->getNewState();
        $e = PravidlaHry::nove();

        self::assertNotSame([], $e->validate($q, ActionType::END_TURN, []), 'dokud kouč neodpoví, nic jiného');
        self::assertNotSame([], $e->validate($q, ActionType::CHOOSE_BLOCK_DIE, ['faceIndex' => 0]));
        foreach (['abc', 'true', 1, 0, '', null] as $podvrh) {
            self::assertNotSame([], $e->validate($q, ActionType::RESOLVE_STAND_FIRM, ['use' => $podvrh]), 'use=' . var_export($podvrh, true));
        }
        self::assertNotSame([], $e->validate($q, ActionType::RESOLVE_STAND_FIRM, []));
        self::assertSame([], $e->validate($q, ActionType::RESOLVE_STAND_FIRM, ['use' => true]));
        self::assertNotSame([], $e->validate($this->stav(), ActionType::RESOLVE_STAND_FIRM, ['use' => true]), 'bez otázky');
    }

    public function testOtazkaProjdeToArrayFromArray(): void
    {
        // i s odpověďmi v řetězu a followUp z volby kostky
        $q = $this->zvolKostku($this->retez(), navic: ['followUp' => false], kostky: [3, 3, 3])->getNewState();
        $q = $this->odpovez($q, ['use' => true])->getNewState();
        self::assertNotNull($q->getPendingStandFirm());

        $znovu = GameState::fromArray(Raw::toMap(json_decode(json_encode($q->toArray(), JSON_THROW_ON_ERROR), true, 512, JSON_THROW_ON_ERROR), 'stav z JSONu'));
        self::assertEquals($q->getPendingStandFirm(), $znovu->getPendingStandFirm());
        self::assertNull(GameState::fromArray($this->stav()->toArray())->getPendingStandFirm());

        // grab z odpovědi se zachová
        $g = $this->odpovez($this->zvolKostku($this->stav(utocnik: [SkillName::Grab]))->getNewState(), ['use' => false])->getNewState();
        $g2 = GameState::fromArray(Raw::toMap(json_decode(json_encode($g->toArray(), JSON_THROW_ON_ERROR), true, 512, JSON_THROW_ON_ERROR), 'stav z JSONu'));
        self::assertEquals($g->getPendingGrab(), $g2->getPendingGrab());
    }

    public function testVTahuAIOrchestratorZastaviAPoOdpovediTahAIPokracuje(): void
    {
        // AI = AWAY útočí, člověk HOME brání hráčem se Stand Firm
        $s = (new GameStateBuilder())
            ->addPlayer(TeamSide::AWAY, 5, 7, id: 1)
            ->addPlayer(TeamSide::HOME, 6, 7, skills: [SkillName::StandFirm], id: 2)
            ->addPlayer(TeamSide::HOME, 1, 1, id: 3)
            ->withBallOffPitch()
            ->withActiveTeam(TeamSide::HOME)
            ->build()
            ->withAiTeam(TeamSide::AWAY);

        $tahy = 0;
        $ai = self::createStub(AICoachInterface::class);
        $ai->method('decideAction')->willReturnCallback(static function () use (&$tahy): array {
            return $tahy++ === 0
                ? ['action' => ActionType::BLOCK, 'params' => ['playerId' => 1, 'targetId' => 2]]
                : ['action' => ActionType::END_TURN, 'params' => []];
        });
        $o = new GameOrchestrator(PravidlaHry::nove(), new FixedDiceRoller(array_fill(0, 40, 3)), $ai);

        $r = $o->executeAction($s, ActionType::END_TURN, []);
        $q = $r['state'];
        self::assertSame(TeamSide::AWAY, $q->getActiveTeam(), 'tah AI stojí');
        self::assertNotNull($q->getPendingStandFirm(), 'kouč-člověk dostane otázku v tahu AI');
        self::assertSame(2, $q->getPendingStandFirm()->getPlayerId());
        self::assertSame([6, 7], $this->pole($q, 2));

        $po = $o->executeAction($q, ActionType::RESOLVE_STAND_FIRM, ['use' => false])['state'];
        self::assertNull($po->getPendingStandFirm());
        self::assertSame(7, $this->pole($po, 2)[0], 'ne ⇒ odtlačen');
        self::assertSame(TeamSide::HOME, $po->getActiveTeam(), 'AI dohrála tah (END_TURN)');

        $this->expectException(ValidationException::class);
        $o->executeAction($q, ActionType::END_TURN, []);
    }

    /**
     * Review P226 (HIGH): v tahu AI první rána Frenzy řetězem vytlačí hráče kouče do davu (KO ⇒
     * nabídka lékárníka, P206 b) a druhá rána položí otázku na Stand Firm. Obojí čeká naráz --
     * lékárník má přednost (odpovídá se na výsledek první rány), Stand Firm se zeptá potom.
     * Dřív RulesEngine odmítl obě odpovědi a partie nešla dohrát.
     */
    public function testLekarnikPredOtazkouNaStandFirmVTahuAI(): void
    {
        $s = (new GameStateBuilder())
            ->addPlayer(TeamSide::AWAY, 6, 2, skills: [SkillName::Frenzy], id: 1)
            ->addPlayer(TeamSide::HOME, 6, 1, skills: [SkillName::StandFirm], id: 2)
            ->addPlayer(TeamSide::HOME, 5, 0, id: 3)
            ->addPlayer(TeamSide::HOME, 6, 0, id: 4)
            ->addPlayer(TeamSide::HOME, 7, 0, id: 5)
            ->withBallOffPitch()
            ->withActiveTeam(TeamSide::HOME)
            ->build()
            ->withAiTeam(TeamSide::AWAY);
        $tahy = 0;
        $ai = self::createStub(AICoachInterface::class);
        $ai->method('decideAction')->willReturnCallback(static function () use (&$tahy): array {
            return $tahy++ === 0
                ? ['action' => ActionType::BLOCK, 'params' => ['playerId' => 1, 'targetId' => 2]]
                : ['action' => ActionType::END_TURN, 'params' => []];
        });
        // blok Pushed | zranění v davu 4+4 = KO | druhá rána Pushed, dál trojky
        $o = new GameOrchestrator(PravidlaHry::nove(), new FixedDiceRoller(array_merge([3], [4, 4], array_fill(0, 60, 3))), $ai);
        $e = PravidlaHry::nove();

        $q = $o->executeAction($s, ActionType::END_TURN, [])['state'];
        self::assertNotNull($q->getPendingStandFirm(), 'fixtura: otázka na první ránu');
        $kostka = $o->executeAction($q, ActionType::RESOLVE_STAND_FIRM, ['use' => false])['state'];
        // P308: druhou ránu (2 kostky, asistence obránce) vybírá obránce-člověk (ř. 633-634) ⇒ napřed otázka na kostku
        self::assertNotNull($kostka->getPendingBlockDie(), 'fixtura: kostku druhé rány volí kouč obránce');
        $oba = $o->executeAction($kostka, ActionType::RESOLVE_BLOCK_DIE, ['faceIndex' => 0])['state'];
        self::assertNotNull($oba->getPendingApothecary(), 'fixtura: hráč v davu KO ⇒ lékárník');
        self::assertNotNull($oba->getPendingStandFirm(), 'fixtura: druhá rána Frenzy ⇒ otázka');

        self::assertSame([ActionType::RESOLVE_APOTHECARY->value], array_column($e->getAvailableActions($oba), 'type'));
        self::assertSame([], $e->validate($oba, ActionType::RESOLVE_APOTHECARY, ['playerId' => 0]), 'lékárník má přednost');
        self::assertNotSame([], $e->validate($oba, ActionType::RESOLVE_STAND_FIRM, ['use' => true]), 'Stand Firm až po lékárníkovi');

        $poLekarnikovi = $o->executeAction($oba, ActionType::RESOLVE_APOTHECARY, ['playerId' => 0])['state'];
        self::assertNull($poLekarnikovi->getPendingApothecary());
        self::assertNotNull($poLekarnikovi->getPendingStandFirm(), 'otázka na Stand Firm dál čeká');
        self::assertSame(TeamSide::AWAY, $poLekarnikovi->getActiveTeam(), 'tah AI stojí');
        self::assertSame([ActionType::RESOLVE_STAND_FIRM->value], array_column($e->getAvailableActions($poLekarnikovi), 'type'));

        $konec = $o->executeAction($poLekarnikovi, ActionType::RESOLVE_STAND_FIRM, ['use' => true])['state'];
        self::assertNull($konec->getPendingStandFirm());
        self::assertNull($konec->getPendingBlock());
        self::assertSame(TeamSide::HOME, $konec->getActiveTeam(), 'AI dohrála tah');
    }

    // === review MEDIUM 2: otázka nese stranu kostky a pole, kam by hráč bez Stand Firm šel ===

    public function testOtazkaNeseStranuKostkyAPoleKamBySel(): void
    {
        foreach ([3 => \App\Enum\BlockDiceFace::PUSHED, 6 => \App\Enum\BlockDiceFace::DEFENDER_DOWN] as $kostka => $strana) {
            $q = $this->zvolKostku($this->stav(), kostky: [$kostka])->getNewState();
            $otazka = $q->getPendingStandFirm();
            self::assertNotNull($otazka);
            self::assertSame($strana, $otazka->getFace(), 'ř. 8511-8513: Pushed vs Knock-down');
            self::assertSame(0, $otazka->getFaceIndex());

            $po = $this->odpovez($q, ['use' => false])->getNewState();
            self::assertNotNull($otazka->getPushTo());
            self::assertSame($this->pole($po, 2), [$otazka->getPushTo()->getX(), $otazka->getPushTo()->getY()], 'pole v otázce = skutečné odtlačení');
        }
    }

    public function testOtazkaVRetezuNesePoleHraceVRetezu(): void
    {
        $q = $this->zvolKostku($this->retez())->getNewState();
        $otazka = $q->getPendingStandFirm();
        self::assertNotNull($otazka);
        $pole = $otazka->getPushTo();
        self::assertNotNull($pole);
        self::assertSame(8, $pole->getX());

        $po = $this->odpovez($q, ['use' => false])->getNewState();
        self::assertSame($this->pole($po, $otazka->getPlayerId()), [$pole->getX(), $pole->getY()]);
    }

    public function testOtazkaUDavuNemaPole(): void
    {
        $s = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 1, id: 1)
            ->addPlayer(TeamSide::AWAY, 5, 0, skills: [SkillName::StandFirm], id: 2)
            ->withBallOffPitch()
            ->build();
        $otazka = $this->zvolKostku($s)->getNewState()->getPendingStandFirm();
        self::assertNotNull($otazka);
        self::assertNull($otazka->getPushTo(), 'do davu');
    }

    // === Ball & Chain (uživatel 21.10. „1 ano“): blok "following normal blocking rules" (ř. 7829-7831) ===

    /**
     * B&C HOME (5,7), pohyb 1, síla 7 ⇒ šablona rovně na (6,7) (kostka 3), 3 kostky Pushed. Spoluhráč na (1,1), který
     * ještě nejednal ⇒ AI riziko GFI (turnover) nepodstoupí (P366a) a krok je jediný.
     */
    private function bnc(): GameState
    {
        return (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 7, movement: 1, strength: 7, skills: [SkillName::BallAndChain, SkillName::NoHands], id: 1)
            ->addPlayer(TeamSide::AWAY, 6, 7, skills: [SkillName::StandFirm], id: 2)
            ->addPlayer(TeamSide::HOME, 1, 1, id: 9)
            ->withBallOffPitch()
            ->build();
    }

    public function testBallAndChainSeKouceZeptaANeOdtlaciAFollowUp(): void
    {
        $q = $this->bncKOtazce($this->bnc(), [TeamSide::AWAY]);
        $otazka = $q->getPendingStandFirm();
        self::assertNotNull($otazka, 'B&C blokuje hráče kouče-člověka se Stand Firm ⇒ otázka');
        self::assertSame('block', $otazka->getKind(), 'P366b: týž blok jako každý');
        self::assertSame([5, 7], $this->pole($q, 1));
        self::assertSame([6, 7], $this->pole($q, 2));
        self::assertFalse($q->requirePlayer(1)->hasActed());

        $s = $this->odpovez($q, ['use' => false], [TeamSide::AWAY])->getNewState();
        self::assertNull($s->getPendingStandFirm());
        self::assertSame(7, $this->pole($s, 2)[0], 'odtlačen');
        self::assertSame([6, 7], $this->pole($s, 1), 'povinný follow-up B&C');
        self::assertTrue($s->requirePlayer(1)->hasActed());
    }

    public function testBallAndChainAnoFanatikZustaneAPolePohybuJeSpotrebovane(): void
    {
        // FAQ 05/2020: hráč se Stand Firm se nenechá odtlačit ⇒ B&C zůstane na svém poli a krok ho
        // to stálo (pohyb 1 ⇒ akce skončila)
        $q = $this->bncKOtazce($this->bnc(), [TeamSide::AWAY]);
        $s = $this->odpovez($q, ['use' => true], [TeamSide::AWAY])->getNewState();

        self::assertNull($s->getPendingStandFirm());
        self::assertSame([6, 7], $this->pole($s, 2));
        self::assertSame([5, 7], $this->pole($s, 1));
        self::assertTrue($s->requirePlayer(1)->hasActed(), 'krok spotřebován, pohyb 1 ⇒ konec');
    }

    public function testBallAndChainAIObranceSeNepta(): void
    {
        $s = $this->resolver(array_fill(0, 20, 3), [])->resolve($this->bnc(), ActionType::BALL_AND_CHAIN, ['playerId' => 1])->getNewState();

        self::assertNull($s->getPendingStandFirm());
        self::assertSame([6, 7], $this->pole($s, 2), 'AI Stand Firm použije');
    }

    public function testBallAndChainProtiVlastnimuHraciSeStandFirmSeNepta(): void
    {
        // Stand Firm drží jen proti soupeři (`holdsGround`) -- vlastní hráč B&C se odtlačí, otázka není.
        // Vlastní hráči na všech čtyřech stranách, ať se šablona trefí do některého z nich.
        $s = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 7, movement: 1, strength: 7, skills: [SkillName::BallAndChain, SkillName::NoHands], id: 1)
            ->addPlayer(TeamSide::HOME, 6, 7, skills: [SkillName::StandFirm], id: 2)
            ->addPlayer(TeamSide::HOME, 4, 7, skills: [SkillName::StandFirm], id: 3)
            ->addPlayer(TeamSide::HOME, 5, 6, skills: [SkillName::StandFirm], id: 4)
            ->addPlayer(TeamSide::HOME, 5, 8, skills: [SkillName::StandFirm], id: 5)
            ->withBallOffPitch()
            ->build();
        $r = $this->bncKOtazce($s, [TeamSide::AWAY]);

        self::assertNull($r->getPendingStandFirm());
        self::assertNotSame([5, 7], $this->pole($r, 1), 'vlastní hráč odtlačen, B&C následoval');
    }

    // === Multiple Block (uživatel 21.10. „2 ano“): "Make each block in turn as normal", bez follow-upu ===

    private function multipleBlock(): GameState
    {
        return (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 7, skills: [SkillName::MultipleBlock], id: 1)
            ->addPlayer(TeamSide::AWAY, 6, 7, skills: [SkillName::StandFirm], id: 2)
            ->addPlayer(TeamSide::AWAY, 4, 7, skills: [SkillName::StandFirm], id: 3)
            ->withBallOffPitch()
            ->build();
    }

    public function testMultipleBlockSePtaUKazdehoCile(): void
    {
        $r = $this->resolver(array_fill(0, 30, 3));
        $q = $r->resolve($this->multipleBlock(), ActionType::MULTIPLE_BLOCK, ['playerId' => 1, 'targetId' => 2, 'targetId2' => 3])->getNewState();
        $prvni = $q->getPendingStandFirm();
        self::assertNotNull($prvni, 'první cíl');
        self::assertSame('mb', $prvni->getKind());
        self::assertSame(2, $prvni->getPlayerId());
        self::assertSame([6, 7], $this->pole($q, 2));
        self::assertSame([4, 7], $this->pole($q, 3));

        $q2 = $this->odpovez($q, ['use' => false])->getNewState();
        $druha = $q2->getPendingStandFirm();
        self::assertNotNull($druha, 'druhý cíl');
        self::assertSame(3, $druha->getPlayerId());
        self::assertSame(7, $this->pole($q2, 2)[0], 'první odtlačen');
        self::assertFalse($q2->requirePlayer(1)->hasActed());

        $s = $this->odpovez($q2, ['use' => true])->getNewState();
        self::assertNull($s->getPendingStandFirm());
        self::assertSame([4, 7], $this->pole($s, 3), 'druhý drží');
        self::assertSame([5, 7], $this->pole($s, 1), 'Multiple Block bez follow-upu');
        self::assertTrue($s->requirePlayer(1)->hasActed());
    }

    public function testMultipleBlockAIObranceSeNepta(): void
    {
        $s = $this->resolver(array_fill(0, 30, 3), [TeamSide::HOME])
            ->resolve($this->multipleBlock(), ActionType::MULTIPLE_BLOCK, ['playerId' => 1, 'targetId' => 2, 'targetId2' => 3])->getNewState();

        self::assertNull($s->getPendingStandFirm());
        self::assertSame([6, 7], $this->pole($s, 2));
        self::assertSame([4, 7], $this->pole($s, 3));
        self::assertTrue($s->requirePlayer(1)->hasActed());
    }

    // === review P226 (26.10.2026) ===

    /**
     * @param list<\App\DTO\GameEvent> $udalosti
     * @return list<int> id hráčů z událostí Stand Firm
     */
    private function standFirmUdalosti(array $udalosti): array
    {
        return array_values(array_map(
            static fn(\App\DTO\GameEvent $e): int => Raw::int($e->getData(), 'playerId'),
            array_filter($udalosti, static fn(\App\DTO\GameEvent $e): bool => $e->getType() === 'stand_firm'),
        ));
    }

    /**
     * MEDIUM 1: AI útočník (HOME, Grab) se na Grab neptá -- skutečné odtlačení Grab použije
     * (ř. 8147-8150 "may choose any empty square adjacent to his opponent") a pošle obránce na
     * nejhorší pole (5,6) vedle hráčů HOME. Pole v otázce kouče obránce musí být totéž.
     */
    public function testAIUtocnikSGrabemPoleVOtazceJeSkutecnePole(): void
    {
        $s = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 7, skills: [SkillName::Grab], id: 1)
            ->addPlayer(TeamSide::AWAY, 6, 7, skills: [SkillName::StandFirm], id: 2)
            ->addPlayer(TeamSide::HOME, 5, 5, id: 3)
            ->addPlayer(TeamSide::HOME, 6, 4, id: 5)
            ->withBallOffPitch()
            ->build();
        $ai = function (): ActionResolver {
            $r = new ActionResolver(new FixedDiceRoller(array_fill(0, 20, 3)));
            $r->setHumanSides([TeamSide::AWAY]);   // tah AI: na Grab se neptá

            return $r;
        };
        $q = $ai()->resolve($s, ActionType::BLOCK, ['playerId' => 1, 'targetId' => 2])->getNewState();
        $otazka = $q->getPendingStandFirm();
        self::assertNotNull($otazka);
        self::assertFalse($otazka->isGrabPossible(), 'AI útočník se na Grab neptá');
        self::assertSame([], $otazka->getPushToDependsOn());

        $po = $ai()->resolve($q, ActionType::RESOLVE_STAND_FIRM, ['use' => false])->getNewState();
        self::assertNull($po->getPendingGrab());
        self::assertNotSame(7, $this->pole($po, 2)[0], 'fixtura: Grab poslal obránce mimo diagram odtlačení');
        self::assertNotNull($otazka->getPushTo());
        self::assertSame($this->pole($po, 2), [$otazka->getPushTo()->getX(), $otazka->getPushTo()->getY()]);
    }

    /** MEDIUM 1: útočníka-člověka se na Grab zeptá až po odpovědi ⇒ dialog řekne, že Grab může pole změnit. */
    public function testClovekUtocnikSGrabemOtazkaRikaZeGrabMuzePoleZmenit(): void
    {
        $sGrabem = $this->zvolKostku($this->stav(utocnik: [SkillName::Grab]))->getNewState()->getPendingStandFirm();
        self::assertNotNull($sGrabem);
        self::assertTrue($sGrabem->isGrabPossible());
        self::assertSame(7, $sGrabem->getPushTo()?->getX(), 'pole bez Grabu -- diagram odtlačení za obráncem');

        $bezGrabu = $this->zvolKostku($this->stav())->getNewState()->getPendingStandFirm();
        self::assertNotNull($bezGrabu);
        self::assertFalse($bezGrabu->isGrabPossible());

        $znovu = \App\DTO\PendingStandFirmDTO::fromArray(Raw::toMap(json_decode(json_encode($sGrabem->toArray(), JSON_THROW_ON_ERROR), true, 512, JSON_THROW_ON_ERROR), 'stav z JSONu'));
        self::assertEquals($sGrabem, $znovu);
    }

    /**
     * Multiple Block je Block Action, Grab v něm platí (ř. 8146-8150 „only while making a Block Action“), na Grab se
     * ale neptá ani člověka — pole volí jako AI. Otázka na Stand Firm proto musí nést skutečné pole (s Grabem) a nesmí
     * slibovat otázku na Grab. Útočník ST6 (6 proti 3+2 ⇒ 2 kostky volí útočník), kostky 3 = Pushed; oba kouči lidé.
     */
    public function testMultipleBlockSGrabemPoleVOtazceJeSkutecnePole(): void
    {
        $s = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 7, strength: 6, skills: [SkillName::MultipleBlock, SkillName::Grab], id: 1)
            ->addPlayer(TeamSide::AWAY, 6, 7, skills: [SkillName::StandFirm], id: 2)
            ->addPlayer(TeamSide::AWAY, 4, 7, id: 4)
            ->addPlayer(TeamSide::HOME, 5, 5, id: 3)
            ->addPlayer(TeamSide::HOME, 6, 4, id: 5)
            ->withBallOffPitch()
            ->build();
        $q = $this->resolver(array_fill(0, 20, 3))->resolve($s, ActionType::MULTIPLE_BLOCK, ['playerId' => 1, 'targetId' => 2, 'targetId2' => 4])->getNewState();
        $otazka = $q->getPendingStandFirm();
        self::assertNotNull($otazka);
        self::assertSame('mb', $otazka->getKind());
        self::assertFalse($otazka->isGrabPossible(), 'Multiple Block se na Grab neptá');

        $po = $this->odpovez($q, ['use' => false])->getNewState();
        self::assertNull($po->getPendingGrab());
        self::assertNotSame(7, $this->pole($po, 2)[0], 'fixtura: Grab poslal obránce mimo diagram odtlačení');
        self::assertNotNull($otazka->getPushTo());
        self::assertSame($this->pole($po, 2), [$otazka->getPushTo()->getX(), $otazka->getPushTo()->getY()]);
    }

    /** Otázka Multiple Block bez strany kostky je rozbitá (kostka padla před otázkou) — odpověď na ni se odmítne. */
    public function testOdpovedNaOtazkuMultipleBlockBezKostkySeOdmitne(): void
    {
        $s = $this->multipleBlock()->withPendingStandFirm(new \App\DTO\PendingStandFirmDTO(2, 1, 2, null, null, kind: 'mb', targets: [2, 3]));

        $this->expectException(\LogicException::class);
        $this->odpovez($s, ['use' => true]);
    }

    /**
     * LOW 4: obránce 2 (Stand Firm), za ním tři hráči se Stand Firm. Při otázce na 2 ještě nikdo
     * z nich neodpověděl -- přehrání je bere jako držící, a pole proto závisí na jejich odpovědích.
     */
    public function testPoleVOtazceZavisiNaHracichVRetezuKteriNeodpovedeli(): void
    {
        $s = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 7, id: 1)
            ->addPlayer(TeamSide::AWAY, 6, 7, skills: [SkillName::StandFirm], id: 2)
            ->addPlayer(TeamSide::AWAY, 7, 6, skills: [SkillName::StandFirm], id: 3)
            ->addPlayer(TeamSide::AWAY, 7, 7, skills: [SkillName::StandFirm], id: 4)
            ->addPlayer(TeamSide::AWAY, 7, 8, skills: [SkillName::StandFirm], id: 5)
            ->withBallOffPitch()
            ->build();
        $q = $this->zvolKostku($s, kostky: [3, 3, 3])->getNewState();
        $prvni = $q->getPendingStandFirm();
        self::assertNotNull($prvni);
        self::assertSame(2, $prvni->getPlayerId());
        $zavisi = $prvni->getPushToDependsOn();
        // P339 (mutant bez `array_values`): seznam id (v JSON pole), ne mapa id => id — `sort` níž by klíče zahodil
        self::assertSame([0, 1, 2], array_keys($zavisi), 'pushToDependsOn je seznam');
        sort($zavisi);
        self::assertSame([3, 4, 5], $zavisi);

        // „ne“ obránce i hráče v řetězu ⇒ obránce skončí jinde, než říkalo pole bez odpovědí řetězu
        while (($otazka = $q->getPendingStandFirm()) !== null) {
            if ($otazka->getPlayerId() !== 2) {
                self::assertSame([], $otazka->getPushToDependsOn(), 'za hráčem v řetězu je volné pole');
            }
            $q = $this->odpovez($q, ['use' => false])->getNewState();
        }
        self::assertNotSame($this->pole($q, 2), [$prvni->getPushTo()?->getX(), $prvni->getPushTo()?->getY()]);
    }

    /**
     * P339 (mutant `nanecisto = true` po přehrání): otázka na Stand Firm přehrává odtlačení nanečisto (pole v dialogu).
     * Po přehrání se musí stav „nanečisto“ vrátit — jinak se v témže tahu AI (jeden resolver) člověka na Stand Firm
     * jeho dalšího hráče už nezeptá a engine za něj rozhodne „drží“ (ř. 8510-8516: volba hráče).
     */
    public function testVTahuAIDruhyBlokNaClovekaSeZeptaZnovu(): void
    {
        $s = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 7, id: 1)
            ->addPlayer(TeamSide::AWAY, 6, 7, skills: [SkillName::StandFirm], id: 2)
            ->addPlayer(TeamSide::HOME, 5, 11, id: 3)
            ->addPlayer(TeamSide::AWAY, 6, 11, skills: [SkillName::StandFirm], id: 4)
            ->withBallOffPitch()
            ->withNoRerolls()->build()
            ->withAiTeam(TeamSide::HOME);
        $tahAi = new ActionResolver(new FixedDiceRoller(array_fill(0, 40, 3)));   // Pushed
        $tahAi->setHumanSides([TeamSide::AWAY]);

        $po = $tahAi->resolve($s, ActionType::BLOCK, ['playerId' => 1, 'targetId' => 2])->getNewState();
        self::assertSame(2, $po->getPendingStandFirm()?->getPlayerId(), 'fixtura: první otázka');
        $po = $tahAi->resolve($po, ActionType::RESOLVE_STAND_FIRM, ['use' => true])->getNewState();
        $po = $tahAi->resolve($po, ActionType::BLOCK, ['playerId' => 3, 'targetId' => 4])->getNewState();

        self::assertSame(4, $po->getPendingStandFirm()?->getPlayerId(), 'druhý hráč se Stand Firm: kouč se musí zeptat');
    }

    /** B&C HOME (5,7) šablonou na ležícího AWAY (6,7); za ním tři hráči se Stand Firm (ř. 7843-7845). */
    private function bncNaLeziciho(): GameState
    {
        $s = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 7, movement: 1, strength: 7, skills: [SkillName::BallAndChain, SkillName::NoHands], id: 1)
            ->addPlayer(TeamSide::AWAY, 6, 7, id: 2)
            ->addPlayer(TeamSide::AWAY, 7, 6, skills: [SkillName::StandFirm], id: 3)
            ->addPlayer(TeamSide::AWAY, 7, 7, skills: [SkillName::StandFirm], id: 4)
            ->addPlayer(TeamSide::AWAY, 7, 8, skills: [SkillName::StandFirm], id: 5)
            ->addPlayer(TeamSide::HOME, 1, 1, id: 9)   // nejednal ⇒ AI bez GFI (P366a)
            ->withBallOffPitch()
            ->build();

        return $s->withPlayer($s->requirePlayer(2)->withState(\App\Enum\PlayerState::PRONE));
    }

    /**
     * LOW 2: B&C odtlačuje ležícího (bez bloku) do řetězu -- hráč kouče-člověka se Stand Firm v řetězu
     * se má rozhodnout sám (ř. 8510-8516 "may choose"); dřív držel bez otázky.
     */
    public function testBallAndChainNaLezicihoSeHraceVRetezuZepta(): void
    {
        $q = $this->resolver(array_fill(0, 20, 3), [TeamSide::AWAY])->resolve($this->bncNaLeziciho(), ActionType::BALL_AND_CHAIN, ['playerId' => 1])->getNewState();
        $otazka = $q->getPendingStandFirm();
        self::assertNotNull($otazka, 'řetěz do hráče se Stand Firm ⇒ otázka');
        self::assertContains($otazka->getPlayerId(), [3, 4, 5]);
        self::assertSame('bnc', $otazka->getKind());
        self::assertNull($otazka->getFace(), 'bez bloku');
        self::assertSame(2, $otazka->getDefenderId());
        self::assertSame([6, 7], $this->pole($q, 2), 'do odpovědi se nic nehne');
        $znovu = GameState::fromArray(Raw::toMap(json_decode(json_encode($q->toArray(), JSON_THROW_ON_ERROR), true, 512, JSON_THROW_ON_ERROR), 'stav z JSONu'));
        self::assertEquals($otazka, $znovu->getPendingStandFirm());

        // ne ⇒ hráč v řetězu odtlačen tam, kam říkala otázka, ležící na jeho pole, B&C následuje
        $kdo = $otazka->getPlayerId();
        $puvodni = $this->pole($q, $kdo);
        $ne = $this->odpovez($q, ['use' => false], [TeamSide::AWAY])->getNewState();
        self::assertNull($ne->getPendingStandFirm());
        self::assertNotNull($otazka->getPushTo());
        self::assertSame([$otazka->getPushTo()->getX(), $otazka->getPushTo()->getY()], $this->pole($ne, $kdo));
        self::assertSame($puvodni, $this->pole($ne, 2));
        self::assertSame([6, 7], $this->pole($ne, 1));
        self::assertTrue($ne->requirePlayer(1)->hasActed());

        // ano u všech ⇒ nikdo se nehne ("neither player moves")
        $s = $q;
        while ($s->getPendingStandFirm() !== null) {
            $s = $this->odpovez($s, ['use' => true], [TeamSide::AWAY])->getNewState();
        }
        self::assertSame([6, 7], $this->pole($s, 2));
        foreach ([3 => [7, 6], 4 => [7, 7], 5 => [7, 8]] as $id => $pole) {
            self::assertSame($pole, $this->pole($s, $id));
        }
        self::assertSame([5, 7], $this->pole($s, 1));
    }

    public function testBallAndChainNaLezicihoAIVRetezuSeNeptaADrzi(): void
    {
        $s = $this->resolver(array_fill(0, 20, 3), [])->resolve($this->bncNaLeziciho(), ActionType::BALL_AND_CHAIN, ['playerId' => 1])->getNewState();

        self::assertNull($s->getPendingStandFirm());
        self::assertSame([6, 7], $this->pole($s, 2));
    }

    /**
     * LOW 3: B&C s pohybem 3 (ř. 7829-7833: pohyb po krocích šablonou). Odpověď v kroku 0 nesmí krok zopakovat ani
     * přeskočit. P366b: blok B&C je běžný čekající blok s krokem (`PendingBlockDTO::getBncKrok`) — ano ⇒ B&C stojí
     * a krok 1 vede znovu do téhož hráče (blok v kroku 1); ne ⇒ obránce na (7,6), B&C následuje na (6,7), krok 1 na
     * (7,7), krok 2 do obránce ⇒ blok v kroku 2.
     */
    public function testBallAndChainSPohybem3PokracujeDalsimKrokem(): void
    {
        $s = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 7, movement: 3, strength: 7, skills: [SkillName::BallAndChain, SkillName::NoHands], id: 1)
            ->addPlayer(TeamSide::AWAY, 6, 7, skills: [SkillName::StandFirm], id: 2)
            ->addPlayer(TeamSide::HOME, 1, 1, id: 9)   // nejednal ⇒ AI bez GFI (P366a)
            ->withBallOffPitch()
            ->build();
        $q = $this->bncKOtazce($s, [TeamSide::AWAY], 40);
        self::assertNotNull($q->getPendingStandFirm());
        self::assertSame(0, $q->getPendingBlock()?->getBncKrok());

        $ano = $this->resolver(array_fill(0, 40, 3), [TeamSide::AWAY])->resolve($q, ActionType::RESOLVE_STAND_FIRM, ['use' => true]);
        self::assertSame(1, $ano->getNewState()->getPendingBlock()?->getBncKrok(), 'krok 1 znovu do téhož hráče');
        self::assertSame([5, 7], $this->pole($ano->getNewState(), 1));
        self::assertSame([6, 7], $this->pole($ano->getNewState(), 2));
        self::assertSame([], array_filter($ano->getEvents(), static fn($e) => $e->getType() === 'ball_and_chain_move' && $e->getData()['from'] !== '(5,7)'));

        $ne = $this->resolver(array_fill(0, 40, 3), [TeamSide::AWAY])->resolve($q, ActionType::RESOLVE_STAND_FIRM, ['use' => false]);
        $po = $ne->getNewState();
        self::assertSame(2, $po->getPendingBlock()?->getBncKrok());
        self::assertSame([7, 6], $this->pole($po, 2));
        self::assertSame([7, 7], $this->pole($po, 1), 'follow-up na (6,7), krok 1 na (7,7)');
        $pohyby = array_values(array_map(
            static fn($e) => Raw::string($e->getData(), 'from') . '>' . Raw::string($e->getData(), 'to'),
            array_filter($ne->getEvents(), static fn($e) => $e->getType() === 'ball_and_chain_move'),
        ));
        self::assertSame(['(6,7)>(7,7)', '(7,7)>(7,6)'], $pohyby, 'krok 1 a 2, nic dvakrát');
    }

    /** LOW 7 (parita s C++ P201 (4) SKILL_USED StandFirm): záznam říká, proč obránce zůstal stát. */
    public function testUdalostStandFirmJenKdyzHoHracPouzije(): void
    {
        $q = $this->zvolKostku($this->stav())->getNewState();
        self::assertSame([2], $this->standFirmUdalosti($this->odpovez($q, ['use' => true])->getEvents()), 'člověk ano');
        self::assertSame([], $this->standFirmUdalosti($this->odpovez($q, ['use' => false])->getEvents()), 'člověk ne');

        $ai = $this->zvolKostku($this->stav(), lide: [TeamSide::HOME]);
        self::assertSame([2], $this->standFirmUdalosti($ai->getEvents()), 'AI ho použije');

        $s = $this->stav();
        $zakoreneny = $this->zvolKostku($s->withPlayer($s->requirePlayer(2)->withRooted(true)), lide: [TeamSide::HOME]);
        self::assertSame([], $this->standFirmUdalosti($zakoreneny->getEvents()), 'zakořeněný není Stand Firm');

        $r = $this->resolver(array_fill(0, 20, 3), [TeamSide::HOME]);
        $bnc = $r->resolve($this->bnc(), ActionType::BALL_AND_CHAIN, ['playerId' => 1]);
        // 12. 12. 2026: kouč-člověk napřed natočí šablonu (vezme doporučení AI)
        $smer = $bnc->getNewState()->getPendingVolba();
        self::assertNotNull($smer);
        $bnc = $r->resolve($bnc->getNewState(), ActionType::RESOLVE_VOLBA, ['use' => true] + ($smer->getSuggested() ?? []));
        // P320: silnější B&C kouče-člověka volí kostku sám (ř. 633-634, 7819-7822); P366b: dialog běžného bloku
        self::assertNotNull($bnc->getNewState()->getPendingBlock());
        $bnc = $r->resolve($bnc->getNewState(), ActionType::CHOOSE_BLOCK_DIE, ['faceIndex' => 0]);
        self::assertSame([2], $this->standFirmUdalosti($bnc->getEvents()), 'i proti B&C');
    }
}
