#include <gtest/gtest.h>
#include "bb/move_handler.h"
#include "bb/helpers.h"

using namespace bb;

static void placePlayer(GameState& gs, int id, Position pos, TeamSide side,
                         int ma = 6, int st = 3, int ag = 3, int av = 8) {
    Player& p = gs.getPlayer(id);
    EXPECT_EQ(p.teamSide, side) << "placePlayer: id " << id << " patří druhé straně (strana se bere z id, R10 6.12.)";
    p.state = PlayerState::STANDING;
    p.position = pos;
    p.stats = {static_cast<int8_t>(ma), static_cast<int8_t>(st),
               static_cast<int8_t>(ag), static_cast<int8_t>(av)};
    p.movementRemaining = static_cast<int8_t>(ma);
}

TEST(MoveHandler, SimpleMove) {
    GameState gs;
    gs.phase = GamePhase::PLAY;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    FixedDiceRoller dice({});
    auto result = resolveMoveStep(gs, 1, {11, 7}, dice, nullptr);
    EXPECT_TRUE(result.success);
    EXPECT_FALSE(result.turnover);
    EXPECT_EQ(gs.getPlayer(1).position, (Position{11, 7}));
    EXPECT_EQ(gs.getPlayer(1).movementRemaining, 5);
}

TEST(MoveHandler, MoveToOccupiedFails) {
    GameState gs;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    placePlayer(gs, 2, {11, 7}, TeamSide::HOME);
    FixedDiceRoller dice({});
    auto result = resolveMoveStep(gs, 1, {11, 7}, dice, nullptr);
    EXPECT_FALSE(result.success);
    EXPECT_EQ(gs.getPlayer(1).position, (Position{10, 7})); // didn't move
}

TEST(MoveHandler, MoveNotAdjacentFails) {
    GameState gs;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    FixedDiceRoller dice({});
    auto result = resolveMoveStep(gs, 1, {12, 7}, dice, nullptr);
    EXPECT_FALSE(result.success);
}

TEST(MoveHandler, DodgeRequired) {
    GameState gs;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    placePlayer(gs, 12, {9, 7}, TeamSide::AWAY); // enemy TZ at source
    // Dodge: AG3 target 4. Roll 5 → success
    FixedDiceRoller dice({5});
    auto result = resolveMoveStep(gs, 1, {11, 7}, dice, nullptr);
    EXPECT_TRUE(result.success);
    EXPECT_EQ(gs.getPlayer(1).position, (Position{11, 7}));
}

TEST(MoveHandler, DodgeFails) {
    GameState gs;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    placePlayer(gs, 12, {9, 7}, TeamSide::AWAY);
    // Dodge: AG3 target 4. Roll 2 → fail → turnover
    // Armor: 3+3=6 ≤ 8, not broken
    FixedDiceRoller dice({2, 3, 3});
    auto result = resolveMoveStep(gs, 1, {11, 7}, dice, nullptr);
    EXPECT_FALSE(result.success);
    EXPECT_TRUE(result.turnover);
    EXPECT_EQ(gs.getPlayer(1).position, (Position{11, 7})); // fell at dest
    EXPECT_EQ(gs.getPlayer(1).state, PlayerState::PRONE);
}

TEST(MoveHandler, DodgeRerollWithDodgeSkill) {
    GameState gs;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    gs.getPlayer(1).skills.add(SkillName::Dodge);
    placePlayer(gs, 12, {9, 7}, TeamSide::AWAY);
    // Dodge target 3 (AG3 + Dodge -1). Roll 2 → fail, Dodge reroll: 4 → success
    FixedDiceRoller dice({2, 4});
    auto result = resolveMoveStep(gs, 1, {11, 7}, dice, nullptr);
    EXPECT_TRUE(result.success);
}

TEST(MoveHandler, TackleNegatesDodgeReroll) {
    GameState gs;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    gs.getPlayer(1).skills.add(SkillName::Dodge);
    placePlayer(gs, 12, {9, 7}, TeamSide::AWAY);
    gs.getPlayer(12).skills.add(SkillName::Tackle);
    // Tackle negates the Dodge re-roll AND the Dodge -1. AG3 is 4+ from
    // the table with +1 for making the dodge => target 3; a roll of 2 fails.
    // Armour: 3+3=6
    FixedDiceRoller dice({2, 3, 3});
    auto result = resolveMoveStep(gs, 1, {11, 7}, dice, nullptr);
    EXPECT_TRUE(result.turnover);
}

TEST(MoveHandler, GFISuccess) {
    GameState gs;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    gs.getPlayer(1).movementRemaining = 0; // needs GFI
    // GFI target 2. Roll 3 → success
    FixedDiceRoller dice({3});
    auto result = resolveMoveStep(gs, 1, {11, 7}, dice, nullptr);
    EXPECT_TRUE(result.success);
    EXPECT_EQ(gs.getPlayer(1).movementRemaining, -1);
}

TEST(MoveHandler, GFIFails) {
    GameState gs;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    gs.getPlayer(1).movementRemaining = 0;
    // GFI target 2. Roll 1 → fail → turnover
    // Armor: 3+3=6
    FixedDiceRoller dice({1, 3, 3});
    auto result = resolveMoveStep(gs, 1, {11, 7}, dice, nullptr);
    EXPECT_TRUE(result.turnover);
    EXPECT_EQ(gs.getPlayer(1).state, PlayerState::PRONE);
}

TEST(MoveHandler, SureFeetReroll) {
    GameState gs;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    gs.getPlayer(1).movementRemaining = 0;
    gs.getPlayer(1).skills.add(SkillName::SureFeet);
    // GFI: roll 1 (fail), SureFeet reroll: 4 (success)
    FixedDiceRoller dice({1, 4});
    auto result = resolveMoveStep(gs, 1, {11, 7}, dice, nullptr);
    EXPECT_TRUE(result.success);
}

TEST(MoveHandler, GFIBlizzardTarget3) {
    GameState gs;
    gs.weather = Weather::BLIZZARD;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    gs.getPlayer(1).movementRemaining = 0;
    // GFI target 3 in blizzard. Roll 2 → fail
    FixedDiceRoller dice({2, 3, 3}); // GFI fail + armor
    auto result = resolveMoveStep(gs, 1, {11, 7}, dice, nullptr);
    EXPECT_TRUE(result.turnover);
}

TEST(MoveHandler, SprintAllows3GFI) {
    GameState gs;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    gs.getPlayer(1).skills.add(SkillName::Sprint);
    gs.getPlayer(1).movementRemaining = -2; // already used 2 GFI
    // Third GFI should be allowed with Sprint
    FixedDiceRoller dice({4}); // GFI success
    auto result = resolveMoveStep(gs, 1, {11, 7}, dice, nullptr);
    EXPECT_TRUE(result.success);
    EXPECT_EQ(gs.getPlayer(1).movementRemaining, -3);
}

TEST(MoveHandler, NoSprintLimitsTo2GFI) {
    GameState gs;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    gs.getPlayer(1).movementRemaining = -2; // already used 2 GFI, no Sprint
    FixedDiceRoller dice({});
    auto result = resolveMoveStep(gs, 1, {11, 7}, dice, nullptr);
    EXPECT_FALSE(result.success); // can't GFI a third time without Sprint
}

TEST(MoveHandler, PickupOnMove) {
    GameState gs;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    gs.ball = BallState::onGround({11, 7});
    // Move to (11,7) where ball is. Pickup: AG3 target 3. Roll 4 → success
    FixedDiceRoller dice({4});
    auto result = resolveMoveStep(gs, 1, {11, 7}, dice, nullptr);
    EXPECT_TRUE(result.success);
    EXPECT_TRUE(gs.ball.isHeld);
    EXPECT_EQ(gs.ball.carrierId, 1);
}

TEST(MoveHandler, PickupFailOnMove) {
    GameState gs;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    gs.ball = BallState::onGround({11, 7});
    // Pickup fail: roll 1 → turnover. Bounce: D8=3 → (12,7)
    FixedDiceRoller dice({1, 3});
    auto result = resolveMoveStep(gs, 1, {11, 7}, dice, nullptr);
    EXPECT_TRUE(result.turnover);
    EXPECT_FALSE(gs.ball.isHeld);
}

TEST(MoveHandler, StandUpCosts3MA) {
    GameState gs;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    gs.getPlayer(1).state = PlayerState::PRONE;
    FixedDiceRoller dice({});
    auto result = resolveStandUp(gs, 1, dice, nullptr);
    EXPECT_TRUE(result.success);
    EXPECT_EQ(gs.getPlayer(1).state, PlayerState::STANDING);
    EXPECT_EQ(gs.getPlayer(1).movementRemaining, 3); // 6 - 3
}

// BB2016 (rules_bb2016.txt, l. 691-695): under 3 MA the player does NOT simply
// fail -- he rolls 4+. This test used to pin the old, wrong behaviour (an
// automatic fail), which meant a Treeman with MA 2 never stood up: 0 of 911
// knockdowns over 750 games, and 0.3 % across every MA on the 3 000-game
// corpus. Fixed 2026-08-21, see evidence/task_queue.md (P45).
TEST(MoveHandler, StandUpUnder3MA_Rolls4Plus) {
    GameState gs;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    gs.getPlayer(1).state = PlayerState::PRONE;
    gs.getPlayer(1).movementRemaining = 2;
    FixedDiceRoller dice({4});
    auto result = resolveStandUp(gs, 1, dice, nullptr);
    EXPECT_TRUE(result.success);
    EXPECT_EQ(gs.getPlayer(1).state, PlayerState::STANDING);
    EXPECT_EQ(gs.getPlayer(1).movementRemaining, 0);  // further steps are GFI
}

TEST(MoveHandler, StandUpUnder3MA_FailsOn3AndIsNotTurnover) {
    GameState gs;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    gs.getPlayer(1).state = PlayerState::PRONE;
    gs.getPlayer(1).movementRemaining = 2;
    FixedDiceRoller dice({3});
    auto result = resolveStandUp(gs, 1, dice, nullptr);
    EXPECT_FALSE(result.success);
    EXPECT_FALSE(result.turnover);   // l. 694-695, explicitly not a turnover
    EXPECT_EQ(gs.getPlayer(1).state, PlayerState::PRONE);
}

TEST(MoveHandler, JumpUpFreeStandUp) {
    GameState gs;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    gs.getPlayer(1).state = PlayerState::PRONE;
    gs.getPlayer(1).skills.add(SkillName::JumpUp);
    FixedDiceRoller dice({});
    auto result = resolveStandUp(gs, 1, dice, nullptr);
    EXPECT_TRUE(result.success);
    EXPECT_EQ(gs.getPlayer(1).state, PlayerState::STANDING);
    EXPECT_EQ(gs.getPlayer(1).movementRemaining, 6); // no MA cost
}

TEST(MoveHandler, MoveBallCarrierUpdatesBallPos) {
    GameState gs;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    gs.ball = BallState::carried({10, 7}, 1);
    FixedDiceRoller dice({});
    auto result = resolveMoveStep(gs, 1, {11, 7}, dice, nullptr);
    EXPECT_TRUE(result.success);
    EXPECT_EQ(gs.ball.position, (Position{11, 7}));
}

// P77 (30.09.2026), port PHP 6a6537ef. Break Tackle, r. 7987-7991: "may only
// be used once per turn" -- C++ ho pouzival na kazdy uhyb.
TEST(MoveHandler, P77BreakTackleIsSpentOnTheFirstDodge) {
    GameState gs;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME, 6, 4, 2, 8);   // ST4 AG2
    gs.getPlayer(1).skills.add(SkillName::BreakTackle);
    placePlayer(gs, 12, {9, 7}, TeamSide::AWAY);
    // se Silou: 7 - 4 - 1 = 2+; hod 2 projde
    FixedDiceRoller dice({2});
    auto result = resolveMoveStep(gs, 1, {11, 7}, dice, nullptr);
    ASSERT_TRUE(result.success);
    EXPECT_TRUE(gs.getPlayer(1).breakTackleUsedThisTurn);
    // dalsi uhyb uz s Obratnosti: 7 - 2 - 1 = 4+
    EXPECT_EQ(calculateDodgeTarget(gs, gs.getPlayer(1), {12, 7}, {11, 7}), 4);
}

// P165 (07.10.2026) — Sure Feet, ř. 8541-8542: "A player may only use the Sure Feet skill once
// per turn." Druhý nepovedený GFI v témže kole už přehodit nejde (uživatel 18.09.: ověřit, až
// ho soupiska dostane — skaven TV1500 má Gutter Runnera se Sure Feet a Sprintem).
TEST(MoveHandler, SureFeetRerollsOnlyOneGfiPerTurn) {
    GameState gs;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    gs.homeTeam.rerolls = 0;                                  // ať nezasáhne týmový přehoz
    gs.getPlayer(1).movementRemaining = 0;
    gs.getPlayer(1).skills.add(SkillName::SureFeet);
    gs.getPlayer(1).skills.add(SkillName::Sprint);            // tři GFI v kole
    // 1. GFI: 1 → přehoz Sure Feet 4 (projde). 2. GFI: 1 → přehoz už není; další kostka (6) jde
    // na brnění (6+1 = 7, neprorazí). Kdyby engine přehazoval podruhé, ta šestka by GFI zachránila
    // a turnover by nenastal — kostky tedy starou a správnou mechaniku rozliší.
    FixedDiceRoller dice({1, 4, 1, 6, 1, 1, 1, 1, 1, 1});
    auto first = resolveMoveStep(gs, 1, {11, 7}, dice, nullptr);
    ASSERT_TRUE(first.success);
    auto second = resolveMoveStep(gs, 1, {12, 7}, dice, nullptr);
    EXPECT_TRUE(second.turnover) << "druhý neúspěšný GFI v kole se nepřehazuje";
    EXPECT_NE(gs.getPlayer(1).state, PlayerState::STANDING);
}

// ---------------------------------------------------------------------------
// P145 (e), 13.10.2026: událost hodu nesla v `roll` jen CÍLOVÉ číslo, padlá kostka
// v ní nebyla vůbec -- výpis partie 02.10. psal „DODGE potřeba 3+ -> OK“ a co
// padlo, se nedalo dohledat. `die1` = kostka, která platí; u přehozu skillem
// nese SKILL_USED nový hod (`die1`) i původní (`die2`).
// ---------------------------------------------------------------------------
static const GameEvent* firstEvent(const std::vector<GameEvent>& evs, GameEvent::Type t) {
    for (const auto& e : evs) if (e.type == t) return &e;
    return nullptr;
}

TEST(MoveHandler, P145DodgeEventCarriesTheDieThatWasRolled) {
    GameState gs;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    placePlayer(gs, 12, {9, 7}, TeamSide::AWAY);
    FixedDiceRoller dice({5});   // AG3 úhyb do volného pole: cíl 3, padlo 5
    std::vector<GameEvent> evs;
    resolveMoveStep(gs, 1, {11, 7}, dice, &evs);
    const GameEvent* e = firstEvent(evs, GameEvent::Type::DODGE);
    ASSERT_NE(e, nullptr);
    EXPECT_EQ(e->roll, 3) << "`roll` dál nese cílové číslo";
    EXPECT_EQ(e->die1, 5) << "`die1` má nést padlou kostku";
}

TEST(MoveHandler, P145SkillRerollEventCarriesBothTheNewAndTheOriginalDie) {
    GameState gs;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    gs.getPlayer(1).skills.add(SkillName::Dodge);
    placePlayer(gs, 12, {9, 7}, TeamSide::AWAY);
    FixedDiceRoller dice({2, 4});   // 2 neprojde, Dodge přehodí na 4
    std::vector<GameEvent> evs;
    resolveMoveStep(gs, 1, {11, 7}, dice, &evs);
    const GameEvent* s = firstEvent(evs, GameEvent::Type::SKILL_USED);
    ASSERT_NE(s, nullptr);
    EXPECT_EQ(s->die1, 4);
    EXPECT_EQ(s->die2, 2);
    const GameEvent* e = firstEvent(evs, GameEvent::Type::DODGE);
    ASSERT_NE(e, nullptr);
    EXPECT_EQ(e->die1, 4) << "platí přehozená kostka";
}

TEST(MoveHandler, P145GfiEventCarriesTheDieThatWasRolled) {
    GameState gs;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    gs.getPlayer(1).movementRemaining = 0;
    FixedDiceRoller dice({6});
    std::vector<GameEvent> evs;
    resolveMoveStep(gs, 1, {11, 7}, dice, &evs);
    const GameEvent* e = firstEvent(evs, GameEvent::Type::GFI);
    ASSERT_NE(e, nullptr);
    EXPECT_EQ(e->die1, 6);
}
