#include <gtest/gtest.h>
#include "bb/macro_mcts.h"
#include "bb/cage_advance.h"
#include "bb/helpers.h"
#include "bb/game_state.h"
#include "bb/game_simulator.h"
#include "bb/roster.h"
#include "bb/value_function.h"
#include "bb/action_resolver.h"
#include "bb/policy_network.h"
#include <cmath>

using namespace bb;

namespace {

GameState makePlayState() {
    GameState state;
    setupHalf(state, getHumanRoster(), getHumanRoster());
    state.phase = GamePhase::PLAY;
    state.activeTeam = TeamSide::HOME;
    state.half = 1;
    state.homeTeam.turnNumber = 1;
    state.homeTeam.rerolls = 3;
    state.awayTeam.rerolls = 3;
    state.weather = Weather::NICE;
    state.ball = BallState::onGround({13, 7});
    return state;
}

GameState makeScoringState() {
    GameState state;
    state.phase = GamePhase::PLAY;
    state.activeTeam = TeamSide::HOME;
    state.half = 1;
    state.homeTeam.turnNumber = 1;
    state.homeTeam.rerolls = 3;
    state.weather = Weather::NICE;

    Player& carrier = state.getPlayer(1);
    carrier.id = 1;
    carrier.teamSide = TeamSide::HOME;
    carrier.state = PlayerState::STANDING;
    carrier.position = {23, 7};
    carrier.stats = {6, 3, 3, 8};
    carrier.movementRemaining = 6;
    carrier.hasMoved = false;
    carrier.hasActed = false;

    state.ball = BallState::carried({23, 7}, 1);
    return state;
}

int countMacroType(const std::vector<Macro>& macros, MacroType type) {
    int count = 0;
    for (auto& m : macros) {
        if (m.type == type) count++;
    }
    return count;
}

// =============================================================
// Item 10 risk-deferral fixtures: two real turn-start states mined and
// deeply validated by diag_risk_sequencing_harness.cpp (worktree
// .claude/worktrees/agent-afb72a985ab5cf7f3/scratchpad/risk_sequencing_20260724/,
// project_bloodbowl_item10_risk_sequencing_result_20260724) -- ported here
// (not re-derived) so the exact validated Q-guard defer/no-defer behavior
// is pinned by a real regression test, not just a diagnostic run.
// =============================================================

struct RiskSnap { int id, x, y, st; };

GameState makeRiskSeqState(const char* homeRace, const char* awayRace, TeamSide active,
                           int half, int turn, int homeScore, int awayScore,
                           int ballX, int ballY, int carrierId,
                           const std::vector<RiskSnap>& snaps,
                           const std::vector<int>& koIds) {
    GameState s;
    const TeamRoster* home = getDevelopedRoster(homeRace, 1200);
    const TeamRoster* away = getDevelopedRoster(awayRace, 1200);
    setupHalf(s, *home, *away, TeamSide::AWAY);

    s.half = half;
    s.phase = GamePhase::PLAY;
    s.activeTeam = active;
    s.weather = Weather::NICE;
    s.kickingTeam = TeamSide::AWAY;
    s.turnoverPending = false;
    s.currentActivationId = -1;

    s.homeTeam.score = homeScore; s.awayTeam.score = awayScore;
    s.homeTeam.turnNumber = turn; s.awayTeam.turnNumber = turn;
    s.homeTeam.rerolls = 2; s.awayTeam.rerolls = 2;
    s.homeTeam.rerollUsedThisTurn = s.awayTeam.rerollUsedThisTurn = false;
    s.homeTeam.blitzUsedThisTurn = s.awayTeam.blitzUsedThisTurn = false;
    s.homeTeam.passUsedThisTurn = s.awayTeam.passUsedThisTurn = false;
    s.homeTeam.foulUsedThisTurn = s.awayTeam.foulUsedThisTurn = false;

    for (auto& p : s.players) {
        p.state = PlayerState::OFF_PITCH;
        p.position = {0, 0};
        p.hasMoved = p.hasActed = p.usedBlitz = false;
        p.lostTacklezones = p.proUsedThisTurn = false;
    }
    for (const auto& sn : snaps) {
        Player& p = s.getPlayer(sn.id);
        p.state = (sn.st == 0) ? PlayerState::STANDING
                : (sn.st == 1) ? PlayerState::PRONE : PlayerState::STUNNED;
        p.position = {static_cast<int8_t>(sn.x), static_cast<int8_t>(sn.y)};
        p.movementRemaining = p.stats.movement;
    }
    for (int id : koIds) s.getPlayer(id).state = PlayerState::KO;

    s.ball.position = {static_cast<int8_t>(ballX), static_cast<int8_t>(ballY)};
    if (carrierId > 0) {
        s.ball.isHeld = true;
        s.ball.carrierId = carrierId;
    } else {
        s.ball.isHeld = false;
        s.ball.carrierId = -1;
    }
    return s;
}

// S3 (diag_risk_sequencing_harness.cpp states_risk_seq.inc): a DODGE-first
// real turnover state where 5 REPOSITION alternatives sit within Q_MARGIN
// of the risky BLITZ's Q -- Stage 5 measured turnover 32.5%->7.0%, value
// +0.0424 (+6.2 SE), the cleanest validated Q-guard win in the corpus.
GameState makeS3State() {
    return makeRiskSeqState("wood-elf", "human", TeamSide::AWAY, 1, 4, 0, 0, 15, 7, 10,
        {{1,13,8,0},{2,15,12,0},{3,16,7,0},{4,14,8,0},{5,14,9,0},{6,15,6,0},{7,14,11,0},{8,14,10,0},
         {9,13,10,0},{10,15,7,0},{11,10,10,0},{13,14,6,1},{14,11,11,1},{15,13,5,1},{16,16,6,1},
         {17,16,9,0},{18,13,11,1},{19,16,10,0},{20,19,11,0},{21,17,7,1},{22,19,9,0}},
        {12});
}

// S7 (diag_risk_sequencing_harness.cpp states_risk_seq.inc): a PICKUP-first
// midgame turnover state where the risky PICKUP has a large genuine Q edge
// (~0.25) over every safe alternative -- Stage 5 measured turnover
// unchanged (17.0%->17.0%), value delta exactly 0 SE: the Q-guard must
// refuse to defer here, reproducing production exactly (this is the
// negative control that rules out the naive "always defer risky" rule,
// which lost -25.9 SE on this same state).
GameState makeS7State() {
    return makeRiskSeqState("human", "orc", TeamSide::HOME, 2, 6, 1, 0, 5, 8, -1,
        {{1,6,2,0},{2,11,6,1},{3,13,8,1},{4,12,7,1},{5,10,6,1},{6,3,4,0},{7,8,2,0},{8,8,7,1},
         {9,5,10,0},{10,5,7,0},{11,5,5,0},{12,14,4,1},{13,15,10,0},{14,6,9,0},{15,10,7,0},
         {16,13,3,1},{17,15,8,0},{18,11,7,0},{19,13,7,0},{20,14,8,0},{21,14,7,0},{22,4,9,1}},
        {});
}

MCTSConfig makeRiskSeqConfig(PolicyNetwork* zeroPolicy, bool riskDeferral) {
    MCTSConfig cfg;
    cfg.maxIterations = 100;
    cfg.timeBudgetMs = 0;
    cfg.explorationC = 1.0;
    cfg.dirichletAlpha = 0.0f;
    cfg.vfBlend = 0.0f;
    cfg.nRollouts = 1;
    cfg.policy = zeroPolicy;      // non-null only to activate heuristic prior
    cfg.policyBlend = 0.0f;       // floors (matches production replay config);
                                   // blend=0 means the (zero) weights are never used.
    cfg.riskDeferral = riskDeferral;
    return cfg;
}

} // anonymous namespace

// =============================================================
// MacroMCTSNode Tests
// =============================================================

TEST(MacroMCTSNode, MostVisitedChild) {
    MacroMCTSNode root;
    root.children.resize(3);
    root.children[0].visits = 5;
    root.children[1].visits = 20;
    root.children[2].visits = 10;

    auto* best = root.mostVisitedChild();
    ASSERT_NE(best, nullptr);
    EXPECT_EQ(best->visits, 20);
}

TEST(MacroMCTSNode, BestChildPUCTWithFPU) {
    MacroMCTSNode root;
    root.visits = 30;
    root.children.resize(3);

    // Two visited, one unvisited
    root.children[0].visits = 15;
    root.children[0].totalValue = 9.0;  // avg 0.6
    root.children[0].prior = 0.33f;
    root.children[0].parent = &root;

    root.children[1].visits = 15;
    root.children[1].totalValue = 3.0;  // avg 0.2
    root.children[1].prior = 0.33f;
    root.children[1].parent = &root;

    // Unvisited child should use FPU = avg(0.6, 0.2) = 0.4
    root.children[2].visits = 0;
    root.children[2].totalValue = 0.0;
    root.children[2].prior = 0.34f;
    root.children[2].parent = &root;

    auto* best = root.bestChildPUCT(2.5, /*maximize=*/true);
    ASSERT_NE(best, nullptr);
    // Unvisited child has high exploration bonus, should be selected
    EXPECT_EQ(best->visits, 0);
}

TEST(MacroMCTSNode, BestChildPUCTMinimizeForOpponentNode) {
    // When this node represents the OPPONENT's decision (maximize=false),
    // ranking should flip: with no exploration bonus advantage, the child
    // with the WORST value for searchingSide (i.e. best for the opponent)
    // should be favored over one with a better value.
    MacroMCTSNode root;
    root.visits = 30;
    root.children.resize(2);

    root.children[0].visits = 15;
    root.children[0].totalValue = 12.0;  // avg 0.8 -- great for searchingSide
    root.children[0].prior = 0.5f;
    root.children[0].parent = &root;

    root.children[1].visits = 15;
    root.children[1].totalValue = -12.0;  // avg -0.8 -- bad for searchingSide
    root.children[1].prior = 0.5f;
    root.children[1].parent = &root;

    auto* bestCooperative = root.bestChildPUCT(0.0, /*maximize=*/true);
    ASSERT_NE(bestCooperative, nullptr);
    EXPECT_DOUBLE_EQ(bestCooperative->totalValue, 12.0);

    auto* bestAdversarial = root.bestChildPUCT(0.0, /*maximize=*/false);
    ASSERT_NE(bestAdversarial, nullptr);
    EXPECT_DOUBLE_EQ(bestAdversarial->totalValue, -12.0);
}

// =============================================================
// MacroMCTSSearch Tests
// =============================================================

TEST(MacroMCTS, SearchReturnsValidMacro) {
    GameState state = makePlayState();

    MCTSConfig config;
    config.timeBudgetMs = 0;
    config.maxIterations = 50;

    MacroMCTSSearch search(nullptr, config, 42);
    Macro result = search.search(state);

    // Verify the returned macro is among available macros
    std::vector<Macro> macros;
    getAvailableMacros(state, macros);

    bool found = false;
    for (auto& m : macros) {
        if (m.type == result.type) {
            found = true;
            break;
        }
    }
    EXPECT_TRUE(found);
}

TEST(MacroMCTS, SearchWithValueFunction) {
    GameState state = makePlayState();

    std::vector<float> weights(NUM_FEATURES, 0.0f);
    weights[0] = 1.0f;
    LinearValueFunction vf(weights);

    MCTSConfig config;
    config.timeBudgetMs = 0;
    config.maxIterations = 100;

    MacroMCTSSearch search(&vf, config, 42);
    search.search(state);

    EXPECT_GT(search.lastIterations(), 0);
}

TEST(MacroMCTS, ScoringPositionFindsScore) {
    GameState state = makeScoringState();

    // Value function that rewards scoring
    std::vector<float> weights(NUM_FEATURES, 0.0f);
    weights[0] = 5.0f;  // score_diff
    weights[1] = 3.0f;  // my_score
    LinearValueFunction vf(weights);

    MCTSConfig config;
    config.timeBudgetMs = 0;
    config.maxIterations = 200;

    MacroMCTSSearch search(&vf, config, 42);
    Macro result = search.search(state);

    // Should prefer SCORE macro
    EXPECT_EQ(result.type, MacroType::SCORE);
}

// =============================================================
// Item 10 (proposals_item10_prior_floor_validation_20260714): defensive
// prior-floor rebalance -- REPOSITION floor 0.05->0.08, new FOUL cap 0.08
// (onDef-gated). Ratios survive the shared renorm, so assertions compare
// ratios, not absolute priors; each test asserts its candidate count n
// first since the floor/cap binding thresholds depend on it.
// =============================================================

TEST(MacroMCTS, DefensiveRepositionFloorBindsAtLargeNodes) {
    GameState state;
    state.phase = GamePhase::PLAY;
    state.activeTeam = TeamSide::HOME;
    state.half = 1;
    state.homeTeam.turnNumber = 3;
    state.homeTeam.rerolls = 3;
    state.awayTeam.rerolls = 3;
    state.weather = Weather::NICE;

    Player& carrier = state.getPlayer(12);
    carrier.id = 12;
    carrier.teamSide = TeamSide::AWAY;
    carrier.state = PlayerState::STANDING;
    carrier.position = {5, 7};
    carrier.stats = {6, 3, 3, 8};
    carrier.movementRemaining = 6;
    state.ball = BallState::carried({5, 7}, 12);

    Player& away2 = state.getPlayer(13);
    away2.id = 13;
    away2.teamSide = TeamSide::AWAY;
    away2.state = PlayerState::STANDING;
    away2.position = {6, 9};
    away2.stats = {6, 3, 3, 8};
    away2.movementRemaining = 6;

    // 14 free HOME players -> 14 REPOSITION + 2 BLITZ + END_TURN.
    int id = 1;
    for (int i = 0; i < 14; ++i) {
        Player& p = state.getPlayer(id);
        p.id = id;
        p.teamSide = TeamSide::HOME;
        p.state = PlayerState::STANDING;
        int x = 18 + (i % 3);
        int y = std::min(1 + i, 13);
        p.position = {static_cast<int8_t>(x), static_cast<int8_t>(y)};
        p.stats = {6, 3, 3, 8};
        p.movementRemaining = 6;
        id++;
        if (id == 12) id = 14; // skip reserved ids 12/13
    }

    PolicyNetwork zeroPolicy;
    MCTSConfig cfg;
    cfg.policy = &zeroPolicy;
    cfg.policyBlend = 0.0f;
    MacroMCTSSearch search(nullptr, cfg, 42);
    auto priors = search.expandRootPriorsForTest(state);
    ASSERT_GE(priors.size(), 13u);
    ASSERT_LE(priors.size(), 20u);

    float repoPrior = -1, blitzPrior = -1;
    for (auto& [m, prior] : priors) {
        if (m.type == MacroType::REPOSITION) repoPrior = prior;
        if (m.type == MacroType::BLITZ) blitzPrior = prior;
    }
    ASSERT_GE(repoPrior, 0.0f);
    ASSERT_GE(blitzPrior, 0.0f);
    // Post-patch: 0.08/0.20 = 0.400. Pre-patch (negative control): REPOSITION
    // is raw uniform (1/14 ~= 0.0714, the old 0.05 floor doesn't bind at
    // n=14) -> ratio ~= 0.357, outside this tolerance.
    EXPECT_NEAR(repoPrior / blitzPrior, 0.08f / 0.20f, 0.02f);
}

TEST(MacroMCTS, DefensiveFoulCapBindsAtSparseNodes) {
    // P162 (07.10.2026): ve hře se faul nabízí jen jako poslední akce tahu; tenhle test zkouší
    // aritmetiku priorů s faulem v široké nabídce, proto pravidlo po dobu testu vypíná.
    struct FoulRuleOff { FoulRuleOff() { setFoulOnlyLastEnabled(false); } ~FoulRuleOff() { setFoulOnlyLastEnabled(true); } } foulRuleOff;
    GameState state;
    state.phase = GamePhase::PLAY;
    state.activeTeam = TeamSide::HOME;
    state.half = 1;
    state.homeTeam.turnNumber = 3;
    state.homeTeam.rerolls = 3;
    state.awayTeam.rerolls = 3;
    state.weather = Weather::NICE;

    Player& carrier = state.getPlayer(12);
    carrier.id = 12;
    carrier.teamSide = TeamSide::AWAY;
    carrier.state = PlayerState::STANDING;
    carrier.position = {5, 7};
    carrier.stats = {6, 3, 3, 8};
    carrier.movementRemaining = 6;
    state.ball = BallState::carried({5, 7}, 12);

    Player& prone = state.getPlayer(13);
    prone.id = 13;
    prone.teamSide = TeamSide::AWAY;
    prone.state = PlayerState::PRONE;
    prone.position = {15, 8};

    Player& blockTarget = state.getPlayer(14);
    blockTarget.id = 14;
    blockTarget.teamSide = TeamSide::AWAY;
    blockTarget.state = PlayerState::STANDING;
    blockTarget.position = {18, 4};
    blockTarget.stats = {6, 3, 3, 8};
    blockTarget.movementRemaining = 6;

    Player& fouler = state.getPlayer(1);
    fouler.id = 1;
    fouler.teamSide = TeamSide::HOME;
    fouler.state = PlayerState::STANDING;
    fouler.position = {15, 7};
    fouler.stats = {6, 3, 3, 8};
    fouler.movementRemaining = 6;

    Player& blocker = state.getPlayer(2);
    blocker.id = 2;
    blocker.teamSide = TeamSide::HOME;
    blocker.state = PlayerState::STANDING;
    blocker.position = {18, 5};
    blocker.stats = {6, 4, 3, 8};
    blocker.movementRemaining = 6;

    // 2 free HOME REPOSITION fillers -> n=8: 2 BLITZ, 1 BLOCK, 1 FOUL, 3
    // REPOSITION, 1 END_TURN. At n=8, raw uniform 1/8=0.125 is ABOVE both
    // the old 0.05 REPOSITION floor and BLOCK's 0.12 floor (neither binds),
    // so pre-patch FOUL and BLOCK are exactly equal (both raw uniform).
    for (int i = 0; i < 2; ++i) {
        int id = 3 + i;
        Player& p = state.getPlayer(id);
        p.id = id;
        p.teamSide = TeamSide::HOME;
        p.state = PlayerState::STANDING;
        p.position = {static_cast<int8_t>(20 + i), static_cast<int8_t>(1 + i)};
        p.stats = {6, 3, 3, 8};
        p.movementRemaining = 6;
    }

    PolicyNetwork zeroPolicy;
    MCTSConfig cfg;
    cfg.policy = &zeroPolicy;
    cfg.policyBlend = 0.0f;
    MacroMCTSSearch search(nullptr, cfg, 42);
    auto priors = search.expandRootPriorsForTest(state);
    ASSERT_GE(priors.size(), 6u);
    ASSERT_LE(priors.size(), 12u);

    float foulPrior = -1, blitzPrior = -1, blockPrior = -1;
    for (auto& [m, prior] : priors) {
        if (m.type == MacroType::FOUL) foulPrior = prior;
        if (m.type == MacroType::BLITZ) blitzPrior = prior;
        if (m.type == MacroType::BLOCK) blockPrior = prior;
    }
    ASSERT_GE(foulPrior, 0.0f);
    ASSERT_GE(blitzPrior, 0.0f);
    ASSERT_GE(blockPrior, 0.0f);
    // Post-patch: 0.08/0.20 = 0.400. Pre-patch (negative control): FOUL is
    // raw uniform (1/8 = 0.125, uncapped) -> ratio 0.625, outside tolerance.
    EXPECT_NEAR(foulPrior / blitzPrior, 0.08f / 0.20f, 0.02f);
    // Pre-patch: FOUL == BLOCK (both raw uniform, EXPECT_LT fails).
    // Post-patch: FOUL capped to 0.08 < BLOCK's uncapped ~0.125 -> passes.
    EXPECT_LT(foulPrior, blockPrior);
}

TEST(MacroMCTS, RepositionFloorNoOpAtSmallNodes) {
    GameState state;
    state.phase = GamePhase::PLAY;
    state.activeTeam = TeamSide::HOME;
    state.half = 1;
    state.homeTeam.turnNumber = 3;
    state.homeTeam.rerolls = 3;
    state.awayTeam.rerolls = 3;
    state.weather = Weather::NICE;

    Player& carrier = state.getPlayer(12);
    carrier.id = 12;
    carrier.teamSide = TeamSide::AWAY;
    carrier.state = PlayerState::STANDING;
    carrier.position = {5, 7};
    carrier.stats = {6, 3, 3, 8};
    carrier.movementRemaining = 6;
    state.ball = BallState::carried({5, 7}, 12);

    Player& away2 = state.getPlayer(13);
    away2.id = 13;
    away2.teamSide = TeamSide::AWAY;
    away2.state = PlayerState::STANDING;
    away2.position = {6, 9};
    away2.stats = {6, 3, 3, 8};
    away2.movementRemaining = 6;

    // 3 free HOME players, no FOUL candidate (no prone/stunned enemy) ->
    // n=6: 2 BLITZ, 3 REPOSITION, 1 END_TURN.
    for (int i = 0; i < 3; ++i) {
        int id = 1 + i;
        Player& p = state.getPlayer(id);
        p.id = id;
        p.teamSide = TeamSide::HOME;
        p.state = PlayerState::STANDING;
        // P196 (15.10.2026): dřív (20+i, 1+i) — na soupeře nikdo nedosáhl a oba BLITZY se rozbalily
        // do prázdna; nabídka je už nedává. Teď na dosah.
        p.position = {static_cast<int8_t>(11), static_cast<int8_t>(3 + 3 * i)};
        p.stats = {6, 3, 3, 8};
        p.movementRemaining = 6;
    }

    PolicyNetwork zeroPolicy;
    MCTSConfig cfg;
    cfg.policy = &zeroPolicy;
    cfg.policyBlend = 0.0f;
    MacroMCTSSearch search(nullptr, cfg, 42);
    auto priors = search.expandRootPriorsForTest(state);
    ASSERT_LE(priors.size(), 12u);
    int n = static_cast<int>(priors.size());

    float repoPrior = -1, blitzPrior = -1;
    for (auto& [m, prior] : priors) {
        if (m.type == MacroType::REPOSITION) repoPrior = prior;
        if (m.type == MacroType::BLITZ) blitzPrior = prior;
    }
    ASSERT_GE(repoPrior, 0.0f);
    ASSERT_GE(blitzPrior, 0.0f);
    // At n<=12, raw uniform 1/n >= 0.0833 > 0.08, so the new floor never
    // binds -- priors must be identical to the pre-patch code (no-op).
    EXPECT_NEAR(repoPrior / blitzPrior, (1.0f / static_cast<float>(n)) / 0.20f, 1e-4f);
}

TEST(MacroMCTS, OffensivePriorsUntouchedByDefensiveRebalance) {
    // P162 (07.10.2026): ve hře se faul nabízí jen jako poslední akce tahu; tenhle test zkouší
    // aritmetiku priorů s faulem v široké nabídce, proto pravidlo po dobu testu vypíná.
    struct FoulRuleOff { FoulRuleOff() { setFoulOnlyLastEnabled(false); } ~FoulRuleOff() { setFoulOnlyLastEnabled(true); } } foulRuleOff;
    GameState state;
    state.phase = GamePhase::PLAY;
    state.activeTeam = TeamSide::HOME;
    state.half = 1;
    state.homeTeam.turnNumber = 3;
    state.homeTeam.rerolls = 3;
    state.awayTeam.rerolls = 3;
    state.weather = Weather::NICE;

    Player& carrier = state.getPlayer(1);
    carrier.id = 1;
    carrier.teamSide = TeamSide::HOME;
    carrier.state = PlayerState::STANDING;
    carrier.position = {12, 7};
    carrier.stats = {6, 3, 3, 8};
    carrier.movementRemaining = 6;
    state.ball = BallState::carried({12, 7}, 1);

    Player& prone = state.getPlayer(12);
    prone.id = 12;
    prone.teamSide = TeamSide::AWAY;
    prone.state = PlayerState::PRONE;
    prone.position = {18, 8};

    Player& fouler = state.getPlayer(2);
    fouler.id = 2;
    fouler.teamSide = TeamSide::HOME;
    fouler.state = PlayerState::STANDING;
    fouler.position = {18, 7};
    fouler.stats = {6, 3, 3, 8};
    fouler.movementRemaining = 6;

    Player& free1 = state.getPlayer(3);
    free1.id = 3;
    free1.teamSide = TeamSide::HOME;
    free1.state = PlayerState::STANDING;
    free1.position = {20, 2};
    free1.stats = {6, 3, 3, 8};
    free1.movementRemaining = 6;

    PolicyNetwork zeroPolicy;
    MCTSConfig cfg;
    cfg.policy = &zeroPolicy;
    cfg.policyBlend = 0.0f;
    MacroMCTSSearch search(nullptr, cfg, 42);
    auto priors = search.expandRootPriorsForTest(state);

    float repoPrior = -1, foulPrior = -1;
    for (auto& [m, prior] : priors) {
        if (m.type == MacroType::REPOSITION) repoPrior = prior;
        if (m.type == MacroType::FOUL) foulPrior = prior;
    }
    ASSERT_GE(repoPrior, 0.0f);
    ASSERT_GE(foulPrior, 0.0f);
    // onDef=false -> neither the REPOSITION floor nor the FOUL cap applies;
    // both stay raw uniform, identical pre- and post-patch.
    EXPECT_NEAR(repoPrior, foulPrior, 1e-6f);
}

// Item 7 prior-floor split: with two PICKUP candidates the secondary must
// carry HALF the primary's floor, so after renormalization the primary's
// root prior is exactly 2x the secondary's. Requires n >= 11 candidates so
// both floors (0.20 / 0.10) actually bind against the 1/n base.
// NEGATIVE CONTROL is two-stage (see protocol): before the generation
// patch this test fails at the ASSERT (no second PICKUP child exists);
// after generation but before the floor split it fails at EXPECT_NEAR
// with ratio == 1.0 -- the naive doubling this split is designed to avoid.
TEST(MacroMCTS, SecondaryPickupPriorIsHalfOfPrimary) {
    GameState state;
    state.phase = GamePhase::PLAY;
    state.activeTeam = TeamSide::HOME;
    state.half = 1;
    state.homeTeam.turnNumber = 2;   // turnsRemaining 7 > 3, scoreDiff 0 -> floor 0.20
    state.homeTeam.rerolls = 3;
    state.awayTeam.rerolls = 3;
    state.weather = Weather::NICE;
    state.ball = BallState::onGround({13, 7});

    // 10 free HOME players -> ~10 REPOSITION + 2 PICKUP + END_TURN, n >= 11.
    auto mk = [&](int id, Position pos) {
        Player& p = state.getPlayer(id);
        p.id = id;
        p.teamSide = TeamSide::HOME;
        p.state = PlayerState::STANDING;
        p.position = pos;
        p.stats = {6, 3, 3, 8};
        p.movementRemaining = 6;
        p.hasMoved = false;
        p.hasActed = false;
    };
    mk(1, {12, 7});                       // dist 1 -> score 27 (primary)
    mk(2, {10, 7});                       // dist 3 -> score 21 (secondary, gap 6)
    for (int i = 3; i <= 9; ++i) mk(i, {2, static_cast<int8_t>(2 * i - 5)});
    mk(10, {4, 7});                       // all i>=3: dist > MA+2 from the ball
    // One AWAY player far from everyone (no BLOCK/BLITZ/FOUL candidates).
    Player& away = state.getPlayer(12);
    away.id = 12;
    away.teamSide = TeamSide::AWAY;
    away.state = PlayerState::STANDING;
    away.position = {25, 13};
    away.stats = {6, 3, 3, 8};
    away.movementRemaining = 6;

    // Precondition: floors must bind (base 1/n < 0.10) and both pickers emit.
    std::vector<Macro> macros;
    getAvailableMacros(state, macros);
    ASSERT_GE(macros.size(), 11u);
    ASSERT_EQ(countMacroType(macros, MacroType::PICKUP), 2);

    PolicyNetwork pn;  // zero weights -- activates the heuristic floor block
    MCTSConfig cfg;
    cfg.policy = &pn;          // policyBlend stays 0.0 (production regime)
    cfg.maxIterations = 400;   // enough to visit every root child
    cfg.timeBudgetMs = 10000;
    MacroMCTSSearch search(nullptr, cfg, 42);
    search.search(state);

    float primary = -1.0f, secondary = -1.0f;
    for (const auto& cv : search.lastChildVisits()) {
        if (cv.macro.type != MacroType::PICKUP) continue;
        if (cv.macro.playerId == 1) primary = cv.prior;
        if (cv.macro.playerId == 2) secondary = cv.prior;
    }
    ASSERT_GT(primary, 0.0f);
    ASSERT_GT(secondary, 0.0f);
    EXPECT_NEAR(primary / secondary, 2.0f, 0.01f);
}

TEST(MacroMCTS, ChildVisitsRecorded) {
    GameState state = makePlayState();

    MCTSConfig config;
    config.timeBudgetMs = 0;
    config.maxIterations = 50;

    MacroMCTSSearch search(nullptr, config, 42);
    search.search(state);

    const auto& childVisits = search.lastChildVisits();
    EXPECT_GT(childVisits.size(), 0u);

    int totalVisits = 0;
    for (auto& cv : childVisits) {
        EXPECT_GT(cv.visits, 0);
        totalVisits += cv.visits;
    }
    EXPECT_GT(totalVisits, 0);
}

// =============================================================
// Item 10 (project_bloodbowl_item10_risk_sequencing_result_20260724):
// Q-guarded risk-sequencing defer, config_.riskDeferral (off by default).
// =============================================================

TEST(MacroMCTS, RiskDeferralOffMatchesBaselineOnS3) {
    // Baseline regression guard: riskDeferral=false must reproduce exactly
    // production's undeferred pick (BLITZ) on S3 -- the feature is fully
    // inert unless explicitly enabled.
    // ⭐⭐⭐ 02.09.2026, W-CIL: TENHLE TEST TVRDIL `== MacroType::BLITZ`,
    //   tedy SNIMEK HLEDANI. Snimek zestarne pri prvni zmene prostoru tahu --
    //   a to se stalo dvakrat za dva dny (M13 31.08., W-CIL 02.09.).
    //   ⛔ Navic je S3 podle vlastniho komentare vyse pozice, kde PET presunu
    //     lezi v rozmezi Q_MARGIN od blitze. Prevracet skoro nerozhodnou
    //     pozici v pevne ocekavani znamena hlidat sum.
    //
    //   ⇒ Test ted tvrdi to, co ma v NAZVU a v ucelu: `riskDeferral` je pri
    //     vypnuti NECINNY, tedy hledani je DETERMINISTICKE a dva stejne
    //     spustene behy daji touz volbu. Na tom stoji i CRN v nocnich A/B:
    //     kdyby hledani nebylo deterministicke, parove srovnani nema smysl.
    //   ⭐ Neni to prepsani na zelenou -- je to vymena snimku za invariant.
    //     Uzivatel 02.09.: „ano, prepis ten test na invariant."
    GameState state = makeS3State();
    PolicyNetwork zeroPolicy;
    MCTSConfig cfg = makeRiskSeqConfig(&zeroPolicy, /*riskDeferral=*/false);

    MacroMCTSSearch searchA(nullptr, cfg, 42);
    const Macro a = searchA.search(state);
    MacroMCTSSearch searchB(nullptr, cfg, 42);
    const Macro b = searchB.search(state);

    EXPECT_EQ(a.type, b.type)
        << "vypnuty riskDeferral neni deterministicky => CRN v nocnich A/B nesedi";
    EXPECT_EQ(a.playerId, b.playerId);
    EXPECT_EQ(a.targetPos.x, b.targetPos.x);
    EXPECT_EQ(a.targetPos.y, b.targetPos.y);
}

TEST(MacroMCTS, RiskDeferralNoLongerNeededOnS3AfterItem14) {
    // S3 was originally the cleanest validated Q-guard win in the corpus
    // (Stage 5, 200 paired seeds: with riskDeferral=true the search used to
    // defer away from BLITZ to a safe REPOSITION, turnover 32.5%->7.0%,
    // value +6.2 SE). That Stage-5 measurement predates item 14
    // (project_bloodbowl_item14_blitzer_selection_ignores_path_risk_20260728):
    // expandBlitz picked S3's blitzer by dice+raw-distance alone, with zero
    // regard for the mover's agility/Dodge or tackle-zone density along the
    // approach -- the same root cause diagnosed on S2. With item 14's fix
    // (estimateBlitzFailChance, picking the lowest combined block+approach
    // fail probability), S3's BLITZ itself now resolves to a materially
    // safer blitzer/approach, so its true Q no longer sits within Q_MARGIN
    // of the safe alternatives -- the guard correctly finds nothing left to
    // defer from. This is item 14 fixing the root cause item 10 was
    // mitigating downstream, not a Q-guard regression: riskDeferral=true
    // must now match the undeferred BLITZ pick, same as riskDeferral=false.
    //
    // The Stage-5 numbers above are now stale for S3 specifically; item 10's
    // Q-guard mechanism itself is unaffected (still exercised by S7 below,
    // and by RiskDeferralOffMatchesBaselineOnS3's regression guard) and a
    // fresh Stage-5-style re-measurement is queued separately, not required
    // to land this fix.
    //
    // ⭐ 31.08.2026, M13: TENHLE TEST JE TED DUKAZ, ZE VYPINAC FUNGUJE.
    // Behem dne M13 (lezici smi deklarovat akci) prostor tahu na S3 zmenila
    // tak, ze Q-guard zase odkladal a vracel REPOSITION -- S3 ma v aktivnim
    // tymu SEST lezicich. Na zadost uzivatele ("zkus to rozdelit na dve mereni
    // kazde zvlast") sedi M13 od 31.08. za `setProneActionArm`, default OFF.
    // ⇒ S VYPNUTYM RAMENEM se S3 vraci PRESNE k puvodni volbe BLITZ.
    //   Kdyby tenhle test zacal padat, znamena to, ze do produkce proteklo
    //   neco, co melo zustat za vypinacem -- a to je cennejsi hlidka nez
    //   puvodni tvrzeni o item 14.
    // ⭐⭐⭐ 02.09.2026, W-CIL: pevne `== MacroType::BLITZ` odstraneno.
    //   DUVOD: jako hlidka na protekly vypinac to bylo ukotvene ke SNIMKU, ne
    //   ke vztahu -- takze zakricelo i na zmenu, ktera ZA ZADNYM vypinacem
    //   neni. Presne to se stalo dnes: `W-CIL` je oprava vady primo v produkci
    //   (cil pohybu musi byt pole, na kterem se da stat), zadne rameno v tom
    //   nefiguruje, a test presto hlasil „neco proteklo mimo vypinac".
    //   ⇒ Tenhle tvar uz jednou stal noc: [[feedback_arm_signal_incomplete...]].
    //
    //   ⇒ Test ted tvrdi VZTAH, ktery je jeho skutecnym obsahem a ktery
    //     zadna produkcni zmena neposune: na S3 uz Q-guard NEMA CO ODKLADAT,
    //     tedy ZAPNUTY a VYPNUTY davaji TOUZ volbu. Kdyz se prostor tahu
    //     zmeni a obe strany se posunou stejne, test mlci -- spravne.
    //     Kdyz se rozejdou, guard zase zacal zasahovat, a to VEDET CHCEME.
    //
    //   ⚠️ Hlidka na proteklé rameno se timhle NERUSI, jen se stehuje tam,
    //     kam patri: leak test v samotne noci („MOVED WITHOUT THE ARM
    //     ACTING: 0"), ktery meri rameno proti jeho vlastnimu citaci.
    GameState state = makeS3State();
    PolicyNetwork zeroPolicy;

    MCTSConfig cfgOff = makeRiskSeqConfig(&zeroPolicy, /*riskDeferral=*/false);
    MacroMCTSSearch searchOff(nullptr, cfgOff, 42);
    const Macro off = searchOff.search(state);

    MCTSConfig cfgOn = makeRiskSeqConfig(&zeroPolicy, /*riskDeferral=*/true);
    MacroMCTSSearch searchOn(nullptr, cfgOn, 42);
    const Macro on = searchOn.search(state);

    EXPECT_EQ(on.type, off.type)
        << "Q-guard na S3 zase odklada => uz NENI necinny, a to je zmena, "
           "kterou je treba vysvetlit (ne prepsat)";
    EXPECT_EQ(on.playerId, off.playerId);
}

TEST(MacroMCTS, RiskDeferralRefusesToDeferOnS7BigQEdge) {
    // S7: the risky PICKUP has a genuine ~0.25 Q edge over every safe
    // alternative -- the state that exposed naive "always defer risky" as
    // overcorrecting (-25.9 SE). The Q-guard must recognize the margin and
    // execute the risky pick anyway, exactly reproducing production
    // (Stage 5: turnover unchanged 17.0%->17.0%, value delta 0 SE).
    GameState state = makeS7State();
    PolicyNetwork zeroPolicy;
    MCTSConfig cfgOff = makeRiskSeqConfig(&zeroPolicy, /*riskDeferral=*/false);
    MacroMCTSSearch searchOff(nullptr, cfgOff, 42);
    Macro baseline = searchOff.search(state);

    MCTSConfig cfgOn = makeRiskSeqConfig(&zeroPolicy, /*riskDeferral=*/true);
    MacroMCTSSearch searchOn(nullptr, cfgOn, 42);
    Macro guarded = searchOn.search(state);

    EXPECT_EQ(guarded.type, baseline.type);
    EXPECT_EQ(guarded.playerId, baseline.playerId);
    EXPECT_EQ(guarded.targetId, baseline.targetId);
}

// S3/S7 above are real mined game states -- faithful but dense (21 players,
// cryptic coordinates). This is a small hand-built fixture demonstrating the
// same Q-guard mechanism transparently: exactly 2 candidate macros exist for
// HOME, one deliberately lopsided, one deliberately risk-free.
//
// Player 1 (ST1) is already adjacent to player 12 (ST6): defST(6) > 2*attST(1)
// gives the DEFENDER 3 dice (getBlockDiceInfo), i.e. they pick the
// worst-for-attacker of 3 rolls. Without Block, ATTACKER_DOWN or BOTH_DOWN
// (2/6 faces each die) force a turnover -- P(no bad face in 3 dice) =
// (4/6)^3 ~= 0.30, so BLITZ/BLOCK's real turnover chance here is ~70%,
// nowhere near a close call, comfortably clearing RISK_DEFER_RISKY_PTO.
// Player 2 is isolated with no adjacent enemies and nothing but open squares
// to move into -- its REPOSITION is a genuine zero-dice, zero-dodge action,
// nowhere near RISK_DEFER_SAFE_PTO's ceiling. Player 12 carries the ball
// (held, not on the ground) so PICKUP never enters the candidate set and
// the risky BLITZ has a real upside (knocking the carrier down) -- the root
// has exactly END_TURN/BLITZ/REPOSITION, nothing else to confound which
// macro production would pick. The carrier is deliberately placed far from
// AWAY's own endzone (low `proximity` in simulate()'s heuristic) so that
// upside is small enough to land the risky pick's Q within
// RISK_DEFER_Q_MARGIN of the safe REPOSITION's -- dice probabilities are
// quantized (1/6, 1/36, ...) and can't be tuned to hit an exact margin, but
// this board-position term is continuous and can.
GameState makeHandBuiltMismatch() {
    GameState state;
    state.phase = GamePhase::PLAY;
    state.activeTeam = TeamSide::HOME;
    state.half = 1;
    state.homeTeam.turnNumber = 1;
    state.homeTeam.rerolls = 0;
    state.awayTeam.rerolls = 0;
    state.homeTeam.blitzUsedThisTurn = false;
    state.weather = Weather::NICE;

    Player& weakBlitzer = state.getPlayer(1);
    weakBlitzer.id = 1;
    weakBlitzer.teamSide = TeamSide::HOME;
    weakBlitzer.state = PlayerState::STANDING;
    weakBlitzer.position = {6, 7};
    weakBlitzer.stats = {6, 3, 3, 8};
    weakBlitzer.movementRemaining = 6;

    // Retuned 2026-10-26 (PATE PRELADENI, P227): blitzujici sila 1 -> 3 (2 proti na nosice misto 3 proti,
    // ktere P227 zakazuje) a volny hrac {13,3} -> {15,3}. Zkouseno {9,3} {11,3} {13,5} {16,4} {17,3}:
    // zaklad pak nevoli BLITZ nebo strazce neodlozi. Aserce se NEOSLABILA.
    //
    // Retuned 2026-10-07 (CTVRTE PRELADENI): dvojice z x=14/15 na x=18/19.
    // Hranu posunulo pravidlo "nosic neblokuje a nefauluje" (getAvailableMacros
    // mu BLOCK a FOUL z nabidky skrta) -- plati i pro SOUPEROVA nosice v
    // simulovanych tazich, ten uz nevraci ranu, a zaklad zacal volit REPOSITION.
    // Zkouseny posuny dvojice o -10..+6 po dvou: rozlisuje jen -6 (x=8/9) a
    // +4 (x=18/19); ostatni bud zaklad nevoli BLITZ, nebo strazce neodlozi.
    // Aserce se NEOSLABILA.
    //
    // Retuned 2026-08-30 (TRETI PRELADENI): volny hrac presunut z {5,3} na
    // {13,3}. Hranu tentokrat posunula oprava M12 -- `ADVANCE` uz nerezignuje,
    // kdyz je zavrena primka a volno vedle, takze v rolloutech SOUPERUV nosic
    // neuvizne a riskantni BLITZ ztratil na hodnote: zaklad zacal volit
    // REPOSITION, tedy tyz tah, ktery ma vybrat teprve STRAZCE, a test prestal
    // rozlisovat.
    // ⚠️ Knoflik `proximity` (x-ova poloha dvojice) tentokrat NEZABRAL -- zkouseno
    //    x = 8, 10, 12, 17, 20, vsechny padaly. Zabralo az priblizeni VOLNEHO
    //    hrace k deji, ktere zmensi hodnotu REPOSITION jako alternativy.
    //    Aserce se NEOSLABILA, presunul se fixture -- jak zada komentar nize.
    //
    // Retuned 2026-08-24 from x=12/13 to x=14/15. Druhe preladeni z tehoz
    // duvodu jako to prvni: oprava pravidla posunula hranu. N8 (Both Down uz
    // obrance NEODSUNUJE a utocnik ho NENASLEDUJE, l. 514-519) ubrala blitzu
    // pozicni zisk, cimz se Q mezera zvetsila a strazce prestal odkladat.
    // Posun PRYC od AWAY endzony ji vraci na hranu -- tymz `proximity` knoflikem,
    // ktery popisuje komentar nize.
    // ⚠️ Tenhle test JE takhle krehky ZAMERNE (testuje strazce, ne geometrii),
    // ale znamena to, ze **kazda pravidlova oprava ho muze shodit** -- a je to
    // signal k preladeni, ne k oslabeni aserce.
    //
    // P298 (14.11.2026): přeladěno z x=18/19 a volného hráče (15,3) na x=6/7 a (6,1). Oprava pravidla
    // (blitz jen bez pohybu v kole) vzala simulacím nelegální blitz hráčem, který už se hnul, a základ
    // přestal volit BLITZ. Sken 18 × 40 postavení: na x=7 drží „základ BLITZ, strážce odloží za přesun 2“
    // celá oblast volného hráče vlevo nahoře ((3..9, 1..3) i (3..6, 11..13)) ⇒ zvoleno uprostřed. Aserce beze změny.
    // Retuned 2026-08-21 from x=15/16 to x=12/13. The fixture sits on a knife
    // edge by construction, and the P45 stand-up fix moved the edge: a blitzer
    // who fails the ~70 % roll used to lie there for the rest of the drive
    // (nobody in the engine ever stood up), so the risky BLITZ carried a
    // permanent body loss the search could see. Now he can get back up, the
    // downside shrank, and the undeferred baseline stopped picking BLITZ.
    // Moving the pair toward AWAY's endzone restores the Q gap via the same
    // `proximity` knob this comment already describes -- the guard, not the
    // geometry, is what the test is about.
    //
    // Positioned far from AWAY's own endzone (x=0) -- low `proximity` in
    // simulate()'s heuristic means dropping the ball here is a much smaller
    // swing than dropping it near their scoring end, a continuous knob for
    // narrowing the Q gap that dice-count stats can't provide (dice
    // probabilities are quantized: 1/6, 1/36, etc., not freely tunable).
    Player& strongDefender = state.getPlayer(12);
    strongDefender.id = 12;
    strongDefender.teamSide = TeamSide::AWAY;
    strongDefender.state = PlayerState::STANDING;
    strongDefender.position = {7, 7};
    strongDefender.stats = {6, 6, 3, 9};
    strongDefender.movementRemaining = 6;

    Player& freePlayer = state.getPlayer(2);
    freePlayer.id = 2;
    freePlayer.teamSide = TeamSide::HOME;
    freePlayer.state = PlayerState::STANDING;
    freePlayer.position = {6, 1};
    freePlayer.stats = {6, 3, 3, 8};
    freePlayer.movementRemaining = 6;

    // AWAY's own defender carries the ball -- gives the risky BLITZ a real
    // upside (knocking down the carrier is a genuine strategic win, not
    // just removing a body), so unguarded production actually picks it
    // despite the ~70% fail chance, and the guard's deferral is doing real
    // work rather than agreeing with what plain visit-based search would
    // have picked anyway.
    state.ball.isHeld = true;
    state.ball.carrierId = 12;
    state.ball.position = strongDefender.position;
    return state;
}

TEST(MacroMCTS, RiskDeferralDefersOnHandBuiltMismatch) {
    // P245 bod 3 (4.11.2026): 2 proti na nosiče se teď nabízí jen lovci (AG ≥ 4 + Strip Ball + Wrestle) nebo v nouzi;
    //   test hlídá odklad rizika, ne tuhle bránu ani zavazení zástěny (P245 bod 2 tu volí přesun sám) ⇒ po dobu testu vypnuto.
    // P227 (přeladěno 26.10.2026 po review M4): běží ve VÝCHOZÍ masce. Dřív tu bylo P227 vypnuté, protože
    // fixtura stála na blitzu 1 proti 6 (3 proti), který AI od P227 nenabízí — test tak hlídal situaci,
    // která ve hře nenastane. Teď síla 3 proti 6 = 2 proti na nosiče (P227 povolí).
    // P242b (03.11.2026): pojistka teď stojí v hloubce dosahu soupeře, ne v zóně. Bezpečný přesun hráče 2
    //   tím zhodnotil a základ ho volí sám — test pak nerozlišuje. Zkoušeno 50 polí volného hráče (x 5–22,
    //   y 1–12) s MA 6 i MA 5: žádné nedalo „základ BLITZ, strážce odloží“. Test hlídá ODKLAD RIZIKA, ne
    //   pojistku, proto P242b po dobu testu vypíná (jako P162 u priorů s faulem). Aserce se NEOSLABILA.
    // ⛔ jedna maska: dvě struktury za sebou by si `setExtraFeaturesOff` přepsaly
    // P249b/d (4.11.2026): útočník u nosiče teď smí i blok 2 proti (b) a odsun nosiče k dalšímu blokujícímu (d) mění
    //   hodnotu blitzu v simulacích — MCTS pak riskantní blitz nevolí sám. Test hlídá odklad rizika blitzu, ne P249b/d
    //   ⇒ po dobu testu vypnuto (aserce beze změny; zkoušeno: s d zapnutým základ blitz nevolí).
    // P249e (5.11.): blitz na nosiče se neodkládá za přesun hráče ze zálohy (zvedač + 2 na zeď) — hráč 2 tu zálohou je;
    //   test hlídá obecný odklad rizika ⇒ P249e po dobu testu vypnuto.
    struct SafetyDepthOff { SafetyDepthOff() { setExtraFeaturesOff(kP242SafetyDepth | kP245CarrierBlitzGate | kP245Obstruct | kP249bCarrierBlock | kP249dCarrierPush | kP249eCarrierBlitzLast); } ~SafetyDepthOff() { setExtraFeaturesOff(0); } } safetyDepthOff;
    GameState state = makeHandBuiltMismatch();

    PolicyNetwork zeroPolicy;
    MCTSConfig cfgOff = makeRiskSeqConfig(&zeroPolicy, /*riskDeferral=*/false);
    MacroMCTSSearch searchOff(nullptr, cfgOff, 42);
    Macro baseline = searchOff.search(state);
    ASSERT_EQ(baseline.type, MacroType::BLITZ)
        << "fixture precondition: undeferred production must pick the risky BLITZ";

    MCTSConfig cfgOn = makeRiskSeqConfig(&zeroPolicy, /*riskDeferral=*/true);
    MacroMCTSSearch searchOn(nullptr, cfgOn, 42);
    Macro guarded = searchOn.search(state);
    EXPECT_EQ(guarded.type, MacroType::REPOSITION);
    EXPECT_EQ(guarded.playerId, 2);
}

// P159 (17.10.2026, uživatel: „vše musí jít vyhodnotit hned - pravděpodobnost risku“): riziko akce
// se počítá z hodů. Úhyb AG4 na volné pole 2+ (1/6, stupeň 0), AG3 3+ (1/3, stupeň 1); úhyb + GFI
// se skládají („počítám celou náročnost“); zvednutí míče se nepočítá, jen cesta k němu.
TEST(MacroMCTS, P159DirectRiskIsComputedFromTheRolls) {
    GameState s;
    s.phase = GamePhase::PLAY;
    s.activeTeam = TeamSide::HOME;
    s.half = 1;
    s.homeTeam.turnNumber = 1;
    s.weather = Weather::NICE;
    auto put = [&](int id, TeamSide side, Position pos, PlayerStats st) {
        Player& p = s.getPlayer(id);
        p.id = id; p.teamSide = side; p.state = PlayerState::STANDING;
        p.position = pos; p.stats = st; p.movementRemaining = st.movement;
    };
    put(1, TeamSide::HOME, {10, 7}, {6, 3, 4, 8});   // AG4
    put(12, TeamSide::AWAY, {11, 7}, {6, 3, 3, 9});  // drží hráče 1 v tacklezóně
    Macro away;
    away.type = MacroType::REPOSITION; away.playerId = 1; away.targetPos = {8, 7};
    EXPECT_NEAR(macroDirectRisk(s, away), 1.0 / 6.0, 1e-9) << "AG4 úhyb do prázdna = 2+";
    EXPECT_EQ(riskTier(macroDirectRisk(s, away)), 0);

    s.getPlayer(1).stats.agility = 3;
    EXPECT_NEAR(macroDirectRisk(s, away), 1.0 / 3.0, 1e-9) << "AG3 úhyb do prázdna = 3+";
    EXPECT_EQ(riskTier(macroDirectRisk(s, away)), 1);

    s.getPlayer(1).stats.agility = 4;
    s.getPlayer(1).movementRemaining = 1;   // na pole o 2 dál už jen s GFI
    Macro far = away;
    far.targetPos = {8, 7};
    far.gfiAllowance = 1;
    const double both = macroDirectRisk(s, far);
    EXPECT_NEAR(both, 1.0 - (5.0 / 6.0) * (5.0 / 6.0), 1e-9) << "úhyb 2+ i GFI 2+ dohromady";
    EXPECT_EQ(riskTier(both), 1);

    // Zvednutí míče: cesta bez úhybu ⇒ riziko 0, i když hod na zvednutí čeká.
    put(2, TeamSide::HOME, {3, 3}, {5, 3, 2, 9});   // AG2, daleko od soupeře
    s.ball.isHeld = false; s.ball.carrierId = -1; s.ball.position = {5, 3};
    Macro pick;
    pick.type = MacroType::PICKUP; pick.playerId = 2; pick.targetPos = {5, 3};
    EXPECT_EQ(macroDirectRisk(s, pick), 0.0);
}

// =============================================================
// MacroMCTSPolicy Tests
// =============================================================

TEST(MacroMCTSPolicy, ReturnsValidAction) {
    GameState state = makePlayState();

    MCTSConfig config;
    config.timeBudgetMs = 0;
    config.maxIterations = 50;

    MacroMCTSPolicy policy(nullptr, config, 42);
    Action action = policy(state);

    // Verify it's a valid action
    std::vector<Action> available;
    getAvailableActions(state, available);

    bool found = false;
    for (auto& a : available) {
        if (a.type == action.type && a.playerId == action.playerId &&
            a.targetId == action.targetId && a.target == action.target) {
            found = true;
            break;
        }
    }
    EXPECT_TRUE(found);
}

TEST(MacroMCTSPolicy, PlanExecutionMultipleActions) {
    // A SCORE macro should produce multiple MOVE actions from the plan
    GameState state = makeScoringState();
    // P175 (08.10.2026): mimo poslední kolo se TD s míčem v bezpečí zdržuje; test zkouší průchod
    // plánu SCORE přes víc akcí, proto je zdržování po dobu testu vypnuté.
    struct NoStall { NoStall() { setCageFeaturesOff(kFeatStall); } ~NoStall() { setCageFeaturesOff(0); } } noStall;

    // Value function that rewards scoring
    std::vector<float> weights(NUM_FEATURES, 0.0f);
    weights[0] = 5.0f;
    weights[1] = 3.0f;
    LinearValueFunction vf(weights);

    MCTSConfig config;
    config.timeBudgetMs = 0;
    config.maxIterations = 200;

    MacroMCTSPolicy policy(&vf, config, 42);

    // First call should trigger search + return first action
    Action a1 = policy(state);
    EXPECT_EQ(a1.type, ActionType::MOVE);
    EXPECT_EQ(a1.playerId, 1);

    // Execute and call again — should continue from plan
    DiceRoller dice(42);
    executeAction(state, a1, dice, nullptr);
    Action a2 = policy(state);
    EXPECT_EQ(a2.type, ActionType::MOVE);
    EXPECT_EQ(a2.playerId, 1);
}

TEST(MacroMCTSPolicy, DecisionLogging) {
    GameState state = makePlayState();

    MCTSConfig config;
    config.timeBudgetMs = 0;
    config.maxIterations = 50;

    // Loguje se jen rozhodnutí search(); míč u soupeře, aby tah neplánovala klec (P126).
    for (const auto& p : state.players) {
        if (p.teamSide == TeamSide::AWAY && p.isOnPitch()) {
            state.ball = BallState::carried(p.position, p.id);
            break;
        }
    }
    MacroMCTSPolicy policy(nullptr, config, 42);
    policy.setLogDecisions(true, 10);

    policy(state);

    const auto& decisions = policy.decisions();
    ASSERT_GE(decisions.size(), 1u);   // P100: dřív EXPECT + if — při prázdném logu se zbytek přeskočil
    const auto& dec = decisions[0];
    EXPECT_GT(dec.visits.size(), 0u);
    // Visit fractions of top-K should sum to a large portion (but <1.0 if >topK children)
    float sum = 0;
    for (auto& v : dec.visits) sum += v.visitFraction;
    EXPECT_NEAR(sum, 1.0f, 0.3f);
}

TEST(MacroMCTSPolicy, FallbackOnInvalidPlan) {
    // Test that policy gracefully handles plan invalidation
    GameState state = makePlayState();

    MCTSConfig config;
    config.timeBudgetMs = 0;
    config.maxIterations = 30;

    MacroMCTSPolicy policy(nullptr, config, 42);

    // First call
    Action a = policy(state);

    // Execute action
    DiceRoller dice(42);
    executeAction(state, a, dice, nullptr);

    // Drastically change the state to invalidate the plan
    state.activeTeam = TeamSide::AWAY;
    state.phase = GamePhase::PLAY;
    state.awayTeam.turnNumber = 1;

    // Policy should handle this gracefully (search again or use fallback)
    Action a2 = policy(state);
    // Just verify it returns something valid
    std::vector<Action> available;
    getAvailableActions(state, available);
    bool found = false;
    for (auto& av : available) {
        if (av.type == a2.type && av.playerId == a2.playerId &&
            av.targetId == a2.targetId && av.target == a2.target) {
            found = true;
            break;
        }
    }
    EXPECT_TRUE(found);
}

// ============================================================================
// ⭐⭐⭐ KLEC/K6 (10.09.2026) — PRÁZDNÉ ROZBALENÍ NESMÍ PROPADNOUT CELÉ KOLO.
//
// Kauzální řetěz (dohledaný, ne hypotéza):
//   `macro_actions.cpp` nabídne makro → `greedyExpandMacro` vrátí PRÁZDNO →
//   `macro_mcts.cpp` na prázdný plán vracel `Action{END_TURN}` ⇒ zahodily se
//   VŠECHNY zbývající aktivace, ne jen aktivace toho jednoho hráče.
// ⚠️ Že „propadlé kolo je ta skutečná škoda" (a ne to, že nosič stojí) je
//   ODVOZENÍ agenta z 10.09., ne uživatelova doktrína. Změřených 57,7 % z
//   `evidence/carrier_marked_end_20260910.md` říká jen to, že se nosič v kole
//   vůbec neobjevil.
//
// ⛔ Hodnotová funkce tu NENÍ kosmetika. Bez ní hledání v ručně staveném
//   stavu volí `END_TURN` samo (proměřeno sondou 10.09.) a test by pak
//   netestoval nic: propadlé kolo by nebylo od legitimního „ukončit kolo"
//   rozeznatelné. Váhy jsou proto minimální a jednosměrné:
//   f23 „je můj tah" +1 (ukončení kola je nejhorší dítě), f17 „naše průměrné
//   x" -1 (pohyb vpřed je horší než stát) ⇒ hledání zvolí makro, které NIC
//   NEUDĚLÁ. Přesně ta situace, kterou K6 řeší.
// ============================================================================

namespace {
void k6AddPlayer(GameState& s, int id, TeamSide side, int x, int y, bool acted) {
    Player& p = s.getPlayer(id);
    p.id = id; p.teamSide = side; p.state = PlayerState::STANDING;
    p.position = {static_cast<int8_t>(x), static_cast<int8_t>(y)};
    p.stats = {6, 3, 3, 8};
    p.movementRemaining = 6; p.hasMoved = false; p.hasActed = acted;
}

// Nosič dvě pole od koncové zóny, ale ZAZDĚNÝ vlastními těly ze všech osmi
// stran ⇒ `SCORE` se nabízí (dist 2 <= dosah 8), a rozbalí se do NIČEHO.
// `spareMover` = navíc jeden volný hráč, který užitečný pohyb MÁ.
GameState makeK6WalledCarrier(bool spareMover) {
    GameState s;
    s.phase = GamePhase::PLAY;
    s.activeTeam = TeamSide::HOME;
    s.half = 1;
    s.homeTeam.turnNumber = 3;
    s.homeTeam.rerolls = 3;
    s.awayTeam.rerolls = 3;
    s.homeTeam.blitzUsedThisTurn = true;   // ať nabídku nekomplikuje BLITZ
    s.homeTeam.passUsedThisTurn = true;
    s.weather = Weather::NICE;

    k6AddPlayer(s, 1, TeamSide::HOME, 23, 7, false);
    s.ball = BallState::carried({23, 7}, 1);
    int id = 2;
    for (int dx = -1; dx <= 1; ++dx) {
        for (int dy = -1; dy <= 1; ++dy) {
            if (!dx && !dy) continue;
            k6AddPlayer(s, id++, TeamSide::HOME, 23 + dx, 7 + dy, /*acted=*/true);
        }
    }
    k6AddPlayer(s, 10, TeamSide::HOME, 10, 3, false);
    if (spareMover) k6AddPlayer(s, 11, TeamSide::HOME, 21, 7, false);
    k6AddPlayer(s, 12, TeamSide::AWAY, 5, 1, false);
    return s;
}

LinearValueFunction k6StandStillVf() {
    std::vector<float> w(NUM_FEATURES, 0.0f);
    w[23] = 1.0f;    // f23 = je můj tah  ⇒ END_TURN je nejhorší dítě
    w[17] = -1.0f;   // f17 = naše průměrné x ⇒ pohyb vpřed je horší než stát
    return LinearValueFunction(w);
}

MCTSConfig k6Config() {
    MCTSConfig cfg;
    cfg.timeBudgetMs = 0;
    cfg.maxIterations = 200;
    cfg.vfBlend = 1.0f;   // bez tohohle se `k6StandStillVf` vůbec nečte
    return cfg;
}

size_t k6ExpandCount(const GameState& state, const Macro& m) {
    GameState clone = state.clone();
    DiceRoller dice(4321);
    return greedyExpandMacro(clone, m, dice).actions.size();
}

bool k6PlayerHasLegalMove(const GameState& state, int playerId) {
    std::vector<Action> available;
    getAvailableActions(state, available);
    for (auto& a : available) {
        if (a.type == ActionType::MOVE && a.playerId == playerId) return true;
    }
    return false;
}
}  // namespace

TEST(MacroMCTSPolicy, K6EmptyExpansionDoesNotForfeitTheRestOfTheTurn) {
    // P187 (09.10.2026): od té doby se nosič s časovou rezervou „nevypouští“, řadič klece zůstává
    // ve fázi klece a volného hráče 10 sám pošle dopředu — správně, ale tenhle přípravek míří na
    // ZÁCHRANU K6 V HLEDÁNÍ (makro rozbalené do prázdna), ne na řadič ⇒ běží se stavem řadiče,
    // pro který byl postaven (nosič vypuštěn, řadič nic nepřidává).
    struct ReleasedAsBefore {
        unsigned saved = cageFeaturesOff();
        ReleasedAsBefore() { setCageFeaturesOff(saved | kFeatReleaseNeedsNoSlack); }
        ~ReleasedAsBefore() { setCageFeaturesOff(saved); }
    } releasedAsBefore;

    GameState state = makeK6WalledCarrier(/*spareMover=*/true);
    LinearValueFunction vf = k6StandStillVf();
    MCTSConfig cfg = k6Config();

    // --- SEBEKONTROLA STAVU (bod 4 zadání): postavil jsem, co si myslím? ---
    // (a) nosič je zazděný: nemá ANI JEDEN legální pohyb, tedy nemůže ani
    //     skórovat, ani postoupit -- ne proto, že by byl daleko, ale proto,
    //     že nemá kam šlápnout.
    ASSERT_FALSE(k6PlayerHasLegalMove(state, 1))
        << "fixture je vadný: nosič se přece hýbat může";
    // (b) hráč 11 pohyb MÁ -- jinak by se nedalo tvrdit, že o něco přišel.
    ASSERT_TRUE(k6PlayerHasLegalMove(state, 11))
        << "fixture je vadný: druhý hráč nemá co dělat, propadlé kolo nic nestojí";
    // (c) P196 (15.10.2026): dřív se tu chtělo, aby hledání zvolilo makro, které se rozbalí
    //     do NIČEHO (SCORE zazděného nosiče) a záchrana K6 ho nahradila. Nabídka takové makro
    //     už nedává (MacroActions.EveryOfferedMacroExpandsToAnAction) ⇒ požadavek „kolo
    //     nepropadne“ se plní dřív: v nabídce zůstane jen to, co jde, a hledání zvolí rovnou to.
    //     Kontrola, že to není prázdné tvrzení: nabídka má co nabídnout a nic z ní není prázdné.
    std::vector<Macro> offered;
    getAvailableMacros(state, offered, cfg.dauntlessInOffer);
    size_t workable = 0;
    for (auto& m : offered) {
        if (m.type == MacroType::END_TURN) continue;
        ASSERT_GT(k6ExpandCount(state, m), 0u) << "nabídka dala prázdné makro typu " << static_cast<int>(m.type);
        ++workable;
    }
    ASSERT_GE(workable, 1u) << "fixture je vadný: hráč 11 nedostal nic";

    long drain[kMacroNoopSlots]; takeMacroNoopStats(drain);

    MacroMCTSPolicy policy(&vf, cfg, 42);
    Action action = policy(state);

    // P196: dřív tu stálo „akce není END_TURN a patří hráči 11“. S touhle hodnotovou funkcí
    // (pohyb vpřed je horší než stát) ale hledání END_TURN cení výš než přesun hráče 11
    // (Q 0,667 × 0,505, 15.10.2026) — prázdné SCORE dřív vyhrávalo jen tím, že se nestalo nic.
    // Platí dál: rozhodlo hledání nad tím, co jde, ne záchrana.
    EXPECT_NE(action.playerId, 1) << "nosič se hýbat nemůže, akce nemůže být jeho";
    EXPECT_EQ(policy.lastDecision().source, MacroDecisionInfo::Source::SEARCH);

    long k6[kMacroNoopSlots]; takeMacroNoopStats(k6);
    EXPECT_EQ(k6[0], 1) << "měřidlo: jedno zahrané makro";
    EXPECT_EQ(k6[1], 0) << "měřidlo: zahrané makro se rozbalilo do prázdna (P196: nemá kde vzniknout)";
    EXPECT_EQ(k6[3], 0) << "měřidlo: kolo tedy propadnout nesmělo";
}

TEST(MacroMCTSPolicy, K6StillEndsTheTurnWhenNothingCanBeDone) {
    // P187 (09.10.2026): od té doby se nosič s časovou rezervou „nevypouští“, řadič klece zůstává
    // ve fázi klece a volného hráče 10 sám pošle dopředu — správně, ale tenhle přípravek míří na
    // ZÁCHRANU K6 V HLEDÁNÍ (makro rozbalené do prázdna), ne na řadič ⇒ běží se stavem řadiče,
    // pro který byl postaven (nosič vypuštěn, řadič nic nepřidává).
    struct ReleasedAsBefore {
        unsigned saved = cageFeaturesOff();
        ReleasedAsBefore() { setCageFeaturesOff(saved | kFeatReleaseNeedsNoSlack); }
        ~ReleasedAsBefore() { setCageFeaturesOff(saved); }
    } releasedAsBefore;

    // ⛔ Druhá polovina páru: oprava NESMÍ vyrábět akci tam, kde žádná není.
    // P149 bod 2 (06.10.2026): tenhle přípravek stojí na hodnotové funkci, která dává listu
    // skoro přesně 1,0 (strop odhadu). Hodnota nevyužitých aktivací ho dorazí na strop, rozdíl
    // mezi dětmi zmizí (Q 0,4871 vs 0,4870) a hledání zvolí END_TURN rovnou — správná akce,
    // ale měřidla K6 níž by hlídala cestu, kterou hra nešla. Test míří na ZÁCHRANU K6,
    // ne na listový odhad ⇒ běží bez té hodnoty.
    struct NoActivationValue {
        double saved = activationValue();
        NoActivationValue() { setActivationValue(0.0); }
        ~NoActivationValue() { setActivationValue(saved); }
    } noActivationValue;
    GameState state = makeK6WalledCarrier(/*spareMover=*/false);
    LinearValueFunction vf = k6StandStillVf();
    MCTSConfig cfg = k6Config();

    // SEBEKONTROLA: nic jiného než END_TURN nejde. P196 (15.10.2026): dřív nabídka dávala navíc
    // SCORE zazděného nosiče, který se rozbalil do prázdna, a test hlídal, že ho záchrana K6
    // „nezachrání“ vymyšlenou akcí. Nabídka ho už nedává ⇒ zbývá jen END_TURN — přesná podmínka,
    // za které END_TURN zůstává správná odpověď. Pozitivní kontrola tého fixtury s volným hráčem
    // je K6EmptyExpansionDoesNotForfeitTheRestOfTheTurn (tam nabídka něco má).
    std::vector<Macro> offered;
    getAvailableMacros(state, offered, cfg.dauntlessInOffer);
    for (auto& m : offered)
        ASSERT_EQ(m.type, MacroType::END_TURN) << "fixture je vadný: nabídnuto makro typu " << static_cast<int>(m.type);
    ASSERT_FALSE(k6PlayerHasLegalMove(state, 1));

    long drain[kMacroNoopSlots]; takeMacroNoopStats(drain);

    MacroMCTSPolicy policy(&vf, cfg, 42);
    Action action = policy(state);

    EXPECT_EQ(action.type, ActionType::END_TURN)
        << "když opravdu nic nejde, kolo se ukončit MÁ -- jinak je to přeoprava";

    long k6[kMacroNoopSlots]; takeMacroNoopStats(k6);
    EXPECT_EQ(k6[1], 0) << "měřidlo: nic prázdného se nezahrálo";
    EXPECT_EQ(k6[2], 0) << "měřidlo: zachraňovat nebylo co";
}

// ---------------------------------------------------------------------------
// P149 bod 2 (06.10.2026): cena turnoveru v hledání. Listový odhad přičítá hledající
// straně hodnotu každé aktivace, kterou v tomto tahu ještě má; turnover i END_TURN
// o ni přijdou tím, že tah skončí.
// ---------------------------------------------------------------------------
namespace {
struct ActivationValueGuard {   // vrátí výchozí hodnotu i po neúspěšném testu
    double saved = activationValue();
    ~ActivationValueGuard() { setActivationValue(saved); }
};
}  // namespace

TEST(TurnoverCost, LeafCreditsEveryActivationStillAvailable) {
    ActivationValueGuard guard;
    MCTSConfig config;
    config.timeBudgetMs = 0;
    config.maxIterations = 10;
    MacroMCTSSearch search(nullptr, config, 42);

    GameState state = makePlayState();
    const TeamSide me = state.activeTeam;
    const int avail = activationsStillAvailable(state, me);
    ASSERT_GE(avail, 3);

    setActivationValue(0.0);
    const double plain = search.evaluateLeaf(state, me);
    setActivationValue(0.024);
    const double credited = search.evaluateLeaf(state, me);
    EXPECT_NEAR(credited - plain, 0.024 * avail, 1e-9);

    // hráč, který už hrál, se nepočítá
    GameState oneActed = state.clone();
    bool marked = false;
    oneActed.forEachOnPitch(me, [&](const Player& p) {
        if (!marked && !p.hasActed && !p.hasMoved && p.canAct()) {
            oneActed.getPlayer(p.id).hasActed = true;
            marked = true;
        }
    });
    ASSERT_TRUE(marked);
    EXPECT_NEAR(credited - search.evaluateLeaf(oneActed, me), 0.024, 1e-9);
}

TEST(TurnoverCost, NothingIsCreditedOnceTheTurnIsOver) {
    ActivationValueGuard guard;
    MCTSConfig config;
    config.timeBudgetMs = 0;
    config.maxIterations = 10;
    MacroMCTSSearch search(nullptr, config, 42);

    GameState state = makePlayState();
    const TeamSide me = state.activeTeam;
    // týž stav, ale na tahu je soupeř (po END_TURN nebo po turnoveru): naše nevyužité
    // aktivace propadly, soupeřovy se z našeho pohledu nepřičítají ani neodečítají
    GameState over = state.clone();
    over.activeTeam = opponent(me);

    setActivationValue(0.0);
    const double plain = search.evaluateLeaf(over, me);
    setActivationValue(0.024);
    EXPECT_NEAR(search.evaluateLeaf(over, me), plain, 1e-9);
}

TEST(TurnoverCost, DefaultIsTheMeasuredValueAndItIsOn) {
    // „Hotovo“ = zapnuto ve výchozím stavu (06.10.: odklad rizika byl napsaný a vypnutý).
    EXPECT_NEAR(activationValue(), 0.024, 1e-12);
}

// Review 08.10.2026 (P181 nález 7): zakázané makro (řadič klece: skórování ve zdržovacím tahu, odvod
// nosiče z klece…) se z kořene hledání vyřadí PŘED výpočtem — nedostane žádnou návštěvu a strom se
// staví nad tím, co se hrát smí. Dřív se filtroval až výsledek a hrálo se dítě s hrstkou návštěv.
TEST(MacroMCTSSearch, AVetoedMacroIsRemovedFromTheRootBeforeTheSearchRuns) {
    GameState state = makeK6WalledCarrier(/*spareMover=*/true);
    LinearValueFunction vf = k6StandStillVf();
    MCTSConfig cfg = k6Config();
    auto visitsOfRepositions = [&](bool veto, Macro& picked) {
        MacroMCTSSearch search(&vf, cfg, 42);
        if (veto) search.setRootVeto([](const Macro& m) { return m.type == MacroType::REPOSITION; });
        picked = search.search(state);
        int n = 0;
        for (const auto& c : search.lastChildVisits()) if (c.macro.type == MacroType::REPOSITION) n += c.visits;
        return n;
    };
    Macro free, vetoed;
    ASSERT_GT(visitsOfRepositions(false, free), 0) << "pozitivní kontrola: bez zákazu hledání přesuny zkoumá";
    EXPECT_EQ(visitsOfRepositions(true, vetoed), 0) << "zakázané makro nedostane žádnou návštěvu";
    EXPECT_NE(vetoed.type, MacroType::REPOSITION);
}

// P211 (uživatel 15.10.2026: „útěk z kontaktu až na konec tahu“). Jediný náš hráč — gutter runner
// (MA9 AG4 Dodge) — stojí v obraně v kontaktu se soupeřem, výhodný blok nemá. Hledání chce tah
// ukončit; před koncem tahu se zahraje útěk (zdroj ESCAPE), ne END_TURN.
TEST(MacroMCTSPolicy, P211AgilePlayerEscapesBeforeTheTurnEnds) {
    GameState state;
    state.phase = GamePhase::PLAY;
    state.activeTeam = TeamSide::HOME;
    state.half = 1;
    state.homeTeam.turnNumber = 2;
    state.weather = Weather::NICE;
    Player& gr = state.getPlayer(1);
    gr.id = 1; gr.teamSide = TeamSide::HOME; gr.state = PlayerState::STANDING;
    gr.position = {10, 7}; gr.stats = {9, 2, 4, 7}; gr.movementRemaining = 9;
    gr.skills.add(SkillName::Dodge);
    Player& o = state.getPlayer(12);
    o.id = 12; o.teamSide = TeamSide::AWAY; o.state = PlayerState::STANDING;
    o.position = {11, 7}; o.stats = {6, 3, 3, 8}; o.movementRemaining = 6;
    // 16.10.2026: míč nese jiný soupeř — od nosiče se neutíká (DefenderMarkingTheCarrierDoesNotEscape).
    Player& c = state.getPlayer(13);
    c.id = 13; c.teamSide = TeamSide::AWAY; c.state = PlayerState::STANDING;
    c.position = {22, 2}; c.stats = {6, 3, 3, 8}; c.movementRemaining = 6;
    state.ball = BallState::carried({22, 2}, 13);
    state.homeTeam.blitzUsedThisTurn = true;   // test zkouší útěk na konci tahu, ne volbu blitzu

    MCTSConfig config;
    config.timeBudgetMs = 0;
    config.maxIterations = 50;
    MacroMCTSPolicy policy(nullptr, config, 42);
    const Action action = policy(state);
    EXPECT_EQ(action.playerId, 1) << "hraje se útěk, ne konec tahu";
    EXPECT_NE(action.type, ActionType::END_TURN);
    EXPECT_EQ(policy.lastDecision().source, MacroDecisionInfo::Source::ESCAPE);
    EXPECT_EQ(policy.lastDecision().macro.type, MacroType::REPOSITION);
}

// P159 (16.10.2026): odklad riskantní akce smí riskantní makro jen ODSUNOUT.
// Bezpečná alternativa, po které riskantní makro propadne (přesun TÉHOŽ hráče —
// blitz už nikdy nepřijde), se nesmí vybrat; přesun jiného, vzdáleného hráče ano.
TEST(MacroMCTS, P159DeferralNeverDropsTheRiskyMacro) {
    // P219 (agilní blitz jen při šanci srazit × odskočit ≥ 0,5) by tu blitz nenabídl — test hlídá jiné pravidlo
    // P245 bod 3 (blitz na soupeřova nosiče jen se šancí srazit ≥ 1/2) taky — 2 kostky proti; po dobu testu vypnuto.
    struct GateOff { GateOff() { setExtraFeaturesOff(kP245CarrierBlitzGate); } ~GateOff() { setExtraFeaturesOff(0); } } gateOff;
    GameState state;
    state.phase = GamePhase::PLAY;
    state.activeTeam = TeamSide::HOME;
    state.half = 1;
    state.homeTeam.turnNumber = 1;
    state.homeTeam.rerolls = 0;
    state.awayTeam.rerolls = 0;
    state.homeTeam.blitzUsedThisTurn = false;
    state.weather = Weather::NICE;

    auto put = [&](int id, TeamSide side, Position pos, PlayerStats st) {
        Player& p = state.getPlayer(id);
        p.id = id; p.teamSide = side; p.state = PlayerState::STANDING;
        p.position = pos; p.stats = st; p.movementRemaining = st.movement;
    };
    put(1, TeamSide::HOME, {10, 7}, {6, 2, 3, 8});   // slabý blitzer
    put(2, TeamSide::HOME, {3, 12}, {6, 3, 3, 8});   // daleko od děje
    put(12, TeamSide::AWAY, {13, 7}, {6, 4, 3, 9});  // silný cíl blitzu
    // P227 (21.10.2026): 2 kostky proti se nabízejí jen na soupeřova nosiče — cíl nese míč, jinak by
    // riskantní blitz v nabídce vůbec nebyl (test hlídá odklad, ne práh kostek).
    state.ball = BallState::carried({13, 7}, 12);

    std::vector<Macro> offer;
    getAvailableMacros(state, offer);
    const Macro* blitz = nullptr;
    const Macro* sameRepos = nullptr;
    const Macro* otherRepos = nullptr;
    for (const auto& m : offer) {
        // BLITZ nese jen cíl; blitzujícího vybere až rozbalení (pickBlitzer). Hráč 2 na cíl nedoběhne.
        if (m.type == MacroType::BLITZ && m.targetId == 12) blitz = &m;
        if (m.type == MacroType::REPOSITION && m.playerId == 1 && !sameRepos) sameRepos = &m;
        if (m.type == MacroType::REPOSITION && m.playerId == 2 && !otherRepos) otherRepos = &m;
    }
    ASSERT_NE(blitz, nullptr);
    ASSERT_NE(sameRepos, nullptr);
    ASSERT_NE(otherRepos, nullptr);

    DiceRoller dice(159);
    EXPECT_FALSE(deferralKeepsPick(state, *sameRepos, *blitz, dice))
        << "přesun téhož hráče blitz zruší — to není odklad";
    EXPECT_TRUE(deferralKeepsPick(state, *otherRepos, *blitz, dice))
        << "přesun vzdáleného hráče blitz nechá na později";
}

// =============================================================
// P240 (uživatel 3.11.2026): blok na 1 kostku s Block nebo Wrestle je OK; účel je preference, koho
// blokovat přednostně — mimo jiné hráč s Guard. Blok na něj dostane v MCTS prior aspoň 0,20 (jako
// nosič, P10a). Útočník s Block stojí mezi dvěma stejnými soupeři (oba 1 kostka), jen jeden má Guard.
// =============================================================
namespace {
GameState makeP240State() {
    GameState state;
    state.phase = GamePhase::PLAY;
    state.activeTeam = TeamSide::HOME;
    state.half = 1;
    state.homeTeam.turnNumber = 3;
    state.homeTeam.rerolls = 3;
    state.awayTeam.rerolls = 3;
    state.weather = Weather::NICE;
    auto place = [&](int id, TeamSide side, Position pos) -> Player& {
        Player& p = state.getPlayer(id);
        p.id = id;
        p.teamSide = side;
        p.state = PlayerState::STANDING;
        p.position = pos;
        p.stats = {6, 3, 3, 8};
        p.movementRemaining = 6;
        return p;
    };
    Player& att = place(1, TeamSide::HOME, {10, 7});
    att.stats.strength = 4;   // 4 proti 3 + asistence druhého obránce = 1 kostka na každého
    att.skills.add(SkillName::Block);
    place(12, TeamSide::AWAY, {11, 6});                                   // bez Guard
    place(13, TeamSide::AWAY, {11, 8}).skills.add(SkillName::Guard);      // s Guard
    // nosič soupeře daleko, aby blok nebyl na nosiče (P10a) a nabídka byla široká (víc než 5
    // kandidátů — jinak je rovnoměrný prior 1/n nad oběma prahy a žádný práh nezabere)
    place(14, TeamSide::AWAY, {3, 2});
    state.ball = BallState::carried({3, 2}, 14);
    for (int i = 0; i < 8; ++i) place(2 + i, TeamSide::HOME, {static_cast<int8_t>(18 + i % 3), static_cast<int8_t>(1 + i)});
    return state;
}

std::pair<float, float> p240BlockPriors(const GameState& state) {
    PolicyNetwork zeroPolicy;
    MCTSConfig cfg;
    cfg.policy = &zeroPolicy;
    cfg.policyBlend = 0.0f;
    MacroMCTSSearch search(nullptr, cfg, 42);
    float plain = -1.0f, guard = -1.0f;
    for (auto& [m, prior] : search.expandRootPriorsForTest(state)) {
        if (m.type != MacroType::BLOCK || m.playerId != 1) continue;
        if (m.targetId == 12) plain = prior;
        if (m.targetId == 13) guard = prior;
    }
    return {plain, guard};
}
} // namespace

TEST(MacroMCTS, P240GuardTargetHelper) {
    GameState state = makeP240State();
    EXPECT_TRUE(p240GuardTarget(state, Macro{MacroType::BLOCK, 1, 13, {-1, -1}}));
    EXPECT_FALSE(p240GuardTarget(state, Macro{MacroType::BLOCK, 1, 12, {-1, -1}})) << "bez Guard";
    EXPECT_TRUE(p240GuardTarget(state, Macro{MacroType::BLITZ, 1, 13, {-1, -1}})) << "blitz je taky blok";
    state.getPlayer(13).state = PlayerState::PRONE;
    EXPECT_FALSE(p240GuardTarget(state, Macro{MacroType::BLOCK, 1, 13, {-1, -1}})) << "ležící se neblokuje";
    state.getPlayer(13).state = PlayerState::STANDING;
    state.getPlayer(2).skills.add(SkillName::Guard);
    EXPECT_FALSE(p240GuardTarget(state, Macro{MacroType::BLOCK, 1, 2, {-1, -1}})) << "vlastní hráč s Guard";
    setExtraFeaturesOff(kP240GuardTarget);
    EXPECT_FALSE(p240GuardTarget(state, Macro{MacroType::BLOCK, 1, 13, {-1, -1}})) << "vypínač";
    setExtraFeaturesOff(0);
}

TEST(MacroMCTS, P240GuardTargetGetsBlockPriorFloor) {
    const GameState state = makeP240State();
    ASSERT_EQ(blockDiceCount(state, state.getPlayer(1), state.getPlayer(12)), 1) << "oba bloky na 1 kostku";
    ASSERT_EQ(blockDiceCount(state, state.getPlayer(1), state.getPlayer(13)), 1);

    const auto [plainOn, guardOn] = p240BlockPriors(state);
    ASSERT_GT(plainOn, 0.0f) << "blok na 1 kostku s Block zůstává v nabídce";
    ASSERT_GT(guardOn, 0.0f);
    // práhy přežijí společnou renormalizaci jako poměr: 0,20 / 0,12
    EXPECT_NEAR(guardOn / plainOn, 0.20f / 0.12f, 0.05f);

    // negativní kontrola: bez P240 mají oba bloky týž prior
    setExtraFeaturesOff(kP240GuardTarget);
    const auto [plainOff, guardOff] = p240BlockPriors(state);
    setExtraFeaturesOff(0);
    EXPECT_NEAR(guardOff / plainOff, 1.0f, 0.01f);
}

TEST(MacroMCTS, P240WrestleOneDieBlockStillOffered) {
    // uživatel 3.11.: „block s block nebo wrestle je OK na 1 kostku“ — Wrestle bez Block se z nabídky nevyřazuje
    GameState state = makeP240State();
    Player& att = state.getPlayer(1);
    att.skills.remove(SkillName::Block);
    att.skills.add(SkillName::Wrestle);
    const auto [plain, guard] = p240BlockPriors(state);
    EXPECT_GT(plain, 0.0f);
    EXPECT_GT(guard, 0.0f);
}

// ⭐ P244b (uživatel 3.11.2026: „AI může riskantní akci odkládat - ale … když je míč safe - začít kolo
// blitzem Ogra aby se někudy dalo projít pak“; návrh odsouhlasen „ano“). Výjimka z odkladu P159: blitz
// stupně rizika 1 jde první, když (1) náš nosič je mimo dosah všech soupeřů a (2) sražení cíle dá jinému
// našemu hráči, který ještě nehrál, odchod bez úhybu (stojí v zóně jen cíle). Každá podmínka i porušená.
namespace {
GameState p244Fixture() {
    GameState s;
    s.phase = GamePhase::PLAY;
    s.activeTeam = TeamSide::HOME;
    s.half = 1;
    s.homeTeam.turnNumber = 3;
    s.awayTeam.turnNumber = 3;
    s.weather = Weather::NICE;
    auto put = [&](int id, Position pos, PlayerStats st) {
        Player& p = s.getPlayer(id);
        p.id = id; p.teamSide = id <= 11 ? TeamSide::HOME : TeamSide::AWAY;
        p.state = PlayerState::STANDING; p.position = pos; p.stats = st; p.movementRemaining = st.movement;
    };
    put(1, {9, 7}, {5, 5, 2, 9});     // ogr ST5 MA5: 5 polí k cíli + 1 za ránu ⇒ 1× GFI (1/6) + blok 2 kostky naše
    put(2, {16, 6}, {6, 3, 3, 8});    // spoluhráč v tackle zóně cíle
    put(3, {2, 7}, {6, 3, 3, 8});     // nosič daleko vzadu
    put(12, {15, 7}, {5, 3, 3, 9});   // cíl blitzu
    s.ball.isHeld = true; s.ball.carrierId = 3; s.ball.position = {2, 7};
    return s;
}
Macro p244Blitz() {
    Macro m;
    m.type = MacroType::BLITZ; m.targetId = 12; m.declareBlitz = true;
    return m;
}
}  // namespace

TEST(MacroMCTS, P244bFixtureIsWhatItClaims) {
    const GameState s = p244Fixture();
    const double r = macroDirectRisk(s, p244Blitz());
    EXPECT_EQ(riskTier(r), 1) << r;
    EXPECT_FALSE(anyOpponentReaches(s, TeamSide::HOME, s.getPlayer(3).position));
    // spoluhráč 2 stojí v tackle zóně jen cíle (12)
    EXPECT_EQ(countTacklezones(s, s.getPlayer(2).position, TeamSide::HOME), 1);
}

TEST(MacroMCTS, P244bBlitzFirstWhenBallSafeAndItOpensAPath) {
    EXPECT_TRUE(blitzOpensPathWithBallSafe(p244Fixture(), p244Blitz()));
}

TEST(MacroMCTS, P244bNotWhenTheCarrierIsReachable) {
    GameState s = p244Fixture();
    Player& o = s.getPlayer(13);
    o.id = 13; o.teamSide = TeamSide::AWAY;
    o.state = PlayerState::STANDING; o.position = {6, 7}; o.stats = {6, 3, 3, 9}; o.movementRemaining = 6;
    ASSERT_TRUE(anyOpponentReaches(s, TeamSide::HOME, s.getPlayer(3).position));
    EXPECT_FALSE(blitzOpensPathWithBallSafe(s, p244Blitz()));
}

TEST(MacroMCTS, P244bNotWhenWeDoNotHoldTheBall) {
    GameState s = p244Fixture();
    s.ball.isHeld = false; s.ball.carrierId = -1;
    EXPECT_FALSE(blitzOpensPathWithBallSafe(s, p244Blitz()));
}

TEST(MacroMCTS, P244bNotWhenNothingOpens) {
    GameState s = p244Fixture();
    s.getPlayer(2).position = {5, 2};   // spoluhráč mimo zónu cíle — sražení mu nic neuvolní
    EXPECT_FALSE(blitzOpensPathWithBallSafe(s, p244Blitz()));
}

TEST(MacroMCTS, P244bNotWhenTheTeammateStaysMarkedByAnother) {
    GameState s = p244Fixture();
    Player& o = s.getPlayer(14);   // druhý soupeř drží spoluhráče 2 taky ⇒ sražení cíle ho neuvolní
    o.id = 14; o.teamSide = TeamSide::AWAY;
    o.state = PlayerState::STANDING; o.position = {17, 5}; o.stats = {5, 3, 3, 9}; o.movementRemaining = 5;
    ASSERT_FALSE(anyOpponentReaches(s, TeamSide::HOME, s.getPlayer(3).position));
    EXPECT_FALSE(blitzOpensPathWithBallSafe(s, p244Blitz()));
}

TEST(MacroMCTS, P244bNotWhenTheFreedTeammateAlreadyPlayed) {
    GameState s = p244Fixture();
    s.getPlayer(2).hasActed = true;
    EXPECT_FALSE(blitzOpensPathWithBallSafe(s, p244Blitz()));
}

TEST(MacroMCTS, P244bNotForTierTwoRisk) {
    GameState s = p244Fixture();
    s.getPlayer(1).position = {8, 7};   // o pole dál ⇒ 2× GFI
    ASSERT_EQ(riskTier(macroDirectRisk(s, p244Blitz())), 2);
    EXPECT_FALSE(blitzOpensPathWithBallSafe(s, p244Blitz()));
}
