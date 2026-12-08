<?php

declare(strict_types=1);

namespace App\Tests\Engine;

use App\Enum\SkillName;
use App\Enum\TeamSide;
use PHPUnit\Framework\Attributes\DataProvider;
use PHPUnit\Framework\TestCase;

// Include race roster definitions (shared with cli/simulate.php)
require_once __DIR__ . '/../../cli/race_rosters.php';

/**
 * Tests for race roster generation in simulate.php.
 */
final class RaceRosterTest extends TestCase
{
    #[DataProvider('raceProvider')]
    public function testAllRacesProduceElevenPlayers(string $race): void
    {
        $players = getRaceRoster(TeamSide::HOME, $race);
        self::assertCount(11, $players, "Race {$race} should produce exactly 11 players");
    }

    /**
     * @return list<array{string}>
     */
    public static function raceProvider(): array
    {
        return [
            ['Human'], ['Orc'], ['Skaven'], ['Dwarf'], ['Wood Elf'],
            ['Chaos'], ['Undead'], ['Lizardmen'], ['Dark Elf'],
            ['Halfling'], ['Norse'], ['High Elf'],
        ];
    }

    public function testHalflingRosterHasTwoTreemen(): void
    {
        $players = getRaceRoster(TeamSide::HOME, 'Halfling');
        $treemen = array_filter($players, fn($p) => $p->getPositionalName() === 'Treeman');
        self::assertCount(2, $treemen);

        $treeman = reset($treemen);
        self::assertTrue($treeman->hasSkill(SkillName::TakeRoot));
        self::assertTrue($treeman->hasSkill(SkillName::ThrowTeamMate));
        self::assertTrue($treeman->hasSkill(SkillName::MightyBlow));
        self::assertTrue($treeman->hasSkill(SkillName::StandFirm));
        self::assertEquals(6, $treeman->getStats()->getStrength());
    }

    public function testNorseAllLinemenHaveBlock(): void
    {
        $players = getRaceRoster(TeamSide::AWAY, 'Norse');
        $linemen = array_filter($players, fn($p) => $p->getPositionalName() === 'Lineman');
        self::assertCount(5, $linemen);

        foreach ($linemen as $lineman) {
            self::assertTrue($lineman->hasSkill(SkillName::Block), 'Norse Lineman should have Block');
        }
    }

    public function testHighElfBlitzerStats(): void
    {
        $players = getRaceRoster(TeamSide::HOME, 'High Elf');
        $blitzers = array_filter($players, fn($p) => $p->getPositionalName() === 'Blitzer');
        // OPRAVENO 8.12.2026 (P351) — tady bylo 4 (kódovalo vadu soupisky). Pravidla ř. 8849: Blitzers 0-2.
        self::assertCount(2, $blitzers);

        $blitzer = reset($blitzers);
        self::assertEquals(7, $blitzer->getStats()->getMovement());
        self::assertEquals(3, $blitzer->getStats()->getStrength());
        self::assertEquals(4, $blitzer->getStats()->getAgility());
        self::assertEquals(8, $blitzer->getStats()->getArmour());
        self::assertTrue($blitzer->hasSkill(SkillName::Block));
    }

    public function testDarkElfAssassinSkills(): void
    {
        // Dark Elf roster in simulate.php uses Witch Elf (not Assassin)
        // Verify Witch Elf has correct skills
        $players = getRaceRoster(TeamSide::HOME, 'Dark Elf');
        $witchElves = array_filter($players, fn($p) => $p->getPositionalName() === 'Witch Elf');
        self::assertCount(2, $witchElves);

        $witch = reset($witchElves);
        self::assertTrue($witch->hasSkill(SkillName::Dodge));
        self::assertTrue($witch->hasSkill(SkillName::Frenzy));
        self::assertTrue($witch->hasSkill(SkillName::JumpUp));
    }

    public function testRaceRosterSkillsCorrect(): void
    {
        // Spot check various positionals
        $chaos = getRaceRoster(TeamSide::HOME, 'Chaos');
        $beastmen = array_filter($chaos, fn($p) => $p->getPositionalName() === 'Beastman');
        self::assertCount(7, $beastmen);
        self::assertTrue(reset($beastmen)->hasSkill(SkillName::Horns));

        $undead = getRaceRoster(TeamSide::AWAY, 'Undead');
        $mummies = array_filter($undead, fn($p) => $p->getPositionalName() === 'Mummy');
        self::assertCount(2, $mummies);
        self::assertTrue(reset($mummies)->hasSkill(SkillName::MightyBlow));

        $lizardmen = getRaceRoster(TeamSide::HOME, 'Lizardmen');
        $skinks = array_filter($lizardmen, fn($p) => $p->getPositionalName() === 'Skink');
        self::assertCount(5, $skinks);
        self::assertTrue(reset($skinks)->hasSkill(SkillName::Dodge));
        self::assertTrue(reset($skinks)->hasSkill(SkillName::Stunty));
    }

    public function testUnknownRaceThrows(): void
    {
        $this->expectException(\InvalidArgumentException::class);
        getRaceRoster(TeamSide::HOME, 'NonexistentRace');
    }
}
