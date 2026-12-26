#include "bb/ttm_chain.h"
#include "bb/helpers.h"
#include "bb/pathfinder.h"
#include "bb/ttm_handler.h"
#include <algorithm>
#include <cmath>
#include <map>
#include <tuple>
#include <vector>

namespace bb {

namespace {

struct Step { double a = 1.0, b = 0.0; };

struct Vec {
    double n = 0.0, u = 0.0;   // prošlo a přehoz volný / prošlo a přehoz pryč
    void apply(Step s) { u = u * s.a + n * s.b; n = n * s.a; }
    double sum() const { return n + u; }
};

double lonerFactor(const Player& p) { return p.hasSkill(SkillName::Loner) ? 0.5 : 1.0; }

// Jeden hod s úspěchem s: vlastní přehoz (dovednost) ⇒ a = s + (1−s)s, týmový pak už ne (ř. 925-927 „never re-roll
// a single dice roll more than once“); jinak týmový přehoz (Loner 4+, ř. 8287-8290).
Step rollStep(double s, bool ownReroll, double loner) {
    s = std::clamp(s, 0.0, 1.0);
    if (ownReroll) return {s + (1.0 - s) * s, 0.0};
    return {s, (1.0 - s) * loner * s};
}

Step pathStep(const PathRolls& r, double loner) {
    if (r.success < 0.0) return {0.0, 0.0};
    double f = 0.0;
    for (double s : r.teamRerollable) f += 1.0 - s;
    return {r.success, r.success * loner * f};
}

// Hod velkého hráče na začátku Throw Team-Mate akce (big_guy_handler.cpp): Bone-head 2+, Really Stupid 2+ se spoluhráčem
//   vedle / jinak 4+ (ř. 8388-8396), Wild Animal 4+ (+2 jen blok/blitz, ř. 8662-8669), Take Root 2+ (TTM mezi akcemi,
//   které po zakořenění projdou, není — big_guy_handler `mayStillAct`). AI tyto hody nepřehazuje (big_guy_handler.cpp
//   `bigGuyRoll`) ⇒ b = 0.
double ttmActivationChance(const GameState& board, const Player& t) {
    if (t.bigGuyCheckedThisTurn) return 1.0;
    double c = 1.0;
    if (t.hasSkill(SkillName::BoneHead)) c *= 5.0 / 6.0;
    if (t.hasSkill(SkillName::ReallyStupid)) c *= reallyStupidHasHelper(board, t) ? 5.0 / 6.0 : 0.5;
    if (t.hasSkill(SkillName::WildAnimal)) c *= 0.5;
    if (t.hasSkill(SkillName::TakeRoot) && !t.rooted) c *= 5.0 / 6.0;
    return c;
}

bool activationRolls(const Player& p) {
    return p.hasSkill(SkillName::BoneHead) || p.hasSkill(SkillName::ReallyStupid) || p.hasSkill(SkillName::WildAnimal) ||
           p.hasSkill(SkillName::TakeRoot) || p.hasSkill(SkillName::Bloodlust);
}

int budgetOf(const Player& p) { return movementAfterStandUp(p) + maxGfiSquares(p); }

int endzoneX(TeamSide side) { return side == TeamSide::HOME ? 25 : 0; }

bool freshPlayer(const Player& p) {
    return p.isOnPitch() && p.state == PlayerState::STANDING && p.canAct() && !p.hasMoved && !p.hasActed;
}

bool throwerAvailable(const GameState& state, const Player& t) {
    return freshPlayer(t) && t.hasSkill(SkillName::ThrowTeamMate) &&
           !state.getTeamState(t.teamSide).passUsedThisTurn;
}

// Kontrola 25.12. (F1): RS s vlastním hodem na aktivaci (Bone-head, Really Stupid, Wild Animal, Take Root, Bloodlust)
//   by před doběhem házel sám — odhad ten hod nepočítá (MC: nadhodnocení +0,07 až +0,17). Takového RS konzervativně
//   vyřadit (žádná dnešní soupiska ho nemá); kdyby přibyl, doplnit hod do doběhu.
bool rsAvailable(const Player& r) {
    return r.isOnPitch() && r.state == PlayerState::STANDING && r.canAct() && r.hasSkill(SkillName::RightStuff) &&
           !activationRolls(r);
}

// Sběrač po zvednutí: na poli míče, se zbytkem pohybu (GFI už spotřebované se odečtou z rozpočtu).
struct AfterPickup {
    bool ok = false;
    Vec v;
    double pathToBall = 1.0, pickup = 1.0;
    GameState board;
    int budget = 0;
};

// S1 cesta k míči + S2 zvednutí (volný míč), nebo nic (nosič). `start` = vektor na začátku tahu.
AfterPickup pickupPrefix(const GameState& state, int pickerId, Vec start) {
    AfterPickup out;
    const Player& p = state.getPlayer(pickerId);
    out.v = start;
    if (state.ball.isHeld) {
        if (state.ball.carrierId != pickerId) return out;
        out.board = state.clone();
        out.budget = budgetOf(p);
        out.ok = true;
        return out;
    }
    const Position ball = state.ball.position;
    const PathRolls r = pathRolls(state, p, ball, budgetOf(p), Position{-1, -1});
    if (r.success <= 0.0) return out;
    const Step s1 = pathStep(r, lonerFactor(p));
    out.v.apply(s1);
    out.pathToBall = s1.a;
    // zvednutí (ř. 440-444; Sure Hands = vlastní přehoz), cíl na poli míče (calculatePickupTargetAt)
    const double s0 = (7.0 - calculatePickupTargetAt(state, p, ball)) / 6.0;
    const Step s2 = rollStep(s0, p.hasSkill(SkillName::SureHands), lonerFactor(p));
    out.v.apply(s2);
    out.pickup = s2.a;
    out.board = state.clone();
    Player& w = out.board.getPlayer(pickerId);
    const int mr = static_cast<int>(p.movementRemaining);
    const int gfiUsed = std::max(0, r.steps - mr);
    w.position = ball;
    w.movementRemaining = static_cast<int8_t>(std::max(0, mr - r.steps));
    w.hasMoved = true;
    out.board.ball = BallState::carried(ball, pickerId);
    out.budget = std::max(0, mr - r.steps) + maxGfiSquares(p) - gfiUsed;
    out.ok = true;
    return out;
}

// Prefix celé kombinace až po hod: vektor, deska před hodem (držitel na `via`, RS na svém poli / RS na `via`).
struct Prefix {
    bool ok = false;
    Vec v;
    double part[4] = {1.0, 1.0, 1.0, 1.0};
    GameState board;
};

// `pickups` (volitelně): S1–S2 podle sběrače — nezávisí na `via` ani na dvojici, při výčtu se počítá jednou.
Prefix chainPrefix(const GameState& state, const TtmChainPlan& plan, Vec start,
                   std::map<int, AfterPickup>* pickups = nullptr) {
    Prefix out;
    const bool rsHolds = plan.picker == plan.rs;
    const Player& rs = state.getPlayer(plan.rs);
    const Player& t = state.getPlayer(plan.thrower);
    if (rsHolds && !plan.rsActed) {   // RS nese míč, nejednal a stojí vedle vrhače: řetěz začíná hodem
        if (!state.ball.isHeld || state.ball.carrierId != plan.rs || !freshPlayer(rs)) return out;
        out.v = start;
        out.board = state.clone();
        out.ok = true;
        return out;
    }
    AfterPickup ap;
    if (pickups) {
        auto it = pickups->find(plan.picker);
        if (it == pickups->end()) it = pickups->emplace(plan.picker, pickupPrefix(state, plan.picker, start)).first;
        ap = it->second;
    } else {
        ap = pickupPrefix(state, plan.picker, start);
    }
    if (!ap.ok) return out;
    out.part[kTcPathToBall] = ap.pathToBall;
    out.part[kTcPickup] = ap.pickup;
    const Player& h = ap.board.getPlayer(plan.picker);
    // S3 cesta držitele na `via` (vedle RS; u RS-držitele vedle vrhače)
    const Position anchor = rsHolds ? t.position : rs.position;
    if (plan.via.distanceTo(anchor) != 1 || !plan.via.isOnPitch()) return out;
    // Držitel na `via` v soupeřově TD zóně = TD už chůzí, hod je zbytečný. Kontrola 25.12.: bez toho volil odhad u RS,
    //   který jednal, `via` v zóně, protože větev „hod neproběhl, RS stojí na poli původu“ se tam počítala jako TD.
    if (plan.via.x == endzoneX(h.teamSide)) return out;
    if (plan.via != h.position && ap.board.getPlayerAtPosition(plan.via)) return out;
    const PathRolls r3 = pathRolls(ap.board, h, plan.via, ap.budget, Position{-1, -1});
    if (r3.success <= 0.0) return out;
    const Step s3 = pathStep(r3, lonerFactor(h));
    ap.v.apply(s3);
    out.part[kTcPathToVia] = s3.a;
    out.board = std::move(ap.board);
    Player& hw = out.board.getPlayer(plan.picker);
    hw.position = plan.via;
    hw.hasMoved = true;
    out.board.ball = BallState::carried(plan.via, plan.picker);
    if (!rsHolds) {
        // S4 předávka (ř. 1676-1692): chycení +1, Catch = vlastní přehoz
        if (state.getTeamState(rs.teamSide).handOffUsedThisTurn) return out;
        const Player& rb = out.board.getPlayer(plan.rs);
        const double s = (7.0 - calculateCatchTarget(out.board, rb, 1)) / 6.0;
        const Step s4 = rollStep(s, rb.hasSkill(SkillName::Catch), lonerFactor(rb));
        ap.v.apply(s4);
        out.part[kTcCatch] = s4.a;
        out.board.ball = BallState::carried(rb.position, plan.rs);
    }
    out.v = ap.v;
    out.ok = true;
    return out;
}

// Hod s úspěchem s rozdělený na prošlo / neprošlo (obě větve jako vektor): vlastní přehoz ⇒ stav přehozu se nemění;
// jinak z n neúspěch spotřebuje týmový přehoz (i když Loner neprojde, ř. 8287-8290), z u neúspěch hned.
struct Split { Vec pass, fail; };
Split splitRoll(Vec v, double s, bool ownReroll, double loner) {
    s = std::clamp(s, 0.0, 1.0);
    Split o;
    if (ownReroll) {
        const double a = s + (1.0 - s) * s;
        o.pass = {v.n * a, v.u * a};
        o.fail = {v.n * (1.0 - a), v.u * (1.0 - a)};
        return o;
    }
    o.pass = {v.n * s, v.u * s + v.n * (1.0 - s) * loner * s};
    o.fail = {0.0, v.u * (1.0 - s) + v.n * (1.0 - s) * (1.0 - loner * s)};
    return o;
}

Vec scaled(Vec v, double k) { return {v.n * k, v.u * k}; }
Vec plus(Vec a, Vec b) { return {a.n + b.n, a.u + b.u}; }

// Suffix od hodu: vektor `v` před hodem → šance TD. `runCache` = doběh podle pole dopadu (deska je pro jednu kombinaci
// pevná). Dílčí šance do `part` (indexy 4–10). Model je lineární ve vektoru ⇒ `v2`/`out2` = druhý vektor týmž výčtem
// (tabulka kandidátů: start s volným a se spotřebovaným přehozem).
// P418b1 N1 (kontrola 25.12.): větve, kde hod NEPROBĚHNE, ale hozený stojí s míčem na svém poli (ttm_handler.cpp,
//   big_guy_handler.cpp) — (a) neprošel hod velkého hráče: akce propadne, RS se nehne a nejednal; (b) Always Hungry
//   1 a pak 2–6 (vykroutil se) = fumble; (c) fumble hodu. Fumble (b, c): `landPos = origin` (ř. 8613-8614) a protože
//   na nikoho nedopadl, hází na přistání (AG, −1 za zónu soupeře, Swoop +1, týmový přehoz přes attemptRoll) —
//   a pak smí doběhnout jako po dopadu (ř. 8429-8430: „if he has not already done so“). Dřív se všechny tři větve
//   počítaly jako neúspěch.
double chainSuffix(const GameState& board, int rsId, int throwerId, Position aim, bool rsActed, Vec v,
                   std::map<int, Step>& runCache, double* part, Vec v2 = {}, double* out2 = nullptr) {
    const Player& t = board.getPlayer(throwerId);
    const Player& rs = board.getPlayer(rsId);
    PassRange band;
    if (!ttmTargetLegal(t, aim, &band) || !canBeThrownBy(t, rs)) return 0.0;
    const TeamSide side = rs.teamSide;
    const Position origin = rs.position;
    const double lonerT = lonerFactor(t), lonerR = lonerFactor(rs);
    // S5 hod velkého hráče (bez přehozu AI)
    const double act = ttmActivationChance(board, t);
    // S6 Always Hungry: 1 ⇒ znovu, 1 = sněden, 2–6 = fumble (ř. 7782-7796); přehoz přes attemptRoll (týmový, Loner)
    const bool hungry = t.hasSkill(SkillName::AlwaysHungry);
    // S7 fumble hodu (ř. 1742-1744, 8605-8607: −1 navíc); přesnost nerozhoduje (vždy 3 rozptyly, ř. 8609-8612)
    const int mods = throwRollMods(board, t, band) - 1;
    int ok = 0;
    for (int r = 1; r <= 6; ++r) ok += !isThrowFumble(r, mods);
    const bool ownPass = t.hasSkill(SkillName::Pass);
    // S8 rozptyl: výčet všech posloupností kostek (ttm_handler.cpp); ven ⇒ dav, obsazené konečné pole ⇒ vleže
    GameState flight = board.clone();
    flight.getPlayer(rsId).position = {-1, -1};
    const int sides = ttmScatterDieSides(rs);
    const double w = 1.0 / (sides * sides * sides);
    std::map<int, double> land;   // pole dopadu → π
    for (int d1 = 1; d1 <= sides; ++d1)
        for (int d2 = 1; d2 <= sides; ++d2)
            for (int d3 = 1; d3 <= sides; ++d3) {
                Position pos = aim;
                bool off = false;
                for (int die : {d1, d2, d3}) {
                    pos = ttmScatterStep(rs, pos, aim, die);
                    if (!pos.isOnPitch()) { off = true; break; }
                }
                if (off || flight.getPlayerAtPosition(pos)) continue;
                land[pos.y * Position::PITCH_WIDTH + pos.x] += w;
            }
    const int ezX = endzoneX(side);
    // S9 přistání (ř. 8421-8431): AG s −1 za zónu soupeře, Swoop +1; přehoz přes attemptRoll (týmový, Loner)
    auto landChance = [&](Position L) {
        const int target = agilityRollTarget(rs.stats.agility,
            (rs.hasSkill(SkillName::Swoop) ? 1 : 0) - countTacklezones(flight, L, side));
        return (7.0 - target) / 6.0;
    };
    // S10 doběh z pole L (RS stojí s míčem): v zóně = TD hned po akci (action_resolver checkTouchdown); RS, který
    //   jednal, dál nesmí
    auto runStep = [&](Position L) -> Step {
        if (L.x == ezX) return {1.0, 0.0};
        if (rsActed) return {0.0, 0.0};
        const int key = L.y * Position::PITCH_WIDTH + L.x;
        auto it = runCache.find(key);
        if (it == runCache.end()) {
            GameState run = flight.clone();
            Player& r = run.getPlayer(rsId);
            r.position = L;
            r.state = PlayerState::STANDING;
            r.hasMoved = false;
            r.hasActed = false;
            run.ball = BallState::carried(L, rsId);
            it = runCache.emplace(key, pathStep(endzoneRolls(run, r, budgetOf(r)), lonerFactor(r))).first;
        }
        return it->second;
    };
    const Step runOrigin = runStep(origin);
    const double landOrigin = landChance(origin);
    struct Landing { double pi; Step land, run; };
    std::vector<Landing> rows;
    rows.reserve(land.size());
    for (const auto& [key, pi] : land) {
        const Position L{static_cast<int8_t>(key % Position::PITCH_WIDTH), static_cast<int8_t>(key / Position::PITCH_WIDTH)};
        const double s9 = landChance(L);
        rows.push_back({pi, rollStep(s9, false, lonerR), runStep(L)});
    }
    // vektor → šance TD; `fromOrigin` = z toho větve na poli původu
    auto value = [&](Vec x, double* fromOrigin) {
        Vec atOrigin = scaled(x, 1.0 - act);          // (a) akce propadla — bez přistání
        x = scaled(x, act);
        Vec fumbled;
        if (hungry) {
            const Split h = splitRoll(x, 5.0 / 6.0, false, lonerT);
            fumbled = scaled(h.fail, 5.0 / 6.0);       // (b) vykroutil se (druhá kostka 2–6, bez přehozu)
            x = h.pass;
        }
        const Split f = splitRoll(x, ok / 6.0, ownPass, lonerT);
        fumbled = plus(fumbled, f.fail);               // (c) fumble
        x = f.pass;
        atOrigin = plus(atOrigin, splitRoll(fumbled, landOrigin, false, lonerR).pass);
        atOrigin.apply(runOrigin);
        double total = atOrigin.sum();
        for (const Landing& r : rows) {
            Vec y = x;
            y.apply(r.land);
            y.apply(r.run);
            total += r.pi * y.sum();
        }
        if (fromOrigin) *fromOrigin = atOrigin.sum();
        return total;
    };
    double fromOrigin = 0.0;
    const double total = value(v, &fromOrigin);
    if (out2) *out2 = value(v2, nullptr);
    if (part) {
        double sumPi = 0.0, sumLand = 0.0, sumRun = 0.0;
        for (const Landing& r : rows) {
            sumPi += r.pi;
            sumLand += r.pi * r.land.a;
            sumRun += r.pi * r.land.a * r.run.a;
        }
        part[kTcActivation] = act;
        part[kTcHungry] = hungry ? 5.0 / 6.0 : 1.0;
        part[kTcFumble] = rollStep(ok / 6.0, ownPass, lonerT).a;
        part[kTcScatter] = sumPi;
        part[kTcLanding] = sumPi > 0.0 ? sumLand / sumPi : 0.0;
        part[kTcRun] = sumLand > 0.0 ? sumRun / sumLand : 0.0;
        part[kTcFromOrigin] = fromOrigin;
    }
    return total;
}

Vec startVec(const GameState& state) {
    Vec v;
    const TeamState& ts = state.getTeamState(state.activeTeam);
    if (ts.canUseReroll() && !state.kickoffInProgress) v.n = 1.0; else v.u = 1.0;
    return v;
}

// Cíle hodu: dosah TTM (rychlá/krátká) a předfiltr — z dopadu (≤ 3 pole od cíle) se dá doběhnout do zóny.
std::vector<Position> aimCandidates(const Player& t, const Player& rs, bool rsActed) {
    std::vector<Position> out;
    const int ezX = endzoneX(rs.teamSide);
    const int reach = rsActed ? 3 : 3 + static_cast<int>(rs.movementRemaining) + maxGfiSquares(rs);
    for (int x = 0; x < Position::PITCH_WIDTH; ++x)
        for (int y = 0; y < Position::PITCH_HEIGHT; ++y) {
            const Position a{static_cast<int8_t>(x), static_cast<int8_t>(y)};
            if (std::abs(x - ezX) > reach || !ttmTargetLegal(t, a)) continue;
            out.push_back(a);
        }
    return out;
}

} // namespace

// Smí kombinace vůbec proběhnout? Tytéž podmínky jako výčet v `bestTtmChain` (kontrola 25.12., N4: `ttmChainChance`
//   dřív spočítal šanci i RS, který se už hnul, s rsActed = false — 0,12 / 0,31 × MC 0).
static bool planEligible(const GameState& state, const TtmChainPlan& plan) {
    if (plan.picker <= 0 || plan.rs <= 0 || plan.thrower <= 0 || plan.thrower == plan.rs || plan.thrower == plan.picker)
        return false;
    const Player& t = state.getPlayer(plan.thrower);
    const Player& rs = state.getPlayer(plan.rs);
    const Player& p = state.getPlayer(plan.picker);
    const TeamSide side = state.activeTeam;
    if (t.teamSide != side || rs.teamSide != side || p.teamSide != side) return false;
    if (!throwerAvailable(state, t) || !rsAvailable(rs)) return false;
    const bool held = state.ball.isHeld;
    if (held) {
        if (state.ball.carrierId != p.id || !p.isOnPitch() || p.state != PlayerState::STANDING || !p.canAct()) return false;
    } else if (!state.ball.isOnPitch() || looseBallSquare(state) != state.ball.position) {
        return false;
    }
    if (plan.picker == plan.rs) {
        if (!plan.rsActed) return held && freshPlayer(rs) && rs.position.distanceTo(t.position) == 1;   // RS nese míč
        return held || (freshPlayer(rs) && !rs.hasSkill(SkillName::NoHands));
    }
    // předávka hráči RS vedle vrhače, který ještě nejednal; sběrač bez hodu na aktivaci (N2, jako RS v F1)
    if (plan.rsActed || !freshPlayer(rs) || rs.position.distanceTo(t.position) != 1) return false;
    if (state.getTeamState(side).handOffUsedThisTurn || activationRolls(p)) return false;
    return held || (freshPlayer(p) && !p.hasSkill(SkillName::NoHands) && !p.hasSkill(SkillName::BallAndChain));
}

// Přesná šance kombinace; `cache` doběhů patří desce téže kombinace (picker, via, rs, thrower, rsActed) — cíl se smí lišit.
static double chainChance(const GameState& state, TtmChainPlan& plan, std::map<int, Step>& cache) {
    plan.p = 0.0;
    std::fill(std::begin(plan.part), std::end(plan.part), 0.0);
    if (!planEligible(state, plan)) return 0.0;
    plan.ball = state.ball.isHeld ? state.getPlayer(state.ball.carrierId).position : state.ball.position;
    const Prefix pre = chainPrefix(state, plan, startVec(state));
    if (!pre.ok) return 0.0;
    std::copy(std::begin(pre.part), std::end(pre.part), plan.part);
    plan.p = chainSuffix(pre.board, plan.rs, plan.thrower, plan.aim, plan.rsActed, pre.v, cache, plan.part);
    return plan.p;
}

double ttmChainChance(const GameState& state, TtmChainPlan& plan) {
    std::map<int, Step> cache;
    return chainChance(state, plan, cache);
}

static thread_local long g_bestCalls = 0;

long takeBestTtmChainCalls() { const long v = g_bestCalls; g_bestCalls = 0; return v; }

TtmChainPlan bestTtmChain(const GameState& state) {
    ++g_bestCalls;
    TtmChainPlan best;
    const TeamSide side = state.activeTeam;
    std::vector<int> throwers, rss;
    state.forEachOnPitch(side, [&](const Player& p) {
        if (throwerAvailable(state, p)) throwers.push_back(p.id);
        if (rsAvailable(p)) rss.push_back(p.id);
    });
    for (int t : throwers)
        for (int r : rss) best.pairs += (t != r);
    if (best.pairs == 0) return best;

    // Míč: volný na hřišti, nebo u našeho hráče, který ještě nejednal
    int carrier = -1;
    if (state.ball.isHeld) {
        const Player& c = state.getPlayer(state.ball.carrierId);
        if (c.teamSide != side || !c.isOnPitch() || c.state != PlayerState::STANDING || !c.canAct()) return best;
        carrier = c.id;
    } else if (!state.ball.isOnPitch() || looseBallSquare(state) != state.ball.position) {
        return best;
    }
    const Position ballSq = carrier > 0 ? state.getPlayer(carrier).position : state.ball.position;

    // Kandidáti (picker, via, rs, thrower, rsActed) s nejlepším cílem podle přibližného suffixu na desce, kde sběrač
    // stojí, kde stál (π a doběh se liší jen tím, zda `via` nezakryje pole dopadu / cestu) — nejlepší přepočítat přesně.
    struct Cand { TtmChainPlan plan; double approx; };
    std::vector<Cand> cands;
    const Vec start = startVec(state);
    std::map<std::pair<int, int>, std::vector<std::pair<Position, std::pair<double, double>>>> suffixTable;
    auto suffixFor = [&](int r, int t, bool rsActed) -> const std::vector<std::pair<Position, std::pair<double, double>>>& {
        const std::pair<int, int> key{rsActed ? -r : r, t};
        auto it = suffixTable.find(key);
        if (it != suffixTable.end()) return it->second;
        std::vector<std::pair<Position, std::pair<double, double>>> rows;
        GameState board = state.clone();
        if (rsActed) {   // RS bude stát vedle vrhače; pro přibližný suffix stačí kterékoli volné pole vedle něj
            const Player& tp = state.getPlayer(t);
            Player& rp = board.getPlayer(r);
            if (rp.position.distanceTo(tp.position) != 1) {
                for (const Position& q : tp.position.getAdjacent())
                    if (q.isOnPitch() && !board.getPlayerAtPosition(q)) { rp.position = q; break; }
            }
        }
        std::map<int, Step> cache;
        const Player& tp = board.getPlayer(t);
        const Player& rp = board.getPlayer(r);
        for (const Position& a : aimCandidates(tp, rp, rsActed)) {
            double pu = 0.0;
            const double pf = chainSuffix(board, r, t, a, rsActed, Vec{1.0, 0.0}, cache, nullptr, Vec{0.0, 1.0}, &pu);
            if (pf > 0.0) rows.push_back({a, {pf, pu}});
        }
        return suffixTable.emplace(key, std::move(rows)).first->second;
    };
    std::map<int, AfterPickup> pickups;
    auto addCand = [&](TtmChainPlan plan) {
        const auto& table = suffixFor(plan.rs, plan.thrower, plan.rsActed);
        if (table.empty()) return;   // žádný cíl s šancí ⇒ prefix nepočítat
        const Prefix pre = chainPrefix(state, plan, start, &pickups);
        if (!pre.ok || pre.v.sum() <= 0.0) return;
        double bestA = 0.0;
        for (const auto& [a, pp] : table) {
            const double x = pre.v.n * pp.first + pre.v.u * pp.second;
            if (x > bestA) { bestA = x; plan.aim = a; }
        }
        if (bestA > 0.0) cands.push_back({plan, bestA});
    };

    for (int t : throwers) {
        const Player& tp = state.getPlayer(t);
        for (int r : rss) {
            if (r == t) continue;
            const Player& rp = state.getPlayer(r);
            // RS nese míč sám
            if (carrier == r) {
                TtmChainPlan plan;
                plan.picker = r; plan.rs = r; plan.thrower = t;
                if (freshPlayer(rp) && rp.position.distanceTo(tp.position) == 1) {
                    plan.via = rp.position;
                    addCand(plan);
                }
                plan.rsActed = true;
                for (const Position& q : tp.position.getAdjacent())
                    if (q.isOnPitch() && (q == rp.position || !state.getPlayerAtPosition(q))) { plan.via = q; addCand(plan); }
                continue;
            }
            // RS zvedne volný míč sám a dojde k vrhači ⇒ jen dopad do zóny
            if (carrier < 0 && freshPlayer(rp) && !rp.hasSkill(SkillName::NoHands)) {
                TtmChainPlan plan;
                plan.picker = r; plan.rs = r; plan.thrower = t; plan.rsActed = true;
                for (const Position& q : tp.position.getAdjacent())
                    if (q.isOnPitch() && (q == ballSq || !state.getPlayerAtPosition(q))) { plan.via = q; addCand(plan); }
            }
            // Předávka hráči RS, který stojí vedle vrhače a nejednal (v1)
            if (!freshPlayer(rp) || rp.position.distanceTo(tp.position) != 1) continue;
            if (state.getTeamState(side).handOffUsedThisTurn) continue;
            auto tryPicker = [&](const Player& p) {
                TtmChainPlan plan;
                plan.picker = p.id; plan.rs = r; plan.thrower = t;
                for (const Position& q : rp.position.getAdjacent()) {
                    if (!q.isOnPitch()) continue;
                    const Player* there = state.getPlayerAtPosition(q);
                    if (there && there->id != p.id) continue;
                    plan.via = q;
                    addCand(plan);
                }
            };
            if (carrier > 0) {
                // nosič s hodem na aktivaci (Bone-head …) by házel před předávkou — model ho nepočítá, konzervativně
                //   vyřadit jako sběrače volného míče a RS (F1); třetí kontrola 25.12., N2
                if (!activationRolls(state.getPlayer(carrier))) tryPicker(state.getPlayer(carrier));
            } else {
                state.forEachOnPitch(side, [&](const Player& p) {
                    if (p.id == t || p.id == r || !freshPlayer(p) || p.hasSkill(SkillName::NoHands) ||
                        p.hasSkill(SkillName::BallAndChain) || activationRolls(p)) return;
                    if (p.position.distanceTo(ballSq) > budgetOf(p)) return;
                    tryPicker(p);
                });
            }
        }
    }
    // přesně se přepočítávají jen dovolené kombinace (čtvrtá kontrola 25.12.): nedovolený kandidát s vysokým přibližným
    //   odhadem by obsadil místo mezi třemi nejlepšími, `chainChance` ho vynuluje a dovolený sběrač dál by se nepočítal
    cands.erase(std::remove_if(cands.begin(), cands.end(), [&](const Cand& c) { return !planEligible(state, c.plan); }),
                cands.end());
    if (cands.empty()) return best;
    std::sort(cands.begin(), cands.end(), [](const Cand& a, const Cand& b) { return a.approx > b.approx; });
    const int pairs = best.pairs;
    // přesně jen nejlepší tři (doběh se na desce s `via` obsazeným přepočítává — nejdražší část odhadu)
    std::map<std::tuple<int, int, int, int, int, bool>, std::map<int, Step>> exactCache;
    for (size_t i = 0; i < cands.size() && i < 3; ++i) {
        TtmChainPlan plan = cands[i].plan;
        chainChance(state, plan, exactCache[{plan.picker, plan.via.x, plan.via.y, plan.rs, plan.thrower, plan.rsActed}]);
        if (plan.p > best.p) best = plan;
    }
    best.pairs = pairs;
    return best;
}

double pickupAndRunChance(const GameState& state) {
    if (state.ball.isHeld || !state.ball.isOnPitch()) return 0.0;
    double best = 0.0;
    const Vec start = startVec(state);
    state.forEachOnPitch(state.activeTeam, [&](const Player& p) {
        if (!freshPlayer(p) || p.hasSkill(SkillName::NoHands) || p.hasSkill(SkillName::BallAndChain) ||
            activationRolls(p) || p.position.distanceTo(state.ball.position) > budgetOf(p)) return;
        AfterPickup ap = pickupPrefix(state, p.id, start);
        if (!ap.ok) return;
        const Player& w = ap.board.getPlayer(p.id);
        ap.v.apply(pathStep(endzoneRolls(ap.board, w, ap.budget), lonerFactor(w)));
        best = std::max(best, ap.v.sum());
    });
    return best;
}

double heldBallChance(const GameState& state) {
    if (!state.ball.isHeld) return 0.0;
    const Player& c = state.getPlayer(state.ball.carrierId);
    if (c.teamSide != state.activeTeam || !c.isOnPitch() || c.state != PlayerState::STANDING || !c.canAct()) return 0.0;
    const Vec start = startVec(state);
    // hod na aktivaci (Bone-head …) týmž modelem jako u vrhače (`ttmActivationChance`, AI ho nepřehazuje); zakořeněný
    //   se nehne (čtvrtá kontrola 25.12.: Bone-head nosič 0,833 × MC 0,700)
    const double actC = ttmActivationChance(state, c);
    const bool rootedC = c.rooted;
    // nosič sám
    Vec own = scaled(start, rootedC ? 0.0 : actC);
    own.apply(pathStep(endzoneRolls(state, c, budgetOf(c)), lonerFactor(c)));
    double best = own.sum();
    // předávka hráči, který nejednal (ř. 1676-1692), a jeho doběh
    if (state.getTeamState(c.teamSide).handOffUsedThisTurn) return best;
    state.forEachOnPitch(c.teamSide, [&](const Player& m) {
        if (m.id == c.id || !freshPlayer(m) || m.hasSkill(SkillName::NoHands)) return;
        if (std::abs(m.position.x - endzoneX(m.teamSide)) > budgetOf(m)) return;
        for (const Position& q : m.position.getAdjacent()) {
            if (!q.isOnPitch() || q.x == endzoneX(c.teamSide)) continue;
            if (q != c.position && state.getPlayerAtPosition(q)) continue;
            if (rootedC && q != c.position) continue;
            const PathRolls r = pathRolls(state, c, q, budgetOf(c), Position{-1, -1});
            if (r.success <= 0.0) continue;
            Vec v = scaled(start, actC);
            v.apply(pathStep(r, lonerFactor(c)));
            GameState board = state.clone();
            board.getPlayer(c.id).position = q;
            board.ball = BallState::carried(m.position, m.id);
            const Player& rb = board.getPlayer(m.id);
            v.apply(rollStep((7.0 - calculateCatchTarget(board, rb, 1)) / 6.0, rb.hasSkill(SkillName::Catch),
                             lonerFactor(rb)));
            v = scaled(v, rb.rooted ? 0.0 : ttmActivationChance(board, rb));   // příjemce běží vlastní akcí
            v.apply(pathStep(endzoneRolls(board, rb, budgetOf(rb)), lonerFactor(rb)));
            best = std::max(best, v.sum());
        }
    });
    return best;
}

static thread_local long g_p418b[kP418bCounters] = {};

void noteP418bDryRun(const TtmChainPlan& plan, bool ballLoose, double alternative) {
    if (plan.pairs <= 0) return;
    ++g_p418b[0];
    if (ballLoose) ++g_p418b[17];
    if (plan.p <= 0.0) return;
    ++g_p418b[1];
    g_p418b[16] += std::lround(plan.p * 1e6);
    if (plan.p <= alternative) return;
    ++g_p418b[2];
    g_p418b[12] += std::lround(plan.p * 1e6);
    g_p418b[13] += std::lround(plan.part[kTcPickup] * 1e6);
    g_p418b[14] += std::lround(plan.part[kTcCatch] * 1e6);
    g_p418b[15] += std::lround(plan.part[kTcLanding] * 1e6);
}

void takeP418b(long* out) {
    for (int i = 0; i < kP418bCounters; ++i) { out[i] = g_p418b[i]; g_p418b[i] = 0; }
}

} // namespace bb
