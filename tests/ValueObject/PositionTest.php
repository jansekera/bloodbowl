<?php

declare(strict_types=1);

namespace App\Tests\ValueObject;

use App\ValueObject\Position;
use PHPUnit\Framework\TestCase;

final class PositionTest extends TestCase
{
    public function testGetters(): void
    {
        $pos = new Position(5, 7);

        self::assertSame(5, $pos->getX());
        self::assertSame(7, $pos->getY());
    }

    public function testIsOnPitch(): void
    {
        self::assertTrue((new Position(0, 0))->isOnPitch());
        self::assertTrue((new Position(25, 14))->isOnPitch());
        self::assertTrue((new Position(13, 7))->isOnPitch());

        self::assertFalse((new Position(-1, 0))->isOnPitch());
        self::assertFalse((new Position(0, -1))->isOnPitch());
        self::assertFalse((new Position(26, 0))->isOnPitch());
        self::assertFalse((new Position(0, 15))->isOnPitch());
    }

    public function testIsInEndZone(): void
    {
        // Home end zone is x=0
        self::assertTrue((new Position(0, 7))->isInEndZone(true));
        self::assertFalse((new Position(1, 7))->isInEndZone(true));

        // Away end zone is x=25
        self::assertTrue((new Position(25, 7))->isInEndZone(false));
        self::assertFalse((new Position(24, 7))->isInEndZone(false));
    }

    public function testIsInWideZone(): void
    {
        // Wide zones: y < 4 or y >= 11
        self::assertTrue((new Position(13, 0))->isInWideZone());
        self::assertTrue((new Position(13, 3))->isInWideZone());
        self::assertFalse((new Position(13, 4))->isInWideZone());
        self::assertFalse((new Position(13, 10))->isInWideZone());
        self::assertTrue((new Position(13, 11))->isInWideZone());
        self::assertTrue((new Position(13, 14))->isInWideZone());
    }

    public function testDistanceTo(): void
    {
        $pos1 = new Position(5, 5);

        self::assertSame(0, $pos1->distanceTo(new Position(5, 5)));
        self::assertSame(1, $pos1->distanceTo(new Position(6, 5)));
        self::assertSame(1, $pos1->distanceTo(new Position(6, 6)));
        self::assertSame(3, $pos1->distanceTo(new Position(8, 7)));
    }

    public function testEquals(): void
    {
        $pos1 = new Position(3, 7);
        $pos2 = new Position(3, 7);
        $pos3 = new Position(3, 8);

        self::assertTrue($pos1->equals($pos2));
        self::assertFalse($pos1->equals($pos3));
    }

    public function testGetAdjacentPositions(): void
    {
        // Center position: 8 adjacent
        $center = new Position(5, 5);
        $adjacent = $center->getAdjacentPositions();
        self::assertCount(8, $adjacent);

        // Corner position: 3 adjacent
        $corner = new Position(0, 0);
        $adjacent = $corner->getAdjacentPositions();
        self::assertCount(3, $adjacent);

        // Edge position: 5 adjacent
        $edge = new Position(0, 5);
        $adjacent = $edge->getAdjacentPositions();
        self::assertCount(5, $adjacent);
    }

    public function testToArray(): void
    {
        $pos = new Position(5, 7);
        self::assertSame(['x' => 5, 'y' => 7], $pos->toArray());
    }

    public function testToString(): void
    {
        $pos = new Position(5, 7);
        self::assertSame('(5,7)', (string) $pos);
    }

    // R37: krok k cíli — jedno místo pro výkop (Kick-Off Return) i Pass Block
    public function testStepTowardMovesOneSquareIncludingDiagonals(): void
    {
        $from = new Position(5, 5);
        self::assertTrue((new Position(6, 6))->equals($from->stepToward(new Position(9, 8)) ?? new Position(0, 0)));
        self::assertTrue((new Position(4, 5))->equals($from->stepToward(new Position(1, 5)) ?? new Position(0, 0)));
        self::assertTrue((new Position(5, 4))->equals($from->stepToward(new Position(5, 0)) ?? new Position(0, 0)));
        self::assertNull($from->stepToward(new Position(5, 5)), 'už stojí na cíli');
    }
}
