<?php

declare(strict_types=1);

namespace App\Tests\Engine;

use App\AI\FeatureExtractor;
use App\DTO\GameState;
use App\DTO\TeamStateDTO;
use App\Engine\BallResolver;
use App\Engine\FixedDiceRoller;
use App\Engine\ScatterCalculator;
use App\Engine\TacklezoneCalculator;
use App\Engine\ThrowReroll;
use App\Enum\PlayerState;
use App\Enum\SkillName;
use App\Enum\TeamSide;
use PHPUnit\Framework\TestCase;

/**
 * Použití Leader přehozu (`rules_bb2016.txt` ř. 8262-8266): „The Leader re-roll is used exactly the same in every way as
 * a normal Team re-roll with all the same restrictions. In addition, the Leader re-roll may only be used so long as at
 * least one player with the Leader skill is on the pitch - even if they are Prone or Stunned!“ Uživatel 25. 12. 2026:
 * „leader rr se vypotřebuje první pokud je možnost“. Parita s C++ `leaderOnPitch`/`usableTeamRerolls`/`canUseTeamReroll`/
 * `consumeTeamReroll`.
 *
 * Hráč 1 (domácí, Leader) na (10,7) zvedá míč (Leader sám); hráč 2 (domácí, bez Leadera) na (5,5); hráč 3 hosté.
 */
final class LeaderPrehozPouzitiTest extends TestCase
{
    private static function stav(int $rerolls, int $leader, PlayerState $stavLeadera = PlayerState::STANDING, int $leaderHoste = 0): GameState
    {
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 10, 7, agility: 3, skills: [SkillName::Leader], id: 1)
            ->addPlayer(TeamSide::HOME, 5, 5, agility: 3, id: 2)
            ->addPlayer(TeamSide::AWAY, 20, 5, skills: [SkillName::Leader], id: 3)
            ->withHomeTeam(TeamStateDTO::create(1, 'D', 'Human', TeamSide::HOME, $rerolls)->withLeaderRerolls($leader))
            ->withAwayTeam(TeamStateDTO::create(2, 'H', 'Human', TeamSide::AWAY, 0)->withLeaderRerolls($leaderHoste))
            ->withBallOnGround(5, 5)
            ->build();
        if ($stavLeadera !== PlayerState::STANDING) {
            $leaderHrac = $state->requirePlayer(1)->withState($stavLeadera);
            $state = $state->withPlayer($stavLeadera->isOnPitch() === true ? $leaderHrac : $leaderHrac->withPosition(null));
        }
        return $state;
    }

    /** @return array{int, int} běžné a Leader přehozy domácích */
    private static function prehozy(GameState $state): array
    {
        return [$state->getHomeTeam()->getRerolls(), $state->getHomeTeam()->getLeaderRerolls()];
    }

    public function testLeaderNaHristiILezeIOmraceny(): void
    {
        foreach ([PlayerState::STANDING, PlayerState::PRONE, PlayerState::STUNNED] as $s) {
            $state = self::stav(0, 1, $s);
            self::assertTrue($state->leaderOnPitch(TeamSide::HOME), $s->value);
            self::assertSame(1, $state->usableTeamRerolls(TeamSide::HOME), $s->value);
            self::assertTrue($state->canUseTeamReroll(TeamSide::HOME), $s->value);
        }
    }

    public function testLeaderMimoHristeLeaderPrehozNejdePouzit(): void
    {
        foreach ([PlayerState::OFF_PITCH, PlayerState::KO, PlayerState::INJURED, PlayerState::DEAD, PlayerState::EJECTED] as $s) {
            $state = self::stav(0, 1, $s);
            self::assertFalse($state->leaderOnPitch(TeamSide::HOME), $s->value);
            self::assertSame(0, $state->usableTeamRerolls(TeamSide::HOME), $s->value);
            self::assertFalse($state->canUseTeamReroll(TeamSide::HOME), $s->value);
            self::assertFalse(ThrowReroll::available($state, $state->requirePlayer(2))['team'], $s->value);
        }
    }

    public function testSouperuvLeaderNepomuze(): void
    {
        $state = self::stav(0, 1, PlayerState::OFF_PITCH, leaderHoste: 1);
        self::assertTrue($state->leaderOnPitch(TeamSide::AWAY));
        self::assertFalse($state->canUseTeamReroll(TeamSide::HOME));
        self::assertTrue($state->canUseTeamReroll(TeamSide::AWAY));
    }

    public function testLeaderPrehozSeSpotrebujePrvni(): void
    {
        $state = self::stav(2, 1)->withTeamRerollConsumed(TeamSide::HOME);
        self::assertSame([2, 0], self::prehozy($state));
        self::assertFalse($state->canUseTeamReroll(TeamSide::HOME), 'jednou za kolo (ř. 929-931)');
    }

    public function testBezLeaderaNaHristiSeBereBeznyALeaderZustane(): void
    {
        $state = self::stav(2, 1, PlayerState::KO);
        self::assertSame(2, $state->usableTeamRerolls(TeamSide::HOME));
        $state = $state->withTeamRerollConsumed(TeamSide::HOME);
        self::assertSame([1, 1], self::prehozy($state));
    }

    public function testZvednutiSPrehozemBereLeaderPrehoz(): void
    {
        // hráč 2 zvedá na 3+: 2 = nezdar, přehoz 4 = zvedl (jako RerollTest::testBallResolverPickupTeamReroll)
        $resolver = new BallResolver(new FixedDiceRoller([2, 4]), new TacklezoneCalculator(), new ScatterCalculator());
        $state = self::stav(2, 1);

        $result = $resolver->resolvePickup($state, $state->requirePlayer(2), teamRerollAvailable: true);

        self::assertTrue($result['success']);
        self::assertSame([2, 0], self::prehozy($result['state']));
    }

    public function testZvednutiSPrehozemBezLeaderaNaHristiBereBezny(): void
    {
        $resolver = new BallResolver(new FixedDiceRoller([2, 4]), new TacklezoneCalculator(), new ScatterCalculator());
        $state = self::stav(2, 1, PlayerState::OFF_PITCH);

        $result = $resolver->resolvePickup($state, $state->requirePlayer(2), teamRerollAvailable: true);

        self::assertTrue($result['success']);
        self::assertSame([1, 1], self::prehozy($result['state']));
    }

    public function testChytaniOdrazuSJenLeaderPrehozem(): void
    {
        // hráč 2 chytá odražený míč na 4+: 2 = nezdar, Leader přehoz 5 = chytil (běžné přehozy 0)
        $resolver = new BallResolver(new FixedDiceRoller([2, 5]), new TacklezoneCalculator(), new ScatterCalculator());
        $state = self::stav(0, 1);

        $result = $resolver->resolveCatchFromBounce($state, $state->requirePlayer(2));

        self::assertSame(2, $result['state']->getBall()->getCarrierId());
        self::assertSame([0, 0], self::prehozy($result['state']));
    }

    public function testRysyAiPocitajiJenPouzitelnePrehozy(): void
    {
        $naHristi = FeatureExtractor::extract(self::stav(1, 1), TeamSide::HOME);
        $mimo = FeatureExtractor::extract(self::stav(1, 1, PlayerState::OFF_PITCH), TeamSide::HOME);
        self::assertEqualsWithDelta(0.5, $naHristi[10], 1e-9);
        self::assertEqualsWithDelta(0.25, $mimo[10], 1e-9);
        self::assertEqualsWithDelta(0.5, FeatureExtractor::extract(self::stav(1, 1), TeamSide::AWAY)[11], 1e-9);   // soupeř (domácí) 1 + 1 Leader
    }
}
