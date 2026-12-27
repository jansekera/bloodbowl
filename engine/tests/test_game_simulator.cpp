#include <gtest/gtest.h>
#include "bb/game_simulator.h"
#include "bb/kickoff_handler.h"
#include "bb/roster.h"
#include "bb/policies.h"
#include "bb/dice.h"
#include "bb/coach_choice.h"
#include "bb/helpers.h"
#include <set>

using namespace bb;

TEST(GameSimulator, SetupPlaces11PlayersPerSide) {
    GameState state;
    setupHalf(state, getHumanRoster(), getHumanRoster());

    int homeOnPitch = 0, awayOnPitch = 0;
    state.forEachPlayer(TeamSide::HOME, [&](const Player& p) {
        if (p.isOnPitch()) homeOnPitch++;
    });
    state.forEachPlayer(TeamSide::AWAY, [&](const Player& p) {
        if (p.isOnPitch()) awayOnPitch++;
    });

    EXPECT_EQ(homeOnPitch, 11);
    EXPECT_EQ(awayOnPitch, 11);
}

TEST(GameSimulator, SetupPositionsAreValid) {
    GameState state;
    setupHalf(state, getHumanRoster(), getHumanRoster());

    std::set<std::pair<int,int>> positions;

    for (auto& p : state.players) {
        if (!p.isOnPitch()) continue;

        // Position should be on pitch
        EXPECT_TRUE(p.position.isOnPitch())
            << "Player " << p.id << " at (" << (int)p.position.x
            << "," << (int)p.position.y << ") is off pitch";

        // No overlapping positions
        auto pos = std::make_pair((int)p.position.x, (int)p.position.y);
        EXPECT_EQ(positions.count(pos), 0u)
            << "Duplicate position at (" << pos.first << "," << pos.second << ")";
        positions.insert(pos);
    }

    // Should have exactly 22 unique positions
    EXPECT_EQ(positions.size(), 22u);
}

TEST(GameSimulator, SetupHomeFacingRight) {
    GameState state;
    setupHalf(state, getHumanRoster(), getHumanRoster());

    // Home LOS should be at x=12
    bool foundHomeLOS = false;
    state.forEachOnPitch(TeamSide::HOME, [&](const Player& p) {
        if (p.position.x == 12) foundHomeLOS = true;
        // All home players should be on left half (x <= 12)
        EXPECT_LE(p.position.x, 12)
            << "Home player " << p.id << " at x=" << (int)p.position.x;
    });
    EXPECT_TRUE(foundHomeLOS);

    // Away LOS should be at x=13
    bool foundAwayLOS = false;
    state.forEachOnPitch(TeamSide::AWAY, [&](const Player& p) {
        if (p.position.x == 13) foundAwayLOS = true;
        // All away players should be on right half (x >= 13)
        EXPECT_GE(p.position.x, 13)
            << "Away player " << p.id << " at x=" << (int)p.position.x;
    });
    EXPECT_TRUE(foundAwayLOS);
}

// P163 (19.11.2026): kdo se rozestavil jako kopající, ten kope — „The team that sets up first is called the kicking
// team, because they will kick-off the ball“ (ř. 305-307). Výkop (`resolveKickoff`) bere přijímající jako
// opponent(state.kickingTeam), takže rozestavení musí pole nastavit samo. Dřív ho setupHalf/setupDrive nenastavovaly
// a každý volající (tři vazby v bb_module.cpp, simulateGame) to musel udělat ručně; kdo zapomněl, rozestavil
// „kope HOME“ a míč kopl AWAY (P163, měření klece 07.10.).
TEST(GameSimulator, P163SetupSetsTheKickingTeam) {
    for (const TeamSide kick : {TeamSide::HOME, TeamSide::AWAY}) {
        GameState half;
        half.kickingTeam = opponent(kick);
        setupHalf(half, getHumanRoster(), getHumanRoster(), kick);
        EXPECT_EQ(half.kickingTeam, kick) << "setupHalf";

        GameState drive;
        drive.kickingTeam = opponent(kick);
        setupDrive(drive, getHumanRoster(), getHumanRoster(), kick);
        EXPECT_EQ(drive.kickingTeam, kick) << "setupDrive";
    }
}

TEST(GameSimulator, RandomVsRandomCompletes) {
    DiceRoller dice(42);
    auto homePolicy = [&dice](const GameState& s) { return randomPolicy(s, dice); };
    auto awayPolicy = [&dice](const GameState& s) { return randomPolicy(s, dice); };

    GameResult result = simulateGame(getHumanRoster(), getHumanRoster(),
                                      homePolicy, awayPolicy, dice);

    // Game should complete with valid scores
    EXPECT_GE(result.homeScore, 0);
    EXPECT_GE(result.awayScore, 0);
    EXPECT_GT(result.totalActions, 0);
    EXPECT_LE(result.totalActions, 5000);
}

TEST(GameSimulator, MaxActionsLimitWorks) {
    // The game loop should stop at 5000 actions max
    DiceRoller dice(123);
    auto homePolicy = [&dice](const GameState& s) { return randomPolicy(s, dice); };
    auto awayPolicy = [&dice](const GameState& s) { return randomPolicy(s, dice); };

    GameResult result = simulateGame(getHumanRoster(), getHumanRoster(),
                                      homePolicy, awayPolicy, dice);

    EXPECT_LE(result.totalActions, 5000);
}

TEST(GameSimulator, DifferentRostersWork) {
    DiceRoller dice(99);
    auto homePolicy = [&dice](const GameState& s) { return randomPolicy(s, dice); };
    auto awayPolicy = [&dice](const GameState& s) { return randomPolicy(s, dice); };

    GameResult result = simulateGame(getOrcRoster(), getSkavenRoster(),
                                      homePolicy, awayPolicy, dice);

    EXPECT_GE(result.homeScore, 0);
    EXPECT_GE(result.awayScore, 0);
    EXPECT_GT(result.totalActions, 0);
}

TEST(GameSimulator, AllRostersSimulate) {
    // Test that all 26 rosters can run a complete game without crashing
    const char* rosterNames[] = {
        "human", "orc", "skaven", "dwarf", "wood-elf", "chaos",
        "undead", "lizardmen", "dark-elf", "halfling", "norse", "high-elf",
        "vampire", "amazon", "necromantic", "bretonnian", "khemri", "goblin",
        "chaos-dwarf", "ogre", "nurgle", "pro-elf", "slann", "underworld",
        "khorne", "chaos-pact"
    };

    for (const auto& name : rosterNames) {
        const TeamRoster* roster = getRosterByName(name);
        ASSERT_NE(roster, nullptr) << "Roster not found: " << name;

        DiceRoller dice(42);
        auto policy = [&dice](const GameState& s) { return randomPolicy(s, dice); };

        GameResult result = simulateGame(*roster, getHumanRoster(), policy, policy, dice);

        EXPECT_GE(result.homeScore, 0) << "Failed for roster: " << name;
        EXPECT_GE(result.awayScore, 0) << "Failed for roster: " << name;
        EXPECT_GT(result.totalActions, 0) << "Failed for roster: " << name;
    }
}

TEST(GameSimulator, GetRosterByNameWorks) {
    EXPECT_NE(getRosterByName("human"), nullptr);
    EXPECT_NE(getRosterByName("orc"), nullptr);
    EXPECT_NE(getRosterByName("chaos-pact"), nullptr);
    EXPECT_NE(getRosterByName("wood-elf"), nullptr);
    EXPECT_NE(getRosterByName("CHAOS_DWARF"), nullptr);  // case insensitive
    EXPECT_EQ(getRosterByName("invalid"), nullptr);
}

TEST(GameSimulator, AllRostersHaveValidPositionals) {
    const char* names[] = {
        "human", "orc", "skaven", "dwarf", "wood-elf", "chaos",
        "undead", "lizardmen", "dark-elf", "halfling", "norse", "high-elf",
        "vampire", "amazon", "necromantic", "bretonnian", "khemri", "goblin",
        "chaos-dwarf", "ogre", "nurgle", "pro-elf", "slann", "underworld",
        "khorne", "chaos-pact"
    };

    for (const auto& name : names) {
        const TeamRoster* r = getRosterByName(name);
        ASSERT_NE(r, nullptr) << name;
        EXPECT_GT(r->positionalCount, 0) << name;
        EXPECT_LE(r->positionalCount, 8) << name;
        EXPECT_GT(r->rerollCost, 0) << name;

        // First positional should have quantity >= 11 to fill a team
        // (some teams have lineman qty < 16 but enough to fill)
        int totalQty = 0;
        for (int i = 0; i < r->positionalCount; i++) {
            totalQty += r->positionals[i].quantity;
        }
        EXPECT_GE(totalQty, 11) << "Not enough total positional slots for: " << name;
    }
}

// --- Defensive Formation Tests ---

TEST(GameSimulator, DefensiveFormation3OnLOS) {
    GameState state;
    state.kickingTeam = TeamSide::AWAY;
    setupHalf(state, getHumanRoster(), getHumanRoster(), TeamSide::AWAY);

    // Away is kicking → away uses defensive formation → only 3 on LOS (x=13)
    int awayOnLOS = 0;
    state.forEachOnPitch(TeamSide::AWAY, [&](const Player& p) {
        if (p.position.x == 13) awayOnLOS++;
    });
    EXPECT_EQ(awayOnLOS, 3);
}

TEST(GameSimulator, OffensiveFormation4OnLOS) {
    GameState state;
    state.kickingTeam = TeamSide::AWAY;
    setupHalf(state, getHumanRoster(), getHumanRoster(), TeamSide::AWAY);

    // Home is receiving → standard formation → 4 on LOS (x=12)
    int homeOnLOS = 0;
    state.forEachOnPitch(TeamSide::HOME, [&](const Player& p) {
        if (p.position.x == 12) homeOnLOS++;
    });
    EXPECT_EQ(homeOnLOS, 4);
}

TEST(GameSimulator, DefensiveFormation2DeepColumns) {
    GameState state;
    setupHalf(state, getHumanRoster(), getHumanRoster(), TeamSide::AWAY);

    // Away kicking → 2-deep columns: 3 at x=14 (fronts) + 3 at x=15 (backs)
    int awayFronts = 0, awayBacks = 0;
    state.forEachOnPitch(TeamSide::AWAY, [&](const Player& p) {
        if (p.position.x == 14) awayFronts++;
        if (p.position.x == 15) awayBacks++;
    });
    EXPECT_EQ(awayFronts, 3);
    EXPECT_EQ(awayBacks, 3);
}

TEST(GameSimulator, DefensiveFormationDeepSafeties) {
    GameState state;
    setupHalf(state, getHumanRoster(), getHumanRoster(), TeamSide::AWAY);

    // Away kicking → 2 deep safeties at x=18, y=5 and y=9
    int safetyCount = 0;
    state.forEachOnPitch(TeamSide::AWAY, [&](const Player& p) {
        if (p.position.x == 18) safetyCount++;
    });
    EXPECT_EQ(safetyCount, 2);
}

// P407a (23.12.2026): Kick jen hráč, který ho v soupisce má (ř. 8205-8213) — dřív ho rozestavení přidávalo nejhlubšímu
//   hráči kopajících zadarmo (test `KickSkillOnDeepSafety` to vyžadoval). Lidská soupiska Kick nemá ⇒ nikdo, ani po
//   druhém rozestavení (drive po TD). Pozitivní kontrola: hráč s Kick v soupisce ho na hřišti má.
TEST(GameSimulator, P407KickOnlyForPlayersWhoHaveIt) {
    GameState state;
    setupHalf(state, getHumanRoster(), getHumanRoster(), TeamSide::AWAY);
    int kickCount = 0;
    state.forEachPlayer(TeamSide::AWAY, [&](const Player& p) { kickCount += p.hasSkill(SkillName::Kick); });
    EXPECT_EQ(kickCount, 0) << "nikdo ho nezaplatil";
    setupDrive(state, getHumanRoster(), getHumanRoster(), TeamSide::AWAY);
    kickCount = 0;
    state.forEachPlayer(TeamSide::AWAY, [&](const Player& p) { kickCount += p.hasSkill(SkillName::Kick); });
    EXPECT_EQ(kickCount, 0) << "ani po dalším rozestavení";

    TeamRoster withKick = getHumanRoster();
    withKick.positionals[0].skills.add(SkillName::Kick);
    GameState s2;
    setupHalf(s2, withKick, getHumanRoster(), TeamSide::HOME);
    kickCount = 0;
    s2.forEachPlayer(TeamSide::HOME, [&](const Player& p) { kickCount += p.hasSkill(SkillName::Kick); });
    EXPECT_GT(kickCount, 0) << "pozitivní kontrola: ze soupisky ano (řádek 0 = výplň a lavička)";
}

// P407a (23.12.2026): rozestavení Kick zdarma nedává; testy výkopu, které s ním počítaly, ho dávají nejhlubšímu hráči
//   kopajících hostů výslovně (týž výběr jako zrušený kód v game_simulator.cpp).
static void giveKickToDeepestAway(GameState& state) {
    int best = -1, depth = -1;
    state.forEachOnPitch(TeamSide::AWAY, [&](const Player& p) {
        if (std::abs(p.position.x - 13) > depth) { depth = std::abs(p.position.x - 13); best = p.id; }
    });
    state.getPlayer(best).skills.add(SkillName::Kick);
}

TEST(GameSimulator, KickSkillHalvesScatter) {
    // Kick, BB2016 ř. 8211-8213: „you may choose to halve the number of squares that the ball
    // scatters on kick-off, rounding any fractions down (i.e., 1 = 0, 2-3 = 1, 4-5 = 2, 6 = 3)“.
    // AWAY kope na (3,7); D6 = 5 → 2 pole na západ = (1,7), prázdné ⇒ odraz na východ (2,7).
    // Bez půlení by míč uletěl na x = -2 (touchback).
    GameState state;
    state.kickingTeam = TeamSide::AWAY;
    setupHalf(state, getHumanRoster(), getHumanRoster(), TeamSide::AWAY);
    for (auto& p : state.players) p.skills.remove(SkillName::KickOffReturn);   // nikdo se nehne
    giveKickToDeepestAway(state);   // P407a: Kick už rozestavení nedává zdarma

    bool hasKick = false;
    state.forEachOnPitch(TeamSide::AWAY, [&](const Player& p) {
        if (p.hasSkill(SkillName::Kick)) hasKick = true;
    });
    ASSERT_TRUE(hasKick);

    FixedDiceRoller dice({5, 7, 1, 1, 3});       // vzdálenost, směr, tabulka Get the Ref, odraz
    setManualKickTarget({3, 7});   // P407c: mechanika na cíli (3,7); AI s Kick míří od P407c na 5
    resolveKickoff(state, dice, nullptr);
    EXPECT_FALSE(state.ball.isHeld);
    EXPECT_EQ(state.ball.position, (Position{2, 7}));
}

TEST(GameSimulator, DefensiveFormationNoOverlaps) {
    GameState state;
    setupHalf(state, getHumanRoster(), getHumanRoster(), TeamSide::AWAY);

    std::set<std::pair<int,int>> positions;
    for (auto& p : state.players) {
        if (!p.isOnPitch()) continue;
        auto pos = std::make_pair((int)p.position.x, (int)p.position.y);
        EXPECT_EQ(positions.count(pos), 0u)
            << "Duplicate position at (" << pos.first << "," << pos.second << ")";
        positions.insert(pos);
    }
    EXPECT_EQ(positions.size(), 22u);
}

TEST(GameSimulator, BackwardCompatDefault) {
    // setupHalf without kickingTeam param should still work (default = AWAY kicking)
    GameState state;
    setupHalf(state, getHumanRoster(), getHumanRoster());

    int homeOnPitch = 0, awayOnPitch = 0;
    state.forEachPlayer(TeamSide::HOME, [&](const Player& p) {
        if (p.isOnPitch()) homeOnPitch++;
    });
    state.forEachPlayer(TeamSide::AWAY, [&](const Player& p) {
        if (p.isOnPitch()) awayOnPitch++;
    });

    EXPECT_EQ(homeOnPitch, 11);
    EXPECT_EQ(awayOnPitch, 11);

    // With default (AWAY kicking), away should use defensive formation = 3 on LOS
    int awayOnLOS = 0;
    state.forEachOnPitch(TeamSide::AWAY, [&](const Player& p) {
        if (p.position.x == 13) awayOnLOS++;
    });
    EXPECT_EQ(awayOnLOS, 3);
}

TEST(GameSimulator, HomeKickingUsesDefensiveFormation) {
    GameState state;
    setupHalf(state, getHumanRoster(), getHumanRoster(), TeamSide::HOME);

    // Home is kicking → home uses defensive formation → 3 on LOS (x=12)
    int homeOnLOS = 0;
    state.forEachOnPitch(TeamSide::HOME, [&](const Player& p) {
        if (p.position.x == 12) homeOnLOS++;
    });
    EXPECT_EQ(homeOnLOS, 3);

    // Away is receiving → deep receiver formation → 4 on LOS (x=13)
    int awayOnLOS = 0;
    state.forEachOnPitch(TeamSide::AWAY, [&](const Player& p) {
        if (p.position.x == 13) awayOnLOS++;
    });
    EXPECT_EQ(awayOnLOS, 4);
}

// --- Roster-Aware Kickoff (Vrstva 3) Tests ---

TEST(GameSimulator, RosterSpeedClassification) {
    EXPECT_EQ(classifyRosterSpeed(getSkavenRoster()), RosterSpeed::FAST);    // 7.64
    EXPECT_EQ(classifyRosterSpeed(getWoodElfRoster()), RosterSpeed::FAST);  // 7.09
    // P321 (23.11.2026): High Elf Blitzers 0-2 podle rules_bb2016.txt ř. 8849 (dřív 0-4) ⇒
    // 4×8 + 2×6 + 2×7 + 3×6 = 76 / 11 = 6.91 ≤ 7.0 ⇒ MIXED (dřív 7.09 FAST)
    EXPECT_EQ(classifyRosterSpeed(getHighElfRoster()), RosterSpeed::MIXED); // 6.91
    EXPECT_EQ(classifyRosterSpeed(getDwarfRoster()), RosterSpeed::SLOW);    // 4.73
    EXPECT_EQ(classifyRosterSpeed(getHalflingRoster()), RosterSpeed::SLOW); // 4.45
    EXPECT_EQ(classifyRosterSpeed(getNurgleRoster()), RosterSpeed::SLOW);   // 4.91
    EXPECT_EQ(classifyRosterSpeed(getKhemriRoster()), RosterSpeed::SLOW);   // 4.64
    EXPECT_EQ(classifyRosterSpeed(getHumanRoster()), RosterSpeed::MIXED);   // 7.00
    EXPECT_EQ(classifyRosterSpeed(getOrcRoster()), RosterSpeed::MIXED);     // 5.09
    EXPECT_EQ(classifyRosterSpeed(getLizardmenRoster()), RosterSpeed::MIXED); // 6.73
    EXPECT_EQ(classifyRosterSpeed(getChaosRoster()), RosterSpeed::MIXED);   // 5.55
}

TEST(GameSimulator, PressureFormationVsFastTeam) {
    GameState state;
    // AWAY kicking vs Skaven (HOME=Skaven receiving, AWAY=Human kicking)
    // But we need kicking team to face fast receiver.
    // HOME receives (Skaven=FAST), AWAY kicks
    setupHalf(state, getSkavenRoster(), getHumanRoster(), TeamSide::AWAY);

    EXPECT_EQ(state.receiverSpeed, RosterSpeed::FAST);

    // AWAY kicking → pressure formation: 3 on LOS
    int awayOnLOS = 0;
    state.forEachOnPitch(TeamSide::AWAY, [&](const Player& p) {
        if (p.position.x == 13) awayOnLOS++;
    });
    EXPECT_EQ(awayOnLOS, 3);

    // 4 contain line at x=14
    int awayContain = 0;
    state.forEachOnPitch(TeamSide::AWAY, [&](const Player& p) {
        if (p.position.x == 14) awayContain++;
    });
    EXPECT_EQ(awayContain, 4);

    // 3 second row at x=15
    int awaySecond = 0;
    state.forEachOnPitch(TeamSide::AWAY, [&](const Player& p) {
        if (p.position.x == 15) awaySecond++;
    });
    EXPECT_EQ(awaySecond, 3);

    // 1 sweeper at x=17
    int awaySweeper = 0;
    state.forEachOnPitch(TeamSide::AWAY, [&](const Player& p) {
        if (p.position.x == 17) awaySweeper++;
    });
    EXPECT_EQ(awaySweeper, 1);
}

TEST(GameSimulator, DeepColumnsVsSlowTeam) {
    GameState state;
    // HOME=Dwarf (SLOW), AWAY kicks
    setupHalf(state, getDwarfRoster(), getHumanRoster(), TeamSide::AWAY);

    EXPECT_EQ(state.receiverSpeed, RosterSpeed::SLOW);

    // AWAY kicking → 2-deep columns (unchanged)
    int awayOnLOS = 0;
    state.forEachOnPitch(TeamSide::AWAY, [&](const Player& p) {
        if (p.position.x == 13) awayOnLOS++;
    });
    EXPECT_EQ(awayOnLOS, 3);

    // Column fronts at x=14
    int awayFronts = 0;
    state.forEachOnPitch(TeamSide::AWAY, [&](const Player& p) {
        if (p.position.x == 14) awayFronts++;
    });
    EXPECT_EQ(awayFronts, 3);

    // Deep safeties at x=18
    int awaySafeties = 0;
    state.forEachOnPitch(TeamSide::AWAY, [&](const Player& p) {
        if (p.position.x == 18) awaySafeties++;
    });
    EXPECT_EQ(awaySafeties, 2);
}

TEST(GameSimulator, DeepReceiverFormation) {
    GameState state;
    // HOME receives (Human=MIXED), AWAY kicks
    setupHalf(state, getHumanRoster(), getHumanRoster(), TeamSide::AWAY);

    // HOME receiving → deep receiver formation → 4 on LOS (x=12)
    int homeOnLOS = 0;
    state.forEachOnPitch(TeamSide::HOME, [&](const Player& p) {
        if (p.position.x == 12) homeOnLOS++;
    });
    EXPECT_EQ(homeOnLOS, 4);

    // 1 deep receiver at x=7
    int homeDeep = 0;
    state.forEachOnPitch(TeamSide::HOME, [&](const Player& p) {
        if (p.position.x == 7) homeDeep++;
    });
    EXPECT_EQ(homeDeep, 1);

    // 2 mid backfield at x=9
    int homeMid = 0;
    state.forEachOnPitch(TeamSide::HOME, [&](const Player& p) {
        if (p.position.x == 9) homeMid++;
    });
    EXPECT_EQ(homeMid, 2);
}

TEST(GameSimulator, ShortKickVsFastTeam) {
    // When receiver is FAST, kick target should be x=18 (HOME kicks) or x=7 (AWAY kicks)
    GameState state;
    state.kickingTeam = TeamSide::AWAY;
    // HOME=Skaven (FAST), AWAY kicks
    setupHalf(state, getSkavenRoster(), getHumanRoster(), TeamSide::AWAY);

    EXPECT_EQ(state.receiverSpeed, RosterSpeed::FAST);

    // Krátký kop na (7,7): D6 = 1 se Kick = 0 polí; tam stojí hloubkový hráč a chytá (D6 = 6).
    for (auto& p : state.players) p.skills.remove(SkillName::KickOffReturn);
    giveKickToDeepestAway(state);   // P407a
    FixedDiceRoller dice({1, 1, 1, 1, 6});
    resolveKickoff(state, dice, nullptr);
    EXPECT_TRUE(state.ball.isHeld);
    EXPECT_EQ(state.ball.position, (Position{7, 7}));
}

TEST(GameSimulator, DeepKickVsSlowTeam) {
    // When receiver is SLOW, kick target stays deep (x=22/3)
    GameState state;
    state.kickingTeam = TeamSide::AWAY;
    // HOME=Dwarf (SLOW), AWAY kicks
    setupHalf(state, getDwarfRoster(), getHumanRoster(), TeamSide::AWAY);

    EXPECT_EQ(state.receiverSpeed, RosterSpeed::SLOW);

    // Hluboký kop na (3,7): D6 = 1 se Kick = 0 polí; prázdné pole ⇒ odraz na východ (4,7).
    for (auto& p : state.players) p.skills.remove(SkillName::KickOffReturn);
    giveKickToDeepestAway(state);   // P407a
    FixedDiceRoller dice({1, 1, 1, 1, 3});
    setManualKickTarget({3, 7});   // P407c: mechanika na cíli (3,7); AI s Kick míří od P407c na 5
    resolveKickoff(state, dice, nullptr);
    EXPECT_EQ(state.ball.position, (Position{4, 7}));
}

TEST(GameSimulator, PressureFormationNoOverlaps) {
    // Pressure formation + deep receiver: no duplicate positions
    GameState state;
    setupHalf(state, getSkavenRoster(), getHumanRoster(), TeamSide::AWAY);

    std::set<std::pair<int,int>> positions;
    for (auto& p : state.players) {
        if (!p.isOnPitch()) continue;
        auto pos = std::make_pair((int)p.position.x, (int)p.position.y);
        EXPECT_EQ(positions.count(pos), 0u)
            << "Duplicate position at (" << pos.first << "," << pos.second << ")";
        positions.insert(pos);
    }
    EXPECT_EQ(positions.size(), 22u);
}

// Leader (25.12.2026), ř. 8259-8268: „A team with one or more players with the Leader skill may take a single Leader
//   Re-roll counter and add it to their team re-rolls at the start of the game and at half time after any Master Chef
//   rolls. … the Leader re-roll may only be used so long as at least one player with the Leader skill is on the pitch -
//   even if they are Prone or Stunned!“ Leader přehoz se vede zvlášť (`leaderRerolls`). Lidé mají 3 přehozy; Leader
//   dostane Ogre (řádek 4, 1 hráč) nebo Throweři (řádek 2, 2 hráči).
static TeamRoster humanWithLeader(int row) {
    TeamRoster r = getHumanRoster();
    r.positionals[row].skills.add(SkillName::Leader);
    return r;
}
static int leaderCount(const GameState& s, TeamSide side) {
    int n = 0;
    s.forEachPlayer(side, [&](const Player& p) { n += p.hasSkill(SkillName::Leader); });
    return n;
}
static Player& theLeader(GameState& s, TeamSide side) {
    Player* found = nullptr;
    s.forEachPlayer(side, [&](Player& p) { if (!found && p.hasSkill(SkillName::Leader)) found = &p; });
    return *found;
}
// Druhý poločas: Leader hráči napřed nastaví stav (KO zůstane v KO — bez kostek se návrat nehází).
static GameState secondHalfWithLeaderState(const TeamRoster& home, PlayerState st) {
    GameState s;
    s.half = 1;
    setupHalf(s, home, getHumanRoster(), TeamSide::AWAY);
    s.forEachPlayer(TeamSide::HOME, [&](Player& p) {
        if (p.hasSkill(SkillName::Leader)) { p.setState(st); p.position = {-1, -1}; }
    });
    s.half = 2;
    setupHalf(s, home, getHumanRoster(), TeamSide::HOME);
    return s;
}

TEST(GameSimulator, LeaderRerollAtStartOfGame) {
    const TeamRoster leader = humanWithLeader(4);
    GameState s;
    s.half = 1;
    setupHalf(s, leader, getHumanRoster(), TeamSide::AWAY);
    ASSERT_EQ(leaderCount(s, TeamSide::HOME), 1);
    EXPECT_EQ(s.homeTeam.rerolls, 3) << "běžné ze soupisky beze změny";
    EXPECT_EQ(s.homeTeam.leaderRerolls, 1) << "+ Leader přehoz zvlášť";
    EXPECT_EQ(s.awayTeam.leaderRerolls, 0) << "soupeř bez Leadera nic";
    EXPECT_EQ(s.awayTeam.rerolls, 3);
    GameState m;   // zrcadlo: Leader u hostů
    setupHalf(m, getHumanRoster(), leader, TeamSide::HOME);
    EXPECT_EQ(m.homeTeam.leaderRerolls, 0);
    EXPECT_EQ(m.awayTeam.leaderRerolls, 1);
    EXPECT_EQ(m.awayTeam.rerolls, 3);
}

TEST(GameSimulator, LeaderRerollIsASingleCounterEachHalf) {
    // O poločase se Leader přehoz dává znovu, ale je to „a single … counter“: nevyužitý z 1. poločasu nepřibývá (1, ne 2),
    //   využitý se vrací (0 → 1).
    const TeamRoster leader = humanWithLeader(4);
    GameState s;
    s.half = 1;
    setupHalf(s, leader, getHumanRoster(), TeamSide::AWAY);
    s.half = 2;
    setupHalf(s, leader, getHumanRoster(), TeamSide::HOME);
    EXPECT_EQ(s.homeTeam.leaderRerolls, 1);
    EXPECT_EQ(s.homeTeam.rerolls, 3);
    s.homeTeam.leaderRerolls = 0;
    s.homeTeam.rerolls = 0;
    setupHalf(s, leader, getHumanRoster(), TeamSide::AWAY);
    EXPECT_EQ(s.homeTeam.leaderRerolls, 1);
    EXPECT_EQ(s.homeTeam.rerolls, 3);
}

TEST(GameSimulator, LeaderTwoLeadersStillOneReroll) {
    const TeamRoster two = humanWithLeader(2);
    GameState s;
    setupHalf(s, two, getHumanRoster(), TeamSide::AWAY);
    ASSERT_EQ(leaderCount(s, TeamSide::HOME), 2);
    EXPECT_EQ(s.homeTeam.leaderRerolls, 1) << "„a single Leader Re-roll“";
    EXPECT_EQ(usableTeamRerolls(s, TeamSide::HOME), 4);
}

TEST(GameSimulator, LeaderNotGrantedAfterTouchdownRestart) {
    const TeamRoster leader = humanWithLeader(4);
    GameState s;
    setupHalf(s, leader, getHumanRoster(), TeamSide::AWAY);
    s.homeTeam.leaderRerolls = 0;
    setupDrive(s, leader, getHumanRoster(), TeamSide::HOME);
    EXPECT_EQ(s.homeTeam.leaderRerolls, 0) << "jen začátek zápasu a poločas";
}

TEST(GameSimulator, LeaderAtHalfTimeByPlayerState) {
    // KO se může vrátit (ř. 1007-1012) ⇒ přehoz ano (jako PHP). Zraněný, mrtvý a vyloučený se do zápasu nevrátí, přehoz
    //   by nesměl použít (ř. 8264-8266) ⇒ ne.
    const TeamRoster leader = humanWithLeader(4);
    EXPECT_EQ(secondHalfWithLeaderState(leader, PlayerState::KO).homeTeam.leaderRerolls, 1);
    EXPECT_EQ(secondHalfWithLeaderState(leader, PlayerState::OFF_PITCH).homeTeam.leaderRerolls, 1);
    EXPECT_EQ(secondHalfWithLeaderState(leader, PlayerState::INJURED).homeTeam.leaderRerolls, 0);
    EXPECT_EQ(secondHalfWithLeaderState(leader, PlayerState::DEAD).homeTeam.leaderRerolls, 0);
    EXPECT_EQ(secondHalfWithLeaderState(leader, PlayerState::EJECTED).homeTeam.leaderRerolls, 0);
    EXPECT_EQ(secondHalfWithLeaderState(leader, PlayerState::INJURED).homeTeam.rerolls, 3) << "běžné beze změny";
    // dva Leadeři, jeden zraněný: druhý přehoz dá
    GameState s;
    setupHalf(s, humanWithLeader(2), getHumanRoster(), TeamSide::AWAY);
    Player& first = theLeader(s, TeamSide::HOME);
    first.setState(PlayerState::INJURED);
    first.position = {-1, -1};
    s.half = 2;
    setupHalf(s, humanWithLeader(2), getHumanRoster(), TeamSide::HOME);
    EXPECT_EQ(s.homeTeam.leaderRerolls, 1);
}

TEST(GameSimulator, LeaderRerollUsableOnlyWithALeaderOnThePitch) {
    GameState s;
    setupHalf(s, humanWithLeader(4), getHumanRoster(), TeamSide::AWAY);
    Player& ogre = theLeader(s, TeamSide::HOME);
    ASSERT_TRUE(ogre.isOnPitch());
    const Position at = ogre.position;
    EXPECT_EQ(usableTeamRerolls(s, TeamSide::HOME), 4);
    ogre.setState(PlayerState::PRONE);
    EXPECT_EQ(usableTeamRerolls(s, TeamSide::HOME), 4) << "„even if they are Prone“";
    ogre.setState(PlayerState::STUNNED);
    EXPECT_EQ(usableTeamRerolls(s, TeamSide::HOME), 4) << "„or Stunned“";
    for (PlayerState out : {PlayerState::KO, PlayerState::INJURED, PlayerState::EJECTED, PlayerState::OFF_PITCH}) {
        ogre.setState(out);
        ogre.position = {-1, -1};
        EXPECT_EQ(usableTeamRerolls(s, TeamSide::HOME), 3) << "mimo hřiště: Leader přehoz nejde použít";
        EXPECT_EQ(s.homeTeam.leaderRerolls, 1) << "… ale zůstává";
    }
    // jen Leader přehoz, Leader mimo hřiště ⇒ přehoz není; vrátí se na hřiště ⇒ je
    s.homeTeam.rerolls = 0;
    EXPECT_FALSE(canUseTeamReroll(s, TeamSide::HOME));
    ogre.setState(PlayerState::STANDING);
    ogre.position = at;
    EXPECT_TRUE(canUseTeamReroll(s, TeamSide::HOME)) << "vrátil se ⇒ přehoz zase jde použít";
    // nejvýš jeden týmový přehoz za kolo platí i pro Leader přehoz (ř. 8263-8264 „with all the same restrictions“)
    s.homeTeam.rerollUsedThisTurn = true;
    EXPECT_FALSE(canUseTeamReroll(s, TeamSide::HOME));
}

TEST(GameSimulator, LeaderRerollIsSpentFirstWhileUsable) {
    // Uživatel 25.12.2026: „leader rr se vypotřebuje první pokud je možnost – ať se zbytečně nezvyšuje nebezpečí, že
    //   později leader už nebude na hřišti“. Tým s 1 běžným + 1 Leader přehozem:
    {
        GameState u;
        setupHalf(u, humanWithLeader(4), getHumanRoster(), TeamSide::AWAY);
        u.homeTeam.rerolls = 1;
        consumeTeamReroll(u, TeamSide::HOME);
        EXPECT_EQ(u.homeTeam.leaderRerolls, 0) << "Leader na hřišti ⇒ napřed Leader přehoz";
        EXPECT_EQ(u.homeTeam.rerolls, 1) << "… běžný zbývá";
        GameState v;
        setupHalf(v, humanWithLeader(4), getHumanRoster(), TeamSide::AWAY);
        v.homeTeam.rerolls = 1;
        Player& o = theLeader(v, TeamSide::HOME);
        o.setState(PlayerState::KO);
        o.position = {-1, -1};
        consumeTeamReroll(v, TeamSide::HOME);
        EXPECT_EQ(v.homeTeam.rerolls, 0) << "Leader mimo hřiště ⇒ běžný";
        EXPECT_EQ(v.homeTeam.leaderRerolls, 1) << "… Leader přehoz zůstane";
    }
    GameState s;
    setupHalf(s, humanWithLeader(4), getHumanRoster(), TeamSide::AWAY);
    consumeTeamReroll(s, TeamSide::HOME);
    EXPECT_EQ(s.homeTeam.leaderRerolls, 0) << "s Leaderem na hřišti napřed Leader přehoz";
    EXPECT_EQ(s.homeTeam.rerolls, 3);
    EXPECT_TRUE(s.homeTeam.rerollUsedThisTurn);
    GameState t;
    setupHalf(t, humanWithLeader(4), getHumanRoster(), TeamSide::AWAY);
    Player& ogre = theLeader(t, TeamSide::HOME);
    ogre.setState(PlayerState::KO);
    ogre.position = {-1, -1};
    consumeTeamReroll(t, TeamSide::HOME);
    EXPECT_EQ(t.homeTeam.leaderRerolls, 1) << "Leader mimo hřiště: Leader přehoz zůstává";
    EXPECT_EQ(t.homeTeam.rerolls, 2) << "… a jde běžný";
}

TEST(GameSimulator, LeaderCounterCountsHalvesAndUse) {
    long c[4];
    takeLeaderRerolls(c);   // vynulovat
    GameState s;
    setupHalf(s, humanWithLeader(4), getHumanRoster(), TeamSide::AWAY);
    takeLeaderRerolls(c);
    EXPECT_EQ(c[0], 1);
    EXPECT_EQ(c[2], 0);
    // 4 celé hry: hosté bez Leadera 0; „využito“ 1..poločasů (greedy přehozy utrácí, Leader přehoz napřed)
    for (uint32_t seed = 5; seed < 9; ++seed) {
        DiceRoller dice(seed);
        simulateGame(humanWithLeader(4), getHumanRoster(),
                     [&](const GameState& st) { return greedyPolicy(st, dice); },
                     [&](const GameState& st) { return greedyPolicy(st, dice); }, dice);
    }
    takeLeaderRerolls(c);
    // začátek každé hry vždy (4); o poločase jen když Ogre není zraněný/mrtvý/vyloučený ⇒ 4..8
    EXPECT_GE(c[0], 4);
    EXPECT_LE(c[0], 8);
    EXPECT_GE(c[1], 1) << "pozitivní kontrola čítače využití";
    EXPECT_LE(c[1], c[0]);
    EXPECT_EQ(c[2], 0);
    EXPECT_EQ(c[3], 0);
}

TEST(GameSimulator, SetupDrivePreservesTurnClockAndRerolls) {
    // Regression test for project_bloodbowl_audit_findings_20260703 finding 2:
    // a post-touchdown drive restart must NOT grant either team a fresh
    // 8-turn half or a fresh reroll pool -- only setupHalf (true half
    // boundaries) may do that.
    GameState state;
    setupHalf(state, getHumanRoster(), getHumanRoster(), TeamSide::AWAY);

    state.getTeamState(TeamSide::HOME).turnNumber = 5;
    state.getTeamState(TeamSide::AWAY).turnNumber = 4;
    state.getTeamState(TeamSide::HOME).rerolls = 1;
    state.getTeamState(TeamSide::AWAY).rerolls = 0;

    setupDrive(state, getHumanRoster(), getHumanRoster(), TeamSide::AWAY);

    EXPECT_EQ(state.getTeamState(TeamSide::HOME).turnNumber, 5);
    EXPECT_EQ(state.getTeamState(TeamSide::AWAY).turnNumber, 4);
    EXPECT_EQ(state.getTeamState(TeamSide::HOME).rerolls, 1);
    EXPECT_EQ(state.getTeamState(TeamSide::AWAY).rerolls, 0);

    // Players are still re-placed exactly like setupHalf
    int homeOnPitch = 0, awayOnPitch = 0;
    state.forEachPlayer(TeamSide::HOME, [&](const Player& p) {
        if (p.isOnPitch()) homeOnPitch++;
    });
    state.forEachPlayer(TeamSide::AWAY, [&](const Player& p) {
        if (p.isOnPitch()) awayOnPitch++;
    });
    EXPECT_EQ(homeOnPitch, 11);
    EXPECT_EQ(awayOnPitch, 11);

    // setupHalf (true half boundary), by contrast, DOES reset both
    setupHalf(state, getHumanRoster(), getHumanRoster(), TeamSide::AWAY);
    EXPECT_EQ(state.getTeamState(TeamSide::HOME).turnNumber, 0);
    EXPECT_EQ(state.getTeamState(TeamSide::AWAY).turnNumber, 0);
    EXPECT_EQ(state.getTeamState(TeamSide::HOME).rerolls, 3);
    EXPECT_EQ(state.getTeamState(TeamSide::AWAY).rerolls, 3);
}

// 2026-07-10: the test above passes even with the half-clock bug live, because
// it stops at setupDrive. The real post-touchdown path is setupDrive() followed
// immediately by a kickoff (game_simulator.cpp's doKickoff lambda), and BOTH
// kickoff implementations used to re-zero turnNumber for both teams -- undoing
// what setupDrive had just preserved and silently reviving the "every TD grants
// a fresh 8-turn clock" bug. These tests drive the real sequence.
TEST(GameSimulator, PostTouchdownKickoffPreservesTurnClock) {
    {
        GameState state;
        setupHalf(state, getHumanRoster(), getHumanRoster(), TeamSide::AWAY);

        // Mid-half state: HOME just scored on its 5th turn, so HOME kicks off.
        state.getTeamState(TeamSide::HOME).turnNumber = 5;
        state.getTeamState(TeamSide::AWAY).turnNumber = 4;
        state.kickingTeam = TeamSide::HOME;

        setupDrive(state, getHumanRoster(), getHumanRoster(), TeamSide::HOME);
        DiceRoller dice(7);
        resolveKickoff(state, dice, nullptr);

        // The kicking team's clock is untouched; the receiving team advances to
        // its next turn -- NOT back to turn 1.
        EXPECT_EQ(state.getTeamState(TeamSide::HOME).turnNumber, 5);
        EXPECT_EQ(state.getTeamState(TeamSide::AWAY).turnNumber, 5);
    }
}

TEST(GameSimulator, HalfBoundaryKickoffStillStartsAtTurnOne) {
    // The same ++ must still yield turn 1 at a true half boundary, where
    // setupHalf has already zeroed both clocks before the kickoff runs.
    {
        GameState state;
        setupHalf(state, getHumanRoster(), getHumanRoster(), TeamSide::AWAY);
        DiceRoller dice(7);
        resolveKickoff(state, dice, nullptr);

        EXPECT_EQ(state.getTeamState(TeamSide::HOME).turnNumber, 1);
        EXPECT_EQ(state.getTeamState(TeamSide::AWAY).turnNumber, 0);
    }
}

// Regression for the H2 kickoff bug (project_bloodbowl_h2_kickoff_bug_20260713):
// the half-time branch derived the H2 kicking team from whoever kicked the last
// H1 drive (opponent(state.kickingTeam)) instead of from the opening kickoff,
// so whenever HOME scored last in H1, HOME received the H2 ball again. Correct:
// the second half reverses the OPENING roles -- the H1 receiver (HOME, since
// the opening kick is fixed to AWAY) kicks the second half, always.
// This has to run through the simulate loops themselves: the buggy line lives
// inline in both game loops, not in any helper (same lesson as the half-clock
// fix above, which is why observation happens via the policy callbacks).
// NEGATIVE CONTROL: pre-fix, every game whose last H1 scorer was HOME records
// secondHalfKicker == AWAY and the EXPECT_EQ below fails.
TEST(GameSimulator, SecondHalfKickoffReversesOpeningRoles) {
    for (bool useLoggedVariant : {false, true}) {
        bool sawHomeScoredLastInH1 = false;
        int gamesReachingH2 = 0;

        for (uint32_t seed = 1; seed <= 60; ++seed) {
            DiceRoller dice(seed);
            DiceRoller policyDice(seed * 7919 + 1);

            int lastHome = 0, lastAway = 0;
            TeamSide lastH1Scorer = TeamSide::AWAY;
            bool anyH1Score = false;
            bool h2Seen = false;
            TeamSide h2Kicker = TeamSide::AWAY;
            // 24.08.2026: zahajujici kopajici uz NENI konstanta (los, BB2016
            // l. 304-307), takze si ho test musi precist, ne predpokladat.
            bool openingSeen = false;
            TeamSide openingKicker = TeamSide::AWAY;

            auto creditH1Scorer = [&](const GameState& s) {
                int h = s.getTeamState(TeamSide::HOME).score;
                int a = s.getTeamState(TeamSide::AWAY).score;
                if (h > lastHome) { lastH1Scorer = TeamSide::HOME; anyH1Score = true; }
                if (a > lastAway) { lastH1Scorer = TeamSide::AWAY; anyH1Score = true; }
                lastHome = h; lastAway = a;
            };
            auto policy = [&](const GameState& s) {
                if (s.half == 1) {
                    if (!openingSeen) { openingKicker = s.kickingTeam; openingSeen = true; }
                    creditH1Scorer(s);
                } else if (!h2Seen) {
                    // A TD on the very last H1 action gets no PLAY policy
                    // call before the half-time kickoff -- credit it here,
                    // where the scores are still exactly the H1 finals.
                    creditH1Scorer(s);
                    h2Seen = true;
                    h2Kicker = s.kickingTeam;
                }
                return greedyPolicy(s, policyDice);
            };

            if (useLoggedVariant) {
                simulateGameLogged(getHumanRoster(), getHumanRoster(),
                                   policy, policy, dice);
            } else {
                simulateGame(getHumanRoster(), getHumanRoster(),
                             policy, policy, dice);
            }

            if (!h2Seen) continue;  // game hit MAX_ACTIONS inside H1
            gamesReachingH2++;
            // BB2016 l. 1016-1017: "At the start of the second half, the
            // kicking team is the one that did not kick off at the start of
            // the first half." Tedy protejsek OTVIRACIHO kopajiciho -- ne
            // konstanta HOME, a ne ten, kdo skoroval v H1 posledni.
            ASSERT_TRUE(openingSeen) << "seed=" << seed;
            EXPECT_EQ(h2Kicker, opponent(openingKicker))
                << "seed=" << seed << " logged=" << useLoggedVariant
                << " openingKicker=" << (int)openingKicker
                << " lastH1Scorer=" << (int)lastH1Scorer
                << " anyH1Score=" << anyH1Score;
            if (anyH1Score && lastH1Scorer != opponent(openingKicker)) {
                // rozlisujici pripad: posledni skorer H1 NENI ten, kdo ma
                // kopat v H2 -- prave tady stara vada vracela spatnou stranu
                sawHomeScoredLastInH1 = true;
            }
            // Enough coverage for this variant once the discriminating case
            // (HOME scored last in H1) has been seen at least once.
            if (sawHomeScoredLastInH1 && gamesReachingH2 >= 5) break;
        }

        // The invariant only discriminates pre-fix when HOME scored last in
        // H1 -- make sure the seed sweep actually produced that case.
        EXPECT_TRUE(sawHomeScoredLastInH1) << "logged=" << useLoggedVariant;
        EXPECT_GE(gamesReachingH2, 1) << "logged=" << useLoggedVariant;
    }
}

// === Developed (TV~1200) rosters ===

// Count, among the 11 fielded HOME players, how many have a given skill.
static int countHomeSkill(const GameState& state, SkillName skill) {
    int n = 0;
    state.forEachPlayer(TeamSide::HOME, [&](const Player& p) {
        if (p.isOnPitch() && p.hasSkill(skill)) n++;
    });
    return n;
}

TEST(DevelopedRoster, OrcNoGoblinsGuardAndStripBall) {
    const TeamRoster* r = getDevelopedRoster("orc", 1200);
    ASSERT_NE(r, nullptr);
    GameState state;
    setupHalf(state, *r, *r);

    int onPitch = 0;
    state.forEachPlayer(TeamSide::HOME, [&](const Player& p) {
        if (p.isOnPitch()) onPitch++;
    });
    EXPECT_EQ(onPitch, 11);
    // Goblins (Stunty) removed entirely.
    EXPECT_EQ(countHomeSkill(state, SkillName::Stunty), 0);
    // 2 Blitzers + 4 Black Orcs with Guard.
    EXPECT_EQ(countHomeSkill(state, SkillName::Guard), 6);
    // Cage doctrine 2026-08-07 (holders need Block): 4 Blitzers + 4 Black Orcs
    // + Thrower.
    EXPECT_EQ(countHomeSkill(state, SkillName::Block), 9);
    // Exactly one ball-hunter Blitzer with Strip Ball.
    EXPECT_EQ(countHomeSkill(state, SkillName::StripBall), 1);
}

TEST(DevelopedRoster, HumanOgreBlockAndStripBall) {
    const TeamRoster* r = getDevelopedRoster("human", 1200);
    ASSERT_NE(r, nullptr);
    GameState state;
    setupHalf(state, *r, *r);

    EXPECT_EQ(countHomeSkill(state, SkillName::StripBall), 1);
    EXPECT_EQ(countHomeSkill(state, SkillName::Guard), 2);
    // Ogre (ST5) is fielded with Block.
    bool ogreHasBlock = false;
    state.forEachPlayer(TeamSide::HOME, [&](const Player& p) {
        if (p.isOnPitch() && p.stats.strength == 5 && p.hasSkill(SkillName::Block)) {
            ogreHasBlock = true;
        }
    });
    EXPECT_TRUE(ogreHasBlock);
}

TEST(DevelopedRoster, DwarfLotsOfGuard) {
    const TeamRoster* r = getDevelopedRoster("dwarf", 1200);
    ASSERT_NE(r, nullptr);
    GameState state;
    setupHalf(state, *r, *r);

    // Cage-corner doctrine 2026-08-07: 2 Longbeards + 2 Blitzers + 2 Troll
    // Slayers with Guard; all four corner pieces (Blitzers+Slayers) also carry
    // Tackle on top of the Longbeards' innate one. Strip Ball hunter dropped.
    EXPECT_EQ(countHomeSkill(state, SkillName::Guard), 6);
    EXPECT_EQ(countHomeSkill(state, SkillName::Tackle), 9);
    EXPECT_EQ(countHomeSkill(state, SkillName::StripBall), 0);
}

// --- P165 (07.10.2026): úroveň TV1500 — co má stát na hřišti (jedenáctka) -------------------

TEST(DevelopedRoster, Tv1500DwarfStandFirmOnBreakersAndTwoCorners) {
    const TeamRoster* r = getDevelopedRoster("dwarf", 1500);
    ASSERT_NE(r, nullptr);
    GameState state;
    setupHalf(state, *r, *r);
    // Stand Firm: prorážeči (2 Blitzeři MA5 AG3, 2 Troll Slayeři s Frenzy) + dva rohoví Longbeardi s Guardem
    int sfBlitzers = 0, sfSlayers = 0, sfLongbeardGuard = 0, sfWithWrestle = 0;
    int longbeards = 0, longbeardMb = 0, blockAndWrestle = 0;
    state.forEachOnPitch(TeamSide::HOME, [&](const Player& p) {
        const bool longbeard = p.stats.movement == 4;
        if (longbeard) ++longbeards;
        if (longbeard && p.hasSkill(SkillName::MightyBlow)) ++longbeardMb;
        if (p.hasSkill(SkillName::Block) && p.hasSkill(SkillName::Wrestle)) ++blockAndWrestle;
        if (!p.hasSkill(SkillName::StandFirm)) return;
        if (p.hasSkill(SkillName::Wrestle)) ++sfWithWrestle;
        if (p.hasSkill(SkillName::Frenzy)) ++sfSlayers;
        else if (longbeard && p.hasSkill(SkillName::Guard)) ++sfLongbeardGuard;
        else if (p.stats.movement == 5) ++sfBlitzers;
    });
    EXPECT_EQ(sfBlitzers, 2);
    EXPECT_EQ(sfSlayers, 2);
    EXPECT_EQ(sfLongbeardGuard, 2);
    EXPECT_EQ(countHomeSkill(state, SkillName::StandFirm), 6);
    EXPECT_EQ(sfWithWrestle, 0) << "Stand Firm raději někomu, kdo nemá Wrestle (uživatel 08.10.)";
    EXPECT_EQ(longbeards, 5) << "rohy klece staví Longbeardi";
    EXPECT_EQ(longbeardMb, 2) << "Mighty Blow na dvou (protilehlých) rozích";
    EXPECT_EQ(countHomeSkill(state, SkillName::MightyBlow), 6);
    EXPECT_EQ(countHomeSkill(state, SkillName::Pro), 1);
    EXPECT_EQ(countHomeSkill(state, SkillName::Guard), 4);
    EXPECT_EQ(blockAndWrestle, 1) << "jediný hráč s Block i Wrestle: Longbeard";
}

TEST(DevelopedRoster, Tv1500WoodElfPassingSkillsAndBlockLinemen) {
    const TeamRoster* r = getDevelopedRoster("wood-elf", 1500);
    ASSERT_NE(r, nullptr);
    GameState state;
    setupHalf(state, *r, *r);
    EXPECT_EQ(countHomeSkill(state, SkillName::Accurate), 1);      // Thrower
    EXPECT_EQ(countHomeSkill(state, SkillName::DivingCatch), 1);   // Catcher (druhý má Nerves of Steel, 16.10.)
    EXPECT_EQ(countHomeSkill(state, SkillName::Pro), 1);           // Wardancer
    EXPECT_EQ(countHomeSkill(state, SkillName::Wrestle), 1);         // 16.10.: jeden Lineman bez Wrestle (TV 1510)
    EXPECT_EQ(countHomeSkill(state, SkillName::Dodge), 6);           // 2 Wardanceři + 2 Catcheři + 2 Linemani
    EXPECT_EQ(countHomeSkill(state, SkillName::SideStep), 1) << "Side Step jen Wardancer, rohoví Linemani ne";
    // 16.10.2026 (uživatel, P180 bod 7a): jeden Catcher má Block + Nerves of Steel (místo Diving Catch)
    EXPECT_EQ(countHomeSkill(state, SkillName::NervesOfSteel), 1);
    EXPECT_EQ(countHomeSkill(state, SkillName::Block), 8);         // 3 Linemani + 2 Wardanceři + 2 Catcheři + Thrower
}

TEST(DevelopedRoster, Tv1500SkavenRatOgreAndOneFastGutterRunner) {
    const TeamRoster* r = getDevelopedRoster("skaven", 1500);
    ASSERT_NE(r, nullptr);
    GameState state;
    setupHalf(state, *r, *r);
    // uživatel 03.10.: jeden Gutter Runner +MA + Sure Feet + Sprint, ostatní tři bez Sure Feet
    EXPECT_EQ(countHomeSkill(state, SkillName::SureFeet), 1);
    EXPECT_EQ(countHomeSkill(state, SkillName::Sprint), 1);
    int ma10 = 0, ma9 = 0, grWrestle = 0, ratOgres = 0, onPitch = 0;
    state.forEachOnPitch(TeamSide::HOME, [&](const Player& p) {
        ++onPitch;
        if (p.stats.movement == 10) ++ma10;
        if (p.stats.movement == 9) ++ma9;
        if (p.stats.movement == 9 && p.hasSkill(SkillName::Wrestle) && !p.hasSkill(SkillName::Block)) ++grWrestle;
        if (p.stats.strength == 5 && p.hasSkill(SkillName::WildAnimal)) ++ratOgres;
    });
    EXPECT_EQ(onPitch, 11);
    EXPECT_EQ(ma10, 1);
    EXPECT_EQ(ma9, 3);
    EXPECT_EQ(grWrestle, 1) << "jeden Gutter Runner má Wrestle místo Block (uživatel 07.10.)";
    EXPECT_EQ(ratOgres, 1) << "Rat Ogre a rychlý Gutter Runner v jedné sestavě (uživatel 08.10.)";
    // uživatel 08.10.: lovec = Gutter Runner s Wrestle a Horns; Linemani Wrestle místo Block;
    // jeden Blitzer bez Mighty Blow (MB zůstává jemu druhému a Rat Ogrovi)
    int hunters = 0, linemenWrestle = 0, linemenBlock = 0;
    state.forEachOnPitch(TeamSide::HOME, [&](const Player& p) {
        if (p.stats.movement == 9 && p.hasSkill(SkillName::Wrestle) && p.hasSkill(SkillName::Horns)) ++hunters;
        const bool lineman = p.stats.movement == 7 && p.stats.armour == 7 && !p.hasSkill(SkillName::Pass);
        if (lineman && p.hasSkill(SkillName::Wrestle)) ++linemenWrestle;
        if (lineman && p.hasSkill(SkillName::Block)) ++linemenBlock;
    });
    // uživatel 18.10.: „stripball na GR lovce výměnou za wrestle na jednom linemanovi“
    EXPECT_EQ(hunters, 1);
    EXPECT_EQ(linemenWrestle, 2);
    EXPECT_EQ(linemenBlock, 0);
    EXPECT_EQ(countHomeSkill(state, SkillName::Wrestle), 3);
    EXPECT_EQ(countHomeSkill(state, SkillName::StripBall), 2) << "Strip Ball má GR lovec a hlavní Blitzer";
    EXPECT_EQ(countHomeSkill(state, SkillName::Guard), 1) << "Guard jen druhému Blitzerovi";
    EXPECT_EQ(countHomeSkill(state, SkillName::MightyBlow), 2);
    EXPECT_EQ(countHomeSkill(state, SkillName::Pro), 1);
}

// Chaos TV1500 (uživatel 2.12.2026): jedenáctka 1 Minotaur, 4 Warrioři, 6 Beastmanů; Block na Minotaurovi, dva Guardi
//   (protilehlé rohy), Tentacles jen na silném (Warrior), Jump Up na Warriorovi, Leap, 2× Wrestle, jeden Sure Hands +
//   Two Heads; bez Pro; 3 přehozy po 60 tis. + lékárník.
TEST(DevelopedRoster, Tv1500ChaosElevenAndSkills) {
    const TeamRoster* r = getDevelopedRoster("chaos", 1500);
    ASSERT_NE(r, nullptr);
    EXPECT_STREQ(r->name, "Chaos (TV1500)");
    EXPECT_EQ(r->rerollCost, 60);
    EXPECT_TRUE(r->hasApothecary);
    EXPECT_EQ(r->rerolls, 3);
    int total = 0, mino = 0, warriors = 0, guard = 0, wrestle = 0, pro = 0;
    for (int i = 1; i < r->positionalCount; ++i) {   // řádek 0 = výplň do jedenácti
        const PlayerTemplate& t = r->positionals[i];
        if (t.bench) continue;   // P433 (27.12.2026): náhradník Beastman +Block jen na lavičce, v jedenáctce není
        total += t.quantity;
        auto has = [&](SkillName s) { return t.skills.has(s); };
        if (t.stats.strength == 5) { mino += t.quantity; EXPECT_TRUE(has(SkillName::Block)) << "big guy s Block"; }
        if (t.stats.strength == 4) warriors += t.quantity;
        if (has(SkillName::Tentacles)) { EXPECT_GE(t.stats.strength, 4) << "Tentacles jen na silném"; }
        if (has(SkillName::JumpUp)) { EXPECT_EQ(t.stats.strength, 4) << "Jump Up na Warriorovi"; }
        guard += has(SkillName::Guard) * t.quantity;
        wrestle += has(SkillName::Wrestle) * t.quantity;
        pro += has(SkillName::Pro) * t.quantity;
    }
    EXPECT_EQ(total, 10) << "10 specialistů (P407b: + Beastman +Kick) + 1 Beastman z výplně = 11";
    EXPECT_EQ(mino, 1);
    EXPECT_EQ(warriors, 4);
    EXPECT_EQ(guard, 2);
    EXPECT_EQ(wrestle, 2);
    EXPECT_EQ(pro, 0);
}

TEST(DevelopedRoster, Tv1500OrcCornersHaveStandFirm) {
    const TeamRoster* r = getDevelopedRoster("orc", 1500);
    ASSERT_NE(r, nullptr);
    GameState state;
    setupHalf(state, *r, *r);
    EXPECT_EQ(countHomeSkill(state, SkillName::StandFirm), 4);
    EXPECT_EQ(countHomeSkill(state, SkillName::Guard), 6);
    EXPECT_EQ(countHomeSkill(state, SkillName::Pro), 1);
    EXPECT_EQ(countHomeSkill(state, SkillName::Wrestle), 2);
    // Uživatel 20.10.2026: Grab jednomu rohovému Black Orkovi místo Mighty Blow (Grab dosud nikdo v TV1500).
    EXPECT_EQ(countHomeSkill(state, SkillName::Grab), 1);
    // P400b (uživatel 22.12.2026, vyrovnání TV): + Mighty Blow druhému rohovému Black Orkovi, + Tackle Linemanovi s Wrestle.
    EXPECT_EQ(countHomeSkill(state, SkillName::MightyBlow), 3) << "2 Black Orci + Blitzer";
    EXPECT_EQ(countHomeSkill(state, SkillName::Tackle), 2) << "lovec Blitzer + Lineman +Wrestle";
    // MB mají dva Black Orci na protilehlých koncích řady (kontrola P400b, nález 4: dřív hlídal jen počet).
    std::vector<Position> mbBlackOrcs;
    state.forEachOnPitch(TeamSide::HOME, [&](const Player& p) {
        if (p.stats.strength == 4 && p.hasSkill(SkillName::MightyBlow)) mbBlackOrcs.push_back(p.position);
    });
    ASSERT_EQ(mbBlackOrcs.size(), 2u);
    EXPECT_EQ(mbBlackOrcs[0].x, mbBlackOrcs[1].x) << "obě v téže řadě";
    EXPECT_GE(std::abs(mbBlackOrcs[0].y - mbBlackOrcs[1].y), 3) << "protilehlé konce, ne vedle sebe";
}

// Uživatel 07.10.2026: lovec míče Wrestle místo Stand Firm, Blitzer bez Guard Tackle místo
// Stand Firm („lidé mají málo Tackle a zbytečně moc Stand Firm“).
TEST(DevelopedRoster, Tv1500HumanHunterHasWrestleAndTwoBlitzersHaveTackle) {
    const TeamRoster* r = getDevelopedRoster("human", 1500);
    ASSERT_NE(r, nullptr);
    GameState state;
    setupHalf(state, *r, *r);
    EXPECT_EQ(countHomeSkill(state, SkillName::StandFirm), 2) << "jen dva Blitzeři s Guard";
    // „ještě mi chybí u lidí proti orkům Dauntless na jednom blitzerovi … druhý přidat místo MB“
    EXPECT_EQ(countHomeSkill(state, SkillName::Dauntless), 1);
    EXPECT_EQ(countHomeSkill(state, SkillName::Guard), 2);
    EXPECT_EQ(countHomeSkill(state, SkillName::MightyBlow), 3) << "Blitzer s Guard, úderník, Ogre";
    int players = 0;
    state.forEachOnPitch(TeamSide::HOME, [&](const Player& p) {
        ++players;
        if (p.hasSkill(SkillName::Dauntless)) {
            EXPECT_TRUE(p.hasSkill(SkillName::Guard));
            EXPECT_TRUE(p.hasSkill(SkillName::StandFirm));
            EXPECT_FALSE(p.hasSkill(SkillName::MightyBlow));
        }
    });
    EXPECT_EQ(players, 11) << "devět řádků soupisky se vejde";
    EXPECT_EQ(countHomeSkill(state, SkillName::Tackle), 2);
    EXPECT_EQ(countHomeSkill(state, SkillName::Wrestle), 3) << "dva Linemani + lovec";
    EXPECT_EQ(countHomeSkill(state, SkillName::StripBall), 1);
    EXPECT_EQ(countHomeSkill(state, SkillName::Pro), 1);
    state.forEachOnPitch(TeamSide::HOME, [&](const Player& p) {
        if (p.hasSkill(SkillName::StripBall)) {
            EXPECT_TRUE(p.hasSkill(SkillName::Wrestle));
            EXPECT_TRUE(p.hasSkill(SkillName::Tackle));
            EXPECT_FALSE(p.hasSkill(SkillName::StandFirm));
        }
        if (p.hasSkill(SkillName::StandFirm)) { EXPECT_TRUE(p.hasSkill(SkillName::Guard)); }
    });
}

// P267 (uživatel 9.11.2026): goblini TV1500 se star playery — tým na ověření pravidel (bomba s HMP, pila,
// Ball & Chain, hod spoluhráčem, Dirty Player, Grab, Very Long Legs). Star playeři ř. 7627-7641, max 2 (ř. 2907).
TEST(DevelopedRoster, Tv1500GoblinFieldsTheSecretWeaponsAndTwoStars) {
    const TeamRoster* r = getDevelopedRoster("goblin", 1500);
    ASSERT_NE(r, nullptr);
    EXPECT_STREQ(r->name, "Goblin (TV1500)");
    GameState state;
    setupHalf(state, *r, *r);
    int onPitch = 0, stars = 0, trolls = 0;
    state.forEachOnPitch(TeamSide::HOME, [&](const Player& p) {
        ++onPitch;
        if (p.hasSkill(SkillName::Loner) && !p.hasSkill(SkillName::AlwaysHungry)) ++stars;   // Ripper, Scrappa
        if (p.hasSkill(SkillName::AlwaysHungry)) ++trolls;
        if (p.hasSkill(SkillName::Bombardier)) { EXPECT_TRUE(p.hasSkill(SkillName::HailMaryPass)) << "Bomma +HMP (P263/P266)"; }
    });
    EXPECT_EQ(onPitch, 11);
    EXPECT_EQ(stars, 2);
    EXPECT_EQ(trolls, 2);
    EXPECT_EQ(countHomeSkill(state, SkillName::Bombardier), 1);
    EXPECT_EQ(countHomeSkill(state, SkillName::Chainsaw), 1);
    EXPECT_EQ(countHomeSkill(state, SkillName::BallAndChain), 1);
    EXPECT_EQ(countHomeSkill(state, SkillName::SecretWeapon), 3);
    EXPECT_EQ(countHomeSkill(state, SkillName::ThrowTeamMate), 3);   // 2 Trollové + Ripper
    EXPECT_EQ(countHomeSkill(state, SkillName::DirtyPlayer), 1);     // Scrappa
    EXPECT_EQ(countHomeSkill(state, SkillName::Grab), 1);            // Ripper
    EXPECT_EQ(countHomeSkill(state, SkillName::VeryLongLegs), 2);    // Pogoer, Scrappa
    EXPECT_GE(countHomeSkill(state, SkillName::RightStuff), 4);      // je koho házet
}

TEST(DevelopedRoster, Tv1200IsUntouchedByTheNewLevel) {
    // nová úroveň je VEDLE staré: stará měření musí dál dostat tutéž sestavu
    EXPECT_STREQ(getDevelopedRoster("dwarf", 1200)->name, "Dwarf (TV1200)");
    EXPECT_STREQ(getDevelopedRoster("dwarf", 1500)->name, "Dwarf (TV1500)");
    EXPECT_STREQ(getDevelopedRoster("wood-elf", 1499)->name, "Wood Elf (TV1200)");
    // rasa bez soupisky TV1500 propadne na základní, jako dosud u TV1200 (chaos má od 2.12.2026 vlastní TV1500 ⇒ Nurgle)
    EXPECT_EQ(getDevelopedRoster("nurgle", 1500), getRosterByName("nurgle"));
    EXPECT_EQ(getDevelopedRoster("chaos", 1200), getRosterByName("chaos")) << "chaos TV1200 dál základní";
}

TEST(DevelopedRoster, SkavenSureFeetGutterRunners) {
    const TeamRoster* r = getDevelopedRoster("skaven", 1200);
    ASSERT_NE(r, nullptr);
    GameState state;
    setupHalf(state, *r, *r);

    // All 4 Gutter Runners have Sure Feet.
    EXPECT_EQ(countHomeSkill(state, SkillName::SureFeet), 4);
    EXPECT_EQ(countHomeSkill(state, SkillName::StripBall), 1);
}

TEST(DevelopedRoster, WoodElfWardancerStripBall) {
    const TeamRoster* r = getDevelopedRoster("woodelf", 1200);
    ASSERT_NE(r, nullptr);
    GameState state;
    setupHalf(state, *r, *r);

    // One ball-hunter Wardancer with Strip Ball, one with Side Step, Treeman with Guard.
    EXPECT_EQ(countHomeSkill(state, SkillName::StripBall), 1);
    EXPECT_EQ(countHomeSkill(state, SkillName::SideStep), 1);
    EXPECT_EQ(countHomeSkill(state, SkillName::Guard), 1);
}

TEST(DevelopedRoster, BelowTVFallsBackToBase) {
    // tv < 1200 returns the base roster (which has goblins for Orc).
    const TeamRoster* base = getDevelopedRoster("orc", 1000);
    ASSERT_NE(base, nullptr);
    EXPECT_STREQ(base->name, "Orc");
}

// --- Package G (2026-08-10): casualties must survive the end of a drive ---

TEST(GameSimulator, CasualtiesSurviveADriveRestart) {
    // Before this, setupHalfOrDrive reset EVERY player to OFF_PITCH and
    // buildTeam stood them all up again, so each drive began with eleven
    // healthy players a side and the dead came back. CRP: a Casualty "must
    // miss the rest of the match".
    GameState state;
    setupHalf(state, getDwarfRoster(), getSkavenRoster());
    state.getPlayer(3).state = PlayerState::INJURED;
    state.getPlayer(3).position = {-1, -1};
    state.getPlayer(4).state = PlayerState::DEAD;
    state.getPlayer(4).position = {-1, -1};

    setupDrive(state, getDwarfRoster(), getSkavenRoster(), TeamSide::AWAY);

    EXPECT_EQ(state.getPlayer(3).state, PlayerState::INJURED);
    EXPECT_EQ(state.getPlayer(4).state, PlayerState::DEAD);
    EXPECT_FALSE(state.getPlayer(3).isOnPitch());
    EXPECT_FALSE(state.getPlayer(4).isOnPitch());

    // Two men down, two on the bench: substitutes take their places, so the
    // side still fields eleven -- that is layer 2. Layer 1 alone left holes.
    int standing = 0;
    state.forEachPlayer(TeamSide::HOME, [&](const Player& p) {
        if (p.state == PlayerState::STANDING) standing++;
    });
    // Ten, not eleven: the bench covers the injured man and the dead one, but
    // the base dwarf roster also fields a Deathroller, and since 2026-08-11 a
    // Secret Weapon player is sent off when the drive ends (CRP: "once a drive
    // ends that this player has played in at any point"). That is a third
    // vacancy and the bench has only two men.
    EXPECT_EQ(standing, 10)
        << "substitutes fill the casualties; the Deathroller is sent off";
    EXPECT_TRUE(state.getPlayer(GameState::benchBaseId(TeamSide::HOME)).isOnPitch());
    EXPECT_TRUE(state.getPlayer(GameState::benchBaseId(TeamSide::HOME) + 1).isOnPitch());
}

// P404 (22.12.2026): čítač nástupů z lavičky. Čerstvý poločas ⇒ 2 rozestavení, nikdo z lavičky (pozitivní kontrola
// nuly); dva zranění domácích ⇒ další rozestavení: 1 strana s náhradníkem, 2 náhradníci na hřišti.
TEST(GameSimulator, P404BenchCounterCountsSubstitutesOnlyAfterCasualties) {
    long c[3];
    takeP404BenchSubs(c);   // vynulovat
    GameState state;
    setupHalf(state, getOrcRoster(), getHumanRoster());
    takeP404BenchSubs(c);
    EXPECT_EQ(c[0], 2);
    EXPECT_EQ(c[1], 0) << "bez zranění nikdo z lavičky";
    EXPECT_EQ(c[2], 0);
    for (int id : {3, 4}) {
        state.getPlayer(id).state = PlayerState::INJURED;
        state.getPlayer(id).position = {-1, -1};
    }
    setupDrive(state, getOrcRoster(), getHumanRoster(), TeamSide::AWAY);
    takeP404BenchSubs(c);
    EXPECT_EQ(c[0], 2);
    EXPECT_EQ(c[1], 1) << "jen domácí měli zraněné";
    EXPECT_EQ(c[2], 2) << "oba náhradníci nastoupili";
    takeP404BenchSubs(c);
    EXPECT_EQ(c[0], 0) << "čtení nuluje";
}

TEST(GameSimulator, TeamPlaysShortOnceTheBenchIsEmpty) {
    // Three casualties against a two-man bench: the substitutes come on and
    // the side is still one short. Without reserves a team simply plays down.
    GameState state;
    setupHalf(state, getDwarfRoster(), getSkavenRoster());
    for (int id : {3, 4, 5}) {
        state.getPlayer(id).state = PlayerState::INJURED;
        state.getPlayer(id).position = {-1, -1};
    }
    setupDrive(state, getDwarfRoster(), getSkavenRoster(), TeamSide::AWAY);

    int standing = 0;
    state.forEachPlayer(TeamSide::HOME, [&](const Player& p) {
        if (p.state == PlayerState::STANDING) standing++;
    });
    EXPECT_EQ(standing, 10);
}

// The base dwarf roster carries a Deathroller, and since 2026-08-11 a Secret
// Weapon player is sent off when the drive ends (CRP), so fixtures that want
// an ordinary body must not pick him by accident.
static int firstPlainHomePlayer(const GameState& state) {
    int found = -1;
    state.forEachPlayer(TeamSide::HOME, [&](const Player& p) {
        if (found < 0 && p.isOnPitch() && !p.skills.has(SkillName::SecretWeapon)) {
            found = p.id;
        }
    });
    return found;
}

TEST(GameSimulator, KOdPlayerRecoversOnFourPlus) {
    // CRP: "At the next kick-off, before you set up any players, roll for
    // each of your players that have been KO'd. On 1-3 he must remain in the
    // KO'd box; on 4-6 you must return the player to the Reserves box."
    GameState state;
    setupHalf(state, getDwarfRoster(), getSkavenRoster());
    const int id = firstPlainHomePlayer(state);
    ASSERT_GT(id, 0);
    state.getPlayer(id).state = PlayerState::KO;
    state.getPlayer(id).position = {-1, -1};

    FixedDiceRoller good({3, 4});   // napřed protest za Deathrollera na konci drive (P287), 3 = nic   // 4+ -> back to Reserves, so he is set up
    setupDrive(state, getDwarfRoster(), getSkavenRoster(), TeamSide::AWAY, &good);
    EXPECT_EQ(state.getPlayer(id).state, PlayerState::STANDING);
}

TEST(GameSimulator, KOdPlayerStaysOutOnThreeOrLess) {
    GameState state;
    setupHalf(state, getDwarfRoster(), getSkavenRoster());
    const int id = firstPlainHomePlayer(state);
    ASSERT_GT(id, 0);
    state.getPlayer(id).state = PlayerState::KO;
    state.getPlayer(id).position = {-1, -1};

    FixedDiceRoller bad({3, 3});   // napřed protest za Deathrollera na konci drive (P287), 3 = nic    // 1-3 -> stays in the KO'd box
    setupDrive(state, getDwarfRoster(), getSkavenRoster(), TeamSide::AWAY, &bad);
    EXPECT_EQ(state.getPlayer(id).state, PlayerState::KO);
    EXPECT_FALSE(state.getPlayer(id).isOnPitch());
}

TEST(GameSimulator, SwelteringHeatHoldsAPlayerOutForOneSetup) {
    // CRP Sweltering Heat: "Roll a D6 for each player on the pitch at the end
    // of a drive. On a roll of 1 the player collapses and may not be set up
    // for the next kick-off." One drive out, then back -- there is no
    // recovery roll, unlike a KO.
    GameState state;
    setupHalf(state, getDwarfRoster(), getSkavenRoster());
    state.weather = Weather::SWELTERING_HEAT;

    // Every heat roll a 1: everyone on the pitch collapses.
    class AllOnes : public DiceRollerBase {
    public:
        int rollD6() override { return 1; }
        int rollD8() override { return 1; }
        int roll2D6() override { return 2; }
        BlockDiceFace rollBlockDie() override { return BlockDiceFace::PUSHED; }
    } ones;
    setupDrive(state, getDwarfRoster(), getSkavenRoster(), TeamSide::AWAY, &ones);

    int standing = 0;
    state.forEachPlayer(TeamSide::HOME, [&](const Player& p) {
        if (p.state == PlayerState::STANDING) standing++;
    });
    // The eleven who were on the pitch all collapse; the two substitutes were
    // in Reserves, so the heat never touched them and they are all that is
    // left to field. Heat and the bench interacting, in one assertion.
    EXPECT_EQ(standing, 2) << "only the bench survives the heat";

    // Next drive they are available again -- the flag lasts one set-up only.
    setupDrive(state, getDwarfRoster(), getSkavenRoster(), TeamSide::AWAY, nullptr);
    standing = 0;
    state.forEachPlayer(TeamSide::HOME, [&](const Player& p) {
        if (p.state == PlayerState::STANDING) standing++;
    });
    EXPECT_EQ(standing, 11);
}

// 2026-08-11: slots carry roles, and the assignment must run over whoever is
// AVAILABLE rather than over the nominal starting eleven. Package G gave
// casualties persistence and the squad a bench the day before, so a KO'd
// Runner is now an ordinary occurrence -- and the old code filled the hole he
// left with a bench lineman, which would have put a Longbeard back in the
// deep slot and reintroduced the defect the role rules exist to prevent
// (measured: a Longbeard carrying advances 1.50 squares a turn against a
// Runner's 3.41).
TEST(GameSimulator, DeepSlotGoesToTheBestAvailableHandlerAfterInjuries) {
    const TeamRoster* dwarf = getDevelopedRoster("dwarf", 1200);
    const TeamRoster* skaven = getDevelopedRoster("skaven", 1200);
    ASSERT_NE(dwarf, nullptr);
    ASSERT_NE(skaven, nullptr);

    GameState state;
    DiceRoller dice(12345);
    setupHalf(state, *dwarf, *skaven, TeamSide::AWAY, &dice);

    // The receiving side's deep slot starts with the Sure Hands carrier.
    auto deepest = [&]() -> const Player* {
        const Player* best = nullptr;
        state.forEachOnPitch(TeamSide::HOME, [&](const Player& p) {
            if (!best || p.position.x < best->position.x) {
                best = &state.getPlayer(p.id);
            }
        });
        return best;
    };
    const Player* d0 = deepest();
    ASSERT_NE(d0, nullptr);
    EXPECT_TRUE(d0->skills.has(SkillName::SureHands))
        << "deep slot started with " << d0->positionName;

    // Take both Sure Hands players out of the match, then re-set up.
    int removed = 0;
    for (auto& p : state.players) {
        if (p.teamSide == TeamSide::HOME && p.skills.has(SkillName::SureHands)) {
            p.state = PlayerState::INJURED;
            removed++;
        }
    }
    ASSERT_GE(removed, 1);
    setupDrive(state, *dwarf, *skaven, TeamSide::AWAY, &dice);

    const Player* d1 = deepest();
    ASSERT_NE(d1, nullptr);
    // No handler left, so the next best by agility/movement takes the slot --
    // never simply whoever the bench happens to offer.
    EXPECT_GE(d1->stats.agility, 3) << "deep slot fell to " << d1->positionName;
    EXPECT_GE(d1->stats.movement, 5) << "deep slot fell to " << d1->positionName;
}

// 2026-08-11: the half could end without anyone taking an action, and nothing
// noticed. checkHalfOver was consulted only at the end of executeAction, but
// the kickoff advances the receiving team's turn number on its own -- so a
// touchdown on turn 8 was followed by a kickoff that bumped the receiver to
// turn 9, and that ninth turn was played out in full. Measured on the corpus:
// 9 such turns across 120 games. Riot can push the marker the same way.
//
// Rare, but it matters more than its frequency: every schedule in the dwarf
// drill is arithmetic over exactly eight turns per half.
TEST(GameSimulator, NoTurnNineIsEverPlayed) {
    const TeamRoster* dwarf = getDevelopedRoster("dwarf", 1200);
    const TeamRoster* skaven = getDevelopedRoster("skaven", 1200);
    ASSERT_NE(dwarf, nullptr);
    ASSERT_NE(skaven, nullptr);

    int worst = 0;
    for (uint32_t seed = 4100; seed < 4140; ++seed) {
        DiceRoller dice(seed);
        LoggedGameResult lgr = simulateGameLogged(
            *dwarf, *skaven,
            [&dice](const GameState& s) { return randomPolicy(s, dice); },
            [&dice](const GameState& s) { return randomPolicy(s, dice); },
            dice);
        for (const auto& t : lgr.turnLogs) {
            worst = std::max(worst, t.turnNumber);
        }
    }
    // P100: dřív při prázdném `turnLogs` zůstalo worst=0 a EXPECT_LE prošlo bez ověření nečeho.
    EXPECT_GE(worst, 8) << "hry se musely odehrát do osmého kola, jinak se devátému nedá přijít na stopu";
    EXPECT_LE(worst, 8) << "a half is eight turns; turn " << worst << " was played";
}

// 2026-08-11: the simplified kickoff placed the ball only when the landing
// square held nobody catchable. Land it on a standing receiver who then drops
// it, and the ball stayed where setupHalf had left it -- off the pitch at
// (-1,-1) -- because resolveCatch does nothing with the ball when it fails.
// Seen once in 120 corpus games (g0040): a whole second half of 108 moves, 19
// blocks and a casualty, played with no ball on the field.
//
// Od 02.10.2026 je výkop jen jeden (resolveKickoff). Výjimka: bonusové kolo Blitz! začíná
// s míčem ve vzduchu (ř. 1334-1341, dopad až po něm) — to TurnLog značí `kickoffBallInAir`.
TEST(GameSimulator, KickoffAlwaysLeavesTheBallOnThePitch) {
    const TeamRoster* dwarf = getDevelopedRoster("dwarf", 1200);
    const TeamRoster* skaven = getDevelopedRoster("skaven", 1200);
    ASSERT_NE(dwarf, nullptr);
    ASSERT_NE(skaven, nullptr);

    int loggedTurns = 0;  // P100: prázdný `turnLogs` by nechal všech 120 her bez jediného tvrzení
    for (uint32_t seed = 5200; seed < 5320; ++seed) {
        DiceRoller dice(seed);
        LoggedGameResult lgr = simulateGameLogged(
            *dwarf, *skaven,
            [&dice](const GameState& s) { return randomPolicy(s, dice); },
            [&dice](const GameState& s) { return randomPolicy(s, dice); },
            dice);
        for (const auto& t : lgr.turnLogs) {
            if (t.kickoffBallInAir) {
                EXPECT_TRUE(!t.ballHeld && t.ballX < 0) << "Blitz!: míč ještě letí";
                continue;
            }
            ++loggedTurns;
            ASSERT_TRUE(t.ballHeld || (t.ballX >= 0 && t.ballY >= 0))
                << "seed " << seed << ": half " << t.half << " turn "
                << t.turnNumber << " played with the ball at ("
                << int(t.ballX) << "," << int(t.ballY) << ")";
        }
    }
    EXPECT_GT(loggedTurns, 0) << "žádné kolo se nezalogovalo, test neměřil nic";
}

// ============================================================================
// LOS PRED ZAPASEM -- BB2016 l. 304-307 (doplneno 24.08.2026)
// Do te doby se los nehazel vubec: `openingKickingTeam` byla konstanta AWAY.
// Merenim na krizovem korpusu (18 000 her) to vyslo jako systematicka vyhoda
// hostu: v ZRCADLOVYCH utkanich (stejna rasa na obou stranach => rozdil ma byt
// sum) vyhravali hoste o +4,87σ (human), +4,68σ (orc), +2,84σ (skaven),
// +2,61σ (wood-elf). Zadny test to nehlidal, protoze zadny netvrdil, ze
// zahajeni ma byt nahodne.
// ============================================================================

TEST(GameSimulator, CoinTossHomeWinsAndElectsToReceive) {
    // l. 304-306: vitéz losu volí, kdo se stavi prvni = kdo kope.
    FixedDiceRoller dice({1});   // 1-3 => los vyhrava HOME
    EXPECT_EQ(rollOpeningKickingTeam(dice), TeamSide::AWAY);  // HOME prijima => AWAY kope
}

TEST(GameSimulator, CoinTossAwayWinsAndElectsToReceive) {
    FixedDiceRoller dice({5});   // 4-6 => los vyhrava AWAY
    EXPECT_EQ(rollOpeningKickingTeam(dice), TeamSide::HOME);
}

TEST(GameSimulator, CoinTossWinnerMayElectToKick) {
    // druha strana volby: vitéz losu si smi vybrat kop (a prijmout 2. pulku)
    FixedDiceRoller dice({1});
    EXPECT_EQ(rollOpeningKickingTeam(dice, TossElection::KICK), TeamSide::HOME);
    FixedDiceRoller dice2({6});
    EXPECT_EQ(rollOpeningKickingTeam(dice2, TossElection::KICK), TeamSide::AWAY);
}

TEST(GameSimulator, CoinTossBothOpeningsOccurAcrossSeeds) {
    // vlastni nalez: kdyz to nikdo netvrdi, konstanta projde. Tohle to tvrdi.
    std::set<int> openings;
    for (int seed = 1; seed <= 40; ++seed) {
        DiceRoller dice(seed);
        openings.insert(static_cast<int>(rollOpeningKickingTeam(dice)));
    }
    EXPECT_EQ(openings.size(), 2u) << "los musi dat obe strany, ne konstantu";
}

TEST(GameSimulator, TossElectionIsRaceDependent) {
    // bbtactics.com/kicking-receiving + merení 24.08.: krehke/rychle soupisky
    // volí UTOK (prvni kolo, tri bloky zdarma na LOS, rychly TD), bashove
    // a vysokoAV volí OBRANU (branit s plnym soupisem, 2-1 grind).
    EXPECT_EQ(defaultTossElection(*getRosterByName("wood-elf")), TossElection::RECEIVE);
    EXPECT_EQ(defaultTossElection(*getRosterByName("skaven")),   TossElection::RECEIVE);
    EXPECT_EQ(defaultTossElection(*getRosterByName("dwarf")),    TossElection::KICK);
    EXPECT_EQ(defaultTossElection(*getRosterByName("orc")),      TossElection::KICK);
    EXPECT_EQ(defaultTossElection(*getRosterByName("human")),    TossElection::KICK);
}

TEST(GameSimulator, DwarfWinningTheTossElectsToDefend) {
    // trpaslik vyhraje los => volí OBRANU => kope on
    FixedDiceRoller dice({1});   // 1-3 => HOME vyhrava los
    EXPECT_EQ(rollOpeningKickingTeam(dice, *getRosterByName("dwarf"),
                                     *getRosterByName("wood-elf")),
              TeamSide::HOME);
}

TEST(GameSimulator, WoodElfWinningTheTossElectsToAttack) {
    // wood-elf vyhraje los => volí UTOK => kope soupeř
    FixedDiceRoller dice({5});   // 4-6 => AWAY vyhrava los
    EXPECT_EQ(rollOpeningKickingTeam(dice, *getRosterByName("dwarf"),
                                     *getRosterByName("wood-elf")),
              TeamSide::HOME);
}

// ============================================================================
// NULOVÁ KONTROLA PRO RAMENO B2 (29.08.2026, návrh uživatele).
// `setWrestlePricingArm` opravuje cenu bloku proti obránci s Wrestle. Od
// 27.08. má Wrestle KAŽDÝ tým, takže matchup, kde se rameno spustit NEMŮŽE,
// přestal existovat -- a bez nuly se běh nesmí pustit (P20).
//
// ⛔ Proto VARIANTA, ne revert: kdyby se Wrestle odebral zpátky, běžela by
// nula na JINÉ BINÁRCE než expozice, a nula má dokázat, že aparát V TOMHLE
// BUILDU nevyrábí efekt z ničeho.
// ============================================================================

TEST(DevelopedRoster, DwarfNoWrestleVariantFieldsNoWrestleAtAll) {
    const TeamRoster* r = getDevelopedRoster("dwarf-nw", 1200);
    ASSERT_NE(r, nullptr);
    GameState state;
    setupHalf(state, *r, *r);

    EXPECT_EQ(countHomeSkill(state, SkillName::Wrestle), 0);
}

// A HRANICE: běžný trpaslík ho má pořád dva -- varianta se nesmí rozlézt.
TEST(DevelopedRoster, PlainDwarfStillFieldsTwoWrestleLongbeards) {
    const TeamRoster* r = getDevelopedRoster("dwarf", 1200);
    ASSERT_NE(r, nullptr);
    GameState state;
    setupHalf(state, *r, *r);

    EXPECT_EQ(countHomeSkill(state, SkillName::Wrestle), 2);
}

// ⭐ A JÁDRO NULY: musí to být TÁŽ SESTAVA minus jedna dovednost. Kdyby
// vypuštěním řádku vypadl i specialista, nula by neměřila podlahu aparátu,
// ale jiný tým. `buildTeam` sází specialisty OD ZADU a zbytek doplní prvním
// ("fill") řádkem, takže ti dva mají zůstat obyčejnými Longbeardy.
TEST(DevelopedRoster, DwarfNoWrestleKeepsEverySpecialistAndOnlyLosesTheSkill) {
    const TeamRoster* plain = getDevelopedRoster("dwarf", 1200);
    const TeamRoster* nw    = getDevelopedRoster("dwarf-nw", 1200);
    ASSERT_NE(plain, nullptr); ASSERT_NE(nw, nullptr);
    GameState a, b;
    setupHalf(a, *plain, *plain);
    setupHalf(b, *nw, *nw);

    // Specialisté beze změny
    EXPECT_EQ(countHomeSkill(b, SkillName::Guard),      countHomeSkill(a, SkillName::Guard));
    EXPECT_EQ(countHomeSkill(b, SkillName::Frenzy),     countHomeSkill(a, SkillName::Frenzy));
    EXPECT_EQ(countHomeSkill(b, SkillName::SureHands),  countHomeSkill(a, SkillName::SureHands));
    EXPECT_EQ(countHomeSkill(b, SkillName::Dauntless),  countHomeSkill(a, SkillName::Dauntless));
    // Longbeardi s Wrestle se stali obyčejnými Longbeardy => Block a Tackle
    // zůstávají, Wrestle mizí.
    EXPECT_EQ(countHomeSkill(b, SkillName::Block),      countHomeSkill(a, SkillName::Block));
    EXPECT_EQ(countHomeSkill(b, SkillName::Tackle),     countHomeSkill(a, SkillName::Tackle));
    EXPECT_EQ(countHomeSkill(b, SkillName::Wrestle), 0);
    EXPECT_EQ(countHomeSkill(a, SkillName::Wrestle), 2);
}

// 02.10.2026, uživatel: každý tým dostane Kick-Off Return (pravidla ř. 8249–8256)
// pro JEDNOHO hráče — throwera; trpaslíci thrower nemají, takže Runner.
TEST(GameSimulator, OneKickOffReturnPlayerPerTeamOnTheThrowerOrDwarfRunner) {
    const char* developed[] = {"human", "orc", "orc-mb", "skaven", "dwarf", "dwarf-nw",
                               "wood-elf", "wood-elf-agile"};
    const char* base[] = {"human", "orc", "skaven", "dwarf", "wood-elf"};
    std::vector<const TeamRoster*> rosters;
    for (const char* n : developed) rosters.push_back(getDevelopedRoster(n, 1200));
    for (const char* n : base) rosters.push_back(getRosterByName(n));

    for (const TeamRoster* r : rosters) {
        ASSERT_NE(r, nullptr);
        GameState state;
        setupHalf(state, *r, *r, TeamSide::AWAY, nullptr);
        bool rosterHasThrower = false;
        for (int t = 0; t < r->positionalCount; ++t)
            rosterHasThrower |= r->positionals[t].skills.has(SkillName::Pass);
        const bool dwarf = std::string(r->name).rfind("Dwarf", 0) == 0;
        EXPECT_EQ(rosterHasThrower, !dwarf) << r->name;

        for (TeamSide side : {TeamSide::HOME, TeamSide::AWAY}) {
            int count = 0;
            for (int i = 0; i < GameState::SQUAD_SIZE; ++i) {
                const Player& p = state.getPlayer(GameState::squadId(side, i));
                if (!p.skills.has(SkillName::KickOffReturn)) continue;
                ++count;
                EXPECT_EQ(p.state, PlayerState::STANDING) << r->name << ": KOR hráč má hrát";
                if (dwarf) {
                    EXPECT_TRUE(p.skills.has(SkillName::SureHands)) << r->name << " " << p.positionName;
                    EXPECT_EQ(p.stats.movement, 6) << r->name << ": Runner má MA6";
                } else {
                    EXPECT_TRUE(p.skills.has(SkillName::Pass)) << r->name << " " << p.positionName;
                }
            }
            EXPECT_EQ(count, 1) << r->name;
        }
    }
}

// ───────────── Sloty na linii podle role (uživatel 24.09. a 14.10.2026) ─────────────
// Doktrína (project_bloodbowl_los_slot_doctrine_20260924): na linii patří LINEMANI. V obraně
// (kopající) po nich Blitzer, nikdy ST 4 („síla 4 je vzácná“); v útoku (přijímající) ST 4 napřed
// („když útočí ork, patří na linii síla 4“). Big guy (Loner) na linii ne — jeho pravidlo potřebuje
// vidět soupeře (14.10.: „2 ano“). Dřív rozhodovalo jen brnění + Block: trpaslíci dali na linii
// Blitzery, lidé Ogra, skaveni Rat Ogra i gutter runnera, elfové Treemana.
static std::vector<const Player*> losPlayers(const GameState& gs, TeamSide side) {
    const int los = side == TeamSide::HOME ? 12 : 13;
    std::vector<const Player*> out;
    gs.forEachOnPitch(side, [&](const Player& p) { if (p.position.x == los) out.push_back(&p); });
    return out;
}

static bool isLineman(const Player& p, const TeamRoster& r) {
    const auto& s = r.positionals[0].stats;
    return p.stats.movement == s.movement && p.stats.strength == s.strength &&
           p.stats.agility == s.agility && p.stats.armour == s.armour &&
           !p.hasSkill(SkillName::SureHands) && !p.hasSkill(SkillName::Pass);   // thrower má staty linemana
}

TEST(SlotyNaLinii, LinemaniVObraneIVUtoku_BigGuyNikdy) {
    for (const char* rasa : {"human", "dwarf", "skaven", "wood-elf"}) {
        const TeamRoster& r = *getDevelopedRoster(rasa, 1500);
        GameState gs;
        setupHalf(gs, r, r, TeamSide::AWAY);         // HOME přijímá (útok), AWAY kope (obrana)
        for (TeamSide side : {TeamSide::HOME, TeamSide::AWAY}) {
            auto los = losPlayers(gs, side);
            ASSERT_FALSE(los.empty()) << rasa;
            // Linemani napřed: když je na linii nelineman (linemanů není na všechny sloty),
            // nesmí žádný lineman stát mimo linii.
            int nelinemanNaLinii = 0, linemanMimo = 0;
            for (const Player* p : los) {
                nelinemanNaLinii += !isLineman(*p, r);
                EXPECT_FALSE(p->hasSkill(SkillName::Loner)) << rasa << ": big guy na linii";
            }
            const int x = side == TeamSide::HOME ? 12 : 13;
            // P407b: kopáč (Kick) kopajících stojí hluboko podle pravidla (ř. 8207-8209), ne „lineman mimo linii“
            gs.forEachOnPitch(side, [&](const Player& p) {
                linemanMimo += isLineman(p, r) && p.position.x != x &&
                               !(side == TeamSide::AWAY && p.hasSkill(SkillName::Kick));
            });
            EXPECT_TRUE(nelinemanNaLinii == 0 || linemanMimo == 0)
                << rasa << (side == TeamSide::HOME ? " útok" : " obrana") << ": nelinemanů na linii "
                << nelinemanNaLinii << ", linemanů mimo " << linemanMimo;
        }
    }
}

// P407b (uživatel 23.12.2026, „2 ano“; kontrola P407b LOW-1): kopající tým TV1500 staví svého jediného hráče s Kick na
//   nejhlubší pole své poloviny, mimo lajnu i křídlo (Kick jen odtud, ř. 8207-8209) — obranná i pressure formace (proti
//   rychlým skavenům), setupHalf i setupDrive, kope HOME i AWAY. Přijímající ho má kdekoli (Kick nepoužije).
TEST(SlotyNaLinii, P407KopacKopajicichStojiNejhloubMimoLajnuAKridlo) {
    int checked = 0;
    for (const char* kop : {"dwarf", "woodelf", "skaven", "orc", "human", "chaos", "goblin"}) {
        for (const char* recv : {"orc", "skaven"}) {   // skaveni = rychlí ⇒ pressure formace
            const TeamRoster& k = *getDevelopedRoster(kop, 1500);
            const TeamRoster& r = *getDevelopedRoster(recv, 1500);
            for (TeamSide kicking : {TeamSide::HOME, TeamSide::AWAY}) {
                for (bool drive : {false, true}) {
                    GameState gs;
                    const TeamRoster& home = kicking == TeamSide::HOME ? k : r;
                    const TeamRoster& away = kicking == TeamSide::HOME ? r : k;
                    if (drive) setupDrive(gs, home, away, kicking); else setupHalf(gs, home, away, kicking);
                    const int los = kicking == TeamSide::HOME ? 12 : 13;
                    int kickers = 0, deepest = 0;
                    Position at{-1, -1};
                    gs.forEachOnPitch(kicking, [&](const Player& p) {
                        deepest = std::max(deepest, std::abs(p.position.x - los));
                        if (p.hasSkill(SkillName::Kick)) { ++kickers; at = p.position; }
                    });
                    const std::string ctx = std::string(kop) + " kope proti " + recv + (drive ? " drive" : " poločas");
                    ASSERT_EQ(kickers, 1) << ctx;
                    EXPECT_NE(at.x, los) << ctx << ": kopáč na lajně";
                    EXPECT_FALSE(at.isInWideZone()) << ctx << ": kopáč v křídle";
                    EXPECT_EQ(std::abs(at.x - los), deepest) << ctx << ": kopáč není nejhlouběji";
                    ++checked;
                }
            }
        }
    }
    EXPECT_EQ(checked, 56);   // P407d: + goblini (7 ras × 2 × 2 × 2)
}

TEST(SlotyNaLinii, OrkoveVObraneBezSily4_VUtokuSila4) {
    const TeamRoster& r = *getDevelopedRoster("orc", 1500);
    GameState gs;
    setupHalf(gs, r, r, TeamSide::AWAY);
    for (const Player* p : losPlayers(gs, TeamSide::AWAY))
        EXPECT_LT(p->stats.strength, 4) << "obrana: Black Ork na linii (" << p->positionName << ")";
    int sila4 = 0;
    for (const Player* p : losPlayers(gs, TeamSide::HOME)) sila4 += p->stats.strength >= 4;
    EXPECT_GE(sila4, 1) << "útok: síla 4 patří na linii";
}

// Uživatel 18.10.2026 (lovec skavenů +Strip Ball za Wrestle jednoho Linemana): po přidání řádku do
// soupisky zůstal ručně psaný počet řádků 8 ⇒ poslední řádek (Rat Ogre) tiše vypadl ze sestavy.
// Počet řádků musí sedět se skutečně vyplněnými řádky u každé soupisky a úrovně.
TEST(Roster, PositionalCountMatchesTheFilledRowsOfEveryRoster) {
    const char* names[] = {"human", "orc", "skaven", "dwarf", "wood-elf", "dwarf-nw", "wood-elf-agile", "orc-mb",
                           "chaos", "undead", "lizardmen", "darkelf", "halfling", "norse", "highelf", "vampire",
                           "amazon", "necromantic", "bretonnian", "khemri", "goblin", "chaosdwarf", "ogre",
                           "nurgle", "proelf"};
    for (int tv : {1000, 1200, 1500})
        for (const char* n : names) {
            const TeamRoster* r = getDevelopedRoster(n, tv);
            if (!r) continue;   // varianty (dwarf-nw, orc-mb …) jen na TV1200
            ASSERT_LE(r->positionalCount, static_cast<int>(std::size(r->positionals))) << r->name;   // P407d: mez z velikosti pole
            int filled = 0;
            for (const PlayerTemplate& t : r->positionals) filled += t.quantity > 0 ? 1 : 0;
            EXPECT_EQ(r->positionalCount, filled) << r->name << " (TV " << tv << ")";
        }
}

// P285 (audit goblinů 10.11.2026): zraněná / mrtvá tajná zbraň zůstává zraněná / mrtvá — vyloučení na konci drive
// (ř. 8451-8454) se týká hráče, který je ještě ve hře. Dřív C++ přepsal INJURED/DEAD na EJECTED (PHP zranění nechá).
TEST(GameSimulator, P285AnInjuredSecretWeaponStaysInjuredAtTheEndOfTheDrive) {
    GameState state;
    const TeamRoster* g = getDevelopedRoster("goblin", 1500);
    setupHalf(state, *g, *g);
    int sw = -1;
    state.forEachOnPitch(TeamSide::HOME, [&](const Player& p) {
        if (sw < 0 && p.hasSkill(SkillName::SecretWeapon)) sw = p.id;
    });
    ASSERT_GE(sw, 0);
    state.getPlayer(sw).state = PlayerState::INJURED;
    state.getPlayer(sw).position = {-1, -1};
    setupDrive(state, *g, *g, TeamSide::AWAY);
    EXPECT_EQ(state.getPlayer(sw).state, PlayerState::INJURED);
}

// P287 (10.11.2026) + P400b (22.12.2026): goblini TV1500 = 3 přehozy (do P400b 2) + 1 úplatek (uživatel 10.11.); tajná
// zbraň na konci drive: protest, pak úplatek (ř. 1091-1102, 2871-2879).
TEST(GameSimulator, P287GoblinRosterHasThreeRerollsAndABribe) {
    GameState state;
    const TeamRoster* g = getDevelopedRoster("goblin", 1500);
    setupHalf(state, *g, *g);
    EXPECT_EQ(state.homeTeam.rerolls, 3);
    EXPECT_EQ(state.homeTeam.bribes, 1);
    const TeamRoster* o = getDevelopedRoster("orc", 1500);
    GameState s2;
    setupHalf(s2, *o, *o);
    EXPECT_EQ(s2.homeTeam.rerolls, 3);
    EXPECT_EQ(s2.homeTeam.bribes, 0);
}

TEST(GameSimulator, P287SecretWeaponArguesThenBribesAtTheEndOfTheDrive) {
    GameState state;
    const TeamRoster* g = getDevelopedRoster("goblin", 1500);
    setupHalf(state, *g, *g);
    for (auto& p : state.players) p.playedThisDrive = false;
    int sw = -1;
    state.forEachOnPitch(TeamSide::HOME, [&](const Player& p) {
        if (sw < 0 && p.hasSkill(SkillName::SecretWeapon)) sw = p.id;
    });
    ASSERT_GE(sw, 0);
    state.getPlayer(sw).playedThisDrive = true;
    FixedDiceRoller dice({3, 5});   // protest 3 = nic, úplatek 5 ⇒ zůstává
    setupDrive(state, *g, *g, TeamSide::AWAY, &dice);
    EXPECT_NE(state.getPlayer(sw).state, PlayerState::EJECTED);
    EXPECT_EQ(state.homeTeam.bribes, 0);
}

// P291: tajná zbraň kouče na konci drive — rozhodčí se zeptá (vzor P291 v test_foul_handler.cpp).
TEST(GameSimulator, P291TajnaZbranKoucePtaSeRozhodci) {
    GameState state;
    setupHalf(state, getGoblinRoster(), getSkavenRoster());
    state.getTeamState(TeamSide::HOME).bribes = 1;
    int sw = -1;
    state.forEachPlayer(TeamSide::HOME, [&](const Player& p) {
        if (sw < 0 && p.hasSkill(SkillName::SecretWeapon) && p.isOnPitch()) sw = p.id;
    });
    ASSERT_GT(sw, 0) << "goblini mají na hřišti tajnou zbraň";
    for (auto& p : state.players)
        if (p.isOnPitch()) p.playedThisDrive = true;

    class Fives : public DiceRollerBase {
    public:
        int rollD6() override { return 5; }
        int rollD8() override { return 5; }
        int roll2D6() override { return 10; }
        BlockDiceFace rollBlockDie() override { return BlockDiceFace::PUSHED; }
    } fives;
    {
        GameState s = state;
        CoachChoiceScope scope(TeamSide::HOME, {});
        try {
            setupDrive(s, getGoblinRoster(), getSkavenRoster(), TeamSide::AWAY, &fives);
            FAIL() << "čekala se otázka";
        } catch (const CoachChoicePending& q) {
            EXPECT_EQ(q.question, CoachQuestion::REFEREE_CALL);
        }
    }
    // odpověď „nic“ na každého ⇒ všichni vyloučení, úplatek zůstal
    GameState s = state;
    CoachChoiceScope scope(TeamSide::HOME, std::vector<int>(10, 0));
    setupDrive(s, getGoblinRoster(), getSkavenRoster(), TeamSide::AWAY, &fives);
    EXPECT_EQ(s.getPlayer(sw).state, PlayerState::EJECTED);
    EXPECT_EQ(s.getTeamState(TeamSide::HOME).bribes, 1);
}

// Review 10.11. (P287): hráč s tajnou zbraní už vyloučený za faul nejde na konci drive před rozhodčího znovu —
//   jinak by AI zbytečně protestovala (1 = trenér vyhozen) a spálila úplatek. PHP ho vynechává ($jesteVeHre).
TEST(GameSimulator, P287VyloucenyZaFaulNejdeNaKonciDriveZnovuPredRozhodciho) {
    GameState state;
    setupHalf(state, getGoblinRoster(), getSkavenRoster());
    state.getTeamState(TeamSide::HOME).bribes = 1;
    int sw = -1;
    state.forEachPlayer(TeamSide::HOME, [&](const Player& p) {
        if (sw < 0 && p.hasSkill(SkillName::SecretWeapon) && p.isOnPitch()) sw = p.id;
    });
    ASSERT_GT(sw, 0);
    state.forEachPlayer(TeamSide::HOME, [&](const Player& p) {
        if (p.hasSkill(SkillName::SecretWeapon) && p.id != sw) state.getPlayer(p.id).playedThisDrive = false;
    });
    Player& p = state.getPlayer(sw);
    p.playedThisDrive = true;
    p.setState(PlayerState::EJECTED);
    p.position = {-1, -1};

    class Ones : public DiceRollerBase {
    public:
        int rollD6() override { return 1; }
        int rollD8() override { return 1; }
        int roll2D6() override { return 2; }
        BlockDiceFace rollBlockDie() override { return BlockDiceFace::PUSHED; }
    } ones;
    setupDrive(state, getGoblinRoster(), getSkavenRoster(), TeamSide::AWAY, &ones);
    EXPECT_EQ(state.getTeamState(TeamSide::HOME).bribes, 1) << "úplatek se nespálil";
    EXPECT_FALSE(state.getTeamState(TeamSide::HOME).headCoachEjected) << "neprotestovalo se";
}

// P368 (12.12.2026, audit parity 12.12.): s málo hráči se na čáru staví, kolik jde — ř. 318-319 „at least three players
// on the line of scrimmage“, ř. 257-259 „if you can't field 11 … as many as they have“ ⇒ aspoň min(3, k dispozici). Dřív C++
// obsadilo napřed nejhlubší sloty formace: kopající se 4 hráči dal 2 hluboko a 2 na čáru. PHP to má správně (R6).
TEST(GameSimulator, P368FewPlayersStillFillTheLineFirst) {
    for (TeamSide kicking : {TeamSide::HOME, TeamSide::AWAY}) {
        for (int n : {2, 3, 4, 5}) {
            GameState state;
            setupHalf(state, getHumanRoster(), getHumanRoster());
            int left = n;
            state.forEachPlayer(TeamSide::HOME, [&](Player& p) {
                if (left > 0) { --left; return; }
                p.setState(PlayerState::INJURED);
                p.position = {-1, -1};
            });
            setupDrive(state, getHumanRoster(), getHumanRoster(), kicking, nullptr);
            int onLine = 0, onPitch = 0;
            state.forEachOnPitch(TeamSide::HOME, [&](const Player& p) {
                ++onPitch;
                if (p.position.x == 12) ++onLine;
            });
            EXPECT_EQ(onPitch, n) << "kope " << static_cast<int>(kicking) << ", hráčů " << n;
            EXPECT_GE(onLine, std::min(3, n)) << "kope " << static_cast<int>(kicking) << ", hráčů " << n;   // „at least“
        }
    }
}

// ⭐ P418a (uživatel 24.12.2026: „oponent dal TD v posledním kole jeho — my se stavíme na naše poslední kolo — správně
//   tak, ať můžeme hodit hráčem“ · „Vrhač se staví do první řady tak ať nemá soupeře souseda“). Přijímajícímu zbývá po
//   výkopu jediný tah ⇒ vrhač (Throw Team-Mate) na lajně na poli bez sousedního soupeře, hráč s Right Stuff hned za ním;
//   lajna (≥ 3, ř. 318-319) a křídla (≤ 2, ř. 315-317) zůstávají podle pravidel.
TEST(GameSimulator, P418aLastTurnReceiverSetsUpTtmPair) {
    for (const char* race : {"goblin", "orc-b"}) {
        for (const TeamSide recv : {TeamSide::HOME, TeamSide::AWAY}) {
            const TeamRoster& me = *getDevelopedRoster(race, 1500);
            const TeamRoster& opp = *getDevelopedRoster("orc", 1500);
            const TeamRoster& home = recv == TeamSide::HOME ? me : opp;
            const TeamRoster& away = recv == TeamSide::HOME ? opp : me;
            const int los = recv == TeamSide::HOME ? 12 : 13, back = recv == TeamSide::HOME ? -1 : 1;
            for (const int played : {7, 6}) {
                GameState s;
                s.getTeamState(recv).turnNumber = played;
                s.getTeamState(opponent(recv)).turnNumber = 8;
                long c[4]; takeP418a(c);
                setupDrive(s, home, away, opponent(recv));
                takeP418a(c);
                const Player* t = nullptr;
                int onLos = 0, wideTop = 0, wideBottom = 0, onPitch = 0;
                s.forEachOnPitch(recv, [&](const Player& p) {
                    ++onPitch;
                    onLos += p.position.x == los;
                    wideTop += p.position.y <= 3;
                    wideBottom += p.position.y >= 11;
                    if (p.hasSkill(SkillName::ThrowTeamMate) && (!t || p.position.x == los)) t = &p;   // dva trollové ⇒ ten na lajně
                });
                EXPECT_EQ(onPitch, 11) << race;
                EXPECT_GE(onLos, 3) << race;
                EXPECT_LE(wideTop, 2) << race;
                EXPECT_LE(wideBottom, 2) << race;
                ASSERT_NE(t, nullptr) << race;
                int enemyNext = 0;
                s.forEachOnPitch(opponent(recv), [&](const Player& o) { enemyNext += o.position.distanceTo(t->position) == 1; });
                const Player* m = s.getPlayerAtPosition({static_cast<int8_t>(t->position.x + back), t->position.y});
                if (played == 7) {
                    EXPECT_EQ(c[0], 1); EXPECT_EQ(c[1], 1); EXPECT_EQ(c[2], 1); EXPECT_EQ(c[3], 1) << race;
                    EXPECT_EQ(t->position.x, los) << race << ": vrhač v první řadě";
                    EXPECT_EQ(enemyNext, 0) << race << ": bez sousedního soupeře";
                    ASSERT_NE(m, nullptr) << race;
                    EXPECT_TRUE(canBeThrownBy(*t, *m)) << race << ": hráč s Right Stuff hned za vrhačem";
                } else {
                    EXPECT_EQ(c[0], 0) << "dva tahy ⇒ běžné rozestavení";
                    EXPECT_NE(t->position.x, los) << race << ": pozitivní kontrola — bez P418a vrhač na lajně nestojí";
                }
            }
        }
    }
    // Bez vrhače (trpaslíci) se nic nemění a dvojice se nepočítá.
    GameState s;
    s.getTeamState(TeamSide::HOME).turnNumber = 7;
    long c[4]; takeP418a(c);
    setupDrive(s, *getDevelopedRoster("dwarf", 1500), *getDevelopedRoster("orc", 1500), TeamSide::AWAY);
    takeP418a(c);
    EXPECT_EQ(c[0], 1); EXPECT_EQ(c[1], 0); EXPECT_EQ(c[2], 0); EXPECT_EQ(c[3], 0);
}

// Kontrola P418a (nálezy 1-3, větev do druhé řady): přímé volání placeTtmPairForLastTurn na ručně upravené desce.
TEST(GameSimulator, P418aFallbackStaysAndLosMate) {
    const TeamRoster& gob = *getDevelopedRoster("goblin", 1500);
    const TeamRoster& orc = *getDevelopedRoster("orc", 1500);
    auto fresh = [&]() {
        GameState s;
        s.getTeamState(TeamSide::HOME).turnNumber = 6;   // 6 ⇒ rozestavení beze změny, P418a se volá ručně
        setupDrive(s, gob, orc, TeamSide::AWAY);
        s.getTeamState(TeamSide::HOME).turnNumber = 7;
        return s;
    };
    auto thrower = [](const GameState& s) {
        const Player* t = nullptr;
        s.forEachOnPitch(TeamSide::HOME, [&](const Player& p) {
            if (!t && p.hasSkill(SkillName::ThrowTeamMate) && !p.hasSkill(SkillName::AlwaysHungry)) t = &p;
        });
        if (!t) s.forEachOnPitch(TeamSide::HOME, [&](const Player& p) { if (!t && p.hasSkill(SkillName::ThrowTeamMate)) t = &p; });
        return t;
    };
    // (a) kopající obsadí celou lajnu y 1-13 po třetinách ⇒ na naší lajně (x 12) není pole bez souseda ⇒ druhá řada y 7/6
    {
        GameState s = fresh();
        int y = 1;
        s.forEachOnPitch(TeamSide::AWAY, [&](const Player& p) {
            if (y <= 13) { s.getPlayer(p.id).position = {13, static_cast<int8_t>(y)}; y += 3; }
        });
        placeTtmPairForLastTurn(s, TeamSide::HOME);
        const Player* t = s.getPlayerAtPosition({11, 7});
        const Player* m = s.getPlayerAtPosition({11, 6});
        ASSERT_NE(t, nullptr); ASSERT_NE(m, nullptr);
        EXPECT_TRUE(t->hasSkill(SkillName::ThrowTeamMate));
        EXPECT_TRUE(canBeThrownBy(*t, *m)) << "záložní varianta: druhá řada uprostřed";
    }
    // (b) vrhač už stojí na lajně bez souseda ⇒ zůstává (nález 1)
    {
        GameState s = fresh();
        const int tid = thrower(s)->id;
        Player& t = s.getPlayer(tid);
        if (const Player* o = s.getPlayerAtPosition({12, 12})) s.getPlayer(o->id).position = t.position;
        t.position = {12, 12};
        placeTtmPairForLastTurn(s, TeamSide::HOME);
        EXPECT_EQ(s.getPlayer(tid).position, (Position{12, 12})) << "vrhač na lajně bez souseda se nepřesouvá";
        const Player* m = s.getPlayerAtPosition({11, 12});
        ASSERT_NE(m, nullptr);
        EXPECT_TRUE(canBeThrownBy(s.getPlayer(tid), *m));
    }
    // (c) jediný hráč s Right Stuff mimo nejhlubší řadu stojí na lajně ⇒ smí jít za vrhače, na lajně zůstanou ≥ 3 (nález 3)
    {
        GameState s = fresh();
        std::vector<int> rs;
        int deepest = 0;
        s.forEachOnPitch(TeamSide::HOME, [&](const Player& p) { deepest = std::max(deepest, 12 - p.position.x); });
        s.forEachOnPitch(TeamSide::HOME, [&](const Player& p) {
            if (p.hasSkill(SkillName::RightStuff) && 12 - p.position.x != deepest) rs.push_back(p.id);
        });
        ASSERT_FALSE(rs.empty());
        // všechny RS kromě jednoho do nejhlubší řady nelze bez změny formace ⇒ odeber jim Right Stuff, jeden postav na lajnu
        for (size_t k = 1; k < rs.size(); ++k) s.getPlayer(rs[k]).skills.remove(SkillName::RightStuff);
        const Player* onLos = nullptr;
        s.forEachOnPitch(TeamSide::HOME, [&](const Player& p) {
            if (!onLos && p.position.x == 12 && !p.hasSkill(SkillName::RightStuff) && !p.hasSkill(SkillName::ThrowTeamMate)) onLos = &p;
        });
        ASSERT_NE(onLos, nullptr);
        const Position losSq = onLos->position;
        s.getPlayer(onLos->id).position = s.getPlayer(rs[0]).position;
        s.getPlayer(rs[0]).position = losSq;
        int losBefore = 0;
        s.forEachOnPitch(TeamSide::HOME, [&](const Player& p) { losBefore += p.position.x == 12; });
        long c[4]; takeP418a(c);
        placeTtmPairForLastTurn(s, TeamSide::HOME);
        takeP418a(c);
        EXPECT_EQ(c[2], 1) << "dvojice postavená i s RS z lajny";
        int losAfter = 0;
        s.forEachOnPitch(TeamSide::HOME, [&](const Player& p) { losAfter += p.position.x == 12; });
        EXPECT_GE(losAfter, std::min(3, losBefore));
        const Player* t = thrower(s);
        const Player* m = s.getPlayerAtPosition({static_cast<int8_t>(t->position.x - 1), t->position.y});
        ASSERT_NE(m, nullptr);
        EXPECT_EQ(m->id, rs[0]);
    }
}

// Opakovaná kontrola P418a: (d) vrhač jako jediný hráč nejhlubší řady se nebere; (e) lajna přesně 3 s vrhačem i RS
//   a RS odchází na prázdné pole ⇒ lajnu doplní nejbližší další hráč.
TEST(GameSimulator, P418aDeepestStaysAndLosRefill) {
    const TeamRoster& gob = *getDevelopedRoster("goblin", 1500);
    const TeamRoster& orc = *getDevelopedRoster("orc", 1500);
    auto fresh = [&]() {
        GameState s;
        s.getTeamState(TeamSide::HOME).turnNumber = 6;
        setupDrive(s, gob, orc, TeamSide::AWAY);
        s.getTeamState(TeamSide::HOME).turnNumber = 7;
        return s;
    };
    // (d) všem vrhačům kromě jednoho vezmi Throw Team-Mate; ten jeden jako jediný na x 4 (hlouběji než sběrač na x 7)
    {
        GameState s = fresh();
        int tid = -1;
        s.forEachOnPitch(TeamSide::HOME, [&](const Player& p) {
            if (!p.hasSkill(SkillName::ThrowTeamMate)) return;
            if (tid < 0) tid = p.id; else s.getPlayer(p.id).skills.remove(SkillName::ThrowTeamMate);
        });
        ASSERT_GE(tid, 0);
        s.getPlayer(tid).position = {4, 7};
        long c[4]; takeP418a(c);
        placeTtmPairForLastTurn(s, TeamSide::HOME);
        takeP418a(c);
        EXPECT_EQ(s.getPlayer(tid).position, (Position{4, 7})) << "jediný vzadu zůstává";
        EXPECT_EQ(c[2], 0);
        // pozitivní kontrola: druhý hráč na x 4 ⇒ vrhač se bere
        const Player* other = nullptr;
        s.forEachOnPitch(TeamSide::HOME, [&](const Player& p) { if (!other && p.position.x == 11) other = &p; });
        ASSERT_NE(other, nullptr);
        s.getPlayer(other->id).position = {4, 9};
        placeTtmPairForLastTurn(s, TeamSide::HOME);
        takeP418a(c);
        EXPECT_EQ(c[2], 1);
        EXPECT_EQ(s.getPlayer(tid).position.x, 12);
    }
    // (e) lajna: vrhač (12,5) vedle soupeře (13,4), jediný RS na (12,6), třetí (12,7); (12,8) pryč do pole (9,12)
    {
        GameState s = fresh();
        int tid = -1, rid = -1;
        s.forEachOnPitch(TeamSide::HOME, [&](const Player& p) {
            if (p.hasSkill(SkillName::ThrowTeamMate)) { if (tid < 0) tid = p.id; else s.getPlayer(p.id).skills.remove(SkillName::ThrowTeamMate); }
        });
        s.forEachOnPitch(TeamSide::HOME, [&](const Player& p) {
            if (p.id == tid || !p.hasSkill(SkillName::RightStuff)) return;
            if (rid < 0) rid = p.id; else s.getPlayer(p.id).skills.remove(SkillName::RightStuff);
        });
        ASSERT_GE(tid, 0); ASSERT_GE(rid, 0);
        auto swapTo = [&](int id, Position sq) {
            Player& p = s.getPlayer(id);
            for (auto& o : s.players) if (o.id != id && o.isOnPitch() && o.position == sq) { o.position = p.position; break; }
            p.position = sq;
        };
        swapTo(tid, {12, 5});
        swapTo(rid, {12, 6});
        if (const Player* o = s.getPlayerAtPosition({12, 8})) s.getPlayer(o->id).position = {9, 12};
        ASSERT_NE(s.getPlayerAtPosition({13, 4}), nullptr);
        int losBefore = 0;
        s.forEachOnPitch(TeamSide::HOME, [&](const Player& p) { losBefore += p.position.x == 12; });
        ASSERT_EQ(losBefore, 3);
        long c[4]; takeP418a(c);
        placeTtmPairForLastTurn(s, TeamSide::HOME);
        takeP418a(c);
        EXPECT_EQ(c[2], 1) << "dvojice postavená";
        const Player& t = s.getPlayer(tid);
        EXPECT_EQ(t.position.x, 12);
        const Player* m = s.getPlayerAtPosition({11, t.position.y});
        ASSERT_NE(m, nullptr);
        EXPECT_EQ(m->id, rid);
        int losAfter = 0, top = 0, bottom = 0;
        std::set<std::pair<int, int>> squares;
        s.forEachOnPitch(TeamSide::HOME, [&](const Player& p) {
            losAfter += p.position.x == 12; top += p.position.y <= 3; bottom += p.position.y >= 11;
            squares.insert({p.position.x, p.position.y});
        });
        EXPECT_GE(losAfter, 3) << "lajna doplněná";
        EXPECT_LE(top, 2); EXPECT_LE(bottom, 2);
        EXPECT_EQ(squares.size(), 11u);
    }
}

// 3./4. kontrola P418a, N1: jen dvě řady — deset na lajně, jediný sběrač na (11,7); vrhač (12,7) vedle soupeře (13,7),
//   jediný RS (12,6). Volná pole lajny jen v plných křídlech ⇒ zbývá záloha (11,7)/(11,6), která by sběrače vyměnila na
//   lajnu ⇒ zamítnout: dvojice se nepostaví, sběrač zůstává (parita PHP testSberacVeDvouRadachNevytlaci).
TEST(GameSimulator, P418aTwoRowsKeepTheCollector) {
    GameState s;
    s.getTeamState(TeamSide::HOME).turnNumber = 6;
    setupDrive(s, *getDevelopedRoster("goblin", 1500), *getDevelopedRoster("orc", 1500), TeamSide::AWAY);
    s.getTeamState(TeamSide::HOME).turnNumber = 7;
    std::vector<int> home;
    s.forEachOnPitch(TeamSide::HOME, [&](const Player& p) { home.push_back(p.id); });
    ASSERT_EQ(home.size(), 11u);
    int tid = -1, rid = -1, cid = -1;
    for (int id : home) {
        Player& p = s.getPlayer(id);
        if (tid < 0 && p.hasSkill(SkillName::ThrowTeamMate)) { tid = id; continue; }
        p.skills.remove(SkillName::ThrowTeamMate);
        if (rid < 0 && p.hasSkill(SkillName::RightStuff)) { rid = id; continue; }
        p.skills.remove(SkillName::RightStuff);
        if (cid < 0) cid = id;
    }
    ASSERT_GE(tid, 0); ASSERT_GE(rid, 0); ASSERT_GE(cid, 0);
    s.getPlayer(tid).position = {12, 7};
    s.getPlayer(rid).position = {12, 6};
    s.getPlayer(cid).position = {11, 7};
    const int8_t ys[] = {2, 3, 4, 5, 8, 9, 10, 11};
    int k = 0;
    for (int id : home)
        if (id != tid && id != rid && id != cid) s.getPlayer(id).position = {12, ys[k++]};
    int a = 0;
    s.forEachOnPitch(TeamSide::AWAY, [&](const Player& p) {
        const Position sq = a == 0 ? Position{13, 4} : a == 1 ? Position{13, 7} : a == 2 ? Position{13, 10}
                                                            : Position{20, static_cast<int8_t>(a)};
        s.getPlayer(p.id).position = sq;
        ++a;
    });
    long c[4]; takeP418a(c);
    placeTtmPairForLastTurn(s, TeamSide::HOME);
    takeP418a(c);
    EXPECT_EQ(s.getPlayer(cid).position, (Position{11, 7})) << "sběrač zůstává vzadu";
    EXPECT_EQ(s.getPlayer(tid).position, (Position{12, 7})) << "dvojice se nestaví";
    EXPECT_EQ(c[1], 1) << "dvojice k dispozici (test není vakuózní)";
    EXPECT_EQ(c[2], 0);
}

// Halfling Master Chef (ř. 2883-2891), krok 1 (25.12.2026). Zkušební soupisky = kopie lidí s upraveným počtem přehozů
//   a příznakem kuchaře (skutečné soupisky s kuchařem: Human B a Halfling B, P423 27.12.2026). Každý test hlídá i přesnou spotřebu kostek
//   (remaining() == 0): kuchař hází právě 3 kostky na tým s kuchařem a poločas, tým bez kuchaře nehází nic.
namespace {

TeamRoster chefRoster(int rerolls, bool chef) {
    TeamRoster r = getHumanRoster();
    r.rerolls = rerolls;
    r.masterChef = chef;
    return r;
}

std::vector<GameEvent> chefEvents(const std::vector<GameEvent>& ev) {
    std::vector<GameEvent> out;
    for (const auto& e : ev) if (e.type == GameEvent::Type::MASTER_CHEF) out.push_back(e);
    return out;
}

void clearChefCounter() { long c[12]; takeMasterChef(c); }

}  // namespace

TEST(MasterChef, ChefGainsAndOpponentLoses) {
    clearChefCounter();
    GameState s;
    FixedDiceRoller dice({4, 1, 6});
    std::vector<GameEvent> ev;
    setupHalf(s, chefRoster(3, true), chefRoster(3, false), TeamSide::HOME, &dice, &ev);
    EXPECT_EQ(dice.remaining(), 0u);
    EXPECT_EQ(s.homeTeam.rerolls, 5);
    EXPECT_EQ(s.awayTeam.rerolls, 1);
    const auto ch = chefEvents(ev);
    ASSERT_EQ(ch.size(), 1u);
    EXPECT_EQ(ch[0].targetId, 0);
    EXPECT_EQ(ch[0].roll, 2);
    EXPECT_EQ(ch[0].die1, 2);
    EXPECT_EQ(ch[0].die2, 416);
    long c[12]; takeMasterChef(c);
    EXPECT_EQ(c[0], 1); EXPECT_EQ(c[1], 2); EXPECT_EQ(c[2], 2); EXPECT_EQ(c[3], 0);
    EXPECT_EQ(c[4], 0);                                          // hosté kuchaře nemají
    EXPECT_EQ(c[8] + c[9] + c[10] + c[11], 1); EXPECT_EQ(c[10], 1);
}

TEST(MasterChef, ChefOpponentWithoutRerolls) {
    clearChefCounter();
    GameState s;
    FixedDiceRoller dice({6, 6, 6});
    setupHalf(s, chefRoster(3, true), chefRoster(0, false), TeamSide::AWAY, &dice);
    EXPECT_EQ(dice.remaining(), 0u);
    EXPECT_EQ(s.homeTeam.rerolls, 6);
    EXPECT_EQ(s.awayTeam.rerolls, 0);   // ne záporně
    long c[12]; takeMasterChef(c);
    EXPECT_EQ(c[1], 3); EXPECT_EQ(c[2], 0); EXPECT_EQ(c[3], 3);
    EXPECT_EQ(c[11], 1);
}

TEST(MasterChef, ChefOpponentPartial) {
    clearChefCounter();
    GameState s;
    FixedDiceRoller dice({5, 5, 2});
    std::vector<GameEvent> ev;
    setupHalf(s, chefRoster(3, false), chefRoster(1, true), TeamSide::HOME, &dice, &ev);
    EXPECT_EQ(dice.remaining(), 0u);
    EXPECT_EQ(s.homeTeam.rerolls, 1);   // 3 − 2
    EXPECT_EQ(s.awayTeam.rerolls, 3);   // 1 + 2
    // kuchař hostů: 2 úspěchy, domácí měli 3 ⇒ odebráno 2 (bez stropu). Teď kuchař domácích proti 1 RR ⇒ strop.
    GameState t;
    FixedDiceRoller dice2({5, 5, 2});
    setupHalf(t, chefRoster(3, true), chefRoster(1, false), TeamSide::HOME, &dice2);
    EXPECT_EQ(dice2.remaining(), 0u);
    EXPECT_EQ(t.homeTeam.rerolls, 5);
    EXPECT_EQ(t.awayTeam.rerolls, 0);
    long c[12]; takeMasterChef(c);
    // 1. hra: hosté kuchař, 2 úspěchy, domácí 3 ⇒ odebráno 2; 2. hra: domácí kuchař, hosté 1 ⇒ odebráno 1, propadlo 1
    EXPECT_EQ(c[4], 1); EXPECT_EQ(c[5], 2); EXPECT_EQ(c[6], 2); EXPECT_EQ(c[7], 0);
    EXPECT_EQ(c[0], 1); EXPECT_EQ(c[1], 2); EXPECT_EQ(c[2], 1); EXPECT_EQ(c[3], 1);
    EXPECT_EQ(chefEvents(ev).at(0).targetId, 1);
}

// Oba s kuchařem, varianta A (uživatel 25.12.2026): domácí 0 RR {4,4,4}, hosté 1 RR {1,1,4} ⇒ domácí 3, hosté 1
//   (sekvenčně „domácí první“ by dalo domácí 2). Napřed hází vykopávající — kostky v obou pořadích stran.
TEST(MasterChef, ChefBothTeamsSimultaneous) {
    {
        GameState s;
        FixedDiceRoller dice({4, 4, 4, 1, 1, 4});   // kope HOME ⇒ HOME hází první
        setupHalf(s, chefRoster(0, true), chefRoster(1, true), TeamSide::HOME, &dice);
        EXPECT_EQ(dice.remaining(), 0u);
        EXPECT_EQ(s.homeTeam.rerolls, 3);
        EXPECT_EQ(s.awayTeam.rerolls, 1);
    }
    {
        GameState s;
        FixedDiceRoller dice({1, 1, 4, 4, 4, 4});   // kope AWAY ⇒ AWAY hází první
        setupHalf(s, chefRoster(0, true), chefRoster(1, true), TeamSide::AWAY, &dice);
        EXPECT_EQ(dice.remaining(), 0u);
        EXPECT_EQ(s.homeTeam.rerolls, 3);
        EXPECT_EQ(s.awayTeam.rerolls, 1);
    }
}

// Vektory z rozhodnutí uživatele (odd. 7): A 1 RR / 2 úspěchy × B 2 RR / 3 ⇒ A 2, B 3; A 2 / 2 × B 2 / 1 ⇒ A 3, B 1.
TEST(MasterChef, UserVectors) {
    {
        GameState s;
        FixedDiceRoller dice({4, 5, 1, 6, 6, 6});   // A = HOME kope
        setupHalf(s, chefRoster(1, true), chefRoster(2, true), TeamSide::HOME, &dice);
        EXPECT_EQ(dice.remaining(), 0u);
        EXPECT_EQ(s.homeTeam.rerolls, 2);
        EXPECT_EQ(s.awayTeam.rerolls, 3);
    }
    {
        GameState s;
        FixedDiceRoller dice({4, 5, 1, 6, 1, 1});
        setupHalf(s, chefRoster(2, true), chefRoster(2, true), TeamSide::HOME, &dice);
        EXPECT_EQ(dice.remaining(), 0u);
        EXPECT_EQ(s.homeTeam.rerolls, 3);
        EXPECT_EQ(s.awayTeam.rerolls, 1);
    }
}

// Pořadí kostek (uživatel 25.12.2026: „první vykopávající tým“): oba 3 RR a kuchař, kostky {6,6,6,1,1,1}. Vykopávající
//   spotřebuje první tři kostky (3 úspěchy ⇒ 6, soupeř 0) — v 1. poločase kope hosté, ve 2. domácí (prohozeně).
TEST(MasterChef, KickingTeamRollsFirstInBothHalves) {
    const TeamRoster h = chefRoster(3, true), a = chefRoster(3, true);
    GameState s;
    s.half = 1;
    FixedDiceRoller d1({6, 6, 6, 1, 1, 1});
    std::vector<GameEvent> ev1;
    setupHalf(s, h, a, TeamSide::AWAY, &d1, &ev1);
    EXPECT_EQ(d1.remaining(), 0u);
    EXPECT_EQ(s.awayTeam.rerolls, 6);
    EXPECT_EQ(s.homeTeam.rerolls, 0);
    auto c1 = chefEvents(ev1);
    ASSERT_EQ(c1.size(), 2u);
    EXPECT_EQ(c1[0].targetId, 1); EXPECT_EQ(c1[0].die2, 666);
    EXPECT_EQ(c1[1].targetId, 0); EXPECT_EQ(c1[1].die2, 111);

    s.half = 2;
    FixedDiceRoller d2({6, 6, 6, 1, 1, 1});
    std::vector<GameEvent> ev2;
    setupHalf(s, h, a, TeamSide::HOME, &d2, &ev2);
    EXPECT_EQ(d2.remaining(), 0u);
    EXPECT_EQ(s.homeTeam.rerolls, 6);
    EXPECT_EQ(s.awayTeam.rerolls, 0);
    auto c2 = chefEvents(ev2);
    ASSERT_EQ(c2.size(), 2u);
    EXPECT_EQ(c2[0].targetId, 0); EXPECT_EQ(c2[0].die2, 666);
    EXPECT_EQ(c2[1].targetId, 1); EXPECT_EQ(c2[1].die2, 111);
}

// Ve 2. poločase zisky kuchaře propadnou a odebrané se vrátí (ř. 937-943), pak kuchař hází znovu.
TEST(MasterChef, ChefSecondHalfResets) {
    const TeamRoster h = chefRoster(3, true), a = chefRoster(3, false);
    GameState s;
    FixedDiceRoller d1({4, 1, 6});
    setupHalf(s, h, a, TeamSide::AWAY, &d1);
    ASSERT_EQ(s.homeTeam.rerolls, 5);
    ASSERT_EQ(s.awayTeam.rerolls, 1);
    s.homeTeam.rerolls = 2;   // část spotřebována v 1. poločase
    s.half = 2;
    FixedDiceRoller d2({1, 1, 1});
    setupHalf(s, h, a, TeamSide::HOME, &d2);
    EXPECT_EQ(d2.remaining(), 0u);
    EXPECT_EQ(s.homeTeam.rerolls, 3);
    EXPECT_EQ(s.awayTeam.rerolls, 3);
    // a nový hod ve 2. poločase opravdu působí
    s.half = 2;
    FixedDiceRoller d3({6, 1, 1});
    setupHalf(s, h, a, TeamSide::HOME, &d3);
    EXPECT_EQ(s.homeTeam.rerolls, 4);
    EXPECT_EQ(s.awayTeam.rerolls, 2);
}

TEST(MasterChef, ChefNotOnDriveRestart) {
    const TeamRoster h = chefRoster(3, true), a = chefRoster(3, true);
    GameState s;
    FixedDiceRoller d1({1, 1, 1, 1, 1, 1});
    setupHalf(s, h, a, TeamSide::AWAY, &d1);
    s.homeTeam.rerolls = 2;
    s.awayTeam.rerolls = 1;
    FixedDiceRoller none({});
    EXPECT_NO_THROW(setupDrive(s, h, a, TeamSide::HOME, &none));
    EXPECT_EQ(s.homeTeam.rerolls, 2);
    EXPECT_EQ(s.awayTeam.rerolls, 1);
}

TEST(MasterChef, NoChefRollsNoDice) {
    GameState s;
    FixedDiceRoller none({});
    EXPECT_NO_THROW(setupHalf(s, chefRoster(3, false), chefRoster(2, false), TeamSide::AWAY, &none));
    EXPECT_EQ(s.homeTeam.rerolls, 3);
    EXPECT_EQ(s.awayTeam.rerolls, 2);
}

// Bez kostek (Python setup_half) kuchař nehází: přehozy podle soupisky (krok 4 doplní kostky).
// Hranice prahu 4+: kostka 3 není úspěch, kostka 4 je (mutace >=3 i >=5 test shodí).
TEST(MasterChef, ThresholdBoundaryFourPlus) {
    clearChefCounter();
    GameState s;
    FixedDiceRoller dice({3, 3, 3});
    std::vector<GameEvent> ev;
    setupHalf(s, chefRoster(3, true), chefRoster(3, false), TeamSide::HOME, &dice, &ev);
    EXPECT_EQ(dice.remaining(), 0u);
    EXPECT_EQ(s.homeTeam.rerolls, 3);
    EXPECT_EQ(s.awayTeam.rerolls, 3);
    ASSERT_EQ(chefEvents(ev).size(), 1u);
    EXPECT_EQ(chefEvents(ev)[0].roll, 0);

    GameState t;
    FixedDiceRoller dice2({3, 4, 3});
    std::vector<GameEvent> ev2;
    setupHalf(t, chefRoster(3, true), chefRoster(3, false), TeamSide::HOME, &dice2, &ev2);
    EXPECT_EQ(dice2.remaining(), 0u);
    EXPECT_EQ(t.homeTeam.rerolls, 4);
    EXPECT_EQ(t.awayTeam.rerolls, 2);
    ASSERT_EQ(chefEvents(ev2).size(), 1u);
    EXPECT_EQ(chefEvents(ev2)[0].roll, 1);
}

// Logovaná hra: událost kuchaře je v turnLogs, 1 za poločas na stranu s kuchařem; bez kuchaře žádná.
TEST(MasterChef, LoggedGameHasChefEventPerHalf) {
    for (int mode = 0; mode < 3; ++mode) {   // 0 nikdo, 1 jen domácí, 2 oba
        TeamRoster h = chefRoster(3, mode >= 1);
        TeamRoster a = chefRoster(3, mode == 2);
        DiceRoller dice(777 + mode);
        LoggedGameResult lgr = simulateGameLogged(
            h, a,
            [&dice](const GameState& st) { return randomPolicy(st, dice); },
            [&dice](const GameState& st) { return randomPolicy(st, dice); },
            dice);
        int perSide[2] = {0, 0};
        for (const auto& t : lgr.turnLogs)
            for (const auto& e : t.events)
                if (e.type == GameEvent::Type::MASTER_CHEF) ++perSide[e.targetId];
        EXPECT_EQ(perSide[0], mode >= 1 ? 2 : 0) << "mode " << mode;
        EXPECT_EQ(perSide[1], mode == 2 ? 2 : 0) << "mode " << mode;
    }
}

// Hra bez kuchaře: do turnLogs nepřibývá nic ze setupHalf. KO_RECOVERY se emituje jen v setupHalfOrDrive (positivní
//   kontrola níže: setupHalf ho do vektoru dá), takže v logu hry být nesmí; log se musí chovat jako před kuchařem.
TEST(MasterChef, LoggedGameWithoutChefLogsNoSetupEvents) {
    GameState s;
    FixedDiceRoller d0({});
    setupHalf(s, getHumanRoster(), getOrcRoster(), TeamSide::HOME, &d0);
    s.players[0].setState(PlayerState::KO);
    FixedDiceRoller d1({6});
    std::vector<GameEvent> ev;
    setupHalf(s, getHumanRoster(), getOrcRoster(), TeamSide::AWAY, &d1, &ev);
    int ko = 0;
    for (const auto& e : ev) if (e.type == GameEvent::Type::KO_RECOVERY) ++ko;
    ASSERT_EQ(ko, 1) << "pozitivní kontrola: setupHalf KO_RECOVERY emituje";

    for (uint32_t seed = 900; seed < 930; ++seed) {
        DiceRoller dice(seed);
        LoggedGameResult lgr = simulateGameLogged(
            getHumanRoster(), getOrcRoster(),
            [&dice](const GameState& st) { return randomPolicy(st, dice); },
            [&dice](const GameState& st) { return randomPolicy(st, dice); },
            dice);
        for (const auto& t : lgr.turnLogs)
            for (const auto& e : t.events) {
                EXPECT_NE(e.type, GameEvent::Type::MASTER_CHEF) << "seed " << seed;
                EXPECT_NE(e.type, GameEvent::Type::KO_RECOVERY) << "seed " << seed;
            }
    }
}

TEST(MasterChef, ChefNeedsDice) {
    GameState s;
    EXPECT_NO_THROW(setupHalf(s, chefRoster(3, true), chefRoster(2, true), TeamSide::AWAY, nullptr));
    EXPECT_EQ(s.homeTeam.rerolls, 3);
    EXPECT_EQ(s.awayTeam.rerolls, 2);
}
