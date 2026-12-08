<?php

declare(strict_types=1);

namespace App\Controller;

use App\Entity\Team;
use App\Http\JsonApi;
use App\Http\Input;
use App\Repository\TeamRepository;
use App\Service\AuthService;
use App\Service\TeamService;

final class TeamApiController
{
    use JsonApi;

    public function __construct(
        private readonly AuthService $authService,
        private readonly TeamService $teamService,
        private readonly TeamRepository $teamRepository,
    ) {}

    public function list(): void
    {
        $coach = $this->authService->requireAuth();
        $teams = $this->teamRepository->findByCoachId($coach->getId());

        $this->json([
            'data' => array_map(fn($t) => $t->toArray(), $teams),
            '_links' => [
                'self' => ['href' => '/api/v1/teams'],
                'create' => ['href' => '/api/v1/teams', 'method' => 'POST'],
            ],
        ]);
    }

    public function show(int $id): void
    {
        $team = $this->ownTeam($id, withPlayers: true);
        if ($team === null) {
            return;
        }

        $this->json([
            'data' => $team->toArray(),
            '_links' => [
                'self' => ['href' => "/api/v1/teams/{$id}"],
                'collection' => ['href' => '/api/v1/teams'],
                'hire_player' => ['href' => "/api/v1/teams/{$id}/players", 'method' => 'POST'],
                'buy_reroll' => ['href' => "/api/v1/teams/{$id}/rerolls", 'method' => 'POST'],
            ],
        ]);
    }

    public function create(): void
    {
        $coach = $this->authService->requireAuth();
        $body = $this->getJsonBody();

        $raceId = Input::intOr($body, 'race_id', 0);
        $name = Input::stringOr($body, 'name', '');

        $team = $this->teamService->createTeam($coach->getId(), $raceId, $name);
        $this->json([
            'data' => $team->toArray(),
            '_links' => [
                'self' => ['href' => "/api/v1/teams/{$team->getId()}"],
                'collection' => ['href' => '/api/v1/teams'],
            ],
        ], 201);
    }

    public function hirePlayer(int $teamId): void
    {
        if ($this->ownTeam($teamId) === null) {
            return;
        }

        $body = $this->getJsonBody();
        $templateId = Input::intOr($body, 'positional_template_id', 0);
        $playerName = Input::stringOr($body, 'name', '');

        $player = $this->teamService->hirePlayer($teamId, $templateId, $playerName);
        $this->json([
            'data' => $player->toArray(),
            '_links' => [
                'self' => ['href' => "/api/v1/teams/{$teamId}/players/{$player->getId()}"],
                'team' => ['href' => "/api/v1/teams/{$teamId}"],
            ],
        ], 201);
    }

    public function firePlayer(int $teamId, int $playerId): void
    {
        if ($this->ownTeam($teamId) === null) {
            return;
        }

        $this->teamService->firePlayer($teamId, $playerId);
        $this->json(['message' => 'Player retired'], 200);
    }

    public function buyReroll(int $teamId): void
    {
        if ($this->ownTeam($teamId) === null) {
            return;
        }

        $this->teamService->buyReroll($teamId);
        $updatedTeam = $this->teamRepository->findById($teamId);
        $this->json([
            'data' => $updatedTeam?->toArray(),
            'message' => 'Reroll purchased',
        ]);
    }

    public function getAvailableSkills(int $playerId): void
    {
        $coach = $this->authService->requireAuth();

        $result = $this->teamService->getAvailableSkillsForPlayer($playerId, $coach->getId());
        $this->json([
            'data' => $result,
            '_links' => [
                'self' => ['href' => "/api/v1/players/{$playerId}/available-skills"],
                'advance' => ['href' => "/api/v1/players/{$playerId}/advance", 'method' => 'POST'],
            ],
        ]);
    }

    public function advancePlayer(int $playerId): void
    {
        $coach = $this->authService->requireAuth();
        $body = $this->getJsonBody();
        $skillId = Input::intOr($body, 'skill_id', 0);

        $player = $this->teamService->advancePlayer($playerId, $skillId, $coach->getId());
        $this->json([
            'data' => $player->toArray(),
            '_links' => [
                'self' => ['href' => "/api/v1/players/{$playerId}"],
                'available_skills' => ['href' => "/api/v1/players/{$playerId}/available-skills"],
            ],
        ]);
    }

    public function buyApothecary(int $teamId): void
    {
        if ($this->ownTeam($teamId) === null) {
            return;
        }

        $this->teamService->buyApothecary($teamId);
        $updatedTeam = $this->teamRepository->findById($teamId);
        $this->json([
            'data' => $updatedTeam?->toArray(),
            'message' => 'Apothecary hired',
        ]);
    }



    /** Tým přihlášeného kouče, jinak odpověď 404 a null. */
    private function ownTeam(int $teamId, bool $withPlayers = false): ?Team
    {
        $team = $this->teamService->ownedTeam($teamId, $this->authService->requireAuth()->getId(), $withPlayers);
        if ($team === null) {
            $this->json(['error' => 'Team not found'], 404);
        }

        return $team;
    }
}
