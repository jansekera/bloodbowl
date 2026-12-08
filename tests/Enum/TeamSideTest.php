<?php

declare(strict_types=1);

namespace App\Tests\Enum;

use App\Enum\TeamSide;
use PHPUnit\Framework\TestCase;

final class TeamSideTest extends TestCase
{
    public function testOpponent(): void
    {
        self::assertSame(TeamSide::AWAY, TeamSide::HOME->opponent());
        self::assertSame(TeamSide::HOME, TeamSide::AWAY->opponent());
    }
}
