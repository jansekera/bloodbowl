<?php

declare(strict_types=1);

namespace App\Controller;

use App\Enum\ActionType;
use App\Http\JsonApi;
use App\Http\Input;
use App\Exception\ForbiddenException;
use App\Exception\NotFoundException;
use App\Exception\ValidationException;
use App\Service\AuthService;
use App\Service\MatchService;

final class MatchApiController
{
    use JsonApi;

    public function __construct(
        private readonly AuthService $authService,
        private readonly MatchService $matchService,
    ) {}

    public function create(): void
    {
        $coach = $this->authService->requireAuth();
        $body = $this->getJsonBody();

        $homeTeamId = Input::intOr($body, 'home_team_id', 0);
        $awayTeamId = Input::intOr($body, 'away_team_id', 0);

        try {
            $gameState = $this->matchService->createMatch(
                $homeTeamId,
                $awayTeamId,
                $coach->getId(),
            );

            $this->json([
                'data' => $gameState->toClientArray(),
                '_links' => [
                    'self' => ['href' => "/api/v1/matches/{$gameState->getMatchId()}"],
                    'state' => ['href' => "/api/v1/matches/{$gameState->getMatchId()}/state"],
                    'actions' => ['href' => "/api/v1/matches/{$gameState->getMatchId()}/actions", 'method' => 'POST'],
                ],
            ], 201);
        } catch (ForbiddenException $e) {
            $this->json(['error' => $e->getMessage()], 403);
        } catch (ValidationException $e) {
            $this->json(['errors' => $e->getErrors()], 422);
        } catch (NotFoundException $e) {
            $this->json(['error' => $e->getMessage()], 404);
        }
    }

    public function getState(int $matchId): void
    {
        try {
            $state = $this->matchService->getGameState($matchId);

            $this->json([
                'data' => $state->toClientArray(),
                '_links' => [
                    'self' => ['href' => "/api/v1/matches/{$matchId}/state"],
                    'actions' => ['href' => "/api/v1/matches/{$matchId}/actions", 'method' => 'POST'],
                    'events' => ['href' => "/api/v1/matches/{$matchId}/events"],
                ],
            ]);
        } catch (NotFoundException $e) {
            $this->json(['error' => $e->getMessage()], 404);
        }
    }

    public function submitAction(int $matchId): void
    {
        $coach = $this->authService->requireAuth();
        $body = $this->getJsonBody();

        $actionType = ActionType::tryFrom(Input::stringOr($body, 'action', ''));
        if ($actionType === null) {
            $this->json(['error' => 'Invalid action type'], 400);
            return;
        }

        /** @var array<string, mixed> */
        $params = (array) ($body['params'] ?? []);

        try {
            $result = $this->matchService->submitAction($matchId, $actionType, $params, $coach->getId());

            $this->json([
                'data' => $result->toArray(),
                'state' => $result->getNewState()->toClientArray(),
                '_links' => [
                    'state' => ['href' => "/api/v1/matches/{$matchId}/state"],
                    'actions' => ['href' => "/api/v1/matches/{$matchId}/actions", 'method' => 'POST'],
                ],
            ]);
        } catch (ValidationException $e) {
            $this->json(['errors' => $e->getErrors()], 422);
        } catch (NotFoundException $e) {
            $this->json(['error' => $e->getMessage()], 404);
        } catch (\InvalidArgumentException $e) {
            $this->json(['error' => $e->getMessage()], 400);
        }
    }

    public function getValidMoves(int $matchId, int $playerId): void
    {
        $this->stateLinked($matchId, function () use ($matchId, $playerId): mixed {
            return $this->matchService->getValidMoveTargets($matchId, $playerId);
        });
    }

    public function getAvailableActions(int $matchId): void
    {
        $this->stateLinked($matchId, function () use ($matchId): mixed {
            return $this->matchService->getAvailableActions($matchId);
        });
    }

    public function getBlockTargets(int $matchId, int $playerId): void
    {
        $this->stateLinked($matchId, function () use ($matchId, $playerId): mixed {
            // `?action=blitz`: cíle rány v Blitzu (i po pohybu); jinak cíle akce Block.
            return $this->matchService->getBlockTargets($matchId, $playerId, ($_GET['action'] ?? '') === 'blitz');
        });
    }

    public function getPassTargets(int $matchId, int $playerId): void
    {
        $this->stateLinked($matchId, function () use ($matchId, $playerId): mixed {
            return $this->matchService->getPassTargets($matchId, $playerId);
        });
    }

    public function getHandOffTargets(int $matchId, int $playerId): void
    {
        $this->stateLinked($matchId, function () use ($matchId, $playerId): mixed {
            return $this->matchService->getHandOffTargets($matchId, $playerId);
        });
    }

    public function getFoulTargets(int $matchId, int $playerId): void
    {
        $this->stateLinked($matchId, function () use ($matchId, $playerId): mixed {
            return $this->matchService->getFoulTargets($matchId, $playerId);
        });
    }

    public function getEvents(int $matchId): void
    {
        $this->stateLinked($matchId, function () use ($matchId): mixed {
            $all = ($_GET['all'] ?? '') === '1';
            return $all
                ? $this->matchService->getAllEvents($matchId)
                : $this->matchService->getRecentEvents($matchId);
        });
    }



    /**
     * Data k zápasu s odkazem na jeho stav; neexistující zápas / hráč ⇒ 404 (R37: dřív šestkrát týž blok).
     *
     * @param callable(): mixed $data
     */
    private function stateLinked(int $matchId, callable $data): void
    {
        try {
            $this->json([
                'data' => $data(),
                '_links' => [
                    'state' => ['href' => "/api/v1/matches/{$matchId}/state"],
                ],
            ]);
        } catch (NotFoundException $e) {
            $this->json(['error' => $e->getMessage()], 404);
        }
    }
}
