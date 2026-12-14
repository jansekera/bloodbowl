<?php

declare(strict_types=1);

namespace App\Tests\Engine;

use App\DTO\ActionResult;
use App\DTO\GameState;
use App\DTO\MatchPlayerDTO;
use App\DTO\PendingGrabDTO;
use App\Enum\BlockDiceFace;
use App\Enum\PlayerState;
use App\Service\GameOrchestrator;
use App\AI\AICoachInterface;
use App\Engine\ActionResolver;
use App\Engine\FixedDiceRoller;
use App\Enum\ActionType;
use App\Enum\SkillName;
use App\Enum\TeamSide;
use PHPUnit\Framework\TestCase;

/**
 * P224 — PARITA S C++ P222: webová hra se kouče-člověka ptá, jestli útočník použije Grab.
 *
 * `rules_bb2016.txt` ř. 8147-8154 (Grab): "only while making a Block Action, if his block results
 * in a push back he **may** choose **any empty square adjacent to his opponent** … When making a
 * Block or Blitz Action, Grab and Side Step will cancel each other out … Grab will not work if
 * there are no empty adjacent squares." Ball & Chain ř. 7829-7831: Grab "as if a Block Action was
 * being used with his blocks". Skill je volba (ř. 1820 "Skill use is not mandatory.").
 * Ptá se jen kouče-člověka (interaktivní kostky); AI se neptá a její chování se nemění.
 */
final class GrabKoucTest extends TestCase
{
    /** @param list<int> $kostky */
    private function resolver(array $kostky, bool $clovek = true): ActionResolver
    {
        $r = new ActionResolver(new FixedDiceRoller($kostky));
        $r->setInteractiveBlocks($clovek);

        return $r;
    }

    /**
     * Útočník (5,7) → obránce (6,7); okolí obránce prázdné.
     *
     * @param list<SkillName> $utocnik
     * @param list<SkillName> $obrance
     */
    private function stav(array $utocnik = [SkillName::Grab], array $obrance = []): GameState
    {
        return (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 7, skills: $utocnik, id: 1)
            ->addPlayer(TeamSide::AWAY, 6, 7, skills: $obrance, id: 2)
            ->withBallOffPitch()
            ->build();
    }

    /**
     * Hodí blok (výchozí 1 kostka = Pushed) a člověk zvolí první kostku.
     *
     * @param list<int> $kostky
     * @param array<string, mixed> $navic další parametry volby kostky (klient je může poslat cokoli)
     */
    private function zvolKostku(GameState $stav, ActionType $akce = ActionType::BLOCK, array $kostky = [3], array $navic = []): ActionResult
    {
        $hod = $this->resolver($kostky)->resolve($stav, $akce, ['playerId' => 1, 'targetId' => 2]);
        self::assertNotNull($hod->getNewState()->getPendingBlock(), 'fixtura: čeká volba kostky');

        return $this->resolver([3, 3, 3, 3, 3, 3])->resolve($hod->getNewState(), ActionType::CHOOSE_BLOCK_DIE, ['faceIndex' => 0] + $navic);
    }

    /** @return array{0: int, 1: int} */
    private function pole(ActionResult $r, int $id): array
    {
        $p = $r->getNewState()->requirePlayer($id)->requirePosition();

        return [$p->getX(), $p->getY()];
    }

    public function testClovekSeNaGrabZeptaAObranceZatimStojiNaMiste(): void
    {
        $r = $this->zvolKostku($this->stav());

        $otazka = $r->getNewState()->getPendingGrab();
        self::assertNotNull($otazka, 'Pushed + Grab + volné pole ⇒ otázka');
        self::assertSame([6, 7], $this->pole($r, 2), 'do odpovědi se neodtlačuje');
        self::assertSame(
            ['5,6', '5,8', '6,6', '6,8', '7,6', '7,7', '7,8'],
            array_map(static fn($p) => $p->getX() . ',' . $p->getY(), $otazka->getSquares()),
            'ř. 8149-8150: libovolné volné pole vedle obránce',
        );
        self::assertSame([ActionType::RESOLVE_GRAB->value], array_column((PravidlaHry::nove())->getAvailableActions($r->getNewState()), 'type'));
        // P339: akce do odpovědi neskončila — útočník ještě nejednal (web by ho jinak zašedil, `PitchRenderer`)
        self::assertFalse($r->getNewState()->requirePlayer(1)->hasActed(), 'útočník dohrál dřív, než odpověděl');
    }

    public function testNeDaStandardniOdtlaceni(): void
    {
        $q = $this->zvolKostku($this->stav())->getNewState();
        $r = $this->resolver([3, 3, 3])->resolve($q, ActionType::RESOLVE_GRAB, ['use' => false]);

        self::assertNull($r->getNewState()->getPendingGrab());
        self::assertNull($r->getNewState()->getPendingBlock());
        self::assertSame(7, $this->pole($r, 2)[0], 'běžné odtlačení = jedno ze tří polí za obráncem (7,6..8)');
    }

    public function testAnoSVybranymPolemOdtlaciTam(): void
    {
        $q = $this->zvolKostku($this->stav())->getNewState();
        $r = $this->resolver([3, 3, 3])->resolve($q, ActionType::RESOLVE_GRAB, ['use' => true, 'x' => 6, 'y' => 6]);

        self::assertSame([6, 6], $this->pole($r, 2), 'kouč vybral pole mimo diagram odtlačení');
        self::assertNull($r->getNewState()->getPendingGrab());
    }

    public function testAnoBezPoleNeboSPolemMimoNabidkuSeOdmitne(): void
    {
        $q = $this->zvolKostku($this->stav())->getNewState();
        $engine = PravidlaHry::nove();

        self::assertNotSame([], $engine->validate($q, ActionType::RESOLVE_GRAB, ['use' => true]), 'ano bez pole');
        self::assertNotSame([], $engine->validate($q, ActionType::RESOLVE_GRAB, ['use' => true, 'x' => 5, 'y' => 7]), 'pole útočníka není volné');
        self::assertNotSame([], $engine->validate($q, ActionType::RESOLVE_GRAB, ['use' => true, 'x' => 9, 'y' => 9]), 'pole daleko od obránce');
        self::assertSame([], $engine->validate($q, ActionType::RESOLVE_GRAB, ['use' => true, 'x' => 6, 'y' => 8]));
        self::assertNotSame([], $engine->validate($q, ActionType::END_TURN, []), 'dokud kouč neodpoví, nic jiného nejde');
    }

    public function testVBlitzuSeNeptaGrabNeplati(): void
    {
        // ř. 8148 "only while making a Block Action"
        $r = $this->zvolKostku($this->stav(), ActionType::BLITZ);

        self::assertNull($r->getNewState()->getPendingGrab());
    }

    public function testBezVolnehoPoleSeNeptaGrabNefunguje(): void
    {
        // ř. 8153-8154 "Grab will not work if there are no empty adjacent squares" -- okolí obránce
        // (kromě útočníka) plné hráčů útočníkova týmu.
        $b = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 7, skills: [SkillName::Grab], id: 1)
            ->addPlayer(TeamSide::AWAY, 6, 7, id: 2)
            ->withBallOffPitch();
        $id = 10;
        foreach ([[5, 6], [5, 8], [6, 6], [6, 8], [7, 6], [7, 7], [7, 8]] as [$x, $y]) {
            $b = $b->addPlayer(TeamSide::HOME, $x, $y, id: $id++);
        }
        $r = $this->zvolKostku($b->build(), kostky: [3, 3, 3]); // 7 asistencí ⇒ 3 kostky

        self::assertNull($r->getNewState()->getPendingGrab());
    }

    public function testProtiSideStepSeNepta(): void
    {
        // ř. 8151-8153 Grab a Side Step se ruší ⇒ útočník nic nevybírá
        $r = $this->zvolKostku($this->stav(obrance: [SkillName::SideStep]));

        self::assertNull($r->getNewState()->getPendingGrab());
    }

    public function testBezGrabuSeNepta(): void
    {
        $r = $this->zvolKostku($this->stav(utocnik: []));

        self::assertNull($r->getNewState()->getPendingGrab());
    }

    public function testKdyzKostkaNeodtlacujeSeNepta(): void
    {
        // Attacker Down (1)
        $r = $this->zvolKostku($this->stav(), kostky: [1]);

        self::assertNull($r->getNewState()->getPendingGrab());
    }

    public function testAISeNeptaAGrabPlatiAutomaticky(): void
    {
        // Neinteraktivní blok (tah AI): beze změny — otázka nevznikne, blok doběhne celý.
        $r = $this->resolver([3, 3, 3, 3], clovek: false)
            ->resolve($this->stav(), ActionType::BLOCK, ['playerId' => 1, 'targetId' => 2]);

        self::assertNull($r->getNewState()->getPendingGrab());
        self::assertNull($r->getNewState()->getPendingBlock());
        self::assertNotSame([6, 7], $this->pole($r, 2), 'obránce odtlačen');
    }

    public function testBallAndChainSeKouceZeptaAAnoOdtlaciNaZvolenePole(): void
    {
        $b = fn(): GameState => (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 7, movement: 1, strength: 7, skills: [SkillName::BallAndChain, SkillName::NoHands, SkillName::Grab], id: 1)
            ->addPlayer(TeamSide::AWAY, 6, 7, id: 2)
            ->addPlayer(TeamSide::HOME, 7, 6, id: 3)
            ->addPlayer(TeamSide::HOME, 7, 7, id: 4)
            ->addPlayer(TeamSide::HOME, 7, 8, id: 5)
            ->withBallOffPitch()
            ->build();

        // D6 3 = rovně na (6,7); kostky bloku 3 = Pushed
        $q = $this->resolver(array_fill(0, 20, 3))->resolve($b(), ActionType::BALL_AND_CHAIN, ['playerId' => 1]);
        // P366b: blok B&C = běžný čekající blok ⇒ kouč-člověk napřed vybere kostku (dialog bloku), pak Grab / Stand Firm
        $q = $this->resolver(array_fill(0, 20, 3))->resolve($q->getNewState(), ActionType::CHOOSE_BLOCK_DIE, ['faceIndex' => 0]);
        self::assertNotNull($q->getNewState()->getPendingGrab(), 'B&C blok s Grabem ⇒ otázka');
        self::assertSame([6, 7], $this->pole($q, 2));
        self::assertSame([5, 7], $this->pole($q, 1), 'B&C zatím nepostoupil');
        self::assertFalse($q->getNewState()->requirePlayer(1)->hasActed(), 'akce ještě neskončila');

        // (5,6): pole, které automatický Grab (nejvíc zón, pak ke kraji: (6,6)) nevybere ⇒ test
        //   spadne, kdyby se kouč-ova volba zahodila
        $r = $this->resolver(array_fill(0, 20, 3))->resolve($q->getNewState(), ActionType::RESOLVE_GRAB, ['use' => true, 'x' => 5, 'y' => 6]);
        self::assertSame([5, 6], $this->pole($r, 2));
        self::assertSame([6, 7], $this->pole($r, 1), 'povinný follow-up');
        self::assertTrue($r->getNewState()->requirePlayer(1)->hasActed());
        self::assertNull($r->getNewState()->getPendingGrab());

        $ne = $this->resolver(array_fill(0, 20, 3))->resolve($q->getNewState(), ActionType::RESOLVE_GRAB, ['use' => false]);
        self::assertSame(7, $this->pole($ne, 2)[0], 'bez Grabu řetěz za obráncem');
    }

    public function testBallAndChainAISeNepta(): void
    {
        $s = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 7, movement: 1, strength: 7, skills: [SkillName::BallAndChain, SkillName::NoHands, SkillName::Grab], id: 1)
            ->addPlayer(TeamSide::AWAY, 6, 7, id: 2)
            ->withBallOffPitch()
            ->build();
        $r = $this->resolver(array_fill(0, 20, 3), clovek: false)->resolve($s, ActionType::BALL_AND_CHAIN, ['playerId' => 1]);

        self::assertNull($r->getNewState()->getPendingGrab());
    }

    public function testAutomatickyGrabVybiraJinePoleNezKouc(): void
    {
        // Pozitivní kontrola k testům výš: AI/automatický Grab na prázdném poli vybere (5,6),
        // kouč volí (6,6) ⇒ volba se opravdu čte (zahozená volba by dala (5,6) nebo x=7).
        $auto = $this->resolver([3, 3, 3, 3], clovek: false)->resolve($this->stav(), ActionType::BLOCK, ['playerId' => 1, 'targetId' => 2]);
        self::assertSame([5, 6], $this->pole($auto, 2));
    }

    public function testKlientNemuzeOtazkuObejitParametremGrabVolba(): void
    {
        // M1: `grabVolba` je vnitřní argument; v parametrech akce se ignoruje (dřív by otázku
        // přeskočil, nebo `true`/pole způsobilo TypeError).
        foreach ([true, false, ['x' => 6, 'y' => 6], 'x'] as $podvrh) {
            $r = $this->zvolKostku($this->stav(), navic: ['grabVolba' => $podvrh]);
            self::assertNotNull($r->getNewState()->getPendingGrab(), 'otázka se položí i s podvrženým grabVolba');
            self::assertSame([6, 7], $this->pole($r, 2));
        }
    }

    public function testStandFirmObranceBezOtazky(): void
    {
        // Stand Firm soupeře odtlačení zastaví ⇒ Grab nemá co volit
        $r = $this->zvolKostku($this->stav(obrance: [SkillName::StandFirm]));
        self::assertNull($r->getNewState()->getPendingGrab());
        self::assertSame([6, 7], $this->pole($r, 2));
    }

    public function testZakorenenyObranceBezOtazky(): void
    {
        $s = $this->stav();
        $s = $s->withPlayer($s->requirePlayer(2)->withRooted(true));
        $r = $this->zvolKostku($s);
        self::assertNull($r->getNewState()->getPendingGrab());
    }

    public function testDefenderDownAStumblesSeTakeNepta(): void
    {
        foreach ([6 => BlockDiceFace::DEFENDER_DOWN, 5 => BlockDiceFace::DEFENDER_STUMBLES] as $kostka => $strana) {
            $r = $this->zvolKostku($this->stav(), kostky: [$kostka]);
            self::assertNotNull($r->getNewState()->getPendingGrab(), $strana->value . ' odtlačuje ⇒ otázka');
        }
        // Stumbles proti Dodge pořád odtlačuje
        $r = $this->zvolKostku($this->stav(obrance: [SkillName::Dodge]), kostky: [5]);
        self::assertNotNull($r->getNewState()->getPendingGrab());
    }

    public function testDefenderDownSGrabemObrancePadneNaZvolenemPoli(): void
    {
        $q = $this->zvolKostku($this->stav(), kostky: [6])->getNewState();
        $r = $this->resolver([3, 3, 3, 3, 3, 3])->resolve($q, ActionType::RESOLVE_GRAB, ['use' => true, 'x' => 6, 'y' => 8]);

        self::assertSame([6, 8], $this->pole($r, 2));
        self::assertSame(PlayerState::PRONE, $r->getNewState()->requirePlayer(2)->getState());
    }

    public function testBothDownSeNepta(): void
    {
        // Both Down (2) neodtlačuje
        $r = $this->zvolKostku($this->stav(), kostky: [2]);
        self::assertNull($r->getNewState()->getPendingGrab());
    }

    public function testFollowUpSeVoliAzSOdpovediNeSKostkou(): void
    {
        // M5: kostka poslaná s followUp=false (BlockDiceModal) se při otázce ignoruje;
        // pravidla ř. 608-611: nejdřív odtlačení, pak follow-up ⇒ rozhoduje odpověď.
        $q = $this->zvolKostku($this->stav(), navic: ['followUp' => false])->getNewState();
        $slede = $this->resolver([3, 3, 3])->resolve($q, ActionType::RESOLVE_GRAB, ['use' => false, 'followUp' => true]);
        self::assertSame([6, 7], $this->pole($slede, 1), 'follow-up z odpovědi');

        $neslede = $this->resolver([3, 3, 3])->resolve($q, ActionType::RESOLVE_GRAB, ['use' => true, 'x' => 6, 'y' => 6, 'followUp' => false]);
        self::assertSame([5, 7], $this->pole($neslede, 1), 'followUp=false z odpovědi zachován');
        self::assertSame([6, 6], $this->pole($neslede, 2));
    }

    public function testBlokBezOtazkyBeriFollowUpZKostky(): void
    {
        // beze změny: bez Grabu se followUp posílá s kostkou
        $r = $this->zvolKostku($this->stav(utocnik: []), navic: ['followUp' => false]);
        self::assertSame([5, 7], $this->pole($r, 1));
    }

    public function testOdpovedPouzeSeSkutecnymBoolem(): void
    {
        $q = $this->zvolKostku($this->stav())->getNewState();
        $e = PravidlaHry::nove();
        foreach (['abc', 'true', 1, 0, '', null] as $podvrh) {
            self::assertNotSame([], $e->validate($q, ActionType::RESOLVE_GRAB, ['use' => $podvrh]), 'use=' . var_export($podvrh, true));
        }
        self::assertNotSame([], $e->validate($q, ActionType::RESOLVE_GRAB, ['use' => false, 'followUp' => 'ano']));
        self::assertNotSame([], $e->validate($q, ActionType::RESOLVE_GRAB, ['use' => true, 'x' => '6', 'y' => '8']), 'souřadnice jako text');
        self::assertSame([], $e->validate($q, ActionType::RESOLVE_GRAB, ['use' => false]));
        self::assertSame([], $e->validate($q, ActionType::RESOLVE_GRAB, ['use' => false, 'followUp' => true]));
    }

    public function testPendingGrabProjdeToArrayFromArray(): void
    {
        $blok = $this->zvolKostku($this->stav())->getNewState();
        $znovu = GameState::fromArray($blok->toArray())->getPendingGrab();
        self::assertEquals($blok->getPendingGrab(), $znovu);
        self::assertNotNull($znovu);
        self::assertSame('block', $znovu->getKind());

        $bnc = new PendingGrabDTO('bnc', 1, 2, [new \App\ValueObject\Position(5, 6)], faceIndex: 1);
        self::assertEquals($bnc, PendingGrabDTO::fromArray($bnc->toArray()));
        self::assertNull(GameState::fromArray($this->stav()->toArray())->getPendingGrab());
    }

    public function testOrchestratorSPendingGrabVratiHnedAKoucCekaNaOdpoved(): void
    {
        $dice = new FixedDiceRoller([3]);
        $o = new GameOrchestrator(PravidlaHry::nove(), $dice, self::createStub(AICoachInterface::class));
        $hod = $o->executeAction($this->stav(), ActionType::BLOCK, ['playerId' => 1, 'targetId' => 2]);
        $r = $o->executeAction($hod['state'], ActionType::CHOOSE_BLOCK_DIE, ['faceIndex' => 0]);

        self::assertNotNull($r['state']->getPendingGrab());
        self::assertFalse($r['isTurnover']);
        self::assertSame(TeamSide::HOME, $r['state']->getActiveTeam());
        self::assertSame([ActionType::RESOLVE_GRAB->value], array_column((PravidlaHry::nove())->getAvailableActions($r['state']), 'type'));
        $this->expectException(\App\Exception\ValidationException::class);
        $o->executeAction($r['state'], ActionType::END_TURN, []);
    }

    public function testStandFirmVlastnihoTymuBncProtiVlastnimuGrabOtazku(): void
    {
        // L1: Stand Firm drží pole jen proti SOUPEŘI (ř. 1824-1825) -- B&C blokující vlastního
        // hráče se Stand Firm ho odtlačí. Vlastní hráči na všech čtyřech stranách, ať se šablona
        // (natočení volí kouč) vždycky trefí do některého z nich.
        // Změněno 30.10.2026 (uživatel: Grab jen proti soupeři, ř. 8146-8150 "his opponent") -- dřív
        // test četl odtlačení z otázky na Grab; proti spoluhráči se na Grab už neptá, takže
        // odtlačení se čte z toho, že B&C následoval (pole se uvolnilo).
        $s = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 7, movement: 1, strength: 7, skills: [SkillName::BallAndChain, SkillName::NoHands, SkillName::Grab], id: 1)
            ->addPlayer(TeamSide::HOME, 6, 7, skills: [SkillName::StandFirm], id: 2)
            ->addPlayer(TeamSide::HOME, 4, 7, skills: [SkillName::StandFirm], id: 3)
            ->addPlayer(TeamSide::HOME, 5, 6, skills: [SkillName::StandFirm], id: 4)
            ->addPlayer(TeamSide::HOME, 5, 8, skills: [SkillName::StandFirm], id: 5)
            ->withBallOffPitch()
            ->build();
        $r = $this->resolver(array_fill(0, 20, 3))->resolve($s, ActionType::BALL_AND_CHAIN, ['playerId' => 1]);
        // P366b: blok B&C = běžný čekající blok ⇒ kouč-člověk napřed vybere kostku (dialog bloku), pak Grab / Stand Firm
        $r = $this->resolver(array_fill(0, 20, 3))->resolve($r->getNewState(), ActionType::CHOOSE_BLOCK_DIE, ['faceIndex' => 0]);
        self::assertNull($r->getNewState()->getPendingGrab(), 'Grab proti spoluhráči se nenabízí');
        self::assertNull($r->getNewState()->getPendingStandFirm(), 'Stand Firm proti vlastnímu B&C nedrží');
        self::assertNotSame([5, 7], $this->pole($r, 1), 'spoluhráč odtlačen ⇒ B&C následoval');
    }
}
