<?php

declare(strict_types=1);

namespace App\Tests\CLI;

use App\DTO\MatchPlayerDTO;
use App\Enum\SkillName;
use App\Enum\TeamSide;
use PHPUnit\Framework\Attributes\DataProvider;
use PHPUnit\Framework\TestCase;

require_once __DIR__ . '/../../cli/developed_rosters.php';
require_once __DIR__ . '/../../cli/tv1500_rosters.php';

final class DevelopedRostersTest extends TestCase
{
    /**
     * P421d (25.12.2026): simulate.php na TV≥1500 staví hry přes getDevelopedRaceRoster + getDevelopedTeamRerolls.
     * Béčka (jen zkušební týmy) musí dostat tutéž jedenáctku jako C++ getDevelopedRoster("orc-b"/"human-b"/"halfling-b",
     * 1500) — tu hlídá python/tests/test_roster_parity.py na getTv1500RaceRoster — a přehozy z C++ roster.cpp
     * (Orc B výchozí 3, Human B 0, Halfling B 4). Dřív getDevelopedRaceRoster hodil „Unknown race“.
     */
    #[DataProvider('bTeamProvider')]
    public function testBTeamGetsTheTv1500ElevenAndCppRerolls(string $race, string $position, int $rerolls): void
    {
        $players = getDevelopedRaceRoster(TeamSide::AWAY, $race);

        self::assertEquals(getTv1500RaceRoster(TeamSide::AWAY, $race), $players, $race);
        self::assertContains($position, array_map(static fn(MatchPlayerDTO $p) => $p->getPositionalName(), $players), $race);
        self::assertSame($rerolls, getDevelopedTeamRerolls($race), $race);
    }

    /** @return array<string, array{string, string, int}> */
    public static function bTeamProvider(): array
    {
        return [
            'Orc B' => ['Orc B', 'Troll', 3],
            'Human B' => ['Human B', 'Catcher', 0],
            'Halfling B' => ['Halfling B', 'Deeproot Strongbranch', 4],
        ];
    }

    #[DataProvider('allRacesProvider')]
    public function testBaseRaceKeepsThreeRerolls(string $race): void
    {
        self::assertSame(3, getDevelopedTeamRerolls($race), $race);   // P421d: jako dřív napevno v simulate.php
    }

    #[DataProvider('allRacesProvider')]
    public function testDevelopedRosterReturns11Players(string $race): void
    {
        $players = getDevelopedRaceRoster(TeamSide::HOME, $race);
        self::assertCount(11, $players, "Race {$race} should have 11 players");
    }

    #[DataProvider('allRacesProvider')]
    public function testDevelopedRosterHasMoreOrEqualSkillsThanBase(string $race): void
    {
        $basePlayers = getRaceRoster(TeamSide::HOME, $race);
        $devPlayers = getDevelopedRaceRoster(TeamSide::HOME, $race);

        // P100: dřív smyčka nad prázdnou soupiskou prošla bez tvrzení.
        self::assertNotEmpty($basePlayers);
        foreach ($basePlayers as $id => $basePlayer) {
            $devPlayer = $devPlayers[$id];
            self::assertGreaterThanOrEqual(
                count($basePlayer->getSkills()),
                count($devPlayer->getSkills()),
                "Developed {$race} player {$basePlayer->getPositionalName()} should have >= base skills",
            );
        }
    }

    public function testHumanBlitzerHasExtraSkill(): void
    {
        $players = getDevelopedRaceRoster(TeamSide::HOME, 'Human');
        $blitzers = array_filter(
            $players,
            fn($p) => $p->getPositionalName() === 'Blitzer',
        );
        self::assertCount(4, $blitzers);

        foreach ($blitzers as $blitzer) {
            // All blitzers have base Block
            self::assertTrue($blitzer->hasSkill(SkillName::Block));
            // Each has one extra: Guard, MightyBlow, or Tackle
            $extraSkills = array_diff(
                array_map(fn($s) => $s->value, $blitzer->getSkills()),
                [SkillName::Block->value],
            );
            self::assertCount(1, $extraSkills);
            $extra = SkillName::from(array_values($extraSkills)[0]);
            self::assertContains($extra, [SkillName::Guard, SkillName::MightyBlow, SkillName::Tackle]);
        }
    }

    public function testWoodElfWardancerHasExtraSkill(): void
    {
        $players = getDevelopedRaceRoster(TeamSide::HOME, 'Wood Elf');
        $wardancers = array_filter(
            $players,
            fn($p) => $p->getPositionalName() === 'Wardancer',
        );
        self::assertCount(2, $wardancers);

        foreach ($wardancers as $wd) {
            // Base: Block + Dodge + Leap (P321: rules_bb2016.txt ř. 9104)
            self::assertTrue($wd->hasSkill(SkillName::Block));
            self::assertTrue($wd->hasSkill(SkillName::Dodge));
            self::assertTrue($wd->hasSkill(SkillName::Leap));
            // +1 extra: StripBall or Tackle
            self::assertCount(4, $wd->getSkills());
            $hasExtra = $wd->hasSkill(SkillName::StripBall) || $wd->hasSkill(SkillName::Tackle);
            self::assertTrue($hasExtra, 'Wardancer should have StripBall or Tackle');
        }
    }

    public function testOrcBlackOrcsAllGetBlock(): void
    {
        $players = getDevelopedRaceRoster(TeamSide::HOME, 'Orc');
        $blackOrcs = array_filter(
            $players,
            fn($p) => $p->getPositionalName() === 'Black Orc',
        );
        self::assertCount(4, $blackOrcs);

        foreach ($blackOrcs as $bo) {
            self::assertTrue($bo->hasSkill(SkillName::Block), 'Black Orc should have Block');
        }
    }

    public function testLizardmenSaurusAllGetBlock(): void
    {
        $players = getDevelopedRaceRoster(TeamSide::HOME, 'Lizardmen');
        $sauruses = array_filter(
            $players,
            fn($p) => $p->getPositionalName() === 'Saurus',
        );
        self::assertCount(6, $sauruses);

        foreach ($sauruses as $s) {
            self::assertTrue($s->hasSkill(SkillName::Block), 'Saurus should have Block');
        }
    }

    public function testChaosWarriorsAllGetBlock(): void
    {
        $players = getDevelopedRaceRoster(TeamSide::HOME, 'Chaos');
        $warriors = array_filter(
            $players,
            fn($p) => $p->getPositionalName() === 'Chaos Warrior',
        );
        self::assertCount(4, $warriors);

        foreach ($warriors as $w) {
            self::assertTrue($w->hasSkill(SkillName::Block), 'Chaos Warrior should have Block');
        }
    }

    public function testBaseRosterUnchangedForHome(): void
    {
        $basePlayers = getRaceRoster(TeamSide::HOME, 'Human');
        // Verify base roster wasn't mutated
        $blitzers = array_filter(
            $basePlayers,
            fn($p) => $p->getPositionalName() === 'Blitzer',
        );
        // P100: dřív smyčka nad nulou blitzerů prošla bez tvrzení.
        self::assertCount(4, $blitzers);
        foreach ($blitzers as $b) {
            self::assertCount(1, $b->getSkills(), 'Base blitzer should still have only Block');
        }
    }

    public function testAwayTeamWorks(): void
    {
        $players = getDevelopedRaceRoster(TeamSide::AWAY, 'Dwarf');
        self::assertCount(11, $players);

        // Verify IDs are offset for away
        $ids = array_keys($players);   // neprázdné: assertCount(11) výše
        self::assertEquals(12, min($ids));
    }

    /**
     * 02.10.2026, uživatel: každý hraný tým má Kick-Off Return (pravidla ř. 8249–8256)
     * u JEDNOHO hráče — u throwera; trpaslíci thrower nemají, takže u Runnera.
     */
    #[DataProvider('playedRacesProvider')]
    public function testExactlyOneKickOffReturnPlayerOnTheThrowerOrDwarfRunner(string $race, string $positional): void
    {
        foreach ([getRaceRoster(TeamSide::AWAY, $race), getDevelopedRaceRoster(TeamSide::HOME, $race)] as $players) {
            $kor = array_values(array_filter(
                $players,
                static fn($p) => in_array(SkillName::KickOffReturn, $p->getSkills(), true),
            ));
            self::assertCount(1, $kor, "{$race}: právě jeden hráč s Kick-Off Return");
            self::assertSame($positional, $kor[0]->getPositionalName());
        }
    }

    /**
     * P398 (22.12.2026): Kick-Off Return podle dovednosti jako C++ (první s Pass, jinak první se Sure Hands), ne podle
     * názvu pozice. Čísla z C++ (`bb.get_developed_roster` + setup_half, 22.12.): temní elfové nikoho (Runner má jen
     * Dump-Off), Khemri Thro-Ra, Underworld Skaven Thrower, goblini TV1500 Goblin +Sure Hands.
     */
    public function testKickOffReturnGoesByPassThenSureHandsLikeCpp(): void
    {
        $kor = self::kickOffReturnPositions(...);
        self::assertSame([], $kor(getRaceRoster(TeamSide::HOME, 'Dark Elf')));
        self::assertSame(['Thro-Ra'], $kor(getRaceRoster(TeamSide::HOME, 'Khemri')));
        self::assertSame(['Skaven Thrower'], $kor(getRaceRoster(TeamSide::HOME, 'Underworld')));
        self::assertSame(['Goblin'], $kor(getTv1500RaceRoster(TeamSide::HOME, 'Goblin')));

        // Pass má přednost před Sure Hands, i když hráč se Sure Hands stojí v záznamech první (kontrola P398, nález 1).
        $synt = buildRosterFromEntries(TeamSide::HOME, [
            ['Catcher', 1, [8, 2, 3, 7], [SkillName::SureHands]],
            ['Thrower', 1, [6, 3, 3, 8], [SkillName::Pass]],
            ['Lineman', 9, [6, 3, 3, 8], []],
        ], 'Human');
        self::assertSame(['Thrower'], $kor($synt));
    }

    /**
     * @param array<int, MatchPlayerDTO> $players
     *
     * @return list<string>
     */
    private static function kickOffReturnPositions(array $players): array
    {
        $out = [];
        foreach ($players as $p) {
            if ($p->hasSkill(SkillName::KickOffReturn) === true) {
                $out[] = $p->getPositionalName();
            }
        }

        return $out;
    }

    /** @return array<string, array{string, string}> */
    public static function playedRacesProvider(): array
    {
        return [
            'Human' => ['Human', 'Thrower'],
            'Orc' => ['Orc', 'Thrower'],
            'Skaven' => ['Skaven', 'Thrower'],
            'Dwarf' => ['Dwarf', 'Runner'],
            'Wood Elf' => ['Wood Elf', 'Thrower'],
        ];
    }

    /**
     * @return array<string, array{string}>
     */
    public static function allRacesProvider(): array
    {
        return [
            'Human' => ['Human'],
            'Orc' => ['Orc'],
            'Skaven' => ['Skaven'],
            'Dwarf' => ['Dwarf'],
            'Wood Elf' => ['Wood Elf'],
            'Chaos' => ['Chaos'],
            'Undead' => ['Undead'],
            'Lizardmen' => ['Lizardmen'],
            'Dark Elf' => ['Dark Elf'],
            'Halfling' => ['Halfling'],
            'Norse' => ['Norse'],
            'High Elf' => ['High Elf'],
            'Vampire' => ['Vampire'],
            'Amazon' => ['Amazon'],
            'Necromantic' => ['Necromantic'],
            'Bretonnian' => ['Bretonnian'],
            'Khemri' => ['Khemri'],
            'Goblin' => ['Goblin'],
            'Chaos Dwarf' => ['Chaos Dwarf'],
            'Ogre' => ['Ogre'],
            'Nurgle' => ['Nurgle'],
            'Pro Elf' => ['Pro Elf'],
            'Slann' => ['Slann'],
            'Underworld' => ['Underworld'],
            'Khorne' => ['Khorne'],
            'Chaos Pact' => ['Chaos Pact'],
        ];
    }
}
