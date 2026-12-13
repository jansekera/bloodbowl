<?php

declare(strict_types=1);

namespace App\Tests\DTO;

use App\DTO\BallState;
use App\DTO\GameState;
use App\DTO\MatchPlayerDTO;
use App\DTO\TeamStateDTO;
use App\Enum\GamePhase;
use App\Enum\PlayerState;
use App\Enum\SkillName;
use App\Enum\TeamSide;
use App\ValueObject\PlayerStats;
use App\ValueObject\Position;
use PHPUnit\Framework\TestCase;

final class GameStateTest extends TestCase
{
    public function testCreateInitializesCorrectly(): void
    {
        $home = TeamStateDTO::create(1, 'Home', 'Human', TeamSide::HOME, 3);
        $away = TeamStateDTO::create(2, 'Away', 'Orc', TeamSide::AWAY, 2);

        $state = GameState::create(1, $home, $away, [], TeamSide::HOME);

        self::assertSame(1, $state->getMatchId());
        self::assertSame(1, $state->getHalf());
        self::assertSame(GamePhase::SETUP, $state->getPhase());
        self::assertSame(TeamSide::AWAY, $state->getActiveTeam(), 'přijímají domácí ⇒ první se rozestavuje kopající (ř. 314)');
    }

    public function testWitherMethods(): void
    {
        $home = TeamStateDTO::create(1, 'Home', 'Human', TeamSide::HOME, 3);
        $away = TeamStateDTO::create(2, 'Away', 'Orc', TeamSide::AWAY, 2);
        $state = GameState::create(1, $home, $away, [], TeamSide::HOME);

        $newState = $state->withPhase(GamePhase::PLAY);
        self::assertSame(GamePhase::PLAY, $newState->getPhase());
        self::assertSame(GamePhase::SETUP, $state->getPhase()); // original unchanged
    }

    public function testGetPlayerAtPosition(): void
    {
        $player = MatchPlayerDTO::create(
            1,
            1,
            'Test',
            1,
            'Lineman',
            new PlayerStats(6, 3, 3, 8),
            [],
            TeamSide::HOME,
            new Position(5, 5),
            50000,
        );

        $home = TeamStateDTO::create(1, 'Home', 'Human', TeamSide::HOME, 3);
        $away = TeamStateDTO::create(2, 'Away', 'Orc', TeamSide::AWAY, 2);
        $state = new GameState(1, 1, GamePhase::PLAY, TeamSide::HOME, $home, $away, [1 => $player], BallState::offPitch(), null);

        $found = $state->getPlayerAtPosition(new Position(5, 5));
        self::assertNotNull($found);
        self::assertSame(1, $found->getId());

        $notFound = $state->getPlayerAtPosition(new Position(10, 10));
        self::assertNull($notFound);
    }

    public function testGetTeamPlayers(): void
    {
        $p1 = MatchPlayerDTO::create(1, 1, 'P1', 1, 'Lineman', new PlayerStats(6, 3, 3, 8), [], TeamSide::HOME, new Position(5, 5), 50000);
        $p2 = MatchPlayerDTO::create(2, 2, 'P2', 2, 'Lineman', new PlayerStats(6, 3, 3, 8), [], TeamSide::HOME, new Position(6, 5), 50000);
        $p3 = MatchPlayerDTO::create(3, 3, 'P3', 3, 'Lineman', new PlayerStats(5, 3, 3, 9), [], TeamSide::AWAY, new Position(15, 5), 50000);

        $home = TeamStateDTO::create(1, 'Home', 'Human', TeamSide::HOME, 3);
        $away = TeamStateDTO::create(2, 'Away', 'Orc', TeamSide::AWAY, 2);
        $state = new GameState(1, 1, GamePhase::PLAY, TeamSide::HOME, $home, $away, [1 => $p1, 2 => $p2, 3 => $p3], BallState::offPitch(), null);

        self::assertCount(2, $state->getTeamPlayers(TeamSide::HOME));
        self::assertCount(1, $state->getTeamPlayers(TeamSide::AWAY));
    }

    public function testResetPlayersForNewTurn(): void
    {
        $player = MatchPlayerDTO::create(1, 1, 'Test', 1, 'Lineman', new PlayerStats(6, 3, 3, 8), [], TeamSide::HOME, new Position(5, 5), 50000);
        $movedPlayer = $player->withHasMoved(true)->withHasActed(true)->withMovementRemaining(0);

        $home = TeamStateDTO::create(1, 'Home', 'Human', TeamSide::HOME, 3);
        $away = TeamStateDTO::create(2, 'Away', 'Orc', TeamSide::AWAY, 2);
        $state = new GameState(1, 1, GamePhase::PLAY, TeamSide::HOME, $home, $away, [1 => $movedPlayer], BallState::offPitch(), null);

        $resetState = $state->resetPlayersForNewTurn(TeamSide::HOME);
        $resetPlayer = $resetState->requirePlayer(1);

        self::assertFalse($resetPlayer->hasMoved());
        self::assertFalse($resetPlayer->hasActed());
        self::assertSame(6, $resetPlayer->getMovementRemaining());
    }

    /**
     * `rules_bb2016.txt` ř. 703-707: "All face-down players are turned face up at the end of
     * their team's next turn ... a player may not turn face up on the turn they are Stunned."
     * (Dřívější test tu chtěl PRONE už po `resetPlayersForNewTurn`, tedy na ZAČÁTKU kola --
     * kódoval vadu; audit parity 08.10.2026, nález 1.)
     */
    public function testStunnedPlayerTurnsFaceUpAtEndOfTurnNotAtItsStart(): void
    {
        $player = MatchPlayerDTO::create(1, 1, 'Test', 1, 'Lineman', new PlayerStats(6, 3, 3, 8), [], TeamSide::HOME, new Position(5, 5), 50000);
        $home = TeamStateDTO::create(1, 'Home', 'Human', TeamSide::HOME, 3);
        $away = TeamStateDTO::create(2, 'Away', 'Orc', TeamSide::AWAY, 2);
        $state = new GameState(1, 1, GamePhase::PLAY, TeamSide::HOME, $home, $away, [1 => $player->withStunned()], BallState::offPitch(), null);

        // Konec kola, ve kterém byl omráčen: neotáčí se. Konec kola soupeře se ho netýká.
        self::assertSame(PlayerState::STUNNED, $state->turnStunnedFaceUp(TeamSide::HOME)->requirePlayer(1)->getState());
        self::assertSame(PlayerState::STUNNED, $state->turnStunnedFaceUp(TeamSide::AWAY)->requirePlayer(1)->getState());

        // Začátek příštího kola jeho týmu: pořád lícem dolů; až na konci toho kola se otočí.
        $nextTurn = $state->resetPlayersForNewTurn(TeamSide::HOME);
        self::assertSame(PlayerState::STUNNED, $nextTurn->requirePlayer(1)->getState());
        self::assertSame(PlayerState::PRONE, $nextTurn->turnStunnedFaceUp(TeamSide::HOME)->requirePlayer(1)->getState());
    }

    public function testStunnedThisTurnSurvivesSerialization(): void
    {
        $player = MatchPlayerDTO::create(1, 1, 'Test', 1, 'Lineman', new PlayerStats(6, 3, 3, 8), [], TeamSide::HOME, new Position(5, 5), 50000);

        self::assertTrue(MatchPlayerDTO::fromArray($player->withStunned()->toArray())->isStunnedThisTurn());
        self::assertFalse(MatchPlayerDTO::fromArray($player->toArray())->isStunnedThisTurn());
    }

    public function testSerializationRoundTrip(): void
    {
        $player = MatchPlayerDTO::create(1, 1, 'Test', 1, 'Lineman', new PlayerStats(6, 3, 3, 8), [SkillName::Block], TeamSide::HOME, new Position(5, 5), 50000);
        $home = TeamStateDTO::create(1, 'Home', 'Human', TeamSide::HOME, 3);
        $away = TeamStateDTO::create(2, 'Away', 'Orc', TeamSide::AWAY, 2);
        $ball = BallState::carried(new Position(5, 5), 1);
        $state = new GameState(1, 1, GamePhase::PLAY, TeamSide::HOME, $home, $away, [1 => $player], $ball, TeamSide::AWAY);

        $array = $state->toArray();
        $json = json_encode($array);
        self::assertNotFalse($json);

        /** @var array<string, mixed> */
        $decoded = json_decode($json, true);
        $restored = GameState::fromArray($decoded);

        self::assertSame($state->getMatchId(), $restored->getMatchId());
        self::assertSame($state->getPhase(), $restored->getPhase());
        self::assertSame($state->getActiveTeam(), $restored->getActiveTeam());
        self::assertSame(1, $restored->getPlayer(1)?->getId());
        self::assertTrue($restored->getBall()->isHeld());
        self::assertSame(1, $restored->getBall()->getCarrierId());
    }

    // R37: hráč z parametrů akce — neexistující id = neplatný požadavek (InvalidArgumentException ⇒ API 400)
    public function testActionPlayerRejectsAnUnknownId(): void
    {
        $player = MatchPlayerDTO::create(1, 1, 'Test', 1, 'Lineman', new PlayerStats(6, 3, 3, 8), [], TeamSide::HOME, new Position(5, 5), 50000);
        $home = TeamStateDTO::create(1, 'Home', 'Human', TeamSide::HOME, 3);
        $away = TeamStateDTO::create(2, 'Away', 'Orc', TeamSide::AWAY, 2);
        $state = new GameState(1, 1, GamePhase::PLAY, TeamSide::HOME, $home, $away, [1 => $player], BallState::offPitch(), null);

        self::assertSame(1, $state->actionPlayer(1)->getId());
        $this->expectException(\InvalidArgumentException::class);
        $this->expectExceptionMessage('Player not found');
        $state->actionPlayer(99);
    }
}
