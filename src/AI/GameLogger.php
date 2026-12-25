<?php

declare(strict_types=1);

namespace App\AI;

use App\DTO\GameEvent;
use App\DTO\GameState;
use App\Enum\TeamSide;

final class GameLogger
{
    /** @var resource|null */
    private $handle = null;

    public function __construct(private readonly string $outputPath) {}

    /**
     * Log a decision point: state features from a given perspective.
     */
    public function logState(GameState $state, TeamSide $perspective): void
    {
        $features = FeatureExtractor::extract($state, $perspective);

        $record = [
            'type' => 'state',
            'half' => $state->getHalf(),
            'turn' => $state->getTeamState($perspective)->getTurnNumber(),
            'features' => $features,
            'perspective' => $perspective->value,
        ];

        $this->writeLine($record);
    }

    /**
     * Log final game result.
     */
    public function logResult(GameState $state): void
    {
        $homeScore = $state->getHomeTeam()->getScore();
        $awayScore = $state->getAwayTeam()->getScore();

        $winner = null;
        if ($homeScore > $awayScore) {
            $winner = 'home';
        } elseif ($awayScore > $homeScore) {
            $winner = 'away';
        }

        $record = [
            'type' => 'result',
            'home_score' => $homeScore,
            'away_score' => $awayScore,
            'winner' => $winner,
        ];

        $this->writeLine($record);
    }

    /**
     * Událost hry (kuchař a Leader z `cli/simulate.php`, `vypisUdalostiPolocasu`). Čtenáři logu berou jen `state` a `result`.
     */
    public function logEvent(GameEvent $event): void
    {
        $this->writeLine([
            'type' => 'event',
            'event' => $event->getType(),
            'description' => $event->getDescription(),
            'data' => $event->getData(),
        ]);
    }

    public function close(): void
    {
        if ($this->handle !== null) {
            fclose($this->handle);
            $this->handle = null;
        }
    }

    /**
     * @param array<string, mixed> $record
     */
    private function writeLine(array $record): void
    {
        if ($this->handle === null) {
            $dir = dirname($this->outputPath);
            if (is_dir($dir) === false) {
                mkdir($dir, 0777, true);
            }
            $h = fopen($this->outputPath, 'a');
            if ($h === false) {
                return;
            }
            $this->handle = $h;
        }

        fwrite($this->handle, json_encode($record, JSON_UNESCAPED_UNICODE) . "\n");
    }
}
