<?php

declare(strict_types=1);

namespace Tests\Engine;

use App\Engine\ScatterCalculator;
use App\Enum\TeamSide;
use App\ValueObject\Position;
use PHPUnit\Framework\TestCase;

final class ScatterCalculatorTest extends TestCase
{
    private ScatterCalculator $calc;

    protected function setUp(): void
    {
        $this->calc = new ScatterCalculator();
    }

    public function testScatterOnceNorth(): void
    {
        $result = $this->calc->scatterOnce(new Position(10, 7), 1);
        self::assertEquals(10, $result->getX());
        self::assertEquals(6, $result->getY());
    }

    public function testScatterOnceNorthEast(): void
    {
        $result = $this->calc->scatterOnce(new Position(10, 7), 2);
        self::assertEquals(11, $result->getX());
        self::assertEquals(6, $result->getY());
    }

    public function testScatterOnceEast(): void
    {
        $result = $this->calc->scatterOnce(new Position(10, 7), 3);
        self::assertEquals(11, $result->getX());
        self::assertEquals(7, $result->getY());
    }

    public function testScatterOnceSouthWest(): void
    {
        $result = $this->calc->scatterOnce(new Position(10, 7), 6);
        self::assertEquals(9, $result->getX());
        self::assertEquals(8, $result->getY());
    }

    public function testScatterWithDistanceEast3(): void
    {
        $result = $this->calc->scatterWithDistance(new Position(10, 7), 3, 3);
        self::assertEquals(13, $result->getX());
        self::assertEquals(7, $result->getY());
    }

    public function testScatterWithDistanceSouth5(): void
    {
        $result = $this->calc->scatterWithDistance(new Position(10, 7), 5, 5);
        self::assertEquals(10, $result->getX());
        self::assertEquals(12, $result->getY());
    }

    public function testScatterOffPitch(): void
    {
        $result = $this->calc->scatterOnce(new Position(0, 0), 8); // NW from corner
        self::assertFalse($result->isOnPitch());
    }

    public function testScatterWithDistanceOffPitch(): void
    {
        $result = $this->calc->scatterWithDistance(new Position(3, 7), 7, 6); // W by 6
        self::assertEquals(-3, $result->getX());
        self::assertFalse($result->isOnPitch());
    }

    public function testIsInReceivingHalfHomeReceives(): void
    {
        self::assertTrue($this->calc->isInReceivingHalf(new Position(5, 7), TeamSide::HOME));
        self::assertTrue($this->calc->isInReceivingHalf(new Position(12, 7), TeamSide::HOME));
        self::assertFalse($this->calc->isInReceivingHalf(new Position(13, 7), TeamSide::HOME));
        self::assertFalse($this->calc->isInReceivingHalf(new Position(20, 7), TeamSide::HOME));
    }

    public function testIsInReceivingHalfAwayReceives(): void
    {
        self::assertTrue($this->calc->isInReceivingHalf(new Position(20, 7), TeamSide::AWAY));
        self::assertTrue($this->calc->isInReceivingHalf(new Position(13, 7), TeamSide::AWAY));
        self::assertFalse($this->calc->isInReceivingHalf(new Position(12, 7), TeamSide::AWAY));
        self::assertFalse($this->calc->isInReceivingHalf(new Position(5, 7), TeamSide::AWAY));
    }

    public function testIsInReceivingHalfOffPitchReturnsFalse(): void
    {
        self::assertFalse($this->calc->isInReceivingHalf(new Position(-1, 7), TeamSide::HOME));
        self::assertFalse($this->calc->isInReceivingHalf(new Position(30, 7), TeamSide::AWAY));
    }

    public function testGetDirectionOffset(): void
    {
        self::assertEquals([0, -1], $this->calc->getDirectionOffset(1));
        self::assertEquals([1, 0], $this->calc->getDirectionOffset(3));
        self::assertEquals([0, 1], $this->calc->getDirectionOffset(5));
        self::assertEquals([-1, 0], $this->calc->getDirectionOffset(7));
    }
}
