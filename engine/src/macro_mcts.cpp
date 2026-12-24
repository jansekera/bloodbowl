#include "bb/macro_mcts.h"
#include "bb/turn_plan_record.h"
#include "bb/turn_planner.h"
#include "bb/cage_advance.h"
#include "bb/one_cage.h"
#include "bb/action_resolver.h"
#include "bb/helpers.h"
#include "bb/pathfinder.h"   // P395a měřidlo
#include <algorithm>
#include <cmath>
#include <limits>
#include <random>

namespace bb {

// ⭐⭐ Q19 (02.09.): skutecne zahrane tahy, mimo hledani. Viz misto uziti nize.
thread_local long g_basRealPicks = 0, g_basRealBas = 0, g_basRealTD = 0;
void takeBlitzAndScoreReal(long* out3) {
    out3[0]=g_basRealPicks; out3[1]=g_basRealBas; out3[2]=g_basRealTD;
    g_basRealPicks=g_basRealBas=g_basRealTD=0;
}

// ⭐⭐⭐ KLEC/K6 (10.09.2026): viz bb/macro_mcts.h -- rozbalilo se zahrane
//   makro do niceho, a co to kolo stalo.
thread_local long g_k6Noop[kMacroNoopSlots] = {0};
void takeMacroNoopStats(long* out) {
    for (int i = 0; i < kMacroNoopSlots; ++i) { out[i] = g_k6Noop[i]; g_k6Noop[i] = 0; }
}

static int distToEndzone(Position pos, TeamSide side) {
    int ezX = (side == TeamSide::HOME) ? 25 : 0;
    return std::abs(pos.x - ezX);
}

// Bounded greedy leaf look-ahead (2026-07-02).
//
// The leaf eval otherwise has ZERO lookahead (pure static heuristic on the
// current snapshot). This ranks a leaf's own available macros by a fixed,
// hand-coded priority (score-family > advance-the-ball > everything else),
// applies ONLY the single top-ranked one to a CLONE via the existing
// greedyExpandMacro() (real atomic-action resolution, real dice), and turns
// the resulting one-ply-deeper state into a small bonus/penalty term. This
// is mechanistically NOT the reverted carrierTDHorizon lever (2026-06-26):
// that transformed an EXISTING value with a floor/max clamp applied AFTER
// the vf blend, which flattened the landscape. This computes a genuinely
// NEW, independent signal from an extra forward-simulated ply and is folded
// into scoringBonus (added post-vf-blend, same bucket as the existing
// offensive pull terms below) -- nothing here clamps or transforms a prior
// value, it only adds evidence the static pacing formula cannot see (e.g.
// whether continuing this drive one more macro actually loses the ball or
// gains no real ground, vs. the static idealDist=turnsLeft*ma formula which
// scores pure book-keeping distance regardless of whether the path is open).
static int greedyMacroRank(MacroType t) {
    switch (t) {
        case MacroType::SCORE:            return 100;
        case MacroType::BLITZ_AND_SCORE:  return 95;
        case MacroType::HAND_OFF_SCORE:   return 90;
        case MacroType::PASS_SCORE:       return 88;
        case MacroType::CHAIN_SCORE:      return 86;
        case MacroType::ADVANCE:          return 50;
        case MacroType::PICKUP:           return 40;
        case MacroType::BLITZ:            return 20;
        case MacroType::BLOCK:            return 15;
        case MacroType::REPOSITION:       return 10;
        case MacroType::FOUL:             return 5;
        case MacroType::END_TURN:         return 0;
        default:                          return 1;
    }
}

// ⭐ P240 (uživatel 3.11.2026: „block s block nebo wrestle je OK na 1 kostku - účel je navíc jako
//   preference koho blokovat přednostně“; účel z 2.11.: „…nebo to má jinou výhodu při sražení - např.
//   nepřítele s guard“). Sražený hráč s Guard přestane dávat asistence i v cizí tackle zóně
//   (Guard, pravidla ř. 8158-8161), proto je to cíl s účelem. Povolení bloku (hitAllowed) ani kostky se
//   NEMĚNÍ — jen blok/blitz na takový cíl dostane v MCTS aspoň prior 0,20, stejně jako nosič (P10a).
//   Prohledávání ho tak rozbalí přednostně; zvolí ho dál podle hodnoty. Nosič zůstává podle P10a.
//   PHP protějšek: LearningAICoach::P240_GUARD_BONUS.
bool p240GuardTarget(const GameState& state, const Macro& m) {
    if (!extraFeatureOn(kP240GuardTarget) || m.targetId <= 0) return false;
    const Player& d = state.getPlayer(m.targetId);
    return d.teamSide != state.activeTeam && d.state == PlayerState::STANDING && d.hasSkill(SkillName::Guard);
}

namespace {

// P10a (2026-08-18): can we contest the ball if the opponent's carrier goes
// down on THIS square? Knocking him down does not win the ball, it makes it
// loose -- so the question is who reaches the square it drops on.
//
// Measured on the 3000-game corpus (evidence/carrier_block_reach_20260818.md):
// when a block on the carrier is available at all (18.2% of turns where the
// opponent holds the ball), we have 3.26 free bodies in reach and they have
// 4.02; they are ahead in 54.1%. Hence a CONDITION, not a preference.
//
// Reach = Chebyshev distance to the ring around the carrier, against movement
// left (ours: what the body actually has left this turn; theirs: full MA, since
// it is their turn next). Ignores dodges out of tackle zones and occupied
// squares, so it is an UPPER bound on both sides -- deliberately symmetric, so
// the comparison stays fair even though each side's number is optimistic.
bool weCanContestTheDrop(const GameState& state, const Player& carrier,
                         TeamSide perspective, int attackerId) {
    auto stepsToRing = [&](const Player& p) {
        int d = std::max(std::abs(p.position.x - carrier.position.x),
                         std::abs(p.position.y - carrier.position.y));
        return std::max(0, d - 1);
    };
    int ours = 0, theirs = 0;
    state.forEachOnPitch(perspective, [&](const Player& p) {
        if (p.state != PlayerState::STANDING || p.id == attackerId) return;
        if (stepsToRing(p) <= static_cast<int>(p.movementRemaining)) ours++;
    });
    state.forEachOnPitch(opponent(perspective), [&](const Player& p) {
        if (p.state != PlayerState::STANDING || p.id == carrier.id) return;
        if (stepsToRing(p) <= static_cast<int>(p.stats.movement)) theirs++;
    });
    return ours >= theirs;
}

// Times the P10a floor actually applied, per SEARCH EVALUATION, since the last
// call. Same contract and the same warning as takeDauntlessOfferEvalsInSearch()
// in macro_actions.h: this counts evaluations inside the search, NOT things that
// happened on the pitch. It answers one question -- DID THE ARM RUN AT ALL --
// which is what the per-pair null control needs.
thread_local long g_carrierBlockPriorEvals = 0;


} // namespace

long takeCarrierBlockPriorEvalsInSearch() {
    long v = g_carrierBlockPriorEvals;
    g_carrierBlockPriorEvals = 0;
    return v;
}


// --- MacroMCTSNode ---

MacroMCTSNode* MacroMCTSNode::bestChildPUCT(double C, bool maximize) const {
    if (children.empty()) return nullptr;
    double parentVisits = static_cast<double>(visits);
    // totalValue/Q is always stored in the search's fixed searchingSide
    // perspective. When this node's children represent the OPPONENT's
    // decision (maximize == false), the opponent picks what's worst for
    // searchingSide, i.e. we rank children by -Q instead of Q (the
    // exploration bonus U stays sign-agnostic — it's about visit counts,
    // not value).
    double sign = maximize ? 1.0 : -1.0;

    // FPU: average Q of visited children
    double visitedSum = 0.0;
    int visitedCount = 0;
    for (auto& child : children) {
        if (child.visits > 0) {
            visitedSum += sign * (child.totalValue / child.visits);
            visitedCount++;
        }
    }
    double fpu = (visitedCount > 0) ? visitedSum / visitedCount : 0.0;

    MacroMCTSNode* best = nullptr;
    double bestScore = -std::numeric_limits<double>::max();
    for (auto& child : const_cast<std::vector<MacroMCTSNode>&>(children)) {
        double q = (child.visits == 0) ? fpu : sign * (child.totalValue / child.visits);
        double u = C * child.prior * std::sqrt(parentVisits) / (1.0 + child.visits);
        double score = q + u;
        if (score > bestScore) {
            bestScore = score;
            best = &child;
        }
    }
    return best;
}

MacroMCTSNode* MacroMCTSNode::mostVisitedChild() const {
    if (children.empty()) return nullptr;
    MacroMCTSNode* best = nullptr;
    int bestVisits = -1;
    for (auto& child : const_cast<std::vector<MacroMCTSNode>&>(children)) {
        if (child.visits > bestVisits) {
            bestVisits = child.visits;
            best = &child;
        }
    }
    return best;
}

// --- MacroMCTSSearch ---

MacroMCTSSearch::MacroMCTSSearch(const ValueFunction* vf, MCTSConfig config, uint32_t seed)
    : valueFn_(vf), config_(config), dice_(seed) {}

Macro MacroMCTSSearch::search(const GameState& state) {
    std::vector<Macro> macros;
    getAvailableMacros(state, macros, config_.dauntlessInOffer);

    if (macros.empty()) {
        return {MacroType::END_TURN, -1, -1, {-1, -1}};
    }
    if (macros.size() == 1) {
        lastIterations_ = 0;
        lastBestValue_ = 0.0;
        lastChildVisits_.clear();
        return macros[0];
    }

    // Create root
    MacroMCTSNode root;
    root.visits = 1;  // Virtual visit for PUCT
    root.expanded = false;

    // Expand root
    expand(&root, state);
    {
        auto& ch = root.children;
        if (rootVeto_) {
            ch.erase(std::remove_if(ch.begin(), ch.end(), [&](const MacroMCTSNode& c) {
                         return c.macro.type != MacroType::END_TURN && rootVeto_(c.macro);
                     }), ch.end());
        }
        // N23 nad tím, co kořen po vetu smí hrát: ADVANCE nosiče přes 2+ úhyby ne, dokud jde rána na markujícího.
        std::vector<Macro> playable;
        playable.reserve(ch.size());
        for (const auto& c : ch) playable.push_back(c.macro);
        if (n23DropsCarrierAdvance(state, playable)) {
            const int carrierId = state.ball.carrierId;
            ch.erase(std::remove_if(ch.begin(), ch.end(), [&](const MacroMCTSNode& c) {
                         return c.macro.type == MacroType::ADVANCE && c.macro.playerId == carrierId;
                     }), ch.end());
        }
        float sum = 0.0f;
        for (const auto& c : ch) sum += c.prior;
        if (sum > 0.0f) for (auto& c : ch) c.prior /= sum;
        if (ch.empty()) {
            lastIterations_ = 0;
            lastBestValue_ = 0.0;
            lastChildVisits_.clear();
            return {MacroType::END_TURN, -1, -1, {-1, -1}};
        }
    }

    // Dirichlet noise on root priors (AlphaZero-style exploration)
    if (config_.dirichletAlpha > 0.0f && !root.children.empty()) {
        int n = static_cast<int>(root.children.size());
        // Base-6 encode 6 D6 rolls for 6^6 = 46,656 distinct seeds, instead
        // of combining just 2 rolls (36 seeds) -- widens exploration-noise
        // RNG stream diversity. Training-only (dirichletAlpha is 0 in eval
        // config), not a correctness fix.
        uint32_t seed = 0;
        for (int i = 0; i < 6; ++i) {
            seed = seed * 6 + static_cast<uint32_t>(dice_.rollD6() - 1);
        }
        std::mt19937 rng(seed);
        std::gamma_distribution<float> gamma(config_.dirichletAlpha, 1.0f);
        std::vector<float> noise(n);
        float noiseSum = 0.0f;
        for (int i = 0; i < n; ++i) {
            noise[i] = gamma(rng);
            noiseSum += noise[i];
        }
        if (noiseSum > 0.0f) {
            float w = config_.dirichletWeight;
            for (int i = 0; i < n; ++i) {
                noise[i] /= noiseSum;
                root.children[i].prior = (1.0f - w) * root.children[i].prior + w * noise[i];
            }
        }
    }

    TeamSide searchingSide = state.activeTeam;

    int iterations = 0;
    while (iterations < config_.maxIterations) {
        // 1. Select
        MacroMCTSNode* node = select(&root, searchingSide);

        // 2. Replay state to this node (open-loop: fresh dice each replay)
        GameState sim = state.clone();
        ReplayOutcome replay = replayToNode(sim, node);
        if (!replay.complete) {
            // A turnover or terminal phase cut the replay short. This is a
            // real outcome of the macro that was attempted, not a replay to
            // discard — backpropagate it against the state it actually
            // produced instead of silently dropping the whole iteration
            // (which previously starved risky-but-scoring branches of any
            // penalty signal, since only "lucky" replays ever contributed).
            double value = simulate(sim, searchingSide);
            backpropagate(replay.reached, value);
            iterations++;
            continue;
        }

        // 3. Expand if unexpanded
        if (!node->expanded && node->visits > 0) {
            expand(node, sim);
            if (!node->children.empty()) {
                // Descend into the highest-prior child, not always children[0]
                // (getAvailableMacros always emits END_TURN first, so index 0
                // would otherwise make every node's first-ever realized value
                // the passive END_TURN continuation regardless of its actual
                // prior -- systematically biasing the tree toward passivity).
                MacroMCTSNode* bestChild = &node->children[0];
                for (auto& child : node->children) {
                    if (child.prior > bestChild->prior) bestChild = &child;
                }
                node = bestChild;
                // Execute this child's macro to get leaf state
                greedyExpandMacro(sim, node->macro, dice_);
            }
        }

        // 4. Evaluate leaf, averaging nRollouts open-loop samples to cut
        //    Q-variance (~sqrt(K)). The first rollout reuses the already-replayed
        //    `sim`; extra rollouts re-replay with fresh dice from this node.
        double value = simulate(sim, searchingSide);
        int nRollouts = std::max(1, config_.nRollouts);
        for (int r = 1; r < nRollouts; ++r) {
            GameState extra = state.clone();
            if (!replayToNode(extra, node).complete) continue;
            value += simulate(extra, searchingSide);
        }
        value /= static_cast<double>(nRollouts);

        // 5. Backpropagate
        backpropagate(node, value);

        iterations++;
    }

    lastIterations_ = iterations;

    // Save child visit info
    lastChildVisits_.clear();
    for (auto& child : root.children) {
        if (child.visits > 0) {
            lastChildVisits_.push_back({child.macro, child.visits, child.prior,
                                        child.totalValue / child.visits});
        }
    }

    MacroMCTSNode* best = root.mostVisitedChild();
    if (best) {
        lastBestValue_ = best->visits > 0
            ? best->totalValue / best->visits : 0.0;
        Macro pick = best->macro;
        if (config_.riskDeferral) {
            pick = applyRiskDeferral(root, state, pick, searchingSide);
        }
        return pick;
    }

    return macros[0];
}

static bool sameMacro(const Macro& a, const Macro& b) {
    return a.type == b.type && a.playerId == b.playerId && a.targetId == b.targetId &&
           a.targetPos == b.targetPos && a.thirdId == b.thirdId && a.viaPos == b.viaPos &&
           a.declareBlitz == b.declareBlitz;
}

// Q-guarded risk-sequencing defer (queue item 10, gated by
// config_.riskDeferral, off by default). The search's own visit-based pick
// has no notion of intra-turn ordering: it may put a dice-risky macro
// (BLITZ/DODGE/PICKUP/GFI, pTO>=RISKY_PTO) first even when other players on
// the team have risk-free macros available, forfeiting every later
// activation on a turnover that a different ORDER would have avoided
// (corpus scan: 65.3% of risky team-turns hit this pattern, 97% of
// forfeited activations attributable to sequencing alone --
// project_bloodbowl_item10_risk_sequencing_result_20260724).
//
// A naive "always defer risky" rule overcorrects: in states where the risky
// macro has a large genuine Q edge over every safe alternative (e.g. a
// path-clearing BLITZ), blind deferral destroys real value for no benefit
// (measured up to -28.9 SE in one tested state). This Q-guarded version
// only defers to a safe (dice-free, non-no-op) alternative whose own probed
// one-ply Q is within Q_MARGIN of the risky pick's Q -- the risky macro
// keeps going first whenever it has a real value edge, and only steps aside
// when a comparably-good safe option exists to bank first (the deferred
// risky macro gets reconsidered on a later search() call this same turn,
// once the safe options run out -- risk-LAST, never risk-never).
//
// Validated in diag_risk_sequencing_harness.cpp (worktree
// .claude/worktrees/agent-afb72a985ab5cf7f3/scratchpad/risk_sequencing_20260724/),
// Stage 5: whole-turn A/C paired-seed testing (200 seeds x 5 real mined
// turnover states) found turnover-rate cuts with value deltas of +0.6 to
// +6.2 SE in 4/5 states and an exact reproduction of production (0 SE) in
// the one state where the risky macro had a genuine large Q edge (S7) --
// resolving the naive-defer failure mode. One state (S2) showed a
// borderline -2.0 SE anomaly at N=200; a 2026-07-28 sanity re-check (traced
// execution, S2 specifically) found no evidence of a real causal mechanism
// (probed pTO of the eventually-executed risky macro does not increase
// across the deferred safe activations) and the effect did not reproduce at
// smaller N -- consistent with N=200 sampling noise on a borderline effect,
// not a real Q-guard failure mode.
// ⭐ P159 (17.10.2026, uživatel: „vše musí jít vyhodnotit hned - pravděpodobnost risku“): riziko
//   se POČÍTÁ (`macroDirectRisk`, macro_actions.cpp), nehraje se už 48 zkušebních her na každou
//   možnost — ty skavenům zdvojnásobily čas tahu. Stupně podle CELKOVÉ pravděpodobnosti selhání
//   akce (uživatel: „pokud potřebuju dodge i GFI počítám celou náročnost“):
//     ≤ 1/6 (hod 2+) kdykoli · ≤ 1/3 (hod 3+) na konci tahu · víc (4+ a hůř) jen když není jiná
//     možnost (to z většiny hlídá už strop úhybu P149).
//   Odklad: zvolí-li hledání akci stupně 3+ a horšího a JINÝ hráč má přesun BEZ hodu, který hledání
//   nehodnotí o víc než RISK_DEFER_Q_MARGIN hůř, hraje se napřed přesun. Hodnoty jsou z hledání.
constexpr double RISK_DEFER_Q_MARGIN = 0.04;   // moje číslo; uživatel 17.10.: „jestli už jsi to spočítal, tak OK“


// P159: odklad smí riskantní akci jen odsunout, ne zrušit (nález S2 z 28.07., oprava 16.10.).
// Alternativa je přesun bez hodu, takže se zahraje JEDNOU (kostky nerozhodují) a pak se jen čte:
// zůstala riskantní akce v nabídce a nezhoršil se její stupeň rizika?
// P244b, jen diagnostika (čte a nuluje): [0] zvolený blitz stupně 1, [1] z toho platí výjimka,
// [2] z toho by ho odklad jinak odsunul (výjimka ZMĚNILA volbu).
static long g_p244[3] = {0, 0, 0};
void takeP244BlitzFirst(long* out3) { for (int i = 0; i < 3; ++i) { out3[i] = g_p244[i]; g_p244[i] = 0; } }

bool deferralKeepsPick(const GameState& state, const Macro& alt, const Macro& pick,
                       DiceRoller& dice, bool dauntlessInOffer) {
    const double before = macroDirectRisk(state, pick);
    if (before < 0.0) return false;
    GameState sim = state.clone();
    auto res = greedyExpandMacro(sim, alt, dice);
    if (res.turnover || sim.activeTeam != state.activeTeam) return false;
    std::vector<Macro> offer;
    getAvailableMacros(sim, offer, dauntlessInOffer);
    if (std::none_of(offer.begin(), offer.end(), [&](const Macro& m) { return sameMacro(m, pick); }))
        return false;
    const double after = macroDirectRisk(sim, pick);
    return after >= 0.0 && riskTier(after) <= riskTier(before);
}

Macro MacroMCTSSearch::applyRiskDeferral(const MacroMCTSNode& root, const GameState& state,
                                         const Macro& pick, TeamSide /*perspective*/) {
    const double pickRisk = macroDirectRisk(state, pick);
    // P249e (uživatel 5.11.2026: „po blitzu na nosiče musí zůstat jeden, co zvedne míč, a další, co mu udělají zeď nebo
    //   klec“; upřesněno: „vstát a jít blíže k akci před tím blitz a pak si nechat na to ostatní hráče“): blitz na
    //   soupeřova nosiče jde PO PŘÍPRAVĚ — odkládá se za bezpečné přesuny ostatních (vstát, blíž, asistence) vždy (i stupeň
    //   0) — a PŘED ZÁLOHOU: za přesuny zálohy se neodkládá, ta zůstane nehraná na dobu po blitzu.
    const bool carrierLast = extraFeatureOn(kP249eCarrierBlitzLast) && pick.type == MacroType::BLITZ &&
                             state.ball.isHeld && state.ball.carrierId == pick.targetId && pick.targetId > 0 &&
                             state.getPlayer(pick.targetId).teamSide != state.activeTeam;
    std::vector<int> reserve;
    if (carrierLast) carrierBlitzReserve(state, reserve);
    if (pickRisk < 0.0 || (riskTier(pickRisk) == 0 && !carrierLast)) return pick;   // 2+ a lehčí: kdykoli
    // P244b: blitz, který při bezpečném míči otevře cestu ostatním, jde první (výjimka z odkladu)
    const bool blitzFirst = extraFeatureOn(kP244BlitzFirst) && blitzOpensPathWithBallSafe(state, pick);
    if (pick.type == MacroType::BLITZ && riskTier(pickRisk) == 1) { ++g_p244[0]; if (blitzFirst) ++g_p244[1]; }

    auto qOf = [](const MacroMCTSNode& c) { return c.totalValue / c.visits; };
    const MacroMCTSNode* pickNode = nullptr;
    for (const auto& c : root.children)
        if (c.visits > 0 && sameMacro(c.macro, pick)) pickNode = &c;
    if (!pickNode) return pick;
    const double pickQ = qOf(*pickNode);

    std::vector<const MacroMCTSNode*> alts;
    for (const auto& c : root.children) {
        const Macro& m = c.macro;
        if (c.visits == 0 || m.type != MacroType::REPOSITION || m.playerId <= 0) continue;
        if (m.playerId == pick.playerId) continue;                          // jiný hráč
        if (std::find(reserve.begin(), reserve.end(), m.playerId) != reserve.end()) continue;   // P249e: záloha čeká
        if (m.targetPos == state.getPlayer(m.playerId).position) continue;   // ne „nic nedělat“
        if (qOf(c) < pickQ - RISK_DEFER_Q_MARGIN) continue;
        if (macroDirectRisk(state, m) != 0.0) continue;                      // bez hodu
        alts.push_back(&c);
    }
    std::stable_sort(alts.begin(), alts.end(),
                     [&](const MacroMCTSNode* x, const MacroMCTSNode* y) { return qOf(*x) > qOf(*y); });
    for (const MacroMCTSNode* c : alts)
        if (deferralKeepsPick(state, c->macro, pick, dice_, config_.dauntlessInOffer)) {
            if (blitzFirst) { ++g_p244[2]; return pick; }   // bez výjimky by se odložil
            if (carrierLast) noteP249Extra(3);
            return c->macro;
        }
    return pick;
}

MacroMCTSNode* MacroMCTSSearch::select(MacroMCTSNode* root, TeamSide searchingSide) {
    MacroMCTSNode* node = root;
    while (node->expanded && !node->children.empty()) {
        bool maximize = (node->actingTeam == searchingSide);
        MacroMCTSNode* child = node->bestChildPUCT(config_.explorationC, maximize);
        if (!child) break;
        node = child;
    }
    return node;
}

void MacroMCTSSearch::expand(MacroMCTSNode* node, const GameState& state) {
    // Children about to be generated represent whichever team is active in
    // `state` — needed by select()/bestChildPUCT to tell a cooperative
    // (searchingSide's own) decision node from an adversarial (opponent's)
    // one.
    node->actingTeam = state.activeTeam;

    if (state.phase == GamePhase::GAME_OVER ||
        state.phase == GamePhase::TOUCHDOWN ||
        state.phase == GamePhase::HALF_TIME) {
        node->expanded = true;
        return;
    }

    std::vector<Macro> macros;
    getAvailableMacros(state, macros, config_.dauntlessInOffer);

    int n = static_cast<int>(macros.size());

    // Compute priors: blend policy network with heuristic priors
    std::vector<float> priors(n, 1.0f / static_cast<float>(std::max(n, 1)));

    // A) Compute policy network priors (if available)
    std::vector<float> policyPriors;
    if (config_.policy && n > 0 && config_.policyBlend > 0.0f) {
        policyPriors.resize(n);
        float stateFeats[NUM_FEATURES];
        extractFeatures(state, state.activeTeam, stateFeats);

        std::vector<float> macroFeats(n * NUM_ACTION_FEATURES);
        for (int i = 0; i < n; ++i) {
            extractMacroFeatures(state, macros[i], &macroFeats[i * NUM_ACTION_FEATURES]);
        }

        float maxLogit = -1e30f;
        for (int i = 0; i < n; ++i) {
            policyPriors[i] = config_.policy->evaluateAction(
                stateFeats, &macroFeats[i * NUM_ACTION_FEATURES]);
            if (policyPriors[i] > maxLogit) maxLogit = policyPriors[i];
        }
        float sumExp = 0.0f;
        for (int i = 0; i < n; ++i) {
            policyPriors[i] = std::exp(policyPriors[i] - maxLogit); // temp=1.0
            sumExp += policyPriors[i];
        }
        if (sumExp > 0.0f) {
            for (int i = 0; i < n; ++i) policyPriors[i] /= sumExp;
        }
    }

    if (config_.policy && n > 0) {
        // B) Compute heuristic priors (when policy is set, blend with heuristics)
        const auto& myTeam = state.getTeamState(state.activeTeam);
        const auto& oppTeam = state.getTeamState(opponent(state.activeTeam));
        int turnsRemaining = std::max(0, 9 - myTeam.turnNumber);
        int scoreDiff = myTeam.score - oppTeam.score;
        bool trailing2plus = (scoreDiff <= -2);
        bool leading = (scoreDiff >= 1);
        bool isFirstTurn = (myTeam.turnNumber == 1);
        bool needsRenorm = false;

        // Detect defensive situation (opponent has ball)
        bool activeHasBall = (state.ball.isHeld && state.ball.carrierId > 0 &&
                              state.getPlayer(state.ball.carrierId).teamSide == state.activeTeam);
        bool onDef = !activeHasBall && state.ball.isHeld;

        // Item 7 (top-2 PICKUP pickers): generation emits PICKUP candidates
        // best-first (ordering contract documented at the generation site,
        // macro_actions.cpp). Track how many we've floored so the secondary
        // gets half the floor -- see the PICKUP case below.
        int pickupSeen = 0;

        // P10a (2026-08-18): the condition does not depend on WHICH candidate we
        // are looking at, only on the board, so it is computed once per node.
        // attackerId = -1 here: excluding the eventual attacker would make the
        // answer depend on the candidate again, and the difference is one body.
        const int oppCarrierId =
            (config_.carrierBlockPrior && onDef && state.ball.carrierId > 0)
                ? state.ball.carrierId : -1;
        const bool contestable =
            (oppCarrierId > 0) &&
            weCanContestTheDrop(state, state.getPlayer(oppCarrierId),
                                state.activeTeam, -1);

        for (int i = 0; i < n; ++i) {
            float minPrior = 0.0f;
            float maxPrior = 1.0f;
            switch (macros[i].type) {
                case MacroType::SCORE:
                case MacroType::BLITZ_AND_SCORE:
                case MacroType::HAND_OFF_SCORE:
                case MacroType::PASS_SCORE:
                case MacroType::CHAIN_SCORE: {
                    if (turnsRemaining <= 1) {
                        // One-turn TD: last turn, force scoring attempt
                        if (macros[i].playerId > 0) {
                            const Player& p = state.getPlayer(macros[i].playerId);
                            int dist = distToEndzone(p.position, state.activeTeam);
                            bool safeWalkIn = (dist <= static_cast<int>(p.movementRemaining));
                            minPrior = safeWalkIn ? 0.90f : 0.70f;
                        } else {
                            minPrior = 0.70f;
                        }
                    } else if (trailing2plus) {
                        minPrior = 0.50f;
                    } else if (isFirstTurn && !trailing2plus) {
                        maxPrior = 0.05f;
                    } else if (leading && turnsRemaining > 2) {
                        maxPrior = 0.02f;
                    } else if (turnsRemaining <= 2) {
                        minPrior = 0.35f;
                    } else if (turnsRemaining <= 4) {
                        minPrior = 0.20f;
                    } else {
                        minPrior = 0.08f;
                    }
                    break;
                }
                case MacroType::ADVANCE:
                    // 2026-07-16: was floorless unless trailing by 2+, while
                    // BLOCK/CAGE get an unconditional 0.12 floor. Diagnosed
                    // (evidence/fable_advance_vs_block_diagnostic_20260716.md,
                    // 400-seed reconstruction of a real stalled-carrier state)
                    // as a structural cause of a ball carrier never advancing
                    // even in a counterfactual where ADVANCE is the objectively
                    // best (risk-free) macro on the board: with no floor its
                    // prior trails BLOCK/CAGE whenever those are also
                    // candidates, so it never accumulates enough MCTS visits to
                    // be chosen on Q alone (full search picked it 0.8% of the
                    // time there despite having the highest one-ply Q of ~20
                    // candidates). Same mechanism as CAGE's 2026-07-03 fix,
                    // extended here to ADVANCE -- raised to floor parity (0.12)
                    // unconditionally; trailing 2+ keeps its higher, more
                    // urgent 0.15 floor.
                    minPrior = trailing2plus ? 0.15f : 0.12f;
                    break;
                case MacroType::BLITZ:
                    // 2026-07-23 (item 6): offense side had NO floor at all,
                    // same starvation mechanism as the 2026-07-16 ADVANCE fix
                    // -- BLITZ could rank top-2 one-ply Q and still get
                    // starved of MCTS visits. Diagnosed and floor value
                    // chosen empirically (scratchpad/blitz_floor_20260723/,
                    // 400-seed harness across 8 real offensive states):
                    // mirroring defense's 0.20 unconditionally OVERSHOOTS,
                    // flipping BLITZ from under- to over-selected (78-99%
                    // chosen at Q-rank 8-18 in low-quality states). 0.12 --
                    // parity with BLOCK/CAGE/ADVANCE's existing floors --
                    // closes the starvation gap (floor-gap symptom 3-4/8
                    // states down to 1/8) while preserving Q-rank ordering.
                    // Defense keeps its stronger, previously-validated 0.20.
                    minPrior = onDef ? 0.20f : 0.12f;
                    // P10a: a blitz that ends on the carrier is the only way to
                    // reach him when nobody is adjacent yet -- 39% of the cases
                    // where he is markable at all. Same floor, same condition.
                    if (contestable && macros[i].targetId == oppCarrierId) {
                        minPrior = 0.20f;
                        ++g_carrierBlockPriorEvals;
                    }
                    if (p240GuardTarget(state, macros[i])) minPrior = std::max(minPrior, 0.20f);   // P240
                    break;
                case MacroType::BLOCK:
                    minPrior = 0.12f;
                    // P10a: the carrier's block is worth expanding ahead of the
                    // other ~2.17 block candidates -- but only when the drop is
                    // contestable. 0.20 is parity with defensive BLITZ and with
                    // PICKUP, both empirically validated; the comments on those
                    // floors warn that overshooting flips a macro from under-
                    // to over-selected, so this does not go higher.
                    if (contestable && macros[i].targetId == oppCarrierId) {
                        minPrior = 0.20f;
                        ++g_carrierBlockPriorEvals;
                    }
                    if (p240GuardTarget(state, macros[i])) minPrior = std::max(minPrior, 0.20f);   // P240
                    break;
                case MacroType::PICKUP:
                    minPrior = 0.20f;
                    if (scoreDiff < 0) minPrior = 0.30f;
                    if (turnsRemaining <= 3) minPrior = 0.35f;
                    // Secondary picker gets HALF the floor: the PICKUP
                    // family's floored mass then grows 1.5x, not 2x
                    // (master-list interaction risk #1 -- naive doubling
                    // would give the family +78% post-renorm mass and
                    // dilute every non-floored candidate by ~15%; the
                    // split keeps it at ~+43% / ~-9%, numbers in
                    // proposals_item7_pickup_top2_20260714.md section 3).
                    if (pickupSeen > 0) minPrior *= 0.5f;
                    ++pickupSeen;
                    break;
                case MacroType::REPOSITION:
                    // 2026-07-14/20 (master-list item 10): priors start
                    // uniform at 1/n, so the old 0.05 floor only ever bound
                    // at n>=21 candidates -- a near no-op on real defensive
                    // nodes. 0.08 binds at n>=13 (large defensive nodes,
                    // where the fixed-Y screen/safety spots plus the
                    // intercept-lane targets live) and stays a deliberate
                    // no-op at n<=12 (proposals_item10_prior_floor_validation_20260714.md).
                    if (onDef) minPrior = 0.08f;
                    break;
                case MacroType::FOUL:
                    // 2026-07-14/20 (item 10): FOUL used to fall through to
                    // default: -- uncapped, inheriting the full uniform 1/n
                    // (up to ~0.17 at sparse n=6 nodes), i.e. more prior
                    // than BLOCK's 0.12 floor guarantees, for a niche
                    // action that cannot touch the ball. Defensive cap
                    // mirrors the REPOSITION floor boundary: binds only at
                    // n<=12. Deliberately onDef-gated: loose-ball FOUL
                    // overuse is item 7 (PICKUP candidates) territory, not
                    // rebalanced here.
                    if (onDef) maxPrior = 0.08f;
                    break;
                case MacroType::END_TURN:
                    if (priors[i] > 0.10f && n > 2) {
                        priors[i] = 0.10f;
                        needsRenorm = true;
                    }
                    break;
                default:
                    break;
            }
            if (minPrior > 0.0f && priors[i] < minPrior) {
                priors[i] = minPrior;
                needsRenorm = true;
            }
            if (maxPrior < 1.0f && priors[i] > maxPrior) {
                priors[i] = maxPrior;
                needsRenorm = true;
            }
        }
        if (needsRenorm) {
            float sum = 0.0f;
            for (int i = 0; i < n; ++i) sum += priors[i];
            if (sum > 0.0f) {
                for (int i = 0; i < n; ++i) priors[i] /= sum;
            }
        }

        // C) Blend heuristic priors with policy priors
        //    prior = (1 - blend) * heuristic + blend * policy
        if (!policyPriors.empty() && config_.policyBlend > 0.0f) {
            float blend = config_.policyBlend;
            for (int i = 0; i < n; ++i) {
                priors[i] = (1.0f - blend) * priors[i] + blend * policyPriors[i];
            }
            // Renormalize after blending
            float sum = 0.0f;
            for (int i = 0; i < n; ++i) sum += priors[i];
            if (sum > 0.0f) {
                for (int i = 0; i < n; ++i) priors[i] /= sum;
            }
        }
    }

    node->children.reserve(n);
    for (int i = 0; i < n; ++i) {
        MacroMCTSNode child;
        child.macro = macros[i];
        child.parent = node;
        child.prior = priors[i];
        node->children.push_back(std::move(child));
    }
    node->expanded = true;
}

std::vector<std::pair<Macro, float>> MacroMCTSSearch::expandRootPriorsForTest(
        const GameState& state) {
    MacroMCTSNode root;
    expand(&root, state);
    std::vector<std::pair<Macro, float>> out;
    out.reserve(root.children.size());
    for (auto& c : root.children) out.emplace_back(c.macro, c.prior);
    return out;
}

double MacroMCTSSearch::greedyLookaheadBonus(const GameState& leafState, TeamSide perspective) {
    // Only meaningful while it is still OUR turn: getAvailableMacros() and
    // greedyExpandMacro() both operate on state.activeTeam, so if the turn
    // has already passed to the opponent this would silently simulate THEIR
    // next macro instead of ours. Bail out rather than mislabel that signal.
    if (leafState.phase != GamePhase::PLAY) return 0.0;
    if (leafState.activeTeam != perspective) return 0.0;
    if (!leafState.ball.isHeld || leafState.ball.carrierId <= 0) return 0.0;

    const Player& carrier = leafState.getPlayer(leafState.ball.carrierId);
    if (carrier.teamSide != perspective) return 0.0;

    int distBefore = distToEndzone(carrier.position, perspective);
    if (distBefore <= 0) return 0.0;  // already in the endzone somehow

    std::vector<Macro> macros;
    getAvailableMacros(leafState, macros, config_.dauntlessInOffer);
    if (macros.empty()) return 0.0;

    int bestIdx = -1, bestRank = -1;
    for (size_t i = 0; i < macros.size(); ++i) {
        int r = greedyMacroRank(macros[i].type);
        if (r > bestRank) {
            bestRank = r;
            bestIdx = static_cast<int>(i);
        }
    }
    if (bestIdx < 0 || macros[static_cast<size_t>(bestIdx)].type == MacroType::END_TURN) {
        return 0.0;  // nothing constructive left to try from here
    }

    // Apply exactly ONE more macro on a clone -- bounded cost, never mutates
    // the real leaf/search state. Real dice (via dice_) resolve the atomic
    // actions, same as every other macro application in this search.
    GameState projected = leafState.clone();
    auto result = greedyExpandMacro(projected, macros[static_cast<size_t>(bestIdx)], dice_);

    if (result.turnover) {
        // The greedy continuation actually loses the ball one ply out --
        // real information the static idealDist=turnsLeft*ma pacing formula
        // has no way to see. Small, bounded penalty.
        return -0.10;
    }
    if (projected.phase == GamePhase::TOUCHDOWN) {
        return 0.30;  // the forced greedy continuation actually scores
    }

    if (!projected.ball.isHeld || projected.ball.carrierId <= 0) return 0.0;
    const Player& carrierAfter = projected.getPlayer(projected.ball.carrierId);
    if (carrierAfter.teamSide != perspective) return 0.0;

    int distAfter = distToEndzone(carrierAfter.position, perspective);
    double progress = (distBefore - distAfter) / 25.0;  // normalized pitch-length progress
    return std::clamp(progress, -0.10, 0.20) * 0.5;      // bounded, modest weight
}

// ⭐⭐⭐ P149 bod 2 (06.10.2026, uživatel: „2 hned po bodu 1“): CENA TURNOVERU V HLEDÁNÍ.
//   Listový odhad neviděl, že po turnoveru (i po END_TURN) přijde tým o aktivace všech, kdo
//   ještě nehráli: „skončit tah“ vycházelo HŮŘ než riskantní blitz (elfové -0,497 proti
//   -0,379), takže neúspěch nic nestál a riskantní makro bylo prvním rozhodnutím tahu
//   v 87 ze 174 případů (evidence/zkouska_ai_plan_20261006.md, „Příčiny“ A).
//   ⇒ Stav, kde je hledající strana ještě na tahu, dostane za každého hráče, který ještě může
//   začít aktivaci, hodnotu jedné aktivace. Turnover i END_TURN o ni přijdou samy tím, že tah
//   skončí. Riskantní akce tak musí vynést o p × (zbývající aktivace) × hodnota víc než
//   bezpečná — a tím se sama odsouvá na konec tahu, kde už není co ztratit.
//   Hodnota NENÍ ladicí konstanta: průměrný zisk listového odhadu na jedno ÚSPĚŠNÉ makro
//   mimo zvednutí míče, změřeno 06.10. ve vlastních hrách AI (3 dvojice ras, n = 1 632):
//   +0,024 (REPOSITION +0,014, BLOCK +0,023, BLITZ +0,065; zvednutí +0,271 se nepočítá —
//   není to „další běžná aktivace“). Při změně listového odhadu přeměřit (kniha P149).
//   Jen pro tah hledající strany: v tahu soupeře se nepřičítá nic (jako dosud).
constexpr double kActivationValueMeasured = 0.024;
thread_local double g_activationValue = kActivationValueMeasured;
void setActivationValue(double v) { g_activationValue = v; }

// ⭐ P171 (a) (07.10.2026): KLEC V OHODNOCENÍ POZICE. Hledání klec dosud v listovém odhadu nemělo
//   (jen „doprovod jde dopředu“), takže ji rozebíralo pokaždé jinou cestou a každá se zavírala
//   zvlášť zákazem. Člen = −(pravděpodobnost, že soupeř v příštím tahu míč vezme) × (hodnota
//   držení míče v tomtéž odhadu). Pravděpodobnosti jsou ZMĚŘENÉ (trpaslíci TV1500, 80 útočných
//   poločasů, 514 tahů končících s míčem, `evidence/klec_20261007/rohy.py`): nosič vedle
//   stojícího soupeře 42 %; jinak podle stojících rohů: 0–1 → 44 %, 2 → 20 %, 3 → 10 %,
//   4 → 4 % (dva a víc rohů v kontaktu se soupeřem → 9 %). Bez soupeře v dosahu nosiče 0.
//   Váha 0 = vypnuto (výchozí, dokud to uživatel neuvidí změřené); 1 = plná změřená cena.
thread_local double g_cageLeafWeight = 0.0;
void setCageLeafWeight(double w) { g_cageLeafWeight = w; }
double cageLeafWeight() { return g_cageLeafWeight; }

double activationValue() { return g_activationValue; }

double MacroMCTSSearch::simulate(const GameState& state, TeamSide perspective) {
    // Heuristic baseline — always computed (provides signal even with zero VF)
    const TeamState& my = state.getTeamState(perspective);
    const TeamState& opp = state.getTeamState(opponent(perspective));
    double heuristic = 0.0;
    // fix #1 (2026-06-24): offensive forward/scoring pull is accumulated
    // separately and added AFTER the vf blend, so a calibrated value head —
    // which is flat/negative on the rare scoring-frontier states — cannot
    // dilute the only signal telling MCTS to carry the ball into the endzone
    // (root cause of the 0-0 draw collapse).
    double scoringBonus = 0.0;

    // Score advantage (dominant signal)
    heuristic += (my.score - opp.score) * 0.5;

    int turnsLeft = std::max(0, 9 - my.turnNumber);

    // Ball possession + endzone proximity + scoring urgency
    if (state.ball.isHeld && state.ball.carrierId > 0) {
        const Player& carrier = state.getPlayer(state.ball.carrierId);
        int ezX = (carrier.teamSide == TeamSide::HOME) ? 25 : 0;
        int dist = std::abs(carrier.position.x - ezX);
        int ma = carrier.stats.movement;
        double proximity = 1.0 - dist / 25.0; // 0..1, 1=at endzone

        if (carrier.teamSide == perspective) {
            heuristic += 0.1;  // have ball (possession value — may be blended)
            // fix #1: all offensive endzone/scoring pull below -> scoringBonus
            scoringBonus += 0.25 * proximity;  // closer to endzone = better

            // search-side #2 (2026-06-25): advance the whole CAGE, not just the carrier.
            // search-side #1 (stronger lone-carrier pull) was a no-op in smoke: the
            // search correctly refuses to push an UNESCORTED carrier forward (exposure ->
            // turnover risk pulls it back). The missing signal is the protective cage
            // moving up. Reward EARLY-TURN forward progress of standing teammates near
            // the carrier so "cage advanced, carrier screened" outranks "cage sat back";
            // the carrier then follows safely. Inside scoringBonus (post-vfBlend) -> no dilution.
            if (turnsLeft >= 3) {  // early/mid turns — late turns are already urgency-driven
                double cageProxSum = 0.0;
                int cageN = 0;
                state.forEachOnPitch(perspective, [&](const Player& p) {
                    if (p.state != PlayerState::STANDING) return;
                    if (p.id == carrier.id) return;
                    if (p.position.distanceTo(carrier.position) > 4) return;  // in/near the cage
                    int pd = std::abs(p.position.x - ezX);
                    cageProxSum += 1.0 - pd / 25.0;   // this escort's forward progress
                    cageN++;
                });
                if (cageN > 0) scoringBonus += 0.20 * (cageProxSum / cageN);
            }

            // Can score without GFI (safe walk-in)
            if (dist <= static_cast<int>(carrier.movementRemaining)) {
                scoringBonus += 0.4;  // strong bonus — safe TD
            }
            // Can score with GFI (risky but possible)
            else if (dist <= carrier.movementRemaining + maxGfiSquares(carrier)) {
                scoringBonus += 0.2;
            }

            // Stall pacing: reward being on-track to score on last turn
            // Ideal: dist == turnsLeft * MA (arrive at endzone on final turn)
            if (turnsLeft > 0 && dist > 0) {
                int idealDist = turnsLeft * ma;
                double pacing = 1.0 - std::abs(dist - idealDist) / (double)std::max(idealDist, 1);
                if (pacing > 0) scoringBonus += 0.1 * pacing;
            }

            // Urgency: last 2 turns and near endzone — must score!
            if (turnsLeft <= 2 && dist <= ma + 2) {
                scoringBonus += 0.3;
            }

            // One-turn TD: last turn, carrier can score NOW — massive bonus
            if (turnsLeft <= 1) {
                if (dist <= static_cast<int>(carrier.movementRemaining)) {
                    scoringBonus += 0.8;  // safe walk-in on last turn
                } else if (dist <= carrier.movementRemaining + maxGfiSquares(carrier)) {
                    scoringBonus += 0.5;  // GFI needed but scoreable
                }
            }

            // Hand-off scoring potential: carrier can't reach EZ but adjacent teammate can
            if (dist > static_cast<int>(carrier.movementRemaining) + 2) {
                auto adj = carrier.position.getAdjacent();
                for (auto& apos : adj) {
                    if (!apos.isOnPitch()) continue;
                    const Player* tm = state.getPlayerAtPosition(apos);
                    if (!tm || tm->teamSide != perspective) continue;
                    if (tm->state != PlayerState::STANDING) continue;
                    int tmDist = distToEndzone(tm->position, perspective);
                    if (tmDist > 0 && tmDist <= static_cast<int>(tm->movementRemaining) + 2) {
                        scoringBonus += 0.15;
                        break;
                    }
                }
            }

            // Bounded greedy 1-ply forward look (2026-07-02 experiment, off by
            // default via config_.leafLookahead): see greedyLookaheadBonus().
            if (config_.leafLookahead) {
                scoringBonus += greedyLookaheadBonus(state, perspective);
            }

            // P171 (a): cena nechráněného nosiče. Hodnota držení míče v tomto odhadu =
            // rozdíl „míč máme“ × „míč má soupeř“ (±0,1 a ±0,25 × blízkost zóny). Neplatí
            // pro nosiče, který v tomto tahu dojde do zóny (to řeší členy výš).
            if (g_cageLeafWeight > 0.0 && carrier.isOnPitch() && carrier.state == PlayerState::STANDING &&
                dist > static_cast<int>(carrier.movementRemaining) + maxGfiSquares(carrier)) {
                const double possession = 0.2 + 0.5 * proximity;
                heuristic -= g_cageLeafWeight * blitzThreat(state, carrier) * possession;
            }

        } else {
            heuristic -= 0.1;
            heuristic -= 0.25 * proximity;
            // Opponent can score — bad
            if (dist <= static_cast<int>(carrier.movementRemaining)) {
                heuristic -= 0.4;
            }
        }
    } else if (const Position loose = looseBallSquare(state); loose.isOnPitch()) {
        // Míč ve vzduchu při Blitz! (uživatel 02.10. #3): jen blízkost k místu dopadu, bez
        // postihu za volný míč — ten patří až míči, který opravdu leží.
        if (!state.kickoffBallInAir) heuristic -= 0.1;  // loose ball is bad

        // Bonus for having a player near the loose ball (quick pickup potential)
        int nearestDist = 999;
        state.forEachOnPitch(perspective, [&](const Player& p) {
            if (p.state != PlayerState::STANDING) return;
            int d = p.position.distanceTo(loose);
            if (d < nearestDist) nearestDist = d;
        });
        if (nearestDist <= 2) heuristic += 0.08;
        else if (nearestDist <= 4) heuristic += 0.04;
    }

    // Defense: bonus for marking opponent carrier with tackle zones
    if (state.ball.isHeld && state.ball.carrierId > 0) {
        const Player& ballHolder = state.getPlayer(state.ball.carrierId);
        if (ballHolder.teamSide != perspective && ballHolder.isOnPitch() &&
            ballHolder.state == PlayerState::STANDING) {
            int carrierTZ = countTacklezones(state, ballHolder.position, ballHolder.teamSide);
            if (carrierTZ > 0) {
                heuristic += 0.08 * std::min(carrierTZ, 3); // max +0.24
            }
        }
    }

    // Dodge-back vs bash: penalty when our players are adjacent to strong (ST≥4) opponents
    {
        int bashExposure = 0;
        state.forEachOnPitch(perspective, [&](const Player& p) {
            if (p.state != PlayerState::STANDING) return;
            for (auto& apos : p.position.getAdjacent()) {
                if (!apos.isOnPitch()) continue;
                const Player* adjOpp = state.getPlayerAtPosition(apos);
                if (adjOpp && adjOpp->teamSide != perspective &&
                    adjOpp->state == PlayerState::STANDING &&
                    adjOpp->stats.strength >= 4) {
                    bashExposure++;
                    break; // count once per our player
                }
            }
        });
        heuristic -= 0.05 * bashExposure;
    }

    // Sideline trap: bonus when opponent carrier is near sideline (limited escape routes)
    if (state.ball.isHeld && state.ball.carrierId > 0) {
        const Player& bh = state.getPlayer(state.ball.carrierId);
        if (bh.teamSide != perspective && bh.isOnPitch() &&
            bh.state == PlayerState::STANDING) {
            int y = bh.position.y;
            if (y <= 2 || y >= 12) heuristic += 0.10;
            else if (y <= 4 || y >= 10) heuristic += 0.05;
        }
    }

    // Contain vs agility: bonus when we TZ agile (AG≥4) opponent carrier from multiple sides
    if (state.ball.isHeld && state.ball.carrierId > 0) {
        const Player& bh = state.getPlayer(state.ball.carrierId);
        if (bh.teamSide != perspective && bh.isOnPitch() &&
            bh.state == PlayerState::STANDING && bh.stats.agility >= 4) {
            int tzCount = countTacklezones(state, bh.position, bh.teamSide);
            if (tzCount >= 2) heuristic += 0.06 * std::min(tzCount - 1, 2); // max +0.12
        }
    }

    // Player count advantage (H8.8-H8.9): more players = better
    int myPlayers = 0, oppPlayers = 0;
    state.forEachOnPitch(perspective, [&](const Player& p) {
        if (p.state == PlayerState::STANDING) myPlayers++;
    });
    state.forEachOnPitch(opponent(perspective), [&](const Player& p) {
        if (p.state == PlayerState::STANDING) oppPlayers++;
    });
    int playerDiff = myPlayers - oppPlayers;
    heuristic += playerDiff * 0.03;  // each player advantage = small bonus

    heuristic = std::clamp(heuristic, -1.0, 1.0);

    // Blend with value function if available. fix #1: the offensive scoring
    // pull (scoringBonus) is added AFTER the blend so vf_blend never dilutes
    // it — the VF is flat/negative on scoring-frontier states and would
    // otherwise steer the search to the safe 0-0 line.
    double leaf;
    if (valueFn_ && config_.vfBlend > 0.0f) {
        float features[NUM_FEATURES];
        extractFeatures(state, perspective, features);
        double vfRaw = static_cast<double>(valueFn_->evaluate(features, NUM_FEATURES));
        double vfValue = std::clamp(vfRaw, -1.0, 1.0);

        double blend = static_cast<double>(config_.vfBlend);
        leaf = (1.0 - blend) * heuristic + blend * vfValue;
    } else {
        leaf = heuristic;
    }

    double unspent = 0.0;   // P149 bod 2: aktivace, které hledající strana v tomto tahu ještě má
    if (state.phase == GamePhase::PLAY && state.activeTeam == perspective) {
        unspent = g_activationValue * activationsStillAvailable(state, perspective);
    }

    return std::clamp(leaf + scoringBonus + unspent, -1.0, 1.0);
}

void MacroMCTSSearch::backpropagate(MacroMCTSNode* node, double value) {
    while (node) {
        node->visits++;
        node->totalValue += value;
        node = node->parent;
    }
}

ReplayOutcome MacroMCTSSearch::replayToNode(GameState& state, MacroMCTSNode* node) {
    // Build path from root to node
    std::vector<MacroMCTSNode*> path;
    MacroMCTSNode* cur = node;
    while (cur->parent) {
        path.push_back(cur);
        cur = cur->parent;
    }
    MacroMCTSNode* root = cur;

    // Replay in root-to-leaf order (open-loop: fresh dice each time).
    // `reached` tracks the deepest node whose macro was actually attempted,
    // so a turnover/terminal-phase cutoff can still be backpropagated
    // against the real outcome instead of silently discarded.
    MacroMCTSNode* reached = root;
    for (int i = static_cast<int>(path.size()) - 1; i >= 0; --i) {
        if (state.phase == GamePhase::GAME_OVER ||
            state.phase == GamePhase::TOUCHDOWN ||
            state.phase == GamePhase::HALF_TIME) {
            return {reached, false};
        }
        auto result = greedyExpandMacro(state, path[i]->macro, dice_);
        reached = path[i];
        if (result.turnover) {
            return {reached, false};
        }
    }

    return {node, true};
}

// --- MacroMCTSPolicy ---

MacroMCTSPolicy::MacroMCTSPolicy(const ValueFunction* vf, MCTSConfig config, uint32_t seed)
    : search_(vf, config, seed), expansionDice_(seed + 12345),
      cage_(std::make_unique<CageController>(vf, config, seed + 888)) {}

MacroMCTSPolicy::~MacroMCTSPolicy() = default;

int MacroMCTSPolicy::cagePlansAdopted() const { return cage_->plansAdopted(); }

void MacroMCTSPolicy::setLogDecisions(bool log, int topK) {
    logDecisions_ = log;
    topK_ = topK;
}

// ⭐ P418f (24.12.2026, nález z rozboru P418): je plánovaná akce mezi dostupnými? Hod spoluhráčem rules_engine nabízí jen
//   na mřížce cílů po 3 polích (rules_engine.cpp THROW_TEAM_MATE), makro ale míří na libovolné pole v dosahu
//   (offerBombAndTtmMacros, ttmTargetLegal) a rozbalení ho provede přímo (expandDirect). Přesná shoda cíle proto hod
//   skoro vždy zamítla ⇒ GREEDY_FALLBACK: hledání hod ocenilo, ve hře se nikdy neprovedl (měřeno: 14× zvoleno, 0× hod).
//   U hodu stačí shoda vrhače a hozeného (ti v nabídce jsou jen, když hod jde: sousední Right Stuff, Pass Action nepoužita)
//   a cíl v dosahu quick/short (ř. 8606-8609).
bool planActionAvailable(const Action& planned, const std::vector<Action>& available, const GameState& state) {
    for (const auto& a : available) {
        if (a.type != planned.type || a.playerId != planned.playerId || a.targetId != planned.targetId) continue;
        if (a.target == planned.target) return true;
        const Player& thrower = state.getPlayer(planned.playerId);
        if (planned.type == ActionType::THROW_TEAM_MATE && planned.target.isOnPitch()
            && planned.target != thrower.position && ttmTargetLegal(thrower, planned.target))   // jako rules_engine
            return true;
        // P418h: bomba se hází podle pravidel přihrávky na libovolné pole (ř. 7949-7952) — chooseBombTarget míří i na
        //   prázdné pole u soupeřů, rules_engine nabízí jen pole stojících soupeřů. Bombardier v nabídce = nepohnul se,
        //   stojí; cíl hlídá passTargetLegal (jako resolveBombThrow).
        if (planned.type == ActionType::BOMB_THROW && planned.target.isOnPitch()
            && planned.target != thrower.position && passTargetLegal(state, thrower, planned.target).legal)
            return true;
    }
    return false;
}

Action MacroMCTSPolicy::operator()(const GameState& state) {
    SideFeatureScope sideFeatures(state.activeTeam);   // A/B po stranách: maska strany na tahu (bez setSideFeatures nic)
    // Check if current plan still valid
    if (planIndex_ < static_cast<int>(currentPlan_.size())) {
        const Action& planned = currentPlan_[planIndex_];

        // Validate: is this action still available?
        std::vector<Action> available;
        getAvailableActions(state, available);
        if (planActionAvailable(planned, available, state)) {
            planIndex_++;
            return planned;
        }
        // Plan invalidated — search again
        currentPlan_.clear();
        planIndex_ = 0;
    }

    // Record the turn's goal even when no planner is configured -- "search
    // took the whole turn" is itself the fact we kept failing to have. This
    // sits OUTSIDE the cage branch on purpose: a turn the cage does not plan
    // must still say what its goal was.
    {
        const TeamState& ts = state.getTeamState(state.activeTeam);
        TurnPlanRecord& rec = currentTurnPlanRecord();
        if (!rec.written || rec.goal == 0) {
            rec.written = true;
            rec.goal = static_cast<uint8_t>(classifyTurnGoal(state));
            rec.turnsLeft = static_cast<int16_t>(std::max(0, 9 - ts.turnNumber));
            if (state.ball.isHeld && state.ball.carrierId > 0) {
                const Player& c = state.getPlayer(state.ball.carrierId);
                if (c.teamSide == state.activeTeam && c.isOnPitch()) {
                    int ezX = (c.teamSide == TeamSide::HOME) ? 25 : 0;
                    rec.distToEndzone = static_cast<int16_t>(std::abs(c.position.x - ezX));
                }
            }
        }
    }

    // P126: tah klece navrhuje CageController; jinak (a po odchylce) search().
    Macro bestMacro;
    bool fromStagedPlan = cage_->next(state, bestMacro);
    // log fáze klece; mimo PLAY next() fázi nenuluje (zůstala by z minulého tahu) ⇒ jen v PLAY (review 30.11. nález 1)
    auto notePhase = [&]() {
        if (state.phase == GamePhase::PLAY)
            currentTurnPlanRecord().cagePhases |= static_cast<uint8_t>(1u << static_cast<unsigned>(cage_->phase()));
    };
    notePhase();
    if (!fromStagedPlan) {
        if (cageFeatureOn(kFeatRootVeto)) {
            search_.setRootVeto([&](const Macro& m) { return cage_->forbidsCarrierMove(state, m); });
        }
        bestMacro = search_.search(state);
        search_.setRootVeto(nullptr);
    }
    MacroDecisionInfo::Source source =
        fromStagedPlan ? MacroDecisionInfo::Source::CAGE : MacroDecisionInfo::Source::SEARCH;
    // P154 (b): nosič držený v kleci — makro hledání, které by ho samotného odvedlo, se nehraje;
    // bere se další nejnavštěvovanější dítě kořene, které to nedělá (jinak END_TURN).
    if (!fromStagedPlan && cage_->forbidsCarrierMove(state, bestMacro)) {
        std::vector<MacroChildVisitInfo> ranked = search_.lastChildVisits();
        std::sort(ranked.begin(), ranked.end(),
                  [](const MacroChildVisitInfo& a, const MacroChildVisitInfo& b) { return a.visits > b.visits; });
        Macro replacement{MacroType::END_TURN, -1, -1, {-1, -1}};
        for (const auto& r : ranked) {
            if (!cage_->forbidsCarrierMove(state, r.macro)) { replacement = r.macro; break; }
        }
        bestMacro = replacement;
    }
    // P169 krok 10 (07.10.2026): zvednutí zvolené hledáním se provede jako zvednutí řadiče —
    // nosič po něm nejde „co nejdál“ (odběhl spoluhráčům, i po krajním řádku), ale bez hodu na
    // pole, kolem kterého se ještě postaví klec, aspoň dvě pole od postranní čáry. Rohy pak
    // dostaví řadič (krok 9). Změřeno: 18 z 33 zvednutí po 1. kole skončilo s 0–1 rohem.
    if (!fromStagedPlan && bestMacro.type == MacroType::PICKUP && cageFeatureOn(kFeatPickupForCage)) {
        bestMacro.cageManaged = true;
    }
    // P154 (06.10.2026): hledání chce tah ukončit a míč držíme ⇒ napřed dotáhnout klec.
    if (!fromStagedPlan && bestMacro.type == MacroType::END_TURN) {
        Macro cageMacro;
        if (cage_->beforeEndTurn(state, cageMacro)) {
            notePhase();                                   // dostavba klece na konci tahu nastaví CAGE (nález 2)
            bestMacro = cageMacro;
            fromStagedPlan = true;
            source = MacroDecisionInfo::Source::CAGE;
        } else if (endOfTurnEscape(state, cageMacro)) {
            // P211 (uživatel 15.10.: „útěk z kontaktu až na konec tahu“): až po kleci, jako poslední
            bestMacro = cageMacro;
            fromStagedPlan = true;
            source = MacroDecisionInfo::Source::ESCAPE;
        }
    }

    // Log decision if enabled (search-only: a staged-plan macro has no fresh
    // visit distribution -- lastChildVisits() would be stale)
    if (logDecisions_ && !fromStagedPlan) {
        const auto& childVisits = search_.lastChildVisits();
        if (!childVisits.empty()) {
            PolicyDecision decision;
            extractFeatures(state, state.activeTeam, decision.stateFeatures);
            decision.perspective = state.activeTeam;
            decision.board = captureBoardSnapshot(state);

            int totalVisits = 0;
            for (auto& cv : childVisits) totalVisits += cv.visits;

            if (totalVisits > 0) {
                std::vector<MacroChildVisitInfo> sorted = childVisits;
                std::sort(sorted.begin(), sorted.end(),
                          [](const MacroChildVisitInfo& a, const MacroChildVisitInfo& b) {
                              return a.visits > b.visits;
                          });

                int k = std::min(topK_, static_cast<int>(sorted.size()));
                for (int i = 0; i < k; ++i) {
                    PolicyDecision::ActionVisit av;
                    extractMacroFeatures(state, sorted[i].macro, av.actionFeatures);
                    av.visitFraction = static_cast<float>(sorted[i].visits) / static_cast<float>(totalVisits);
                    decision.visits.push_back(av);
                }
                decisions_.push_back(std::move(decision));
            }
        }
    }

    // Expand the chosen macro into a plan
    GameState planState = state.clone();
    // ⭐⭐ Q19 (02.09.): TADY se pocita SKUTECNY tah, ne simulace.
    //   `greedyExpandMacro` na tomhle miste rozbaluje makro, ktere hra
    //   opravdu zahraje -- na rozdil od expandBlitzAndScore(), ktery bezi
    //   i v kazde simulaci hledani a jehoz citac by merilo neco jineho.
    //   Uzivatel se ptal: „bereme tu nabidku, kdyz se da skorovat?"
    ++g_basRealPicks;
    const bool basPick = (bestMacro.type == MacroType::BLITZ_AND_SCORE);
    if (basPick) ++g_basRealBas;
    const long p220Before = p220StopsTotal();   // P220: zastavení jen ve SKUTEČNÉM tahu (rozdíl kolem rozbalení)
    long p389Before[kP389Counters];
    p389Snapshot(p389Before);                    // P389: pomocník k blitzu do pruhu, jen SKUTEČNÝ tah
    long p395aBefore[kP395aCounters];
    p395aSnapshot(p395aBefore);                  // P395a: Sure Feet v odhadu GFI, jen SKUTEČNÝ tah
    setRealExpansionMacro(static_cast<int>(bestMacro.type));   // P157d měřidlo
    auto expansion = greedyExpandMacro(planState, bestMacro, expansionDice_);
    addP220RealStops(p220StopsTotal() - p220Before);
    addP389Real(p389Before);
    addP395aReal(p395aBefore);
    // TD se pozna podle fáze: action_resolver nastavuje TOUCHDOWN, kdyz
    // checkTouchdown() projde (action_resolver.cpp:509-514).
    if (basPick && planState.phase == GamePhase::TOUCHDOWN) ++g_basRealTD;

    // ⭐ KLEC/K6 krok 1: MERIDLO. Tika PRED obema zachranami, takze [1] je
    //   „prvni rozbaleni dalo prazdno", nezavisle na tom, kdo to pak spravil.
    ++g_k6Noop[0];
    if (expansion.actions.empty()) {
        ++g_k6Noop[1];
        ++g_k6Noop[4 + static_cast<int>(bestMacro.type)];
    }

    if (expansion.actions.empty() && fromStagedPlan) {
        // The planned macro no-opped against the real state (drift the
        // semantic validator couldn't see). Without this, the empty-plan
        // fallthrough below would return END_TURN and forfeit the turn's
        // remaining activations. Treat as a deviation instead: abandon the
        // staged plan and re-plan with the normal search.
        cage_->abandonTurn();
        bestMacro = search_.search(state);
        source = MacroDecisionInfo::Source::SEARCH;
        planState = state.clone();
        setRealExpansionMacro(static_cast<int>(bestMacro.type));
        p389Snapshot(p389Before);
        p395aSnapshot(p395aBefore);
        expansion = greedyExpandMacro(planState, bestMacro, expansionDice_);
        addP389Real(p389Before);
        addP395aReal(p395aBefore);
    }

    // ⭐⭐⭐ KLEC/K6 krok 2 (10.09.2026): PRAZDNE ROZBALENI NESMI PROPADNOUT
    //   KOLO. Ochrana vyse existovala jen pro staged plan; normalni pick
    //   hledani padal do `END_TURN` nize, cimz zahodil VSECHNY zbyvajici
    //   aktivace, ne jen aktivaci toho jednoho hrace. Kauzalni retez:
    //   `macro_actions.cpp` nabidne ADVANCE, i kdyz `expandAdvance` nema kam
    //   jit (rezignuje) -> tady prazdny plan -> END_TURN.
    //
    // ⛔ PROC TO NEMUZE ZACYKLIT: hledani je deterministicke, takze
    //   `search_.search(state)` by nad TYMZ stavem vratilo TOTEZ makro. Proto
    //   se tu hledani NESPOUSTI ZNOVU. Seznam kandidatu se postavi JEDNOU
    //   dopredu (poradi = navstevy z `lastChildVisits()`, tedy vlastni
    //   zebricek hledani, pak zbytek v poradi nabidky), zvolene makro se z
    //   nej vyradi, kazdy kandidat se zkusi NEJVYS jednou a cyklus je obycejny
    //   `for` nad konecnym vektorem bez rekurze. ⇒ strukturalne bez smycky.
    if (expansion.actions.empty()) {
        std::vector<Macro> offered;
        getAvailableMacros(state, offered, search_.dauntlessInOffer());
        std::vector<Macro> candidates;
        candidates.reserve(offered.size());
        auto admissible = [&](const Macro& m) {
            // P154: záchrana nesmí vybrat makro, které klec zakazuje (odvod nosiče / rohu)
            return m.type != MacroType::END_TURN && !sameMacro(m, bestMacro) &&
                   !cage_->forbidsCarrierMove(state, m);
        };
        auto alreadyQueued = [&](const Macro& m) {
            for (const Macro& q : candidates) if (sameMacro(q, m)) return true;
            return false;
        };
        // Zebricek hledani: nejvic navstevovane nejdriv. `lastChildVisits()`
        // je tu VZDY z tohoto stavu -- do teto vetve se da dojit jen pres
        // `search_.search(state)` (bud na zacatku, nebo ve staged zachrane).
        std::vector<MacroChildVisitInfo> ranked = search_.lastChildVisits();
        std::sort(ranked.begin(), ranked.end(),
                  [](const MacroChildVisitInfo& a, const MacroChildVisitInfo& b) {
                      return a.visits > b.visits;
                  });
        for (const auto& r : ranked) {
            if (admissible(r.macro) && !alreadyQueued(r.macro)) candidates.push_back(r.macro);
        }
        // Zbytek nabidky (makra s nula navstevami hledani je nema).
        for (const Macro& m : offered) {
            if (admissible(m) && !alreadyQueued(m)) candidates.push_back(m);
        }
        // N23 i v záchraně (review /simplify N23): ADVANCE nosiče přes 2+ úhyby ne, dokud jde rána na markujícího.
        if (n23DropsCarrierAdvance(state, candidates)) {
            candidates.erase(std::remove_if(candidates.begin(), candidates.end(), [&](const Macro& m) {
                                 return m.type == MacroType::ADVANCE && m.playerId == state.ball.carrierId;
                             }), candidates.end());
        }
        for (const Macro& m : candidates) {
            GameState trial = state.clone();
            auto alt = greedyExpandMacro(trial, m, expansionDice_);
            if (!alt.actions.empty()) {
                bestMacro = m;
                planState = std::move(trial);
                expansion = std::move(alt);
                ++g_k6Noop[2];
                source = MacroDecisionInfo::Source::RESCUE;
                break;
            }
        }
    }

    currentPlan_ = std::move(expansion.actions);
    planIndex_ = 0;

    lastDecision_.macro = bestMacro;
    lastDecision_.source = source;
    if (state.phase == GamePhase::PLAY) {   // měření příčin neúplné klece (TurnPlanRecord::decisions)
        TurnPlanRecord& rec = currentTurnPlanRecord();
        if (rec.decisionCount < TurnPlanRecord::kMaxDecisionNotes) {
            rec.decisions[rec.decisionCount++] = {static_cast<int8_t>(bestMacro.playerId),
                                                  static_cast<uint8_t>(bestMacro.type),
                                                  static_cast<int8_t>(bestMacro.targetId), bestMacro.targetPos.x,
                                                  bestMacro.targetPos.y, static_cast<uint8_t>(source),
                                                  static_cast<uint8_t>(cage_->phase())};
        }
    }
    lastDecision_.children = (source == MacroDecisionInfo::Source::CAGE)
        ? std::vector<MacroChildVisitInfo>{} : search_.lastChildVisits();
    ++decisionCount_;

    if (currentPlan_.empty()) {
        // No actions from expansion — fall back to END_TURN. Po K6 kroku 2 se
        // sem dojde teprve, kdyz ANI JEDNO nabidnute makro akce nedalo.
        ++g_k6Noop[3];
        // Záznam rozhodnutí má říkat, co se ODEHRÁLO: konec tahu, protože nic z nabídky
        // nešlo provést. Co hledání chtělo, zůstává vidět v `children` (návštěvy).
        // Příklad (test_plan_rika_proc_macro_mcts_ano_greedy_ne, semínko 5): hledání
        // zvolí REPOSITION hráče, který právě blitzoval a stojí v zóně; rozbalení krok
        // odmítne (P149, úhyb 4+ a horší) a jiné makro než END_TURN v nabídce není.
        lastDecision_.macro = Macro{MacroType::END_TURN, -1, -1, {-1, -1}};
        lastDecision_.source = MacroDecisionInfo::Source::NO_ACTIONS;
        return Action{ActionType::END_TURN, -1, -1, {-1, -1}};
    }

    // Validate first action
    std::vector<Action> available;
    getAvailableActions(state, available);
    const Action& first = currentPlan_[0];
    if (planActionAvailable(first, available, state)) {
        planIndex_ = 1;
        return first;
    }

    // First action invalid — just pick something safe
    currentPlan_.clear();
    planIndex_ = 0;

    // Fallback: greedy policy
    lastDecision_.source = MacroDecisionInfo::Source::GREEDY_FALLBACK;
    return greedyPolicy(state, expansionDice_);
}

} // namespace bb
