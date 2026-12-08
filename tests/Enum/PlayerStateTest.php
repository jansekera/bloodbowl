<?php

declare(strict_types=1);

namespace App\Tests\Enum;

use App\Enum\PlayerState;
use PHPUnit\Framework\TestCase;

final class PlayerStateTest extends TestCase
{
    public function testOnPitch(): void
    {
        self::assertTrue(PlayerState::STANDING->isOnPitch());
        self::assertTrue(PlayerState::PRONE->isOnPitch());
        self::assertTrue(PlayerState::STUNNED->isOnPitch());
        self::assertFalse(PlayerState::KO->isOnPitch());
        self::assertFalse(PlayerState::INJURED->isOnPitch());
        self::assertFalse(PlayerState::OFF_PITCH->isOnPitch());
    }

    public function testCanAct(): void
    {
        self::assertTrue(PlayerState::STANDING->canAct());
        self::assertFalse(PlayerState::PRONE->canAct());
        self::assertFalse(PlayerState::STUNNED->canAct());
    }

    public function testExertsTacklezone(): void
    {
        self::assertTrue(PlayerState::STANDING->exertsTacklezone());
        self::assertFalse(PlayerState::PRONE->exertsTacklezone());
        self::assertFalse(PlayerState::STUNNED->exertsTacklezone());
    }
}
