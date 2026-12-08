<?php

declare(strict_types=1);

namespace App\Tests\Enum;

use App\Enum\SkillName;
use PHPUnit\Framework\TestCase;

final class SkillNameTest extends TestCase
{
    // R2 (8.12.2026): hodnoty se ukládají do databáze — test hlídá, že se uložený řetězec přeloží na svůj případ (dřív
    //   assertSame('x', Case->value): PHPStan je zná staticky, „vždy pravda“; tohle selže i při chybějící hodnotě)
    /** @var array<string, SkillName> */
    private const array STORED = [
        'Block' => SkillName::Block, 'Dodge' => SkillName::Dodge, 'Mighty Blow' => SkillName::MightyBlow, 'Sure Hands' => SkillName::SureHands,
        'Side Step' => SkillName::SideStep, 'Stand Firm' => SkillName::StandFirm, 'Strip Ball' => SkillName::StripBall,
    ];

    public function testBackingValues(): void
    {
        foreach (self::STORED as $value => $case) {
            self::assertSame($case, SkillName::from($value), $value);
        }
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
