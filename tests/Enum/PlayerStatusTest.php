<?php

declare(strict_types=1);

namespace App\Tests\Enum;

use App\Enum\PlayerStatus;
use PHPUnit\Framework\TestCase;

final class PlayerStatusTest extends TestCase
{
    // R2 (8.12.2026): hodnoty se ukládají do databáze — test hlídá, že se uložený řetězec přeloží na svůj případ (dřív
    //   assertSame('x', Case->value): PHPStan je zná staticky, „vždy pravda“; `from()` při změně hodnoty hodí ValueError).
    //   Úplnost případů hlídá PHPStan sám (přesné typy konstantního pole) — runtime kontrola počtu byla tautologie.
    /** @var array<string, PlayerStatus> */
    private const array STORED = ['active' => PlayerStatus::ACTIVE, 'injured' => PlayerStatus::INJURED, 'dead' => PlayerStatus::DEAD, 'retired' => PlayerStatus::RETIRED];

    public function testValues(): void
    {
        foreach (self::STORED as $value => $case) {
            self::assertSame($case, PlayerStatus::from($value), $value);
        }
    }

    public function testIsAvailable(): void
    {
        self::assertTrue(PlayerStatus::ACTIVE->isAvailable());
        self::assertFalse(PlayerStatus::INJURED->isAvailable());
        self::assertFalse(PlayerStatus::DEAD->isAvailable());
        self::assertFalse(PlayerStatus::RETIRED->isAvailable());
    }
}
