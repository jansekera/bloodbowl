<?php

declare(strict_types=1);

namespace App\Tests\Enum;

use App\Enum\TeamStatus;
use PHPUnit\Framework\TestCase;

final class TeamStatusTest extends TestCase
{
    public function testValues(): void
    {
        self::assertSame('active', TeamStatus::ACTIVE->value);
        self::assertSame('retired', TeamStatus::RETIRED->value);
        self::assertCount(2, TeamStatus::cases());
    }

    public function testFromString(): void
    {
        self::assertSame(TeamStatus::ACTIVE, TeamStatus::from('active'));
        self::assertSame(TeamStatus::RETIRED, TeamStatus::from('retired'));
    }
}
