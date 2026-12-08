<?php

declare(strict_types=1);

namespace App\Tests\Enum;

use App\Enum\PlayerStatus;
use PHPUnit\Framework\TestCase;

final class PlayerStatusTest extends TestCase
{
    public function testValues(): void
    {
        self::assertSame('active', PlayerStatus::ACTIVE->value);
        self::assertSame('injured', PlayerStatus::INJURED->value);
        self::assertSame('dead', PlayerStatus::DEAD->value);
        self::assertSame('retired', PlayerStatus::RETIRED->value);
        self::assertCount(4, PlayerStatus::cases());
    }

    public function testIsAvailable(): void
    {
        self::assertTrue(PlayerStatus::ACTIVE->isAvailable());
        self::assertFalse(PlayerStatus::INJURED->isAvailable());
        self::assertFalse(PlayerStatus::DEAD->isAvailable());
        self::assertFalse(PlayerStatus::RETIRED->isAvailable());
    }
}
