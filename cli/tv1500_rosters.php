<?php

declare(strict_types=1);

/**
 * Úroveň TV1500 pro pět měřených ras (kniha P165, uživatel 07.10.2026) + goblini (P288), chaos (P397), podsvětí a Chaos Pact (P421i) —
 * TATÁŽ jedenáctka jako
 * v C++ (`engine/src/roster.cpp`, `get*Roster1500`). Dva enginy, jedna sestava: kdo změní jednu
 * stranu, změní i druhou.
 *
 * Doktrína rohů klece: Stand Firm na rozích a Mighty Blow na dvou protilehlých rozích (mlátící tým),
 * agilní tým Side Step. Trpaslíci: rohy = čtyři Longbeardi („blitzeři nejsou vhodní na rohy, ale na
 * blitz a prořezávání cesty vpřed“); Stand Firm hlavně prorážečům (Blitzeři, Troll Slayeři), ne hráči
 * s Wrestle. Skaven: Rat Ogre i rychlý Gutter Runner v jedné sestavě. Výsledná hodnota týmu (ceny BB2016, 11 hráčů + 3 týmové
 * rerolly + lékárník): trpaslíci 1490 · wood-elf 1520 · skaven 1520 · ork 1500 · člověk 1490 (stav 7.10.; platná čísla
 * v RostersMatchCatalogTest — 15.12.2026 Troll Slayeři a Rat Ogre +Break Tackle: trpaslíci 1530, skaven 1540).
 * ⛔ P401 (22.12.2026): to je jen jedenáctka; TV podle pravidel počítá i náhradníky — C++ lavička 2 hráči (řádek 0),
 * platná čísla v C++ `RosterCost.PlayersInTheMatchCarry…`; PHP lavičku nemá (P402). P433 (27.12.2026): u Wood Elf, Orc,
 * Orc B, Human a Chaos má první náhradník v C++ upravený skill (vyrovnání TV na 1700–1720) — jen C++, jedenáctka beze změny.
 *
 * Řádek: [pozice, počet, [MA, ST, AG, AV], skilly]. Skilly jsou ÚPLNÉ (vrozené i dokoupené).
 */

use App\Enum\SkillName;
use App\Enum\TeamSide;

require_once __DIR__ . '/race_rosters.php';

const TV1500_ROSTERS = [
    'Dwarf' => [
        ['Blocker',      2, [4, 3, 2, 9], [SkillName::Block, SkillName::Tackle, SkillName::ThickSkull, SkillName::Guard, SkillName::StandFirm]],
        ['Blocker',      2, [4, 3, 2, 9], [SkillName::Block, SkillName::Tackle, SkillName::ThickSkull, SkillName::MightyBlow]],
        ['Blitzer',      1, [5, 3, 3, 9], [SkillName::Block, SkillName::ThickSkull, SkillName::Tackle, SkillName::MightyBlow, SkillName::StandFirm]],
        ['Blitzer',      1, [5, 3, 3, 9], [SkillName::Block, SkillName::ThickSkull, SkillName::Tackle, SkillName::MightyBlow, SkillName::StandFirm, SkillName::Pro]],
        ['Troll Slayer', 2, [5, 3, 2, 8], [SkillName::Block, SkillName::Frenzy, SkillName::ThickSkull, SkillName::Dauntless, SkillName::Guard, SkillName::MightyBlow, SkillName::StandFirm, SkillName::BreakTackle]],  // 15.12.2026 + Break Tackle (uživatel)
        // P400: Runner +Sure Feet PŘED druhým — Kick-Off Return dostane týž jako v C++ (nejnižší slot = řádek z konce)
        ['Runner',       1, [6, 3, 3, 8], [SkillName::SureHands, SkillName::ThickSkull, SkillName::Block, SkillName::SureFeet]],
        ['Runner',       1, [6, 3, 3, 8], [SkillName::SureHands, SkillName::ThickSkull, SkillName::Block, SkillName::Kick]],   // P407e (23.12.2026): Kick z P407b (uživatel „2 ano“), parita s C++ roster.cpp
        ['Blocker',      1, [4, 3, 2, 9], [SkillName::Block, SkillName::Tackle, SkillName::ThickSkull, SkillName::Wrestle]],
    ],
    'Wood Elf' => [
        ['Lineman',   3, [7, 3, 4, 7], [SkillName::Block]],
        // uživatel 4.11.: lovec (AG ≥ 4 + Strip Ball + Wrestle) i u elfů ⇒ Wrestle z Linemana na Wardancera, TV stejná
        ['Wardancer', 1, [8, 3, 4, 7], [SkillName::Block, SkillName::Dodge, SkillName::Leap, SkillName::StripBall, SkillName::Pro, SkillName::Wrestle]],
        ['Wardancer', 1, [8, 3, 4, 7], [SkillName::Block, SkillName::Dodge, SkillName::Leap, SkillName::SideStep]],
        ['Catcher',   1, [8, 2, 4, 7], [SkillName::Catch, SkillName::Dodge, SkillName::Sprint, SkillName::Block, SkillName::DivingCatch, SkillName::SureFeet]],   // P400
        // uživatel 16.10.: jeden Catcher Nerves of Steel místo Diving Catch (chytá bez −1 za zóny)
        ['Catcher',   1, [8, 2, 4, 7], [SkillName::Catch, SkillName::Dodge, SkillName::Sprint, SkillName::Block, SkillName::NervesOfSteel]],
        ['Thrower',   1, [7, 3, 4, 7], [SkillName::Pass, SkillName::Block, SkillName::Accurate]],
        // P321 bod 4 (parita C++ 6ac70c4f, dorovnáno 24.11. — PHP zůstalo pozadu): + Strong Arm, Throw Team-Mate (ř. 9105-9107)
        ['Treeman',   1, [2, 6, 1, 10], [SkillName::Loner, SkillName::TakeRoot, SkillName::StandFirm, SkillName::MightyBlow, SkillName::ThickSkull, SkillName::Guard, SkillName::StrongArm, SkillName::ThrowTeamMate]],
        // uživatel 16.10.: jeden Lineman bez Wrestle (jen Dodge), TV 1510
        ['Lineman',   1, [7, 3, 4, 7], [SkillName::Dodge]],
        ['Lineman',   1, [7, 3, 4, 7], [SkillName::Dodge, SkillName::Kick]],   // P407e (23.12.2026): Kick z P407b (uživatel „2 ano“), parita s C++ roster.cpp
    ],
    'Skaven' => [
        // uživatel 18.10.: lovec +Strip Ball za Wrestle jednoho Linemana; hlavní Blitzer Strip Ball místo Guard
        ['Lineman',       2, [7, 3, 3, 7], [SkillName::Wrestle]],
        ['Lineman',       1, [7, 3, 3, 7], [SkillName::Kick]],   // P407e (23.12.2026): Kick z P407b (uživatel „2 ano“), parita s C++ roster.cpp
        ['Gutter Runner', 1, [10, 2, 4, 7], [SkillName::Dodge, SkillName::SureFeet, SkillName::Sprint, SkillName::Block, SkillName::SideStep]],
        ['Gutter Runner', 2, [9, 2, 4, 7], [SkillName::Dodge, SkillName::Block, SkillName::SideStep]],
        ['Gutter Runner', 1, [9, 2, 4, 7], [SkillName::Dodge, SkillName::Wrestle, SkillName::Horns, SkillName::SideStep, SkillName::StripBall]],
        ['Blitzer',       1, [7, 3, 3, 8], [SkillName::Block, SkillName::StripBall, SkillName::MightyBlow]],
        ['Blitzer',       1, [7, 3, 3, 8], [SkillName::Block, SkillName::Guard]],
        ['Thrower',       1, [7, 3, 3, 7], [SkillName::SureHands, SkillName::Pass, SkillName::Block, SkillName::Pro]],
        ['Rat Ogre',      1, [6, 5, 2, 8], [SkillName::Loner, SkillName::Frenzy, SkillName::MightyBlow, SkillName::WildAnimal, SkillName::PrehensileTail, SkillName::BreakTackle]],  // 15.12.2026 + Break Tackle (uživatel)
    ],
    'Orc' => [
        ['Blitzer',   2, [6, 3, 3, 9], [SkillName::Block, SkillName::Guard]],
        ['Blitzer',   1, [6, 3, 3, 9], [SkillName::Block, SkillName::MightyBlow, SkillName::Pro]],
        ['Blitzer',   1, [6, 3, 3, 9], [SkillName::Block, SkillName::StripBall, SkillName::Tackle]],
        ['Black Orc', 1, [4, 4, 2, 9], [SkillName::Guard, SkillName::Block, SkillName::StandFirm, SkillName::MightyBlow]],
        // uživatel 20.10.: Grab jednomu ze silných orků místo Mighty Blow (TV stejná)
        ['Black Orc', 1, [4, 4, 2, 9], [SkillName::Guard, SkillName::Block, SkillName::StandFirm, SkillName::Grab]],
        ['Black Orc', 1, [4, 4, 2, 9], [SkillName::Guard, SkillName::Block, SkillName::StandFirm]],
        ['Black Orc', 1, [4, 4, 2, 9], [SkillName::Guard, SkillName::Block, SkillName::StandFirm, SkillName::MightyBlow]],   // P400b
        ['Thrower',   1, [5, 3, 3, 8], [SkillName::SureHands, SkillName::Pass, SkillName::Block, SkillName::SureFeet]],   // P400
        ['Lineman',   1, [5, 3, 3, 9], [SkillName::Wrestle, SkillName::Kick]],   // P407e (23.12.2026): Kick z P407b (uživatel „2 ano“), parita s C++ roster.cpp
        ['Lineman',   1, [5, 3, 3, 9], [SkillName::Wrestle, SkillName::Tackle]],   // P400b
    ],
    // P421 (uživatel 23.12.2026, „1 ano“): Orkové B — jen zkušební tým P418 (hod spoluhráčem), parita C++ getOrcRosterB1500;
    //   místo Lineman +Wrestle+Tackle a jednoho Blitzera +Guard Troll a Goblin +Sure Feet+Sprint (TV stejná). Ceny rasy Orc.
    'Orc B' => [
        ['Blitzer',   1, [6, 3, 3, 9], [SkillName::Block, SkillName::Guard]],
        ['Blitzer',   1, [6, 3, 3, 9], [SkillName::Block, SkillName::MightyBlow, SkillName::Pro]],
        ['Blitzer',   1, [6, 3, 3, 9], [SkillName::Block, SkillName::StripBall, SkillName::Tackle]],
        ['Black Orc', 1, [4, 4, 2, 9], [SkillName::Guard, SkillName::Block, SkillName::StandFirm, SkillName::MightyBlow]],
        ['Black Orc', 1, [4, 4, 2, 9], [SkillName::Guard, SkillName::Block, SkillName::StandFirm, SkillName::Grab]],
        ['Black Orc', 1, [4, 4, 2, 9], [SkillName::Guard, SkillName::Block, SkillName::StandFirm]],
        ['Black Orc', 1, [4, 4, 2, 9], [SkillName::Guard, SkillName::Block, SkillName::StandFirm, SkillName::MightyBlow]],
        ['Thrower',   1, [5, 3, 3, 8], [SkillName::SureHands, SkillName::Pass, SkillName::Block, SkillName::SureFeet]],
        ['Lineman',   1, [5, 3, 3, 9], [SkillName::Wrestle, SkillName::Kick]],
        ['Troll',     1, [4, 5, 1, 9], [SkillName::Loner, SkillName::AlwaysHungry, SkillName::MightyBlow, SkillName::ReallyStupid, SkillName::Regeneration, SkillName::ThrowTeamMate]],
        ['Goblin',    1, [6, 2, 3, 7], [SkillName::RightStuff, SkillName::Dodge, SkillName::Stunty, SkillName::SureFeet, SkillName::Sprint]],
    ],
    'Human' => [
        ['Lineman',  1, [6, 3, 3, 8], [SkillName::Block, SkillName::Kick]],   // P407e (23.12.2026): Kick z P407b (uživatel „2 ano“), parita s C++ roster.cpp
        ['Blitzer',  1, [7, 3, 3, 8], [SkillName::Block, SkillName::Guard, SkillName::StandFirm, SkillName::MightyBlow]],
        // uživatel 07.10.: Dauntless na jednom Blitzerovi (proti orkům), místo Mighty Blow; Stand Firm oběma s Guard
        ['Blitzer',  1, [7, 3, 3, 8], [SkillName::Block, SkillName::Guard, SkillName::StandFirm, SkillName::Dauntless]],
        // uživatel 07.10.: lovec Wrestle místo Stand Firm; Blitzer bez Guard Tackle místo Stand Firm
        ['Blitzer',  1, [7, 3, 3, 8], [SkillName::Block, SkillName::MightyBlow, SkillName::Tackle]],
        ['Blitzer',  1, [7, 3, 3, 8], [SkillName::Block, SkillName::StripBall, SkillName::Tackle, SkillName::Wrestle]],
        ['Thrower',  1, [6, 3, 3, 8], [SkillName::SureHands, SkillName::Pass, SkillName::Block, SkillName::Pro, SkillName::Accurate]],   // P400b
        ['Catcher',  1, [8, 2, 3, 7], [SkillName::Catch, SkillName::Dodge, SkillName::Block, SkillName::SideStep, SkillName::DivingCatch]],   // P400b
        ['Catcher',  1, [8, 2, 3, 7], [SkillName::Catch, SkillName::Dodge, SkillName::Block, SkillName::SideStep, SkillName::SureFeet]],   // P400
        ['Ogre',     1, [5, 5, 2, 9], [SkillName::Loner, SkillName::BoneHead, SkillName::MightyBlow, SkillName::ThickSkull, SkillName::ThrowTeamMate, SkillName::Block]],
        ['Lineman',  2, [6, 3, 3, 8], [SkillName::Wrestle]],
    ],
    // P421c (uživatel 23.12.2026 „ano“): Lidé B — jen kontrola kuchaře, parita C++ getHumanRosterB1500: místo Ogra
    //   Lineman +Block, místo 2× Lineman +Wrestle 2× Lineman, 0 přehozů (PHP lavičku nemá). Ceny rasy Human. Jedenáctka 1210.
    'Human B' => [
        ['Lineman',  1, [6, 3, 3, 8], [SkillName::Block, SkillName::Kick]],   // P407e (23.12.2026): Kick z P407b (uživatel „2 ano“), parita s C++ roster.cpp
        ['Blitzer',  1, [7, 3, 3, 8], [SkillName::Block, SkillName::Guard, SkillName::StandFirm, SkillName::MightyBlow]],
        // uživatel 07.10.: Dauntless na jednom Blitzerovi (proti orkům), místo Mighty Blow; Stand Firm oběma s Guard
        ['Blitzer',  1, [7, 3, 3, 8], [SkillName::Block, SkillName::Guard, SkillName::StandFirm, SkillName::Dauntless]],
        // uživatel 07.10.: lovec Wrestle místo Stand Firm; Blitzer bez Guard Tackle místo Stand Firm
        ['Blitzer',  1, [7, 3, 3, 8], [SkillName::Block, SkillName::MightyBlow, SkillName::Tackle]],
        ['Blitzer',  1, [7, 3, 3, 8], [SkillName::Block, SkillName::StripBall, SkillName::Tackle, SkillName::Wrestle]],
        ['Thrower',  1, [6, 3, 3, 8], [SkillName::SureHands, SkillName::Pass, SkillName::Block, SkillName::Pro, SkillName::Accurate]],   // P400b
        ['Catcher',  1, [8, 2, 3, 7], [SkillName::Catch, SkillName::Dodge, SkillName::Block, SkillName::SideStep, SkillName::DivingCatch]],   // P400b
        ['Catcher',  1, [8, 2, 3, 7], [SkillName::Catch, SkillName::Dodge, SkillName::Block, SkillName::SideStep, SkillName::SureFeet]],   // P400
        ['Lineman',  1, [6, 3, 3, 8], [SkillName::Block]],   // P421c: místo Ogra
        ['Lineman',  2, [6, 3, 3, 8], []],   // P421c: místo 2× Lineman +Wrestle
    ],
    // P421b (uživatel 23.12.2026) — hobiti s kuchařem, jen kontrola kuchaře a hodu spoluhráčem (P418), ne běžná měření.
    //   Parita C++ getHalflingRosterB1500: 2× Treeman +Block+Guard 170, hvězdy Deeproot Strongbranch 300 (ř. 7367) a Puggy
    //   Baconbreath 140 (ř. 7598), Halfling +Sure Hands / 2× +Sure Feet+Sprint / +Kick / 3× +Side Step+Sure Feet. Jedenáctka 1250,
    //   4 přehozy; PHP lavičku nemá. Master Chef 100: P423 (27.12.2026) zapnutý, getTv1500MasterChef.
    'Halfling B' => [
        ['Treeman',  2, [2, 6, 1, 10], [SkillName::StrongArm, SkillName::MightyBlow, SkillName::StandFirm, SkillName::ThickSkull, SkillName::TakeRoot, SkillName::ThrowTeamMate, SkillName::Timmmber, SkillName::Block, SkillName::Guard]],
        ['Deeproot Strongbranch', 1, [2, 7, 1, 10], [SkillName::Loner, SkillName::Block, SkillName::MightyBlow, SkillName::StandFirm, SkillName::StrongArm, SkillName::ThickSkull, SkillName::ThrowTeamMate]],
        ['Puggy Baconbreath', 1, [5, 3, 3, 6], [SkillName::Loner, SkillName::Block, SkillName::Dodge, SkillName::NervesOfSteel, SkillName::RightStuff, SkillName::Stunty]],
        ['Halfling', 1, [5, 2, 3, 6], [SkillName::Dodge, SkillName::RightStuff, SkillName::Stunty, SkillName::SureHands]],
        ['Halfling', 2, [5, 2, 3, 6], [SkillName::Dodge, SkillName::RightStuff, SkillName::Stunty, SkillName::SureFeet, SkillName::Sprint]],
        ['Halfling', 1, [5, 2, 3, 6], [SkillName::Dodge, SkillName::RightStuff, SkillName::Stunty, SkillName::Kick]],
        ['Halfling', 3, [5, 2, 3, 6], [SkillName::Dodge, SkillName::RightStuff, SkillName::Stunty, SkillName::SideStep, SkillName::SureFeet]],
    ],
    // P288 (audit goblinů 10.11.2026): táž jedenáctka jako C++ getGoblinRoster1500 (P267, „u goblinů jde o ověření
    // pravidel“) — co nejvíc goblinních mechanik. Star playeři Ripper Bolgrot (ř. 7627-7631) a Scrappa Sorehead
    // (ř. 7637-7641). 1270 + 3 rerolly 180 + lékárník 50 = 1500 (P287: 2 rerolly + lékárník + 1 úplatek = 1490, getTv1500TeamExtras).
    'Goblin' => [
        // P321 (23.11.2026): Doom Diver (Swoop) a 'Ooligan (Fan Favourite) místo dvou goblinů +SS+SF ⇒ TV 1460; parita C++
        ['Goblin',         1, [6, 2, 3, 7], [SkillName::Dodge, SkillName::RightStuff, SkillName::Stunty, SkillName::SideStep, SkillName::SureHands]],
        // P407d (uživatel 23.12.2026, „3 ano“): Goblin +SS+SF+Kick místo Doom Divera; ten v C++ sedí na lavičce (PHP lavičku nemá — P402)
        ['Goblin',         1, [6, 2, 3, 7], [SkillName::Dodge, SkillName::RightStuff, SkillName::Stunty, SkillName::SideStep, SkillName::SureFeet, SkillName::Kick]],
        ["'Ooligan",       1, [6, 2, 3, 7], [SkillName::DisturbingPresence, SkillName::Dodge, SkillName::FanFavourite, SkillName::RightStuff, SkillName::Stunty]],
        ['Bombardier',     1, [6, 2, 3, 7], [SkillName::Bombardier, SkillName::Dodge, SkillName::SecretWeapon, SkillName::Stunty, SkillName::HailMaryPass]],
        ['Looney',         1, [6, 2, 3, 7], [SkillName::Chainsaw, SkillName::SecretWeapon, SkillName::Stunty]],
        ['Fanatic',        1, [3, 7, 3, 7], [SkillName::BallAndChain, SkillName::NoHands, SkillName::SecretWeapon, SkillName::Stunty]],
        ['Pogoer',         1, [7, 2, 3, 7], [SkillName::Dodge, SkillName::Leap, SkillName::VeryLongLegs, SkillName::Stunty, SkillName::SureFeet, SkillName::SideStep]],
        // P310 (24.11.2026): + Piling On (Strength, normal 20) ⇒ TV 1480; parita C++ getGoblinRoster1500
        ['Troll',          1, [4, 5, 1, 9], [SkillName::Loner, SkillName::AlwaysHungry, SkillName::MightyBlow, SkillName::ReallyStupid, SkillName::Regeneration, SkillName::ThrowTeamMate, SkillName::Block, SkillName::PilingOn]],
        ['Troll',          1, [4, 5, 1, 9], [SkillName::Loner, SkillName::AlwaysHungry, SkillName::MightyBlow, SkillName::ReallyStupid, SkillName::Regeneration, SkillName::ThrowTeamMate, SkillName::Block, SkillName::Guard]],
        ['Scrappa Sorehead', 1, [7, 2, 3, 7], [SkillName::Loner, SkillName::DirtyPlayer, SkillName::Dodge, SkillName::Leap, SkillName::RightStuff, SkillName::Sprint, SkillName::Stunty, SkillName::SureFeet, SkillName::VeryLongLegs]],
        ['Ripper Bolgrot', 1, [4, 6, 1, 9], [SkillName::Loner, SkillName::Grab, SkillName::MightyBlow, SkillName::Regeneration, SkillName::ThrowTeamMate]],
    ],
    // P397 (22.12.2026): táž jedenáctka jako C++ getChaosRoster1500 (uživatel 2.12.2026; „má být všude stejné“ 22.12.) —
    // do PHP se tehdy nedostala a test parity chaos nehlídal.
    'Chaos' => [
        ['Minotaur',      1, [5, 5, 2, 8], [SkillName::Loner, SkillName::Horns, SkillName::Frenzy, SkillName::WildAnimal, SkillName::MightyBlow, SkillName::ThickSkull, SkillName::Block]],
        ['Chaos Warrior', 1, [5, 4, 3, 9], [SkillName::Block, SkillName::Guard, SkillName::MightyBlow]],
        ['Chaos Warrior', 1, [5, 4, 3, 9], [SkillName::Block, SkillName::Guard, SkillName::Claw]],
        ['Chaos Warrior', 1, [5, 4, 3, 9], [SkillName::Block, SkillName::Claw, SkillName::JumpUp]],
        ['Chaos Warrior', 1, [5, 4, 3, 9], [SkillName::Tentacles, SkillName::BreakTackle]],
        ['Beastman',      1, [6, 3, 3, 8], [SkillName::Horns, SkillName::SureHands, SkillName::TwoHeads, SkillName::SureFeet]],   // P400
        ['Beastman',      1, [6, 3, 3, 8], [SkillName::Horns, SkillName::Leap]],
        ['Beastman',      2, [6, 3, 3, 8], [SkillName::Horns, SkillName::Wrestle]],
        ['Beastman',      1, [6, 3, 3, 8], [SkillName::Horns]],
        ['Beastman',      1, [6, 3, 3, 8], [SkillName::Horns, SkillName::Kick]],   // P407e (23.12.2026): Kick z P407b (uživatel „2 ano“), parita s C++ roster.cpp
    ],
    // P421i (kouč 27.12.2026: „U2 – mutace“, „soupisky stejně jako vše do obou enginů“): táž jedenáctka jako C++
    //   getUnderworldRoster1500 (ř. 9137-9146; goblini 0-12 podle Teams of Legend, kouč ověřil v tištěných pravidlech — text
    //   ř. 9137 má 0-16). C++ má navíc lavičku 2× Underworld Goblin +Foul Appearance+Side Step (PHP lavičku nemá — P402).
    'Underworld' => [
        ['Warpstone Troll',   1, [4, 5, 1, 9], [SkillName::Loner, SkillName::AlwaysHungry, SkillName::MightyBlow, SkillName::ReallyStupid, SkillName::Regeneration, SkillName::ThrowTeamMate, SkillName::Block, SkillName::Guard, SkillName::Claw]],
        ['Skaven Blitzer',    1, [7, 3, 3, 8], [SkillName::Animosity, SkillName::Block, SkillName::Guard, SkillName::MightyBlow, SkillName::Horns]],
        ['Skaven Blitzer',    1, [7, 3, 3, 8], [SkillName::Animosity, SkillName::Block, SkillName::Tackle, SkillName::StripBall, SkillName::Dodge]],
        ['Skaven Thrower',    1, [7, 3, 3, 7], [SkillName::Animosity, SkillName::Pass, SkillName::SureHands, SkillName::Block, SkillName::Pro, SkillName::Accurate]],
        ['Skaven Thrower',    1, [7, 3, 3, 7], [SkillName::Animosity, SkillName::Pass, SkillName::SureHands, SkillName::Block, SkillName::SureFeet, SkillName::Accurate]],
        ['Skaven Lineman',    1, [7, 3, 3, 7], [SkillName::Animosity, SkillName::Block, SkillName::Kick]],
        ['Skaven Lineman',    1, [7, 3, 3, 7], [SkillName::Animosity, SkillName::Block, SkillName::Wrestle]],
        ['Underworld Goblin', 1, [6, 2, 3, 7], [SkillName::Dodge, SkillName::RightStuff, SkillName::Stunty, SkillName::Catch, SkillName::SureFeet, SkillName::TwoHeads]],
        ['Underworld Goblin', 1, [6, 2, 3, 7], [SkillName::Dodge, SkillName::RightStuff, SkillName::Stunty, SkillName::Catch, SkillName::SideStep]],
        ['Underworld Goblin', 2, [6, 2, 3, 7], [SkillName::Dodge, SkillName::RightStuff, SkillName::Stunty, SkillName::FoulAppearance, SkillName::SideStep]],
    ],
    // P421i (kouč 27.12.2026: „C4 Minotaur a Ogre, 20 guard“): táž jedenáctka jako C++ getChaosPactRoster1500 (ř. 9175-9189).
    //   C++ má navíc lavičku 2× Marauder +Block (PHP lavičku nemá — P402).
    'Chaos Pact' => [
        ['Minotaur',          1, [5, 5, 2, 8], [SkillName::Loner, SkillName::Frenzy, SkillName::Horns, SkillName::MightyBlow, SkillName::ThickSkull, SkillName::WildAnimal, SkillName::Block]],
        ['Ogre',              1, [5, 5, 2, 9], [SkillName::Loner, SkillName::BoneHead, SkillName::MightyBlow, SkillName::ThickSkull, SkillName::ThrowTeamMate, SkillName::Block]],
        ['Dark Elf Renegade', 1, [6, 3, 4, 8], [SkillName::Animosity, SkillName::Pass, SkillName::SureHands, SkillName::SureFeet, SkillName::Block, SkillName::Dodge]],
        ['Skaven Renegade',   1, [7, 3, 3, 7], [SkillName::Animosity, SkillName::Block, SkillName::Tackle]],
        ['Orc Renegade',      1, [5, 3, 3, 9], [SkillName::Animosity, SkillName::Block, SkillName::Guard, SkillName::MightyBlow]],
        ['Goblin Renegade',   1, [6, 2, 3, 7], [SkillName::Animosity, SkillName::Dodge, SkillName::RightStuff, SkillName::Stunty, SkillName::SideStep, SkillName::SureFeet]],
        ['Marauder',          1, [6, 3, 3, 8], [SkillName::Block, SkillName::Guard, SkillName::Tackle]],
        ['Marauder',          1, [6, 3, 3, 8], [SkillName::Block, SkillName::MightyBlow]],
        ['Marauder',          1, [6, 3, 3, 8], [SkillName::Block, SkillName::Kick, SkillName::Guard]],
        ['Marauder',          1, [6, 3, 3, 8], [SkillName::Block, SkillName::Catch]],
        ['Marauder',          1, [6, 3, 3, 8], [SkillName::Block]],
    ],
];

/**
 * P421 (23.12.2026): zkušební varianta (Orc B — pro P418, Human B a Halfling B — kontrola kuchaře) má pozice, ceny a ceník přehozů své základní rasy.
 */
function tv1500BaseRace(string $race): string
{
    return match ($race) {
        'Orc B' => 'Orc',
        'Human B' => 'Human',
        'Halfling B' => 'Halfling',
        default => $race,
    };
}

/**
 * P287 (10.11.2026): týmové přehozy a úplatky na úrovni TV1500 — tatáž čísla jako C++ TeamRoster `rerolls`/`bribes`.
 * Goblini 3 přehozy (P400b, 22.12.2026; dřív 2) + 1 úplatek (uživatel 10.11.: „do týmu goblinů přidej do TV i nákup úplatků“);
 * ostatní 3 a 0.
 *
 * @return array{rerolls: int, bribes: int}
 */
function getTv1500TeamExtras(string $race): array
{
    // P400b (uživatel 22.12.2026): goblini 3. přehoz (vyrovnání TV); úplatek zůstává
    return match ($race) {
        'Goblin' => ['rerolls' => 3, 'bribes' => 1],
        'Human B' => ['rerolls' => 0, 'bribes' => 0],   // P421c: lidé B bez přehozů
        'Halfling B' => ['rerolls' => 4, 'bribes' => 0],   // P421b: hobiti 4 přehozy
        default => ['rerolls' => 3, 'bribes' => 0],
    };
}

/**
 * P423 (uživatel 27.12.2026: „ano kuchaře doplň“): Halfling Master Chef (ř. 2883-2891) mají jen Human B a Halfling B —
 * parita C++ `TeamRoster.masterChef` (getHumanRosterB1500, getHalflingRosterB1500).
 */
function getTv1500MasterChef(string $race): bool
{
    return in_array($race, ['Human B', 'Halfling B'], true);
}

/**
 * Jedenáctka úrovně TV1500.
 *
 * @return array<int, \App\DTO\MatchPlayerDTO>
 */
function getTv1500RaceRoster(TeamSide $side, string $race): array
{
    if (isset(TV1500_ROSTERS[$race]) === false) {
        throw new \InvalidArgumentException("TV1500 soupiska není pro rasu: {$race}. Je pro: " . implode(', ', array_keys(TV1500_ROSTERS)));
    }

    return buildRosterFromEntries($side, TV1500_ROSTERS[$race], tv1500BaseRace($race));
}
