<?php

declare(strict_types=1);

namespace App\Tests\AI;

use App\AI\AICoachInterface;
use App\AI\GreedyAICoach;
use App\AI\LearningAICoach;
use App\DTO\BallState;
use App\DTO\GameState;
use App\Engine\FixedDiceRoller;
use App\Enum\TeamSide;
use App\Service\AITurnService;
use App\Tests\Engine\GameStateBuilder;
use App\Tests\Engine\PravidlaHry;
use App\ValueObject\Position;
use PHPUnit\Framework\Attributes\DataProvider;
use PHPUnit\Framework\TestCase;

/**
 * P358 (12. 12. 2026, uživatel „1 ano“; jako C++ `policies.cpp` z 2. 10.): v bonusovém kole Blitz! je míč ve vzduchu
 * nad místem dopadu. AI kopajících ho bere jako volný míč — hráč dojde pod něj (stoupnout si tam je legální, při
 * dopadu chytá, ř. 278-279); kdo pod ním už stojí, zůstane. Kopou hosté, míč dopadne na (6,7) v polovině domácích.
 */
final class BlitzBonusoveKoloAiTest extends TestCase
{
    /** @return array<string, array{AICoachInterface}> */
    public static function kouci(): array
    {
        return ['Greedy' => [new GreedyAICoach()], 'Learning' => [new LearningAICoach(null, 0.0)]];
    }

    private static function bonusoveKolo(int $x, int $y): GameState
    {
        $s = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 2, 12, id: 1)
            ->addPlayer(TeamSide::AWAY, $x, $y, agility: 3, id: 10)
            ->withActiveTeam(TeamSide::AWAY)
            ->build()
            ->withKickingTeam(TeamSide::AWAY)
            ->withAiTeam(TeamSide::AWAY)
            ->withBall(BallState::offPitch())
            ->withKickoffLanding(new Position(6, 7));

        return $s->withHomeTeam($s->getHomeTeam()->withTurnNumber(1));
    }

    /** Hráč hostů na (9,7) dojde pod míč a po konci kola ho při dopadu chytí (všechny kostky 4: chycení AG 3 na 4+). */
    #[DataProvider('kouci')]
    public function testHracDojdePodMic(AICoachInterface $kouc): void
    {
        $po = (new AITurnService($kouc, PravidlaHry::nove(), []))->playTurn(self::bonusoveKolo(9, 7), new FixedDiceRoller(array_fill(0, 200, 4)))['state'];

        self::assertSame(10, $po->getBall()->getCarrierId());
        self::assertEquals(new Position(6, 7), $po->requirePlayer(10)->requirePosition());
    }

    /** Kdo už stojí pod míčem, zůstane (dřív by táhl k soupeřově zóně) a chytá. */
    #[DataProvider('kouci')]
    public function testKdoStojiPodMicemZustane(AICoachInterface $kouc): void
    {
        $po = (new AITurnService($kouc, PravidlaHry::nove(), []))->playTurn(self::bonusoveKolo(6, 7), new FixedDiceRoller(array_fill(0, 200, 4)))['state'];

        self::assertEquals(new Position(6, 7), $po->requirePlayer(10)->requirePosition());
        self::assertSame(10, $po->getBall()->getCarrierId());
    }
}
