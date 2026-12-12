<?php

declare(strict_types=1);

namespace App\Engine\Action;

use App\Engine\KickoffResolver;
use App\DTO\ActionResult;
use App\DTO\GameEvent;
use App\DTO\GameState;
use App\Enum\GamePhase;

final class EndTurnHandler implements ActionHandlerInterface
{
    public function __construct(private readonly KickoffResolver $kickoffResolver) {}

    /**
     * @param array<string, mixed> $params
     */
    public function resolve(GameState $state, array $params): ActionResult
    {
        $teamState = $state->getTeamState($state->getActiveTeam());
        $events = [GameEvent::endTurn($teamState->getName())];

        // OPRAVENO 08.10.2026 (audit parity, nález 1): omráčení se otáčeli na ZAČÁTKU kola
        //   svého týmu (`GameState::resetPlayersForNewTurn`). Pravidla ř. 703-707: lícem
        //   nahoru "at the end of their team's next turn, even if a turnover takes place"
        //   -- proto bezpodmínečně tady, na konci kola týmu, který ho právě dohrál.
        $state = $state->turnStunnedFaceUp($state->getActiveTeam());

        // P358: konec bonusového kola Blitz! (ř. 1334-1341) — i turnoverem. Ukazatel se nehýbe (přijímající mají kolo
        //   z výkopu); míč teprve teď dopadne a začne kolo přijímajících (C++ `resolveKickoffLanding` → `finishKickoff`).
        $dopad = $state->getKickoffLanding();
        if ($dopad !== null) {
            $prijimajici = $state->getActiveTeam()->opponent();
            $state = $state->withKickoffLanding(null)->withActiveTeam($prijimajici)->resetPlayersForNewTurn($prijimajici);
            $r = $this->kickoffResolver->dopadVykopu($state, $dopad);

            return ActionResult::success($r['state'], array_merge($events, $r['events']));
        }

        // Switch active team
        $newActiveTeam = $state->getActiveTeam()->opponent();
        $newTeamState = $state->getTeamState($newActiveTeam);

        // Check if we've exceeded 8 turns per half
        if ($teamState->getTurnNumber() >= 8) {
            if ($newTeamState->getTurnNumber() >= 8) {
                // Both teams used all turns
                if ($state->getHalf() >= 2) {
                    // Game over
                    return ActionResult::success(
                        $state->withPhase(GamePhase::GAME_OVER),
                        $events,
                    );
                }

                // Half time
                return ActionResult::success(
                    $state
                        ->withPhase(GamePhase::HALF_TIME)
                        ->withHalf(2),
                    $events,
                );
            }
        }

        // Reset players for the new turn
        $newState = $state
            ->withActiveTeam($newActiveTeam)
            ->resetPlayersForNewTurn($newActiveTeam);

        // Increment turn counter for the team that just started
        $updatedTeamState = $state->getTeamState($newActiveTeam)->resetForNewTurn();
        $newState = $newState->withTeamState($newActiveTeam, $updatedTeamState);

        return ActionResult::success($newState, $events);
    }
}
