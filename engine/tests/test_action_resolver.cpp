#include <gtest/gtest.h>
#include "bb/action_resolver.h"
#include "bb/rules_engine.h"
#include "bb/helpers.h"
#include "bb/move_handler.h"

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

TEST(ActionResolver, DispatchMove) {
    GameState gs;
    gs.phase = GamePhase::PLAY;
    gs.activeTeam = TeamSide::HOME;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);

    Action action{ActionType::MOVE, 1, -1, {11, 7}};
    FixedDiceRoller dice({});
    auto result = resolveAction(gs, action, dice, nullptr);
    EXPECT_TRUE(result.success);
    EXPECT_EQ(gs.getPlayer(1).position, (Position{11, 7}));
}

TEST(ActionResolver, DispatchBlock) {
    GameState gs;
    gs.phase = GamePhase::PLAY;
    gs.activeTeam = TeamSide::HOME;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    placePlayer(gs, 12, {11, 7}, TeamSide::AWAY);

    Action action{ActionType::BLOCK, 1, 12, {11, 7}};
    // DD: push + knockdown. Armor: 3+3=6 ≤ 8
    FixedDiceRoller dice({6, 3, 3});
    auto result = resolveAction(gs, action, dice, nullptr);
    EXPECT_TRUE(result.success);
}

TEST(ActionResolver, DispatchFoul) {
    GameState gs;
    gs.phase = GamePhase::PLAY;
    gs.activeTeam = TeamSide::HOME;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    placePlayer(gs, 12, {11, 7}, TeamSide::AWAY);
    gs.getPlayer(12).state = PlayerState::PRONE;

    Action action{ActionType::FOUL, 1, 12, {11, 7}};
    FixedDiceRoller dice({3, 4, 3, 3}); // armor not broken, no doubles
    auto result = resolveAction(gs, action, dice, nullptr);
    EXPECT_TRUE(result.success);
}

TEST(ActionResolver, DispatchEndTurn) {
    GameState gs;
    gs.phase = GamePhase::PLAY;
    gs.activeTeam = TeamSide::HOME;
    gs.homeTeam.turnNumber = 1;

    Action action{ActionType::END_TURN, -1, -1, {-1, -1}};
    FixedDiceRoller dice({});
    auto result = resolveAction(gs, action, dice, nullptr);
    EXPECT_TRUE(result.success);
    EXPECT_EQ(gs.activeTeam, TeamSide::AWAY);
    EXPECT_EQ(gs.awayTeam.turnNumber, 1);
}

TEST(ActionResolver, TurnoverAutoEndsTurn) {
    GameState gs;
    gs.phase = GamePhase::PLAY;
    gs.activeTeam = TeamSide::HOME;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    placePlayer(gs, 12, {11, 7}, TeamSide::AWAY);

    Action action{ActionType::BLOCK, 1, 12, {11, 7}};
    // Roll AD → turnover → auto end turn
    FixedDiceRoller dice({1, 3, 3}); // AD + armor roll
    auto result = executeAction(gs, action, dice, nullptr);
    EXPECT_TRUE(result.turnover);
    EXPECT_EQ(gs.activeTeam, TeamSide::AWAY); // turn switched
}

TEST(ActionResolver, TouchdownDetected) {
    GameState gs;
    gs.phase = GamePhase::PLAY;
    gs.activeTeam = TeamSide::HOME;
    placePlayer(gs, 1, {24, 7}, TeamSide::HOME);
    gs.ball = BallState::carried({24, 7}, 1);

    Action action{ActionType::MOVE, 1, -1, {25, 7}};
    FixedDiceRoller dice({});
    auto result = executeAction(gs, action, dice, nullptr);
    EXPECT_TRUE(result.success);
    EXPECT_EQ(gs.phase, GamePhase::TOUCHDOWN);
    EXPECT_EQ(gs.homeTeam.score, 1);
}

TEST(ActionResolver, MoveStandUpThenMove) {
    GameState gs;
    gs.phase = GamePhase::PLAY;
    gs.activeTeam = TeamSide::HOME;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    gs.getPlayer(1).state = PlayerState::PRONE;

    // Action: move to adjacent square (will stand up first)
    Action action{ActionType::MOVE, 1, -1, {11, 7}};
    FixedDiceRoller dice({});
    auto result = resolveAction(gs, action, dice, nullptr);
    EXPECT_TRUE(result.success);
    EXPECT_EQ(gs.getPlayer(1).state, PlayerState::STANDING);
    EXPECT_EQ(gs.getPlayer(1).position, (Position{11, 7}));
    EXPECT_EQ(gs.getPlayer(1).movementRemaining, 2); // 6-3(standup)-1(move)
}

TEST(ActionResolver, MoveStandUpOnly) {
    GameState gs;
    gs.phase = GamePhase::PLAY;
    gs.activeTeam = TeamSide::HOME;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    gs.getPlayer(1).state = PlayerState::PRONE;

    // Action: move to own position (just stand up)
    Action action{ActionType::MOVE, 1, -1, {10, 7}};
    FixedDiceRoller dice({});
    auto result = resolveAction(gs, action, dice, nullptr);
    EXPECT_TRUE(result.success);
    EXPECT_EQ(gs.getPlayer(1).state, PlayerState::STANDING);
    EXPECT_EQ(gs.getPlayer(1).position, (Position{10, 7}));
}

TEST(ActionResolver, HalfOverDetected) {
    GameState gs;
    gs.phase = GamePhase::PLAY;
    gs.activeTeam = TeamSide::HOME;
    gs.homeTeam.turnNumber = 8;
    gs.awayTeam.turnNumber = 8;

    // End turn → away turn 9 → half over
    Action action{ActionType::END_TURN, -1, -1, {-1, -1}};
    FixedDiceRoller dice({});
    executeAction(gs, action, dice, nullptr);
    EXPECT_EQ(gs.phase, GamePhase::HALF_TIME);
}

TEST(ActionResolver, GameOverSecondHalf) {
    GameState gs;
    gs.phase = GamePhase::PLAY;
    gs.half = 2;
    gs.activeTeam = TeamSide::HOME;
    gs.homeTeam.turnNumber = 8;
    gs.awayTeam.turnNumber = 8;

    Action action{ActionType::END_TURN, -1, -1, {-1, -1}};
    FixedDiceRoller dice({});
    executeAction(gs, action, dice, nullptr);
    EXPECT_EQ(gs.phase, GamePhase::GAME_OVER);
}

// --- One-activation-per-player close-out (hasActed double-activation fix) ---
// Negative control for the bug where a successful MOVE never set hasActed,
// letting a player be reactivated for BLOCK/PASS/FOUL later in the same turn
// after other players acted in between (evidence/fable_hasacted_bug_20260715.md).
// This test FAILS against the pre-fix engine.
TEST(ActionResolver, InterleavedReactivationClosedOut) {
    GameState gs;
    gs.phase = GamePhase::PLAY;
    gs.activeTeam = TeamSide::HOME;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    placePlayer(gs, 2, {5, 5}, TeamSide::HOME);
    placePlayer(gs, 12, {12, 7}, TeamSide::AWAY); // adjacent to p1's destination

    FixedDiceRoller dice({});

    // Player 1 completes a successful move (ends adjacent to opponent 12).
    Action move1{ActionType::MOVE, 1, -1, {11, 7}};
    auto r1 = executeAction(gs, move1, dice, nullptr);
    ASSERT_TRUE(r1.success);
    EXPECT_FALSE(gs.getPlayer(1).hasActed); // activation still open

    // A DIFFERENT player acts: player 1's activation must be closed out.
    Action move2{ActionType::MOVE, 2, -1, {5, 6}};
    auto r2 = executeAction(gs, move2, dice, nullptr);
    ASSERT_TRUE(r2.success);
    EXPECT_TRUE(gs.getPlayer(1).hasActed); // pre-fix: false (the bug)

    // Player 1 must no longer be offered any action (pre-fix: free BLOCK on 12).
    std::vector<Action> actions;
    getAvailableActions(gs, actions);
    int p1Actions = 0;
    for (const auto& a : actions) {
        if (a.playerId == 1) p1Actions++;
    }
    EXPECT_EQ(p1Actions, 0);
}

// Positive control: multi-step movement and continuous same-player sequences
// stay legal — the close-out only fires on an actor SWITCH.
TEST(ActionResolver, SamePlayerMultiStepMoveStaysOpen) {
    GameState gs;
    gs.phase = GamePhase::PLAY;
    gs.activeTeam = TeamSide::HOME;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);

    FixedDiceRoller dice({});
    Action step1{ActionType::MOVE, 1, -1, {11, 7}};
    Action step2{ActionType::MOVE, 1, -1, {12, 7}};
    ASSERT_TRUE(executeAction(gs, step1, dice, nullptr).success);
    ASSERT_TRUE(executeAction(gs, step2, dice, nullptr).success);

    EXPECT_FALSE(gs.getPlayer(1).hasActed);
    EXPECT_EQ(gs.currentActivationId, 1);

    // Player 1 is still offered actions (continuous activation).
    std::vector<Action> actions;
    getAvailableActions(gs, actions);
    int p1Actions = 0;
    for (const auto& a : actions) {
        if (a.playerId == 1) p1Actions++;
    }
    EXPECT_GT(p1Actions, 0);
}

// The tracker resets at the turn boundary: an opponent acting on the next turn
// must not close out (or be linked to) the previous turn's mover.
TEST(ActionResolver, ActivationTrackerResetsOnEndTurn) {
    GameState gs;
    gs.phase = GamePhase::PLAY;
    gs.activeTeam = TeamSide::HOME;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    placePlayer(gs, 12, {15, 7}, TeamSide::AWAY);

    FixedDiceRoller dice({});
    Action move1{ActionType::MOVE, 1, -1, {11, 7}};
    ASSERT_TRUE(executeAction(gs, move1, dice, nullptr).success);
    EXPECT_EQ(gs.currentActivationId, 1);

    Action endTurn{ActionType::END_TURN, -1, -1, {-1, -1}};
    executeAction(gs, endTurn, dice, nullptr);
    EXPECT_EQ(gs.currentActivationId, -1);

    // Away player acts: no spurious close-out of home player 1.
    Action move12{ActionType::MOVE, 12, -1, {16, 7}};
    ASSERT_TRUE(executeAction(gs, move12, dice, nullptr).success);
    EXPECT_FALSE(gs.getPlayer(1).hasActed);
    EXPECT_EQ(gs.currentActivationId, 12);
}

TEST(ActionResolver, BlitzAdjacentBlock) {
    GameState gs;
    gs.phase = GamePhase::PLAY;
    gs.activeTeam = TeamSide::HOME;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    placePlayer(gs, 12, {11, 7}, TeamSide::AWAY);

    Action action{ActionType::BLITZ, 1, 12, {11, 7}};
    // DD: push + knockdown. Armor: 3+3=6 ≤ 8
    FixedDiceRoller dice({6, 3, 3});
    auto result = resolveAction(gs, action, dice, nullptr);
    EXPECT_TRUE(result.success);
    EXPECT_TRUE(gs.homeTeam.blitzUsedThisTurn);
}

// Item 7: the BLITZ approach walk historically picked each step by raw
// distance to the target alone -- the only movement path in the engine
// with zero tackle-zone awareness (every macro's movement routes through
// scoreMoveAction's TZ penalty). Reproduces the 21.07 wrong-direction-
// dodge shape: the guard at (12,6) puts tackle zones on the straight-line
// steps (11,6)/(11,7), while the equally-close (11,8)->(12,8) route is
// dodge-free. The old picker stepped into (11,6) (first equally-close
// square in getAdjacent order) and had to dodge out; the fixed picker
// must take the safe row and never roll a dodge.
TEST(ActionResolver, BlitzApproachAvoidsTacklezonesOnEquallyCloseSteps) {
    GameState gs;
    gs.phase = GamePhase::PLAY;
    gs.activeTeam = TeamSide::HOME;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    placePlayer(gs, 12, {13, 7}, TeamSide::AWAY);
    placePlayer(gs, 13, {12, 6}, TeamSide::AWAY);  // TZ on (11,6),(11,7),(12,7)

    Action action{ActionType::BLITZ, 1, 12, {13, 7}};
    // ST3 vs ST3 = 1 die; 3 = PUSHED. No dodge roll may be requested --
    // FixedDiceRoller throws if the approach burns dice it shouldn't need.
    FixedDiceRoller dice({3, 3, 3});
    std::vector<GameEvent> events;
    auto result = resolveAction(gs, action, dice, &events);

    EXPECT_TRUE(result.success);
    // The approach must run along the safe row (11,8)->(12,8) -- the old
    // raw-distance walk went (11,6)->(12,7) through the guard's tackle
    // zones. (Final position is NOT asserted: the post-block follow-up
    // legitimately moves the blitzer again after a push.)
    for (auto& ev : events) {
        EXPECT_NE(ev.type, GameEvent::Type::DODGE)
            << "blitz approach rolled a dodge despite a dodge-free route";
        if (ev.type == GameEvent::Type::PLAYER_MOVE && ev.playerId == 1) {
            EXPECT_NE(ev.to, (Position{11, 6}))
                << "approach stepped into the guard's tackle zone";
            EXPECT_NE(ev.to, (Position{11, 7}))
                << "approach stepped into the guard's tackle zone";
        }
    }
}

// ---------------------------------------------------------------------------
// VSTÁVÁNÍ (P45, 21.08.) — BB2016 rules_bb2016.txt ř. 670-695.
// Vstávání JE pohyb: zaplatím 3 a jdu dál; pod 3 MA hod 4+, a pak už jen GFI.
// Vstát v TZ jde bez hodu, dodge se platí až při odchodu.
// A po vstání NESMÍ přijít Block ("you may not move when you take a Block
// Action", ř. 675).
// ---------------------------------------------------------------------------

TEST(StandUp, Under3MA_Rolls4PlusAndSucceeds) {
    GameState gs;
    gs.phase = GamePhase::PLAY;
    gs.activeTeam = TeamSide::HOME;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME, /*ma=*/2);   // Treeman
    gs.getPlayer(1).state = PlayerState::PRONE;

    Action action{ActionType::MOVE, 1, -1, {10, 7}};
    FixedDiceRoller dice({4});                               // 4+ => uspěje
    auto result = resolveAction(gs, action, dice, nullptr);
    EXPECT_TRUE(result.success);
    EXPECT_EQ(gs.getPlayer(1).state, PlayerState::STANDING);
    // "he may not move further squares unless he Goes For It" => zbytek 0
    EXPECT_EQ(gs.getPlayer(1).movementRemaining, 0);
}

TEST(StandUp, Under3MA_FailureIsNotTurnover) {
    GameState gs;
    gs.phase = GamePhase::PLAY;
    gs.activeTeam = TeamSide::HOME;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME, /*ma=*/2);
    gs.getPlayer(1).state = PlayerState::PRONE;

    Action action{ActionType::MOVE, 1, -1, {10, 7}};
    FixedDiceRoller dice({3});                               // 3 => neuspěje
    auto result = resolveAction(gs, action, dice, nullptr);
    EXPECT_EQ(gs.getPlayer(1).state, PlayerState::PRONE);
    // ř. 694-695: "Failure to stand successfully for any reason is not a turnover."
    EXPECT_FALSE(result.turnover);
}

TEST(StandUp, Under3MA_NextStepIsGfi) {
    GameState gs;
    gs.phase = GamePhase::PLAY;
    gs.activeTeam = TeamSide::HOME;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME, /*ma=*/2);
    gs.getPlayer(1).state = PlayerState::PRONE;

    FixedDiceRoller dice({4, 2});          // 4 = vstal, 2 = GFI (2+)
    Action stand{ActionType::MOVE, 1, -1, {10, 7}};
    ASSERT_TRUE(resolveAction(gs, stand, dice, nullptr).success);
    ASSERT_EQ(gs.getPlayer(1).movementRemaining, 0);

    Action step{ActionType::MOVE, 1, -1, {11, 7}};
    auto result = resolveAction(gs, step, dice, nullptr);
    EXPECT_TRUE(result.success);
    EXPECT_EQ(gs.getPlayer(1).position, (Position{11, 7}));
    EXPECT_LT(gs.getPlayer(1).movementRemaining, 0);   // šel na GFI
}

TEST(StandUp, InTackleZoneNeedsNoRoll) {
    GameState gs;
    gs.phase = GamePhase::PLAY;
    gs.activeTeam = TeamSide::HOME;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME, /*ma=*/6);
    gs.getPlayer(1).state = PlayerState::PRONE;
    placePlayer(gs, 12, {11, 7}, TeamSide::AWAY);          // soused v TZ

    Action action{ActionType::MOVE, 1, -1, {10, 7}};
    FixedDiceRoller dice({});                              // žádná kostka nepadne
    auto result = resolveAction(gs, action, dice, nullptr);
    EXPECT_TRUE(result.success);
    EXPECT_EQ(gs.getPlayer(1).state, PlayerState::STANDING);
    EXPECT_EQ(gs.getPlayer(1).movementRemaining, 3);        // 6-3
}

TEST(StandUp, AfterStandingUpBlockIsNotOffered) {
    GameState gs;
    gs.phase = GamePhase::PLAY;
    gs.activeTeam = TeamSide::HOME;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME, /*ma=*/6);
    gs.getPlayer(1).state = PlayerState::PRONE;
    placePlayer(gs, 12, {11, 7}, TeamSide::AWAY);

    Action stand{ActionType::MOVE, 1, -1, {10, 7}};
    FixedDiceRoller dice({});
    ASSERT_TRUE(resolveAction(gs, stand, dice, nullptr).success);

    std::vector<Action> acts;
    getAvailableActions(gs, acts);
    for (const auto& a : acts) {
        EXPECT_FALSE(a.type == ActionType::BLOCK && a.playerId == 1)
            << "ř. 675: kdo vstal, nesmí vzít Block akci";
    }
}

TEST(StandUp, MovedPlayerIsNotOfferedBlock) {
    GameState gs;
    gs.phase = GamePhase::PLAY;
    gs.activeTeam = TeamSide::HOME;
    placePlayer(gs, 1, {9, 7}, TeamSide::HOME, /*ma=*/6);
    placePlayer(gs, 12, {11, 7}, TeamSide::AWAY);

    Action step{ActionType::MOVE, 1, -1, {10, 7}};
    FixedDiceRoller dice({});
    ASSERT_TRUE(resolveAction(gs, step, dice, nullptr).success);

    std::vector<Action> acts;
    getAvailableActions(gs, acts);
    for (const auto& a : acts) {
        EXPECT_FALSE(a.type == ActionType::BLOCK && a.playerId == 1)
            << "pohyb + blok je BLITZ, a ten je jeden za kolo";
    }
}

// ---------------------------------------------------------------------------
// T5.31 / T5.32 (26.08.2026) -- aparát pro Leap, PREREKVIZITA A/B ramene.
// Testy jsou schválně napsané PŘED opravou (metodika z TA1/P57: hranice se
// změří dřív, než se sáhne na kód), takže na dnešním kódu MUSÍ padat.
// ---------------------------------------------------------------------------

TEST(ActionResolver, InvalidLeapDoesNotConsumeTheTurnsLeap) {
    // T5.32: action_resolver propaloval `leapUsedThisTurn` PŘED tím, než
    // resolveLeap vůbec dostal šanci cíl zvalidovat. Z validace přitom vedou
    // TŘI cesty k fail() (vzdálenost, obsazené pole, strop GFI) -- a každá
    // z nich brala hráči skok na celé kolo, ačkoli se žádný skok nekonal.
    // Latentní to bylo jen do 24.08., kdy Leap dostal nabídku (F12).
    GameState gs;
    gs.phase = GamePhase::PLAY;
    gs.activeTeam = TeamSide::HOME;
    gs.homeTeam.side = TeamSide::HOME;
    gs.awayTeam.side = TeamSide::AWAY;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    gs.getPlayer(1).skills.add(SkillName::Leap);
    placePlayer(gs, 12, {12, 7}, TeamSide::AWAY);   // cíl je OBSAZENÝ

    Action action{ActionType::LEAP, 1, -1, {12, 7}};
    FixedDiceRoller dice({});
    auto result = resolveAction(gs, action, dice, nullptr);

    EXPECT_FALSE(result.success) << "skok na obsazené pole se nesmí povést";
    EXPECT_FALSE(gs.getPlayer(1).leapUsedThisTurn)
        << "neplatný pokus nesmí sebrat skok za kolo -- žádný skok se nekonal";
}

TEST(ActionResolver, LeapEmitsItsOwnEventNotDodge) {
    // T5.31: resolveLeap emitoval GameEvent::Type::DODGE, takže v korpusu
    // nešlo skok od dodge odlišit -- ani spočítat, kolikrát se skočilo.
    // Přitom to nejsou tytéž věci: dodge má modifikátory a tackle zóny,
    // leap je holý Agility hod bez modifikátorů (mimo Very Long Legs).
    // Bez tohohle se rameno na skok nedá změřit.
    GameState gs;
    gs.phase = GamePhase::PLAY;
    gs.activeTeam = TeamSide::HOME;
    gs.homeTeam.side = TeamSide::HOME;
    gs.awayTeam.side = TeamSide::AWAY;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    gs.getPlayer(1).skills.add(SkillName::Leap);

    std::vector<GameEvent> events;
    FixedDiceRoller dice({5});          // AG3 => cíl 4, hod 5 => čistý skok
    auto result = resolveLeap(gs, 1, {12, 7}, dice, &events);
    EXPECT_TRUE(result.success);

    int leaps = 0, dodges = 0;
    for (const auto& e : events) {
        if (e.type == GameEvent::Type::LEAP)  ++leaps;
        if (e.type == GameEvent::Type::DODGE) ++dodges;
    }
    EXPECT_EQ(leaps, 1)  << "skok musí mít v logu vlastní stopu";
    EXPECT_EQ(dodges, 0) << "a nesmí se vydávat za dodge";
}

// ============================================================================
// BLITZOVÁ CHŮZE — charakterizační testy (01.09.2026)
// ⚠️ Vznikly jako testy opravy M14 (chůze po nejkratší cestě), ale PROCHÁZEJÍ
//    I NA PŮVODNÍ hladové chůzi — v Čebyševově metrice úhyb do strany taky
//    zkracuje vzdálenost, takže se tělo obejde samo. M14 byl proto zamítnut.
//    Testy zůstávají: popisují, co od blitzové chůze čekáme, ať ji píše kdokoli.
//
// Uživatel 01.09.: „není teď spíše potřeba dořešit pohyb a pak jej předat tomu
// blitz, aby se mu zlepšil ten poměr ve prospěch dojde a praští?"
// `pickApproachStep` vybíral krok jen ze sousedních polí podle
// `vzdálenost*100 + TZ`, bez znalosti cesty a bez paměti. Když bylo pole
// směrem k cíli obsazené, uhnul stranou — a z toho pole byl nejlepší zase ten
// původní. Chůze oscilovala, spálila pohyb a blitz padl na „nedošel".
// ============================================================================
TEST(ActionResolver, BlitzWalksAroundABodyInsteadOfBurningMovementOnIt) {
    // Blitzer (10,7) -> cíl (14,7). Přímá cesta je ucpaná vlastními těly na
    // (11,7) a (12,7); volná trasa vede o řádek níž a je stejně dlouhá.
    // Hladový výběr sem tam poskakoval, dokud nedošel pohyb.
    GameState gs;
    gs.phase = GamePhase::PLAY;
    gs.activeTeam = TeamSide::HOME;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    placePlayer(gs, 2, {11, 7}, TeamSide::HOME);
    placePlayer(gs, 3, {12, 7}, TeamSide::HOME);
    placePlayer(gs, 12, {14, 7}, TeamSide::AWAY);

    Action action{ActionType::BLITZ, 1, 12, {14, 7}};
    FixedDiceRoller dice({3, 3, 3, 3, 3, 3});
    std::vector<GameEvent> events;
    auto result = resolveAction(gs, action, dice, &events);

    EXPECT_TRUE(result.success) << "blitz neobešel vlastní tělo a padl na 'nedošel'";
    bool blocked = false;
    for (auto& ev : events) if (ev.type == GameEvent::Type::BLOCK) blocked = true;
    EXPECT_TRUE(blocked) << "došel, ale ránu nehodil";
}

TEST(ActionResolver, BlitzFailsCleanlyWhenNoPathExists) {
    // Cíl je celý obestavěný: cesta neexistuje, blitz to musí poznat a ne
    // chodit dokola, dokud nedojde pohyb.
    GameState gs;
    gs.phase = GamePhase::PLAY;
    gs.activeTeam = TeamSide::HOME;
    placePlayer(gs, 1, {2, 7}, TeamSide::HOME);
    placePlayer(gs, 12, {20, 7}, TeamSide::AWAY);   // mimo dosah MA6+GFI

    Action action{ActionType::BLITZ, 1, 12, {20, 7}};
    FixedDiceRoller dice({3, 3, 3});
    auto result = resolveAction(gs, action, dice, nullptr);
    EXPECT_FALSE(result.success);
    EXPECT_FALSE(result.turnover) << "nedosažitelný cíl není turnover";
}

// ============================================================================
// N14 (01.09.2026): TAKE ROOT SE HÁZÍ I PŘI VSTÁVÁNÍ
//
// BB2016 ř. 8572-8584. Poslední věta rozhoduje: „(he can still roll to stand up
// if he is Prone)" — zakořenění vstávání NEBRÁNÍ. Do dneška se to řešilo tím,
// že se při vstávání hod NEHÁZEL VŮBEC, takže Treeman, který měl zakořenit,
// příští kolo normálně chodil. Teď se hod hází, zakořenění platí, a vstání
// přesto projde.
// ============================================================================
TEST(ActionResolver, TakeRootRollHappensOnStandUpAndRootingSticks) {
    GameState gs;
    gs.phase = GamePhase::PLAY;
    gs.activeTeam = TeamSide::HOME;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME, /*ma=*/2);
    Player& t = gs.getPlayer(1);
    t.state = PlayerState::PRONE;
    t.skills.add(SkillName::TakeRoot);

    // 1 = Take Root selže (zakoření), 4 = vstání na 4+ vyjde
    Action action{ActionType::MOVE, 1, -1, {10, 7}};
    FixedDiceRoller dice({1, 4});
    auto result = resolveAction(gs, action, dice, nullptr);

    EXPECT_TRUE(gs.getPlayer(1).rooted)
        << "hod na Take Root se při vstávání vůbec nehodil";
    EXPECT_EQ(gs.getPlayer(1).state, PlayerState::STANDING)
        << "zakořenění zabránilo vstání, ačkoli ř. 8583-8584 ho výslovně dovoluje";
    EXPECT_FALSE(result.turnover);
}

// 30.09.2026 (kontrola na zadost uzivatele): CELA cesta zakoreneni VLEZE.
// r. 8572-8584: hod "immediately after declaring an Action" -- i lezici;
// zavorka "(he can still roll to stand up if he is Prone)" s tim pocita.
// Koreny trvaji "until a drive ends, or he is Knocked Down or Placed Prone";
// nevydarene vstani neni ani jedno.
TEST(ActionResolver, RootedWhileProneFailsToStandAndStaysRootedIntoTheNextTurn) {
    GameState gs;
    gs.phase = GamePhase::PLAY;
    gs.activeTeam = TeamSide::HOME;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME, /*ma=*/2);
    gs.getPlayer(1).state = PlayerState::PRONE;
    gs.getPlayer(1).skills.add(SkillName::TakeRoot);
    gs.homeTeam.rerolls = 0;

    // 1 = zakoreni · 3 = vstani na 4+ nevyjde
    Action action{ActionType::MOVE, 1, -1, {10, 7}};
    FixedDiceRoller first({1, 3});
    auto r1 = resolveAction(gs, action, first, nullptr);
    EXPECT_FALSE(r1.turnover) << "nevydarene vstani neni turnover (r. 694-695)";
    ASSERT_EQ(gs.getPlayer(1).state, PlayerState::PRONE);
    ASSERT_TRUE(gs.getPlayer(1).rooted);

    gs.resetPlayersForNewTurn(TeamSide::HOME);
    EXPECT_TRUE(gs.getPlayer(1).rooted) << "koreny zmizely se zacatkem kola";
    EXPECT_EQ(gs.getPlayer(1).movementRemaining, 0);

    // Dalsi kolo: Take Root se znovu NEHAZI (uz je zakoreneny), rovnou vstani 4+.
    FixedDiceRoller second({4});
    auto r2 = resolveAction(gs, action, second, nullptr);
    EXPECT_FALSE(r2.turnover);
    EXPECT_EQ(gs.getPlayer(1).state, PlayerState::STANDING);
    EXPECT_TRUE(gs.getPlayer(1).rooted);
}

// Měsíční review 3.12.2026 (M6, rozhodnuto uživatelem — parita s PHP `BigGuyCheckResolver` + `MoveHandler`):
// ležící Treeman ohlásí MOVE na JINÉ pole a zakoření. ř. 8583-8584 „(he can still roll to stand up if he is Prone)“
// ⇒ vstane hodem 4+ a zůstane na svém poli (MA 0, „may not Go For It“, ř. 8575-8578). Dřív C++ pustil vstání jen
// u MOVE na vlastní pole a tady akci zahodil — Treeman zůstal ležet.
TEST(ActionResolver, RootedWhileProneDeclaringAMoveElsewhereStillStandsUpInPlace) {
    GameState gs;
    gs.phase = GamePhase::PLAY;
    gs.activeTeam = TeamSide::HOME;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME, /*ma=*/2);
    gs.getPlayer(1).state = PlayerState::PRONE;
    gs.getPlayer(1).skills.add(SkillName::TakeRoot);

    Action action{ActionType::MOVE, 1, -1, {11, 7}};
    FixedDiceRoller dice({1, 4});   // 1 = zakoření · 4 = vstání na 4+ vyjde
    auto result = resolveAction(gs, action, dice, nullptr);

    EXPECT_FALSE(result.turnover);
    EXPECT_TRUE(gs.getPlayer(1).rooted);
    EXPECT_EQ(gs.getPlayer(1).state, PlayerState::STANDING) << "zakořeněný vleže nevstal (ř. 8583-8584)";
    EXPECT_EQ(gs.getPlayer(1).position, (Position{10, 7})) << "zakořeněný se pohnul (MA 0, ř. 8575-8578)";
}

// P315 (port z PHP P86, 19.11.2026): ř. 8582-8584 „if a player fails his Take Root roll as part of a Blitz Action
// he may not block that turn (he can still roll to stand up if he is Prone)“. Dřív C++ ležícímu v BLITZ po
// neúspěchu akci zahodil bez vstání (vstání pouštěl jen u MOVE na vlastní pole). PHP `vstatZakorenenyBezRany`:
// vstane (4+), nehne se, ránu nedá, blitz spotřebován.
TEST(ActionResolver, P315RootedProneBlitzerStillRollsToStandUpButDoesNotBlock) {
    GameState gs;
    gs.phase = GamePhase::PLAY;
    gs.activeTeam = TeamSide::HOME;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME, /*ma=*/2);
    gs.getPlayer(1).state = PlayerState::PRONE;
    gs.getPlayer(1).skills.add(SkillName::TakeRoot);
    placePlayer(gs, 12, {11, 7}, TeamSide::AWAY);
    gs.homeTeam.rerolls = 0;

    // 1 = Take Root selže · 4 = vstání na 4+ vyjde (MA 2 < 3, ř. 690-693)
    Action blitz{ActionType::BLITZ, 1, 12, {11, 7}};
    FixedDiceRoller dice({1, 4});
    auto r = resolveAction(gs, blitz, dice, nullptr);

    EXPECT_FALSE(r.turnover);
    EXPECT_TRUE(gs.getPlayer(1).rooted);
    EXPECT_EQ(gs.getPlayer(1).state, PlayerState::STANDING) << "ležící smí i v blitzu vstát (ř. 8583-8584)";
    EXPECT_EQ(gs.getPlayer(1).position, (Position{10, 7}));
    EXPECT_EQ(gs.getPlayer(12).state, PlayerState::STANDING) << "blokovat nesmí";
    EXPECT_TRUE(gs.homeTeam.blitzUsedThisTurn) << "blitz je spotřebován (ř. 351-352)";
    EXPECT_TRUE(gs.getPlayer(1).hasActed);
    EXPECT_EQ(dice.remaining(), 0u);
}

// P316: ležící smí faul (ř. 670-676) — napřed vstane za 3 pole (ř. 690-692), faul pole pohybu nestojí (ř. 1839-1843).
TEST(ActionResolver, P316ProneFoulerStandsUpThenFouls) {
    GameState gs;
    gs.phase = GamePhase::PLAY;
    gs.activeTeam = TeamSide::HOME;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    gs.getPlayer(1).state = PlayerState::PRONE;
    placePlayer(gs, 12, {11, 7}, TeamSide::AWAY);
    gs.getPlayer(12).state = PlayerState::PRONE;

    std::vector<Action> legal;
    getAvailableActions(gs, legal);
    bool offered = false;
    for (const Action& a : legal) offered = offered || (a.type == ActionType::FOUL && a.playerId == 1 && a.targetId == 12);
    EXPECT_TRUE(offered) << "ležícímu se faul nenabídl";

    Action foul{ActionType::FOUL, 1, 12, {11, 7}};
    FixedDiceRoller dice({1, 2});   // brnění 1+2 (bez dubletu) drží
    auto r = resolveAction(gs, foul, dice, nullptr);
    EXPECT_FALSE(r.turnover);
    EXPECT_EQ(gs.getPlayer(1).state, PlayerState::STANDING);
    EXPECT_TRUE(gs.homeTeam.foulUsedThisTurn);
    EXPECT_EQ(dice.remaining(), 0u) << "hod na brnění faulu se hodil";
}

// MA < 3: vstání 4+; nevstal ⇒ faul propadá (ne turnover), faul týmu je ohlášením spotřebován (ř. 1838-1840).
TEST(ActionResolver, P316ProneSlowFoulerFailsToStand_FoulWastedNotTurnover) {
    GameState gs;
    gs.phase = GamePhase::PLAY;
    gs.activeTeam = TeamSide::HOME;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME, /*ma=*/2);
    gs.getPlayer(1).state = PlayerState::PRONE;
    placePlayer(gs, 12, {11, 7}, TeamSide::AWAY);
    gs.getPlayer(12).state = PlayerState::PRONE;
    gs.homeTeam.rerolls = 0;

    Action foul{ActionType::FOUL, 1, 12, {11, 7}};
    FixedDiceRoller dice({3});
    auto r = resolveAction(gs, foul, dice, nullptr);
    EXPECT_FALSE(r.turnover);
    EXPECT_EQ(gs.getPlayer(1).state, PlayerState::PRONE);
    EXPECT_TRUE(gs.homeTeam.foulUsedThisTurn);
    EXPECT_TRUE(gs.getPlayer(1).hasActed);
    EXPECT_EQ(dice.remaining(), 0u);
}

// ř. 997-1004 „Scoring in the opponent's turn“: nosič zatlačený do koncové zóny během soupeřova
// kola skóruje, „but must move their Turn marker one space along the Turn track“. Týž princip jako
// review výkopu #4 (TD kopajících při dopadu po Blitz!), tady v běžném kole.
TEST(ActionResolver, TouchdownInTheOpponentsTurnMovesTheScorersTurnMarker) {
    GameState gs;
    gs.phase = GamePhase::PLAY;
    gs.activeTeam = TeamSide::HOME;
    gs.homeTeam.turnNumber = 3;
    gs.awayTeam.turnNumber = 3;
    placePlayer(gs, 1, {2, 7}, TeamSide::HOME);
    placePlayer(gs, 12, {1, 7}, TeamSide::AWAY);
    gs.ball = BallState::carried({1, 7}, 12);

    Action block{ActionType::BLOCK, 1, 12, {1, 7}};
    FixedDiceRoller dice({3, 3, 3, 3, 3});   // 1 kostka: 3 = Pushed ⇒ (0,7), koncová zóna domácích
    executeAction(gs, block, dice, nullptr);
    ASSERT_EQ(gs.phase, GamePhase::TOUCHDOWN);
    ASSERT_EQ(gs.awayTeam.score, 1);
    EXPECT_EQ(gs.awayTeam.turnNumber, 4) << "skórující v soupeřově kole posouvá svou značku";
    EXPECT_EQ(gs.homeTeam.turnNumber, 3);
}

// P298 (14.11.2026, parita s PHP P296/P301): BB2016 ř. 420-422 — Blitz se ohlašuje
// na ZAČÁTKU akce; hráč, který se v kole už pohnul (rozběhnutý MOVE), ho ohlásit nesmí.
// PHP to hlídá od 11.11. (`hasMovedThisTurn` v nabídce i validaci); C++ nabízel BLITZ i
// hráči uprostřed pohybu, protože brána byla jen `blitzUsedThisTurn` / `usedBlitz`.
TEST(ActionResolver, P298NoBlitzAfterTheSamePlayerAlreadyMoved) {
    GameState gs;
    gs.phase = GamePhase::PLAY;
    gs.activeTeam = TeamSide::HOME;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    placePlayer(gs, 12, {14, 7}, TeamSide::AWAY);

    FixedDiceRoller dice({});
    ASSERT_TRUE(executeAction(gs, {ActionType::MOVE, 1, -1, {11, 7}}, dice, nullptr).success);
    ASSERT_FALSE(gs.getPlayer(1).hasActed);   // pohyb běží dál

    std::vector<Action> actions;
    getAvailableActions(gs, actions);
    for (const auto& a : actions) {
        EXPECT_FALSE(a.playerId == 1 && a.type == ActionType::BLITZ) << "blitz nabídnut po pohybu";
    }
    // ani validace ho nepustí (cíl na dosah po dalším kroku)
    auto r = executeAction(gs, {ActionType::BLITZ, 1, 12, {14, 7}}, dice, nullptr);
    EXPECT_FALSE(r.success);
    EXPECT_FALSE(gs.getTeamState(TeamSide::HOME).blitzUsedThisTurn);
}

// P298 (parita s PHP P301 `uzavritAktivaci`): ohlášený blitz bez pohybu je taky otevřená
// aktivace — když začne jednat jiný hráč, je u konce (ř. 423-429) a ohlášený blitz propadne.
// C++ uzavíral jen toho, kdo se pohnul (`hasMoved`), takže blitzer se mohl vrátit a dát ránu.
TEST(ActionResolver, P298DeclaredBlitzLapsesWhenAnotherPlayerActs) {
    GameState gs;
    gs.phase = GamePhase::PLAY;
    gs.activeTeam = TeamSide::HOME;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    placePlayer(gs, 2, {5, 5}, TeamSide::HOME);
    placePlayer(gs, 12, {11, 7}, TeamSide::AWAY);

    FixedDiceRoller dice({});
    ASSERT_TRUE(executeAction(gs, {ActionType::BLITZ, 1, -1, {10, 7}}, dice, nullptr).success);
    ASSERT_TRUE(gs.getPlayer(1).usedBlitz);
    ASSERT_TRUE(executeAction(gs, {ActionType::MOVE, 2, -1, {5, 6}}, dice, nullptr).success);

    EXPECT_TRUE(gs.getPlayer(1).hasActed);
    std::vector<Action> actions;
    getAvailableActions(gs, actions);
    for (const auto& a : actions) EXPECT_NE(a.playerId, 1) << "blitzer znovu aktivní";
}

// P303 (14.11.2026, parita s PHP): Jump Up — Block Action z lehu (ř. 8199-8203): hod AG s +2; úspěch = vstane zdarma
// a blokuje, neúspěch = akce propadne a hráč leží (není turnover). C++ blok z lehu dřív vůbec nenabízel (T4.5).
static GameState p303Fixture(bool multiple) {
    GameState gs;
    gs.phase = GamePhase::PLAY;
    gs.activeTeam = TeamSide::HOME;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME, 6, 4, 2);   // AG2 ⇒ 7 − 2 − 2 = 3+
    gs.getPlayer(1).state = PlayerState::PRONE;
    gs.getPlayer(1).skills.add(SkillName::JumpUp);
    if (multiple) gs.getPlayer(1).skills.add(SkillName::MultipleBlock);
    placePlayer(gs, 12, {11, 7}, TeamSide::AWAY);
    if (multiple) placePlayer(gs, 13, {11, 8}, TeamSide::AWAY);
    return gs;
}

TEST(ActionResolver, P303JumpUpBlockIsOfferedFromProne) {
    GameState gs = p303Fixture(true);
    std::vector<Action> actions;
    getAvailableActions(gs, actions);
    bool block = false, multi = false;
    for (const auto& a : actions) {
        if (a.playerId != 1) continue;
        block |= a.type == ActionType::BLOCK && a.targetId == 12;
        multi |= a.type == ActionType::MULTIPLE_BLOCK;
    }
    EXPECT_TRUE(block) << "ležící s Jump Up smí ohlásit Block Action";
    EXPECT_TRUE(multi) << "i Multiple Block (je to Block Action)";
}

TEST(ActionResolver, P303JumpUpFailedRollWastesTheBlockAndStaysProne) {
    GameState gs = p303Fixture(false);
    FixedDiceRoller dice({2, 2, 2, 2});   // 2 < 3+ ⇒ neuspěl (bez přehozů)
    auto r = executeAction(gs, {ActionType::BLOCK, 1, 12, {11, 7}}, dice, nullptr);
    EXPECT_TRUE(r.success);
    EXPECT_FALSE(r.turnover);
    EXPECT_EQ(gs.getPlayer(1).state, PlayerState::PRONE);
    EXPECT_TRUE(gs.getPlayer(1).hasActed);
    EXPECT_EQ(gs.getPlayer(12).state, PlayerState::STANDING) << "blok se nekonal";
}

TEST(ActionResolver, P303JumpUpSuccessfulRollStandsAndBlocks) {
    GameState gs = p303Fixture(false);
    FixedDiceRoller dice({3, 6, 6, 3, 3, 3, 3});   // Jump Up 3 ⇒ vstane; kostky bloku 6, 6 (Def Down); brnění
    auto r = executeAction(gs, {ActionType::BLOCK, 1, 12, {11, 7}}, dice, nullptr);
    EXPECT_TRUE(r.success);
    EXPECT_EQ(gs.getPlayer(1).state, PlayerState::STANDING);
    EXPECT_NE(gs.getPlayer(12).state, PlayerState::STANDING) << "blok proběhl";
}

// P304 (review 16.11.2026): nelegální blok z lehu se odmítne DŘÍV, než padne hod Jump Up. Dřív MULTIPLE_BLOCK
// nehlídal blitz (BLOCK ano) a pila (ř. 8014-8015) se kontrolovala až po hodu.
TEST(ActionResolver, P304ProneMultipleBlockInABlitzIsRejectedBeforeTheRoll) {
    GameState gs = p303Fixture(true);
    gs.getPlayer(1).usedBlitz = true;
    FixedDiceRoller dice({3, 3, 3, 3});
    auto r = executeAction(gs, {ActionType::MULTIPLE_BLOCK, 1, 12, {13, 0}}, dice, nullptr);
    EXPECT_FALSE(r.success) << "v blitzu blok z lehu ne (jako BLOCK)";
    EXPECT_EQ(dice.remaining(), 4u) << "žádná kostka nepadla";
    EXPECT_EQ(gs.getPlayer(1).state, PlayerState::PRONE);
}

TEST(ActionResolver, P304ProneMultipleBlockWithAChainsawIsRejectedBeforeTheRoll) {
    GameState gs = p303Fixture(true);
    gs.getPlayer(1).skills.add(SkillName::Chainsaw);
    FixedDiceRoller dice({3, 3, 3, 3});
    auto r = executeAction(gs, {ActionType::MULTIPLE_BLOCK, 1, 12, {13, 0}}, dice, nullptr);
    EXPECT_FALSE(r.success) << "pila s Multiple Block nejde (ř. 8014-8015)";
    EXPECT_EQ(dice.remaining(), 4u) << "žádná kostka nepadla";
    EXPECT_EQ(gs.getPlayer(1).state, PlayerState::PRONE);
}

// P307 (19.11.2026, parita s PHP P304 (8) `BlockHandler::overitSousedstvi`): blok jen na soupeře „in an adjacent
// square“ (ř. 539-540); Multiple Block jen proti dvěma, k nimž je hráč „adjacent“ (ř. 8299-8300). Dřív C++ sousedství
// nekontroloval (legalitu držela jen nabídka `getAvailableActions`) a blok přes pole se odházel. Akce mimo pravidla
// se odmítne dřív, než padne jakákoli kostka — i kontrola před akcí (Bone-head ř. 7976-7978) a Jump Up — a nic nezmění.
static GameState p307Fixture() {
    GameState gs;
    gs.phase = GamePhase::PLAY;
    gs.activeTeam = TeamSide::HOME;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME, 6, 4, 3);
    placePlayer(gs, 12, {12, 7}, TeamSide::AWAY);   // vzdálenost 2
    placePlayer(gs, 13, {11, 8}, TeamSide::AWAY);   // soused
    return gs;
}

TEST(ActionResolver, P307BlockOnANonAdjacentTargetIsRejectedWithoutDice) {
    GameState gs = p307Fixture();
    FixedDiceRoller dice({6, 6, 6, 6, 6, 6});   // bez kontroly: 2 kostky Defender Down ⇒ cíl leží
    auto r = executeAction(gs, {ActionType::BLOCK, 1, 12, {12, 7}}, dice, nullptr);
    EXPECT_FALSE(r.success) << "blok jen na sousední pole (ř. 539-540)";
    EXPECT_FALSE(r.turnover);
    EXPECT_EQ(dice.remaining(), 6u) << "žádná kostka nepadla";
    EXPECT_EQ(gs.getPlayer(12).state, PlayerState::STANDING);
    EXPECT_EQ(gs.getPlayer(12).position, (Position{12, 7}));
    EXPECT_FALSE(gs.getPlayer(1).hasActed) << "odmítnutá akce hráče nespotřebuje";
}

TEST(ActionResolver, P307ProneJumpUpBlockOnANonAdjacentTargetIsRejectedBeforeTheRoll) {
    GameState gs = p307Fixture();
    gs.getPlayer(1).state = PlayerState::PRONE;
    gs.getPlayer(1).skills.add(SkillName::JumpUp);
    FixedDiceRoller dice({6, 6, 6, 6, 6, 6});
    auto r = executeAction(gs, {ActionType::BLOCK, 1, 12, {12, 7}}, dice, nullptr);
    EXPECT_FALSE(r.success);
    EXPECT_EQ(dice.remaining(), 6u) << "hod Jump Up se nehází";
    EXPECT_EQ(gs.getPlayer(1).state, PlayerState::PRONE);
    EXPECT_FALSE(gs.getPlayer(1).hasActed);
}

TEST(ActionResolver, P307BoneHeadIsNotRolledForANonAdjacentBlock) {
    GameState gs = p307Fixture();
    gs.getPlayer(1).skills.add(SkillName::BoneHead);
    FixedDiceRoller dice({1, 6, 6, 6, 6, 6});   // bez kontroly: Bone-head 1 ⇒ ztratí zóny i akci
    auto r = executeAction(gs, {ActionType::BLOCK, 1, 12, {12, 7}}, dice, nullptr);
    EXPECT_FALSE(r.success);
    EXPECT_EQ(dice.remaining(), 6u) << "kontrola před akcí se u neplatné akce nehází";
    EXPECT_FALSE(gs.getPlayer(1).bigGuyCheckedThisTurn);
    EXPECT_FALSE(gs.getPlayer(1).hasActed);
}

TEST(ActionResolver, P307MultipleBlockNeedsBothTargetsAdjacent) {
    for (const bool firstFar : {true, false}) {
        GameState gs = p307Fixture();
        gs.getPlayer(1).skills.add(SkillName::MultipleBlock);
        FixedDiceRoller dice({6, 6, 6, 6, 6, 6, 6, 6, 6, 6});
        const Action a = firstFar ? Action{ActionType::MULTIPLE_BLOCK, 1, 12, {13, 0}}
                                  : Action{ActionType::MULTIPLE_BLOCK, 1, 13, {12, 0}};
        auto r = executeAction(gs, a, dice, nullptr);
        EXPECT_FALSE(r.success) << "ř. 8299-8300: oba cíle sousedí (firstFar=" << firstFar << ")";
        EXPECT_EQ(dice.remaining(), 10u) << "žádná kostka nepadla (firstFar=" << firstFar << ")";
        EXPECT_EQ(gs.getPlayer(12).state, PlayerState::STANDING);
        EXPECT_EQ(gs.getPlayer(13).state, PlayerState::STANDING);
    }
}

// Pozitivní kontrola téhož přípravku: sousední cíl se blokuje dál.
TEST(ActionResolver, P307BlockOnAnAdjacentTargetStillResolves) {
    GameState gs = p307Fixture();
    FixedDiceRoller dice({6, 6, 3, 3});   // 2 kostky Defender Down; brnění 3+3
    auto r = executeAction(gs, {ActionType::BLOCK, 1, 13, {11, 8}}, dice, nullptr);
    EXPECT_TRUE(r.success);
    EXPECT_EQ(dice.remaining(), 0u);
    EXPECT_NE(gs.getPlayer(13).state, PlayerState::STANDING);
}

// P317 (19.11.2026, parita s PHP `FoulHandler.php:53`): faul jen na soupeře „Prone or Stunned and in an adjacent
// square“ (ř. 1840-1843). Dřív C++ `resolveFoul` sousedství nekontroloval (jen nabídka) a faul přes pole se odházel.
TEST(ActionResolver, P317FoulOnANonAdjacentTargetIsRejectedWithoutDice) {
    GameState gs = p307Fixture();
    gs.getPlayer(12).state = PlayerState::PRONE;   // vzdálenost 2
    FixedDiceRoller dice({6, 5, 6, 6, 6, 6});      // bez kontroly: brnění 6+5 > 8 ⇒ zranění
    auto r = executeAction(gs, {ActionType::FOUL, 1, 12, {12, 7}}, dice, nullptr);
    EXPECT_FALSE(r.success) << "faul jen na sousední pole (ř. 1840-1843)";
    EXPECT_EQ(dice.remaining(), 6u) << "žádná kostka nepadla";
    EXPECT_EQ(gs.getPlayer(12).state, PlayerState::PRONE);
    EXPECT_FALSE(gs.getTeamState(TeamSide::HOME).foulUsedThisTurn) << "týmový faul se nespotřebuje";
    EXPECT_FALSE(gs.getPlayer(1).hasActed);
}

// P318 (19.11.2026, parita s PHP `HypnoticGazeHandler.php:46`): Hypnotic Gaze jen na soupeře „in an adjacent square“
// (ř. 8180-8182). Dřív C++ `resolveHypnoticGaze` sousedství nekontroloval a pohled přes pole uspal cíl.
TEST(ActionResolver, P318HypnoticGazeOnANonAdjacentTargetIsRejectedWithoutDice) {
    GameState gs = p307Fixture();
    gs.getPlayer(1).skills.add(SkillName::HypnoticGaze);
    FixedDiceRoller dice({6, 6, 6, 6});   // bez kontroly: AG hod 6 uspěje ⇒ cíl ztratí zóny
    auto r = executeAction(gs, {ActionType::HYPNOTIC_GAZE, 1, 12, {12, 7}}, dice, nullptr);
    EXPECT_FALSE(r.success) << "pohled jen na sousední pole (ř. 8180-8182)";
    EXPECT_EQ(dice.remaining(), 4u) << "žádná kostka nepadla";
    EXPECT_FALSE(gs.getPlayer(12).lostTacklezones);
    EXPECT_FALSE(gs.getPlayer(1).hasActed);
}
