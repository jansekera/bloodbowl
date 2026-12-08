<?php

declare(strict_types=1);

namespace App\Tests\Enum;

use App\Enum\ActionType;
use PHPUnit\Framework\TestCase;

final class ActionTypeTest extends TestCase
{
    public function testRequiresPlayer(): void
    {
        self::assertTrue(ActionType::MOVE->requiresPlayer());
        self::assertTrue(ActionType::BLOCK->requiresPlayer());
        self::assertFalse(ActionType::END_TURN->requiresPlayer());
        self::assertFalse(ActionType::END_SETUP->requiresPlayer());
    }

    public function testOncePerTurn(): void
    {
        self::assertTrue(ActionType::BLITZ->isOncePerTurn());
        self::assertTrue(ActionType::PASS->isOncePerTurn());
        self::assertTrue(ActionType::FOUL->isOncePerTurn());
        self::assertFalse(ActionType::MOVE->isOncePerTurn());
        self::assertFalse(ActionType::BLOCK->isOncePerTurn());
    }
}
