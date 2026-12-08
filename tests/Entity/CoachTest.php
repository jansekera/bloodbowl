<?php

declare(strict_types=1);

namespace App\Tests\Entity;

use App\Entity\Coach;
use PHPUnit\Framework\TestCase;

final class CoachTest extends TestCase
{
    public function testFromRow(): void
    {
        $coach = Coach::fromRow([
            'id' => '1',
            'name' => 'TestCoach',
            'email' => 'test@example.com',
            'password_hash' => 'hashed',
            'created_at' => '2025-01-01 00:00:00',
        ]);

        self::assertSame(1, $coach->getId());
        self::assertSame('TestCoach', $coach->getName());
        self::assertSame('test@example.com', $coach->getEmail());
        self::assertSame('hashed', $coach->getPasswordHash());
        self::assertSame('2025-01-01 00:00:00', $coach->getCreatedAt());
    }

    public function testToArrayExcludesPassword(): void
    {
        $coach = Coach::fromRow([
            'id' => '1',
            'name' => 'TestCoach',
            'email' => 'test@example.com',
            'password_hash' => 'secret',
            'created_at' => '2025-01-01 00:00:00',
        ]);

        $array = $coach->toArray();

        self::assertSame(1, $array['id']);
        self::assertSame('TestCoach', $array['name']);
        self::assertSame('test@example.com', $array['email']);
        self::assertArrayNotHasKey('password_hash', $array);
    }
}
