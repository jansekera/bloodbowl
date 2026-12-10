<?php

declare(strict_types=1);

namespace App\Tests\Engine;

use App\DTO\GameState;
use App\DTO\MatchPlayerDTO;
use App\DTO\PendingGrabDTO;
use App\Engine\RulesEngine;
use App\Enum\ActionType;
use App\Enum\SkillName;
use App\Enum\TeamSide;
use App\ValueObject\Position;
use PHPUnit\Framework\TestCase;

/**
 * P339 (mutační testy RulesEngine 10. 12. 2026): kam se hráč vůbec hne, cíle faulu a Hypnotic Gaze (víc cílů,
 * jen sousední, jen ve správném stavu), cíl bomby, odpověď na Grab a oba cíle Multiple Block.
 */
final class DalsiAkceCileTest extends TestCase
{
    /**
     * @param list<MatchPlayerDTO> $hraci
     * @return list<int>
     */
    private static function id(array $hraci): array
    {
        $id = array_map(static fn(MatchPlayerDTO $p): int => $p->getId(), $hraci);
        sort($id);

        return $id;
    }

    private static function nabizePohyb(GameState $s, int $id): bool
    {
        return array_any((PravidlaHry::nove())->getAvailableActions($s), static fn(array $a): bool => $a['type'] === ActionType::MOVE->value && ($a['playerId'] ?? null) === $id);
    }

    /** Pohyb se nabídne, jen když je vedle volné pole na hřišti; ležící může vždy aspoň vstát (ř. 670-672). */
    public function testPohybJenSVolnymSousednimPolem(): void
    {
        $roh = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 0, 0, id: 1)
            ->addPlayer(TeamSide::AWAY, 1, 0, id: 2)
            ->addPlayer(TeamSide::AWAY, 0, 1, id: 3)
            ->withBallOffPitch();
        self::assertTrue(self::nabizePohyb($roh->build(), 1), 'v rohu volné (1,1)');
        self::assertFalse(self::nabizePohyb($roh->addPlayer(TeamSide::AWAY, 1, 1, id: 4)->build(), 1), 'v rohu obklíčen — mimo hřiště se nejde');

        $b = (new GameStateBuilder())->addPlayer(TeamSide::HOME, 5, 5, id: 1);
        $id = 10;
        foreach ((new Position(5, 5))->getAdjacentPositions() as $p) {
            $b = $b->addPlayer(TeamSide::AWAY, $p->getX(), $p->getY(), id: $id++);
        }
        $obklicen = $b->withBallOffPitch()->build();
        self::assertFalse(self::nabizePohyb($obklicen, 1), 'obklíčen ze všech osmi stran');
        self::assertTrue(self::nabizePohyb($obklicen->withPlayer($obklicen->requirePlayer(1)->withState(\App\Enum\PlayerState::PRONE)), 1), 'ležící vstane na místě');
    }

    public function testCileFauluSousedniLeziciAOmraceni(): void
    {
        $s = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, id: 1)
            ->addPronePlayer(TeamSide::AWAY, 6, 5, id: 2)
            ->addPronePlayer(TeamSide::AWAY, 4, 4, id: 3)
            ->addPlayer(TeamSide::AWAY, 5, 6, id: 4)
            ->addPronePlayer(TeamSide::AWAY, 9, 9, id: 5)
            ->withBallOffPitch()
            ->build();
        $s = $s->withPlayer($s->requirePlayer(3)->withState(\App\Enum\PlayerState::STUNNED));
        $pravidla = PravidlaHry::nove();

        self::assertSame([2, 3], self::id($pravidla->getFoulTargets($s, $s->requirePlayer(1))), 'stojící 4 a vzdálený 5 ne');
        $jednal = $s->requirePlayer(1)->withHasActed(true)->withHasMoved(true);
        self::assertSame([], $pravidla->getFoulTargets($s->withPlayer($jednal), $jednal));
    }

    public function testCileHypnotickehoPohleduSousedniStojici(): void
    {
        $s = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, skills: [SkillName::HypnoticGaze], id: 1)
            ->addPlayer(TeamSide::AWAY, 6, 5, id: 2)
            ->addPlayer(TeamSide::AWAY, 4, 4, id: 3)
            ->addPronePlayer(TeamSide::AWAY, 5, 6, id: 4)
            ->addPlayer(TeamSide::AWAY, 9, 9, id: 5)
            ->withBallOffPitch()
            ->build();
        $pravidla = PravidlaHry::nove();

        self::assertSame([2, 3], self::id($pravidla->getHypnoticGazeTargets($s, $s->requirePlayer(1))), 'ležící 4 a vzdálený 5 ne');
        $jednal = $s->requirePlayer(1)->withHasActed(true)->withHasMoved(true);
        self::assertSame([], $pravidla->getHypnoticGazeTargets($s->withPlayer($jednal), $jednal));
        $bezSkillu = $s->requirePlayer(1)->withSkills([]);
        self::assertSame([], $pravidla->getHypnoticGazeTargets($s->withPlayer($bezSkillu), $bezSkillu));
    }

    public function testBombaCilSObemaSouradnicemi(): void
    {
        $s = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, skills: [SkillName::Bombardier], id: 1)
            ->addPlayer(TeamSide::AWAY, 15, 5, id: 2)
            ->withBallOffPitch()
            ->build();
        $pravidla = PravidlaHry::nove();

        self::assertSame(['Target position (targetX, targetY) is required'], $pravidla->validate($s, ActionType::BOMB_THROW, ['playerId' => 1, 'targetX' => 8]));
        self::assertSame(['Target position (targetX, targetY) is required'], $pravidla->validate($s, ActionType::BOMB_THROW, ['playerId' => 1, 'targetY' => 5]));
    }

    /** Odpověď na Grab (P224): boolean `use`; při „ano“ obě souřadnice celé a jen z nabídky. */
    public function testOdpovedNaGrab(): void
    {
        $s = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, id: 1)
            ->addPlayer(TeamSide::AWAY, 6, 5, id: 2)
            ->withBallOffPitch()
            ->build()
            ->withPendingGrab(new PendingGrabDTO('block', 1, 2, [new Position(7, 4)]));
        $pravidla = PravidlaHry::nove();

        self::assertSame(['use must be a boolean'], $pravidla->validate($s, ActionType::RESOLVE_GRAB, []));
        self::assertSame([], $pravidla->validate($s, ActionType::RESOLVE_GRAB, ['use' => false]));
        self::assertSame(['x and y are required when using Grab'], $pravidla->validate($s, ActionType::RESOLVE_GRAB, ['use' => true, 'x' => 7]));
        self::assertSame(['x and y are required when using Grab'], $pravidla->validate($s, ActionType::RESOLVE_GRAB, ['use' => true, 'x' => 7, 'y' => '4']));
        self::assertSame(['x and y are required when using Grab'], $pravidla->validate($s, ActionType::RESOLVE_GRAB, ['use' => true, 'x' => '7', 'y' => 4]));
        self::assertSame(['Grab square must be an empty square adjacent to the opponent'], $pravidla->validate($s, ActionType::RESOLVE_GRAB, ['use' => true, 'x' => 7, 'y' => 5]));
        self::assertSame([], $pravidla->validate($s, ActionType::RESOLVE_GRAB, ['use' => true, 'x' => 7, 'y' => 4]));
    }

    /** Multiple Block (ř. 8298-8306): OBA cíle sousední — kontroluje se i druhý. */
    public function testMultipleBlockObaCileSousedni(): void
    {
        $s = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, skills: [SkillName::MultipleBlock], id: 1)
            ->addPlayer(TeamSide::AWAY, 6, 5, id: 2)
            ->addPlayer(TeamSide::AWAY, 4, 5, id: 3)
            ->addPlayer(TeamSide::AWAY, 9, 9, id: 4)
            ->withBallOffPitch()
            ->build();
        $pravidla = PravidlaHry::nove();

        self::assertSame([], $pravidla->validate($s, ActionType::MULTIPLE_BLOCK, ['playerId' => 1, 'targetId' => 2, 'targetId2' => 3]));
        self::assertSame(['Target must be adjacent to block'], $pravidla->validate($s, ActionType::MULTIPLE_BLOCK, ['playerId' => 1, 'targetId' => 4, 'targetId2' => 3]));
        self::assertSame(['Target must be adjacent to block'], $pravidla->validate($s, ActionType::MULTIPLE_BLOCK, ['playerId' => 1, 'targetId' => 2, 'targetId2' => 4]));
    }
}
