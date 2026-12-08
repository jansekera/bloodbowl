<?php

declare(strict_types=1);

namespace App\Tests\Enum;

use App\Enum\SkillName;
use PHPUnit\Framework\TestCase;

final class SkillNameTest extends TestCase
{
    public function testBackingValues(): void
    {
        self::assertSame('Block', SkillName::Block->value);
        self::assertSame('Dodge', SkillName::Dodge->value);
        self::assertSame('Mighty Blow', SkillName::MightyBlow->value);
        self::assertSame('Sure Hands', SkillName::SureHands->value);
        self::assertSame('Side Step', SkillName::SideStep->value);
        self::assertSame('Stand Firm', SkillName::StandFirm->value);
        self::assertSame('Strip Ball', SkillName::StripBall->value);
    }

    public function testFromString(): void
    {
        self::assertSame(SkillName::Block, SkillName::from('Block'));
        self::assertSame(SkillName::MightyBlow, SkillName::from('Mighty Blow'));
        self::assertSame(SkillName::SureHands, SkillName::from('Sure Hands'));
    }

    public function testTryFromInvalid(): void
    {
        self::assertNull(SkillName::tryFrom($this->neplatnyNazev()));
    }

    public function testAllCasesExist(): void
    {
        $cases = SkillName::cases();
        self::assertGreaterThanOrEqual(12, count($cases));

        $names = array_map(fn(SkillName $s) => $s->value, $cases);
        self::assertContains('Block', $names);
        self::assertContains('Catch', $names);
        self::assertContains('Dodge', $names);
        self::assertContains('Sure Feet', $names);
        self::assertContains('Nerves of Steel', $names);
        self::assertContains('Pro', $names);
    }

    /** Nazev jako `string`, ne literal -- jinak PHPStan vysledek `tryFrom` spocita predem. */
    private function neplatnyNazev(): string
    {
        return 'Nonexistent';
    }
}
