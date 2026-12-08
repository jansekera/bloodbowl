<?php

declare(strict_types=1);

namespace App\Tests\DTO;

use App\DTO\BallState;
use App\ValueObject\Position;
use PHPUnit\Framework\TestCase;

final class BallStateTest extends TestCase
{
    public function testOnGround(): void
    {
        $ball = BallState::onGround(new Position(5, 5));
        self::assertFalse($ball->isHeld());
        self::assertNull($ball->getCarrierId());
        self::assertTrue($ball->isOnPitch());
        self::assertSame(5, $ball->getPosition()?->getX());
    }

    public function testCarried(): void
    {
        $ball = BallState::carried(new Position(5, 5), 7);
        self::assertTrue($ball->isHeld());
        self::assertSame(7, $ball->getCarrierId());
        self::assertTrue($ball->isOnPitch());
    }

    public function testOffPitch(): void
    {
        $ball = BallState::offPitch();
        self::assertFalse($ball->isHeld());
        self::assertNull($ball->getCarrierId());
        self::assertFalse($ball->isOnPitch());
    }

    public function testSerializationRoundTrip(): void
    {
        $ball = BallState::carried(new Position(10, 7), 3);
        $array = $ball->toArray();
        $restored = BallState::fromArray($array);

        self::assertTrue($restored->isHeld());
        self::assertSame(3, $restored->getCarrierId());
        self::assertSame(10, $restored->getPosition()?->getX());
        self::assertSame(7, $restored->requirePosition()->getY());
    }
}
