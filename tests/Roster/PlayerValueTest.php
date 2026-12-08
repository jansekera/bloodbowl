<?php

declare(strict_types=1);

namespace App\Tests\Roster;

use App\Enum\SkillName;
use App\Roster\PlayerValue;
use App\ValueObject\PlayerStats;
use PHPUnit\Framework\TestCase;

/**
 * Hodnota hráče, `rules_bb2016.txt` ř. 2513-2525: cena při najmutí; +20’000 skill, +30’000 skill jen na double,
 * +30’000 +1 MA / +1 AV, +40’000 +1 AG, +50’000 +1 ST; zranění hodnotu nesnižuje. P351 (8.12.2026).
 */
final class PlayerValueTest extends TestCase
{
    /** @param list<SkillName> $skills */
    private static function clovek(string $pozice, array $skills, PlayerStats $stats): int
    {
        return PlayerValue::of('Human', $pozice, $skills, $stats);
    }

    public function testAHiredPlayerIsWorthHisPositionalCostAndHisStartingSkillsAreFree(): void
    {
        self::assertSame(60000, self::clovek('Catcher', [SkillName::Dodge, SkillName::Catch], new PlayerStats(8, 2, 3, 7)));   // ř. 8879
        self::assertSame(140000, PlayerValue::of('Human', 'Ogre', [SkillName::Loner, SkillName::BoneHead, SkillName::MightyBlow, SkillName::ThickSkull, SkillName::ThrowTeamMate], new PlayerStats(5, 5, 2, 9)));
    }

    public function testANewSkillAddsTwentyOrThirtyOnADouble(): void
    {
        $lineman = new PlayerStats(6, 3, 3, 8);   // Human Lineman 50’000, normal G, double ASP (ř. 8878)
        self::assertSame(70000, self::clovek('Lineman', [SkillName::Block], $lineman));             // General
        self::assertSame(80000, self::clovek('Lineman', [SkillName::Dodge], $lineman));             // Agility jen na double
        self::assertSame(100000, self::clovek('Lineman', [SkillName::Block, SkillName::Dodge], $lineman));
    }

    public function testCharacteristicIncreasesAddByTheTableButInjuriesDoNotReduce(): void
    {
        self::assertSame(80000, self::clovek('Lineman', [], new PlayerStats(7, 3, 3, 8)));    // +1 MA
        self::assertSame(80000, self::clovek('Lineman', [], new PlayerStats(6, 3, 3, 9)));    // +1 AV
        self::assertSame(90000, self::clovek('Lineman', [], new PlayerStats(6, 3, 4, 8)));    // +1 AG
        self::assertSame(100000, self::clovek('Lineman', [], new PlayerStats(6, 4, 3, 8)));   // +1 ST
        self::assertSame(50000, self::clovek('Lineman', [], new PlayerStats(5, 3, 2, 7)));    // −MA −AG −AV ze zranění
    }

    public function testAStarPlayerHasHisFixedFee(): void
    {
        self::assertSame(270000, PlayerValue::of('Goblin', 'Ripper Bolgrot', [SkillName::Loner, SkillName::Grab], new PlayerStats(4, 6, 1, 9)));   // ř. 8836-8838
    }

    public function testAnUnknownPositionIsAnError(): void
    {
        $this->expectException(\InvalidArgumentException::class);
        PlayerValue::of('Underworld', 'Troll', [], new PlayerStats(4, 5, 1, 9));   // pravidla znají jen Warpstone Troll
    }

    public function testTheWebGameCountsSkillsOnlyBecauseItHasNoCharacteristicIncreases(): void
    {
        // Peasant Lineman najatý před P321 s AG 3 (šablona dnes AG 2, ř. 8700) — rozdíl není zlepšení
        self::assertSame(40000, PlayerValue::bezVlastnosti('Bretonnian', 'Peasant Lineman', [SkillName::Fend]));
        self::assertSame(60000, PlayerValue::bezVlastnosti('Bretonnian', 'Peasant Lineman', [SkillName::Fend, SkillName::Block]));
        self::assertSame(80000, PlayerValue::of('Bretonnian', 'Peasant Lineman', [SkillName::Fend], new PlayerStats(6, 3, 3, 7)), 'pozitivní kontrola: s vlastnostmi by AG 3 stálo +40');
    }
}
