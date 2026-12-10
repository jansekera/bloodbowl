<?php

declare(strict_types=1);

namespace App\Service;

use App\AI\AICoachInterface;
use App\AI\GameLogger;
use App\DTO\GameEvent;
use App\DTO\GameState;
use App\Engine\ActionResolver;
use App\Engine\DiceRollerInterface;
use App\Engine\RulesEngine;
use App\Enum\ActionType;

final class AITurnService
{
    private ?GameLogger $gameLogger = null;

    /** @param list<\App\Enum\TeamSide> $interactiveApothecary P206 (b): strany kouče-člověka (P226: i Stand Firm) */
    public function __construct(
        private readonly AICoachInterface $aiCoach,
        private readonly RulesEngine $rulesEngine,
        private readonly array $interactiveApothecary = [],
    ) {}

    public function setGameLogger(GameLogger $logger): void
    {
        $this->gameLogger = $logger;
    }

    /**
     * Play an entire AI turn automatically.
     *
     * @return array{state: GameState, events: list<GameEvent>}
     */
    public function playTurn(GameState $state, DiceRollerInterface $dice): array
    {
        $resolver = new ActionResolver($dice);
        $resolver->setHumanSides($this->interactiveApothecary);
        $allEvents = [];
        $aiTeam = $state->getAiTeam();
        $maxActions = 100;

        for ($i = 0; $i < $maxActions; $i++) {
            if ($state->getActiveTeam() !== $aiTeam || $state->getPhase()->isPlayable() === false
                || $state->getPendingApothecary() !== null || $state->getPendingStandFirm() !== null
                || $state->hasPendingReplayQuestion()) {
                break;
            }

            // Log state before AI decision
            if ($this->gameLogger !== null) {
                $this->gameLogger->logState($state, $aiTeam);
            }

            $decision = $this->aiCoach->decideAction($state, $this->rulesEngine);
            $action = $decision['action'];
            $params = $decision['params'];

            $pred = $state;
            $result = $resolver->resolve($state, $action, $params);
            $state = $result->getNewState();

            // P206 (b): zranil se hráč kouče-člověka ⇒ tah AI stojí, dokud kouč nerozhodne o lékárníkovi
            //   (turnover akce nese PendingApothecaryDTO a orchestrátor ho dořeší po odpovědi).
            // P226: kouč-člověk odpovídá na Stand Firm svého hráče ⇒ tah AI stojí (blok čeká v pendingBlock)
            // 30.10.2026: kouč-člověk odpovídá na Diving Catch svého hráče ⇒ tah AI stojí (akce se po odpovědi přehraje);
            //   P272: totéž u otázky, kam hodit chycenou bombu
            if ($state->getPendingApothecary() !== null || $state->getPendingStandFirm() !== null
                || $state->hasPendingReplayQuestion()) {
                $allEvents = array_merge($allEvents, $result->getEvents());
                break;
            }

            // turnover, touchdown (i po turnoveru — dřív se tu po turnoveru nekontroloval), ukazatele kol: P355
            $po = $resolver->dohratAkci($pred, $action, $result);
            $state = $po['state'];
            $allEvents = array_merge($allEvents, $po['events']);
            if ($po['turnover'] === true || $po['touchdown'] === true) {
                break;
            }

            if ($action === ActionType::END_TURN) {
                break;
            }
        }

        return ['state' => $state, 'events' => $allEvents];
    }
}
