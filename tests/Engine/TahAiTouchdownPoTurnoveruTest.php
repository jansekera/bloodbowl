<?php

declare(strict_types=1);

namespace App\Tests\Engine;

use App\AI\AICoachInterface;
use App\DTO\GameState;
use App\Engine\FixedDiceRoller;
use App\Engine\RulesEngine;
use App\Enum\ActionType;
use App\Enum\GamePhase;
use App\Enum\TeamSide;
use App\Service\AITurnService;
use PHPUnit\Framework\TestCase;

/**
 * P355 (10. 12. 2026): tah AI po turnoveru ukončil tah a touchdown nekontroloval — míč, který po pádu nosiče
 * odskočil spoluhráči do koncové zóny, se nezapočítal (ř. 1053-1055: „at the end of any of your players' Actions“). Teď tah AI dohrává akci
 * stejnou cestou jako hra člověka (`ActionResolver::dohratAkci`).
 */
final class TahAiTouchdownPoTurnoveruTest extends TestCase
{
    public function testTouchdownPoPaduNosiceSeVTahuAiZapocita(): void
    {
        $s = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 23, 7, id: 1)
            ->addPlayer(TeamSide::HOME, 25, 7, id: 3)
            ->addPlayer(TeamSide::AWAY, 22, 6, id: 2)
            ->withBallCarried(1)
            ->withNoRerolls()
            ->build()
            ->withAiTeam(TeamSide::HOME);
        $kouc = new class implements AICoachInterface {
            public function decideAction(GameState $state, RulesEngine $rules): array
            {
                return ['action' => ActionType::MOVE, 'params' => ['playerId' => 1, 'x' => 24, 'y' => 7]];
            }

            public function setupFormation(GameState $state, TeamSide $side): GameState
            {
                return $state;
            }
        };

        // úhyb 1 (pád) · brnění 1+1 · odraz D8 3 (východ) na (25,7) · chycení 6 · zbytek pro konec drivu
        $r = (new AITurnService($kouc, PravidlaHry::nove(), []))->playTurn($s, new FixedDiceRoller([1, 1, 1, 3, 6, ...array_fill(0, 40, 4)]));

        self::assertSame(1, $r['state']->getHomeTeam()->getScore());
        self::assertSame(GamePhase::SETUP, $r['state']->getPhase());
    }
}
