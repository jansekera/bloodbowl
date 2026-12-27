#include "bb/roster.h"
#include <algorithm>
#include <cctype>

namespace bb {

namespace {

SkillSet makeSkills(std::initializer_list<SkillName> list) {
    SkillSet ss;
    for (auto s : list) ss.add(s);
    return ss;
}

std::string toLower(const std::string& s) {
    std::string out = s;
    std::transform(out.begin(), out.end(), out.begin(),
                   [](unsigned char c){ return std::tolower(c); });
    return out;
}

} // anonymous namespace

// Human: Lineman 0-16, Catcher 0-4, Thrower 0-2, Blitzer 0-4, Ogre 0-1
const TeamRoster& getHumanRoster() {
    static const TeamRoster roster = {
        "Human",
        {
            {{6, 3, 3, 8}, {}, 16, 50},
            {{8, 2, 3, 7}, makeSkills({SkillName::Catch, SkillName::Dodge}), 4, 60},
            {{6, 3, 3, 8}, makeSkills({SkillName::SureHands, SkillName::Pass}), 2, 70},
            {{7, 3, 3, 8}, makeSkills({SkillName::Block}), 4, 90},
            {{5, 5, 2, 9}, makeSkills({SkillName::Loner, SkillName::BoneHead,
                SkillName::MightyBlow, SkillName::ThickSkull, SkillName::ThrowTeamMate}), 1, 140},
        },
        5, 50, true
    };
    return roster;
}

// Orc: Lineman 0-16, Goblin 0-4, Thrower 0-2, Black Orc 0-4, Blitzer 0-4, Troll 0-1
const TeamRoster& getOrcRoster() {
    static const TeamRoster roster = {
        "Orc",
        {
            {{5, 3, 3, 9}, {}, 16, 50},
            {{6, 2, 3, 7}, makeSkills({SkillName::Dodge, SkillName::RightStuff, SkillName::Stunty}), 4, 40},
            {{5, 3, 3, 8}, makeSkills({SkillName::SureHands, SkillName::Pass}), 2, 70},
            {{4, 4, 2, 9}, {}, 4, 80},
            {{6, 3, 3, 9}, makeSkills({SkillName::Block}), 4, 80},
            {{4, 5, 1, 9}, makeSkills({SkillName::Loner, SkillName::AlwaysHungry,
                SkillName::MightyBlow, SkillName::ReallyStupid, SkillName::Regeneration,
                SkillName::ThrowTeamMate}), 1, 110},
        },
        6, 60, true
    };
    return roster;
}

// Skaven: Lineman 0-16, Thrower 0-2, Gutter Runner 0-4, Blitzer 0-2, Rat Ogre 0-1
const TeamRoster& getSkavenRoster() {
    static const TeamRoster roster = {
        "Skaven",
        {
            {{7, 3, 3, 7}, {}, 16, 50},
            {{7, 3, 3, 7}, makeSkills({SkillName::SureHands, SkillName::Pass}), 2, 70},
            {{9, 2, 4, 7}, makeSkills({SkillName::Dodge, SkillName::WeepingDagger}), 4, 80},  // P321: + Weeping Dagger (ř. 9039; mimo ligu bez účinku)
            {{7, 3, 3, 8}, makeSkills({SkillName::Block}), 2, 90},
            {{6, 5, 2, 8}, makeSkills({SkillName::Loner, SkillName::Frenzy,
                SkillName::MightyBlow, SkillName::WildAnimal, SkillName::PrehensileTail}), 1, 150},
        },
        5, 60, true
    };
    return roster;
}

// Dwarf: Blocker 0-16, Runner 0-2, Blitzer 0-2, Troll Slayer 0-2, Deathroller 0-1
const TeamRoster& getDwarfRoster() {
    static const TeamRoster roster = {
        "Dwarf",
        {
            {{4, 3, 2, 9}, makeSkills({SkillName::Block, SkillName::Tackle, SkillName::ThickSkull}), 16, 70},
            {{6, 3, 3, 8}, makeSkills({SkillName::SureHands, SkillName::ThickSkull}), 2, 80},
            {{5, 3, 3, 9}, makeSkills({SkillName::Block, SkillName::ThickSkull}), 2, 80},
            {{5, 3, 2, 8}, makeSkills({SkillName::Block, SkillName::Frenzy,
                SkillName::ThickSkull, SkillName::Dauntless}), 2, 90},
            {{4, 7, 1, 10}, makeSkills({SkillName::Loner, SkillName::BreakTackle,
                SkillName::DirtyPlayer, SkillName::Juggernaut, SkillName::MightyBlow,
                SkillName::NoHands, SkillName::SecretWeapon, SkillName::StandFirm}), 1, 160},
        },
        5, 50, true  // P321: přehoz 50k (rules_bb2016.txt ř. 8778)
    };
    return roster;
}

// Wood Elf: Lineman 0-16, Catcher 0-4, Thrower 0-2, Wardancer 0-2, Treeman 0-1
const TeamRoster& getWoodElfRoster() {
    static const TeamRoster roster = {
        "Wood Elf",
        {
            {{7, 3, 4, 7}, {}, 16, 70},
            {{8, 2, 4, 7}, makeSkills({SkillName::Catch, SkillName::Dodge, SkillName::Sprint}), 4, 90},
            {{7, 3, 4, 7}, makeSkills({SkillName::Pass}), 2, 90},
            {{8, 3, 4, 7}, makeSkills({SkillName::Block, SkillName::Dodge, SkillName::Leap}), 2, 120},
            // P321: + Strong Arm, Throw Team-Mate (ř. 9105-9107)
            {{2, 6, 1, 10}, makeSkills({SkillName::Loner, SkillName::TakeRoot,
                SkillName::StandFirm, SkillName::MightyBlow, SkillName::ThickSkull,
                SkillName::StrongArm, SkillName::ThrowTeamMate}), 1, 120},
        },
        5, 50, true
    };
    return roster;
}

// Chaos: Beastman 0-16, Chaos Warrior 0-4, Minotaur 0-1
const TeamRoster& getChaosRoster() {
    static const TeamRoster roster = {
        "Chaos",
        {
            {{6, 3, 3, 8}, makeSkills({SkillName::Horns}), 16, 60},
            {{5, 4, 3, 9}, {}, 4, 100},
            // P321: + Thick Skull (ř. 8689-8690); přehoz 60k (ř. 8692)
            {{5, 5, 2, 8}, makeSkills({SkillName::Loner, SkillName::Horns,
                SkillName::Frenzy, SkillName::WildAnimal, SkillName::MightyBlow,
                SkillName::ThickSkull}), 1, 150},
        },
        3, 60, true
    };
    return roster;
}

// Undead: Skeleton 0-16, Zombie 0-16, Ghoul 0-4, Wight 0-2, Mummy 0-2
const TeamRoster& getUndeadRoster() {
    static const TeamRoster roster = {
        "Undead",
        {
            {{5, 3, 2, 7}, makeSkills({SkillName::Regeneration, SkillName::ThickSkull}), 16, 40},
            {{4, 3, 2, 8}, makeSkills({SkillName::Regeneration}), 16, 40},
            {{7, 3, 3, 7}, makeSkills({SkillName::Dodge}), 4, 70},
            {{6, 3, 3, 8}, makeSkills({SkillName::Block, SkillName::Regeneration}), 2, 90},
            {{3, 5, 1, 9}, makeSkills({SkillName::MightyBlow, SkillName::Regeneration}), 2, 120},
        },
        5, 70, false
    };
    return roster;
}

// Lizardmen: Skink 0-16, Saurus 0-6, Kroxigor 0-1
const TeamRoster& getLizardmenRoster() {
    static const TeamRoster roster = {
        "Lizardmen",
        {
            {{8, 2, 3, 7}, makeSkills({SkillName::Dodge, SkillName::Stunty}), 16, 60},
            {{6, 4, 1, 9}, {}, 6, 80},
            // Kroxigor ST5 — text ř. 8925 má ST6, vada; Teams of Legend v4 a CRP mají ST5 (uživatel 23.11.)
            {{6, 5, 1, 9}, makeSkills({SkillName::Loner, SkillName::BoneHead,
                SkillName::MightyBlow, SkillName::PrehensileTail, SkillName::ThickSkull}), 1, 140},
        },
        3, 60, true
    };
    return roster;
}

// Dark Elf: Lineman 0-16, Runner 0-2, Assassin 0-2, Blitzer 0-4, Witch Elf 0-2
const TeamRoster& getDarkElfRoster() {
    static const TeamRoster roster = {
        "Dark Elf",
        {
            {{6, 3, 4, 8}, {}, 16, 70},
            {{7, 3, 4, 7}, makeSkills({SkillName::DumpOff}), 2, 80},
            {{6, 3, 4, 7}, makeSkills({SkillName::Stab, SkillName::Shadowing}), 2, 90},
            {{7, 3, 4, 8}, makeSkills({SkillName::Block}), 4, 100},
            {{7, 3, 4, 7}, makeSkills({SkillName::Dodge, SkillName::Frenzy, SkillName::JumpUp}), 2, 110},
        },
        5, 60, true  // P321: přehoz 60k (ř. 8761)
    };
    return roster;
}

// Halfling: Halfling 0-16, Treeman 0-2
const TeamRoster& getHalflingRoster() {
    static const TeamRoster roster = {
        "Halfling",
        {
            {{5, 2, 3, 6}, makeSkills({SkillName::Dodge, SkillName::RightStuff, SkillName::Stunty}), 16, 30},
            // P321: bez Loner, + Strong Arm, + Timmm-ber! (ř. 8862-8864)
            {{2, 6, 1, 10}, makeSkills({SkillName::TakeRoot,
                SkillName::StandFirm, SkillName::MightyBlow, SkillName::ThickSkull,
                SkillName::ThrowTeamMate, SkillName::StrongArm, SkillName::Timmmber}), 1, 120},
            // P310 (uživatel 20.11.: „dát oběma týmům pro vyzkoušení“): druhý Treeman ZKUŠEBNĚ + Piling On (Strength,
            //   normal) — soupiska halflingů jinak podle pravidel; bez Loneru (Troll goblinů TV1500 ho má).
            {{2, 6, 1, 10}, makeSkills({SkillName::TakeRoot,
                SkillName::StandFirm, SkillName::MightyBlow, SkillName::ThickSkull,
                SkillName::ThrowTeamMate, SkillName::StrongArm, SkillName::Timmmber, SkillName::PilingOn}), 1, 140,
                "Treeman +Piling On"},
        },
        3, 60, true
    };
    return roster;
}

// Norse: Lineman 0-16, Thrower 0-2, Runner 0-2, Berserker 0-2, Ulfwerener 0-2, Yhetee 0-1
const TeamRoster& getNorseRoster() {
    static const TeamRoster roster = {
        "Norse",
        {
            {{6, 3, 3, 7}, makeSkills({SkillName::Block}), 16, 50},
            {{6, 3, 3, 7}, makeSkills({SkillName::Block, SkillName::Pass}), 2, 70},
            {{7, 3, 3, 7}, makeSkills({SkillName::Block, SkillName::Dauntless}), 2, 90},
            {{6, 3, 3, 7}, makeSkills({SkillName::Block, SkillName::Frenzy, SkillName::JumpUp}), 2, 90},
            {{6, 4, 2, 8}, makeSkills({SkillName::Frenzy}), 2, 110},
            {{5, 5, 1, 8}, makeSkills({SkillName::Loner, SkillName::WildAnimal,
                SkillName::Frenzy, SkillName::DisturbingPresence, SkillName::Claw}), 1, 140},
        },
        6, 60, true
    };
    return roster;
}

// High Elf: Lineman 0-16, Catcher 0-4, Thrower 0-2, Blitzer 0-4
const TeamRoster& getHighElfRoster() {
    static const TeamRoster roster = {
        "High Elf",
        {
            {{6, 3, 4, 8}, {}, 16, 70},
            {{8, 3, 4, 7}, makeSkills({SkillName::Catch}), 4, 90},
            // P321: Throwers Pass + Safe Throw (ř. 8847), Blitzers 0-2 (ř. 8849)
            {{6, 3, 4, 8}, makeSkills({SkillName::Pass, SkillName::SafeThrow}), 2, 90},
            {{7, 3, 4, 8}, makeSkills({SkillName::Block}), 2, 100},
        },
        4, 50, true
    };
    return roster;
}

// Vampire: Thrall 0-16, Vampire 0-4
const TeamRoster& getVampireRoster() {
    static const TeamRoster roster = {
        "Vampire",
        {
            {{6, 3, 3, 7}, {}, 16, 40},
            {{6, 4, 4, 8}, makeSkills({SkillName::HypnoticGaze, SkillName::Regeneration,
                SkillName::Bloodlust}), 6, 110},  // P321: 0-6 (ř. 9088)
        },
        2, 70, true
    };
    return roster;
}

// Amazon: Linewoman 0-16, Catcher 0-2, Thrower 0-2, Blitzer 0-4
const TeamRoster& getAmazonRoster() {
    static const TeamRoster roster = {
        "Amazon",
        {
            {{6, 3, 3, 7}, makeSkills({SkillName::Dodge}), 16, 50},
            {{6, 3, 3, 7}, makeSkills({SkillName::Dodge, SkillName::Catch}), 2, 70},
            {{6, 3, 3, 7}, makeSkills({SkillName::Dodge, SkillName::Pass}), 2, 70},
            {{6, 3, 3, 7}, makeSkills({SkillName::Dodge, SkillName::Block}), 4, 90},
        },
        4, 60, true  // P321: přehoz 60k (ř. 8727)
    };
    return roster;
}

// Necromantic: Zombie 0-16, Ghoul 0-2, Wight 0-2, Flesh Golem 0-2, Werewolf 0-2
const TeamRoster& getNecromanticRoster() {
    static const TeamRoster roster = {
        "Necromantic",
        {
            {{4, 3, 2, 8}, makeSkills({SkillName::Regeneration}), 16, 40},
            {{7, 3, 3, 7}, makeSkills({SkillName::Dodge}), 2, 70},
            {{6, 3, 3, 8}, makeSkills({SkillName::Block, SkillName::Regeneration}), 2, 90},
            // P321: Thick Skull místo Decay (ř. 8941)
            {{4, 4, 2, 9}, makeSkills({SkillName::StandFirm, SkillName::Regeneration,
                SkillName::ThickSkull}), 2, 110},
            {{8, 3, 3, 8}, makeSkills({SkillName::Claw, SkillName::Frenzy,
                SkillName::Regeneration}), 2, 120},
        },
        5, 70, false
    };
    return roster;
}

// Bretonnian: Lineman 0-16, Blocker 0-4, Blitzer 0-4
const TeamRoster& getBretonianRoster() {
    static const TeamRoster roster = {
        "Bretonnian",
        {
            // P321 (ř. 8700-8703): Linemen AG2 + Fend; Blitzers Dauntless místo Fend; přehoz 70k
            {{6, 3, 2, 7}, makeSkills({SkillName::Fend}), 16, 40},
            {{6, 3, 3, 8}, makeSkills({SkillName::Wrestle}), 4, 70},
            {{7, 3, 3, 8}, makeSkills({SkillName::Block, SkillName::Dauntless, SkillName::Catch}), 4, 110},
        },
        3, 70, true
    };
    return roster;
}

// Khemri: Skeleton 0-16, Thro-Ra 0-2, Blitz-Ra 0-2, Tomb Guardian 0-4
const TeamRoster& getKhemriRoster() {
    static const TeamRoster roster = {
        "Khemri",
        {
            {{5, 3, 2, 7}, makeSkills({SkillName::Regeneration, SkillName::ThickSkull}), 16, 40},
            {{6, 3, 2, 7}, makeSkills({SkillName::Pass, SkillName::Regeneration, SkillName::SureHands}), 2, 70},
            {{6, 3, 2, 8}, makeSkills({SkillName::Block, SkillName::Regeneration}), 2, 90},
            {{4, 5, 1, 9}, makeSkills({SkillName::Decay, SkillName::Regeneration}), 4, 100},  // P321: MA4 (ř. 8913)
        },
        4, 70, false
    };
    return roster;
}

// Goblin: Goblin 0-16, Bombardier 0-1, Looney 0-1, Fanatic 0-1, Pogoer 0-1, Troll 0-2
const TeamRoster& getGoblinRoster() {
    static const TeamRoster roster = {
        "Goblin",
        {
            {{6, 2, 3, 7}, makeSkills({SkillName::Dodge, SkillName::RightStuff, SkillName::Stunty}), 16, 40},
            {{6, 2, 3, 7}, makeSkills({SkillName::Bombardier, SkillName::Dodge, SkillName::SecretWeapon,
                SkillName::Stunty}), 1, 40},
            {{6, 2, 3, 7}, makeSkills({SkillName::Chainsaw, SkillName::SecretWeapon, SkillName::Stunty}), 1, 40},
            {{3, 7, 3, 7}, makeSkills({SkillName::BallAndChain, SkillName::NoHands,
                SkillName::SecretWeapon, SkillName::Stunty}), 1, 70},
            {{7, 2, 3, 7}, makeSkills({SkillName::Dodge, SkillName::Leap,
                SkillName::VeryLongLegs, SkillName::Stunty}), 1, 70},
            {{4, 5, 1, 9}, makeSkills({SkillName::Loner, SkillName::AlwaysHungry,
                SkillName::MightyBlow, SkillName::ReallyStupid, SkillName::Regeneration,
                SkillName::ThrowTeamMate}), 2, 110},
            // P321 (ř. 8826-8830): Doom Diver a 'Ooligan — dřív chyběly, engine neznal Swoop a Fan Favourite
            {{6, 2, 3, 7}, makeSkills({SkillName::RightStuff, SkillName::Stunty, SkillName::Swoop}), 1, 60, "Doom Diver"},
            {{6, 2, 3, 7}, makeSkills({SkillName::DisturbingPresence, SkillName::Dodge, SkillName::FanFavourite,
                SkillName::RightStuff, SkillName::Stunty}), 1, 70, "'Ooligan"},
        },
        8, 60, true
    };
    return roster;
}

// Chaos Dwarf: Hobgoblin 0-16, Blocker 0-6, Bull Centaur 0-2, Minotaur 0-1
const TeamRoster& getChaosDwarfRoster() {
    static const TeamRoster roster = {
        "Chaos Dwarf",
        {
            {{6, 3, 3, 7}, {}, 16, 40},
            {{4, 3, 2, 9}, makeSkills({SkillName::Block, SkillName::Tackle, SkillName::ThickSkull}), 6, 70},
            {{6, 4, 2, 9}, makeSkills({SkillName::Sprint, SkillName::SureFeet, SkillName::ThickSkull}), 2, 130},
            // P321: + Thick Skull (ř. 8742-8743)
            {{5, 5, 2, 8}, makeSkills({SkillName::Loner, SkillName::Horns,
                SkillName::Frenzy, SkillName::WildAnimal, SkillName::MightyBlow,
                SkillName::ThickSkull}), 1, 150},
        },
        4, 70, true
    };
    return roster;
}

// Ogre: Snotling 0-16, Ogre 0-6
const TeamRoster& getOgreRoster() {
    static const TeamRoster roster = {
        "Ogre",
        {
            // P321 (ř. 8991-8995): Snotlings + Side Step; Ogres bez Loner
            {{5, 1, 3, 5}, makeSkills({SkillName::Dodge, SkillName::RightStuff,
                SkillName::Stunty, SkillName::Titchy, SkillName::SideStep}), 16, 20},
            {{5, 5, 2, 9}, makeSkills({SkillName::BoneHead,
                SkillName::MightyBlow, SkillName::ThickSkull, SkillName::ThrowTeamMate}), 6, 140},
        },
        2, 70, true
    };
    return roster;
}

// Nurgle: Rotter 0-16, Pestigor 0-4, Nurgle Warrior 0-4, Beast of Nurgle 0-1
const TeamRoster& getNurgleRoster() {
    static const TeamRoster roster = {
        "Nurgle",
        {
            {{5, 3, 3, 8}, makeSkills({SkillName::Decay, SkillName::NurglesRot}), 16, 40},
            {{6, 3, 3, 8}, makeSkills({SkillName::Horns, SkillName::Regeneration,
                SkillName::NurglesRot}), 4, 80},
            // P321: Nurgle Warriors + Nurgle's Rot (ř. 8972-8973); Beast + Really Stupid (ř. 8975-8977)
            // Mighty Blow u Beast: text ř. 8975 ho vynechává, CRP v2 (evidence/p321_20261123/zdroj/crp, ř. 3248-3252) ho má ⇒ podle CRP (uživatel 23.11.)
            {{4, 4, 2, 9}, makeSkills({SkillName::FoulAppearance, SkillName::Regeneration,
                SkillName::DisturbingPresence, SkillName::NurglesRot}), 4, 110},
            {{4, 5, 1, 9}, makeSkills({SkillName::Loner, SkillName::FoulAppearance,
                SkillName::MightyBlow, SkillName::NurglesRot, SkillName::Regeneration,
                SkillName::Tentacles, SkillName::DisturbingPresence, SkillName::ReallyStupid}), 1, 140},
        },
        4, 70, false
    };
    return roster;
}

// Pro Elf: Lineman 0-16, Catcher 0-4, Thrower 0-2, Blitzer 0-2
const TeamRoster& getProElfRoster() {
    static const TeamRoster roster = {
        "Pro Elf",
        {
            {{6, 3, 4, 7}, {}, 16, 60},
            {{8, 3, 4, 7}, makeSkills({SkillName::NervesOfSteel, SkillName::Catch}), 4, 100},
            {{6, 3, 4, 7}, makeSkills({SkillName::Pass}), 2, 70},
            {{7, 3, 4, 8}, makeSkills({SkillName::Block, SkillName::SideStep}), 2, 110},
        },
        4, 50, true
    };
    return roster;
}

// Slann: Lineman 0-16, Catcher 0-4, Blitzer 0-4, Kroxigor 0-1
const TeamRoster& getSlannRoster() {
    static const TeamRoster roster = {
        "Slann",
        {
            {{6, 3, 3, 8}, makeSkills({SkillName::Leap, SkillName::VeryLongLegs}), 16, 60},
            // P321 (ř. 9159-9161): Catchers ST2; Blitzers + Diving Tackle
            {{7, 2, 4, 7}, makeSkills({SkillName::Leap, SkillName::VeryLongLegs,
                SkillName::DivingCatch}), 4, 80},
            {{7, 3, 3, 8}, makeSkills({SkillName::Leap, SkillName::VeryLongLegs,
                SkillName::JumpUp, SkillName::DivingTackle}), 4, 110},
            {{6, 5, 1, 9}, makeSkills({SkillName::Loner, SkillName::BoneHead,
                SkillName::MightyBlow, SkillName::PrehensileTail, SkillName::ThickSkull}), 1, 140},
        },
        4, 50, true
    };
    return roster;
}

// Underworld: UW Goblin 0-12, Skaven Lineman 0-12, Skaven Thrower 0-2, Skaven Blitzer 0-2, Troll 0-1, Warpstone Troll 0-1
const TeamRoster& getUnderworldRoster() {
    static const TeamRoster roster = {
        "Underworld",
        {
            // P321 (ř. 9137-9145): Goblins bez Animosity; Skaven Linemen 0-2; jediný Warpstone Troll.
            // Goblins 0-12 podle Teams of Legend v4 (text ř. 9137 má 0-16; uživatel 23.11. „goblinů max 12“)
            // Animosity (ř. 7796-7811): rasa pozice (ř. 9137-9146) — skaveni nesnášejí gobliny a trolla
            {{6, 2, 3, 7}, makeSkills({SkillName::Dodge,
                SkillName::RightStuff, SkillName::Stunty}), 12, 40, "", false, Race::GOBLIN},
            {{7, 3, 3, 7}, makeSkills({SkillName::Animosity}), 2, 50, "", false, Race::SKAVEN},
            {{7, 3, 3, 7}, makeSkills({SkillName::Animosity, SkillName::Pass,
                SkillName::SureHands}), 2, 70, "", false, Race::SKAVEN},
            {{7, 3, 3, 8}, makeSkills({SkillName::Animosity, SkillName::Block}), 2, 90, "", false, Race::SKAVEN},
            {{4, 5, 1, 9}, makeSkills({SkillName::Loner, SkillName::AlwaysHungry,
                SkillName::MightyBlow, SkillName::ReallyStupid, SkillName::Regeneration,
                SkillName::ThrowTeamMate}), 1, 110, "", false, Race::TROLL},
        },
        5, 70, true
    };
    return roster;
}

// Khorne: Pit Fighter 0-16, Bloodletter 0-4, Khorne Herald 0-2, Bloodthirster 0-1
const TeamRoster& getKhorneRoster() {
    static const TeamRoster roster = {
        "Khorne",
        {
            {{6, 3, 3, 8}, makeSkills({SkillName::Frenzy}), 16, 60},
            // P321: Bloodletters AV7 (ř. 8953)
            {{6, 3, 3, 7}, makeSkills({SkillName::Horns, SkillName::Regeneration,
                SkillName::Juggernaut}), 4, 80},
            {{6, 3, 3, 8}, makeSkills({SkillName::Frenzy, SkillName::Juggernaut,
                SkillName::Horns}), 2, 90},
            // P321: Bloodthirster podle ř. 8955-8956 — + Juggernaut, bez Mighty Blow a Thick Skull
            // text ř. 8955 uvádí 0-4 — vada; 0-1 (uživatel 23.11.: Big Guy je jeden; NAF 2021, evidence/p321_20261123/zdroj/naf)
            {{6, 5, 1, 9}, makeSkills({SkillName::Loner, SkillName::Frenzy,
                SkillName::Horns, SkillName::Juggernaut,
                SkillName::WildAnimal, SkillName::Regeneration, SkillName::Claw}), 1, 180},
        },
        4, 70, true
    };
    return roster;
}

// Chaos Pact: Marauder 0-12, DE Renegade 0-1, Goblin Renegade 0-1, Skaven Renegade 0-1, Troll 0-1, Ogre 0-1, Minotaur 0-1
const TeamRoster& getChaosPactRoster() {
    static const TeamRoster roster = {
        "Chaos Pact",
        {
            // Animosity (ř. 7796-7811): rasa pozice (ř. 9175-9189) — Human / Dark Elf / Goblin / Skaven / Troll / Ogre /
            //   Minotaur / Orc Renegade
            {{6, 3, 3, 8}, {}, 12, 50, "", false, Race::HUMAN},
            {{6, 3, 4, 8}, makeSkills({SkillName::Animosity}), 1, 70, "", false, Race::DARK_ELF},
            // P321 (ř. 9175-9188): Goblin Renegade + Dodge; Orc Renegade doplněn;
            // Troll, Ogre a Minotaur bez Animosity; Minotaur + Thick Skull
            {{6, 2, 3, 7}, makeSkills({SkillName::Animosity, SkillName::Stunty,
                SkillName::RightStuff, SkillName::Dodge}), 1, 40, "", false, Race::GOBLIN},
            {{7, 3, 3, 7}, makeSkills({SkillName::Animosity}), 1, 50, "", false, Race::SKAVEN},
            {{4, 5, 1, 9}, makeSkills({SkillName::Loner,
                SkillName::AlwaysHungry, SkillName::MightyBlow, SkillName::ReallyStupid,
                SkillName::Regeneration, SkillName::ThrowTeamMate}), 1, 110, "", false, Race::TROLL},
            {{5, 5, 2, 9}, makeSkills({SkillName::Loner,
                SkillName::BoneHead, SkillName::MightyBlow, SkillName::ThickSkull,
                SkillName::ThrowTeamMate}), 1, 140, "", false, Race::OGRE},
            {{5, 5, 2, 8}, makeSkills({SkillName::Loner,
                SkillName::Horns, SkillName::Frenzy, SkillName::WildAnimal,
                SkillName::MightyBlow, SkillName::ThickSkull}), 1, 150, "", false, Race::MINOTAUR},
            {{5, 3, 3, 9}, makeSkills({SkillName::Animosity}), 1, 50, "", false, Race::ORC},
        },
        8, 70, true
    };
    return roster;
}

RosterSpeed classifyRosterSpeed(const TeamRoster& roster) {
    // Build 11-player team same as buildTeam: specialists from back, linemen fill rest
    int maSum = 0;
    int specSlot = 10;

    for (int t = 1; t < roster.positionalCount && specSlot >= 0; ++t) {
        int qty = std::min((int)roster.positionals[t].quantity, specSlot + 1);
        for (int q = 0; q < qty && specSlot >= 0; ++q) {
            maSum += roster.positionals[t].stats.movement;
            specSlot--;
        }
    }
    // Fill remaining with linemen (index 0)
    for (int i = 0; i <= specSlot; ++i) {
        maSum += roster.positionals[0].stats.movement;
    }

    float avgMA = static_cast<float>(maSum) / 11.0f;
    if (avgMA > 7.0f) return RosterSpeed::FAST;
    if (avgMA <= 5.0f) return RosterSpeed::SLOW;
    return RosterSpeed::MIXED;
}

// === Developed (TV~1200) rosters ===
// Per-player skill variation is expressed by splitting a position into
// separate positional templates (e.g. Blitzer +Guard vs Blitzer ball-hunter).
// buildTeam fields specialists (index 1+) first, then fills with linemen (index 0).

// Orc TV~1280: goblins removed. 4 Blitzers, 4 Black Orcs, 1 Thrower, 2 Linemen.
// Cage doctrine 2026-08-07: holders need Block -- Black Orcs (the ST4 wall /
// slow-cage bodies; MA4 disqualifies them as mobile-cage corners) get Block on
// top of Guard.
const TeamRoster& getOrcRoster1200() {
    static const TeamRoster roster = {
        "Orc (TV1200)",
        {
            {{5, 3, 3, 9}, {}, 11, 50, "Lineman"},  // Lineman (fill)
            {{6, 3, 3, 9}, makeSkills({SkillName::Block, SkillName::Guard}), 2, 100, "Blitzer +Guard"},  // Blitzer +Guard
            {{6, 3, 3, 9}, makeSkills({SkillName::Block, SkillName::MightyBlow}), 1, 100, "Blitzer +Mighty Blow"},  // Blitzer +Mighty Blow
            {{6, 3, 3, 9}, makeSkills({SkillName::Block, SkillName::StripBall, SkillName::Tackle}), 1, 120, "Blitzer ball-hunter"},  // Blitzer ball-hunter
            {{4, 4, 2, 9}, makeSkills({SkillName::Guard, SkillName::Block}), 4, 120, "Black Orc +Guard+Block"},  // Black Orc holder
            {{5, 3, 3, 8}, makeSkills({SkillName::SureHands, SkillName::Pass, SkillName::Block}), 1, 90, "Thrower +Block"},  // Thrower +Block
            // 2026-08-27 (uživatel): DVA linemani s `Wrestle` KAŽDÉMU týmu, symetricky.
            // Do dneška ho měl JEN skaven (2/11), takže rameno B2 (cena bloku proti
            // Wrestle) šlo měřit jen na matchupu dw-sk -- jinde by delta vyšla NULA
            // Z DEFINICE. ⭐ Vazbu na starší korpusy to rozbíjí, ale ta je dnes
            // rozbitá tak jako tak (T5.34, T5.35a, merge M1/N10) ⇒ nejlevnější
            // možný okamžik: základna se láme JEDNOU, ne dvakrát.
            // ⛔ POŘADÍ JE VÝZNAMOVÉ: sestava se plní shora do 11, takže tenhle
            // řádek musí být POSLEDNÍ -- jinak vytlačí specialistu, ne výplňového
            // linemana. Prvně vložený uprostřed vyhodil lidem OGRA a test to chytil.
            {{5, 3, 3, 9}, makeSkills({SkillName::Wrestle}), 2, 70, "Lineman +Wrestle"},  // Lineman +Wrestle
        },
        7, 60, true
    };
    return roster;
}

// 08.09.2026: P9c test variant (Tackle-vs-agility decorrelation) -- copy of
// getOrcRoster1200() with Mighty Blow added to the 11 fill Linemen, so the
// PUSHING side can carry extra hitting power without touching Tackle.
// Selected only via getDevelopedRoster("orc-mb", ...), NOT the shared
// TV1200 name -- getOrcRoster1200() itself stays untouched.
const TeamRoster& getOrcRoster1200MightyBlow() {
    static const TeamRoster roster = {
        "Orc (TV1200, +Mighty Blow)",
        {
            {{5, 3, 3, 9}, makeSkills({SkillName::MightyBlow}), 11, 80, "Lineman +Mighty Blow"},  // Lineman (fill)
            {{6, 3, 3, 9}, makeSkills({SkillName::Block, SkillName::Guard}), 2, 100, "Blitzer +Guard"},  // Blitzer +Guard
            {{6, 3, 3, 9}, makeSkills({SkillName::Block, SkillName::MightyBlow}), 1, 100, "Blitzer +Mighty Blow"},  // Blitzer +Mighty Blow
            {{6, 3, 3, 9}, makeSkills({SkillName::Block, SkillName::StripBall, SkillName::Tackle}), 1, 120, "Blitzer ball-hunter"},  // Blitzer ball-hunter
            {{4, 4, 2, 9}, makeSkills({SkillName::Guard, SkillName::Block}), 4, 120, "Black Orc +Guard+Block"},  // Black Orc holder
            {{5, 3, 3, 8}, makeSkills({SkillName::SureHands, SkillName::Pass, SkillName::Block}), 1, 90, "Thrower +Block"},  // Thrower +Block
            {{5, 3, 3, 9}, makeSkills({SkillName::Wrestle}), 2, 70, "Lineman +Wrestle"},  // Lineman +Wrestle
        },
        7, 60, true
    };
    return roster;
}

// Human TV~1200: 4 Blitzers, 1 Thrower, 2 Catchers, 1 Ogre, 3 Linemen.
const TeamRoster& getHumanRoster1200() {
    static const TeamRoster roster = {
        "Human (TV1200)",
        {
            {{6, 3, 3, 8}, {}, 11, 50, "Lineman"},  // Lineman (fill)
            {{7, 3, 3, 8}, makeSkills({SkillName::Block, SkillName::Guard}), 2, 110, "Blitzer +Guard"},  // Blitzer +Guard
            {{7, 3, 3, 8}, makeSkills({SkillName::Block, SkillName::MightyBlow}), 1, 110, "Blitzer +Mighty Blow"},  // Blitzer +Mighty Blow
            {{7, 3, 3, 8}, makeSkills({SkillName::Block, SkillName::StripBall, SkillName::Tackle}), 1, 130, "Blitzer ball-hunter"},  // Blitzer ball-hunter
            {{6, 3, 3, 8}, makeSkills({SkillName::SureHands, SkillName::Pass, SkillName::Block}), 1, 90, "Thrower +Block"},  // Thrower +Block
            {{8, 2, 3, 7}, makeSkills({SkillName::Catch, SkillName::Dodge, SkillName::Block}), 2, 80, "Catcher +Block"},  // Catcher +Block
            {{5, 5, 2, 9}, makeSkills({SkillName::Loner, SkillName::BoneHead, SkillName::MightyBlow,
                SkillName::ThickSkull, SkillName::ThrowTeamMate, SkillName::Block}), 1, 170, "Ogre +Block"},  // Ogre +Block
            // 2026-08-27 (uživatel): DVA linemani s `Wrestle` KAŽDÉMU týmu, symetricky.
            // Do dneška ho měl JEN skaven (2/11), takže rameno B2 (cena bloku proti
            // Wrestle) šlo měřit jen na matchupu dw-sk -- jinde by delta vyšla NULA
            // Z DEFINICE. ⭐ Vazbu na starší korpusy to rozbíjí, ale ta je dnes
            // rozbitá tak jako tak (T5.34, T5.35a, merge M1/N10) ⇒ nejlevnější
            // možný okamžik: základna se láme JEDNOU, ne dvakrát.
            // ⛔ POŘADÍ JE VÝZNAMOVÉ: sestava se plní shora do 11, takže tenhle
            // řádek musí být POSLEDNÍ -- jinak vytlačí specialistu, ne výplňového
            // linemana. Prvně vložený uprostřed vyhodil lidem OGRA a test to chytil.
            {{6, 3, 3, 8}, makeSkills({SkillName::Wrestle}), 2, 70, "Lineman +Wrestle"},  // Lineman +Wrestle
        },
        8, 50, true
    };
    return roster;
}

// Dwarf TV~1240 (cage-corner doctrine 2026-08-07): the four cage corners are
// Slayers+Blitzers with Guard AND Tackle (assist survives being marked; blocks
// knock down Dodge markers), carrier = Runner. Compensated by trimming Guard
// to 2 Longbeards and dropping the Strip Ball ball-hunter; user accepted the
// mild TV overshoot. 6 Longbeards, 2 Blitzers, 2 Troll Slayers, 2 Runners
// (no Deathroller).
const TeamRoster& getDwarfRoster1200() {
    static const TeamRoster roster = {
        "Dwarf (TV1200)",
        {
            {{4, 3, 2, 9}, makeSkills({SkillName::Block, SkillName::Tackle, SkillName::ThickSkull}), 11, 70, "Longbeard"},  // Longbeard (fill)
            {{4, 3, 2, 9}, makeSkills({SkillName::Block, SkillName::Tackle, SkillName::ThickSkull, SkillName::Guard}), 2, 90, "Longbeard +Guard"},  // Longbeard +Guard
            {{5, 3, 3, 9}, makeSkills({SkillName::Block, SkillName::ThickSkull, SkillName::Guard, SkillName::Tackle}), 2, 120, "Blitzer +Guard+Tackle"},  // cage corner
            {{5, 3, 2, 8}, makeSkills({SkillName::Block, SkillName::Frenzy, SkillName::ThickSkull,
                SkillName::Dauntless, SkillName::Guard, SkillName::Tackle}), 2, 130, "Troll Slayer +Guard+Tackle"},  // cage corner
            {{6, 3, 3, 8}, makeSkills({SkillName::SureHands, SkillName::ThickSkull, SkillName::Block}), 2, 100, "Runner +Block"},  // Runner +Block
            // 2026-08-27 (uživatel): DVA linemani s `Wrestle` KAŽDÉMU týmu, symetricky.
            // Do dneška ho měl JEN skaven (2/11), takže rameno B2 (cena bloku proti
            // Wrestle) šlo měřit jen na matchupu dw-sk -- jinde by delta vyšla NULA
            // Z DEFINICE. ⭐ Vazbu na starší korpusy to rozbíjí, ale ta je dnes
            // rozbitá tak jako tak (T5.34, T5.35a, merge M1/N10) ⇒ nejlevnější
            // možný okamžik: základna se láme JEDNOU, ne dvakrát.
            // ⭐ Longbeard MÁ Block, takže tady vzniká nositel Block+Wrestle -- ZÁMĚRNĚ.
            // Rozhodovací pravidlo pro tu kombinaci engine dostal už 24.08.
            // (block_handler.cpp, case BOTH_DOWN) a komentář u něj říká, že se
            // dělalo PRÁVĚ kvůli úvaze dát Wrestle Longbeardovi. Volba, ne mechanika.
            {{4, 3, 2, 9}, makeSkills({SkillName::Block, SkillName::Tackle, SkillName::ThickSkull,
                SkillName::Wrestle}), 2, 90, "Longbeard +Wrestle"},  // Longbeard +Wrestle
        },
        6, 50, true  // P321 bod 4: přehoz 50k jako základ (ř. 8778)
    };
    return roster;
}

// ⭐⭐ NULOVÁ KONTROLA PRO RAMENO B2 (29.08.2026, návrh uživatele).
// `setWrestlePricingArm` opravuje cenu bloku proti obránci s Wrestle. Od
// 27.08. má ale Wrestle KAŽDÝ tým, takže matchup, kde se rameno spustit
// NEMŮŽE, přestal existovat -- a `run_night_ab.sh` běh bez nuly odmítá (P20).
//
// ⛔ PROČ VARIANTA A NE REVERT: kdyby se Wrestle odebral zpátky a nula se
//    změřila tak, běžela by na JINÉ BINÁRCE než expozice. A přesně tomu má
//    nula zabránit -- má dokázat, že aparát V TOMHLE BUILDU nevyrábí efekt
//    z ničeho. Nula z jiného buildu to netvrdí. Varianta drží obě nohy
//    v jednom běhu, na jedné binárce.
//
// ⭐ Harness plní jedenáctku tak, že specialisty sází OD ZADU
//    (`buildTeam`, game_simulator.cpp:184) a zbytek doplní prvním
//    ("fill") řádkem. Vypuštěním posledního pozičního řádku tedy ti dva
//    Longbeardi s Wrestle prostě zůstanou obyčejnými Longbeardy -- táž
//    sestava minus jedna dovednost, což je přesně to, co nula chce.
//
// ⚠️ NENÍ to TV1200: bez dvou Wrestle je hodnota týmu nižší. Pro nulu to
//    nevadí -- od ní se nečeká srovnatelnost, jen delta NULA. ⛔ Nesmí se
//    z ní ale číst nic o síle sestav.
const TeamRoster& getDwarfRoster1200NoWrestle() {
    static const TeamRoster roster = {
        "Dwarf (TV1200, no Wrestle)",
        {
            {{4, 3, 2, 9}, makeSkills({SkillName::Block, SkillName::Tackle, SkillName::ThickSkull}), 11, 70, "Longbeard"},  // Longbeard (fill)
            {{4, 3, 2, 9}, makeSkills({SkillName::Block, SkillName::Tackle, SkillName::ThickSkull, SkillName::Guard}), 2, 90, "Longbeard +Guard"},
            {{5, 3, 3, 9}, makeSkills({SkillName::Block, SkillName::ThickSkull, SkillName::Guard, SkillName::Tackle}), 2, 120, "Blitzer +Guard+Tackle"},
            {{5, 3, 2, 8}, makeSkills({SkillName::Block, SkillName::Frenzy, SkillName::ThickSkull,
                SkillName::Dauntless, SkillName::Guard, SkillName::Tackle}), 2, 130, "Troll Slayer +Guard+Tackle"},
            {{6, 3, 3, 8}, makeSkills({SkillName::SureHands, SkillName::ThickSkull, SkillName::Block}), 2, 100, "Runner +Block"},
            // ⛔ ZDE ŽÁDNÝ `Longbeard +Wrestle` -- v tom je celý smysl.
        },
        5, 50, true  // P321 bod 4: přehoz 50k jako základ (ř. 8778)
    };
    return roster;
}

// Skaven TV~1200: Sure Feet on all Gutter Runners. 4 Gutter Runners, 2 Blitzers, 1 Thrower, 4 Linemen.
const TeamRoster& getSkavenRoster1200() {
    static const TeamRoster roster = {
        "Skaven (TV1200)",
        {
            {{7, 3, 3, 7}, {}, 11, 50, "Lineman"},  // Lineman (fill)
            {{9, 2, 4, 7}, makeSkills({SkillName::Dodge, SkillName::SureFeet}), 4, 100, "Gutter Runner +Sure Feet"},  // Gutter Runner +Sure Feet
            {{7, 3, 3, 8}, makeSkills({SkillName::Block, SkillName::Guard}), 1, 110, "Blitzer +Guard"},  // Blitzer +Guard
            {{7, 3, 3, 8}, makeSkills({SkillName::Block, SkillName::StripBall, SkillName::Tackle}), 1, 130, "Blitzer ball-hunter"},  // Blitzer ball-hunter
            {{7, 3, 3, 7}, makeSkills({SkillName::SureHands, SkillName::Pass, SkillName::Block}), 1, 90, "Thrower +Block"},  // Thrower +Block
            {{7, 3, 3, 7}, makeSkills({SkillName::Wrestle}), 2, 70, "Lineman +Wrestle"},  // Lineman +Wrestle
        },
        6, 60, true
    };
    return roster;
}

// Wood Elf TV~1200: agile/passing. 2 Wardancers, 2 Catchers, 1 Thrower, 1 Treeman, 5 Linemen.
const TeamRoster& getWoodElfRoster1200() {
    static const TeamRoster roster = {
        "Wood Elf (TV1200)",
        {
            {{7, 3, 4, 7}, {}, 11, 70, "Lineman"},  // Lineman (fill)
            {{8, 3, 4, 7}, makeSkills({SkillName::Block, SkillName::Dodge, SkillName::Leap,
                SkillName::StripBall}), 1, 140, "Wardancer ball-hunter"},  // Wardancer ball-hunter
            {{8, 3, 4, 7}, makeSkills({SkillName::Block, SkillName::Dodge, SkillName::Leap,
                SkillName::SideStep}), 1, 140, "Wardancer +Side Step"},  // Wardancer +Side Step
            {{8, 2, 4, 7}, makeSkills({SkillName::Catch, SkillName::Dodge, SkillName::Sprint,
                SkillName::Block}), 2, 110, "Catcher +Block"},  // Catcher +Block
            {{7, 3, 4, 7}, makeSkills({SkillName::Pass, SkillName::Block}), 1, 110, "Thrower +Block"},  // Thrower +Block
            // P321 bod 4: + Strong Arm, Throw Team-Mate jako základní soupiska (ř. 9105-9107)
            {{2, 6, 1, 10}, makeSkills({SkillName::Loner, SkillName::TakeRoot, SkillName::StandFirm,
                SkillName::MightyBlow, SkillName::ThickSkull, SkillName::Guard,
                SkillName::StrongArm, SkillName::ThrowTeamMate}), 1, 140, "Treeman +Guard"},  // Treeman +Guard
            // 2026-08-27 (uživatel): DVA linemani s `Wrestle` KAŽDÉMU týmu, symetricky.
            // Do dneška ho měl JEN skaven (2/11), takže rameno B2 (cena bloku proti
            // Wrestle) šlo měřit jen na matchupu dw-sk -- jinde by delta vyšla NULA
            // Z DEFINICE. ⭐ Vazbu na starší korpusy to rozbíjí, ale ta je dnes
            // rozbitá tak jako tak (T5.34, T5.35a, merge M1/N10) ⇒ nejlevnější
            // možný okamžik: základna se láme JEDNOU, ne dvakrát.
            {{7, 3, 4, 7}, makeSkills({SkillName::Wrestle}), 2, 90, "Lineman +Wrestle"},  // Lineman +Wrestle
        },
        7, 50, true
    };
    return roster;
}

// 08.09.2026: P9c test variant (Tackle-vs-agility decorrelation) -- copy of
// getWoodElfRoster1200() with Dodge added to the 11 fill Linemen, so the
// PUSHED-TARGET side can carry extra agility without touching Tackle.
// Selected only via getDevelopedRoster("woodelf-agile", ...), NOT the shared
// TV1200 name -- getWoodElfRoster1200() itself stays untouched.
const TeamRoster& getWoodElfRoster1200Agile() {
    static const TeamRoster roster = {
        "Wood Elf (TV1200, +Dodge)",
        {
            {{7, 3, 4, 7}, makeSkills({SkillName::Dodge}), 11, 90, "Lineman +Dodge"},  // Lineman (fill)
            {{8, 3, 4, 7}, makeSkills({SkillName::Block, SkillName::Dodge, SkillName::Leap,
                SkillName::StripBall}), 1, 140, "Wardancer ball-hunter"},  // Wardancer ball-hunter
            {{8, 3, 4, 7}, makeSkills({SkillName::Block, SkillName::Dodge, SkillName::Leap,
                SkillName::SideStep}), 1, 140, "Wardancer +Side Step"},  // Wardancer +Side Step
            {{8, 2, 4, 7}, makeSkills({SkillName::Catch, SkillName::Dodge, SkillName::Sprint,
                SkillName::Block}), 2, 110, "Catcher +Block"},  // Catcher +Block
            {{7, 3, 4, 7}, makeSkills({SkillName::Pass, SkillName::Block}), 1, 110, "Thrower +Block"},  // Thrower +Block
            // P321 bod 4: + Strong Arm, Throw Team-Mate jako základní soupiska (ř. 9105-9107)
            {{2, 6, 1, 10}, makeSkills({SkillName::Loner, SkillName::TakeRoot, SkillName::StandFirm,
                SkillName::MightyBlow, SkillName::ThickSkull, SkillName::Guard,
                SkillName::StrongArm, SkillName::ThrowTeamMate}), 1, 140, "Treeman +Guard"},  // Treeman +Guard
            {{7, 3, 4, 7}, makeSkills({SkillName::Wrestle}), 2, 90, "Lineman +Wrestle"},  // Lineman +Wrestle
        },
        7, 50, true
    };
    return roster;
}

// ============================================================================
// ÚROVEŇ TV1500 (kniha P165, uživatel 07.10.2026: „zařaď úpravu TV a skilly teď“,
// „zvednout všechny týmy — stejné výsledné TV plus mínus — nezapomeň na cenu team rerollu“,
// nová úroveň VEDLE TV1200, ne přepis).
//
// Doktrína rohů klece (uživatel 07.10.): „Stand Firm na rozích a MB na dvou protilehlých
// rozích je cíl pro mlátící tým jako trpaslíci — agilní tým má místo Stand Firmu Side Step“;
// trpaslíci: „jestli Longbeardi dojdou, tak dva s Guardem do protilehlých rohů“; elfové:
// rohy „klidně linemani s block“, Side Step u nich být nemusí; jednomu hráči Pro.
// Důvod z měření 07.10.: soupeř klec otevírá hlavně ODTLAČENÍM rohů (76× odtlačen, 30× sražen).
//
// ⛔ P401 (22.12.2026): čísla níž jsou JEN JEDENÁCTKA (stará čísla, bez lavičky a bez P400). TV podle pravidel (ř. 2288-2294)
//   zahrnuje i 2 náhradníky (řádek 0; P433 27.12.2026: u Wood Elf, Orc, Orc B, Human a Chaos je první náhradník řádek
//   `bench`) a platná čísla drží test `RosterCost.PlayersInTheMatchCarry…`
//   (TV1500 1630–1710 po P400a).
// Výsledná hodnota týmu (ceny BB2016; 11 hráčů na hřišti + 3 týmové rerolly + lékárník;
// dokoupený skill 20 tis., na double 30, +MA 30):
//   trpaslíci 1530 (15.12.: Troll Slayeři +Break Tackle; dřív 1490) · wood-elf 1510 (16.10.: jeden Catcher NoS místo Diving Catch, jeden Lineman bez Wrestle) · skaven 1540 (18.10.: Strip Ball lovci za Wrestle jednoho Linemana a hlavnímu Blitzerovi za Guard; 15.12.: Rat Ogre +Break Tackle, dřív 1520) · ork 1500 · člověk 1470 (8.12., P351: Catcher 60k po P321; dřív psáno 1490)
//   (týmový reroll: trpaslík, elf, člověk 50 tis., skaven a ork 60 tis.)
// Úroveň TV1200 pro srovnání týmž účtem: 1330 · 1340 · 1200 · 1360 · 1270 (lidé dřív 1290, viz výš).
// ⚠️ NOVÁ MĚŘICÍ ÉRA: čísla z TV1500 se s TV1200 neporovnávají.
// ⛔ Pořadí řádků je významové (sestava se plní od posledního řádku do 11, zbytek první řádek).
// ============================================================================

// Trpaslíci (uživatel 07.–08.10.): rohy klece = ČTYŘI LONGBEARDI — dva s Guardem a Stand Firm,
// dva s Mighty Blow (protilehlé páry). „Blitzeři nejsou vhodní na rohy, ale na blitz a prořezávání
// cesty vpřed“; „Stand Firm má větší hodnotu u prorážečů, kteří pak udrží díru v blokovací stěně,
// než u rohů klece“ ⇒ Stand Firm mají oba Blitzeři i oba Troll Slayeři. „Stand Firm raději někomu,
// kdo nemá Wrestle“ ⇒ pátý Longbeard (Block + Wrestle) ho nemá. Pro má jeden Blitzer.
const TeamRoster& getDwarfRoster1500() {
    static const TeamRoster roster = {
        "Dwarf (TV1500)",
        {
            {{4, 3, 2, 9}, makeSkills({SkillName::Block, SkillName::Tackle, SkillName::ThickSkull}), 11, 70, "Longbeard"},
            {{4, 3, 2, 9}, makeSkills({SkillName::Block, SkillName::Tackle, SkillName::ThickSkull, SkillName::Guard,
                SkillName::StandFirm}), 2, 110, "Longbeard +Guard+Stand Firm"},
            {{4, 3, 2, 9}, makeSkills({SkillName::Block, SkillName::Tackle, SkillName::ThickSkull, SkillName::MightyBlow}), 2, 90,
                "Longbeard +Mighty Blow"},
            {{5, 3, 3, 9}, makeSkills({SkillName::Block, SkillName::ThickSkull, SkillName::Tackle, SkillName::MightyBlow,
                SkillName::StandFirm}), 1, 140, "Blitzer +Tackle+Mighty Blow+Stand Firm"},
            {{5, 3, 3, 9}, makeSkills({SkillName::Block, SkillName::ThickSkull, SkillName::Tackle, SkillName::MightyBlow,
                SkillName::StandFirm, SkillName::Pro}), 1, 160, "Blitzer +Tackle+Mighty Blow+Stand Firm+Pro"},
            // 15.12.2026 (uživatel: „break tackle … rat ogre and few dwarves“, „ok troll slayers fine“): + Break Tackle (ST 3
            //   místo AG 2 při úhybu, volba po hodu); Troll Slayeři z jedenáctky nejčastěji odskakují z kontaktu. TV +40.
            {{5, 3, 2, 8}, makeSkills({SkillName::Block, SkillName::Frenzy, SkillName::ThickSkull, SkillName::Dauntless,
                SkillName::Guard, SkillName::MightyBlow, SkillName::StandFirm, SkillName::BreakTackle}), 2, 170,
                "Troll Slayer +Guard+Mighty Blow+Stand Firm+Break Tackle"},
            {{6, 3, 3, 8}, makeSkills({SkillName::SureHands, SkillName::ThickSkull, SkillName::Block, SkillName::Kick}), 1, 120,
                "Runner +Block+Kick"},  // P407b (uživatel 23.12.2026, „2 ano“): Kick (General, normal 20) — kopáč stojí hluboko, mimo lajnu a křídlo
            {{6, 3, 3, 8}, makeSkills({SkillName::SureHands, SkillName::ThickSkull, SkillName::Block, SkillName::SureFeet}), 1, 130,
                "Runner +Block+Sure Feet"},  // P400 (uživatel 22.12.2026): + Sure Feet (Agility je u Runnera double)
            {{4, 3, 2, 9}, makeSkills({SkillName::Block, SkillName::Tackle, SkillName::ThickSkull, SkillName::Wrestle}), 1, 90, "Longbeard +Wrestle"},
        },
        9, 50, true   // P400: + řádek Runner +Sure Feet
    };
    return roster;
}

// Wood-elf: rohy klece = Linemani s Block (uživatel: „klidně linemani s block“, Side Step u nich
// být nemusí); Thrower +Accurate a Catcheři +Diving Catch (uživatel 07.10.: „throwerovi skill
// na plus 1 na throw a catcherovi na catch“); Dodge oběma Linemanům s Wrestle; Pro má Wardancer.
const TeamRoster& getWoodElfRoster1500() {
    static const TeamRoster roster = {
        "Wood Elf (TV1500)",
        {
            {{7, 3, 4, 7}, makeSkills({SkillName::Block}), 11, 90, "Lineman +Block"},
            // P433 (uživatel 27.12.2026, vyrovnání TV na 1700–1720 lavičkou): jeden náhradník bez Blocku (−20) ⇒ TV 1730 → 1710
            {{7, 3, 4, 7}, {}, 1, 70, "Lineman", /*bench=*/true},
            // 4.11.2026 (uživatel: „uprav welfy ať mají lovce taky“; lovec = AG ≥ 4 + Strip Ball + Wrestle, P245):
            //   Wrestle přešel z Linemana na tohoto Wardancera ⇒ TV beze změny, Wrestle v týmu dál jedno (16.10.).
            {{8, 3, 4, 7}, makeSkills({SkillName::Block, SkillName::Dodge, SkillName::Leap, SkillName::StripBall,
                SkillName::Pro, SkillName::Wrestle}), 1, 180, "Wardancer ball-hunter +Pro+Wrestle"},
            {{8, 3, 4, 7}, makeSkills({SkillName::Block, SkillName::Dodge, SkillName::Leap, SkillName::SideStep}), 1, 140, "Wardancer +Side Step"},
            {{8, 2, 4, 7}, makeSkills({SkillName::Catch, SkillName::Dodge, SkillName::Sprint, SkillName::Block,
                SkillName::DivingCatch, SkillName::SureFeet}), 1, 150, "Catcher +Block+Diving Catch+Sure Feet"},  // P400 (uživatel 22.12.2026): + Sure Feet (se Sprintem jako Gutter Runner)
            // Uživatel 16.10.2026 (P180 bod 7a): připravený příjemce stojí často v zóně obránce ⇒ jeden
            // Catcher má Nerves of Steel (chytá bez −1 za zóny, ř. 8316-8317; Passing = double za 30 tis.);
            // „ať může jeden catcher mít i block i nerves“ ⇒ Block zůstal, odebrán Diving Catch (jen přesná
            // přihrávka; −20 tis.) ⇒ TV +10.
            {{8, 2, 4, 7}, makeSkills({SkillName::Catch, SkillName::Dodge, SkillName::Sprint, SkillName::Block,
                SkillName::NervesOfSteel}), 1, 140, "Catcher +Block+Nerves of Steel"},
            {{7, 3, 4, 7}, makeSkills({SkillName::Pass, SkillName::Block, SkillName::Accurate}), 1, 130, "Thrower +Block+Accurate"},
            // P321 bod 4: + Strong Arm, Throw Team-Mate jako základní soupiska (ř. 9105-9107)
            {{2, 6, 1, 10}, makeSkills({SkillName::Loner, SkillName::TakeRoot, SkillName::StandFirm, SkillName::MightyBlow,
                SkillName::ThickSkull, SkillName::Guard, SkillName::StrongArm, SkillName::ThrowTeamMate}), 1, 140, "Treeman +Guard"},
            // 16.10.2026 (uživatel: „odeber třeba wrestle linemana — ať zůstane aspoň jedno wrestle“;
            // „sidestep wardancera neodebírej“) ⇒ jeden Lineman jen Dodge, TV 1510.
            {{7, 3, 4, 7}, makeSkills({SkillName::Dodge, SkillName::Kick}), 1, 110, "Lineman +Dodge+Kick"},  // P407b (uživatel 23.12.2026, „2 ano“): Kick (General, normal 20) — kopáč stojí hluboko, mimo lajnu a křídlo
            {{7, 3, 4, 7}, makeSkills({SkillName::Dodge}), 1, 90, "Lineman +Dodge (Wrestle 4.11. Wardancerovi)"},
        },
        10, 50, true   // P433: + náhradník Lineman (bez Blocku)
    };
    return roster;
}

// Skaven (uživatel 03.10. a 08.10.): JEDEN Gutter Runner +MA + Sure Feet + Sprint (ostatní bez
// Sure Feet); Rat Ogre i rychlý Gutter Runner v jedné sestavě; „skaven musí mít lovce — z jednoho
// blitzera odeber MB a dej tomu GR s wrestle i horns“ ⇒ LOVEC = Gutter Runner +Wrestle+Horns
// (+Side Step): doběhne ke kleci, při blitzu má sílu 3 a na Both Down položí i nosiče s Block.
// „linemanovi dej wrestle místo block — linemanům víc sedí wrestle proti blitzerům“ ⇒ všichni
// tři Linemani na hřišti mají Wrestle. (Horns je pro Gutter Runnera skill na double.)
// Uživatel 18.10.: „u GR lovce mi chybí stripball … stripball na GR lovce výměnou za wrestle na jednom
// linemanovi“ ⇒ lovec +Strip Ball, jeden ze tří Linemanů na hřišti bez Wrestle (hodnota týmu stejná).
const TeamRoster& getSkavenRoster1500() {
    static const TeamRoster roster = {
        "Skaven (TV1500)",
        {
            {{7, 3, 3, 7}, makeSkills({SkillName::Wrestle}), 11, 70, "Lineman +Wrestle"},
            {{7, 3, 3, 7}, makeSkills({SkillName::Kick}), 1, 70, "Lineman +Kick"},  // P407b (uživatel 23.12.2026, „2 ano“): Kick (General, normal 20) — kopáč stojí hluboko, mimo lajnu a křídlo
            {{10, 2, 4, 7}, makeSkills({SkillName::Dodge, SkillName::SureFeet, SkillName::Sprint, SkillName::Block,
                SkillName::SideStep}), 1, 190, "Gutter Runner +MA+Sure Feet+Sprint+Block+Side Step"},
            {{9, 2, 4, 7}, makeSkills({SkillName::Dodge, SkillName::Block, SkillName::SideStep}), 2, 120, "Gutter Runner +Block+Side Step"},
            {{9, 2, 4, 7}, makeSkills({SkillName::Dodge, SkillName::Wrestle, SkillName::Horns, SkillName::SideStep,
                SkillName::StripBall}), 1, 170, "Gutter Runner hunter +Wrestle+Horns+Side Step+Strip Ball"},
            // Uživatel 18.10.: „hlavní blitzer je blitzer — ten by měl být také lovec se stripball“ ⇒ Strip Ball místo Guard
            {{7, 3, 3, 8}, makeSkills({SkillName::Block, SkillName::StripBall, SkillName::MightyBlow}), 1, 130, "Blitzer hunter +Strip Ball+Mighty Blow"},
            {{7, 3, 3, 8}, makeSkills({SkillName::Block, SkillName::Guard}), 1, 110, "Blitzer +Guard"},
            {{7, 3, 3, 7}, makeSkills({SkillName::SureHands, SkillName::Pass, SkillName::Block, SkillName::Pro}), 1, 110, "Thrower +Block+Pro"},
            // 15.12.2026 (uživatel: „break tackle is good skill for … Rat Ogre“): + Break Tackle (ST 5 místo AG 2). TV +20.
            {{6, 5, 2, 8}, makeSkills({SkillName::Loner, SkillName::Frenzy, SkillName::MightyBlow, SkillName::WildAnimal,
                SkillName::PrehensileTail, SkillName::BreakTackle}), 1, 170, "Rat Ogre +Break Tackle"},
        },
        9, 60, true
    };
    return roster;
}

// Ork: rohy klece = čtyři Black Orci se Stand Firm, dva s Mighty Blow (P400b 22.12.: druhý na protilehlém konci), jeden
//   s Grab (20.10.); Pro má Blitzer.
const TeamRoster& getOrcRoster1500() {
    static const TeamRoster roster = {
        "Orc (TV1500)",
        {
            {{5, 3, 3, 9}, {}, 11, 50, "Lineman"},
            // P433 (uživatel 27.12.2026, vyrovnání TV na 1700–1720 lavičkou): jeden náhradník +Block (+20) ⇒ TV 1690 → 1710
            {{5, 3, 3, 9}, makeSkills({SkillName::Block}), 1, 70, "Lineman +Block", /*bench=*/true},
            {{6, 3, 3, 9}, makeSkills({SkillName::Block, SkillName::Guard}), 2, 100, "Blitzer +Guard"},
            {{6, 3, 3, 9}, makeSkills({SkillName::Block, SkillName::MightyBlow, SkillName::Pro}), 1, 120, "Blitzer +Mighty Blow+Pro"},
            {{6, 3, 3, 9}, makeSkills({SkillName::Block, SkillName::StripBall, SkillName::Tackle}), 1, 120, "Blitzer ball-hunter"},
            {{4, 4, 2, 9}, makeSkills({SkillName::Guard, SkillName::Block, SkillName::StandFirm, SkillName::MightyBlow}), 1, 160,
                "Black Orc +Guard+Block+Stand Firm+Mighty Blow"},
            // Uživatel 20.10.2026: „dej grab někomu ze silných orků místo něčeho“ (Grab dosud nikdo v TV1500;
            // P192/P222 Grab jako volba proti davu) ⇒ druhý rohový Black Ork Grab místo Mighty Blow (TV stejná,
            // oba skilly normal 20 tis.); Stand Firm na rozích a Guard beze změny.
            {{4, 4, 2, 9}, makeSkills({SkillName::Guard, SkillName::Block, SkillName::StandFirm, SkillName::Grab}), 1, 160,
                "Black Orc +Guard+Block+Stand Firm+Grab"},
            {{4, 4, 2, 9}, makeSkills({SkillName::Guard, SkillName::Block, SkillName::StandFirm}), 1, 140, "Black Orc +Guard+Block+Stand Firm"},
            {{4, 4, 2, 9}, makeSkills({SkillName::Guard, SkillName::Block, SkillName::StandFirm, SkillName::MightyBlow}), 1, 160,
                "Black Orc +Guard+Block+Stand Firm+Mighty Blow"},  // P400b (uživatel 22.12.2026, vyrovnání TV): MB ve dvou protilehlých rozích
            {{5, 3, 3, 8}, makeSkills({SkillName::SureHands, SkillName::Pass, SkillName::Block, SkillName::SureFeet}), 1, 120,
                "Thrower +Block+Sure Feet"},  // P400 (uživatel 22.12.2026): + Sure Feet (Agility je u Throwera double)
            {{5, 3, 3, 9}, makeSkills({SkillName::Wrestle, SkillName::Kick}), 1, 90, "Lineman +Wrestle+Kick"},  // P407b (uživatel 23.12.2026, „2 ano“): Kick (General, normal 20) — kopáč stojí hluboko, mimo lajnu a křídlo
            {{5, 3, 3, 9}, makeSkills({SkillName::Wrestle, SkillName::Tackle}), 1, 90, "Lineman +Wrestle+Tackle"},  // P400b (uživatel 22.12.2026, vyrovnání TV)
        },
        12, 60, true   // P400b: + 2 řádky (Black Orc +MB, Lineman +Tackle); P433: + náhradník +Block
    };
    return roster;
}

// P421 (uživatel 23.12.2026, „1 ano“): Orkové B — JEN zkušební tým pro P418 (jednokolový TD hodem spoluhráčem; „jinak je
//   méně efektivní a více riskantní než áčkový“), ne do běžných měření. Jako orkové TV1500, ale místo Lineman
//   +Wrestle+Tackle (90) a jednoho Blitzera +Guard (100) Troll (110; ř. 9073-9075) a Goblin +Sure Feet+Sprint (40 + 2× A
//   normal 20 = 80; ř. 9069) ⇒ TV stejná 1690 (P433: + náhradník +Block ⇒ 1710).
const TeamRoster& getOrcRosterB1500() {
    static const TeamRoster roster = {
        "Orc B (TV1500)",
        {
            {{5, 3, 3, 9}, {}, 11, 50, "Lineman"},
            // P433 (uživatel 27.12.2026, vyrovnání TV na 1700–1720 lavičkou): jeden náhradník +Block (+20) ⇒ TV 1690 → 1710
            {{5, 3, 3, 9}, makeSkills({SkillName::Block}), 1, 70, "Lineman +Block", /*bench=*/true},
            {{6, 3, 3, 9}, makeSkills({SkillName::Block, SkillName::Guard}), 1, 100, "Blitzer +Guard"},
            {{6, 3, 3, 9}, makeSkills({SkillName::Block, SkillName::MightyBlow, SkillName::Pro}), 1, 120, "Blitzer +Mighty Blow+Pro"},
            {{6, 3, 3, 9}, makeSkills({SkillName::Block, SkillName::StripBall, SkillName::Tackle}), 1, 120, "Blitzer ball-hunter"},
            {{4, 4, 2, 9}, makeSkills({SkillName::Guard, SkillName::Block, SkillName::StandFirm, SkillName::MightyBlow}), 1, 160,
                "Black Orc +Guard+Block+Stand Firm+Mighty Blow"},
            {{4, 4, 2, 9}, makeSkills({SkillName::Guard, SkillName::Block, SkillName::StandFirm, SkillName::Grab}), 1, 160,
                "Black Orc +Guard+Block+Stand Firm+Grab"},
            {{4, 4, 2, 9}, makeSkills({SkillName::Guard, SkillName::Block, SkillName::StandFirm}), 1, 140, "Black Orc +Guard+Block+Stand Firm"},
            {{4, 4, 2, 9}, makeSkills({SkillName::Guard, SkillName::Block, SkillName::StandFirm, SkillName::MightyBlow}), 1, 160,
                "Black Orc +Guard+Block+Stand Firm+Mighty Blow"},
            {{5, 3, 3, 8}, makeSkills({SkillName::SureHands, SkillName::Pass, SkillName::Block, SkillName::SureFeet}), 1, 120,
                "Thrower +Block+Sure Feet"},
            {{5, 3, 3, 9}, makeSkills({SkillName::Wrestle, SkillName::Kick}), 1, 90, "Lineman +Wrestle+Kick"},
            {{4, 5, 1, 9}, makeSkills({SkillName::Loner, SkillName::AlwaysHungry, SkillName::MightyBlow,
                SkillName::ReallyStupid, SkillName::Regeneration, SkillName::ThrowTeamMate}), 1, 110, "Troll"},
            {{6, 2, 3, 7}, makeSkills({SkillName::RightStuff, SkillName::Dodge, SkillName::Stunty, SkillName::SureFeet,
                SkillName::Sprint}), 1, 80, "Goblin +Sure Feet+Sprint"},
        },
        13, 60, true   // P433: + náhradník +Block
    };
    return roster;
}

// Člověk: rohy klece = čtyři Blitzeři se Stand Firm, oba s Guardem navíc Mighty Blow; Block
// Linemanovi, Side Step Catcherům; Pro má Thrower (osm řádků soupisky je strop — samostatný
// řádek „Catcher +Pro“ se nevejde).
const TeamRoster& getHumanRoster1500() {
    static const TeamRoster roster = {
        "Human (TV1500)",
        {
            {{6, 3, 3, 8}, makeSkills({SkillName::Block}), 11, 70, "Lineman +Block"},
            // P433 (uživatel 27.12.2026, vyrovnání TV na 1700–1720 lavičkou): jeden náhradník +Block+Tackle (+20) ⇒ TV 1690 → 1710
            {{6, 3, 3, 8}, makeSkills({SkillName::Block, SkillName::Tackle}), 1, 90, "Lineman +Block+Tackle", /*bench=*/true},
            {{7, 3, 3, 8}, makeSkills({SkillName::Block, SkillName::Guard, SkillName::StandFirm, SkillName::MightyBlow}), 1, 150,
                "Blitzer +Guard+Stand Firm+Mighty Blow"},
            // Uživatel 07.10.2026: „ještě mi chybí u lidí proti orkům Dauntless na jednom
            // blitzerovi“; „aspoň jeden Stand Firm ať zůstane a druhý přidat místo MB“ ⇒ druhý
            // Blitzer s Guard má Dauntless místo Mighty Blow, Stand Firm mají oba.
            {{7, 3, 3, 8}, makeSkills({SkillName::Block, SkillName::Guard, SkillName::StandFirm, SkillName::Dauntless}), 1, 150,
                "Blitzer +Guard+Stand Firm+Dauntless"},
            // Uživatel 07.10.2026: „u lidí bych na lovce dal Wrestle místo Stand Firm, a lidé mají
            // málo Tackle a zbytečně moc Stand Firm … blitzerovi bez Guard dal Tackle místo Stand
            // Firm — pro univerzálnost“. Stand Firm zůstává jen dvěma Blitzerům s Guard.
            {{7, 3, 3, 8}, makeSkills({SkillName::Block, SkillName::MightyBlow, SkillName::Tackle}), 1, 130, "Blitzer +Mighty Blow+Tackle"},
            {{7, 3, 3, 8}, makeSkills({SkillName::Block, SkillName::StripBall, SkillName::Tackle, SkillName::Wrestle}), 1, 150,
                "Blitzer ball-hunter +Wrestle"},
            {{6, 3, 3, 8}, makeSkills({SkillName::SureHands, SkillName::Pass, SkillName::Block, SkillName::Pro, SkillName::Accurate}), 1, 130,
                "Thrower +Block+Pro+Accurate"},  // P400b (uživatel 22.12.2026, vyrovnání TV)
            {{8, 2, 3, 7}, makeSkills({SkillName::Catch, SkillName::Dodge, SkillName::Block, SkillName::SideStep, SkillName::DivingCatch}), 1, 120,
                "Catcher +Block+Side Step+Diving Catch"},  // P400b (uživatel 22.12.2026, vyrovnání TV)
            {{8, 2, 3, 7}, makeSkills({SkillName::Catch, SkillName::Dodge, SkillName::Block, SkillName::SideStep, SkillName::SureFeet}), 1,
                120, "Catcher +Block+Side Step+Sure Feet"},  // P400 (uživatel 22.12.2026): + Sure Feet
            {{5, 5, 2, 9}, makeSkills({SkillName::Loner, SkillName::BoneHead, SkillName::MightyBlow,
                SkillName::ThickSkull, SkillName::ThrowTeamMate, SkillName::Block}), 1, 170, "Ogre +Block"},
            {{6, 3, 3, 8}, makeSkills({SkillName::Wrestle}), 2, 70, "Lineman +Wrestle"},
            {{6, 3, 3, 8}, makeSkills({SkillName::Block, SkillName::Kick}), 1, 90, "Lineman +Block+Kick"},  // P407b (uživatel 23.12.2026, „2 ano“): Kick (General, normal 20) — kopáč stojí hluboko, mimo lajnu a křídlo
        },
        12, 50, true   // P400: + řádek Catcher +Sure Feet; P407b: + Lineman +Block+Kick; P433: + náhradník +Block+Tackle
    };
    return roster;
}

// P421c (uživatel 23.12.2026 „ano“): Lidé B — JEN kontrola kuchaře (Master Chef za 300, ř. 2625/2883), ne do běžných
//   měření. Jako lidé TV1500, ale 0 přehozů, místo Ogra +Block (170) Lineman +Block (70) a místo 2× Lineman +Wrestle (70)
//   2× obyčejný Lineman (50): jedenáctka 1350 − 170 + 70 − 2×20 = 1210, lavička 2× Lineman +Block 140, lékárník 50
//   ⇒ bez kuchaře 1400; P423 (uživatel 27.12.2026 „ano kuchaře doplň“): s kuchařem 300 ⇒ TV 1700.
const TeamRoster& getHumanRosterB1500() {
    static const TeamRoster roster = {
        "Human B (TV1500)",
        {
            {{6, 3, 3, 8}, makeSkills({SkillName::Block}), 11, 70, "Lineman +Block"},   // řádek 0 = výplň a lavička (jako lidé)
            {{7, 3, 3, 8}, makeSkills({SkillName::Block, SkillName::Guard, SkillName::StandFirm, SkillName::MightyBlow}), 1, 150,
                "Blitzer +Guard+Stand Firm+Mighty Blow"},
            // Uživatel 07.10.2026: „ještě mi chybí u lidí proti orkům Dauntless na jednom
            // blitzerovi“; „aspoň jeden Stand Firm ať zůstane a druhý přidat místo MB“ ⇒ druhý
            // Blitzer s Guard má Dauntless místo Mighty Blow, Stand Firm mají oba.
            {{7, 3, 3, 8}, makeSkills({SkillName::Block, SkillName::Guard, SkillName::StandFirm, SkillName::Dauntless}), 1, 150,
                "Blitzer +Guard+Stand Firm+Dauntless"},
            // Uživatel 07.10.2026: „u lidí bych na lovce dal Wrestle místo Stand Firm, a lidé mají
            // málo Tackle a zbytečně moc Stand Firm … blitzerovi bez Guard dal Tackle místo Stand
            // Firm — pro univerzálnost“. Stand Firm zůstává jen dvěma Blitzerům s Guard.
            {{7, 3, 3, 8}, makeSkills({SkillName::Block, SkillName::MightyBlow, SkillName::Tackle}), 1, 130, "Blitzer +Mighty Blow+Tackle"},
            {{7, 3, 3, 8}, makeSkills({SkillName::Block, SkillName::StripBall, SkillName::Tackle, SkillName::Wrestle}), 1, 150,
                "Blitzer ball-hunter +Wrestle"},
            {{6, 3, 3, 8}, makeSkills({SkillName::SureHands, SkillName::Pass, SkillName::Block, SkillName::Pro, SkillName::Accurate}), 1, 130,
                "Thrower +Block+Pro+Accurate"},  // P400b (uživatel 22.12.2026, vyrovnání TV)
            {{8, 2, 3, 7}, makeSkills({SkillName::Catch, SkillName::Dodge, SkillName::Block, SkillName::SideStep, SkillName::DivingCatch}), 1, 120,
                "Catcher +Block+Side Step+Diving Catch"},  // P400b (uživatel 22.12.2026, vyrovnání TV)
            {{8, 2, 3, 7}, makeSkills({SkillName::Catch, SkillName::Dodge, SkillName::Block, SkillName::SideStep, SkillName::SureFeet}), 1,
                120, "Catcher +Block+Side Step+Sure Feet"},  // P400 (uživatel 22.12.2026): + Sure Feet
            {{6, 3, 3, 8}, makeSkills({SkillName::Block}), 1, 70, "Lineman +Block"},   // místo Ogra +Block (170)
            {{6, 3, 3, 8}, {}, 2, 50, "Lineman"},   // místo 2× Lineman +Wrestle (70)
            {{6, 3, 3, 8}, makeSkills({SkillName::Block, SkillName::Kick}), 1, 90, "Lineman +Block+Kick"},  // P407b (uživatel 23.12.2026, „2 ano“): Kick (General, normal 20) — kopáč stojí hluboko, mimo lajnu a křídlo
        },
        11, 50, true, /*rerolls=*/0, /*bribes=*/0, /*masterChef=*/true   // 0 přehozů; jedenáctka 1210 + lavička 2× Lineman +Block 140
        //   + lékárník 50 = 1400 + kuchař 300 (P423) = 1700
    };
    return roster;
}

// P421b (uživatel 23.12.2026): Hobiti TV1500 — JEN kontrola kuchaře (Master Chef 100; P423 27.12.2026: kuchař zapnutý) a hodu spoluhráčem (P418), ne běžná měření (klíč „halfling-b“, aby se „halfling“ na TV1500 nezměnil).
//   Ceny (rules_bb2016.txt ř. 8861-8862): Halfling 30 (normal A, double GSP), Treeman 120 (normal S, double GAP); hvězdy ř. 8867:
//   Deeproot Strongbranch 300 (ř. 7367), Puggy Baconbreath 140 (ř. 7598); skill normal +20, double +30; přehoz 60.
//   Jedenáctka: 2× Treeman +Block (double 30) +Guard (normal 20) 170 = 340 + Deeproot 300 + Puggy 140 + Halfling +Sure Hands 60
//   + 2× Halfling +Sure Feet+Sprint 70 = 140 + Halfling +Kick (double 30) 60 + 3× Halfling +Side Step+Sure Feet 70 = 210 ⇒ 1250;
//   lavička 2× Halfling 30 = 60 (řádek 0) ⇒ hráči 1310; 4 přehozy 240 + lékárník 50 = 1600 + kuchař 100 ⇒ TV 1700.
const TeamRoster& getHalflingRosterB1500() {
    static const TeamRoster roster = {
        "Halfling B (TV1500)",
        {
            {{5, 2, 3, 6}, makeSkills({SkillName::Dodge, SkillName::RightStuff, SkillName::Stunty}), 11, 30, "Halfling"},   // řádek 0 = lavička (2×)
            // Treemani: jako getHalflingRoster (bez Loner, bez Piling On) + Block + Guard
            {{2, 6, 1, 10}, makeSkills({SkillName::TakeRoot, SkillName::StandFirm, SkillName::MightyBlow, SkillName::ThickSkull,
                SkillName::ThrowTeamMate, SkillName::StrongArm, SkillName::Timmmber, SkillName::Block, SkillName::Guard}), 2, 170,
                "Treeman +Block+Guard"},
            {{2, 7, 1, 10}, makeSkills({SkillName::Loner, SkillName::Block, SkillName::MightyBlow, SkillName::StandFirm,
                SkillName::StrongArm, SkillName::ThickSkull, SkillName::ThrowTeamMate}), 1, 300, "Deeproot Strongbranch (star)", false, Race::STAR},
            {{5, 3, 3, 6}, makeSkills({SkillName::Loner, SkillName::Block, SkillName::Dodge, SkillName::NervesOfSteel,
                SkillName::RightStuff, SkillName::Stunty}), 1, 140, "Puggy Baconbreath (star)", false, Race::STAR},
            {{5, 2, 3, 6}, makeSkills({SkillName::Dodge, SkillName::RightStuff, SkillName::Stunty, SkillName::SureHands}), 1, 60,
                "Halfling +Sure Hands"},   // sběrač míče
            {{5, 2, 3, 6}, makeSkills({SkillName::Dodge, SkillName::RightStuff, SkillName::Stunty, SkillName::SureFeet,
                SkillName::Sprint}), 2, 70, "Halfling +Sure Feet+Sprint"},
            {{5, 2, 3, 6}, makeSkills({SkillName::Dodge, SkillName::RightStuff, SkillName::Stunty, SkillName::Kick}), 1, 60,
                "Halfling +Kick"},   // Kick (General, double 30); kopáč stojí hluboko (P407b)
            {{5, 2, 3, 6}, makeSkills({SkillName::Dodge, SkillName::RightStuff, SkillName::Stunty, SkillName::SideStep,
                SkillName::SureFeet}), 3, 70, "Halfling +Side Step+Sure Feet"},
        },
        8, 60, true, /*rerolls=*/4, /*bribes=*/0, /*masterChef=*/true   // jedenáctka 1250 + lavička 60 + 4 přehozy 240
        //   + lékárník 50 = 1600 + kuchař 100 (P423) = 1700
    };
    return roster;
}

// Goblin (P267, uživatel 9.11.2026: „přidej tým goblinů se star playery ať mají TV taky 1500“ — „u goblinů jde o
// ověření pravidel“) ⇒ na hřišti co nejvíc goblinních mechanik: bomba s Hail Mary (P263/P266), motorová pila,
// Ball & Chain, Very Long Legs + Leap, hod spoluhráčem s Right Stuff, Dirty Player, Grab, Regeneration, Always
// Hungry, Really Stupid, vyloučení secret weapons. Star playeři (max 2, ř. 2899-2913; ceny ř. 8836-8838):
// Ripper Bolgrot 270 (ř. 7627-7631) a Scrappa Sorehead 150 (ř. 7637-7641). Madcap Miggz ne — engine nemá Claws.
// Doom Diver a 'Ooligan od P321 (23.11.) ano, viz řádky níž. Ceny ř. 8817-8834 (týmový reroll 60 tis.); skilly Goblinů
// normal A (20), double GSP (30); Trollů normal S, double GAP.
// Jedenáctka: Ripper 270 + Scrappa 150 + Troll +Block+Guard 170 + Troll +Block 140 + Fanatic 70
//   + Pogoer +Sure Feet+Side Step 110 + Bomma +Hail Mary Pass 70 + Looney 40 + Goblin +Side Step+Sure Hands 90
//   + 2× Goblin +Side Step+Sure Feet 160 = 1270; + 2 rerolly 120 + lékárník 50 + 1 úplatek 50 = **1490**
//   (P287, uživatel 10.11.: „do týmu goblinů přidej do TV i nákup úplatků“ — dřív 3 rerolly = 1500).
// ⚠️ 8.12.2026 (P351, ceny v šablonách): rozpis výš je starší než P321 — jedenáctka dnes: Ripper 270 + Scrappa 150
//   + 2 Trollové po 160 (Guard i Piling On jsou Strength = normal 20, ř. 8158, 8361; Block double 30) + Pogoer 110
//   + Fanatic 70 + Bomma 70 + Looney 40 + 'Ooligan 70 + Doom Diver 60 + Goblin +Side Step+Sure Hands 90 = 1250;
//   + 2 rerolly 120 + lékárník 50 + úplatek 50 = **1470** (hlídá RosterCost.PlayersInTheMatchCarry…).
const TeamRoster& getGoblinRoster1500() {
    static const TeamRoster roster = {
        "Goblin (TV1500)",
        {
            {{6, 2, 3, 7}, makeSkills({SkillName::Dodge, SkillName::RightStuff, SkillName::Stunty, SkillName::SideStep,
                SkillName::SureFeet}), 11, 80, "Goblin +Side Step+Sure Feet"},
            {{6, 2, 3, 7}, makeSkills({SkillName::Dodge, SkillName::RightStuff, SkillName::Stunty, SkillName::SideStep,
                SkillName::SureHands}), 1, 90, "Goblin +Side Step+Sure Hands"},
            // P321 (uživatel 23.11.: „zvyš TV goblinů, ať se schopnost vyzkouší“): Doom Diver 60 (Swoop, ř. 8826) a
            //   'Ooligan 70 (Fan Favourite, ř. 8828-8830) místo dvou goblinů +SS+SF (2× 80) ⇒ TV 1490 − 160 + 130 = 1460.
            //   Jedenáctka je teď celá ze specialistů (11 řádků po 1 kuse za výplní).
            // P407d (uživatel 23.12.2026, „3 ano“): Kick běžnému goblinovi (Kick General = double 30) ⇒ 40+20+20+30 = 110;
            //   v jedenáctce místo Doom Divera (měření 30 her: Doom Divera AI hodila 0×), ten jde na lavičku (poslední řádek).
            {{6, 2, 3, 7}, makeSkills({SkillName::Dodge, SkillName::RightStuff, SkillName::Stunty, SkillName::SideStep,
                SkillName::SureFeet, SkillName::Kick}), 1, 110, "Goblin +Side Step+Sure Feet+Kick"},
            {{6, 2, 3, 7}, makeSkills({SkillName::DisturbingPresence, SkillName::Dodge, SkillName::FanFavourite,
                SkillName::RightStuff, SkillName::Stunty}), 1, 70, "'Ooligan"},
            {{6, 2, 3, 7}, makeSkills({SkillName::Bombardier, SkillName::Dodge, SkillName::SecretWeapon, SkillName::Stunty,
                SkillName::HailMaryPass}), 1, 70, "Bomma +Hail Mary Pass"},
            {{6, 2, 3, 7}, makeSkills({SkillName::Chainsaw, SkillName::SecretWeapon, SkillName::Stunty}), 1, 40, "Looney"},
            {{3, 7, 3, 7}, makeSkills({SkillName::BallAndChain, SkillName::NoHands, SkillName::SecretWeapon,
                SkillName::Stunty}), 1, 70, "Fanatic"},
            {{7, 2, 3, 7}, makeSkills({SkillName::Dodge, SkillName::Leap, SkillName::VeryLongLegs, SkillName::Stunty,
                SkillName::SureFeet, SkillName::SideStep}), 1, 110, "Pogoer +Sure Feet+Side Step"},
            // P310 (uživatel 24.11.2026: „přesto jej přidej - a pak vyzkoušej, že jej AI použije“): Piling On
            //   (Strength = normal Trolla, 20) ⇒ 140 + 20 = 160, TV 1460 → 1480. S Lonerem — vyzkouší i hod 4+.
            {{4, 5, 1, 9}, makeSkills({SkillName::Loner, SkillName::AlwaysHungry, SkillName::MightyBlow,
                SkillName::ReallyStupid, SkillName::Regeneration, SkillName::ThrowTeamMate, SkillName::Block,
                SkillName::PilingOn}), 1, 160, "Troll +Block+Piling On"},
            {{4, 5, 1, 9}, makeSkills({SkillName::Loner, SkillName::AlwaysHungry, SkillName::MightyBlow,
                SkillName::ReallyStupid, SkillName::Regeneration, SkillName::ThrowTeamMate, SkillName::Block,
                SkillName::Guard}), 1, 160, "Troll +Block+Guard"},
            {{7, 2, 3, 7}, makeSkills({SkillName::Loner, SkillName::DirtyPlayer, SkillName::Dodge, SkillName::Leap,
                SkillName::RightStuff, SkillName::Sprint, SkillName::Stunty, SkillName::SureFeet,
                SkillName::VeryLongLegs}), 1, 150, "Scrappa Sorehead (star)", false, Race::STAR},
            {{4, 6, 1, 9}, makeSkills({SkillName::Loner, SkillName::Grab, SkillName::MightyBlow, SkillName::Regeneration,
                SkillName::ThrowTeamMate}), 1, 270, "Ripper Bolgrot (star)", false, Race::STAR},
            // P407d: Doom Diver na lavičce (`bench` ⇒ první místo lavičky, druhé dál řádek 0) — úkol P418: hod
            //   trollem na jednokolový TD v posledním kole celotahu.
            {{6, 2, 3, 7}, makeSkills({SkillName::RightStuff, SkillName::Stunty, SkillName::Swoop}), 1, 60, "Doom Diver",
                /*bench=*/true},
        },
        13, 60, true, /*rerolls=*/3, /*bribes=*/1   // P400b (uživatel 22.12.2026): 3. přehoz, vyrovnání TV
    };
    return roster;
}

// Chaos Chosen TV1500 (uživatel 2.12.2026: „nachystej chaos tým s hodně block, claw, MB, Guard, nějakým wrestle, jedním
//   surehands, něco break tackle a tentacles a jeden two heads a možná leap“ — „jestli stojí za to nahradit orky za chaos
//   v našich základních testech“; úpravy: „na big guye je potřeba block, ještě jeden jump up na warriora, Leap je hodně
//   edge ale mi se líbí — tentacles na Beasta určitě ne — spíš na silného — wrestle je málo“; „Pro vynechat“ — Pro není
//   povinné ve všech týmech, goblini ho nemají též). Soupiska BB2016 ř. 8681-8689: Beastman 60 (GSM / AP), Chaos Warrior
//   100 (GSM / AP), Minotaur 150 (SM / GAP), přehoz 60. Doktrína rohů: dva Warrioři s Guardem do protilehlých rohů.
// Jedenáctka: Minotaur +Block (dvojice) 180 + Warrior +Block+Guard+MB 160 + Warrior +Block+Guard+Claw 160
//   + Warrior +Block+Claw+Jump Up (dvojice) 170 + Warrior +Tentacles+Break Tackle 140 + Beastman +Sure Hands+Two Heads 100
//   + Beastman +Leap (dvojice) 90 + 2× Beastman +Wrestle 160 + 2× Beastman 120 = 1280; + 3 přehozy 180 + lékárník 50 = **1510**.
const TeamRoster& getChaosRoster1500() {
    static const TeamRoster roster = {
        "Chaos (TV1500)",
        {
            {{6, 3, 3, 8}, makeSkills({SkillName::Horns}), 11, 60, "Beastman"},
            // P433 (uživatel 27.12.2026, vyrovnání TV na 1700–1720 lavičkou): jeden náhradník +Block (+20) ⇒ TV 1680 → 1700
            {{6, 3, 3, 8}, makeSkills({SkillName::Horns, SkillName::Block}), 1, 80, "Beastman +Block", /*bench=*/true},
            {{6, 3, 3, 8}, makeSkills({SkillName::Horns, SkillName::Wrestle}), 2, 80, "Beastman +Wrestle"},
            {{6, 3, 3, 8}, makeSkills({SkillName::Horns, SkillName::Leap}), 1, 90, "Beastman +Leap"},
            {{6, 3, 3, 8}, makeSkills({SkillName::Horns, SkillName::SureHands, SkillName::TwoHeads, SkillName::SureFeet}), 1,
                130, "Beastman +Sure Hands+Two Heads+Sure Feet"},  // P400 (uživatel 22.12.2026): + Sure Feet (Agility je u Beastmana double)
            {{5, 4, 3, 9}, makeSkills({SkillName::Tentacles, SkillName::BreakTackle}), 1, 140, "Chaos Warrior +Tentacles+Break Tackle"},
            {{5, 4, 3, 9}, makeSkills({SkillName::Block, SkillName::Claw, SkillName::JumpUp}), 1, 170, "Chaos Warrior +Block+Claw+Jump Up"},
            {{5, 4, 3, 9}, makeSkills({SkillName::Block, SkillName::Guard, SkillName::Claw}), 1, 160, "Chaos Warrior +Block+Guard+Claw"},
            {{5, 4, 3, 9}, makeSkills({SkillName::Block, SkillName::Guard, SkillName::MightyBlow}), 1, 160,
                "Chaos Warrior +Block+Guard+Mighty Blow"},
            {{5, 5, 2, 8}, makeSkills({SkillName::Loner, SkillName::Horns, SkillName::Frenzy, SkillName::WildAnimal,
                SkillName::MightyBlow, SkillName::ThickSkull, SkillName::Block}), 1, 180, "Minotaur +Block"},
            {{6, 3, 3, 8}, makeSkills({SkillName::Horns, SkillName::Kick}), 1, 80, "Beastman +Kick"},  // P407b (uživatel 23.12.2026, „2 ano“): Kick (General, normal 20) — kopáč stojí hluboko, mimo lajnu a křídlo
        },
        11, 60, true   // P407b: + Beastman +Kick; P433: + náhradník Beastman +Block
    };
    return roster;
}

// P421i (kouč 27.12.2026: „U2 – mutace“, „soupisky stejně jako vše do obou enginů“): Podsvětí TV1500, varianta U2.
//   Pozice, staty, startovní skilly a rasa (Animosity ř. 7796-7811) jako getUnderworldRoster; tabulka ř. 9137-9146 (přístupy:
//   Underworld Goblin AM/GSP, Skaven Lineman GM/ASP, Thrower GPM/AS, Blitzer GSM/AP, Warpstone Troll SM/GAP; přehoz 70).
//   Strop goblinů 0-12 podle Teams of Legend (kouč 27.12. ověřil v tištěných pravidlech; text ř. 9137 má 0-16) — tady 6.
//   13 hráčů: Warpstone Troll +Block+Guard+Claw 180 · Blitzer +Guard+Mighty Blow+Horns 150 · Blitzer +Tackle+Strip Ball+Dodge
//   160 · Thrower +Block+Pro+Accurate 130 · Thrower +Block+Sure Feet+Accurate 140 · Lineman +Block+Kick 90 · Lineman
//   +Block+Wrestle 90 · Goblin +Catch+Sure Feet+Two Heads 100 · Goblin +Catch+Side Step 80 · 4× Goblin +Foul Appearance+Side
//   Step 80 (2 v jedenáctce, 2 na lavičce = řádek 0) = 1440; 3 přehozy 210 + lékárník 50 ⇒ **TV 1700**.
//   Thrower +Pro je řádek ZA Throwerem +Sure Feet ⇒ dostane Kick-Off Return (nejnižší slot s Pass) jako v PHP (první záznam).
const TeamRoster& getUnderworldRoster1500() {
    static const TeamRoster roster = {
        "Underworld (TV1500)",
        {
            {{6, 2, 3, 7}, makeSkills({SkillName::Dodge, SkillName::RightStuff, SkillName::Stunty, SkillName::FoulAppearance,
                SkillName::SideStep}), 11, 80, "Underworld Goblin +Foul Appearance+Side Step", false, Race::GOBLIN},
            {{6, 2, 3, 7}, makeSkills({SkillName::Dodge, SkillName::RightStuff, SkillName::Stunty, SkillName::Catch,
                SkillName::SureFeet, SkillName::TwoHeads}), 1, 100, "Underworld Goblin +Catch+Sure Feet+Two Heads", false,
                Race::GOBLIN},
            {{6, 2, 3, 7}, makeSkills({SkillName::Dodge, SkillName::RightStuff, SkillName::Stunty, SkillName::Catch,
                SkillName::SideStep}), 1, 80, "Underworld Goblin +Catch+Side Step", false, Race::GOBLIN},
            {{7, 3, 3, 7}, makeSkills({SkillName::Animosity, SkillName::Pass, SkillName::SureHands, SkillName::Block,
                SkillName::SureFeet, SkillName::Accurate}), 1, 140, "Skaven Thrower +Block+Sure Feet+Accurate", false, Race::SKAVEN},
            {{7, 3, 3, 7}, makeSkills({SkillName::Animosity, SkillName::Pass, SkillName::SureHands, SkillName::Block,
                SkillName::Pro, SkillName::Accurate}), 1, 130, "Skaven Thrower +Block+Pro+Accurate", false, Race::SKAVEN},
            {{7, 3, 3, 8}, makeSkills({SkillName::Animosity, SkillName::Block, SkillName::Tackle, SkillName::StripBall,
                SkillName::Dodge}), 1, 160, "Skaven Blitzer +Tackle+Strip Ball+Dodge", false, Race::SKAVEN},
            {{7, 3, 3, 8}, makeSkills({SkillName::Animosity, SkillName::Block, SkillName::Guard, SkillName::MightyBlow,
                SkillName::Horns}), 1, 150, "Skaven Blitzer +Guard+Mighty Blow+Horns", false, Race::SKAVEN},
            {{7, 3, 3, 7}, makeSkills({SkillName::Animosity, SkillName::Block, SkillName::Wrestle}), 1, 90,
                "Skaven Lineman +Block+Wrestle", false, Race::SKAVEN},
            {{4, 5, 1, 9}, makeSkills({SkillName::Loner, SkillName::AlwaysHungry, SkillName::MightyBlow, SkillName::ReallyStupid,
                SkillName::Regeneration, SkillName::ThrowTeamMate, SkillName::Block, SkillName::Guard, SkillName::Claw}), 1, 180,
                "Warpstone Troll +Block+Guard+Claw", false, Race::TROLL},
            {{7, 3, 3, 7}, makeSkills({SkillName::Animosity, SkillName::Block, SkillName::Kick}), 1, 90,
                "Skaven Lineman +Block+Kick", false, Race::SKAVEN},   // kopáč stojí hluboko (P407b)
        },
        10, 70, true
    };
    return roster;
}

// P421i (kouč 27.12.2026: „C4 Minotaur a Ogre, 20 guard“): Chaos Pact TV1500, varianta C4. Pozice, staty, startovní skilly
//   a rasa (Animosity ř. 7796-7811) jako getChaosPactRoster; tabulka ř. 9175-9189 (přístupy: Marauder GSPM/A, Goblin Renegade
//   AM/GSP, Orc a Skaven Renegade GM/ASP, Dark Elf Renegade GAM/SP, Ogre a Minotaur S/GAPM; přehoz 70; velcí každý 0-1).
//   13 hráčů: Minotaur +Block 180 · Chaos Ogre +Block 170 · Dark Elf Renegade +Pass+Sure Hands+Sure Feet+Block+Dodge 180 ·
//   Skaven Renegade +Block+Tackle 90 · Orc Renegade +Block+Guard+Mighty Blow 130 · Goblin Renegade +Side Step+Sure Feet 80 ·
//   Marauder +Block+Guard+Tackle 110 · +Block+Mighty Blow 90 · +Block+Kick+Guard 110 · +Block+Catch 100 · 3× Marauder +Block
//   70 (1 v jedenáctce, 2 na lavičce = řádek 0) = 1450; 3 přehozy 210 + lékárník 50 ⇒ **TV 1710**.
const TeamRoster& getChaosPactRoster1500() {
    static const TeamRoster roster = {
        "Chaos Pact (TV1500)",
        {
            {{6, 3, 3, 8}, makeSkills({SkillName::Block}), 11, 70, "Marauder +Block", false, Race::HUMAN},
            {{6, 2, 3, 7}, makeSkills({SkillName::Animosity, SkillName::Stunty, SkillName::RightStuff, SkillName::Dodge,
                SkillName::SideStep, SkillName::SureFeet}), 1, 80, "Goblin Renegade +Side Step+Sure Feet", false, Race::GOBLIN},
            {{6, 3, 3, 8}, makeSkills({SkillName::Block, SkillName::Catch}), 1, 100, "Marauder +Block+Catch", false, Race::HUMAN},
            {{6, 3, 4, 8}, makeSkills({SkillName::Animosity, SkillName::Pass, SkillName::SureHands, SkillName::SureFeet,
                SkillName::Block, SkillName::Dodge}), 1, 180, "Dark Elf Renegade +Pass+Sure Hands+Sure Feet+Block+Dodge", false,
                Race::DARK_ELF},
            {{7, 3, 3, 7}, makeSkills({SkillName::Animosity, SkillName::Block, SkillName::Tackle}), 1, 90,
                "Skaven Renegade +Block+Tackle", false, Race::SKAVEN},
            {{6, 3, 3, 8}, makeSkills({SkillName::Block, SkillName::MightyBlow}), 1, 90, "Marauder +Block+Mighty Blow", false,
                Race::HUMAN},
            {{6, 3, 3, 8}, makeSkills({SkillName::Block, SkillName::Guard, SkillName::Tackle}), 1, 110,
                "Marauder +Block+Guard+Tackle", false, Race::HUMAN},
            {{5, 3, 3, 9}, makeSkills({SkillName::Animosity, SkillName::Block, SkillName::Guard, SkillName::MightyBlow}), 1, 130,
                "Orc Renegade +Block+Guard+Mighty Blow", false, Race::ORC},
            {{5, 5, 2, 9}, makeSkills({SkillName::Loner, SkillName::BoneHead, SkillName::MightyBlow, SkillName::ThickSkull,
                SkillName::ThrowTeamMate, SkillName::Block}), 1, 170, "Chaos Ogre +Block", false, Race::OGRE},
            {{5, 5, 2, 8}, makeSkills({SkillName::Loner, SkillName::Horns, SkillName::Frenzy, SkillName::WildAnimal,
                SkillName::MightyBlow, SkillName::ThickSkull, SkillName::Block}), 1, 180, "Minotaur +Block", false, Race::MINOTAUR},
            {{6, 3, 3, 8}, makeSkills({SkillName::Block, SkillName::Kick, SkillName::Guard}), 1, 110, "Marauder +Block+Kick+Guard",
                false, Race::HUMAN},   // kopáč stojí hluboko (P407b)
        },
        11, 70, true
    };
    return roster;
}

const TeamRoster* getDevelopedRoster(const std::string& name, int tv) {
    if (tv >= 1500) {   // P165: úroveň TV1500 pro pět měřených ras + goblini (P267, ověření pravidel) + chaos (2.12.2026) + podsvětí a Chaos Pact (P421i); ostatní propadnou níž
        std::string normalized;
        for (char c : toLower(name)) {
            if (c != ' ' && c != '_' && c != '-') normalized += c;
        }
        if (normalized == "orc") return &getOrcRoster1500();
        if (normalized == "orcb") return &getOrcRosterB1500();   // P421: zkušební tým P418 (hod spoluhráčem)
        if (normalized == "human") return &getHumanRoster1500();
        if (normalized == "humanb") return &getHumanRosterB1500();   // P421c: kontrola kuchaře
        if (normalized == "halflingb") return &getHalflingRosterB1500();   // P421b: kontrola kuchaře a hodu spoluhráčem
        if (normalized == "dwarf") return &getDwarfRoster1500();
        if (normalized == "skaven") return &getSkavenRoster1500();
        if (normalized == "woodelf") return &getWoodElfRoster1500();
        if (normalized == "goblin") return &getGoblinRoster1500();   // P267
        if (normalized == "chaos") return &getChaosRoster1500();     // uživatel 2.12.2026
        if (normalized == "underworld") return &getUnderworldRoster1500();   // P421i: kouč 27.12.2026, U2
        if (normalized == "chaospact") return &getChaosPactRoster1500();     // P421i: kouč 27.12.2026, C4
    }
    if (tv >= 1200) {
        std::string lower = toLower(name);
        std::string normalized;
        for (char c : lower) {
            if (c != ' ' && c != '_' && c != '-') normalized += c;
        }
        if (normalized == "orc") return &getOrcRoster1200();
        if (normalized == "human") return &getHumanRoster1200();
        if (normalized == "dwarf") return &getDwarfRoster1200();
        // Nulová kontrola B2 -- viz komentář u getDwarfRoster1200NoWrestle().
        // `normalized` už zahodilo pomlčku, takže "dwarf-nw" sem dorazí jako "dwarfnw".
        if (normalized == "dwarfnw") return &getDwarfRoster1200NoWrestle();
        if (normalized == "skaven") return &getSkavenRoster1200();
        if (normalized == "woodelf") return &getWoodElfRoster1200();
        // 08.09.2026 P9c test variants (Tackle-vs-agility decorrelation) --
        // see getWoodElfRoster1200Agile()/getOrcRoster1200MightyBlow().
        if (normalized == "woodelfagile") return &getWoodElfRoster1200Agile();
        if (normalized == "orcmb") return &getOrcRoster1200MightyBlow();
    }
    return getRosterByName(name);
}

const TeamRoster* getRosterByName(const std::string& name) {
    std::string lower = toLower(name);

    // Remove spaces/underscores for flexible matching
    std::string normalized;
    for (char c : lower) {
        if (c != ' ' && c != '_' && c != '-') normalized += c;
    }

    if (normalized == "human") return &getHumanRoster();
    if (normalized == "orc") return &getOrcRoster();
    if (normalized == "skaven") return &getSkavenRoster();
    if (normalized == "dwarf") return &getDwarfRoster();
    if (normalized == "woodelf") return &getWoodElfRoster();
    if (normalized == "chaos") return &getChaosRoster();
    if (normalized == "undead") return &getUndeadRoster();
    if (normalized == "lizardmen") return &getLizardmenRoster();
    if (normalized == "darkelf") return &getDarkElfRoster();
    if (normalized == "halfling") return &getHalflingRoster();
    if (normalized == "norse") return &getNorseRoster();
    if (normalized == "highelf") return &getHighElfRoster();
    if (normalized == "vampire") return &getVampireRoster();
    if (normalized == "amazon") return &getAmazonRoster();
    if (normalized == "necromantic") return &getNecromanticRoster();
    if (normalized == "bretonnian") return &getBretonianRoster();
    if (normalized == "khemri") return &getKhemriRoster();
    if (normalized == "goblin") return &getGoblinRoster();
    if (normalized == "chaosdwarf") return &getChaosDwarfRoster();
    if (normalized == "ogre") return &getOgreRoster();
    if (normalized == "nurgle") return &getNurgleRoster();
    if (normalized == "proelf") return &getProElfRoster();
    if (normalized == "slann") return &getSlannRoster();
    if (normalized == "underworld") return &getUnderworldRoster();
    if (normalized == "khorne") return &getKhorneRoster();
    if (normalized == "chaospact") return &getChaosPactRoster();

    return nullptr;
}

bool isStakesTarget(const TeamRoster& roster) {
    const std::string name = roster.name;
    for (const char* r : {"Khemri", "Necromantic", "Undead", "Vampire"})
        if (name.rfind(r, 0) == 0) return true;
    return false;
}

int masterChefCost(const TeamRoster& roster) {
    if (!roster.masterChef) return 0;
    return std::string(roster.name).rfind("Halfling", 0) == 0 ? 100 : 300;
}

} // namespace bb
