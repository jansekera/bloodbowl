<?php

declare(strict_types=1);

namespace App\Tests\Entity;

use App\Entity\Skill;
use App\Enum\SkillCategory;
use PHPUnit\Framework\TestCase;

final class SkillTest extends TestCase
{
    public function testFromRow(): void
    {
        $skill = Skill::fromRow([
            'id' => '1',
            'name' => 'Block',
            'category' => 'General',
            'description' => 'Prevents knockdown',
        ]);

        self::assertSame(1, $skill->getId());
        self::assertSame('Block', $skill->getName());
        self::assertSame(SkillCategory::GENERAL, $skill->getCategory());
        self::assertSame('Prevents knockdown', $skill->getDescription());
    }

    public function testToArray(): void
    {
        $skill = Skill::fromRow([
            'id' => '1',
            'name' => 'Dodge',
            'category' => 'Agility',
            'description' => 'Reroll dodge',
        ]);

        $array = $skill->toArray();

        self::assertSame(1, $array['id']);
        self::assertSame('Dodge', $array['name']);
        self::assertSame('Agility', $array['category']);
        self::assertSame('Reroll dodge', $array['description']);
    }
}
