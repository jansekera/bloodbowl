<?php

declare(strict_types=1);

namespace App\Tests\Engine;

use App\Engine\FixedDiceRoller;
use App\Engine\GameFlowResolver;
use App\Enum\GamePhase;
use App\Enum\PlayerState;
use App\Enum\TeamSide;
use PHPUnit\Framework\TestCase;

final class GameFlowResolverTest extends TestCase
{
    public function testTouchdownDetectedHomeScoresInAwayEndzone(): void
    {
        // Home player with ball at x=25 (away end zone)
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 25, 7, id: 1)
            ->withBallCarried(1)
            ->build();

        $resolver = new GameFlowResolver(new FixedDiceRoller([]));
        self::assertEquals(TeamSide::HOME, $resolver->checkTouchdown($state));
    }

    public function testTouchdownDetectedAwayScoresInHomeEndzone(): void
    {
        $state = (new GameStateBuilder())
            ->withActiveTeam(TeamSide::AWAY)
            ->addPlayer(TeamSide::AWAY, 0, 7, id: 1)
            ->withBallCarried(1)
            ->build();

        $resolver = new GameFlowResolver(new FixedDiceRoller([]));
        self::assertEquals(TeamSide::AWAY, $resolver->checkTouchdown($state));
    }

    public function testNoTouchdownWithoutBall(): void
    {
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 25, 7, id: 1)
            ->withBallOnGround(25, 7) // ball on ground, not carried
            ->build();

        $resolver = new GameFlowResolver(new FixedDiceRoller([]));
        self::assertNull($resolver->checkTouchdown($state));
    }

    public function testNoTouchdownWhenProne(): void
    {
        $state = (new GameStateBuilder())
            ->addPronePlayer(TeamSide::HOME, 25, 7, id: 1)
            ->withBallCarried(1) // ball carried flag but player is prone
            ->build();

        $resolver = new GameFlowResolver(new FixedDiceRoller([]));
        self::assertNull($resolver->checkTouchdown($state));
    }

    public function testNoTouchdownInWrongEndzone(): void
    {
        // Home player in home end zone (own end zone)
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 0, 7, id: 1)
            ->withBallCarried(1)
            ->build();

        $resolver = new GameFlowResolver(new FixedDiceRoller([]));
        self::assertNull($resolver->checkTouchdown($state));
    }

    public function testResolveTouchdownIncrementsScore(): void
    {
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 25, 7, id: 1)
            ->withBallCarried(1)
            ->build();

        $resolver = new GameFlowResolver(new FixedDiceRoller([]));
        $result = $resolver->resolveTouchdown($state, TeamSide::HOME);

        self::assertEquals(1, $result['state']->getHomeTeam()->getScore());
        self::assertCount(1, $result['events']);
        self::assertEquals('touchdown', $result['events'][0]->getType());
    }

    public function testResolvePostTouchdownResetsForSetup(): void
    {
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 25, 7, id: 1)
            ->addPlayer(TeamSide::AWAY, 13, 7, id: 2)
            ->withBallCarried(1)
            ->build();

        $resolver = new GameFlowResolver(new FixedDiceRoller([]));
        $result = $resolver->resolvePostTouchdown($state, TeamSide::HOME);

        self::assertEquals(GamePhase::SETUP, $result['state']->getPhase());
        self::assertFalse($result['state']->getBall()->isOnPitch());

        // Players should be off pitch
        $player1 = $result['state']->requirePlayer(1);
        self::assertEquals(PlayerState::OFF_PITCH, $player1->getState());
    }

    public function testHalfTimeKoRecovery(): void
    {
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, id: 1)
            ->build();

        // Set a player to KO state
        $player = $state->requirePlayer(1);
        $state = $state->withPlayer($player->withState(PlayerState::KO)->withPosition(null));

        // Roll 4 = KO recovery success
        $resolver = new GameFlowResolver(new FixedDiceRoller([4]));
        $result = $resolver->resolveHalfTime($state);

        self::assertEquals(GamePhase::SETUP, $result['state']->getPhase());
        self::assertEquals(2, $result['state']->getHalf());

        $recovered = $result['state']->requirePlayer(1);
        self::assertEquals(PlayerState::OFF_PITCH, $recovered->getState());
    }

    public function testHalfTimeKoRecoveryFails(): void
    {
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, id: 1)
            ->build();

        $player = $state->requirePlayer(1);
        $state = $state->withPlayer($player->withState(PlayerState::KO)->withPosition(null));

        // Roll 3 = KO recovery fail
        $resolver = new GameFlowResolver(new FixedDiceRoller([3]));
        $result = $resolver->resolveHalfTime($state);

        $koPlayer = $result['state']->requirePlayer(1);
        self::assertEquals(PlayerState::KO, $koPlayer->getState());
    }

    public function testHalfTimeResetsTurnCounters(): void
    {
        $state = (new GameStateBuilder())->build();
        $state = $state->withHomeTeam($state->getHomeTeam()->withTurnNumber(8))->withAwayTeam($state->getAwayTeam()->withTurnNumber(8));

        $resolver = new GameFlowResolver(new FixedDiceRoller([]));
        $result = $resolver->resolveHalfTime($state);

        // P353: nový poločas = žádné začaté kolo (přijímající dostane první při výkopu)
        self::assertEquals(0, $result['state']->getHomeTeam()->getTurnNumber());
        self::assertEquals(0, $result['state']->getAwayTeam()->getTurnNumber());
    }

    public function testHasRemainingTurns(): void
    {
        $state = (new GameStateBuilder())->build();

        $resolver = new GameFlowResolver(new FixedDiceRoller([]));
        self::assertTrue($resolver->hasRemainingTurns($state));
    }

    public function testResetPlayersForSetup(): void
    {
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, id: 1)
            ->addPlayer(TeamSide::AWAY, 15, 5, id: 2)
            ->build();

        $resolver = new GameFlowResolver(new FixedDiceRoller([]));
        $result = $resolver->resetPlayersForSetup($state);

        $player1 = $result->getPlayer(1);
        self::assertNotNull($player1);
        self::assertEquals(PlayerState::OFF_PITCH, $player1->getState());
        self::assertNull($player1->getPosition());
    }

    /**
     * Review P296 (11.11.2026): „pohnul se v tomto kole“ (`movedThisTurn`) a otevřený pohyb musí s koncem drivu zmizet.
     * Dřív zůstaly ⇒ po touchdownu hráč, který se v posledním tahu pohnul, v prvním tahu nové série neblokoval
     * (ř. 674-676 platí jen pro kolo, ve kterém se pohnul), neohlásil Blitz a jeho akce se brala jako pokračování.
     */
    public function testNovyDriveMazePohybVKole(): void
    {
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, id: 1)
            ->addPlayer(TeamSide::AWAY, 10, 5, id: 2)
            ->build();
        $state = $state->withPlayer($state->requirePlayer(1)->withMovedThisTurn(true))->withActivePlayer(1);

        $result = (new GameFlowResolver(new FixedDiceRoller([])))->resetPlayersForSetup($state);

        self::assertFalse($result->requirePlayer(1)->hasMovedThisTurn());
        self::assertNull($result->getActivePlayerId());
        self::assertNull($result->openMovePlayerId());
    }
}
