#include <gtest/gtest.h>
#include "test_support.h"
#include "bb/big_guy_handler.h"
#include "bb/move_handler.h"
#include "bb/action_resolver.h"
#include "bb/helpers.h"
#include "bb/pathfinder.h"
#include "bb/rules_engine.h"
#include <vector>

using namespace bb;
using bb::test::placePlayer;

static GameState makeGameState() {
    GameState gs;
    gs.phase = GamePhase::PLAY;
    gs.activeTeam = TeamSide::HOME;
    gs.homeTeam.side = TeamSide::HOME;
    gs.awayTeam.side = TeamSide::AWAY;
    gs.homeTeam.rerolls = 0;
    gs.homeTeam.turnNumber = 1;
    return gs;
}

// ===== BONEHEAD TESTS =====

TEST(BigGuyHandler, BoneHeadPass) {
    auto gs = makeGameState();
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    gs.getPlayer(1).skills.add(SkillName::BoneHead);

    FixedDiceRoller dice({4});  // Pass on 2+
    auto result = resolveBigGuyCheck(gs, 1, ActionType::MOVE, dice, nullptr);

    EXPECT_FALSE(result.actionBlocked);
    EXPECT_TRUE(result.proceed);
    EXPECT_FALSE(gs.getPlayer(1).lostTacklezones);
}

TEST(BigGuyHandler, BoneHeadFail) {
    auto gs = makeGameState();
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    gs.getPlayer(1).skills.add(SkillName::BoneHead);

    FixedDiceRoller dice({1});  // Fail
    auto result = resolveBigGuyCheck(gs, 1, ActionType::MOVE, dice, nullptr);

    EXPECT_TRUE(result.actionBlocked);
    EXPECT_FALSE(result.proceed);
    EXPECT_TRUE(gs.getPlayer(1).lostTacklezones);
    EXPECT_TRUE(gs.getPlayer(1).hasActed);
    EXPECT_TRUE(gs.getPlayer(1).hasMoved);
}

// ===== REALLY STUPID TESTS =====

TEST(BigGuyHandler, ReallyStupidWithAlly) {
    auto gs = makeGameState();
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    gs.getPlayer(1).skills.add(SkillName::ReallyStupid);
    placePlayer(gs, 2, {11, 7}, TeamSide::HOME);  // adjacent ally

    FixedDiceRoller dice({2});  // Pass with ally (need 2+)
    auto result = resolveBigGuyCheck(gs, 1, ActionType::MOVE, dice, nullptr);

    EXPECT_FALSE(result.actionBlocked);
}

TEST(BigGuyHandler, ReallyStupidAlone) {
    auto gs = makeGameState();
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    gs.getPlayer(1).skills.add(SkillName::ReallyStupid);
    // No adjacent allies

    FixedDiceRoller dice({3});  // Fail alone (need 4+)
    auto result = resolveBigGuyCheck(gs, 1, ActionType::MOVE, dice, nullptr);

    EXPECT_TRUE(result.actionBlocked);
    EXPECT_TRUE(gs.getPlayer(1).lostTacklezones);
}

TEST(BigGuyHandler, ReallyStupidAlonePass) {
    auto gs = makeGameState();
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    gs.getPlayer(1).skills.add(SkillName::ReallyStupid);

    FixedDiceRoller dice({4});  // Pass alone (need 4+)
    auto result = resolveBigGuyCheck(gs, 1, ActionType::MOVE, dice, nullptr);

    EXPECT_FALSE(result.actionBlocked);
}

// ===== WILD ANIMAL TESTS =====

// Block/Blitz gets +2, so the check needs a 2+ -- but it IS rolled: a
// natural 1 fails even when hitting (a roll of 1 before modifiers always
// fails). The old code skipped the roll for Block/Blitz entirely.
TEST(BigGuyHandler, WildAnimalNaturalOneFailsEvenOnBlock) {
    auto gs = makeGameState();
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    gs.getPlayer(1).skills.add(SkillName::WildAnimal);

    FixedDiceRoller dice({1});
    auto result = resolveBigGuyCheck(gs, 1, ActionType::BLOCK, dice, nullptr);

    EXPECT_TRUE(result.actionBlocked);
    EXPECT_FALSE(gs.getPlayer(1).lostTacklezones);  // keeps tackle zones
}

TEST(BigGuyHandler, WildAnimalPassesBlockOnTwo) {
    auto gs = makeGameState();
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    gs.getPlayer(1).skills.add(SkillName::WildAnimal);

    FixedDiceRoller dice({2});  // 2 + 2 = 4 -> passes
    auto result = resolveBigGuyCheck(gs, 1, ActionType::BLITZ, dice, nullptr);

    EXPECT_FALSE(result.actionBlocked);
}

TEST(BigGuyHandler, WildAnimalFailMove) {
    auto gs = makeGameState();
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    gs.getPlayer(1).skills.add(SkillName::WildAnimal);

    FixedDiceRoller dice({3});  // no bonus without Block/Blitz -> needs 4+
    auto result = resolveBigGuyCheck(gs, 1, ActionType::MOVE, dice, nullptr);

    EXPECT_TRUE(result.actionBlocked);
    // WildAnimal keeps tacklezones
    EXPECT_FALSE(gs.getPlayer(1).lostTacklezones);
    EXPECT_TRUE(gs.getPlayer(1).hasActed);
}

TEST(BigGuyHandler, WildAnimalPassesMoveOnFour) {
    auto gs = makeGameState();
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    gs.getPlayer(1).skills.add(SkillName::WildAnimal);

    FixedDiceRoller dice({4});
    auto result = resolveBigGuyCheck(gs, 1, ActionType::MOVE, dice, nullptr);

    EXPECT_FALSE(result.actionBlocked);
}

// ===== TAKE ROOT TESTS =====

// ⛔ TA2 (24.08.2026): `TakeRootOnlyMove` drive CERTIFIKOVAL vadu -- prazdne
// kostky a komentar "Block: no roll needed" tvrdily, ze Treeman blokuje BEZ
// rizika. BB2016 l. 8572-8573: "Immediately after declaring AN ACTION with
// this player, roll a D6" -- tedy i na BLOCK. Nahrazeno testy hranice.

TEST(BigGuyHandler, TakeRootRollsOnEveryDeclaredAction) {
    for (ActionType at : {ActionType::MOVE, ActionType::BLOCK, ActionType::BLITZ,
                          ActionType::PASS, ActionType::HAND_OFF, ActionType::FOUL}) {
        auto gs = makeGameState();
        placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
        gs.getPlayer(1).skills.add(SkillName::TakeRoot);
        FixedDiceRoller dice({1});           // jedina kostka: hod se MUSI spotrebovat
        resolveBigGuyCheck(gs, 1, at, dice, nullptr);
        EXPECT_TRUE(gs.getPlayer(1).rooted)
            << "hod na Take Root se u akce " << static_cast<int>(at) << " vubec nehodil";
    }
}

TEST(BigGuyHandler, TakeRootFailedBlockActionMayStillBlock) {
    // l. 8580-8582: "The player may block adjacent players without
    // following-up as part of a Block Action."
    auto gs = makeGameState();
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    gs.getPlayer(1).skills.add(SkillName::TakeRoot);
    FixedDiceRoller dice({1});
    auto result = resolveBigGuyCheck(gs, 1, ActionType::BLOCK, dice, nullptr);
    EXPECT_FALSE(result.actionBlocked);
    EXPECT_TRUE(gs.getPlayer(1).rooted);
    EXPECT_EQ(gs.getPlayer(1).movementRemaining, 0);   // l. 8574-8575: MA = 0
}

TEST(BigGuyHandler, TakeRootFailedBlitzMayNotBlock) {
    // l. 8582-8584: "if a player fails his Take Root roll as part of a Blitz
    // Action he may not block that turn"
    auto gs = makeGameState();
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    gs.getPlayer(1).skills.add(SkillName::TakeRoot);
    FixedDiceRoller dice({1});
    auto result = resolveBigGuyCheck(gs, 1, ActionType::BLITZ, dice, nullptr);
    EXPECT_TRUE(result.actionBlocked);
    EXPECT_TRUE(gs.getPlayer(1).rooted);
}

TEST(BigGuyHandler, TakeRootFailMove) {
    auto gs = makeGameState();
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    gs.getPlayer(1).skills.add(SkillName::TakeRoot);

    FixedDiceRoller dice({1});  // Fail on MOVE
    auto result = resolveBigGuyCheck(gs, 1, ActionType::MOVE, dice, nullptr);

    EXPECT_TRUE(result.actionBlocked);
}

TEST(BigGuyHandler, TakeRootPassesOnTwoPlus) {
    // druha strana hranice: 2+ a hraje se normalne
    auto gs = makeGameState();
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    gs.getPlayer(1).skills.add(SkillName::TakeRoot);
    FixedDiceRoller dice({2});
    auto result = resolveBigGuyCheck(gs, 1, ActionType::MOVE, dice, nullptr);
    EXPECT_FALSE(result.actionBlocked);
    EXPECT_FALSE(gs.getPlayer(1).rooted);
}

TEST(BigGuyHandler, TakeRootPersistsAcrossTurns) {
    // l. 8574-8576: MA je 0 "until a drive ends, or he is Knocked Down or
    // Placed Prone" -- tedy NE jen na tu jednu akci.
    auto gs = makeGameState();
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    gs.getPlayer(1).skills.add(SkillName::TakeRoot);
    gs.getPlayer(1).stats.movement = 2;
    FixedDiceRoller dice({1});
    resolveBigGuyCheck(gs, 1, ActionType::MOVE, dice, nullptr);
    ASSERT_TRUE(gs.getPlayer(1).rooted);

    gs.resetPlayersForNewTurn(TeamSide::HOME);
    EXPECT_TRUE(gs.getPlayer(1).rooted)   << "zakorenení skoncilo uz pristi kolo";
    EXPECT_EQ(gs.getPlayer(1).movementRemaining, 0);
}

TEST(BigGuyHandler, TakeRootEndsWhenKnockedDown) {
    auto gs = makeGameState();
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    gs.getPlayer(1).skills.add(SkillName::TakeRoot);
    gs.getPlayer(1).stats.movement = 2;
    FixedDiceRoller dice({1});
    resolveBigGuyCheck(gs, 1, ActionType::MOVE, dice, nullptr);
    ASSERT_TRUE(gs.getPlayer(1).rooted);

    gs.getPlayer(1).setState(PlayerState::PRONE);   // "or he is Knocked Down"
    EXPECT_FALSE(gs.getPlayer(1).rooted) << "koreny maji skoncit hned pri srazeni (P68)";
    gs.resetPlayersForNewTurn(TeamSide::HOME);
    EXPECT_FALSE(gs.getPlayer(1).rooted);
}

TEST(BigGuyHandler, P68RootedWhileProneStaysRootedIntoTheNextTurn) {
    // Lezici Treeman ohlasi akci, hodi 1 (zakorenen VLEZE) a nevstane.
    // Nikdo ho nesrazil ani nepolozil => koreny trvaji (r. 8574-8576).
    // Reset na zacatku kola je dosud mazal kazdemu, kdo nestal.
    auto gs = makeGameState();
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    gs.getPlayer(1).skills.add(SkillName::TakeRoot);
    gs.getPlayer(1).state = PlayerState::PRONE;
    gs.getPlayer(1).rooted = true;

    gs.resetPlayersForNewTurn(TeamSide::HOME);
    EXPECT_TRUE(gs.getPlayer(1).rooted) << "reset kola smazal koreny lezicimu";
    EXPECT_EQ(gs.getPlayer(1).movementRemaining, 0);
}

// ===== BLOODLUST TESTS =====

TEST(BigGuyHandler, BloodlustPass) {
    auto gs = makeGameState();
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    gs.getPlayer(1).skills.add(SkillName::Bloodlust);

    FixedDiceRoller dice({2});  // Pass (2+)
    auto result = resolveBigGuyCheck(gs, 1, ActionType::MOVE, dice, nullptr);

    EXPECT_FALSE(result.actionBlocked);
}

// ============================================================================
// TA10 (24.08.2026) -- BB2016 l. 7929-7947. Puvodni testy certifikovaly, ze
// kousnuti je AUTO-KO Thralla a ze upir bez Thralla jde do KO, a ani jedno
// nebylo turnover. Pravidlo rika neco jineho na obou stranach.
// ============================================================================

// P71 (30.09.2026): hod 1 upira jen HLADOVI (akci dokonci); kousnuti je az
// `feedBloodlust` na konci akce. Pravidla kousnuti (TA10) hlidaji tytez testy.
static void makeHungry(GameState& gs, int id) {
    FixedDiceRoller one({1});
    auto r = resolveBigGuyCheck(gs, id, ActionType::MOVE, one, nullptr);
    ASSERT_FALSE(r.actionBlocked) << "hladovy upir akci DOKONCI";
    ASSERT_FALSE(r.turnover) << "pri ohlaseni se jeste nekouse";
    ASSERT_TRUE(gs.getPlayer(id).bloodlustHungry);
}

TEST(BigGuyHandler, BloodlustBiteIsAnInjuryRollNotAnAutoKO) {
    // l. 7939-7941: "make an INJURY ROLL on the Thrall treating any casualty
    // roll as Badly Hurt. The injury will not cause a turnover unless the
    // Thrall was holding the ball."
    auto gs = makeGameState();
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    gs.getPlayer(1).skills.add(SkillName::Bloodlust);
    placePlayer(gs, 2, {11, 7}, TeamSide::HOME);   // Thrall
    makeHungry(gs, 1);

    FixedDiceRoller dice({1, 2});                   // zraneni 1+2 = 3 => jen Stunned
    EXPECT_FALSE(feedBloodlust(gs, 1, dice, nullptr));
    EXPECT_EQ(gs.getPlayer(2).state, PlayerState::STUNNED)
        << "kousnuti je hod na zraneni, ne automaticke KO";
    EXPECT_FALSE(gs.getPlayer(1).bloodlustHungry);
}

TEST(BigGuyHandler, BloodlustBiteOfTheBallCarrierIsATurnover) {
    // tataz veta, druha strana: "unless the Thrall WAS HOLDING THE BALL"
    auto gs = makeGameState();
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    gs.getPlayer(1).skills.add(SkillName::Bloodlust);
    placePlayer(gs, 2, {11, 7}, TeamSide::HOME);
    gs.ball.isHeld = true; gs.ball.carrierId = 2; gs.ball.position = {11, 7};
    makeHungry(gs, 1);

    FixedDiceRoller dice({1, 2, 3, 4, 5, 6, 1, 2});
    EXPECT_TRUE(feedBloodlust(gs, 1, dice, nullptr));
}

TEST(BigGuyHandler, BloodlustWithNoThrallSendsTheVampireToRESERVESAndIsATurnover) {
    // l. 7942-7945: "Failure to bite a Thrall IS A TURNOVER and requires you to
    // feed on a spectator -- move the Vampire to the RESERVES BOX."
    auto gs = makeGameState();
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    gs.getPlayer(1).skills.add(SkillName::Bloodlust);
    makeHungry(gs, 1);                               // zadny soused

    FixedDiceRoller dice({});
    EXPECT_TRUE(feedBloodlust(gs, 1, dice, nullptr));
    EXPECT_EQ(gs.getPlayer(1).state, PlayerState::OFF_PITCH)
        << "rezervy, ne KO -- z KO se vraci hodem 4+";
}

TEST(BigGuyHandler, BloodlustMayBiteAProneOrStunnedThrall) {
    // l. 7938-7939: Thrall smi byt "standing, PRONE OR STUNNED".
    auto gs = makeGameState();
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    gs.getPlayer(1).skills.add(SkillName::Bloodlust);
    placePlayer(gs, 2, {11, 7}, TeamSide::HOME);
    gs.getPlayer(2).state = PlayerState::PRONE;
    makeHungry(gs, 1);

    FixedDiceRoller dice({1, 2});
    EXPECT_FALSE(feedBloodlust(gs, 1, dice, nullptr));
    EXPECT_NE(gs.getPlayer(1).state, PlayerState::OFF_PITCH);
}

// ============================================================================
// P71 (30.09.2026) -- KDY se krmi. r. 7929-7936: "the Vampire ... may continue
// with the declared Action ... at the END OF THE ACTION, before actually
// passing, handing off or scoring, the Vampire must feed". Vzor PHP 9e980cac.
// ============================================================================
static GameState vampState() {
    auto gs = makeGameState();
    gs.phase = GamePhase::PLAY;
    gs.activeTeam = TeamSide::HOME;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);    // upir MA6
    gs.getPlayer(1).skills.add(SkillName::Bloodlust);
    placePlayer(gs, 2, {13, 7}, TeamSide::HOME);    // Thrall
    placePlayer(gs, 3, {3, 3}, TeamSide::HOME);     // jiny hrac
    return gs;
}

TEST(BigGuyHandler, P71AHungryVampireFinishesHisMoveAndFeedsWhenTheNextPlayerActs) {
    auto gs = vampState();
    FixedDiceRoller d1({1});                        // hladovy
    auto r1 = executeAction(gs, {ActionType::MOVE, 1, -1, {11, 7}}, d1, nullptr);
    EXPECT_FALSE(r1.turnover);
    EXPECT_EQ(gs.getPlayer(1).position, (Position{11, 7})) << "hladovy upir se nepohnul";
    FixedDiceRoller d2({});
    executeAction(gs, {ActionType::MOVE, 1, -1, {12, 7}}, d2, nullptr);   // doslo k Thrallovi
    ASSERT_TRUE(gs.getPlayer(1).bloodlustHungry) << "krmil se uprostred sve akce";

    FixedDiceRoller d3({1, 2});                     // kousnuti: zraneni 3 = Stunned
    auto r3 = executeAction(gs, {ActionType::MOVE, 3, -1, {4, 3}}, d3, nullptr);
    EXPECT_FALSE(r3.turnover);
    EXPECT_FALSE(gs.getPlayer(1).bloodlustHungry);
    EXPECT_EQ(gs.getPlayer(2).state, PlayerState::STUNNED);
    EXPECT_EQ(gs.getPlayer(3).position, (Position{4, 3})) << "dalsi hrac uz nejednal";
}

TEST(BigGuyHandler, P71AHungryVampireWithoutAThrallIsATurnoverWhenTheNextPlayerActs) {
    auto gs = vampState();
    FixedDiceRoller d1({1});
    executeAction(gs, {ActionType::MOVE, 1, -1, {9, 7}}, d1, nullptr);    // od Thralla
    FixedDiceRoller d2({});
    auto r = executeAction(gs, {ActionType::MOVE, 3, -1, {4, 3}}, d2, nullptr);
    EXPECT_TRUE(r.turnover);
    EXPECT_EQ(gs.getPlayer(1).state, PlayerState::OFF_PITCH);
    EXPECT_EQ(gs.getPlayer(3).position, (Position{3, 3})) << "po turnoveru jednal dalsi hrac";
}

TEST(BigGuyHandler, P71AHungryVampireFeedsBeforeTheHandOff) {
    auto gs = vampState();
    gs.getPlayer(2).position = {20, 7};             // Thrall daleko
    placePlayer(gs, 4, {11, 7}, TeamSide::HOME);    // prijemce -- je to taky Thrall!
    gs.ball = BallState::carried({10, 7}, 1);
    FixedDiceRoller d1({1, 1, 2, 6, 6});            // hladovy; kousne prijemce (3 = Stunned)
    executeAction(gs, {ActionType::MOVE, 1, -1, {10, 7}}, d1, nullptr);
    FixedDiceRoller d2({1, 2, 6, 6});
    auto r = executeAction(gs, {ActionType::HAND_OFF, 1, 4, {11, 7}}, d2, nullptr);
    (void)r;
    EXPECT_FALSE(gs.getPlayer(1).bloodlustHungry) << "pred predanim se nekrmil";
    EXPECT_EQ(gs.getPlayer(4).state, PlayerState::STUNNED) << "kousnuti ma prijit PRED predanim";
}

TEST(BigGuyHandler, P71ADeclaredBlockWithNoThrallBesideIsNotThrownSoHeCanWalk) {
    auto gs = vampState();
    placePlayer(gs, 12, {9, 7}, TeamSide::AWAY);
    FixedDiceRoller d1({1});
    auto r = executeAction(gs, {ActionType::BLOCK, 1, 12, {9, 7}}, d1, nullptr);
    EXPECT_FALSE(r.turnover);
    EXPECT_TRUE(gs.getPlayer(1).bloodlustHungry);
    EXPECT_FALSE(gs.getPlayer(1).hasActed) << "Block -> Move: aktivace zustava otevrena";
    EXPECT_EQ(gs.getPlayer(12).state, PlayerState::STANDING) << "rana se hodila";
}

// ===== LEAP TESTS =====

TEST(MoveHandler, LeapSuccess) {
    auto gs = makeGameState();
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    gs.getPlayer(1).skills.add(SkillName::Leap);

    // Leap to (12, 7) = dist 2. AG3: target = 7-3=4. Roll 5 → success
    FixedDiceRoller dice({5});
    auto result = resolveLeap(gs, 1, {12, 7}, dice, nullptr);

    EXPECT_TRUE(result.success);
    EXPECT_FALSE(result.turnover);
    EXPECT_EQ(gs.getPlayer(1).position, (Position{12, 7}));
}

TEST(MoveHandler, LeapFail) {
    auto gs = makeGameState();
    gs.homeTeam.rerolls = 0;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    gs.getPlayer(1).skills.add(SkillName::Leap);

    // Leap AG3: target 4. Roll 2 → fail
    // Armor: 2D6=7 vs AV8 → no break
    FixedDiceRoller dice({2, 3, 4});
    auto result = resolveLeap(gs, 1, {12, 7}, dice, nullptr);

    EXPECT_TRUE(result.turnover);
    EXPECT_EQ(gs.getPlayer(1).state, PlayerState::PRONE);
    EXPECT_EQ(gs.getPlayer(1).position, (Position{12, 7}));
}

TEST(MoveHandler, LeapWithVeryLongLegs) {
    auto gs = makeGameState();
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    gs.getPlayer(1).skills.add(SkillName::Leap);
    gs.getPlayer(1).skills.add(SkillName::VeryLongLegs);

    // AG3 + VLL: target = 7-3-1=3. Roll 3 → success
    FixedDiceRoller dice({3});
    auto result = resolveLeap(gs, 1, {12, 7}, dice, nullptr);

    EXPECT_TRUE(result.success);
    EXPECT_FALSE(result.turnover);
}

TEST(MoveHandler, LeapIgnoresTZ) {
    auto gs = makeGameState();
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    gs.getPlayer(1).skills.add(SkillName::Leap);
    // Enemy adjacent to start — no dodge needed for leap
    placePlayer(gs, 12, {10, 8}, TeamSide::AWAY);

    // Leap to (12,7), but TZ at (12,7)? No, enemy at (10,8) is 2 squares away from (12,7)
    // Target = 7-3 = 4. Roll 4 → success
    FixedDiceRoller dice({4});
    auto result = resolveLeap(gs, 1, {12, 7}, dice, nullptr);

    EXPECT_TRUE(result.success);
    EXPECT_FALSE(result.turnover);
}

// ===== TENTACLES TESTS =====

// ============================================================================
// TA8 / TA9 (24.08.2026): oba skilly mely UPLNE JINOU kostkovou mechaniku, nez
// pisi pravidla, a testy tu vadnou verzi certifikovaly vcetne vypoctu v
// komentari. Prepsano na text BB2016.
// ============================================================================

TEST(MoveHandler, TentaclesCaughtOnFiveOrLess) {
    // l. 8588-8591: "The opposing player rolls 2D6 ADDING THEIR OWN player's ST
    // and SUBTRACTING the Tentacles player's ST. If the final result is 5 OR
    // LESS, then the moving player is held firm."
    // Do 24.08. se hral protihod D6 vs D6 -- jine rozdeleni i jina citlivost.
    auto gs = makeGameState();
    gs.homeTeam.rerolls = 0;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME, 6, 3, 3, 8);   // ST3 utika
    placePlayer(gs, 12, {10, 8}, TeamSide::AWAY, 6, 5, 1, 9);  // ST5 chapadla
    gs.getPlayer(12).skills.add(SkillName::Tentacles);

    // 2D6 = 3+4 = 7; 7 + ST3 - ST5 = 5 => 5 nebo min => CHYCEN
    FixedDiceRoller dice({3, 4});
    auto result = resolveMoveStep(gs, 1, {11, 7}, dice, nullptr);

    EXPECT_TRUE(result.success);      // neni to turnover, jen konci pohyb
    EXPECT_FALSE(result.turnover);
    EXPECT_EQ(gs.getPlayer(1).position, (Position{10, 7}));
}

TEST(MoveHandler, TentaclesEscapedOnSixOrMore) {
    // druha strana hranice: tentyz rozdil sil, o jednicku vyssi hod
    auto gs = makeGameState();
    gs.homeTeam.rerolls = 0;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME, 6, 3, 3, 8);
    placePlayer(gs, 12, {10, 8}, TeamSide::AWAY, 6, 5, 1, 9);
    gs.getPlayer(12).skills.add(SkillName::Tentacles);

    // 2D6 = 4+4 = 8; 8 + 3 - 5 = 6 => unik. Pak dodge: AG3, cil 4, hod 5.
    FixedDiceRoller dice({4, 4, 5});
    auto result = resolveMoveStep(gs, 1, {11, 7}, dice, nullptr);

    EXPECT_TRUE(result.success);
    EXPECT_EQ(gs.getPlayer(1).position, (Position{11, 7}));
}

// P394 (22.12.2026, kontrola P389 č. 5 L6): chytat smí jen jeden chapadlák a volí kouč soupeře (ř. 8592-8595); AI kouče
//   soupeře bere nejsilnějšího (jako PHP `MoveHandler::chapadlak`). Dřív C++ bral PRVNÍHO v pořadí `getAdjacent`.
//   Slabší ST 2 na (10,6) je v pořadí před silnějším ST 5 na (10,8). Utíká ST 3, 2D6 = 7: proti ST 5 7 + 3 − 5 = 5 ⇒ drží;
//   proti ST 2 by bylo 8 ⇒ utekl a úhyb (6) by prošel. Odhad úniku: ST 5 ⇒ 2D6 ≥ 8 = 15/36; ST 2 ⇒ 2D6 ≥ 5 = 30/36.
TEST(MoveHandler, TentaclesStrongestGrabberHoldsNotTheFirstInOrder) {
    auto gs = makeGameState();
    gs.homeTeam.rerolls = 0;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME, 6, 3, 3, 8);   // ST3 utíká
    placePlayer(gs, 12, {10, 6}, TeamSide::AWAY, 6, 2, 3, 7);  // ST2 chapadla, první v pořadí
    placePlayer(gs, 13, {10, 8}, TeamSide::AWAY, 6, 5, 1, 9);  // ST5 chapadla
    gs.getPlayer(12).skills.add(SkillName::Tentacles);
    gs.getPlayer(13).skills.add(SkillName::Tentacles);
    ASSERT_EQ(strongestTentaclesGrabber(gs, gs.getPlayer(1), {10, 7}), &gs.getPlayer(13));
    EXPECT_NEAR(tentaclesEscape(gs, gs.getPlayer(1), {10, 7}), 15.0 / 36.0, 1e-12);

    FixedDiceRoller dice({3, 4, 6});
    auto result = resolveMoveStep(gs, 1, {11, 7}, dice, nullptr);
    EXPECT_TRUE(result.success);
    EXPECT_FALSE(result.turnover);
    EXPECT_EQ(gs.getPlayer(1).position, (Position{10, 7})) << "drží nejsilnější chapadlák";

    // Pozitivní kontrola: jediný chapadlák ST 2 ⇒ týž hod uteče.
    auto weak = makeGameState();
    weak.homeTeam.rerolls = 0;
    placePlayer(weak, 1, {10, 7}, TeamSide::HOME, 6, 3, 3, 8);
    placePlayer(weak, 12, {10, 6}, TeamSide::AWAY, 6, 2, 3, 7);
    weak.getPlayer(12).skills.add(SkillName::Tentacles);
    EXPECT_NEAR(tentaclesEscape(weak, weak.getPlayer(1), {10, 7}), 30.0 / 36.0, 1e-12);
    FixedDiceRoller dice2({3, 4, 6});
    resolveMoveStep(weak, 1, {11, 7}, dice2, nullptr);
    EXPECT_EQ(weak.getPlayer(1).position, (Position{11, 7})) << "proti ST 2 uteče";
}

// ===== SHADOWING TESTS =====

TEST(MoveHandler, ShadowingFollowsOnSevenOrLess) {
    // l. 8458-8464: "The opposing player rolls 2D6 ADDING THEIR OWN player's
    // movement allowance and SUBTRACTING the Shadowing player's movement
    // allowance. If the final result is 7 OR LESS, the player with Shadowing
    // may move into the square vacated." Do 24.08. tu byl JEDEN D6 a znamenka
    // OBRACENE, takze RYCHLY hráč se stinovani branil HUR misto lip.
    auto gs = makeGameState();
    gs.homeTeam.rerolls = 0;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME, 6, 3, 4, 8);   // MA6 utika
    placePlayer(gs, 12, {10, 8}, TeamSide::AWAY, 8, 3, 3, 8);  // MA8 stinuje
    gs.getPlayer(12).skills.add(SkillName::Shadowing);

    // dodge AG4 cil 3, hod 4 => uspech.
    // 2D6 = 4+3 = 7; 7 + MA6 - MA8 = 5 => 7 nebo min => NASLEDUJE
    FixedDiceRoller dice({4, 4, 3});
    auto result = resolveMoveStep(gs, 1, {11, 7}, dice, nullptr);

    EXPECT_TRUE(result.success);
    EXPECT_EQ(gs.getPlayer(12).position, (Position{10, 7}));
}

TEST(MoveHandler, ShadowingFailsOnEightOrMore) {
    // ⭐ A tady je videt, ze znamenka mela byt obracene: utikajici je RYCHLEJSI
    // (MA8 proti MA6), takze se ma ubranit -- a s opravou se ubrani.
    auto gs = makeGameState();
    gs.homeTeam.rerolls = 0;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME, 8, 3, 4, 8);   // MA8 utika
    placePlayer(gs, 12, {10, 8}, TeamSide::AWAY, 6, 3, 3, 8);  // MA6 stinuje
    gs.getPlayer(12).skills.add(SkillName::Shadowing);

    // dodge AG4 cil 3, hod 4 => uspech.
    // 2D6 = 4+4 = 8; 8 + MA8 - MA6 = 10 => 8 nebo vic => NENASLEDUJE
    FixedDiceRoller dice({4, 4, 4});
    auto result = resolveMoveStep(gs, 1, {11, 7}, dice, nullptr);

    EXPECT_TRUE(result.success);
    EXPECT_EQ(gs.getPlayer(12).position, (Position{10, 8}));
}

// ===== BIG GUY INTEGRATION VIA ACTION RESOLVER =====

TEST(BigGuyHandler, BoneHeadBlockedViaResolver) {
    auto gs = makeGameState();
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    gs.getPlayer(1).skills.add(SkillName::BoneHead);

    Action action{ActionType::MOVE, 1, -1, {11, 7}};

    // BoneHead roll: 1 (fail) → action blocked
    FixedDiceRoller dice({1});
    auto result = resolveAction(gs, action, dice, nullptr);

    EXPECT_TRUE(result.success);  // Not a turnover
    EXPECT_FALSE(result.turnover);
    EXPECT_TRUE(gs.getPlayer(1).hasActed);
    EXPECT_EQ(gs.getPlayer(1).position, (Position{10, 7}));  // Didn't move
}

// ============================================================================
// F12 LEAP (24.08.2026) -- `resolveLeap` byl hotovy a mel tri zelene testy,
// ale NEMEL ZADNEHO VOLAJICIHO: `ActionType::LEAP` neexistoval a nabidka ho
// negenerovala, takze oba wardanceri za cely rok neskocili. Tatáž trida jako
// P45 vstavani: resolver bez nabidky. Tyhle testy hlidaji NABIDKU, ne resolver.
// ============================================================================

TEST(RulesEngine, LeapIsActuallyOfferedToAPlayerWhoHasIt) {
    GameState gs;
    gs.phase = GamePhase::PLAY;
    gs.activeTeam = TeamSide::HOME;
    gs.homeTeam.side = TeamSide::HOME;
    gs.awayTeam.side = TeamSide::AWAY;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME, 7, 3, 4, 7);
    gs.getPlayer(1).skills.add(SkillName::Leap);

    std::vector<Action> actions;
    getAvailableActions(gs, actions);
    int leaps = 0;
    for (const auto& a : actions) if (a.type == ActionType::LEAP) ++leaps;
    EXPECT_GT(leaps, 0) << "Leap se musi objevit v NABIDCE, ne jen v resolveru";
}

TEST(RulesEngine, LeapIsNotOfferedWithoutTheSkill) {
    GameState gs;
    gs.phase = GamePhase::PLAY;
    gs.activeTeam = TeamSide::HOME;
    gs.homeTeam.side = TeamSide::HOME;
    gs.awayTeam.side = TeamSide::AWAY;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME, 7, 3, 4, 7);

    std::vector<Action> actions;
    getAvailableActions(gs, actions);
    for (const auto& a : actions) EXPECT_NE(a.type, ActionType::LEAP);
}

TEST(RulesEngine, LeapReachesTwoSquaresOverAPlayer) {
    // l. 8271-8273: "jump to any empty square within 2 squares EVEN IF IT
    // REQUIRES JUMPING OVER A PLAYER FROM EITHER TEAM"
    GameState gs;
    gs.phase = GamePhase::PLAY;
    gs.activeTeam = TeamSide::HOME;
    gs.homeTeam.side = TeamSide::HOME;
    gs.awayTeam.side = TeamSide::AWAY;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME, 7, 3, 4, 7);
    gs.getPlayer(1).skills.add(SkillName::Leap);
    placePlayer(gs, 12, {11, 7}, TeamSide::AWAY);   // stoji v ceste

    std::vector<Action> actions;
    getAvailableActions(gs, actions);
    bool over = false;
    for (const auto& a : actions)
        if (a.type == ActionType::LEAP && a.target == Position{12, 7}) over = true;
    EXPECT_TRUE(over) << "pres hráče se skakat SMI";
}

TEST(RulesEngine, LeapIsOnlyOfferedOncePerTurn) {
    // l. 8283: "A player may only use the Leap skill ONCE PER TURN."
    GameState gs;
    gs.phase = GamePhase::PLAY;
    gs.activeTeam = TeamSide::HOME;
    gs.homeTeam.side = TeamSide::HOME;
    gs.awayTeam.side = TeamSide::AWAY;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME, 7, 3, 4, 7);
    gs.getPlayer(1).skills.add(SkillName::Leap);
    gs.getPlayer(1).leapUsedThisTurn = true;

    std::vector<Action> actions;
    getAvailableActions(gs, actions);
    for (const auto& a : actions) EXPECT_NE(a.type, ActionType::LEAP);
}

TEST(RulesEngine, LeapCostsTwoSquaresOfMovement) {
    // l. 8273-8274: "Making a leap costs the player TWO squares of movement."
    GameState gs;
    gs.phase = GamePhase::PLAY;
    gs.activeTeam = TeamSide::HOME;
    gs.homeTeam.side = TeamSide::HOME;
    gs.awayTeam.side = TeamSide::AWAY;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME, 7, 3, 4, 7);
    gs.getPlayer(1).skills.add(SkillName::Leap);

    FixedDiceRoller dice({5});   // AG4 => cil 3, hod 5 => cisty skok
    Action a{ActionType::LEAP, 1, -1, {12, 7}};
    auto result = resolveAction(gs, a, dice, nullptr);
    EXPECT_TRUE(result.success);
    EXPECT_EQ(gs.getPlayer(1).position, (Position{12, 7}));
    EXPECT_EQ(gs.getPlayer(1).movementRemaining, 5);   // 7 - 2
    EXPECT_TRUE(gs.getPlayer(1).leapUsedThisTurn);
}

TEST(RulesEngine, ARootedPlayerIsNotOfferedAnythingThatMovesHim) {
    // N11 (24.08.2026): zakaz GFI pro zakorenene zil JEN v nabidce MOVE.
    // Pathfinder a resolveMoveStep o `rooted` nevedeli, takze se zakorenenemu
    // Treemanovi nabidl BLITZ na nesousedni cil a smycka ho pres GFI POSUNULA.
    // l. 8577-8579: "may not Go For It, be pushed back for any reason, or use
    // any skill that would allow him to move out of his current square."
    GameState gs;
    gs.phase = GamePhase::PLAY;
    gs.activeTeam = TeamSide::HOME;
    gs.homeTeam.side = TeamSide::HOME;
    gs.awayTeam.side = TeamSide::AWAY;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME, 2, 6, 1, 10);
    gs.getPlayer(1).skills.add(SkillName::TakeRoot);
    gs.getPlayer(1).skills.add(SkillName::Leap);
    gs.getPlayer(1).rooted = true;
    gs.getPlayer(1).movementRemaining = 0;
    placePlayer(gs, 12, {14, 7}, TeamSide::AWAY);   // ctyri pole daleko

    std::vector<Action> actions;
    getAvailableActions(gs, actions);
    for (const auto& a : actions) {
        EXPECT_NE(a.type, ActionType::MOVE)  << "zakorenený se nehybe";
        EXPECT_NE(a.type, ActionType::LEAP)  << "ani skokem";
        EXPECT_NE(a.type, ActionType::BLITZ) << "ani blitzem na vzdaleny cil";
    }
}

// ============================================================================
// M2 / N13 = P55 (29.08.2026) -- PROPADLA AKCE NESPOTREBUJE TYMOVY LIMIT.
// `resolveAction` vraci `ok()` uz PRED switchem, kdyz big-guy kontrola akci
// zablokuje -- jenze `blitzUsedThisTurn` se nastavuje az UVNITR `case BLITZ`.
// Tym tedy dostane DRUHY blitz za tez kolo.
//
// ⚠️ OPRAVUJE SE PER DOVEDNOST, protoze pravidla nemluvi stejne:
//   Bone-head    (r. 7980-7983) "the player's team LOSES THE DECLARED ACTION
//                for the turn. (So if a Bone-head player declares a Blitz
//                Action and rolls a 1, then the team cannot declare another
//                Blitz Action that turn.)"                        => SPOTREBUJE
//   Really Stupid(r. 8398-8401) tataz veta, vcetne teze zavorky.   => SPOTREBUJE
//   Wild Animal  (r. 8668-8669) "the Action is WASTED."            => SPOTREBUJE
//   Take Root    (r. 8580-8583) mluvi JEN o bloku -- ale mlceni o tymove
//                akci NEODVOLAVA deklaracni pravidlo.              => SPOTREBUJE
//
// ⛔ OPRAVA TEHOZ DNE: nejdriv tu stalo, ze Take Root tymu blitz PONECHAVA,
// podle souhrnu ve fronte. Souhrn ale zahladil vyhradu, kterou audit 24.08.
// zaznamenal: rozhoduje l. 351-352 (a 357-358, 360-362) -- "IMPORTANT: This
// Action may NOT BE DECLARED by more than one player per turn". Limit visi na
// DEKLARACI, ne na dokonceni, a vsechny ctyri hody se hazi az po ni. Vety
// u jednotlivych dovednosti deklaracni pravidlo jen OPAKUJI.
// ============================================================================

// Blitz na sousedniho soupere: kdyby kontrola prosla, byl by to jen blok.
static void placeBlitzPair(GameState& gs) {
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    placePlayer(gs, 12, {11, 7}, TeamSide::AWAY);
}

TEST(BigGuyHandler, M2BoneHeadFailOnBlitzStillCostsTheTeamItsBlitz) {
    auto gs = makeGameState();
    placeBlitzPair(gs);
    gs.getPlayer(1).skills.add(SkillName::BoneHead);

    Action action{ActionType::BLITZ, 1, 12, {11, 7}};
    FixedDiceRoller dice({1});          // Bone-head fail
    auto result = resolveAction(gs, action, dice, nullptr);

    EXPECT_TRUE(result.success);        // propadla akce, ne turnover
    EXPECT_FALSE(result.turnover);
    EXPECT_TRUE(gs.getPlayer(1).hasActed);
    EXPECT_TRUE(gs.homeTeam.blitzUsedThisTurn);
}

TEST(BigGuyHandler, M2ReallyStupidFailOnBlitzStillCostsTheTeamItsBlitz) {
    auto gs = makeGameState();
    placeBlitzPair(gs);
    gs.getPlayer(1).skills.add(SkillName::ReallyStupid);

    Action action{ActionType::BLITZ, 1, 12, {11, 7}};
    FixedDiceRoller dice({1});          // bez asistence cil 4+, 1 propada
    auto result = resolveAction(gs, action, dice, nullptr);

    EXPECT_TRUE(result.success);
    EXPECT_TRUE(gs.homeTeam.blitzUsedThisTurn);
}

TEST(BigGuyHandler, M2WildAnimalFailOnBlitzStillCostsTheTeamItsBlitz) {
    auto gs = makeGameState();
    placeBlitzPair(gs);
    gs.getPlayer(1).skills.add(SkillName::WildAnimal);

    Action action{ActionType::BLITZ, 1, 12, {11, 7}};
    FixedDiceRoller dice({1});          // pri blitzu cil 2+, prirozena 1 propada
    auto result = resolveAction(gs, action, dice, nullptr);

    EXPECT_TRUE(result.success);
    EXPECT_TRUE(gs.homeTeam.blitzUsedThisTurn);
}

// Take Root: MA se nuluje, ale blitz uz byl DEKLAROVAN => tym o nej prisel.
TEST(BigGuyHandler, M2TakeRootFailOnBlitzAlsoCostsTheTeamItsBlitz) {
    auto gs = makeGameState();
    placeBlitzPair(gs);
    gs.getPlayer(1).skills.add(SkillName::TakeRoot);

    Action action{ActionType::BLITZ, 1, 12, {11, 7}};
    FixedDiceRoller dice({1});          // Take Root fail => zakoreni, MA 0
    auto result = resolveAction(gs, action, dice, nullptr);

    EXPECT_TRUE(result.success);
    EXPECT_TRUE(gs.getPlayer(1).rooted);
    EXPECT_TRUE(gs.homeTeam.blitzUsedThisTurn);
}

// Tataz veta pravidel plati na KAZDOU deklarovanou akci s tymovym limitem,
// ne jen na blitz -- "the team loses THE DECLARED ACTION for the turn".
TEST(BigGuyHandler, M2BoneHeadFailOnFoulStillCostsTheTeamItsFoul) {
    auto gs = makeGameState();
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    placePlayer(gs, 12, {11, 7}, TeamSide::AWAY);
    gs.getPlayer(12).state = PlayerState::PRONE;
    gs.getPlayer(1).skills.add(SkillName::BoneHead);

    Action action{ActionType::FOUL, 1, 12, {11, 7}};
    FixedDiceRoller dice({1});
    auto result = resolveAction(gs, action, dice, nullptr);

    EXPECT_TRUE(result.success);
    EXPECT_TRUE(gs.homeTeam.foulUsedThisTurn);
}

// ============================================================================
// M3 / N12 (29.08.2026) -- BONE-HEAD A REALLY STUPID DOSTAVALI TACKLEZONY
// ZPATKY ZADARMO kazde vlastni kolo. `resetPlayersForNewTurn` mazal
// `lostTacklezones` bez ohledu na to, cim byl nastaveny.
//
// Bone-head, r. 7983-7986: "...until he manages to roll a 2 or better at the
// start of a future Action or the drive ends." Really Stupid r. 8402-8405
// totez. Stav tedy NEKONCI zacatkem kola -- konci az USPESNYM HODEM, nebo
// koncem drivu. Hrac, ktereho trener uz znovu neaktivuje, ma TZ ztracene dal.
//
// ⭐ A NALEZ NAVIC, ktery ve fronte ani v auditu 24.08. neni: `lostTacklezones`
// nese DVE RUZNE DELKY TRVANI. Hypnotic Gaze (r. 8185-8188) konci
// "...until the START OF HIS NEXT ACTION or the drive ends" -- tedy skutecne
// pristim kolem obeti. Jeden priznak na obe veci byl na tu delsi kratky.
// Reseni: `lostTacklezones` zustava ucinnym priznakem (ctou ho patnactery
// mista), a pribyva `bigGuyStupefied`, ktery drzi tu DELSI dobu a rika resetu,
// ze tenhle hrac je ma nechat.
//
// Posledni test hlida GAZE -- ten se hybat NESMI.
// ============================================================================

TEST(BigGuyHandler, M3BoneHeadKeepsLostTacklezonesIntoTheNextTurn) {
    auto gs = makeGameState();
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    gs.getPlayer(1).skills.add(SkillName::BoneHead);

    FixedDiceRoller dice({1});
    resolveBigGuyCheck(gs, 1, ActionType::MOVE, dice, nullptr);
    ASSERT_TRUE(gs.getPlayer(1).lostTacklezones);

    gs.resetPlayersForNewTurn(TeamSide::HOME);
    EXPECT_TRUE(gs.getPlayer(1).lostTacklezones);   // r. 7983-7986
    EXPECT_FALSE(gs.getPlayer(1).hasActed);         // aktivaci ale ma
}

TEST(BigGuyHandler, M3BoneHeadGetsTacklezonesBackOnlyByPassingTheRoll) {
    auto gs = makeGameState();
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    gs.getPlayer(1).skills.add(SkillName::BoneHead);

    FixedDiceRoller failRoll({1});
    resolveBigGuyCheck(gs, 1, ActionType::MOVE, failRoll, nullptr);
    gs.resetPlayersForNewTurn(TeamSide::HOME);
    ASSERT_TRUE(gs.getPlayer(1).lostTacklezones);

    FixedDiceRoller passRoll({4});                  // "roll a 2 or better"
    auto r = resolveBigGuyCheck(gs, 1, ActionType::MOVE, passRoll, nullptr);
    EXPECT_FALSE(r.actionBlocked);
    EXPECT_FALSE(gs.getPlayer(1).lostTacklezones);
}

TEST(BigGuyHandler, M3ReallyStupidKeepsLostTacklezonesIntoTheNextTurn) {
    auto gs = makeGameState();
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    gs.getPlayer(1).skills.add(SkillName::ReallyStupid);

    FixedDiceRoller dice({1});                      // sam => cil 4+
    resolveBigGuyCheck(gs, 1, ActionType::MOVE, dice, nullptr);
    ASSERT_TRUE(gs.getPlayer(1).lostTacklezones);

    gs.resetPlayersForNewTurn(TeamSide::HOME);
    EXPECT_TRUE(gs.getPlayer(1).lostTacklezones);   // r. 8402-8405
}

// Stav prezije i kolo, ve kterem hrac lezi -- pravidlo zna jen uspesny hod
// nebo konec drivu, sraz mezi ne nepatri.
TEST(BigGuyHandler, M3BeingKnockedDownDoesNotClearTheBoneHeadState) {
    auto gs = makeGameState();
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    gs.getPlayer(1).skills.add(SkillName::BoneHead);

    FixedDiceRoller dice({1});
    resolveBigGuyCheck(gs, 1, ActionType::MOVE, dice, nullptr);
    gs.getPlayer(1).state = PlayerState::PRONE;
    gs.resetPlayersForNewTurn(TeamSide::HOME);

    EXPECT_TRUE(gs.getPlayer(1).lostTacklezones);
}

// ⛔ P79 (30.09.2026, port PHP 60ba5961): tenhle test dřív hlídal OPAK pravidla
// -- že gaze skončí resetem kola. r. 8185-8188: "...until the start of his NEXT
// ACTION or the drive ends." Začátek kola to není: oběť, která v kole
// neaktivuje, je bez zón dál. Zóny vrací až začátek její akce (test níž).
TEST(BigGuyHandler, P79GazedPlayerKeepsNoTacklezonesThroughTheTurnReset) {
    auto gs = makeGameState();
    // ⚠️ `forEachPlayer` chodi po `squadId(side, n)`, ne po `p.teamSide` --
    // hrac musi mit ID z te squady, jinak ho reset vubec nepotka.
    const int awayId = GameState::squadId(TeamSide::AWAY, 0);
    placePlayer(gs, awayId, {10, 7}, TeamSide::AWAY);
    gs.getPlayer(awayId).lostTacklezones = true;    // obet uspesneho gaze
    // ⭐ a ZADNY bigGuyStupefied -- gaze ho nenastavuje

    gs.resetPlayersForNewTurn(TeamSide::AWAY);
    EXPECT_TRUE(gs.getPlayer(awayId).lostTacklezones);
}

TEST(BigGuyHandler, P79GazedPlayerGetsHisTacklezonesBackAtTheStartOfHisAction) {
    auto gs = makeGameState();
    gs.phase = GamePhase::PLAY;
    gs.activeTeam = TeamSide::HOME;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    gs.getPlayer(1).lostTacklezones = true;          // obet gaze
    gs.resetPlayersForNewTurn(TeamSide::HOME);
    ASSERT_TRUE(gs.getPlayer(1).lostTacklezones);

    Action step{ActionType::MOVE, 1, -1, {11, 7}};
    FixedDiceRoller dice({});
    auto r = resolveAction(gs, step, dice, nullptr);
    EXPECT_TRUE(r.success);
    EXPECT_FALSE(gs.getPlayer(1).lostTacklezones);
    EXPECT_EQ(gs.getPlayer(1).position, (Position{11, 7}));
}

// P93 (30.09.2026): po neuspesnem Bone-head v minulem kole dostane hrac nabidku
// akce -- r. 7983-7986 "at the start of a FUTURE ACTION".
TEST(BigGuyHandler, P93StupefiedBoneHeadIsOfferedAnActionNextTurn) {
    auto gs = makeGameState();
    gs.phase = GamePhase::PLAY;
    gs.activeTeam = TeamSide::HOME;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    gs.getPlayer(1).skills.add(SkillName::BoneHead);
    FixedDiceRoller fail({1});
    resolveBigGuyCheck(gs, 1, ActionType::MOVE, fail, nullptr);
    gs.resetPlayersForNewTurn(TeamSide::HOME);
    std::vector<Action> as;
    getAvailableActions(gs, as);
    int mine = 0;
    for (const auto& a : as) if (a.playerId == 1) ++mine;
    EXPECT_GT(mine, 0) << "hrac po neuspesnem Bone-head nedostal zadnou akci";
}

// P93: a kdyz akci ohlasi a hodi znovu 1, je bez zon a bez akce dal.
TEST(BigGuyHandler, P93StupefiedBoneHeadFailingAgainStaysStupefied) {
    auto gs = makeGameState();
    gs.phase = GamePhase::PLAY;
    gs.activeTeam = TeamSide::HOME;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    gs.getPlayer(1).skills.add(SkillName::BoneHead);
    gs.getPlayer(1).lostTacklezones = true;
    gs.getPlayer(1).bigGuyStupefied = true;
    Action step{ActionType::MOVE, 1, -1, {11, 7}};
    FixedDiceRoller dice({1});
    resolveAction(gs, step, dice, nullptr);
    EXPECT_TRUE(gs.getPlayer(1).lostTacklezones);
    EXPECT_EQ(gs.getPlayer(1).position, (Position{10, 7}));
}

// ============================================================================
// M3b (29.08.2026) -- PODMINKA NAVIC U ASISTENCE REALLY STUPID.
// Vysla najevo az pri M3: `hasAdjacentAlly` zada `!ally->lostTacklezones`,
// jenze pravidlo (r. 8393-8396) zada JEN tri veci:
//   "If there are one or more players from the same team STANDING ADJACENT to
//    the Really Stupid player's square, AND WHO AREN'T REALLY STUPID, then add
//    2 to the D6 roll."
// O tacklezonach ani slovo. Bone-headuv zakaz asistence je vyslovne omezeny na
// "assist another player ON A BLOCK OR FOUL" (r. 7984-7985) -- bonus k hodu
// Really Stupid neni ani jedno.
//
// ⚠️ Dokud se `lostTacklezones` cistilo kazde kolo, kousala ta podminka
// vzacne. M3 ji nechava PRETRVAT, takze od dneska by bone-headed Ogre prestal
// podpirat souseda na cele kolo a vic -- moje oprava tu vadu zhorsila, proto
// se resi hned a ne "az na pravidla".
// ============================================================================

TEST(BigGuyHandler, M3bBoneHeadedAllyStillPropsUpAReallyStupidPlayer) {
    auto gs = makeGameState();
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    placePlayer(gs, 2, {11, 7}, TeamSide::HOME);
    gs.getPlayer(1).skills.add(SkillName::ReallyStupid);
    gs.getPlayer(2).skills.add(SkillName::BoneHead);
    gs.getPlayer(2).lostTacklezones = true;      // soused uz hodil 1
    gs.getPlayer(2).bigGuyStupefied = true;

    // Stoji, sousedi, neni Really Stupid => cil je 2+, ne 4+.
    FixedDiceRoller dice({2});
    auto r = resolveBigGuyCheck(gs, 1, ActionType::MOVE, dice, nullptr);

    EXPECT_FALSE(r.actionBlocked);
    EXPECT_FALSE(gs.getPlayer(1).lostTacklezones);
}

// HRANICE, ktera v pravidlech JE a musi zustat: druhy Really Stupid nepomaha.
TEST(BigGuyHandler, M3bASecondReallyStupidPlayerDoesNotPropHimUp) {
    auto gs = makeGameState();
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    placePlayer(gs, 2, {11, 7}, TeamSide::HOME);
    gs.getPlayer(1).skills.add(SkillName::ReallyStupid);
    gs.getPlayer(2).skills.add(SkillName::ReallyStupid);

    FixedDiceRoller dice({2});                   // bez asistence cil 4+ => propada
    auto r = resolveBigGuyCheck(gs, 1, ActionType::MOVE, dice, nullptr);

    EXPECT_TRUE(r.actionBlocked);
}

// A lezici soused nepomaha -- "STANDING adjacent".
TEST(BigGuyHandler, M3bAProneAllyDoesNotPropHimUp) {
    auto gs = makeGameState();
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    placePlayer(gs, 2, {11, 7}, TeamSide::HOME);
    gs.getPlayer(1).skills.add(SkillName::ReallyStupid);
    gs.getPlayer(2).state = PlayerState::PRONE;

    FixedDiceRoller dice({2});
    auto r = resolveBigGuyCheck(gs, 1, ActionType::MOVE, dice, nullptr);

    EXPECT_TRUE(r.actionBlocked);
}

// P286 (audit goblinů 10.11.2026): ležícímu se Leap nenabízel. ř. 690-695 vstání stojí 3 pole „at the beginning of
// an Action“, ř. 8270-8274 skok stojí 2 pole — ležící tedy smí vstát a skočit (PHP to umí přes cestu pohybu).
TEST(RulesEngine, P286LeapIsOfferedToAPronePlayer) {
    GameState gs;
    gs.phase = GamePhase::PLAY;
    gs.activeTeam = TeamSide::HOME;
    gs.homeTeam.side = TeamSide::HOME;
    gs.awayTeam.side = TeamSide::AWAY;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME, 7, 3, 4, 7);
    gs.getPlayer(1).skills.add(SkillName::Leap);
    gs.getPlayer(1).setState(PlayerState::PRONE);

    std::vector<Action> actions;
    getAvailableActions(gs, actions);
    int leaps = 0;
    for (const auto& a : actions) if (a.type == ActionType::LEAP) ++leaps;
    EXPECT_GT(leaps, 0) << "ležící smí vstát a skočit";
}

TEST(ActionResolver, P286PronePlayerStandsUpAndLeaps) {
    GameState gs;
    gs.phase = GamePhase::PLAY;
    gs.activeTeam = TeamSide::HOME;
    gs.homeTeam.side = TeamSide::HOME;
    gs.awayTeam.side = TeamSide::AWAY;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME, 7, 3, 4, 7);
    gs.getPlayer(1).skills.add(SkillName::Leap);
    gs.getPlayer(1).setState(PlayerState::PRONE);

    FixedDiceRoller dice({5});   // MA 7 ⇒ vstane bez hodu; AG4 ⇒ cíl 3, hod 5
    Action a{ActionType::LEAP, 1, -1, {12, 7}};
    auto result = resolveAction(gs, a, dice, nullptr);
    EXPECT_TRUE(result.success);
    EXPECT_EQ(gs.getPlayer(1).state, PlayerState::STANDING);
    EXPECT_EQ(gs.getPlayer(1).position, (Position{12, 7}));
    EXPECT_EQ(gs.getPlayer(1).movementRemaining, 2);   // 7 − 3 vstání − 2 skok
}

TEST(RulesEngine, P286ProneLeapWithNoMovementLeftIsStillOfferedOnTwoGfis) {
    // ř. 690-695: pod 3 pole vstane na 4+ a dál jen přes GFI ⇒ skok (2 pole) = 2 GFI, což je povolený strop.
    GameState gs;
    gs.phase = GamePhase::PLAY;
    gs.activeTeam = TeamSide::HOME;
    gs.homeTeam.side = TeamSide::HOME;
    gs.awayTeam.side = TeamSide::AWAY;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME, 2, 3, 4, 7);
    gs.getPlayer(1).skills.add(SkillName::Leap);
    gs.getPlayer(1).setState(PlayerState::PRONE);
    gs.getPlayer(1).movementRemaining = 0;   // už nemá ani vstát z pohybu ⇒ 0 + 2 GFI

    std::vector<Action> actions;
    getAvailableActions(gs, actions);
    int leaps = 0;
    for (const auto& a : actions) if (a.type == ActionType::LEAP) ++leaps;
    EXPECT_GT(leaps, 0) << "vstání na 4+ a skok za dvě GFI pravidla dovolují (ř. 690-695)";
}
