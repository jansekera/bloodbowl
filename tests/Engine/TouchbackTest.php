<?php

declare(strict_types=1);

namespace App\Tests\Engine;

use App\DTO\GameState;
use App\Engine\BallResolver;
use App\Engine\FixedDiceRoller;
use App\Engine\InjuryResolver;
use App\Engine\KickoffResolver;
use App\Engine\ScatterCalculator;
use App\Engine\TacklezoneCalculator;
use App\Enum\PlayerState;
use App\Enum\SkillName;
use App\Enum\TeamSide;
use App\ValueObject\Position;
use PHPUnit\Framework\TestCase;

/**
 * P360 (12. 12. 2026, převod C++ review #9 z 2. 10.): touchback (ř. 280-282 „must give the ball to any player in his
 * team“) jen hráči, který míč nést může — stojícímu, ne No Hands (ř. 8318-8320). Volba AI jako C++: Sure Hands, pak
 * nejhlubší od lajny kopajících (x 13). Nikdo ⇒ míč doprostřed poloviny (6,7), z obsazeného pole odraz (ř. 857-858).
 */
final class TouchbackTest extends TestCase
{
    /**
     * @param list<int> $kostky
     * @return array{state: GameState, events: list<\App\DTO\GameEvent>}
     */
    private function touchback(GameState $s, array $kostky = [], TeamSide $prijima = TeamSide::HOME): array
    {
        $dice = new FixedDiceRoller($kostky);
        $scatter = new ScatterCalculator();
        $tz = new TacklezoneCalculator();

        return (new KickoffResolver($dice, $scatter, new BallResolver($dice, $tz, $scatter), new InjuryResolver(), $tz))->resolveTouchback($s, $prijima);
    }

    public function testJenStojiciSRukama(): void
    {
        $s = (new GameStateBuilder())
            ->addPronePlayer(TeamSide::HOME, 1, 7, id: 1)
            ->addPlayer(TeamSide::HOME, 2, 7, skills: [SkillName::NoHands], id: 2)
            ->addPlayer(TeamSide::HOME, 3, 7, id: 3)
            ->addPlayer(TeamSide::HOME, 9, 7, id: 4)
            ->build();
        $s = $s->withPlayer($s->requirePlayer(3)->withState(PlayerState::STUNNED));

        self::assertSame(4, $this->touchback($s)['state']->getBall()->getCarrierId());
    }

    /** Volba: Sure Hands před hloubkou, jinak nejhlubší (nejdál od lajny kopajících). */
    public function testSureHandsPakNejhlubsi(): void
    {
        $b = (new GameStateBuilder())->addPlayer(TeamSide::HOME, 2, 7, id: 1)->addPlayer(TeamSide::HOME, 8, 7, id: 2);
        self::assertSame(1, $this->touchback($b->build())['state']->getBall()->getCarrierId(), 'nejhlubší');

        $s = $b->addPlayer(TeamSide::HOME, 10, 3, skills: [SkillName::SureHands], id: 3)->build();
        self::assertSame(3, $this->touchback($s)['state']->getBall()->getCarrierId(), 'Sure Hands');
    }

    /** Nikdo míč nést nemůže ⇒ leží doprostřed poloviny; z pole ležícího hráče se odrazí. */
    public function testNikdoNemuzeMicNaZem(): void
    {
        $volno = (new GameStateBuilder())->addPronePlayer(TeamSide::HOME, 3, 3, id: 1)->build();
        $r = $this->touchback($volno);
        self::assertNull($r['state']->getBall()->getCarrierId());
        self::assertEquals(new Position(6, 7), $r['state']->getBall()->getPosition());

        $hoste = (new GameStateBuilder())->addPronePlayer(TeamSide::AWAY, 20, 3, id: 2)->build();
        self::assertEquals(new Position(19, 7), $this->touchback($hoste, [], TeamSide::AWAY)['state']->getBall()->getPosition(), 'střed poloviny hostů');

        $obsazeno = (new GameStateBuilder())->addPronePlayer(TeamSide::HOME, 6, 7, id: 1)->build();
        $r = $this->touchback($obsazeno, [3]);   // odraz D8 3 = východ
        self::assertEquals(new Position(7, 7), $r['state']->getBall()->getPosition());
    }
}
