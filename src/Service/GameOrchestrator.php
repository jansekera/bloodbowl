<?php

declare(strict_types=1);

namespace App\Service;

use App\AI\AICoachInterface;
use App\AI\GameLogger;
use App\DTO\ActionResult;
use App\DTO\GameEvent;
use App\DTO\GameState;
use App\Engine\ActionResolver;
use App\Engine\DiceRollerInterface;
use App\Engine\RulesEngine;
use App\Enum\ActionType;
use App\Enum\TeamSide;
use App\Enum\GamePhase;
use App\Exception\ValidationException;

final class GameOrchestrator
{
    private ?GameLogger $gameLogger = null;

    public function __construct(
        private readonly RulesEngine $rulesEngine,
        private readonly DiceRollerInterface $dice,
        private readonly AICoachInterface $aiCoach,
    ) {}

    public function setGameLogger(GameLogger $logger): void
    {
        $this->gameLogger = $logger;
    }

    /**
     * Execute an action and handle all post-action orchestration
     * (turnover, touchdown, half-time, AI turns).
     *
     * @param array<string, mixed> $params
     * @return array{state: GameState, events: list<GameEvent>, isSuccess: bool, isTurnover: bool}
     */
    public function executeAction(GameState $state, ActionType $action, array $params): array
    {
        // Log state before human decision (for learning from human games). OPRAVENO 20.11.2026 (review P308) --
        //   odpověď kouče v tahu AI (RESOLVE_*) se logovala za stranu na tahu (AI); rozhoduje člověk.
        if ($this->gameLogger !== null && $state->getPhase()->isPlayable()) {
            $this->gameLogger->logState($state, $state->getAiTeam()?->opponent() ?? $state->getActiveTeam());
        }

        // Validate
        $errors = $this->rulesEngine->validate($state, $action, $params);
        if ($errors !== []) {
            throw new ValidationException($errors);
        }

        // Resolve
        $resolver = new ActionResolver($this->dice);

        // Enable interactive blocks for human players (přehozy: `setHumanSides`, P294)
        $aiTeam = $state->getAiTeam();
        $isHumanTurn = $aiTeam === null || $state->getActiveTeam() !== $aiTeam;
        if ($isHumanTurn === true) {
            $resolver->setInteractiveBlocks(true);
        }
        // P206 (b): o lékárníkovi se ptá kouč-člověk — i když se jeho hráč zranil v tahu soupeře
        $lide = $aiTeam === null ? [TeamSide::HOME, TeamSide::AWAY] : [$aiTeam->opponent()];
        //   Totéž u všech otázek kouči, i v tahu soupeře: Stand Firm (P226), Diving Catch, kam hodit bombu (P272),
        //   rozhodčí (P291), přehoz hodu (P292) — `setHumanSides`.
        $resolver->setHumanSides($lide);

        $result = $resolver->resolve($state, $action, $params);
        $allEvents = $result->getEvents();
        $newState = $result->getNewState();

        // If there's a pending block or reroll (human player), return immediately
        if ($newState->getPendingBlock() !== null || $newState->getPendingReroll() !== null
            || $newState->getPendingApothecary() !== null || $newState->getPendingGrab() !== null
            || $newState->getPendingStandFirm() !== null || $newState->hasPendingReplayQuestion()) {
            return [
                'state' => $newState,
                'events' => $allEvents,
                'isSuccess' => $result->isSuccess(),
                'isTurnover' => false,
            ];
        }

        // Handle turnover → END_TURN
        if ($result->isTurnover() === true) {
            $endTurnResult = $resolver->resolve($newState, ActionType::END_TURN, []);
            $newState = $endTurnResult->getNewState();
            $allEvents = array_merge($allEvents, $endTurnResult->getEvents());
        }

        // Touchdown check
        $gameFlow = $resolver->getGameFlowResolver();
        $scoringTeam = $gameFlow->checkTouchdown($newState);
        if ($scoringTeam !== null) {
            $tdResult = $gameFlow->resolveTouchdown($newState, $scoringTeam);
            $newState = $tdResult['state'];
            $allEvents = array_merge($allEvents, $tdResult['events']);

            $postResult = $gameFlow->resolvePostTouchdown($newState, $scoringTeam);
            $newState = $postResult['state'];
            $allEvents = array_merge($allEvents, $postResult['events']);
        }

        // Half-time
        if ($newState->getPhase() === GamePhase::HALF_TIME) {
            $htResult = $gameFlow->resolveHalfTime($newState);
            $newState = $htResult['state'];
            $allEvents = array_merge($allEvents, $htResult['events']);
        }

        // AI auto-play for setup
        $aiTeam = $newState->getAiTeam();
        if ($aiTeam !== null && $newState->getActiveTeam() === $aiTeam && $newState->getPhase()->isSetup()
            && $newState->hasPendingReplayQuestion() === false) {
            $newState = $this->aiCoach->setupFormation($newState, $aiTeam);
            $setupResult = $resolver->resolve($newState, ActionType::END_SETUP, []);
            $newState = $setupResult->getNewState();
            $allEvents = array_merge($allEvents, $setupResult->getEvents());
        }

        // AI auto-play for turn — ne, čeká-li kouč-člověk na lékárníka (review 16.10.: např. Throw a Rock
        //   ve výkopu po END_SETUP AI; AI by jinak volbu odpověděla sama nebo ukončila tah)
        if ($aiTeam !== null && $newState->getActiveTeam() === $aiTeam && $newState->getPhase()->isPlayable()
            && $newState->getPendingApothecary() === null && $newState->getPendingStandFirm() === null
            && $newState->hasPendingReplayQuestion() === false) {
            $aiTurnService = new AITurnService($this->aiCoach, $this->rulesEngine, $lide);
            if ($this->gameLogger !== null) {
                $aiTurnService->setGameLogger($this->gameLogger);
            }
            $aiResult = $aiTurnService->playTurn($newState, $this->dice);
            $newState = $aiResult['state'];
            $allEvents = array_merge($allEvents, $aiResult['events']);
        }

        // Log result at game over
        if ($this->gameLogger !== null && $newState->getPhase() === GamePhase::GAME_OVER) {
            $this->gameLogger->logResult($newState);
            $this->gameLogger->close();
        }

        return [
            'state' => $newState,
            'events' => $allEvents,
            'isSuccess' => $result->isSuccess(),
            'isTurnover' => $result->isTurnover(),
        ];
    }

}
