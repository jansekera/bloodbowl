<?php

declare(strict_types=1);

namespace App\Tests\CLI;

use App\DTO\MatchPlayerDTO;
use App\Enum\SkillName;
use App\Enum\TeamSide;
use PHPUnit\Framework\TestCase;

require_once __DIR__ . '/../../cli/tv1500_rosters.php';

/**
 * P165 (07.10.2026): úroveň TV1500 — PHP jedenáctka má být táž jako v C++
 * (engine/tests/test_game_simulator.cpp, DevelopedRoster.Tv1500*). Čísla níž jsou tatáž.
 */
final class Tv1500RostersTest extends TestCase
{
    /** @param array<int, MatchPlayerDTO> $players */
    private function withSkill(array $players, SkillName $skill): int
    {
        return count(array_filter($players, static fn(MatchPlayerDTO $p): bool => $p->hasSkill($skill)));
    }

    public function testEveryTeamFieldsElevenPlayers(): void
    {
        foreach (array_keys(TV1500_ROSTERS) as $race) {
            self::assertCount(11, getTv1500RaceRoster(TeamSide::HOME, $race), $race);
        }
    }

    /** P400 (uživatel 22.12.2026): každá jedenáctka TV1500 má aspoň jednoho hráče se Sure Feet (jako C++ RosterCost). */
    public function testEveryTeamHasASureFeetPlayer(): void
    {
        foreach (array_keys(TV1500_ROSTERS) as $race) {
            self::assertGreaterThanOrEqual(1, $this->withSkill(getTv1500RaceRoster(TeamSide::HOME, $race), SkillName::SureFeet), $race);
        }
    }

    public function testDwarfStandFirmOnBreakersAndTwoCorners(): void
    {
        $players = getTv1500RaceRoster(TeamSide::HOME, 'Dwarf');
        $standFirm = array_filter($players, static fn(MatchPlayerDTO $p): bool => $p->hasSkill(SkillName::StandFirm));
        self::assertCount(6, $standFirm);
        $byPosition = array_count_values(array_map(static fn(MatchPlayerDTO $p): string => $p->getPositionalName(), $standFirm));
        self::assertSame(2, $byPosition['Blitzer'] ?? 0, 'prorážeči');
        self::assertSame(2, $byPosition['Troll Slayer'] ?? 0, 'prorážeči');
        self::assertSame(2, $byPosition['Blocker'] ?? 0, 'dva rohoví Longbeardi s Guardem');
        foreach ($standFirm as $p) {
            self::assertFalse($p->hasSkill(SkillName::Wrestle), 'Stand Firm raději někomu, kdo nemá Wrestle');
        }
        self::assertSame(6, $this->withSkill($players, SkillName::MightyBlow));
        self::assertSame(1, $this->withSkill($players, SkillName::Pro));
        self::assertSame(4, $this->withSkill($players, SkillName::Guard));
        self::assertSame(1, $this->withSkill($players, SkillName::Wrestle));
    }

    public function testWoodElfPassingSkillsAndBlockLinemen(): void
    {
        $players = getTv1500RaceRoster(TeamSide::HOME, 'Wood Elf');
        self::assertSame(1, $this->withSkill($players, SkillName::Accurate));
        // uživatel 16.10.: jeden Catcher Nerves of Steel místo Diving Catch (parita s C++ 20.10.)
        self::assertSame(1, $this->withSkill($players, SkillName::DivingCatch));
        self::assertSame(1, $this->withSkill($players, SkillName::NervesOfSteel));
        self::assertSame(1, $this->withSkill($players, SkillName::Pro));
        self::assertSame(1, $this->withSkill($players, SkillName::Wrestle), 'uživatel 16.10.: jeden Lineman bez Wrestle');
        self::assertSame(1, $this->withSkill($players, SkillName::SideStep), 'Side Step jen Wardancer, rohoví Linemani ne');
        self::assertSame(8, $this->withSkill($players, SkillName::Block));
    }

    public function testSkavenOneFastGutterRunnerAndOneWithWrestle(): void
    {
        $players = getTv1500RaceRoster(TeamSide::HOME, 'Skaven');
        self::assertSame(1, $this->withSkill($players, SkillName::SureFeet));
        self::assertSame(1, $this->withSkill($players, SkillName::Sprint));
        $ma = array_count_values(array_map(static fn(MatchPlayerDTO $p): int => $p->getStats()->getMovement(), $players));
        self::assertSame(1, $ma[10] ?? 0);
        self::assertSame(3, $ma[9] ?? 0);
        self::assertSame(3, $this->withSkill($players, SkillName::Wrestle), '2 Linemani + lovec (18.10.: lovec Strip Ball za Wrestle Linemana)');
        self::assertSame(2, $this->withSkill($players, SkillName::StripBall), 'lovec + hlavní Blitzer (18.10.)');
        self::assertSame(1, $this->withSkill($players, SkillName::Guard), 'Guard jen druhému Blitzerovi (18.10.)');
        self::assertSame(1, $this->withSkill($players, SkillName::Horns), 'lovec = Gutter Runner s Wrestle a Horns');
        self::assertSame(2, $this->withSkill($players, SkillName::MightyBlow), 'jeden Blitzer + Rat Ogre');
        self::assertSame(1, $this->withSkill($players, SkillName::Pro));
        self::assertSame(1, $this->withSkill($players, SkillName::WildAnimal), 'Rat Ogre v téže sestavě (uživatel 08.10.)');
    }

    public function testOrcCornersHaveStandFirm(): void
    {
        $players = getTv1500RaceRoster(TeamSide::HOME, 'Orc');
        self::assertSame(4, $this->withSkill($players, SkillName::StandFirm));
        self::assertSame(6, $this->withSkill($players, SkillName::Guard));
        self::assertSame(1, $this->withSkill($players, SkillName::Pro));
        self::assertSame(2, $this->withSkill($players, SkillName::Wrestle));
        self::assertSame(1, $this->withSkill($players, SkillName::Grab), 'uživatel 20.10.: Grab jednomu Black Orkovi místo Mighty Blow');
        // P400b (uživatel 22.12.2026, vyrovnání TV): + Mighty Blow druhému Black Orkovi, + Tackle Linemanovi s Wrestle
        self::assertSame(3, $this->withSkill($players, SkillName::MightyBlow), '2 Black Orci + Blitzer');
        self::assertSame(2, $this->withSkill($players, SkillName::Tackle), 'lovec Blitzer + Lineman +Wrestle');
    }

    /** Uživatel 07.10.2026: lovec Wrestle místo Stand Firm, Blitzer bez Guard Tackle místo Stand Firm. */
    public function testHumanHunterHasWrestleAndTwoBlitzersHaveTackle(): void
    {
        $players = getTv1500RaceRoster(TeamSide::HOME, 'Human');
        self::assertSame(2, $this->withSkill($players, SkillName::StandFirm), 'jen dva Blitzeři s Guard');
        self::assertSame(1, $this->withSkill($players, SkillName::Dauntless), 'jeden Blitzer s Guard, místo Mighty Blow');
        self::assertSame(2, $this->withSkill($players, SkillName::Guard));
        self::assertSame(3, $this->withSkill($players, SkillName::MightyBlow));
        self::assertCount(11, $players);
        self::assertSame(2, $this->withSkill($players, SkillName::Tackle));
        self::assertSame(3, $this->withSkill($players, SkillName::Wrestle), 'dva Linemani + lovec');
        self::assertSame(1, $this->withSkill($players, SkillName::Pro));
        foreach ($players as $p) {
            if ($p->hasSkill(SkillName::StripBall) === true) {
                self::assertTrue($p->hasSkill(SkillName::Wrestle));
                self::assertTrue($p->hasSkill(SkillName::Tackle));
                self::assertFalse($p->hasSkill(SkillName::StandFirm));
            }
            if ($p->hasSkill(SkillName::StandFirm) === true) {
                self::assertTrue($p->hasSkill(SkillName::Guard));
            }
        }
    }

    public function testP288GoblinTv1500JeTataJedenactkaJakoVCpp(): void
    {
        // C++ getGoblinRoster1500 (P267): 3 tajné zbraně, 2 trollové + Ripper s TTM, 2 Loner star playeři navíc
        $players = getTv1500RaceRoster(TeamSide::HOME, 'Goblin');
        self::assertCount(11, $players);
        self::assertSame(3, $this->withSkill($players, SkillName::SecretWeapon));
        self::assertSame(3, $this->withSkill($players, SkillName::ThrowTeamMate));
        self::assertSame(4, $this->withSkill($players, SkillName::Loner));
        self::assertSame(1, $this->withSkill($players, SkillName::HailMaryPass));
        self::assertSame(1, $this->withSkill($players, SkillName::DirtyPlayer));
        self::assertSame(1, $this->withSkill($players, SkillName::Grab));
        self::assertSame(2, $this->withSkill($players, SkillName::VeryLongLegs));
        self::assertSame(8, $this->withSkill($players, SkillName::Stunty));   // 3 goblini, Bomma, Looney, Fanatic, Pogoer, Scrappa
    }

    public function testP287GoblinoveMajiTriPrehozyAJedenUplatek(): void
    {
        self::assertSame(['rerolls' => 3, 'bribes' => 1], getTv1500TeamExtras('Goblin'));   // P400b: 3. přehoz
        self::assertSame(['rerolls' => 3, 'bribes' => 0], getTv1500TeamExtras('Orc'));
        self::assertSame(['rerolls' => 3, 'bribes' => 0], getTv1500TeamExtras('Orc B'));   // P421: jako orkové (C++ výchozí)
        self::assertSame(['rerolls' => 0, 'bribes' => 0], getTv1500TeamExtras('Human B'));   // P421c: lidé B bez přehozů
        self::assertSame(['rerolls' => 4, 'bribes' => 0], getTv1500TeamExtras('Halfling B'));   // P421b: hobiti 4 přehozy
    }

    /** P397 (22.12.2026): Chaos TV1500 jako C++ DevelopedRoster.Tv1500ChaosElevenAndSkills (uživatel 2.12.2026). */
    public function testP397ChaosTv1500JeTataJedenactkaJakoVCpp(): void
    {
        $players = getTv1500RaceRoster(TeamSide::HOME, 'Chaos');
        $pozice = array_count_values(array_map(static fn(MatchPlayerDTO $p): string => $p->getPositionalName(), $players));
        self::assertSame(['Minotaur' => 1, 'Chaos Warrior' => 4, 'Beastman' => 6], $pozice);
        foreach ($players as $p) {
            if ($p->hasSkill(SkillName::Tentacles) === true) {
                self::assertSame('Chaos Warrior', $p->getPositionalName(), 'Tentacles jen na silném');
            }
            if ($p->getPositionalName() === 'Minotaur') {
                self::assertTrue($p->hasSkill(SkillName::Block), 'big guy s Block');
            }
        }
        self::assertSame(1, $this->withSkill($players, SkillName::Tentacles));
        self::assertSame(2, $this->withSkill($players, SkillName::Guard));
        self::assertSame(2, $this->withSkill($players, SkillName::Wrestle));
        self::assertSame(0, $this->withSkill($players, SkillName::Pro));
        self::assertSame(1, $this->withSkill($players, SkillName::Leap));
        self::assertSame(1, $this->withSkill($players, SkillName::TwoHeads));
        self::assertSame(1, $this->withSkill($players, SkillName::JumpUp));
        self::assertSame(1, $this->withSkill($players, SkillName::BreakTackle));
        self::assertSame(['rerolls' => 3, 'bribes' => 0], getTv1500TeamExtras('Chaos'));
    }
}
