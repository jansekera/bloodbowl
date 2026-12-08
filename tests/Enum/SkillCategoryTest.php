<?php

declare(strict_types=1);

namespace App\Tests\Enum;

use App\Enum\SkillCategory;
use PHPUnit\Framework\TestCase;

final class SkillCategoryTest extends TestCase
{
    // R2 (8.12.2026): hodnoty se ukládají do databáze — test hlídá, že se uložený řetězec přeloží na svůj případ (dřív
    //   assertSame('x', Case->value): PHPStan je zná staticky, „vždy pravda“; `from()` při změně hodnoty hodí ValueError).
    //   Úplnost případů hlídá PHPStan sám (přesné typy konstantního pole) — runtime kontrola počtu byla tautologie.
    /** @var array<string, SkillCategory> */
    private const array STORED = [
        'General' => SkillCategory::GENERAL, 'Agility' => SkillCategory::AGILITY, 'Strength' => SkillCategory::STRENGTH,
        'Passing' => SkillCategory::PASSING, 'Mutation' => SkillCategory::MUTATION, 'Extraordinary' => SkillCategory::EXTRAORDINARY,
    ];

    public function testAllCategories(): void
    {
        foreach (self::STORED as $value => $case) {
            self::assertSame($case, SkillCategory::from($value), $value);
        }
    }

    public function testFromInvalidThrows(): void
    {
        $this->expectException(\ValueError::class);
        SkillCategory::from('Invalid');
    }
}
