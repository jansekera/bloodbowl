// Volitelné dovednosti jako otázka kouči (uživatel 14.12.2026: „bb nachystej všech 5 bodů na to at jsou správně
// implementované jako volitelné“) — Shadowing, Dodge na Defender Stumbles, Break Tackle, Kick, Dump-Off. AI rozhoduje
// heuristikou, kouč v živé partii odpovídá (CoachChoiceScope). PHP protějšky: ShadowingKoucTest a další.
#include <gtest/gtest.h>
#include "test_support.h"
#include "bb/move_handler.h"
#include "bb/helpers.h"
#include "bb/coach_choice.h"

using namespace bb;
using bb::test::placePlayer;

namespace {

// Domácí AG 3 MA 6 (id 1) na (5,5) uhýbá na (4,5) (cíl 3+, hod 4 projde); hosté se Shadowing MA 6 (id 12) na (6,5).
GameState shadowState(bool two = false) {
    GameState gs;
    gs.phase = GamePhase::PLAY;
    gs.activeTeam = TeamSide::HOME;
    placePlayer(gs, 1, {5, 5}, TeamSide::HOME);
    placePlayer(gs, 12, {6, 5}, TeamSide::AWAY);
    gs.getPlayer(12).skills.add(SkillName::Shadowing);
    if (two) {
        placePlayer(gs, 13, {6, 6}, TeamSide::AWAY);
        gs.getPlayer(13).skills.add(SkillName::Shadowing);
        gs.getPlayer(13).stats.movement = 7;
    }
    return gs;
}

}  // namespace

// Shadowing (ř. 8455-8469): AI vstoupí; kouč po úspěšném hodu (1+1 + 6 − 6 = 2 ≤ 7) smí zůstat.
TEST(VolitelneShadowing, AiFollowsCoachMayStay) {
    {
        auto gs = shadowState();
        FixedDiceRoller dice({4, 1, 1});
        resolveMoveStep(gs, 1, {4, 5}, dice, nullptr);
        EXPECT_EQ(gs.getPlayer(12).position, (Position{5, 5}));
    }
    {
        auto gs = shadowState();
        FixedDiceRoller dice({4, 1, 1});
        CoachChoiceScope scope(TeamSide::AWAY, {});
        try {
            resolveMoveStep(gs, 1, {4, 5}, dice, nullptr);
            FAIL() << "čekala se otázka";
        } catch (const CoachChoicePending& q) {
            EXPECT_EQ(q.question, CoachQuestion::USE_SHADOWING);
            EXPECT_EQ(q.playerId, 12);
            EXPECT_EQ(q.target, 505);
        }
    }
    auto gs = shadowState();
    FixedDiceRoller dice({4, 1, 1});
    CoachChoiceScope scope(TeamSide::AWAY, {0});
    resolveMoveStep(gs, 1, {4, 5}, dice, nullptr);
    EXPECT_EQ(gs.getPlayer(12).position, (Position{6, 5})) << "kouč: zůstat";
    EXPECT_EQ(gs.getPlayer(1).position, (Position{4, 5}));
}

// Dva stínující: zkusí jen jeden (ř. 8468-8469). AI vyšší MA; kouč odmítne prvního (MA 7) a vezme druhého.
TEST(VolitelneShadowing, OnlyOneOfTwoAttempts) {
    {
        auto gs = shadowState(true);
        FixedDiceRoller dice({4, 1, 1});
        resolveMoveStep(gs, 1, {4, 5}, dice, nullptr);
        EXPECT_EQ(gs.getPlayer(13).position, (Position{5, 5})) << "AI: MA 7";
        EXPECT_EQ(gs.getPlayer(12).position, (Position{6, 5}));
    }
    auto gs = shadowState(true);
    FixedDiceRoller dice({4, 1, 1});
    CoachChoiceScope scope(TeamSide::AWAY, {0, 1, 1});   // 13 ne, 12 zkusí, vstoupí
    resolveMoveStep(gs, 1, {4, 5}, dice, nullptr);
    EXPECT_EQ(gs.getPlayer(12).position, (Position{5, 5}));
    EXPECT_EQ(gs.getPlayer(13).position, (Position{6, 6}));
}

// Break Tackle (ř. 7987-7991 „MAY use his Strength … once per turn“): ST 4, AG 2 na (5,5) → (4,5): s AG 4+, se ST 2+;
// hod 2. AI použije; kouč smí šetřit (pak pád a Break Tackle zůstane).
namespace {
GameState breakTackleState() {
    GameState gs;
    gs.phase = GamePhase::PLAY;
    gs.activeTeam = TeamSide::HOME;
    placePlayer(gs, 1, {5, 5}, TeamSide::HOME);
    gs.getPlayer(1).stats.strength = 4;
    gs.getPlayer(1).stats.agility = 2;
    gs.getPlayer(1).skills.add(SkillName::BreakTackle);
    placePlayer(gs, 12, {6, 5}, TeamSide::AWAY);
    return gs;
}
}  // namespace

TEST(VolitelneBreakTackle, AiUsesCoachMaySave) {
    {
        auto gs = breakTackleState();
        FixedDiceRoller dice({2});
        EXPECT_FALSE(resolveMoveStep(gs, 1, {4, 5}, dice, nullptr).turnover);
        EXPECT_TRUE(gs.getPlayer(1).breakTackleUsedThisTurn);
    }
    {
        auto gs = breakTackleState();
        FixedDiceRoller dice({2});
        CoachChoiceScope scope(TeamSide::HOME, {});
        try {
            resolveMoveStep(gs, 1, {4, 5}, dice, nullptr);
            FAIL() << "čekala se otázka";
        } catch (const CoachChoicePending& q) {
            EXPECT_EQ(q.question, CoachQuestion::USE_BREAK_TACKLE);
            EXPECT_EQ(q.roll, 4);
            EXPECT_EQ(q.target, 2);
        }
    }
    auto gs = breakTackleState();
    FixedDiceRoller dice({2, 1, 1, 1, 1});
    CoachChoiceScope scope(TeamSide::HOME, {0, 0});   // šetřit; přehoz nechat
    EXPECT_TRUE(resolveMoveStep(gs, 1, {4, 5}, dice, nullptr).turnover);
    EXPECT_FALSE(gs.getPlayer(1).breakTackleUsedThisTurn);
}

// Kick (ř. 8211-8213 „you MAY choose to halve the number of squares that the ball scatters“): AI půlí, kouč kopajících
// volí po hodu rozptylu (zná obě místa dopadu). Hosté kopou, kopáč s Kick na (18,7) mimo lajnu a křídla.
#include "bb/kickoff_handler.h"
namespace {
GameState kickState() {
    GameState gs;
    gs.phase = GamePhase::KICKOFF;
    gs.kickingTeam = TeamSide::AWAY;
    gs.activeTeam = TeamSide::AWAY;
    placePlayer(gs, 12, {18, 7}, TeamSide::AWAY);
    gs.getPlayer(12).skills.add(SkillName::Kick);
    placePlayer(gs, 1, {3, 7}, TeamSide::HOME);
    return gs;
}
int kickDist(const std::vector<GameEvent>& ev) {
    for (const auto& e : ev)
        if (e.type == GameEvent::Type::KICKOFF) return e.roll;
    return -1;
}
}  // namespace

TEST(VolitelneKick, AiHalvesCoachMayNot) {
    {
        auto gs = kickState();
        FixedDiceRoller dice(std::vector<int>(40, 6));
        std::vector<GameEvent> ev;
        resolveKickoff(gs, dice, &ev);
        EXPECT_EQ(kickDist(ev), 3) << "AI: 6 → 3";
    }
    {
        auto gs = kickState();
        FixedDiceRoller dice(std::vector<int>(40, 6));
        CoachChoiceScope scope(TeamSide::AWAY, {});
        try {
            resolveKickoff(gs, dice, nullptr);
            FAIL() << "čekala se otázka";
        } catch (const CoachChoicePending& q) {
            EXPECT_EQ(q.question, CoachQuestion::USE_KICK);
            EXPECT_EQ(q.roll, 6);
            EXPECT_NE(q.target, q.otherId) << "dvě různá místa dopadu";
        }
    }
    auto gs = kickState();
    FixedDiceRoller dice(std::vector<int>(40, 6));
    CoachChoiceScope scope(TeamSide::AWAY, {0}, /*bothSides=*/false);
    std::vector<GameEvent> ev;
    try {
        resolveKickoff(gs, dice, &ev);
    } catch (const CoachChoicePending&) {
        // další otázky výkopu (tabulka …) test nezajímají
    }
    EXPECT_EQ(kickDist(ev), 6) << "kouč: celý rozptyl";
}

// Dump-Off (ř. 8093-8103; P375 — dřív v C++ chyběl, P311): AI hází, jen když je riziko přihrávky menší než riziko
// bloku; kouč nosiče volí komu / nic. Útočník domácí (5,5), nosič hostů s Dump-Off AG 3 (6,5), spoluhráči (8,5) a (8,7).
#include "bb/block_handler.h"
namespace {
GameState dumpOffState(int attST, bool carrierBlock) {
    GameState gs;
    gs.phase = GamePhase::PLAY;
    gs.activeTeam = TeamSide::HOME;
    placePlayer(gs, 1, {5, 5}, TeamSide::HOME);
    gs.getPlayer(1).stats.strength = static_cast<int8_t>(attST);
    placePlayer(gs, 12, {6, 5}, TeamSide::AWAY);
    gs.getPlayer(12).skills.add(SkillName::DumpOff);
    if (carrierBlock) gs.getPlayer(12).skills.add(SkillName::Block);
    placePlayer(gs, 13, {8, 5}, TeamSide::AWAY);
    placePlayer(gs, 14, {8, 7}, TeamSide::AWAY);
    gs.ball = BallState::carried({6, 5}, 12);
    return gs;
}
bool dumped(const std::vector<GameEvent>& ev) {
    for (const auto& e : ev)
        if (e.type == GameEvent::Type::SKILL_USED && e.roll == static_cast<int>(SkillName::DumpOff)) return true;
    return false;
}
}  // namespace

TEST(VolitelneDumpOff, AiThrowsOnlyWhenTheBlockIsRiskier) {
    {
        auto gs = dumpOffState(3, true);   // stejná síla, nosič s Block ⇒ blok méně riskantní
        FixedDiceRoller dice(std::vector<int>(20, 3));
        std::vector<GameEvent> ev;
        resolveBlock(gs, BlockParams{1, 12, false, false}, dice, &ev);
        EXPECT_FALSE(dumped(ev));
    }
    auto gs = dumpOffState(7, false);   // 3 kostky, volí útočník
    FixedDiceRoller dice({4, 4, 3, 3, 3, 3, 3, 3});   // přihrávka 4 (cíl 4+), chytání 4 (3+), blok Pushed
    std::vector<GameEvent> ev;
    resolveBlock(gs, BlockParams{1, 12, false, false}, dice, &ev);
    EXPECT_TRUE(dumped(ev));
    EXPECT_EQ(gs.ball.carrierId, 13);
}

TEST(VolitelneDumpOff, CoachChoosesWhomOrNobody) {
    {
        auto gs = dumpOffState(7, false);
        FixedDiceRoller dice(std::vector<int>(20, 3));
        CoachChoiceScope scope(TeamSide::AWAY, {});
        try {
            resolveBlock(gs, BlockParams{1, 12, false, false}, dice, nullptr);
            FAIL() << "čekala se otázka";
        } catch (const CoachChoicePending& q) {
            EXPECT_EQ(q.question, CoachQuestion::DUMP_OFF_TARGET);
            EXPECT_EQ(q.roll, 2);
            EXPECT_EQ(q.target, 1) << "AI doporučí prvního";
        }
    }
    {
        auto gs = dumpOffState(7, false);
        FixedDiceRoller dice(std::vector<int>(20, 3));
        CoachChoiceScope scope(TeamSide::AWAY, {0});
        std::vector<GameEvent> ev;
        resolveBlock(gs, BlockParams{1, 12, false, false}, dice, &ev);
        EXPECT_FALSE(dumped(ev));
    }
    auto gs = dumpOffState(7, false);
    FixedDiceRoller dice({4, 4, 3, 3, 3, 3, 3, 3});
    CoachChoiceScope scope(TeamSide::AWAY, {2});
    resolveBlock(gs, BlockParams{1, 12, false, false}, dice, nullptr);
    EXPECT_EQ(gs.ball.carrierId, 14);
}
