<?php

declare(strict_types=1);

namespace App\Tests\Engine;

use App\DTO\ActionResult;
use App\DTO\GameState;
use App\DTO\TeamStateDTO;
use App\Engine\ActionResolver;
use App\Engine\FixedDiceRoller;
use App\Engine\PilingOn;
use App\Enum\ActionType;
use App\Enum\PlayerState;
use App\Enum\SkillName;
use App\Enum\TeamSide;
use PHPUnit\Framework\TestCase;

/**
 * P310 (uživatel 24.11.2026: „1 vše, 2 ano, 3 ano“ + „piling on dává našeho hráče na zem - cíl pro faul“) — Piling On,
 * `rules_bb2016.txt` ř. 8361-8371: "The player may use this skill after they have made a block as part a Block or
 * Blitz action, but only if they are currently standing adjacent to the victim and the victim was Knocked Down. You
 * can use a team re-roll to re-roll the Armour roll or Injury roll. Then the Piling On player is Placed Prone in their
 * own square - no Armour roll is made for them, and this does not cause a turnover unless the Piling On player is
 * carrying the ball. ... If a player with the Loner skill wishes to use Piling On, roll a D6. On a 1-3, the team
 * re-roll is spent, but they remain standing and cannot re-roll the Armour or Injury roll."
 *
 * Dřív PHP Piling On použil vždy, bez přehozu, bez Loneru a sousedství a házel znovu brnění i zranění. Parita s C++
 * `engine/tests/test_p310_piling_on.cpp`. Kostka bloku: 1 lebka · 2 Both Down · 3-4 Pushed · 5 Stumbles · 6 Down.
 */
final class PilingOnTest extends TestCase
{
    /**
     * Útočník HOME (5,5) s Block + Piling On vedle obránce AWAY (6,5); míč drží soupeř daleko (AI smí přehoz utratit).
     *
     * @param list<SkillName> $navic
     */
    private function stav(int $prehozy = 1, array $navic = [], int $avUtocnika = 8, bool $prehozPouzit = false): GameState
    {
        $home = TeamStateDTO::create(1, 'Home', 'Human', TeamSide::HOME, $prehozy);
        if ($prehozPouzit === true) {
            $home = $home->withRerollUsed(false);
        }

        return (new GameStateBuilder())
            ->withHomeTeam($home)
            ->addPlayer(TeamSide::HOME, 5, 5, armour: $avUtocnika, skills: [SkillName::Block, SkillName::PilingOn, ...$navic], id: 1)
            ->addPlayer(TeamSide::AWAY, 6, 5, id: 2)
            ->addPlayer(TeamSide::AWAY, 20, 2, id: 3)
            ->withBallCarried(3)
            ->build();
    }

    /** @param list<int> $kostky */
    private function ai(GameState $s, array $kostky): ActionResult
    {
        return (new ActionResolver(new FixedDiceRoller($kostky)))->resolve($s, ActionType::BLOCK, ['playerId' => 1, 'targetId' => 2]);
    }

    /** @param list<int> $kostky */
    private function clovek(array $kostky): ActionResolver
    {
        $r = new ActionResolver(new FixedDiceRoller($kostky));
        $r->setInteractiveBlocks(true);
        $r->setHumanSides([TeamSide::HOME]);

        return $r;
    }

    /**
     * Kouč-člověk zablokuje a vybere první kostku; `$kostky` = kostka bloku, pak hody po výběru.
     *
     * @param list<int> $kostky
     */
    private function clovekBlok(GameState $s, array $kostky): ActionResult
    {
        $hod = $this->clovek([$kostky[0]])->resolve($s, ActionType::BLOCK, ['playerId' => 1, 'targetId' => 2]);
        $kostky = array_slice($kostky, 1);
        self::assertNotNull($hod->getNewState()->getPendingBlock(), 'fixtura: čeká volba kostky');

        return $this->clovek($kostky)->resolve($hod->getNewState(), ActionType::CHOOSE_BLOCK_DIE, ['faceIndex' => 0]);
    }

    /**
     * Co Piling On přehodil (ř. 8364-8365 „re-roll the Armour roll or Injury roll“) — z události `piling_on`.
     *
     * @return list<mixed>
     */
    private function prehozeno(ActionResult $r): array
    {
        return array_values(array_map(
            static fn($e): mixed => $e->getData()['rerollType'] ?? null,
            array_filter($r->getEvents(), static fn($e): bool => $e->getType() === 'piling_on'),
        ));
    }

    // ── kouč-člověk (otázka 3: „ano“) ──

    public function testClovekBrneniVydrzeloOtazka(): void
    {
        $s = $this->clovekBlok($this->stav(), [2, 1, 1])->getNewState();   // Both Down, brnění 1+1 drží

        $q = $s->getPendingPilingOn();
        self::assertNotNull($q);
        self::assertSame(1, $q->getPlayerId());
        self::assertSame(2, $q->getDefenderId());
        self::assertTrue($q->isArmour());
        self::assertSame([ActionType::RESOLVE_PILING_ON->value], array_column((PravidlaHry::nove())->getAvailableActions($s), 'type'));
        self::assertNotSame([], (PravidlaHry::nove())->validate($s, ActionType::END_TURN, []), 'bez odpovědi nic jiného');
        self::assertNotSame([], (PravidlaHry::nove())->validate($s, ActionType::RESOLVE_PILING_ON, ['use' => 1]), 'use musí být bool');
    }

    public function testClovekAnoPrehodiBrneniALehne(): void
    {
        $q = $this->clovekBlok($this->stav(), [2, 1, 1])->getNewState();
        $r = $this->clovek([6, 6, 4, 4])->resolve($q, ActionType::RESOLVE_PILING_ON, ['use' => true]);   // přehoz 12, KO
        $s = $r->getNewState();

        self::assertNull($s->getPendingPilingOn());
        self::assertFalse($r->isTurnover());
        self::assertSame(PlayerState::KO, $s->requirePlayer(2)->getState());
        self::assertSame(PlayerState::PRONE, $s->requirePlayer(1)->getState());
        self::assertSame(0, $s->getTeamState(TeamSide::HOME)->getRerolls());
        self::assertFalse($s->canUseTeamReroll(TeamSide::HOME));
        self::assertSame(['armour'], $this->prehozeno($r), 'přehozeno brnění');
    }

    public function testClovekNeNicSeNeprehodi(): void
    {
        $q = $this->clovekBlok($this->stav(), [2, 1, 1])->getNewState();
        $s = $this->clovek([])->resolve($q, ActionType::RESOLVE_PILING_ON, ['use' => false])->getNewState();

        self::assertSame(PlayerState::STANDING, $s->requirePlayer(1)->getState());
        self::assertSame(PlayerState::PRONE, $s->requirePlayer(2)->getState());
        self::assertSame(1, $s->getTeamState(TeamSide::HOME)->getRerolls());
    }

    public function testClovekStunnedPrehodiZraneni(): void
    {
        $q = $this->clovekBlok($this->stav(), [2, 6, 6, 1, 1])->getNewState();   // brnění padlo, zranění 2 = Stunned
        self::assertFalse($q->getPendingPilingOn()?->isArmour() ?? true, 'otázka na zranění');
        $r = $this->clovek([4, 4])->resolve($q, ActionType::RESOLVE_PILING_ON, ['use' => true]);
        $s = $r->getNewState();

        self::assertSame(['injury'], $this->prehozeno($r), 'přehozeno zranění');
        self::assertSame(PlayerState::KO, $s->requirePlayer(2)->getState());
        self::assertSame(PlayerState::PRONE, $s->requirePlayer(1)->getState());
    }

    /** „re-roll the Armour roll OR Injury roll“: po přehozeném brnění se Stunned znovu nepřehazuje. */
    public function testJedenPrehozBrneniPakStunnedUzNe(): void
    {
        $q = $this->clovekBlok($this->stav(2), [2, 1, 1])->getNewState();
        $s = $this->clovek([6, 6, 1, 1])->resolve($q, ActionType::RESOLVE_PILING_ON, ['use' => true])->getNewState();

        self::assertNull($s->getPendingPilingOn());
        self::assertSame(PlayerState::STUNNED, $s->requirePlayer(2)->getState());
        self::assertSame(1, $s->getTeamState(TeamSide::HOME)->getRerolls());
    }

    public function testBezPrehozuSeNepta(): void
    {
        $s = $this->clovekBlok($this->stav(0), [2, 1, 1])->getNewState();
        self::assertNull($s->getPendingPilingOn());
        self::assertSame(PlayerState::STANDING, $s->requirePlayer(1)->getState());
    }

    public function testPrehozVTahuUzPouzitSeNepta(): void
    {
        $s = $this->clovekBlok($this->stav(2, prehozPouzit: true), [2, 1, 1])->getNewState();
        self::assertNull($s->getPendingPilingOn());
    }

    /** „standing adjacent to the victim“: Defender Down bez follow-upu ⇒ obránce o pole dál. */
    public function testBezFollowUpuNesousediNepta(): void
    {
        $hod = $this->clovek([6])->resolve($this->stav(), ActionType::BLOCK, ['playerId' => 1, 'targetId' => 2]);
        $s = $this->clovek([1, 1])->resolve($hod->getNewState(), ActionType::CHOOSE_BLOCK_DIE, ['faceIndex' => 0, 'followUp' => false])->getNewState();

        self::assertSame(7, $s->requirePlayer(2)->requirePosition()->getX());
        self::assertNull($s->getPendingPilingOn());
        self::assertSame(PlayerState::STANDING, $s->requirePlayer(1)->getState());
    }

    /** Loner 1-3: „the team re-roll is spent, but they remain standing and cannot re-roll“. */
    public function testLonerNeuspechPrehozPropadneStojiDal(): void
    {
        $q = $this->clovekBlok($this->stav(navic: [SkillName::Loner]), [2, 1, 1])->getNewState();
        $s = $this->clovek([3])->resolve($q, ActionType::RESOLVE_PILING_ON, ['use' => true])->getNewState();

        self::assertSame(0, $s->getTeamState(TeamSide::HOME)->getRerolls());
        self::assertSame(PlayerState::STANDING, $s->requirePlayer(1)->getState());
        self::assertSame(PlayerState::PRONE, $s->requirePlayer(2)->getState());
    }

    /** „does not cause a turnover unless the Piling On player is carrying the ball“. */
    public function testNosicLehneTurnover(): void
    {
        $s0 = $this->stav();
        $s0 = $s0->withBall(\App\DTO\BallState::carried($s0->requirePlayer(1)->requirePosition(), 1));
        $q = $this->clovekBlok($s0, [2, 1, 1])->getNewState();
        $r = $this->clovek([1, 1, 1, 1, 1, 1])->resolve($q, ActionType::RESOLVE_PILING_ON, ['use' => true]);

        self::assertTrue($r->isTurnover());
        self::assertSame(PlayerState::PRONE, $r->getNewState()->requirePlayer(1)->getState());
        self::assertNotSame(1, $r->getNewState()->getBall()->getCarrierId());
    }

    /**
     * Multiple Block: „To have the option to throw the second block the player must still be on his feet after the
     * first block“ (ř. 8305-8306). Piling On po prvním bloku útočníka položí (ř. 8366-8368, bez turnoveru) ⇒ druhý blok
     * už nehodí. MB je bez follow-upu, takže vedle oběti útočník zůstane jen po Both Down (obránce padá na místě) nebo
     * u Stand Firm. Útočník ST3 s Block proti 3+1+2 ⇒ 2 kostky volí obránce (AI): [2,2] Both Down, útočník s Block
     * stojí; brnění 1+1 drží ⇒ otázka; „ano“: přehoz 6+6 prolomí, zranění 1+1 omráčen.
     */
    public function testMultipleBlockPoPilingOnDruhyBlokNeni(): void
    {
        $s = (new GameStateBuilder())
            ->withHomeTeam(TeamStateDTO::create(1, 'Home', 'Human', TeamSide::HOME, 1))
            ->addPlayer(TeamSide::HOME, 5, 5, skills: [SkillName::MultipleBlock, SkillName::PilingOn, SkillName::Block], id: 1)
            ->addPlayer(TeamSide::AWAY, 6, 5, armour: 7, id: 2)
            ->addPlayer(TeamSide::AWAY, 5, 6, armour: 7, id: 3)
            ->addPlayer(TeamSide::AWAY, 20, 2, id: 4)
            ->withBallCarried(4)
            ->build();
        $q = $this->clovek([2, 2, 1, 1])->resolve($s, ActionType::MULTIPLE_BLOCK, ['playerId' => 1, 'targetId' => 2, 'targetId2' => 3])->getNewState();
        self::assertNotNull($q->getPendingPilingOn(), 'fixtura: otázka na Piling On po prvním bloku');

        $r = $this->clovek([6, 6, 1, 1, 6, 6, 1, 1])->resolve($q, ActionType::RESOLVE_PILING_ON, ['use' => true]);

        $po = $r->getNewState();
        self::assertFalse($r->isTurnover());
        self::assertSame(PlayerState::PRONE, $po->requirePlayer(1)->getState());
        self::assertSame(PlayerState::STUNNED, $po->requirePlayer(2)->getState());
        self::assertSame(PlayerState::STANDING, $po->requirePlayer(3)->getState(), 'ležící útočník druhý blok nehází');
        $blokyNaTri = array_filter($r->getEvents(), static fn($e): bool => $e->getType() === 'block' && ($e->getData()['defenderId'] ?? null) === 3);
        self::assertSame([], $blokyNaTri, 'druhý blok hozen');
    }

    // ── AI ──

    public function testAiStunnedPrehodiZraneni(): void
    {
        $s = $this->ai($this->stav(2), [2, 6, 6, 1, 1, 4, 4])->getNewState();   // po Piling On zbude přehoz
        self::assertSame(PlayerState::KO, $s->requirePlayer(2)->getState());
        self::assertSame(PlayerState::PRONE, $s->requirePlayer(1)->getState());
    }

    /** Otázka 2: dokud náš nosič nedohrál, přehoz se šetří. */
    public function testAiNasNosicJesteHrajeSetri(): void
    {
        $s0 = (new GameStateBuilder())
            ->withHomeTeam(TeamStateDTO::create(1, 'Home', 'Human', TeamSide::HOME, 2))
            ->addPlayer(TeamSide::HOME, 5, 5, skills: [SkillName::Block, SkillName::PilingOn], id: 1)
            ->addPlayer(TeamSide::AWAY, 6, 5, id: 2)
            ->addPlayer(TeamSide::HOME, 2, 2, id: 4)
            ->withBallCarried(4)
            ->build();
        $s = $this->ai($s0, [2, 6, 6, 1, 1])->getNewState();
        self::assertSame(PlayerState::STUNNED, $s->requirePlayer(2)->getState());
        self::assertSame(PlayerState::STANDING, $s->requirePlayer(1)->getState());

        $dohral = $s0->withPlayer($s0->requirePlayer(4)->withHasActed(true));
        $s = $this->ai($dohral, [2, 6, 6, 1, 1, 4, 4])->getNewState();
        self::assertSame(PlayerState::KO, $s->requirePlayer(2)->getState(), 'nosič dohrál ⇒ přehoz smí jít');
    }

    public function testAiVolnyMicSetri(): void
    {
        $s0 = $this->stav(2)->withBall(\App\DTO\BallState::onGround(new \App\ValueObject\Position(3, 3)));
        $s = $this->ai($s0, [2, 6, 6, 1, 1])->getNewState();
        self::assertSame(PlayerState::STANDING, $s->requirePlayer(1)->getState());
    }

    /** (a) brnění vydrželo: AV9 bez soupeřů vedle přehodí (zisk 0,116 > faul 0,069) … */
    public function testAiBrneniBezHrozbyFaulu(): void
    {
        $s = $this->ai($this->stav(2, avUtocnika: 9), [2, 1, 1, 6, 6, 4, 4])->getNewState();
        self::assertSame(PlayerState::KO, $s->requirePlayer(2)->getState());
        self::assertSame(PlayerState::PRONE, $s->requirePlayer(1)->getState());
    }

    /**
     * AI odhaduje přehoz brnění tak, jak se pak hodí: oběť s pilou má brnění +3 (ř. 8011-8013). Útočník AV9 se dvěma
     * soupeři vedle: faul ho vyřadí s 15/36 · 15/36 (0,174). Oběť AV7 bez pily: zisk taky 15/36 · 15/36 — ne větší,
     * AI nepiluje. Táž oběť s pilou: brnění padne na 2k6+3 > 7 (26/36) ⇒ zisk 0,301, AI piluje.
     */
    public function testAiPocitaBrneniObetiSPilou(): void
    {
        $s = $this->stav(2, avUtocnika: 9);
        $b = (new GameStateBuilder())->addPlayer(TeamSide::AWAY, 4, 4, id: 5)->addPlayer(TeamSide::AWAY, 4, 6, id: 6)
            ->addPlayer(TeamSide::AWAY, 6, 5, armour: 7, id: 2)->build();
        $s = $s->withPlayer($b->requirePlayer(5))->withPlayer($b->requirePlayer(6))->withPlayer($b->requirePlayer(2));
        $utocnik = $s->requirePlayer(1);
        $obet = $s->requirePlayer(2);

        self::assertFalse(PilingOn::aiPouzit($s, $utocnik, $obet, true, false, false, 0, false), 'bez pily: zisk = riziko faulu');
        $sPilou = $obet->withSkills([...$obet->getSkills(), SkillName::Chainsaw]);
        self::assertTrue(PilingOn::aiPouzit($s->withPlayer($sPilou), $utocnik, $sPilou, true, false, false, 0, false), 's pilou +3');
    }

    /** … se dvěma stojícími soupeři vedle (asistence k faulu, 0,174) ne — „cíl pro faul“. */
    public function testAiBrneniDvaAsistentiFauluNe(): void
    {
        $s0 = $this->stav(2, avUtocnika: 9);
        $b = (new GameStateBuilder())->addPlayer(TeamSide::AWAY, 4, 4, id: 5)->addPlayer(TeamSide::AWAY, 4, 6, id: 6)->build();
        $s0 = $s0->withPlayer($b->requirePlayer(5))->withPlayer($b->requirePlayer(6));
        $r = $this->ai($s0, [2, 2, 1, 1]);   // dva asistenti obránce ⇒ dvě kostky bloku (obě Both Down)
        $s = $r->getNewState();

        self::assertSame(PlayerState::STANDING, $s->requirePlayer(1)->getState());
        self::assertSame(2, $s->getTeamState(TeamSide::HOME)->getRerolls());
    }

    /** Uživatel 24.11. (2): „zvlášť na tah s možností dát TD šetřit aspoň jeden reroll“ — poslední přehoz ne … */
    public function testAiPosledniPrehozSetriNaTahSTd(): void
    {
        $s = $this->ai($this->stav(1), [2, 6, 6, 1, 1])->getNewState();
        self::assertSame(PlayerState::STANDING, $s->requirePlayer(1)->getState());
        self::assertSame(1, $s->getTeamState(TeamSide::HOME)->getRerolls());
    }

    /** … v našem posledním tahu poločasu ano (přehozy se o poločase obnovují). */
    public function testAiPosledniTahPolocasuPouzijePosledniPrehoz(): void
    {
        $home = TeamStateDTO::create(1, 'Home', 'Human', TeamSide::HOME, 1)->withTurnNumber(8);
        $s0 = $this->stav(1)->withTeamState(TeamSide::HOME, $home);
        $s = $this->ai($s0, [2, 6, 6, 1, 1, 4, 4])->getNewState();
        self::assertSame(PlayerState::KO, $s->requirePlayer(2)->getState());
        self::assertSame(PlayerState::PRONE, $s->requirePlayer(1)->getState());
    }

    /** Leader přehoz s Leaderem na hřišti se počítá do zásoby (ř. 8262-8266): 1 + 1 Leader ⇒ Piling On, Leader první. */
    public function testAiLeaderPrehozSePocitaDoZasobyASpotrebujePrvni(): void
    {
        $s0 = $this->stav(1, [SkillName::Leader]);
        $s0 = $s0->withTeamState(TeamSide::HOME, $s0->getTeamState(TeamSide::HOME)->withLeaderRerolls(1));
        $s = $this->ai($s0, [2, 6, 6, 1, 1, 4, 4])->getNewState();
        self::assertSame(PlayerState::KO, $s->requirePlayer(2)->getState());
        self::assertSame(PlayerState::PRONE, $s->requirePlayer(1)->getState());
        self::assertSame([1, 0], [$s->getTeamState(TeamSide::HOME)->getRerolls(), $s->getTeamState(TeamSide::HOME)->getLeaderRerolls()]);
    }

    /** „2 ano“ (neotevřít cestu k míči): útočník vedle soupeřova nosiče ho kryje — ležící by ho pustil. */
    public function testAiVedleNosiceZustaneStat(): void
    {
        $s0 = $this->stav(2);
        $s0 = $s0->withPlayer($s0->requirePlayer(3)->withPosition(new \App\ValueObject\Position(4, 5)))->withBall(\App\DTO\BallState::carried(new \App\ValueObject\Position(4, 5), 3));
        $s = $this->ai($s0, [2, 2, 6, 6, 1, 1])->getNewState();   // nosič vedle útočníka asistuje ⇒ dvě kostky
        self::assertSame(PlayerState::STUNNED, $s->requirePlayer(2)->getState());
        self::assertSame(PlayerState::STANDING, $s->requirePlayer(1)->getState());
    }

    public function testSanceZraneniStuntyAThickSkull(): void
    {
        $p = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 1, 1, id: 1)
            ->addPlayer(TeamSide::HOME, 1, 2, skills: [SkillName::Stunty], id: 2)
            ->addPlayer(TeamSide::HOME, 1, 3, skills: [SkillName::ThickSkull], id: 3)
            ->build();
        self::assertEqualsWithDelta(15 / 36, PilingOn::zraneniVen($p->requirePlayer(1), 0), 1e-9);
        self::assertEqualsWithDelta(21 / 36, PilingOn::zraneniVen($p->requirePlayer(2), 0), 1e-9);
        self::assertEqualsWithDelta(10 / 36, PilingOn::zraneniVen($p->requirePlayer(3), 0), 1e-9);
    }
}
