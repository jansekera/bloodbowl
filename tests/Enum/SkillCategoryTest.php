<?php

declare(strict_types=1);

namespace App\Tests\Enum;

use App\Enum\SkillCategory;
use PHPUnit\Framework\TestCase;

final class SkillCategoryTest extends TestCase
{
    public function testAllCategories(): void
    {
        $cases = SkillCategory::cases();

        self::assertCount(6, $cases);
        self::assertSame('General', SkillCategory::GENERAL->value);
        self::assertSame('Agility', SkillCategory::AGILITY->value);
        self::assertSame('Strength', SkillCategory::STRENGTH->value);
        self::assertSame('Passing', SkillCategory::PASSING->value);
        self::assertSame('Mutation', SkillCategory::MUTATION->value);
        self::assertSame('Extraordinary', SkillCategory::EXTRAORDINARY->value);
    }

    public function testFromString(): void
    {
        self::assertSame(SkillCategory::GENERAL, SkillCategory::from('General'));
        self::assertSame(SkillCategory::AGILITY, SkillCategory::from('Agility'));
    }

    public function testFromInvalidThrows(): void
    {
        $this->expectException(\ValueError::class);
        SkillCategory::from('Invalid');
    }
}
