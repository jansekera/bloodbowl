// P418i-1d (kontrola 4, nález 1): výběr cíle bomby a odhad hodu (BombModel) ve vlastním překladu — v helpers.cpp
// měnil rozhodování GCC o inliningu ostatních funkcí téhož souboru (plán MCTS +20 % CPU i bez bombardýra).
// Rozhraní zůstává v helpers.h.
#include "bb/helpers.h"
#include "bb/pass_handler.h"
#include "bb/bomb_handler.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <memory>
#include <vector>

namespace bb {

namespace {
// Obsazení hřiště pro výběr cíle bomby: 26×15 polí × 9 dotazů by jinak každý procházel všechny hráče
// (getPlayerAtPosition). Při více hráčích na poli platí první, jako getPlayerAtPosition.
struct Occupancy {
    const Player* at[26][15] = {};
    explicit Occupancy(const GameState& state) {
        for (const auto& p : state.players)
            if (p.isOnPitch() && p.position.isOnPitch() && !at[p.position.x][p.position.y]) at[p.position.x][p.position.y] = &p;
    }
    const Player* operator()(Position q) const { return at[q.x][q.y]; }
};

// Šance, že hráč přesnou bombu nechytí, podle id — v jednom stavu se nemění (P418i-1c N4: řetěz BombModel volá
// povinný hod pro každého držitele znovu, každý by ji počítal přes zóny znovu).
struct CatchFailCache {
    bool done[GameState::PLAYERS_TOTAL + 1];
    double fail[GameState::PLAYERS_TOTAL + 1];
};

template <typename Lookup>
double bombValueWith(const GameState& state, const Lookup& playerAt, Position c, TeamSide mySide, bool& hitsUs,
                     CatchFailCache* cf = nullptr) {
    double v = 0.0;
    hitsUs = false;
    for (int dx = -1; dx <= 1; ++dx)
        for (int dy = -1; dy <= 1; ++dy) {
            const Position q{static_cast<int8_t>(c.x + dx), static_cast<int8_t>(c.y + dy)};
            if (!q.isOnPitch()) continue;
            const Player* p = playerAt(q);
            if (!p) continue;
            const bool centre = dx == 0 && dy == 0;
            const double hit = centre ? 1.0 : 0.5;
            // P351 (uživatel 8.12.: „cena pole se měří podle ceny hráče“, „cenu dej i našim - zasáhnout našeho
            //   cenného je horší“): zásah váží hodnota hráče ze soupisky, lineman 50 tis. = 1.
            const double cena = p->cost / 50.0;
            if (p->teamSide == mySide) { hitsUs = true; v -= 2.0 * hit * cena; continue; }
            double w = (p->state == PlayerState::STANDING ? 1.0 : 0.3) * cena;
            if (centre && canCatchBomb(*p)) {
                // přesná bomba: chytá s +1 (Diving Catch platí); Catch přehodí neúspěch
                if (cf && cf->done[p->id]) {
                    w *= cf->fail[p->id];
                } else {
                    double fail = (calculateCatchTarget(state, *p, 1, true) - 1) / 6.0;
                    if (p->hasSkill(SkillName::Catch)) fail *= fail;
                    if (cf) { cf->done[p->id] = true; cf->fail[p->id] = fail; }
                    w *= fail;
                }
            }
            v += hit * w;
        }
    return v;
}

// ─── P418i-1 (uživatel 24.12.2026 „2 ano“): očekávaná hodnota hodu bombou pro výběr cíle AI ───────────────────────
// Měřeno P418i: turnover po bombě ~32-36 %, z toho fumble 57-66 % (bombař stojí mezi našimi, výbuch v jeho poli srazí
// ~2,4 našich); dřív se hodnotilo jen 3×3 kolem cíle. Hodnota hodu (jednotky bombValueWith: soupeř +cena, náš −2×cena):
//   EV = (1 − pZach) · [pPřesný·L(cíl, přesná) + pNepřesný·Σ W3(o)·L(cíl+o) + pFumble·Výbuch(pole házeče)]
//        + pZach·Řetěz(zachycující)
//   L(q) = pChytí(hráč v q)·Řetěz(hráč v q) + (1 − pChytí)·Výbuch(q); W3 = rozložení 3× D8 rozptylu (ř. 7964-7966),
//   mimo hřiště 0 (ř. 7967-7968). Chytá kdokoli v poli dopadu, i náš (bomb_handler, ř. 7959-7963): přesná +1 a Diving
//   Catch, po rozptylu bez nich; Catch, Pro, týmový přehoz jen tým na tahu (catchRoll → attemptRoll).
//   Řetěz(h) = h hodí dál na pole chooseBombTarget(h, mustThrow) jako bomb_handler (fumble po přehozu, rozptyl), v poli
//   dopadu zase L a hod dál jde zachytit; nejvýš kMaxBombHops hodů dál (strop resolveru), pak bomba vybuchne v ruce držitele.
//   Týmový přehoz je jeden za tah: každá větev nese, zda ještě zbývá (Reroll, ThrowOdds [0]/[1]).
//   Aproximace: Pro se v řetězu nespotřebuje (jen proUsedThisTurn ze stavu), cíl hodu dál se bere ze stavu před hodem.
// Přehoz hodu jen na fumble (bomb_handler, P251): Pass 1, Pro ½ (+ ½·½ týmovým), týmový 1; Loner týmový ne.
// Zachycení: Catch přehodí, Safe Throw házeče ho zruší (ne proti Very Long Legs) — pass_handler rollInterception.
// PHP BombTarget::odhad.
struct Scatter3 {   // W3[dx+3][dy+3]: podíl z 8³ kombinací tří rozptylů
    double w[7][7] = {};
    Scatter3() {
        for (int a = 1; a <= 8; ++a)
            for (int b = 1; b <= 8; ++b)
                for (int c = 1; c <= 8; ++c) {
                    const Position s1 = scatterDirection(a), s2 = scatterDirection(b), s3 = scatterDirection(c);
                    w[s1.x + s2.x + s3.x + 3][s1.y + s2.y + s3.y + 3] += 1.0 / 512.0;
                }
    }
};
const Scatter3& scatter3() {
    static const Scatter3 t;
    return t;
}

// Přehoz nepovedeného hodu (engineRerollProTeam, attemptRoll) rozdělený podle toho, zda se spotřeboval týmový přehoz:
// sn/su = přehoz proběhne (nová kostka) bez / se spotřebou týmového, fn/fu = neproběhne bez / se spotřebou.
// Skill zdarma (Pass, Catch) vždy; Pro (nepoužitý v tahu) na 4+, když padne 1-3, týmový přehoz přehodí hod Pro
// (Loner 4+); jinak týmový přehoz (Loner 4+). `teamOk` = týmový přehoz smí a je k dispozici (větev řetězu).
struct Reroll { double sn = 0.0, su = 0.0, fn = 0.0, fu = 0.0; };
Reroll rerollLadder(const Player& p, bool skillFree, bool teamOk) {
    if (skillFree) return {1.0, 0.0, 0.0, 0.0};
    const double loner = p.hasSkill(SkillName::Loner) ? 0.5 : 1.0;
    if (p.hasSkill(SkillName::Pro) && !p.proUsedThisTurn)
        return teamOk ? Reroll{0.5, 0.5 * loner * 0.5, 0.0, 0.5 * (1.0 - loner * 0.5)} : Reroll{0.5, 0.0, 0.5, 0.0};
    return teamOk ? Reroll{0.0, loner, 0.0, 1.0 - loner} : Reroll{0.0, 0.0, 1.0, 0.0};
}

// Výsledky hodu bombou (bomb_handler throwBombFrom): fumble = kostka 1 nebo kostka + mods ≤ 1, přehazuje se jen
// fumble (Pass, Pro, týmový; Loner týmový ne); Hail Mary nikdy přesná (ř. 8167-8168). [0] = týmový přehoz zůstal,
// [1] = spotřeboval se.
struct ThrowOdds { double acc[2] = {}, inacc[2] = {}, fum[2] = {}; };
ThrowOdds throwOdds(const Player& t, const PassLegality& leg, int mods, bool teamOk) {
    const int need = leg.hailMary ? 2 : agilityRollTarget(t.stats.agility, mods);
    int nF = 0, nA = 0;
    for (int r = 1; r <= 6; ++r) {
        if (isThrowFumble(r, mods)) ++nF;
        else if (!leg.hailMary && r >= need) ++nA;
    }
    const double pF = nF / 6.0, pA = nA / 6.0, pI = 1.0 - pF - pA;
    const Reroll l = rerollLadder(t, t.hasSkill(SkillName::Pass), teamOk && !t.hasSkill(SkillName::Loner));
    ThrowOdds o;
    o.acc[0] = pA + pF * l.sn * pA;
    o.acc[1] = pF * l.su * pA;
    o.inacc[0] = pI + pF * l.sn * pI;
    o.inacc[1] = pF * l.su * pI;
    o.fum[0] = pF * (l.fn + l.sn * pF);
    o.fum[1] = pF * (l.fu + l.su * pF);
    return o;
}

// Hloubka řetězu = strop resolveru (P418i-1c, kontrola 3 N1): hod dál s pořadím > kMaxBombHops vybuchne v ruce
// držitele (bomb_handler rethrowBomb), model totéž v chain. Dřív zkrácení na 8 bez stropu (|z| > 3 na 7400 cílech
// kontroly 2: hloubka 1 → 779, 4 → 54, 8 → 27) nechalo poslední hod proběhnout a vybuchnout v dopadu.
// Povinný hod chycené bomby (chooseBombTarget mustThrow, bomb_handler rethrowBomb). `cf` sdílí šance na chycení mezi
// voláními v témže stavu (řetěz BombModel), výsledek je týž.
BombChoice mustThrowTarget(const GameState& state, const Occupancy& occ, const Player& thrower, CatchFailCache* cf) {
    const TeamSide side = thrower.teamSide;
    // hodit se musí: nejvyšší cena ze všech legálních polí, při shodě nejdál od našich (vzdálenost jen při shodě)
    BombChoice best;
    best.value = -1e9;
    int bestFar = -1;
    for (int x = 0; x < 26; ++x)
        for (int y = 0; y < 15; ++y) {
            const Position c{static_cast<int8_t>(x), static_cast<int8_t>(y)};
            if (c == thrower.position) continue;
            const PassLegality leg = passTargetLegal(state, thrower, c);
            if (!leg.legal) continue;
            bool hitsUs = false;
            const double v = bombValueWith(state, occ, c, side, hitsUs, cf);
            if (v < best.value) continue;
            int far = 99;
            state.forEachOnPitch(side, [&](const Player& p) { far = std::min(far, p.position.distanceTo(c)); });
            if (v > best.value || far > bestFar) { best = {c, v, leg.hailMary}; bestFar = far; }
        }
    return best;
}

constexpr int kBombChainDepth = kMaxBombHops;
struct BombOut { double v = 0.0, to = 0.0; };
// Mezipaměti BombModel (~150 kB): mimo zásobník (P418i-1c N3), jedna na vlákno a znovu použitá — vymažou se jen
// příznaky „spočteno“. Volání se nevnořují (řetěz volá jen povinný hod mustThrowTarget, ten model nepoužívá);
// kdyby přesto, vnořený model dostane vlastní mezipaměť na haldě (BombModel::lease).
struct BombCache {
    bool busy = false;
    bool explodeDone[26][15];
    BombOut explode[26][15];
    bool scatterDone[kBombChainDepth + 2][2][26][15];
    BombOut scatter[kBombChainDepth + 2][2][26][15];
    bool chainDone[kBombChainDepth + 1][2][GameState::PLAYERS_TOTAL + 1];
    BombOut chain[kBombChainDepth + 1][2][GameState::PLAYERS_TOTAL + 1];
    bool targetDone[GameState::PLAYERS_TOTAL + 1];
    Position target[GameState::PLAYERS_TOTAL + 1];
    CatchFailCache catchFail;
    void clear() {
        std::memset(explodeDone, 0, sizeof explodeDone);
        std::memset(scatterDone, 0, sizeof scatterDone);
        std::memset(chainDone, 0, sizeof chainDone);
        std::memset(targetDone, 0, sizeof targetDone);
        std::memset(catchFail.done, 0, sizeof catchFail.done);
    }
};
class BombModel {
public:
    using Out = BombOut;
    BombModel(const GameState& state, const Occupancy& occ, TeamSide side)
        : state_(state), occ_(occ), side_(side), rr0_(state.getTeamState(state.activeTeam).canUseReroll()), c_(lease()) {
        c_.busy = true;
        c_.clear();
    }
    ~BombModel() { c_.busy = false; }
    BombModel(const BombModel&) = delete;
    BombModel& operator=(const BombModel&) = delete;

    BombThrowEstimate estimate(const Player& thrower, Position target, const PassLegality& leg) {
        BombThrowEstimate e;
        throwOut(thrower, target, leg, mods(thrower, leg), 0, rr0_, &e);
        return e;
    }

private:
    BombCache& lease() {
        thread_local std::unique_ptr<BombCache> slot;
        if (!slot) slot = std::make_unique<BombCache>();
        if (!slot->busy) return *slot;
        own_ = std::make_unique<BombCache>();
        return *own_;
    }
    // Týmový přehoz smí jen hráč týmu na tahu mimo výkop (teamRerollAllowed) a jen dokud ho větev nespotřebovala.
    bool teamOk(const Player& p, bool rr) const { return rr && teamRerollAllowed(state_, p); }
    // Modifikátory hodu házeče podle pásma (throwRollMods) — kandidáti se opakují v týchž pásmech, počítá se jednou.
    int mods(const Player& t, const PassLegality& leg) {
        if (leg.hailMary) return 0;
        if (t.id != modsFor_) { modsFor_ = t.id; for (bool& d : modsDone_) d = false; }
        const int b = static_cast<int>(leg.band);
        if (!modsDone_[b]) { modsDone_[b] = true; mods_[b] = throwRollMods(state_, t, leg.band); }
        return mods_[b];
    }
    // Výbuch v q (ř. 7968-7972): cíl vždy, sousední na 4+, i ležící; náš −2×cena, turnover = padne náš.
    Out explode(Position q) {
        Out& o = c_.explode[q.x][q.y];
        if (c_.explodeDone[q.x][q.y]) return o;
        c_.explodeDone[q.x][q.y] = true;
        o = Out{};
        bool ownCentre = false;
        int ownAdj = 0;
        for (int dx = -1; dx <= 1; ++dx)
            for (int dy = -1; dy <= 1; ++dy) {
                const Position r{static_cast<int8_t>(q.x + dx), static_cast<int8_t>(q.y + dy)};
                if (!r.isOnPitch()) continue;
                const Player* p = occ_(r);
                if (!p) continue;
                const bool centre = dx == 0 && dy == 0;
                const double hit = (centre ? 1.0 : 0.5) * p->cost / 50.0;
                if (p->teamSide == side_) {
                    o.v -= 2.0 * hit;
                    if (centre) ownCentre = true; else ++ownAdj;
                } else {
                    o.v += hit * (p->state == PlayerState::STANDING ? 1.0 : 0.3);
                }
            }
        o.to = ownCentre ? 1.0 : 1.0 - std::pow(0.5, ownAdj);
        return o;
    }
    // Dopad v q: hráč v poli chytá (bomb_handler catchRoll: +1 a Diving Catch jen u přesné; Catch, Pro, týmový
    // přehoz), chycená bomba jde dál (Řetěz) s tím, co z týmového přehozu zbylo. Za kBombChainDepth už jen výbuch.
    Out land(Position q, bool accurate, int depth, bool rr) {
        const Out ex = explode(q);
        const Player* c = occ_(q);
        if (!c || !canCatchBomb(*c) || depth > kBombChainDepth) return ex;
        const double p = (7 - calculateCatchTarget(state_, *c, accurate ? 1 : 0, accurate)) / 6.0;
        const Reroll l = rerollLadder(*c, c->hasSkill(SkillName::Catch), teamOk(*c, rr));
        const double caught0 = p + (1.0 - p) * l.sn * p, caught1 = (1.0 - p) * l.su * p;
        const double drop = 1.0 - caught0 - caught1;
        const Out a = chain(*c, depth, rr);
        const Out b = caught1 > 0.0 ? chain(*c, depth, false) : Out{};
        return {caught0 * a.v + caught1 * b.v + drop * ex.v, caught0 * a.to + caught1 * b.to + drop * ex.to};
    }
    Out landScatter(Position q, int depth, bool rr) {
        bool& done = c_.scatterDone[depth][rr][q.x][q.y];
        if (!done) { done = true; c_.scatter[depth][rr][q.x][q.y] = land(q, false, depth, rr); }
        return c_.scatter[depth][rr][q.x][q.y];
    }
    // Hod (bomb_handler throwBombFrom) z pole hráče `t` na `target`, `depth` = kolikátý hod v řetězu (0 = první),
    // `rr` = týmový přehoz ještě k dispozici. Zachycení před hodem (Catch přehodí, Safe Throw zruší, ne proti Very Long
    // Legs; Hail Mary zachytit nejde); fumble vybuchne u házeče; dopad přesný / po rozptylu (land). `e` (jen první hod)
    // dostane složky.
    Out throwOut(const Player& t, Position target, const PassLegality& leg, int mods, int depth, bool rr,
                 BombThrowEstimate* e) {
        const ThrowOdds o = throwOdds(t, leg, mods, teamOk(t, rr));
        double pInt = 0.0;
        Out chainInt;
        if (!leg.hailMary && depth <= kBombChainDepth) {
            const int id = pickInterceptor(state_, t, target);
            if (id >= 0) {
                const Player& ip = state_.getPlayer(id);
                if (shouldInterceptBomb(state_, ip.teamSide, target)) {
                    double p = (7 - interceptionTarget(state_, ip)) / 6.0;
                    if (ip.hasSkill(SkillName::Catch)) p = 1.0 - (1.0 - p) * (1.0 - p);
                    if (t.hasSkill(SkillName::SafeThrow) && !ip.hasSkill(SkillName::VeryLongLegs))
                        p *= 1.0 - (7 - agilityRollTarget(t.stats.agility, 0)) / 6.0;
                    pInt = p;
                    chainInt = chain(ip, depth, rr);
                }
            }
        }
        Out sc[2];
        const Scatter3& w3 = scatter3();
        const bool split = o.acc[1] + o.inacc[1] > 0.0;   // větev se spotřebovaným přehozem existuje
        for (int dx = -3; dx <= 3; ++dx)
            for (int dy = -3; dy <= 3; ++dy) {
                const Position q{static_cast<int8_t>(target.x + dx), static_cast<int8_t>(target.y + dy)};
                if (!q.isOnPitch()) continue;
                const double w = w3.w[dx + 3][dy + 3];
                const Out l0 = landScatter(q, depth, rr);
                sc[0].v += w * l0.v;
                sc[0].to += w * l0.to;
                if (split) {
                    const Out l1 = landScatter(q, depth, false);
                    sc[1].v += w * l1.v;
                    sc[1].to += w * l1.to;
                }
            }
        const Out acc0 = land(target, true, depth, rr), acc1 = split ? land(target, true, depth, false) : Out{};
        const Out fum = explode(t.position);
        const double go = 1.0 - pInt, pFum = o.fum[0] + o.fum[1];
        const double evAcc = o.acc[0] * acc0.v + o.acc[1] * acc1.v, evSc = o.inacc[0] * sc[0].v + o.inacc[1] * sc[1].v;
        Out r;
        r.v = go * (evAcc + evSc + pFum * fum.v) + pInt * chainInt.v;
        r.to = go * (o.acc[0] * acc0.to + o.acc[1] * acc1.to + o.inacc[0] * sc[0].to + o.inacc[1] * sc[1].to +
                     pFum * fum.to) + pInt * chainInt.to;
        if (e) {
            e->pAccurate = o.acc[0] + o.acc[1];
            e->pInaccurate = o.inacc[0] + o.inacc[1];
            e->pFumble = pFum;
            e->pIntercept = pInt;
            e->evAccurate = go * evAcc;
            e->evScatter = go * evSc;
            e->evFumble = go * pFum * fum.v;
            e->evIntercept = pInt * chainInt.v;
            e->ev = r.v;
            e->pTurnover = r.to;
        }
        return r;
    }
    // Řetěz: držitel hodí dál (bomb_handler rethrowBomb → chooseBombTarget mustThrow) — hod o úroveň hlouběji.
    // Cíl hodu dál závisí jen na držiteli (stav před hodem) ⇒ počítá se jednou na hráče.
    Out chain(const Player& h, int depth, bool rr) {
        if (c_.chainDone[depth][rr][h.id]) return c_.chain[depth][rr][h.id];
        c_.chainDone[depth][rr][h.id] = true;
        if (depth + 1 > kMaxBombHops) return c_.chain[depth][rr][h.id] = explode(h.position);   // strop resolveru
        if (!c_.targetDone[h.id]) { c_.targetDone[h.id] = true; c_.target[h.id] = mustThrowTarget(state_, occ_, h, &c_.catchFail).pos; }
        const Position t = c_.target[h.id];
        if (!t.isOnPitch()) return c_.chain[depth][rr][h.id] = explode(h.position);
        const PassLegality leg = passTargetLegal(state_, h, t);
        const Out o = throwOut(h, t, leg, leg.hailMary ? 0 : throwRollMods(state_, h, leg.band), depth + 1, rr, nullptr);
        return c_.chain[depth][rr][h.id] = o;
    }

    const GameState& state_;
    const Occupancy& occ_;
    TeamSide side_;
    bool rr0_;
    int modsFor_ = -1;
    bool modsDone_[4] = {};
    int mods_[4] = {};
    std::unique_ptr<BombCache> own_;   // jen při vnoření (lease)
    BombCache& c_;
};

constexpr double kBombEvTie = 1e-9;
thread_local long g_bombEv[8] = {};   // P418i-1: [volání AI, starý hod, nový hod, zamítnuto, z toho fumble, rozptyl, řetěz, jiný cíl]

}  // namespace

double bombSquareValue(const GameState& state, Position c, TeamSide mySide, bool& hitsUs) {
    return bombValueWith(state, [&](Position q) { return state.getPlayerAtPosition(q); }, c, mySide, hitsUs);
}

std::vector<Position> bombRethrowCandidates(const GameState& state, const Player& holder, int maxN) {
    struct Cand { double v; int far; Position p; };
    std::vector<Cand> all;
    const Occupancy occ(state);
    for (int x = 0; x < 26; ++x)
        for (int y = 0; y < 15; ++y) {
            const Position c{static_cast<int8_t>(x), static_cast<int8_t>(y)};
            if (c == holder.position || !passTargetLegal(state, holder, c).legal) continue;
            bool hitsUs = false;
            const double v = bombValueWith(state, occ, c, holder.teamSide, hitsUs);
            int far = 99;
            state.forEachOnPitch(holder.teamSide, [&](const Player& p) { far = std::min(far, p.position.distanceTo(c)); });
            all.push_back({v, far, c});
        }
    // stabilní řazení zachová pořadí x, y při úplné shodě — jako průchod v chooseBombTarget
    std::stable_sort(all.begin(), all.end(), [](const Cand& a, const Cand& b) {
        return a.v != b.v ? a.v > b.v : a.far > b.far;
    });
    std::vector<Position> out;
    for (const Cand& c : all) {
        if (static_cast<int>(out.size()) >= maxN) break;
        out.push_back(c.p);
    }
    return out;
}

bool shouldInterceptBomb(const GameState& state, TeamSide interceptorSide, Position target) {
    return sideHasPlayerWithin(state, interceptorSide, target, 1, false);
}

BombChoice chooseBombTarget(const GameState& state, const Player& thrower, bool mustThrow) {
    const Occupancy occ(state);
    const TeamSide side = thrower.teamSide;
    // P418i-1d (kontrola 4, nález 7): házeč mimo hřiště (rezervy mají pozici (0,0)) nemá odkud hodit — jako PHP null
    if (!thrower.isOnPitch() || !thrower.position.isOnPitch()) return {};
    if (mustThrow) return mustThrowTarget(state, occ, thrower, nullptr);
    // AI: kandidát = pole s cenou ≥ 1 v dosahu výbuchu soupeře, bez našeho ve výbuchu (prázdné pole 0, naši jen ubírají).
    // ZMĚNĚNO 24.12.2026 (P418i-1, uživatel „2 ano“) — dřív vyhrál kandidát s nejvyšší cenou cíle bez ohledu na fumble,
    //   rozptyl a chycení (turnover ~32-36 %, z toho fumble 57-66 %). Teď mezi kandidáty nejvyšší očekávaná hodnota
    //   hodu (BombModel::estimate) a hází se, jen když je kladná; jinak bez cíle ⇒ makro BOMB se nenabídne.
    bool nearEnemy[26][15] = {};
    state.forEachOnPitch(opponent(side), [&](const Player& e) {
        for (int dx = -1; dx <= 1; ++dx)
            for (int dy = -1; dy <= 1; ++dy) {
                const Position q{static_cast<int8_t>(e.position.x + dx), static_cast<int8_t>(e.position.y + dy)};
                if (q.isOnPitch()) nearEnemy[q.x][q.y] = true;
            }
    });
    BombChoice best[2], old[2];    // [0] pravítko, [1] Hail Mary; old = dřívější volba (jen pro čítač P418i-1)
    BombThrowEstimate oldEst[2];
    BombModel model(state, occ, side);
    for (int x = 0; x < 26; ++x)
        for (int y = 0; y < 15; ++y) {
            if (!nearEnemy[x][y]) continue;
            const Position c{static_cast<int8_t>(x), static_cast<int8_t>(y)};
            if (c == thrower.position) continue;
            const PassLegality leg = passTargetLegal(state, thrower, c);
            if (!leg.legal) continue;
            bool hitsUs = false;
            const double v = bombValueWith(state, occ, c, side, hitsUs);
            if (hitsUs || v <= 0.999) continue;
            if (leg.hailMary && sideHasPlayerWithin(state, side, c, 4, false)) continue;
            const BombThrowEstimate e = model.estimate(thrower, c, leg);
            const int k = leg.hailMary ? 1 : 0;
            if (v > std::max(0.999, old[k].value)) { old[k] = {c, v, leg.hailMary, e.ev}; oldEst[k] = e; }
            // shoda EV na kBombEvTie ⇒ první pole v pořadí x, y (PHP totéž) — výsledek nezávisí na zaokrouhlení
            if (e.ev > std::max(0.0, best[k].ev) + kBombEvTie) best[k] = {c, v, leg.hailMary, e.ev};
        }
    // Hail Mary jen bez kandidáta na pravítku (jako před P418i-1): pravítkový kandidát se zápornou EV Hail Mary nepustí.
    const int ko = old[0].pos.x >= 0 ? 0 : 1, kn = ko;
    g_bombEv[0]++;
    if (old[ko].pos.x >= 0) g_bombEv[1]++;
    if (best[kn].pos.x >= 0) g_bombEv[2]++;
    if (old[ko].pos.x >= 0 && best[kn].pos.x < 0) {   // zamítnuto: proč = nejzápornější složka u dřívějšího cíle
        const BombThrowEstimate& e = oldEst[ko];
        const double chain = e.evIntercept;
        g_bombEv[3]++;
        g_bombEv[e.evFumble <= std::min(e.evScatter, chain) ? 4 : e.evScatter <= chain ? 5 : 6]++;
    } else if (old[ko].pos.x >= 0 && best[kn].pos != old[ko].pos) {
        g_bombEv[7]++;
    }
    return best[kn].pos.x >= 0 ? best[kn] : BombChoice{};
}

BombThrowEstimate estimateBombThrow(const GameState& state, const Player& thrower, Position target) {
    // mimo hřiště (i {-1,-1} = „bez cíle“) není cíl: passTargetLegal hlídá jen vzdálenost a model by četl mimo pole;
    // házeč mimo hřiště (P418i-1c N5) samé nuly, jako PHP BombTarget::odhad
    if (!target.isOnPitch() || !thrower.isOnPitch() || !thrower.position.isOnPitch()) return {};
    const PassLegality leg = passTargetLegal(state, thrower, target);
    if (!leg.legal || target == thrower.position) return {};
    const Occupancy occ(state);
    BombModel model(state, occ, thrower.teamSide);
    return model.estimate(thrower, target, leg);
}

void takeBombEvCounters(long out[8]) {
    for (int i = 0; i < 8; ++i) { out[i] = g_bombEv[i]; g_bombEv[i] = 0; }
}

}  // namespace bb
