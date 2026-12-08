<?php

declare(strict_types=1);

namespace App\Tests\Enum;

use App\Enum\GamePhase;
use PHPUnit\Framework\TestCase;

final class GamePhaseTest extends TestCase
{
    public function testPlayable(): void
    {
        self::assertTrue(GamePhase::PLAY->isPlayable());
        self::assertFalse(GamePhase::SETUP->isPlayable());
        self::assertFalse(GamePhase::GAME_OVER->isPlayable());
    }

    public function testSetup(): void
    {
        self::assertTrue(GamePhase::SETUP->isSetup());
        self::assertFalse(GamePhase::PLAY->isSetup());
    }

    public function testFinished(): void
    {
        self::assertTrue(GamePhase::GAME_OVER->isFinished());
        self::assertFalse(GamePhase::PLAY->isFinished());
    }
}
