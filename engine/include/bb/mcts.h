#pragma once

#include "bb/game_state.h"
#include "bb/rules_engine.h"
#include "bb/value_function.h"
#include "bb/feature_extractor.h"
#include "bb/policy_network.h"
#include "bb/dice.h"
#include <vector>
#include <cstdint>

namespace bb {

struct MCTSConfig {
    int timeBudgetMs = 1000;
    int maxIterations = 100000;
    double explorationC = 1.41;  // UCT constant
    int rolloutDepth = 0;        // 0 = pure value function eval
    bool verbose = false;
    const PolicyNetwork* policy = nullptr;  // If set, use PUCT instead of UCT
    int maxChildren = 0;   // Progressive widening: max children per node (0 = unlimited)
    float dirichletAlpha = 0.0f;   // Dirichlet noise alpha (0 = disabled, 0.3 for training)
    float dirichletWeight = 0.25f; // prior = (1-w)*policy + w*Dir(alpha)
    float policyBlend = 0.0f;     // Blend policy with heuristics: 0.0 = heuristics only, 1.0 = policy only
    float vfBlend = 0.0f;         // Blend VF with heuristic eval: 0.0 = heuristic only, 1.0 = VF only
    int nRollouts = 1;            // Rollouts averaged per leaf eval (open-loop): >1 cuts macro Q-variance ~sqrt(K)
    bool leafLookahead = false;   // Macro-MCTS only: bounded greedy 1-ply forward look at leaf eval (2026-07-02 experiment)
    // P159: odklad riskantní akce za přesun bez hodu (macro_mcts.cpp). 17.10.2026 zapnuto pro všechny
    // (uživatel: „já jsem pro zapnutí všeho co pomáhá pro všechny“), riziko se počítá přímo.
    bool riskDeferral = true;
    // Offer a block whose strength Dauntless would equalise (2026-08-14).
    // getBlockDiceCount weighs Horns but never Dauntless, so a ST3 Slayer beside
    // a ST4 Black Orc prices as uphill, the count goes negative and the offer is
    // discarded -- for a block that resolves at equal strength on a 2+. Orcs are
    // the only side we face fielding four ST4 bodies, and they are also the side
    // we score 86 touchdowns against in 750 games versus 451 against Skaven.
    // 2026-08-17: ON in production. The A/B of 14.-15.08. ran 3000 pairs on
    // dwarf-orc and passed: +4.08 pp paired delta, and +3.59 pp (~3.4 sigma)
    // once read against the two matchups where the arm provably never fired --
    // which is the only honest way to read it, because those nulls moved too.
    // The Q1 sweep gives the mechanism rather than just the outcome: across 36
    // geometries the Black Orc is chosen 76.8% -> 83.3% of the time.
    // See evidence/weekend_result_20260817.md.
    bool dauntlessInOffer = true;
    // P10a (2026-08-18): raise the prior floor of a BLOCK/BLITZ whose target is
    // the OPPONENT'S BALL CARRIER, but only when we can actually contest what
    // falls out of him. DEFAULT OFF -- this is a night-A/B arm, not production.
    //
    // Why the prior and not the leaf value: the leaf eval already rewards the
    // knockdown implicitly (the "opponent holds the ball" penalty disappears).
    // What is missing is that BLOCK carries ONE floor for every candidate --
    // 0.12 whether the target is the ball carrier or a lineman in the far
    // corner -- and BLOCK emits ~2.17 candidates per node, so the carrier's
    // block is never expanded ahead of the others. Same starvation mechanism
    // the 07-16 ADVANCE and 07-23 BLITZ floors were written to fix.
    //
    // Why "only when we can contest": measured 2026-08-18 on the 3000-game
    // corpus (evidence/carrier_block_reach_20260818.md). Knocking the carrier
    // down does not win the ball, it makes it LOOSE -- and the opponent has
    // more bodies in reach of that square in 54.1% of the opportunities. So the
    // rule is not "prefer hitting the carrier", it is "hit him when at least as
    // many of our bodies as theirs can reach what drops". That condition fires
    // in ~46% of the 18.2% of turns where the block is available at all.
    bool carrierBlockPrior = false;
};

struct MCTSNode {
    Action action;
    MCTSNode* parent = nullptr;
    std::vector<MCTSNode> children;
    int visits = 0;
    double totalValue = 0.0;
    bool expanded = false;
    float prior = 1.0f;  // Prior probability from policy network (default uniform)
    // Kdo v tomto uzlu volí (8.12.2026, review R10 nález 8): strom přes END_TURN pokračuje tahem soupeře a ten volí
    //   nejhorší pro hledající stranu — totalValue je vždy z pohledu hledající strany (jako MacroMCTSNode::actingTeam).
    TeamSide actingTeam = TeamSide::HOME;

    double ucb(double parentLogN, double C) const;
    double puct(double parentVisits, double C) const;
    MCTSNode* bestChild(double C, bool maximize = true) const;
    MCTSNode* bestChildPUCT(double C, bool maximize = true) const;
    MCTSNode* mostVisitedChild() const;
};

struct ChildVisitInfo {
    Action action;
    int visits;
};

class MCTSSearch {
    const ValueFunction* valueFn_;
    MCTSConfig config_;
    DiceRoller dice_;

    int lastIterations_ = 0;
    double lastBestValue_ = 0.0;
    std::vector<ChildVisitInfo> lastChildVisits_;

public:
    MCTSSearch(const ValueFunction* vf, MCTSConfig config, uint32_t seed = 0);

    Action search(const GameState& state);

    int lastIterations() const { return lastIterations_; }
    double lastBestValue() const { return lastBestValue_; }
    const std::vector<ChildVisitInfo>& lastChildVisits() const { return lastChildVisits_; }
    // jen pro testy (review R10 nález 8): kdo v uzlu volí a jak podle toho vybírá select
    void expandForTest(MCTSNode* node, const GameState& state) { expand(node, state); }
    MCTSNode* selectForTest(MCTSNode* root, TeamSide searchingSide) { return select(root, searchingSide); }

private:
    MCTSNode* select(MCTSNode* root, TeamSide searchingSide);
    void expand(MCTSNode* node, const GameState& state);
    double simulate(const GameState& state, TeamSide perspective);
    void backpropagate(MCTSNode* node, double value);
    double rollout(GameState state, TeamSide perspective, int depth);

    // Replay actions from root to node on a cloned state
    bool replayToNode(GameState& state, MCTSNode* node);
};

} // namespace bb
