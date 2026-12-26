<?php

declare(strict_types=1);

namespace App\Roster;

use App\DTO\MatchPlayerDTO;

/**
 * Katalog soupisek BB2016 — skilly s kategorií, rasy a pozice (cena, vlastnosti, přístup, startovní skilly).
 * P351 (8.12.2026): přesunuto ze seed.php, aby z jednoho místa četly databáze (seed.php), CLI soupisky i výpočet
 * hodnoty hráče (PlayerValue). Zdroj pravdy je rules_bb2016.txt; SeedMatchesRulesTest hlídá kategorie skillů.
 */
final class Catalog
{
    /** @var list<array{0: string, 1: string, 2: string}> [jméno, kategorie, popis] */
    public const array SKILLS = [
        // General
        ['Block', 'General', 'Adds block choice to block dice results, preventing knockdown'],
        ['Dodge', 'Agility', 'Allows reroll of failed dodge, opponent must choose stumble on block'],
        ['Sure Hands', 'General', 'Allows reroll of failed pickup'],
        ['Sure Feet', 'Agility', 'Allows reroll of failed GFI'],  // OPRAVENO 8.12.2026 (P351) — tady bylo General. Pravidla ř. 8539: „Sure Feet (Agility)“

        ['Frenzy', 'General', 'Must follow up blocks, second block if pushed back'],
        ['Kick', 'General', 'Allows more accurate kickoff placement'],
        ['Tackle', 'General', 'Opponent cannot use Dodge skill against blocks'],
        ['Pro', 'General', 'Once per turn, reroll any dice roll on 4+'],
        ['Strip Ball', 'General', 'Forces ball carrier to drop ball when pushed back'],
        ['Dauntless', 'General', 'Roll to match stronger opponent\'s strength on block'],
        ['Dirty Player', 'General', '+1 to armor or injury roll when fouling'],
        ['Fend', 'General', 'Opponent cannot follow up after a block'],
        ['Kick-Off Return', 'General', 'Free move for one player after kickoff'],
        ['Leader', 'Passing', 'Grants an extra team reroll'],  // OPRAVENO 8.12.2026 (P351) — tady bylo General. Pravidla ř. 8257: „Leader (Passing)“
        ['Wrestle', 'General', 'Both players placed prone instead of push on block'],

        // Agility
        ['Catch', 'Agility', 'Allows reroll of failed catch'],
        ['Diving Catch', 'Agility', '+1 to catch on accurate pass in adjacent square'],
        ['Diving Tackle', 'Agility', '+1 TZ penalty for dodging, player goes prone'],
        ['Sprint', 'Agility', 'Allows a third GFI attempt'],
        ['Leap', 'Agility', 'Jump over adjacent squares ignoring tackle zones'],
        ['Side Step', 'Agility', 'Choose pushback square instead of opponent'],
        ['Jump Up', 'Agility', 'Stand up for free and block'],
        ['Sneaky Git', 'Agility', 'Avoid being sent off for fouling on doubles'],

        // Strength
        ['Mighty Blow', 'Strength', '+1 to armor or injury roll when blocking'],
        ['Guard', 'Strength', 'Provide assist even in tackle zones'],
        ['Stand Firm', 'Strength', 'Cannot be pushed back from a block'],
        ['Piling On', 'Strength', 'Reroll armor or injury roll (go prone)'],
        ['Grab', 'Strength', 'Choose pushback direction on successful block'],
        ['Break Tackle', 'Strength', 'Use ST instead of AG for dodge rolls'],
        ['Thick Skull', 'Strength', 'Treat stunned as KO\'d on injury table'],
        ['Juggernaut', 'Strength', 'Cannot be wrestled or fended on blitz'],

        // Passing
        ['Accurate', 'Passing', '+1 to passing roll'],
        ['Strong Arm', 'Strength', '+1 to range category for passing'],  // OPRAVENO 8.12.2026 (P351) — tady bylo Passing. Pravidla ř. 8522: „Strong Arm (Strength)“
        ['Safe Throw', 'Passing', 'Reroll interception attempts against you'],
        ['Nerves of Steel', 'Passing', 'Ignore tackle zones for pass, catch, intercept'],
        ['Dump-Off', 'Passing', 'Quick pass when blocked'],
        ['Pass', 'Passing', 'Allows reroll of failed pass'],
        ['Hail Mary Pass', 'Passing', 'Throw anywhere on pitch (inaccurate)'],

        // Mutation
        ['Horns', 'Mutation', '+1 ST when making a blitz'],
        ['Claw', 'Mutation', 'Armor breaks on 8+ regardless of AV'],
        ['Prehensile Tail', 'Mutation', '+1 to dodge rolls for opponents leaving tackle zone'],
        ['Two Heads', 'Mutation', '+1 to dodge rolls'],
        ['Big Hand', 'Mutation', 'Ignore tackle zones for pickup'],
        ['Extra Arms', 'Mutation', '+1 to catch and pickup rolls'],
        ['Tentacles', 'Mutation', 'Opponents must beat ST roll to leave tackle zone'],

        // Extraordinary
        ['Loner', 'Extraordinary', 'Team rerolls only work on 4+'],
        ['Regeneration', 'Extraordinary', 'Roll 4+ to avoid casualty (returned to reserves)'],
        ['Bone-head', 'Extraordinary', 'On 1, lose tackle zones and action'],
        ['Really Stupid', 'Extraordinary', 'Need adjacent ally or 4+ to act'],
        ['Wild Animal', 'Extraordinary', 'Need 4+ to act on non-block actions'],
        ['Throw Team-Mate', 'Extraordinary', 'Can throw a team-mate with Right Stuff'],
        ['Right Stuff', 'Extraordinary', 'Can be thrown by a team-mate'],
        ['Stunty', 'Extraordinary', '+1 dodge, -1 pass against, injured easier'],
        ['No Hands', 'Extraordinary', 'Cannot pick up, carry, or catch the ball'],
        ['Secret Weapon', 'Extraordinary', 'Sent off at the end of the drive'],
        ['Take Root', 'Extraordinary', 'On 1, cannot move for the rest of the drive'],
        ['Disturbing Presence', 'Mutation', '-1 to pass, catch, and intercept for nearby opponents'],
        ['Shadowing', 'General', 'Follow opponent who leaves tackle zone on failed roll'],
        ['Stab', 'Extraordinary', 'Use AG instead of ST for block, no block dice'],

        // Phase 19
        ['Bombardier', 'Extraordinary', 'Can throw a bomb instead of normal pass action'],
        ['Bloodlust', 'Extraordinary', 'Must roll 2+ before any action or bite a Thrall'],
        ['Hypnotic Gaze', 'Extraordinary', 'Target adjacent opponent loses tackle zones on 2+'],
        ['Ball & Chain', 'Extraordinary', 'Moves randomly, auto-blocks anyone contacted'],

        // Phase 20
        ['Decay', 'Extraordinary', 'Roll injury twice and take the worse result'],

        // Phase 21
        ['Chainsaw', 'Extraordinary', 'Auto armor roll instead of block dice, kickback on double 1'],
        ['Foul Appearance', 'Mutation', 'Opponent must roll 2+ before blocking this player'],  // OPRAVENO 8.12.2026 (P351) — tady bylo Extraordinary. Pravidla ř. 8127: „Foul Appearance (Mutation)“
        ['Always Hungry', 'Extraordinary', 'On 1, eat thrown teammate instead of throwing'],
        ['Very Long Legs', 'Mutation', '+1 to Leap and interception rolls'],

        // Phase 22
        ['Animosity', 'Extraordinary', 'Roll D6 when passing/handing off to different race; on 1, action fails'],
        ['Pass Block', 'General', 'Move up to 3 squares toward receiver when opponent declares pass'],

        // Phase 23
        ["Nurgle's Rot", 'Extraordinary', 'Victim infected with Nurgle\'s Rot on casualty kill'],
        ['Titchy', 'Extraordinary', '+1 dodge (like Stunty), opponents easier to dodge away from'],
        // P321 (23.11.2026)
        ['Weeping Dagger', 'Extraordinary', 'Badly Hurt from his block: D6 4+ victim misses next game (league only; no effect in a single match)'],
        ['Timmm-ber!', 'Extraordinary', '+1 to stand-up roll per adjacent standing team-mate not in an enemy tackle zone; 1 always fails'],
        ['Swoop', 'Extraordinary', 'Thrown by TTM: scatters with the throw-in template, +1 to landing; with Stunty does not ignore TZ when dodging'],
        ['Fan Favourite', 'Extraordinary', '+1 FAME for kick-off table results while on the pitch (not Winnings)'],
        ['Stakes', 'Extraordinary', '+1 to the Armour roll when making a Stab against a Khemri, Necromantic, Undead or Vampire team'],

        // Phase 24
        ['Multiple Block', 'Strength', 'Block 2 adjacent opponents (each at +2 ST, no follow-up)'],

        // Phase 25
    ];

    /** @var list<array{0: string, 1: int, 2: bool}> [rasa, cena týmového rerollu, lékárník] */
    public const array RACES = [
        ['Human', 50000, true], // P321: přehoz 50k (ř. 8885)
        ['Orc', 60000, true],
        ['Skaven', 60000, true],
        ['Dwarf', 50000, true],
        ['Wood Elf', 50000, true],
        ['Chaos', 60000, true], // P321: přehoz 60k (ř. 8692)
        ['Undead', 70000, false],
        ['Lizardmen', 60000, true],
        ['Dark Elf', 60000, true], // P321: přehoz 60k (ř. 8761)
        ['Halfling', 60000, true],
        ['Norse', 60000, true],
        ['High Elf', 50000, true],
        ['Vampire', 70000, true],
        ['Amazon', 60000, true], // P321: přehoz 60k (ř. 8727)
        ['Necromantic', 70000, false],
        ['Bretonnian', 70000, true], // P321: přehoz 70k (ř. 8703)
        ['Khemri', 70000, false],
        ['Goblin', 60000, true],
        ['Chaos Dwarf', 70000, true],
        ['Ogre', 70000, true],
        // Phase 22
        ['Nurgle', 70000, false],
        ['Pro Elf', 50000, true],
        ['Slann', 50000, true],
        ['Underworld', 70000, true],
        // Phase 23
        ['Khorne', 70000, true],
        ['Chaos Pact', 70000, true],
    ];

    /**
     * [rasa, pozice, max, cena, MA, ST, AG, AV, normal přístup, double přístup, [startovní skilly]]
     *
     * @var list<array{0: string, 1: string, 2: int, 3: int, 4: int, 5: int, 6: int, 7: int, 8: string, 9: string, 10: list<string>}>
     */
    public const array POSITIONALS = [
        // Human
        ['Human', 'Lineman',  16, 50000,  6, 3, 3, 8, 'G', 'ASP',    []],
        ['Human', 'Catcher',   4, 60000,  8, 2, 3, 7, 'GA', 'SP',    ['Dodge', 'Catch']],  // P321: 60k (rules ř. 8879; oficiální kniha BB2016, evidence/p321_20261123/zdroj OCR ř. 2410)
        ['Human', 'Thrower', 2, 70000, 6, 3, 3, 8, 'GP', 'AS', ['Sure Hands', 'Pass']], // P321: + Pass (ř. 8880)
        ['Human', 'Blitzer',   4, 90000,  7, 3, 3, 8, 'GS', 'AP',    ['Block']],
        ['Human', 'Ogre',      1, 140000, 5, 5, 2, 9, 'S', 'GAP',    ['Loner', 'Bone-head', 'Mighty Blow', 'Thick Skull', 'Throw Team-Mate']],

        // Orc
        ['Orc', 'Lineman',    16, 50000,  5, 3, 3, 9, 'G', 'ASP',    []],
        ['Orc', 'Goblin',      4, 40000,  6, 2, 3, 7, 'A', 'GSP',    ['Dodge', 'Stunty', 'Right Stuff']],
        ['Orc', 'Thrower', 2, 70000, 5, 3, 3, 8, 'GP', 'AS', ['Sure Hands', 'Pass']], // P321: + Pass (ř. 9070)
        ['Orc', 'Black Orc',   4, 80000,  4, 4, 2, 9, 'GS', 'AP',    []],
        ['Orc', 'Blitzer',     4, 80000,  6, 3, 3, 9, 'GS', 'AP',    ['Block']],
        ['Orc', 'Troll', 1, 110000, 4, 5, 1, 9, 'S', 'GAP', ['Loner', 'Really Stupid', 'Regeneration', 'Mighty Blow', 'Throw Team-Mate', 'Always Hungry']], // P321: + Always Hungry (ř. 9073)

        // Skaven
        ['Skaven', 'Lineman',     16, 50000,  7, 3, 3, 7, 'G', 'ASPM',   []],
        ['Skaven', 'Thrower', 2, 70000, 7, 3, 3, 7, 'GP', 'ASM', ['Sure Hands', 'Pass']], // P321: + Pass (ř. 9038)
        ['Skaven', 'Gutter Runner', 4, 80000, 9, 2, 4, 7, 'GA', 'SPM',   ['Dodge', 'Weeping Dagger']], // P321: + Weeping Dagger (ř. 9039, „Weeping Blade“)
        ['Skaven', 'Blitzer',      2, 90000,  7, 3, 3, 8, 'GS', 'APM',   ['Block']],
        // P321: Storm Vermin = Skaven Blitzer (uživatel 23.11.) — duplicitní řádek k „Blitzer“ (spolu by dovolily 4 blitzery místo 0-2, ř. 9040) — vyřazeno
        // ['Skaven', 'Storm Vermin', 2, 90000,  7, 3, 3, 8, 'GS', 'APM',   ['Block']],
        ['Skaven', 'Rat Ogre', 1, 150000, 6, 5, 2, 8, 'S', 'GAPM', ['Loner', 'Wild Animal', 'Mighty Blow', 'Prehensile Tail', 'Frenzy']], // P321: AG2 (ř. 9041)

        // Dwarf
        ['Dwarf', 'Blocker',      16, 70000,  4, 3, 2, 9, 'GS', 'AP',    ['Block', 'Tackle', 'Thick Skull']],
        ['Dwarf', 'Runner',        2, 80000,  6, 3, 3, 8, 'GP', 'AS',    ['Sure Hands', 'Thick Skull']],
        ['Dwarf', 'Blitzer',       2, 80000,  5, 3, 3, 9, 'GS', 'AP',    ['Block', 'Thick Skull']],
        ['Dwarf', 'Troll Slayer', 2, 90000, 5, 3, 2, 8, 'GS', 'AP', ['Frenzy', 'Dauntless', 'Thick Skull', 'Block']], // P321: + Block (ř. 8773)
        ['Dwarf', 'Deathroller', 1, 160000, 4, 7, 1, 10, 'S', 'GAP', ['Loner', 'Break Tackle', 'Mighty Blow', 'Stand Firm', 'Secret Weapon', 'Dirty Player', 'Juggernaut', 'No Hands']], // P321: + Dirty Player, Juggernaut, No Hands (ř. 8774-8776)

        // Wood Elf
        ['Wood Elf', 'Lineman',   16, 70000,  7, 3, 4, 7, 'GA', 'SP',    []],
        ['Wood Elf', 'Catcher', 4, 90000, 8, 2, 4, 7, 'GA', 'SP', ['Dodge', 'Catch', 'Sprint']], // P321: + Sprint (ř. 9102)
        ['Wood Elf', 'Thrower',    2, 90000,  7, 3, 4, 7, 'GAP', 'S',    ['Pass']],
        ['Wood Elf', 'Wardancer', 2, 120000, 8, 3, 4, 7, 'GA', 'SP', ['Block', 'Dodge', 'Leap']], // P321: + Leap (ř. 9104)
        ['Wood Elf', 'Treeman', 1, 120000, 2, 6, 1, 10, 'S', 'GAP', ['Loner', 'Mighty Blow', 'Stand Firm', 'Thick Skull', 'Throw Team-Mate', 'Strong Arm', 'Take Root']], // P321: + Strong Arm, Take Root (ř. 9105-9107)

        // Chaos
        ['Chaos', 'Beastman',       16, 60000,  6, 3, 3, 8, 'GSM', 'AP',   ['Horns']],
        ['Chaos', 'Chaos Warrior',    4, 100000, 5, 4, 3, 9, 'GSM', 'AP',   []],
        ['Chaos', 'Minotaur',         1, 150000, 5, 5, 2, 8, 'SM', 'GAP',   ['Loner', 'Wild Animal', 'Mighty Blow', 'Horns', 'Thick Skull', 'Frenzy']],

        // Undead
        ['Undead', 'Skeleton',       16, 40000,  5, 3, 2, 7, 'G', 'ASP',    ['Regeneration', 'Thick Skull']],
        ['Undead', 'Zombie',         16, 40000,  4, 3, 2, 8, 'G', 'ASP',    ['Regeneration']],
        ['Undead', 'Ghoul',           4, 70000,  7, 3, 3, 7, 'GA', 'SP',    ['Dodge']],
        ['Undead', 'Wight',           2, 90000,  6, 3, 3, 8, 'GS', 'AP',    ['Block', 'Regeneration']],
        ['Undead', 'Mummy',           2, 120000, 3, 5, 1, 9, 'S', 'GAP',    ['Mighty Blow', 'Regeneration']],

        // Lizardmen
        ['Lizardmen', 'Skink',      16, 60000,  8, 2, 3, 7, 'A', 'GSP',    ['Dodge', 'Stunty']],
        ['Lizardmen', 'Saurus',      6, 80000,  6, 4, 1, 9, 'GS', 'AP',    []],
        ['Lizardmen', 'Kroxigor',    1, 140000, 6, 5, 1, 9, 'S', 'GAP',    ['Loner', 'Bone-head', 'Mighty Blow', 'Prehensile Tail', 'Thick Skull']],

        // Dark Elf
        ['Dark Elf', 'Lineman',     16, 70000,  6, 3, 4, 8, 'GA', 'SP',    []],
        ['Dark Elf', 'Runner',       2, 80000,  7, 3, 4, 7, 'GAP', 'S',    ['Dump-Off']],
        ['Dark Elf', 'Assassin', 2, 90000, 6, 3, 4, 7, 'GA', 'SP', ['Shadowing', 'Stab']], // P321: AV7 (ř. 8756)
        ['Dark Elf', 'Blitzer',      4, 100000, 7, 3, 4, 8, 'GA', 'SP',    ['Block']],
        ['Dark Elf', 'Witch Elf',    2, 110000, 7, 3, 4, 7, 'GA', 'SP',    ['Dodge', 'Frenzy', 'Jump Up']],

        // Halfling
        ['Halfling', 'Halfling', 16, 30000, 5, 2, 3, 6, 'A', 'GSP', ['Dodge', 'Stunty', 'Right Stuff']], // P321: MA5 (ř. 8861)
        ['Halfling', 'Treeman', 2, 120000, 2, 6, 1, 10, 'S', 'GAP', ['Mighty Blow', 'Stand Firm', 'Thick Skull', 'Take Root', 'Throw Team-Mate', 'Strong Arm', 'Timmm-ber!']], // P321: bez Loner, + Strong Arm, + Timmm-ber! (ř. 8862-8864)

        // Norse
        ['Norse', 'Lineman',       16, 50000,  6, 3, 3, 7, 'G', 'ASP',    ['Block']],
        ['Norse', 'Thrower',        2, 70000,  6, 3, 3, 7, 'GP', 'AS',    ['Block', 'Pass']],
        ['Norse', 'Runner',         2, 90000,  7, 3, 3, 7, 'GA', 'SP',    ['Block', 'Dauntless']],
        ['Norse', 'Berserker',      2, 90000,  6, 3, 3, 7, 'GS', 'AP',    ['Block', 'Frenzy', 'Jump Up']],
        ['Norse', 'Ulfwerener', 2, 110000, 6, 4, 2, 8, 'GS', 'AP', ['Frenzy']], // P321: doplněno (ř. 9009)
        ['Norse', 'Yhetee',         1, 140000, 5, 5, 1, 8, 'S', 'GAP',    ['Loner', 'Wild Animal', 'Claw', 'Frenzy', 'Disturbing Presence']],

        // High Elf
        ['High Elf', 'Lineman',    16, 70000,  6, 3, 4, 8, 'GA', 'SP',    []],
        ['High Elf', 'Catcher',     4, 90000,  8, 3, 4, 7, 'GA', 'SP',    ['Catch']],
        ['High Elf', 'Thrower',     2, 90000,  6, 3, 4, 8, 'GAP', 'S',    ['Pass', 'Safe Throw']],
        ['High Elf', 'Blitzer', 2, 100000, 7, 3, 4, 8, 'GA', 'SP', ['Block']], // P321: 0-2 (ř. 8849)

        // Vampire
        ['Vampire', 'Thrall',     16, 40000,  6, 3, 3, 7, 'G', 'ASP',    []],
        ['Vampire', 'Vampire', 6, 110000, 6, 4, 4, 8, 'GAS', 'P', ['Hypnotic Gaze', 'Regeneration', 'Bloodlust']], // P321: 0-6, přístup GAS/P (ř. 9088)

        // Amazon
        ['Amazon', 'Linewoman',  16, 50000,  6, 3, 3, 7, 'G', 'ASP',    ['Dodge']],
        ['Amazon', 'Thrower',     2, 70000,  6, 3, 3, 7, 'GP', 'AS',    ['Dodge', 'Pass']],
        ['Amazon', 'Catcher',     2, 70000,  6, 3, 3, 7, 'GA', 'SP',    ['Dodge', 'Catch']],
        ['Amazon', 'Blitzer',     4, 90000,  6, 3, 3, 7, 'GS', 'AP',    ['Block', 'Dodge']],

        // Necromantic
        ['Necromantic', 'Zombie',      16, 40000,  4, 3, 2, 8, 'G', 'ASP',    ['Regeneration']],
        ['Necromantic', 'Ghoul',        2, 70000,  7, 3, 3, 7, 'GA', 'SP',    ['Dodge']],
        ['Necromantic', 'Wight',        2, 90000,  6, 3, 3, 8, 'GS', 'AP',    ['Block', 'Regeneration']],
        ['Necromantic', 'Flesh Golem', 2, 110000, 4, 4, 2, 9, 'GS', 'AP', ['Regeneration', 'Stand Firm', 'Thick Skull']], // P321: + Thick Skull (ř. 8941)
        ['Necromantic', 'Werewolf',     2, 120000, 8, 3, 3, 8, 'GA', 'SP',    ['Claw', 'Frenzy', 'Regeneration']],

        // Bretonnian
        ['Bretonnian', 'Peasant Lineman', 16, 40000, 6, 3, 2, 7, 'G', 'ASP', ['Fend']], // P321: AG2 (ř. 8700)
        ['Bretonnian', 'Blocker', 4, 70000, 6, 3, 3, 8, 'GS', 'AP', ['Wrestle']], // P321: bez Fend (ř. 8701)
        ['Bretonnian', 'Blitzer', 4, 110000, 7, 3, 3, 8, 'GAP', 'S', ['Block', 'Catch', 'Dauntless']], // P321: přístup GAP/S (ř. 8702)

        // Khemri
        ['Khemri', 'Skeleton',       16, 40000,  5, 3, 2, 7, 'G', 'ASP',    ['Regeneration', 'Thick Skull']],
        ['Khemri', 'Thro-Ra',         2, 70000,  6, 3, 2, 7, 'GP', 'AS',    ['Pass', 'Regeneration', 'Sure Hands']],
        ['Khemri', 'Blitz-Ra',        2, 90000,  6, 3, 2, 8, 'GS', 'AP',    ['Block', 'Regeneration']],
        ['Khemri', 'Tomb Guardian',   4, 100000, 4, 5, 1, 9, 'S', 'GAP',    ['Decay', 'Regeneration']],

        // Goblin
        ['Goblin', 'Goblin',      16, 40000,  6, 2, 3, 7, 'A', 'GSP',    ['Dodge', 'Right Stuff', 'Stunty']],
        ['Goblin', 'Bombardier',    1, 40000,  6, 2, 3, 7, 'A', 'GSP',    ['Bombardier', 'Dodge', 'Secret Weapon', 'Stunty']],
        ['Goblin', 'Looney',        1, 40000,  6, 2, 3, 7, 'A', 'GSP',    ['Chainsaw', 'Secret Weapon', 'Stunty']],
        ['Goblin', 'Fanatic',       1, 70000,  3, 7, 3, 7, 'S', 'GAP',    ['Ball & Chain', 'No Hands', 'Secret Weapon', 'Stunty']],
        ['Goblin', 'Pogoer',        1, 70000,  7, 2, 3, 7, 'A', 'GSP',    ['Dodge', 'Leap', 'Very Long Legs', 'Stunty']],
        ['Goblin', 'Doom Diver',    1, 60000,  6, 2, 3, 7, 'A', 'GSP',    ['Right Stuff', 'Stunty', 'Swoop']], // P321: ř. 8826
        ['Goblin', "'Ooligan",      1, 70000,  6, 2, 3, 7, 'A', 'GSP',    ['Disturbing Presence', 'Dodge', 'Fan Favourite', 'Right Stuff', 'Stunty']], // P321: ř. 8828-8830
        ['Goblin', 'Troll',         2, 110000, 4, 5, 1, 9, 'S', 'GAP',    ['Loner', 'Mighty Blow', 'Really Stupid', 'Regeneration', 'Throw Team-Mate', 'Always Hungry']],

        // Chaos Dwarf
        ['Chaos Dwarf', 'Hobgoblin',    16, 40000,  6, 3, 3, 7, 'G', 'ASP',    []],
        ['Chaos Dwarf', 'Blocker', 6, 70000, 4, 3, 2, 9, 'GS', 'APM', ['Block', 'Thick Skull', 'Tackle']], // P321: přístup GS/APM (ř. 8740)
        ['Chaos Dwarf', 'Bull Centaur',   2, 130000, 6, 4, 2, 9, 'GS', 'AP',    ['Sprint', 'Sure Feet', 'Thick Skull']],
        ['Chaos Dwarf', 'Minotaur', 1, 150000, 5, 5, 2, 8, 'S', 'GAPM', ['Loner', 'Frenzy', 'Horns', 'Mighty Blow', 'Thick Skull', 'Wild Animal']], // P321: přístup S/GAPM (ř. 8742-8744)

        // Ogre
        ['Ogre', 'Snotling', 16, 20000, 5, 1, 3, 5, 'A', 'GSP', ['Dodge', 'Right Stuff', 'Side Step', 'Stunty', 'Titchy']], // P321: + Titchy (ř. 8991-8992)
        ['Ogre', 'Ogre', 6, 140000, 5, 5, 2, 9, 'S', 'GAP', ['Bone-head', 'Mighty Blow', 'Thick Skull', 'Throw Team-Mate']], // P321: bez Loner a Always Hungry (ř. 8994-8995)

        // Nurgle
        ['Nurgle', 'Rotter', 16, 40000, 5, 3, 3, 8, 'GM', 'ASP', ['Decay', "Nurgle's Rot"]], // P321: přístup GM/ASP (ř. 8970)
        ['Nurgle', 'Pestigor', 4, 80000, 6, 3, 3, 8, 'GSM', 'AP', ['Horns', 'Regeneration', "Nurgle's Rot"]], // P321: bez Disturbing Presence (ř. 8971)
        ['Nurgle', 'Nurgle Warrior', 4, 110000, 4, 4, 2, 9, 'GSM', 'AP', ['Disturbing Presence', 'Foul Appearance', 'Regeneration', "Nurgle's Rot"]], // P321: + Nurgle's Rot (ř. 8972-8973)
        ['Nurgle', 'Beast of Nurgle', 1, 140000, 4, 5, 1, 9, 'S', 'GAPM', ['Loner', 'Disturbing Presence', 'Foul Appearance', 'Mighty Blow', 'Regeneration', 'Really Stupid', 'Tentacles', "Nurgle's Rot"]], // P321: + Nurgle's Rot, přístup S/GAPM (ř. 8975-8978); Mighty Blow ponechán — text ho vynechává, vada dokumentu (uživatel 23.11.)

        // Pro Elf
        ['Pro Elf', 'Lineman',  16, 60000,  6, 3, 4, 7, 'GA', 'SP',    []],
        ['Pro Elf', 'Catcher',   4, 100000, 8, 3, 4, 7, 'GA', 'SP',    ['Catch', 'Nerves of Steel']],
        ['Pro Elf', 'Thrower', 2, 70000, 6, 3, 4, 7, 'GAP', 'S', ['Pass']], // P321: jen Pass (ř. 8803)
        ['Pro Elf', 'Blitzer',   2, 110000, 7, 3, 4, 8, 'GA', 'SP',    ['Block', 'Side Step']],

        // Slann
        ['Slann', 'Lineman',   16, 60000,  6, 3, 3, 8, 'G', 'ASP',    ['Leap', 'Very Long Legs']],
        ['Slann', 'Catcher', 4, 80000, 7, 2, 4, 7, 'GA', 'SP', ['Leap', 'Very Long Legs', 'Diving Catch']], // P321: ST2 (ř. 9159)
        ['Slann', 'Blitzer', 4, 110000, 7, 3, 3, 8, 'GAS', 'P', ['Leap', 'Very Long Legs', 'Diving Tackle', 'Jump Up']], // P321: + Jump Up, přístup GAS/P (ř. 9160-9162)
        ['Slann', 'Kroxigor',   1, 140000, 6, 5, 1, 9, 'S', 'GAP',    ['Loner', 'Bone-head', 'Mighty Blow', 'Prehensile Tail', 'Thick Skull']],

        // Underworld
        ['Underworld', 'Underworld Goblin', 12, 40000, 6, 2, 3, 7, 'AM', 'GSP', ['Dodge', 'Right Stuff', 'Stunty']], // P321: 0-12 (Teams of Legend v4; uživatel 23.11.), bez Animosity (ř. 9137-9139)
        ['Underworld', 'Skaven Lineman', 2, 50000, 7, 3, 3, 7, 'GM', 'ASP', ['Animosity']], // P321: 0-2 (ř. 9140)
        ['Underworld', 'Skaven Thrower',     2, 70000,  7, 3, 3, 7, 'GMP', 'AS',    ['Animosity', 'Pass', 'Sure Hands']],
        ['Underworld', 'Skaven Blitzer',     2, 90000,  7, 3, 3, 8, 'GSM', 'AP',    ['Animosity', 'Block']],
        // P321: pravidla ř. 9143 znají jen Warpstone Troll — vyřazeno z výchozí soupisky
        // ['Underworld', 'Troll',              1, 110000, 4, 5, 1, 9, 'S', 'GAP',     ['Loner', 'Mighty Blow', 'Really Stupid', 'Regeneration', 'Throw Team-Mate', 'Always Hungry']],
        ['Underworld', 'Warpstone Troll', 1, 110000, 4, 5, 1, 9, 'SM', 'GAP', ['Loner', 'Mighty Blow', 'Really Stupid', 'Regeneration', 'Always Hungry', 'Throw Team-Mate']], // P321: podle ř. 9143-9146 (bez Secret Weapon, + Always Hungry, Throw Team-Mate)

        // Khorne
        ['Khorne', 'Pit Fighter', 16, 60000, 6, 3, 3, 8, 'GP', 'AS', ['Frenzy']], // P321: přístup GP/AS (ř. 8952)
        ['Khorne', 'Bloodletter', 4, 80000, 6, 3, 3, 7, 'GAS', 'P', ['Horns', 'Juggernaut', 'Regeneration']], // P321: AV7, 80k, přístup GAS/P (ř. 8953)
        ['Khorne', 'Khorne Herald',    2, 90000,  6, 3, 3, 8, 'GS', 'AP',    ['Frenzy', 'Horns', 'Juggernaut']],
        ['Khorne', 'Bloodthirster',    1, 180000, 6, 5, 1, 9, 'S', 'GAP',    ['Loner', 'Wild Animal', 'Claw', 'Frenzy', 'Horns', 'Juggernaut', 'Regeneration']],

        // Chaos Pact
        ['Chaos Pact', 'Marauder', 12, 50000, 6, 3, 3, 8, 'GSPM', 'A', []], // P321: přístup GSPM/A (ř. 9175)
        ['Chaos Pact', 'Dark Elf Renegade', 1, 70000, 6, 3, 4, 8, 'GAM', 'SP', ['Animosity']], // P321: přístup GAM/SP (ř. 9179)
        ['Chaos Pact', 'Goblin Renegade', 1, 40000, 6, 2, 3, 7, 'AM', 'GSP', ['Animosity', 'Dodge', 'Right Stuff', 'Stunty']], // P321: přístup AM/GSP (ř. 9176)
        ['Chaos Pact', 'Skaven Renegade',      1, 50000,  7, 3, 3, 7, 'GM', 'ASP',    ['Animosity']],
        ['Chaos Pact', 'Orc Renegade', 1, 50000, 5, 3, 3, 9, 'GM', 'ASP', ['Animosity']], // P321: doplněno (ř. 9177)
        ['Chaos Pact', 'Troll', 1, 110000, 4, 5, 1, 9, 'S', 'GAPM', ['Loner', 'Always Hungry', 'Mighty Blow', 'Really Stupid', 'Regeneration', 'Throw Team-Mate']], // P321: přístup S/GAPM (ř. 9180-9183)
        ['Chaos Pact', 'Ogre', 1, 140000, 5, 5, 2, 9, 'S', 'GAPM', ['Loner', 'Bone-head', 'Mighty Blow', 'Thick Skull', 'Throw Team-Mate']], // P321: přístup S/GAPM (ř. 9184-9186)
        ['Chaos Pact', 'Minotaur', 1, 150000, 5, 5, 2, 8, 'S', 'GAPM', ['Loner', 'Frenzy', 'Horns', 'Mighty Blow', 'Thick Skull', 'Wild Animal']], // P321: přístup S/GAPM (ř. 9187-9189)

    ];

    /**
     * Animosity (ř. 7796-7811, uživatel 25. 12. 2026 „přidej animosity všude“): rasa pozice v soupiskách s Animosity
     * (podsvětí ř. 9137-9146, Chaos Pact ř. 9175-9189) — komu hráč s Animosity dá míč bez hodu. Jinde rasa pozice
     * nehraje roli (null). C++ `PlayerTemplate::race`.
     *
     * @var array<string, array<string, string>>
     */
    public const array RASY_POZIC = [
        'Underworld' => [
            'Underworld Goblin' => 'Goblin',
            'Skaven Lineman' => 'Skaven',
            'Skaven Thrower' => 'Skaven',
            'Skaven Blitzer' => 'Skaven',
            'Warpstone Troll' => 'Troll',
        ],
        'Chaos Pact' => [
            'Marauder' => 'Human',
            'Dark Elf Renegade' => 'DarkElf',
            'Goblin Renegade' => 'Goblin',
            'Skaven Renegade' => 'Skaven',
            'Orc Renegade' => 'Orc',
            'Troll' => 'Troll',
            'Ogre' => 'Ogre',
            'Minotaur' => 'Minotaur',
        ],
    ];

    /** Rasa hráče pro Animosity: hvězda (`STAR_PLAYERS`) = `MatchPlayerDTO::RASA_HVEZDY`, jinak `RASY_POZIC`, jinak null. */
    public static function rasaHrace(string $rasaTymu, string $pozice): ?string
    {
        if (isset(self::STAR_PLAYERS[$pozice]) === true) {
            return MatchPlayerDTO::RASA_HVEZDY;
        }

        return self::RASY_POZIC[$rasaTymu][$pozice] ?? null;
    }

    /**
     * Hvězdní hráči v soupiskách enginů (ř. 2899-2913; ceny ř. 8836-8838) — jméno => cena.
     *
     * @var array<string, int>
     */
    public const array STAR_PLAYERS = [
        'Ripper Bolgrot' => 270000,   // ř. 7627-7631
        'Scrappa Sorehead' => 150000, // ř. 7637-7641
        'Deeproot Strongbranch' => 300000, // ř. 7367, 8867 (P421b)
        'Puggy Baconbreath' => 140000, // ř. 7598, 8867 (P421b)
    ];
}
