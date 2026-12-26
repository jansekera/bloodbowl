<?php

declare(strict_types=1);

namespace App\Tests\Engine;

use App\DTO\GameState;
use App\DTO\TeamStateDTO;
use App\Engine\ActionResolver;
use App\Engine\BombTarget;
use App\Engine\FixedDiceRoller;
use App\Engine\GameFlowResolver;
use App\Enum\ActionType;
use App\Enum\PlayerState;
use App\Enum\SkillName;
use App\Enum\TeamSide;
use App\ValueObject\Position;
use PHPUnit\Framework\Attributes\DataProvider;
use PHPUnit\Framework\TestCase;

/**
 * Leader přehoz v akcích (`rules_bb2016.txt` ř. 8262-8266): použít ho smí tým jen s hráčem s Leader na hřišti. Každá akce
 * má vlastní místo, kde se ptá „smí tým přehodit“ (blok, Frenzy, Ball & Chain, předávka, bomba, Piling On) — tady s jediným
 * Leader přehozem (běžné 0): Leader na hřišti ⇒ přehoz jde, Leader KO (mimo hřiště) ⇒ nejde. Vektory převzaté z nezávislé
 * kontroly LEADER-PHP2 (V12, V13, V16-V18, V23, V24). Hráč 4 = domácí Leader na (12,9), mimo dění.
 */
final class LeaderPrehozAkceTest extends TestCase
{
    /** @return array<string, array{PlayerState, bool}> */
    public static function leader(): array
    {
        return ['Leader na hřišti' => [PlayerState::STANDING, true], 'Leader KO' => [PlayerState::KO, false]];
    }

    private static function tym(int $rerolls, int $leader = 1): TeamStateDTO
    {
        return TeamStateDTO::create(1, 'D', 'Human', TeamSide::HOME, $rerolls)->withLeaderRerolls($leader);
    }

    private static function hoste(): TeamStateDTO
    {
        return TeamStateDTO::create(2, 'H', 'Orc', TeamSide::AWAY, 0);
    }

    private static function leaderKo(GameState $s, PlayerState $stav): GameState
    {
        return $stav === PlayerState::STANDING ? $s : $s->withPlayer($s->requirePlayer(4)->withState($stav)->withPosition(null));
    }

    /** @return array{int, int, bool} běžné, Leader, přehoz v kole použit */
    private static function prehozy(GameState $s): array
    {
        $t = $s->getHomeTeam();
        return [$t->getRerolls(), $t->getLeaderRerolls(), $t->isRerollUsedThisTurn()];
    }

    /** Blok kouče-člověka: kostka 1 (Attacker Down) ⇒ nabídka týmového přehozu kostek (BlockHandler, čekající blok). */
    #[DataProvider('leader')]
    public function testBlokPrehozKostek(PlayerState $stav, bool $jde): void
    {
        $b = (new GameStateBuilder())->addPlayer(TeamSide::HOME, 5, 5, id: 1)->addPlayer(TeamSide::AWAY, 6, 5, id: 2)
            ->addPlayer(TeamSide::HOME, 12, 9, skills: [SkillName::Leader], id: 4)
            ->withHomeTeam(self::tym(0))->withAwayTeam(self::hoste())->build();
        $r = new ActionResolver(new FixedDiceRoller([1, 6, 3, 3]));
        $r->setInteractiveBlocks(true);

        $x = $r->resolve(self::leaderKo($b, $stav), ActionType::BLOCK, ['playerId' => 1, 'targetId' => 2]);

        self::assertSame($jde, $x->getNewState()->requirePendingBlock()->isTeamRerollAvailable());
        if ($jde === true) {
            $y = $r->resolve($x->getNewState(), ActionType::REROLL_BLOCK, ['type' => 'team']);
            self::assertSame([0, 0, true], self::prehozy($y->getNewState()));
        }
    }

    /** Leader první i u bloku: běžné 2 + Leader ⇒ spotřebuje se Leader; Leader KO ⇒ běžný a Leader zůstane. */
    #[DataProvider('leader')]
    public function testBlokPrehozKostekLeaderPrvni(PlayerState $stav, bool $naHristi): void
    {
        $b = (new GameStateBuilder())->addPlayer(TeamSide::HOME, 5, 5, id: 1)->addPlayer(TeamSide::AWAY, 6, 5, id: 2)
            ->addPlayer(TeamSide::HOME, 12, 9, skills: [SkillName::Leader], id: 4)
            ->withHomeTeam(self::tym(2))->withAwayTeam(self::hoste())->build();
        $r = new ActionResolver(new FixedDiceRoller([1, 6, 3, 3]));
        $r->setInteractiveBlocks(true);

        $x = $r->resolve(self::leaderKo($b, $stav), ActionType::BLOCK, ['playerId' => 1, 'targetId' => 2]);
        $y = $r->resolve($x->getNewState(), ActionType::REROLL_BLOCK, ['type' => 'team']);

        self::assertSame($naHristi === true ? [2, 0, true] : [1, 1, true], self::prehozy($y->getNewState()));
    }

    /** Frenzy: první i druhý (čekající) blok nabízí týmový přehoz jen s Leaderem na hřišti. */
    #[DataProvider('leader')]
    public function testFrenzyOBaBloky(PlayerState $stav, bool $jde): void
    {
        $b = (new GameStateBuilder())->addPlayer(TeamSide::HOME, 5, 5, strength: 4, skills: [SkillName::Frenzy], id: 1)
            ->addPlayer(TeamSide::AWAY, 6, 5, strength: 3, id: 2)
            ->addPlayer(TeamSide::HOME, 12, 9, skills: [SkillName::Leader], id: 4)
            ->withHomeTeam(self::tym(0))->withAwayTeam(self::hoste())->build();
        $r = new ActionResolver(new FixedDiceRoller([3, 6, 3, 5]));
        $r->setInteractiveBlocks(true);

        $x = $r->resolve(self::leaderKo($b, $stav), ActionType::BLOCK, ['playerId' => 1, 'targetId' => 2]);
        self::assertSame($jde, $x->getNewState()->requirePendingBlock()->isTeamRerollAvailable());
        $druhy = $r->resolve($x->getNewState(), ActionType::CHOOSE_BLOCK_DIE, ['faceIndex' => 0])->getNewState()->getPendingBlock();

        self::assertNotNull($druhy);
        self::assertTrue($druhy->isFrenzy());
        self::assertSame($jde, $druhy->isTeamRerollAvailable());
    }

    /** Ball & Chain: blok po pohybu koulí čeká na kostky — týmový přehoz jen s Leaderem na hřišti. */
    #[DataProvider('leader')]
    public function testBallAndChainCekajiciBlok(PlayerState $stav, bool $jde): void
    {
        $b = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 7, movement: 1, skills: [SkillName::BallAndChain, SkillName::NoHands], id: 1)
            ->addPlayer(TeamSide::AWAY, 6, 7, id: 2)
            ->addPlayer(TeamSide::HOME, 12, 9, skills: [SkillName::Leader], id: 4)
            ->withHomeTeam(self::tym(0))->withAwayTeam(self::hoste())->withBallOffPitch()->build();
        $r = new ActionResolver(new FixedDiceRoller([3, 3, 3, 3, 3, 3]));
        $r->setInteractiveBlocks(true);
        $r->setHumanSides([TeamSide::HOME]);

        $q = $r->resolve(self::leaderKo($b, $stav), ActionType::BALL_AND_CHAIN, ['playerId' => 1])->getNewState();
        $blok = $r->resolve($q, ActionType::RESOLVE_VOLBA, ['use' => true, 'playerId' => 1, 'dx' => 1, 'dy' => 0])->getNewState()->getPendingBlock();

        self::assertNotNull($blok);
        self::assertSame($jde, $blok->isTeamRerollAvailable());
    }

    /** Předávka: chytání 2 (nezdar), přehoz 4 = chytil — jen s Leaderem na hřišti. */
    #[DataProvider('leader')]
    public function testPredavkaChytani(PlayerState $stav, bool $jde): void
    {
        $b = (new GameStateBuilder())->addPlayer(TeamSide::HOME, 5, 5, agility: 3, id: 1)->addPlayer(TeamSide::HOME, 6, 5, agility: 3, id: 2)
            ->addPlayer(TeamSide::HOME, 12, 9, skills: [SkillName::Leader], id: 4)
            ->withHomeTeam(self::tym(0))->withAwayTeam(self::hoste())->withBallCarried(1)->build();

        $n = (new ActionResolver(new FixedDiceRoller([2, 4, 1, 1, 1, 1])))
            ->resolve(self::leaderKo($b, $stav), ActionType::HAND_OFF, ['playerId' => 1, 'targetId' => 2])->getNewState();

        self::assertSame($jde, $n->getBall()->getCarrierId() === 2);
        self::assertSame($jde === true ? [0, 0, true] : [0, 1, false], self::prehozy($n));
    }

    /** Bomba: fumble 1 ⇒ týmový přehoz (5) jen s Leaderem na hřišti. */
    #[DataProvider('leader')]
    public function testBombaFumble(PlayerState $stav, bool $jde): void
    {
        $b = (new GameStateBuilder())->addPlayer(TeamSide::HOME, 5, 7, skills: [SkillName::Bombardier], id: 1)
            ->addPlayer(TeamSide::AWAY, 8, 7, id: 2)
            ->addPlayer(TeamSide::HOME, 12, 9, skills: [SkillName::Leader], id: 4)
            ->withHomeTeam(self::tym(0))->withBallOffPitch()->build();

        $n = (new ActionResolver(new FixedDiceRoller([1, 5, 1, 3, 3, 3, 3])))
            ->resolve(self::leaderKo($b, $stav), ActionType::BOMB_THROW, ['playerId' => 1, 'targetX' => 8, 'targetY' => 7])->getNewState();

        self::assertSame($jde === true ? [0, 0, true] : [0, 1, false], self::prehozy($n));
    }

    /** Bomba: spoluhráč v cíli ji chytá (2, přehoz 5) — týmový přehoz jen s Leaderem na hřišti. */
    #[DataProvider('leader')]
    public function testBombaChyceniSpoluhracem(PlayerState $stav, bool $jde): void
    {
        $b = (new GameStateBuilder())->addPlayer(TeamSide::HOME, 5, 7, skills: [SkillName::Bombardier], id: 1)
            ->addPlayer(TeamSide::HOME, 8, 7, agility: 3, id: 2)->addPlayer(TeamSide::AWAY, 20, 7, id: 3)
            ->addPlayer(TeamSide::HOME, 12, 9, skills: [SkillName::Leader], id: 4)
            ->withHomeTeam(self::tym(0))->withAwayTeam(self::hoste())->withBallOffPitch()->build();

        $n = (new ActionResolver(new FixedDiceRoller([5, 2, 5, 3, 3, 3, 3, 3, 3, 3, 3])))
            ->resolve(self::leaderKo($b, $stav), ActionType::BOMB_THROW, ['playerId' => 1, 'targetX' => 8, 'targetY' => 7])->getNewState();

        self::assertSame($jde === true ? [0, 0, true] : [0, 1, false], self::prehozy($n));
    }

    /**
     * AI odhad hodu bombou (`BombTarget::odhad`, P418i-1): týmový přehoz fumblu se počítá s Leader přehozem jen s Leaderem
     * na hřišti — rr=0 + Leader na hřišti = jako rr=1; Leader KO = jako rr=0 na téže desce.
     */
    public function testOdhadBombyPocitaLeaderPrehozJenSLeaderemNaHristi(): void
    {
        $odhad = static function (int $rr, int $leader, PlayerState $stav): array {
            $b = (new GameStateBuilder())->addPlayer(TeamSide::HOME, 5, 7, skills: [SkillName::Bombardier], id: 1)
                ->addPlayer(TeamSide::AWAY, 8, 7, id: 2)
                ->addPlayer(TeamSide::HOME, 12, 9, skills: [SkillName::Leader], id: 4)
                ->withHomeTeam(self::tym($rr, $leader))->withAwayTeam(self::hoste())->withBallOffPitch()->build();
            $s = self::leaderKo($b, $stav);
            return BombTarget::odhad($s, $s->requirePlayer(1), new Position(8, 7));
        };

        $sLeaderem = $odhad(0, 1, PlayerState::STANDING);
        self::assertSame($odhad(1, 0, PlayerState::STANDING), $sLeaderem, 'Leader přehoz = týmový přehoz');
        self::assertSame($odhad(0, 0, PlayerState::KO), $odhad(0, 1, PlayerState::KO), 'Leader KO: přehoz nejde (táž deska bez Leadera)');
        self::assertNotSame($odhad(0, 0, PlayerState::STANDING), $sLeaderem, 'měřidlo: přehoz odhad mění');
    }

    /** Piling On kouče-člověka (`PilingOn::povoleno`): otázka jen s použitelným přehozem. */
    #[DataProvider('leader')]
    public function testPilingOnOtazkaCloveka(PlayerState $stav, bool $jde): void
    {
        $b = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, armour: 8, skills: [SkillName::Block, SkillName::PilingOn], id: 1)
            ->addPlayer(TeamSide::AWAY, 6, 5, id: 2)->addPlayer(TeamSide::AWAY, 20, 2, id: 3)
            ->addPlayer(TeamSide::HOME, 12, 9, skills: [SkillName::Leader], id: 4)
            ->withHomeTeam(self::tym(0))->withAwayTeam(self::hoste())->withBallCarried(3)->build();
        $r = new ActionResolver(new FixedDiceRoller([2, 1, 1, 1, 1, 1, 1]));
        $r->setInteractiveBlocks(true);
        $r->setHumanSides([TeamSide::HOME]);

        $h = $r->resolve(self::leaderKo($b, $stav), ActionType::BLOCK, ['playerId' => 1, 'targetId' => 2]);
        $c = $r->resolve($h->getNewState(), ActionType::CHOOSE_BLOCK_DIE, ['faceIndex' => 0]);

        self::assertSame($jde, $c->getNewState()->getPendingPilingOn() !== null);
    }

    /**
     * Leader zraněný, mrtvý nebo vyloučený v 1. poločase s nevyužitým Leader přehozem ⇒ ve 2. poločase Leader přehoz 0
     * (ř. 8259-8262: přehoz dostane tým „with one or more players with the Leader skill“; tihle se do zápasu nevrátí).
     */
    public function testLeaderVyrazenyVPrvnimPolocaseNemaPrehozVeDruhem(): void
    {
        foreach ([PlayerState::INJURED, PlayerState::DEAD, PlayerState::EJECTED] as $stav) {
            $b = (new GameStateBuilder())->addPlayer(TeamSide::HOME, 10, 7, skills: [SkillName::Leader], id: 1)
                ->addPlayer(TeamSide::HOME, 5, 5, id: 2)->addPlayer(TeamSide::AWAY, 20, 5, id: 3)
                ->withHomeTeam(self::tym(3))->withAwayTeam(self::hoste())->build();
            $b = $b->withPlayer($b->requirePlayer(1)->withState($stav)->withPosition(null));

            $n = (new GameFlowResolver(new FixedDiceRoller(array_fill(0, 10, 1))))->resolveHalfTime($b)['state'];

            self::assertSame([3, 0], [$n->getHomeTeam()->getRerolls(), $n->getHomeTeam()->getLeaderRerolls()], $stav->value);
        }
    }
}
