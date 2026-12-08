<?php

declare(strict_types=1);

namespace App\Tests\AI;

use App\AI\AICoachInterface;
use App\AI\GreedyAICoach;
use App\AI\LearningAICoach;
use App\AI\RandomAICoach;
use App\Tests\Engine\GameStateBuilder;
use App\Enum\PlayerState;
use App\Enum\TeamSide;
use PHPUnit\Framework\Attributes\DataProvider;
use PHPUnit\Framework\TestCase;

/**
 * Sweltering Heat (`rules_bb2016.txt` ř. 1477-1481): „On a roll of 1 the player collapses and may not be set up for the
 * next kick-off.“ Rozestavení enginu (SetupHandler) zkolabované vynechávalo, rozestavení AI koučů ne — nalezeno
 * 8.12.2026 při R37 (tři kopie téhož rozestavení, jen jedna znala pravidlo).
 */
final class AiSetupRespectsSwelteringHeatTest extends TestCase
{
    /** @return iterable<string, array{AICoachInterface}> */
    public static function coaches(): iterable
    {
        yield 'Greedy' => [new GreedyAICoach()];
        yield 'Random' => [new RandomAICoach()];
        yield 'Learning' => [new LearningAICoach(null, 0.0)];
    }

    #[DataProvider('coaches')]
    public function testACollapsedPlayerIsNotSetUp(AICoachInterface $coach): void
    {
        $builder = (new GameStateBuilder())->withActiveTeam(TeamSide::HOME);
        for ($i = 1; $i <= 4; $i++) {
            $builder->addPlayer(TeamSide::HOME, 1, $i, id: $i);
        }
        $state = $builder->build();
        foreach ([1, 2, 3, 4] as $id) {
            $p = $state->requirePlayer($id)->withPosition(null)->withState(PlayerState::OFF_PITCH);
            $state = $state->withPlayer($id === 1 ? $p->withOutNextSetup(true) : $p);
        }

        $after = $coach->setupFormation($state, TeamSide::HOME);

        self::assertSame(PlayerState::OFF_PITCH, $after->requirePlayer(1)->getState(), 'zkolabovaný hráč nesmí na hřiště');
        foreach ([2, 3, 4] as $id) {
            self::assertSame(PlayerState::STANDING, $after->requirePlayer($id)->getState(), "pozitivní kontrola: hráč {$id} postaven");
        }
    }
}
