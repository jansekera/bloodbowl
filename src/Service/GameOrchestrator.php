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
     * Začátek zápasu: rozestavuje-li se první AI (kope, ř. 314), rozestaví se hned a na tahu je kouč-člověk.
     *
     * @return array{state: GameState, events: list<GameEvent>}
     */
    public function zacatekZapasu(GameState $state): array
    {
        $lide = self::lide($state->getAiTeam());
        $resolver = new ActionResolver($this->dice);
        $resolver->setHumanSides($lide);

        return $this->pokracovatZaAi($state, $resolver, $lide);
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
        $lide = self::lide($aiTeam);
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

        // Turnover → konec tahu, touchdown (skóre, ukazatele kol, další výkop) — jedno místo s tahem AI (P355)
        $po = $resolver->dohratAkci($state, $action, $result);
        $dal = $this->pokracovatZaAi($po['state'], $resolver, $lide);
        $newState = $dal['state'];
        $allEvents = array_merge($po['events'], $dal['events']);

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

    /** @return list<TeamSide> strany, za které rozhoduje kouč-člověk (bez AI oba) */
    private static function lide(?TeamSide $aiTeam): array
    {
        return $aiTeam === null ? [TeamSide::HOME, TeamSide::AWAY] : [$aiTeam->opponent()];
    }

    /**
     * Po akci kouče-člověka dohraje, co následuje bez něj: poločas, rozestavení AI (a výkop), tah AI — v libovolném
     * pořadí a opakovaně, dokud není na řadě člověk (nebo konec zápasu). OPRAVENO 13. 12. 2026 (review M4) — dřív
     * jeden průchod v pevném pořadí (poločas → rozestavení AI → tah AI): poločas po posledním tahu AI zůstal viset
     * (fáze HALF_TIME, nikdo na tahu), stejně rozestavení po touchdownu AI v jejím tahu.
     *
     * @param list<TeamSide> $lide
     * @return array{state: GameState, events: list<GameEvent>}
     */
    private function pokracovatZaAi(GameState $state, ActionResolver $resolver, array $lide): array
    {
        $events = [];
        $aiTeam = $state->getAiTeam();
        // poločas, rozestavení, tah AI, rozestavení po jejím touchdownu, bonusové kolo Blitz! … — víc kroků za sebou
        //   nebývá; víc znamená zacyklení (chyba programu, ne tiché předání tahu člověku)
        for ($krok = 0;; $krok++) {
            if ($krok > 8) {
                throw new \LogicException('AI hraje dokola bez kouče-člověka: ' . $state->getPhase()->value);
            }
            if ($state->getPhase() === GamePhase::HALF_TIME) {
                $ht = $resolver->getGameFlowResolver()->resolveHalfTime($state);
                $state = $ht['state'];
                $events = array_merge($events, $ht['events']);
                continue;
            }
            $ceka = $state->hasPendingReplayQuestion() || $state->getPendingApothecary() !== null
                || $state->getPendingStandFirm() !== null;
            if ($aiTeam === null || $state->getActiveTeam() !== $aiTeam || $ceka === true) {
                break;
            }
            if ($state->getPhase()->isSetup() === true) {
                $state = $this->aiCoach->setupFormation($state, $aiTeam);
                // i výkop po rozestavení AI dohrát (touchdown kopajících po Blitz!, P355)
                $po = $resolver->dohratAkci($state, ActionType::END_SETUP, $resolver->resolve($state, ActionType::END_SETUP, []));
                $state = $po['state'];
                $events = array_merge($events, $po['events']);
                continue;
            }
            if ($state->getPhase()->isPlayable() === false) {
                break;
            }
            $aiTurnService = new AITurnService($this->aiCoach, $this->rulesEngine, $lide);
            if ($this->gameLogger !== null) {
                $aiTurnService->setGameLogger($this->gameLogger);
            }
            $tah = $aiTurnService->playTurn($state, $this->dice);
            $state = $tah['state'];
            $events = array_merge($events, $tah['events']);
        }

        return ['state' => $state, 'events' => $events];
    }
}
