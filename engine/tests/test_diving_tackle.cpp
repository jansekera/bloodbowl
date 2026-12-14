// Diving Tackle podle ř. 8072-8085 (review 12. 12. 2026 L8 = N3; uživatel 14. 12. „3 přidej dotaz taky“). Dřív −2
// k úhybu vždy a skokan si nelehl. Teď:
// - „MAY use this skill AFTER an opposing player attempts to dodge“ — volba po hodu: AI skočí, jen když −2 obrátí
//   úspěch v neúspěch; kouče se zeptá (USE_DIVING_TACKLE);
// - „Placed Prone in the square VACATED by the dodging player“ — v obou výsledcích úhybu, bez zbroje;
// - „may be used on a re-rolled dodge if not declared for use on the first Dodge roll“; vyhlášený platí i pro přehoz.
// Domácí AG 3 (id 1) na (5,5) uhýbá na (4,5) bez zón: cíl 3+, se skokem 5+. Hosté s Diving Tackle (id 12) na (6,5).
// PHP: tests/Engine/DivingTacklePravidlaTest.php.
#include <gtest/gtest.h>
#include "test_support.h"
#include "bb/move_handler.h"
#include "bb/helpers.h"
#include "bb/coach_choice.h"

using namespace bb;
using bb::test::placePlayer;

namespace {

GameState dtState(bool dodgeSkill = false) {
    GameState gs;
    gs.phase = GamePhase::PLAY;
    gs.activeTeam = TeamSide::HOME;
    placePlayer(gs, 1, {5, 5}, TeamSide::HOME);
    placePlayer(gs, 12, {6, 5}, TeamSide::AWAY);
    gs.getPlayer(12).skills.add(SkillName::DivingTackle);
    if (dodgeSkill) gs.getPlayer(1).skills.add(SkillName::Dodge);
    return gs;
}

bool dtUsed(const std::vector<GameEvent>& ev) {
    for (const auto& e : ev)
        if (e.type == GameEvent::Type::SKILL_USED && e.roll == static_cast<int>(SkillName::DivingTackle)) return true;
    return false;
}

} // namespace

TEST(DivingTackle, AiTacklesWhenItTurnsSuccessIntoFailure) {
    auto gs = dtState();
    FixedDiceRoller dice({4, 1, 1});   // 4: bez skoku projde, se skokem ne; zbroj 1+1
    std::vector<GameEvent> ev;
    auto r = resolveMoveStep(gs, 1, {4, 5}, dice, &ev);
    EXPECT_TRUE(r.turnover);
    EXPECT_EQ(gs.getPlayer(1).position, (Position{4, 5}));
    EXPECT_EQ(gs.getPlayer(12).position, (Position{5, 5})) << "opuštěné pole";
    EXPECT_EQ(gs.getPlayer(12).state, PlayerState::PRONE);
    EXPECT_TRUE(dtUsed(ev));
}

TEST(DivingTackle, NoTackleWhenTheDodgePassesAnyway) {
    auto gs = dtState();
    FixedDiceRoller dice({5});
    auto r = resolveMoveStep(gs, 1, {4, 5}, dice, nullptr);
    EXPECT_FALSE(r.turnover);
    EXPECT_EQ(gs.getPlayer(12).position, (Position{6, 5}));
    EXPECT_EQ(gs.getPlayer(12).state, PlayerState::STANDING);
}

TEST(DivingTackle, NoTackleWhenTheDodgeFailsAnyway) {
    auto gs = dtState();
    FixedDiceRoller dice({2, 1, 1});
    auto r = resolveMoveStep(gs, 1, {4, 5}, dice, nullptr);
    EXPECT_TRUE(r.turnover);
    EXPECT_EQ(gs.getPlayer(12).state, PlayerState::STANDING);
}

// Skok na první hod platí i pro přehoz Dodge: 4 ⇒ skok, přehoz 4 < 5 ⇒ pád (bez skoku by přehoz 4 prošel).
TEST(DivingTackle, DeclaredTackleAppliesToTheReroll) {
    auto gs = dtState(true);
    FixedDiceRoller dice({4, 4, 1, 1});
    auto r = resolveMoveStep(gs, 1, {4, 5}, dice, nullptr);
    EXPECT_TRUE(r.turnover);
    EXPECT_EQ(gs.getPlayer(12).position, (Position{5, 5}));
}

// Skok na první hod, přehoz 5 projde: úhyb se povedl, skokan přesto leží v opuštěném poli.
TEST(DivingTackle, TacklerProneEvenWhenTheRerollSucceeds) {
    auto gs = dtState(true);
    FixedDiceRoller dice({4, 5});
    auto r = resolveMoveStep(gs, 1, {4, 5}, dice, nullptr);
    EXPECT_FALSE(r.turnover);
    EXPECT_EQ(gs.getPlayer(1).position, (Position{4, 5}));
    EXPECT_EQ(gs.getPlayer(12).position, (Position{5, 5}));
    EXPECT_EQ(gs.getPlayer(12).state, PlayerState::PRONE);
}

// První hod 2 selže sám (skok nevyhlášen); přehoz 4 by prošel ⇒ skok až na přehoz (ř. 8082-8083).
TEST(DivingTackle, TackleOnTheRerollOnly) {
    auto gs = dtState(true);
    FixedDiceRoller dice({2, 4, 1, 1});
    auto r = resolveMoveStep(gs, 1, {4, 5}, dice, nullptr);
    EXPECT_TRUE(r.turnover);
    EXPECT_EQ(gs.getPlayer(12).position, (Position{5, 5}));
}

// Skokan s míčem si lehne ⇒ míč se odrazí z opuštěného pole (D8 1 = sever ⇒ (5,4)).
TEST(DivingTackle, TacklerWithTheBallDropsIt) {
    auto gs = dtState();
    gs.ball = BallState::carried({6, 5}, 12);
    FixedDiceRoller dice({4, 1, 1, 1});
    resolveMoveStep(gs, 1, {4, 5}, dice, nullptr);
    EXPECT_FALSE(gs.ball.isHeld);
    EXPECT_EQ(gs.ball.position, (Position{5, 4}));
}

// Kouč skokana: otázka jen v hodu, který skok obrátí; „ne“ ⇒ úhyb projde.
TEST(DivingTackle, CoachIsAskedAndMayDecline) {
    {
        auto gs = dtState();
        FixedDiceRoller dice({4});
        CoachChoiceScope scope(TeamSide::AWAY, {});
        try {
            resolveMoveStep(gs, 1, {4, 5}, dice, nullptr);
            FAIL() << "čekala se otázka";
        } catch (const CoachChoicePending& q) {
            EXPECT_EQ(q.question, CoachQuestion::USE_DIVING_TACKLE);
            EXPECT_EQ(q.playerId, 12);
            EXPECT_EQ(q.otherId, 1);
            EXPECT_EQ(q.roll, 4);
            EXPECT_EQ(q.target, 3);
        }
    }
    {
        auto gs = dtState();
        FixedDiceRoller dice({4});
        CoachChoiceScope scope(TeamSide::AWAY, {0});
        auto r = resolveMoveStep(gs, 1, {4, 5}, dice, nullptr);
        EXPECT_FALSE(r.turnover);
        EXPECT_EQ(gs.getPlayer(12).state, PlayerState::STANDING);
    }
    {
        auto gs = dtState();
        FixedDiceRoller dice({5});
        CoachChoiceScope scope(TeamSide::AWAY, {});
        EXPECT_FALSE(resolveMoveStep(gs, 1, {4, 5}, dice, nullptr).turnover) << "hod 5 projde i se skokem ⇒ bez otázky";
    }
}

// Dva skokani, kouč prvního odmítne ⇒ otázka na druhého; skočí jen jeden (ř. 8079-8081).
TEST(DivingTackle, OnlyOneOfTwoTacklers) {
    auto gs = dtState();
    placePlayer(gs, 13, {6, 6}, TeamSide::AWAY);
    gs.getPlayer(13).skills.add(SkillName::DivingTackle);
    FixedDiceRoller dice({4, 1, 1});
    CoachChoiceScope scope(TeamSide::AWAY, {0, 1});
    auto r = resolveMoveStep(gs, 1, {4, 5}, dice, nullptr);
    EXPECT_TRUE(r.turnover);
    EXPECT_EQ(gs.getPlayer(12).state, PlayerState::STANDING);
    EXPECT_EQ(gs.getPlayer(13).position, (Position{5, 5}));
}

// Shadowing nenásleduje do pole, kde leží skokan.
TEST(DivingTackle, ShadowerCannotFollowOntoTheTackler) {
    auto gs = dtState(true);
    placePlayer(gs, 13, {6, 4}, TeamSide::AWAY);
    gs.getPlayer(13).skills.add(SkillName::Shadowing);
    FixedDiceRoller dice({4, 6, 1, 1});   // 4 ⇒ skok; přehoz 6 projde; stín 1+1 by následoval
    resolveMoveStep(gs, 1, {4, 5}, dice, nullptr);
    EXPECT_EQ(gs.getPlayer(12).position, (Position{5, 5}));
    EXPECT_EQ(gs.getPlayer(13).position, (Position{6, 4}));
}

// Ocenění AI dál počítá −2 (optimálně použitý skok dává tutéž šanci).
TEST(DivingTackle, ValuationTargetKeepsTheMinusTwo) {
    auto gs = dtState();
    EXPECT_EQ(calculateDodgeTarget(gs, gs.getPlayer(1), {4, 5}, {5, 5}), 5);
    EXPECT_EQ(calculateDodgeTarget(gs, gs.getPlayer(1), {4, 5}, {5, 5}, false), 3);
}
