<?php

declare(strict_types=1);

namespace App\Tests\Enum;

use App\Enum\TeamStatus;
use PHPUnit\Framework\TestCase;

final class TeamStatusTest extends TestCase
{
    // R2 (8.12.2026): hodnoty se ukládají do databáze — test hlídá, že se uložený řetězec přeloží na svůj případ (dřív
    //   assertSame('x', Case->value): PHPStan je zná staticky, „vždy pravda“; `from()` při změně hodnoty hodí ValueError).
    //   Úplnost případů hlídá PHPStan sám (přesné typy konstantního pole) — runtime kontrola počtu byla tautologie.
    /** @var array<string, TeamStatus> */
    private const array STORED = ['active' => TeamStatus::ACTIVE, 'retired' => TeamStatus::RETIRED];

    public function testValues(): void
    {
        foreach (self::STORED as $value => $case) {
            self::assertSame($case, TeamStatus::from($value), $value);
        }
    }
}
