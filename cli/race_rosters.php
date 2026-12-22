<?php
declare(strict_types=1);

/**
 * Race roster definitions for CLI simulation.
 *
 * Each race maps to a list of positional entries:
 * [positionalName, count, [MA, ST, AG, AV], [SkillName cases...]]
 *
 * Total players per race = 11.
 */

use App\DTO\MatchPlayerDTO;
use App\Enum\PlayerState;
use App\Enum\SkillName;
use App\Enum\TeamSide;
use App\Roster\PlayerValue;
use App\ValueObject\PlayerStats;
use App\ValueObject\Position;

const RACE_ROSTERS = [
    'Human' => [
        ['Blitzer',  4, [7, 3, 3, 8], [SkillName::Block]],
        ['Catcher',  2, [8, 2, 3, 7], [SkillName::Dodge, SkillName::Catch]],
        ['Thrower',  1, [6, 3, 3, 8], [SkillName::SureHands, SkillName::Pass]],  // P321: + Pass (rules ř. 8880)
        ['Lineman',  4, [6, 3, 3, 8], []],
    ],
    'Orc' => [
        ['Blitzer',   4, [6, 3, 3, 9], [SkillName::Block]],
        ['Black Orc', 4, [4, 4, 2, 9], []],
        ['Thrower',   1, [5, 3, 3, 8], [SkillName::SureHands, SkillName::Pass]],  // P321: + Pass (ř. 9070)
        ['Lineman',   2, [5, 3, 3, 9], []],
    ],
    'Skaven' => [
        ['Blitzer',       2, [7, 3, 3, 8], [SkillName::Block]],
        ['Gutter Runner', 4, [9, 2, 4, 7], [SkillName::Dodge, SkillName::WeepingDagger]],  // P321: ř. 9039
        ['Thrower',       1, [7, 3, 3, 7], [SkillName::SureHands, SkillName::Pass]],  // P321: + Pass (ř. 9038)
        ['Lineman',       4, [7, 3, 3, 7], []],
    ],
    'Dwarf' => [
        ['Blitzer',      2, [5, 3, 3, 9], [SkillName::Block, SkillName::ThickSkull]],
        ['Troll Slayer',  2, [5, 3, 2, 8], [SkillName::Block, SkillName::Frenzy, SkillName::Dauntless, SkillName::ThickSkull]],  // P321: + Block (ř. 8773)
        ['Runner',       2, [6, 3, 3, 8], [SkillName::SureHands, SkillName::ThickSkull]],
        ['Blocker',      5, [4, 3, 2, 9], [SkillName::Block, SkillName::Tackle, SkillName::ThickSkull]],
    ],
    'Wood Elf' => [
        ['Wardancer', 2, [8, 3, 4, 7], [SkillName::Block, SkillName::Dodge, SkillName::Leap]],  // P321: + Leap (ř. 9104)
        ['Catcher',   4, [8, 2, 4, 7], [SkillName::Dodge, SkillName::Catch, SkillName::Sprint]],  // P321: + Sprint (ř. 9102)
        ['Thrower',   1, [7, 3, 4, 7], [SkillName::Pass]],
        ['Lineman',   4, [7, 3, 4, 7], []],
    ],
    'Chaos' => [
        ['Chaos Warrior', 4, [5, 4, 3, 9], []],
        ['Beastman',      7, [6, 3, 3, 8], [SkillName::Horns]],
    ],
    'Undead' => [
        ['Mummy',    2, [3, 5, 1, 9], [SkillName::MightyBlow, SkillName::Regeneration]],
        ['Wight',    2, [6, 3, 3, 8], [SkillName::Block, SkillName::Regeneration]],
        ['Ghoul',    4, [7, 3, 3, 7], [SkillName::Dodge]],
        ['Zombie',   3, [4, 3, 2, 8], [SkillName::Regeneration]],
    ],
    'Lizardmen' => [
        ['Saurus', 6, [6, 4, 1, 9], []],
        ['Skink',  5, [8, 2, 3, 7], [SkillName::Dodge, SkillName::Stunty]],
    ],
    'Dark Elf' => [
        ['Blitzer',   4, [7, 3, 4, 8], [SkillName::Block]],
        ['Witch Elf', 2, [7, 3, 4, 7], [SkillName::Dodge, SkillName::Frenzy, SkillName::JumpUp]],
        ['Runner',    2, [7, 3, 4, 7], [SkillName::DumpOff]],
        ['Lineman',   3, [6, 3, 4, 8], []],
    ],
    'Halfling' => [
        ['Treeman',  1, [2, 6, 1, 10], [SkillName::StrongArm, SkillName::MightyBlow, SkillName::StandFirm, SkillName::ThickSkull, SkillName::TakeRoot, SkillName::ThrowTeamMate, SkillName::Timmmber]],  // P321: bez Loner, + Strong Arm (ř. 8862-8864)
        // P310 (20.11.: „dát oběma týmům pro vyzkoušení“): druhý Treeman zkušebně + Piling On; parita C++ getHalflingRoster
        ['Treeman',  1, [2, 6, 1, 10], [SkillName::StrongArm, SkillName::MightyBlow, SkillName::StandFirm, SkillName::ThickSkull, SkillName::TakeRoot, SkillName::ThrowTeamMate, SkillName::Timmmber, SkillName::PilingOn]],
        ['Halfling', 9, [5, 2, 3, 6],  [SkillName::Dodge, SkillName::Stunty, SkillName::RightStuff]],  // P321: MA5 (ř. 8861)
    ],
    'Norse' => [
        ['Berserker', 2, [6, 3, 3, 7], [SkillName::Block, SkillName::Frenzy, SkillName::JumpUp]],
        ['Runner',    2, [7, 3, 3, 7], [SkillName::Block, SkillName::Dauntless]],
        ['Thrower',   2, [6, 3, 3, 7], [SkillName::Block, SkillName::Pass]],
        ['Lineman',   5, [6, 3, 3, 7], [SkillName::Block]],
    ],
    'High Elf' => [
        // OPRAVENO 8.12.2026 (P351) — tady byli 4 Blitzeři a 2 Catcheři. Pravidla ř. 8849: Blitzers 0-2 (P321 to opravil
        //   v databázi i v C++, tady ne). Táž jedenáctka jako C++ getHighElfRoster.
        ['Blitzer',  2, [7, 3, 4, 8], [SkillName::Block]],
        ['Catcher',  4, [8, 3, 4, 7], [SkillName::Catch]],
        ['Thrower',  2, [6, 3, 4, 8], [SkillName::Pass, SkillName::SafeThrow]],
        ['Lineman',  3, [6, 3, 4, 8], []],
    ],
    'Vampire' => [
        ['Vampire',  4, [6, 4, 4, 8], [SkillName::HypnoticGaze, SkillName::Regeneration, SkillName::Bloodlust]],
        ['Thrall',   7, [6, 3, 3, 7], []],
    ],
    'Amazon' => [
        ['Blitzer',   4, [6, 3, 3, 7], [SkillName::Block, SkillName::Dodge]],
        ['Catcher',   2, [6, 3, 3, 7], [SkillName::Dodge, SkillName::Catch]],
        ['Thrower',   2, [6, 3, 3, 7], [SkillName::Dodge, SkillName::Pass]],
        ['Linewoman', 3, [6, 3, 3, 7], [SkillName::Dodge]],
    ],
    'Necromantic' => [
        ['Werewolf',    2, [8, 3, 3, 8], [SkillName::Claw, SkillName::Frenzy, SkillName::Regeneration]],
        ['Flesh Golem', 2, [4, 4, 2, 9], [SkillName::Regeneration, SkillName::StandFirm, SkillName::ThickSkull]],  // P321: + Thick Skull (ř. 8941)
        ['Wight',       2, [6, 3, 3, 8], [SkillName::Block, SkillName::Regeneration]],
        ['Ghoul',       2, [7, 3, 3, 7], [SkillName::Dodge]],
        ['Zombie',      3, [4, 3, 2, 8], [SkillName::Regeneration]],
    ],
    'Bretonnian' => [
        ['Blitzer',          4, [7, 3, 3, 8], [SkillName::Block, SkillName::Catch, SkillName::Dauntless]],
        ['Blocker',          4, [6, 3, 3, 8], [SkillName::Wrestle]],  // P321: bez Fend (ř. 8701)
        ['Peasant Lineman',  3, [6, 3, 2, 7], [SkillName::Fend]],  // P321: AG2 (ř. 8700)
    ],
    'Khemri' => [
        ['Tomb Guardian', 4, [4, 5, 1, 9], [SkillName::Decay, SkillName::Regeneration]],
        ['Blitz-Ra',      2, [6, 3, 2, 8], [SkillName::Block, SkillName::Regeneration]],
        ['Thro-Ra',       2, [6, 3, 2, 7], [SkillName::Pass, SkillName::Regeneration, SkillName::SureHands]],
        ['Skeleton',      3, [5, 3, 2, 7], [SkillName::Regeneration, SkillName::ThickSkull]],
    ],
    'Goblin' => [
        ['Troll',      2, [4, 5, 1, 9], [SkillName::Loner, SkillName::MightyBlow, SkillName::ReallyStupid, SkillName::Regeneration, SkillName::ThrowTeamMate, SkillName::AlwaysHungry]],
        ['Bombardier', 1, [6, 2, 3, 7], [SkillName::Bombardier, SkillName::Dodge, SkillName::SecretWeapon, SkillName::Stunty]],
        ['Looney',     1, [6, 2, 3, 7], [SkillName::Chainsaw, SkillName::SecretWeapon, SkillName::Stunty]],
        ['Fanatic',    1, [3, 7, 3, 7], [SkillName::BallAndChain, SkillName::NoHands, SkillName::SecretWeapon, SkillName::Stunty]],
        ['Pogoer',     1, [7, 2, 3, 7], [SkillName::Dodge, SkillName::Leap, SkillName::VeryLongLegs, SkillName::Stunty]],
        // P321: Doom Diver (ř. 8826) a 'Ooligan (ř. 8828-8830) místo dvou goblinů
        ['Doom Diver', 1, [6, 2, 3, 7], [SkillName::RightStuff, SkillName::Stunty, SkillName::Swoop]],
        ["'Ooligan",   1, [6, 2, 3, 7], [SkillName::DisturbingPresence, SkillName::Dodge, SkillName::FanFavourite, SkillName::RightStuff, SkillName::Stunty]],
        ['Goblin',     3, [6, 2, 3, 7], [SkillName::Dodge, SkillName::RightStuff, SkillName::Stunty]],
    ],
    'Chaos Dwarf' => [
        ['Minotaur',      1, [5, 5, 2, 8], [SkillName::Loner, SkillName::Frenzy, SkillName::Horns, SkillName::MightyBlow, SkillName::ThickSkull, SkillName::WildAnimal]],
        ['Bull Centaur',  2, [6, 4, 2, 9], [SkillName::Sprint, SkillName::SureFeet, SkillName::ThickSkull]],
        ['Blocker',       4, [4, 3, 2, 9], [SkillName::Block, SkillName::ThickSkull, SkillName::Tackle]],
        ['Hobgoblin',     4, [6, 3, 3, 7], []],
    ],
    'Ogre' => [
        ['Ogre',     6, [5, 5, 2, 9], [SkillName::BoneHead, SkillName::MightyBlow, SkillName::ThickSkull, SkillName::ThrowTeamMate]],  // P321: bez Loner a Always Hungry (ř. 8994-8995)
        ['Snotling', 5, [5, 1, 3, 5], [SkillName::Dodge, SkillName::RightStuff, SkillName::SideStep, SkillName::Stunty, SkillName::Titchy]],  // P321: + Titchy (ř. 8991-8992)
    ],
    'Nurgle' => [
        ['Beast of Nurgle', 1, [4, 5, 1, 9], [SkillName::Loner, SkillName::DisturbingPresence, SkillName::FoulAppearance, SkillName::MightyBlow, SkillName::Regeneration, SkillName::ReallyStupid, SkillName::Tentacles, SkillName::NurglesRot]],  // P321: + Nurgle's Rot (ř. 8975-8977)
        ['Nurgle Warrior',  4, [4, 4, 2, 9], [SkillName::DisturbingPresence, SkillName::FoulAppearance, SkillName::Regeneration, SkillName::NurglesRot]],  // P321: + Nurgle's Rot (ř. 8972-8973)
        ['Pestigor',        4, [6, 3, 3, 8], [SkillName::Horns, SkillName::Regeneration, SkillName::NurglesRot]],  // P321: bez Disturbing Presence (ř. 8971)
        ['Rotter',          2, [5, 3, 3, 8], [SkillName::Decay, SkillName::NurglesRot]],
    ],
    'Pro Elf' => [
        ['Blitzer',  2, [7, 3, 4, 8], [SkillName::Block, SkillName::SideStep]],
        ['Catcher',  4, [8, 3, 4, 7], [SkillName::Catch, SkillName::NervesOfSteel]],
        ['Thrower',  2, [6, 3, 4, 7], [SkillName::Pass]],  // P321: jen Pass (ř. 8803)
        ['Lineman',  3, [6, 3, 4, 7], []],
    ],
    'Slann' => [
        ['Kroxigor', 1, [6, 5, 1, 9], [SkillName::Loner, SkillName::BoneHead, SkillName::MightyBlow, SkillName::PrehensileTail, SkillName::ThickSkull]],
        ['Blitzer',  4, [7, 3, 3, 8], [SkillName::Leap, SkillName::VeryLongLegs, SkillName::DivingTackle, SkillName::JumpUp]],  // P321: + Jump Up (ř. 9160-9162)
        ['Catcher',  4, [7, 2, 4, 7], [SkillName::Leap, SkillName::VeryLongLegs, SkillName::DivingCatch]],  // P321: ST2 (ř. 9159)
        ['Lineman',  2, [6, 3, 3, 8], [SkillName::Leap, SkillName::VeryLongLegs]],
    ],
    'Underworld' => [
        // OPRAVENO 8.12.2026 (P351) — tady byl „Troll“ a 4 Skaven Linemani. Pravidla ř. 9140-9146: Skaven Linemen 0-2,
        //   jediný Warpstone Troll (P321 to opravil v databázi i v C++, tady ne). Táž jedenáctka jako C++ getUnderworldRoster.
        ['Warpstone Troll',    1, [4, 5, 1, 9], [SkillName::Loner, SkillName::MightyBlow, SkillName::ReallyStupid, SkillName::Regeneration, SkillName::ThrowTeamMate, SkillName::AlwaysHungry], 'Troll'],
        ['Skaven Blitzer',     2, [7, 3, 3, 8], [SkillName::Animosity, SkillName::Block], 'Skaven'],
        ['Skaven Thrower',     2, [7, 3, 3, 7], [SkillName::Animosity, SkillName::Pass, SkillName::SureHands], 'Skaven'],
        ['Underworld Goblin',  4, [6, 2, 3, 7], [SkillName::Dodge, SkillName::RightStuff, SkillName::Stunty], 'Goblin'],  // P321: bez Animosity (ř. 9137-9139)
        ['Skaven Lineman',     2, [7, 3, 3, 7], [SkillName::Animosity], 'Skaven'],
    ],
    'Khorne' => [
        ['Bloodthirster',  1, [6, 5, 1, 9], [SkillName::Loner, SkillName::WildAnimal, SkillName::Claw, SkillName::Frenzy, SkillName::Horns, SkillName::Juggernaut, SkillName::Regeneration]],
        ['Khorne Herald',  2, [6, 3, 3, 8], [SkillName::Frenzy, SkillName::Horns, SkillName::Juggernaut]],
        ['Bloodletter',    4, [6, 3, 3, 7], [SkillName::Horns, SkillName::Juggernaut, SkillName::Regeneration]],  // P321: AV7 (ř. 8953)
        ['Pit Fighter',    4, [6, 3, 3, 8], [SkillName::Frenzy]],
    ],
    'Chaos Pact' => [
        ['Minotaur',           1, [5, 5, 2, 8], [SkillName::Loner, SkillName::Frenzy, SkillName::Horns, SkillName::MightyBlow, SkillName::ThickSkull, SkillName::WildAnimal], 'Minotaur'],
        ['Ogre',               1, [5, 5, 2, 9], [SkillName::Loner, SkillName::BoneHead, SkillName::MightyBlow, SkillName::ThickSkull, SkillName::ThrowTeamMate], 'Ogre'],
        ['Troll',              1, [4, 5, 1, 9], [SkillName::Loner, SkillName::AlwaysHungry, SkillName::MightyBlow, SkillName::ReallyStupid, SkillName::Regeneration, SkillName::ThrowTeamMate], 'Troll'],
        ['Dark Elf Renegade',  1, [6, 3, 4, 8], [SkillName::Animosity], 'DarkElf'],
        ['Goblin Renegade',    1, [6, 2, 3, 7], [SkillName::Animosity, SkillName::Dodge, SkillName::RightStuff, SkillName::Stunty], 'Goblin'],
        ['Skaven Renegade',    1, [7, 3, 3, 7], [SkillName::Animosity], 'Skaven'],
        ['Marauder',           5, [6, 3, 3, 8], []],
    ],
];

/** @return array<int, MatchPlayerDTO> */
function getRaceRoster(TeamSide $side, string $race): array
{
    if (!isset(RACE_ROSTERS[$race])) {
        throw new \InvalidArgumentException("Unknown race: {$race}. Available: " . implode(', ', array_keys(RACE_ROSTERS)));
    }

    return buildRosterFromEntries($side, RACE_ROSTERS[$race], $race);
}

/**
 * Jedenáctka z řádků [pozice, počet, [MA, ST, AG, AV], skilly, (rasa)] — společné pro základní
 * soupisky i pro úroveň TV1500 (cli/tv1500_rosters.php).
 *
 * @param list<array{0: string, 1: int, 2: array{int, int, int, int}, 3: list<SkillName>, 4?: string}> $entries
 * @param string $race rasa soupisky v katalogu (App\Roster\Catalog) — hodnota hráče, P351
 * @return array<int, MatchPlayerDTO>
 */
function buildRosterFromEntries(TeamSide $side, array $entries, string $race): array
{
    $players = [];
    $teamPrefix = $side === TeamSide::HOME ? 'H' : 'A';
    $idOffset = $side === TeamSide::HOME ? 1 : 12;
    $idx = 0;

    foreach ($entries as $entry) {
        $positionalName = $entry[0];
        $count = $entry[1];
        $statArr = $entry[2];
        $skills = $entry[3];
        $raceName = $entry[4] ?? null;
        [$ma, $st, $ag, $av] = $statArr;
        for ($i = 0; $i < $count; $i++) {
            $id = $idOffset + $idx;
            $num = $idx + 1;
            $players[$id] = MatchPlayerDTO::create(
                id: $id,
                playerId: $id,
                name: "{$teamPrefix}-{$positionalName} {$num}",
                number: $num,
                positionalName: $positionalName,
                stats: new PlayerStats($ma, $st, $ag, $av),
                skills: $skills,
                teamSide: $side,
                position: new Position(0, 0),
                cost: PlayerValue::of($race, $positionalName, $skills, new PlayerStats($ma, $st, $ag, $av)),   // P351
                raceName: $raceName,
            )->withPosition(null)->withState(PlayerState::OFF_PITCH);
            $idx++;
        }
    }

    // Kick-Off Return pro JEDNOHO hráče (uživatel 02.10.2026, pravidla ř. 8249–8256):
    // thrower; tým bez throwera (Dwarf) ho dá Runnerovi se Sure Hands.
    // P398 (22.12.2026): vybírá se podle DOVEDNOSTI jako v C++ (`game_simulator.cpp`, krok 1b): první hráč s Pass, jinak
    // první se Sure Hands. Dřív podle názvu pozice (Thrower, Runner) ⇒ goblini a chaos (bez throwera i runnera) ho
    // v PHP neměli, v C++ ano (Goblin +Sure Hands, Beastman +Sure Hands+Two Heads). Uživatel: „má být všude stejné“.
    // ⚠️ Mají-li Pass (nebo Sure Hands) dvě různé pozice, C++ bere nejnižší slot = pozici z KONCE svého seznamu, PHP první
    //   záznam (a pořadí záznamů PHP nemusí odpovídat pořadí pozic C++). Dnes nemá žádná soupiska dvě pozice s Pass ani
    //   dvě se Sure Hands, takže se to nepotká; kdyby se rozdíl projevil na skutečné soupisce, chytí ho
    //   `test_kick_off_return_holder_is_the_same_in_every_base_roster` (samotné pořadí test nehlídá).
    foreach ([SkillName::Pass, SkillName::SureHands] as $korSkill) {
        foreach ($players as $id => $player) {
            if ($player->hasSkill($korSkill) === true) {
                $players[$id] = $player->withSkills([...$player->getSkills(), SkillName::KickOffReturn]);

                return $players;
            }
        }
    }

    return $players;
}
