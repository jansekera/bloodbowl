<?php

declare(strict_types=1);

use App\DTO\GameEvent;
use App\DTO\GameState;
use App\DTO\MatchPlayerDTO;
use App\DTO\TeamStateDTO;
use App\Engine\DiceRollerInterface;
use App\Engine\GameFlowResolver;
use App\Enum\TeamSide;

/**
 * Stav simulovaného zápasu před prvním rozestavením (`cli/simulate.php`). Samostatně, aby šel otestovat
 * (`tests/CLI/PocatecniStavSimulaceTest.php`) — simulate.php se při načtení rovnou spouští.
 * Začátek 1. poločasu přes `GameFlowResolver::zacatekPolocasu`: Halfling Master Chef (ř. 2883-2891) a po něm Leader
 * (`rules_bb2016.txt` ř. 8259-8262 „at the start of the game“ — OPRAVENO 25. 12. 2026, dřív jen o poločase).
 *
 * @param array<int, MatchPlayerDTO> $players
 * @param list<GameEvent> $events
 */
function pocatecniStavSimulace(array $players, string $homeRace, string $awayRace, DiceRollerInterface $dice, array &$events): GameState
{
    $state = GameState::create(
        matchId: 1,
        homeTeam: TeamStateDTO::create(1, "Home ({$homeRace})", $homeRace, TeamSide::HOME, 3),
        awayTeam: TeamStateDTO::create(2, "Away ({$awayRace})", $awayRace, TeamSide::AWAY, 3),
        players: $players,
        receivingTeam: TeamSide::HOME,
    );

    return (new GameFlowResolver($dice))->zacatekPolocasu($state, $events);
}
