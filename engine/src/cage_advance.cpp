#include "bb/cage_advance.h"
#include "bb/turn_planner.h"
#include "bb/helpers.h"
#include "bb/turn_plan_record.h"
#include "bb/pathfinder.h"
#include "bb/macro_actions.h"
#include <optional>
#include <algorithm>
#include <functional>
#include <map>
#include <cmath>
#include <climits>

namespace bb {

// zbývající tahy týmu v poločase včetně tohoto — jedna definice (rezerva, chybějící pole, stihnutelnost TD, N3b, tempo;
// review 29.11.2026)
int turnsLeftInclOf(const GameState& state, TeamSide side) {
    return std::clamp(9 - static_cast<int>(state.getTeamState(side).turnNumber), 0, CageAdvancePlanner::MAX_HALF_TURNS);
}


namespace {

int endzoneX(TeamSide side) {
    return (side == TeamSide::HOME) ? 25 : 0;
}

int forwardDx(TeamSide side) {
    return (side == TeamSide::HOME) ? 1 : -1;
}

static bool isReservedId(int id, const std::vector<int>& reserved) {
    return std::find(reserved.begin(), reserved.end(), id) != reserved.end();
}

int distToEndzone(Position pos, TeamSide side) {
    return std::abs(pos.x - endzoneX(side));
}

// How much of the cage would end the turn inside an opponent's tackle zone if
// the carrier stepped `step` squares forward. A marked corner is not merely a
// weaker corner: the opponent blocks it out and the cage opens, which is why
// the standing rule (user, since 2026-08-04 "release the marked corners"; and
// bbtactics "Cage Basics": none of the five may end the turn in a tackle zone)
// treats it as no corner at all.
//
// The carrier counts double. Measured 2026-08-11 on the replay corpus: he ends
// marked in 40% of our advance turns against 11% for the occupied corners, so
// he is the bigger hole by a wide margin -- which was the opposite of what the
// code review predicted.
int cageExposure(const GameState& state, const Player& carrier, int step) {
    const int dx = forwardDx(carrier.teamSide);
    Position dest{static_cast<int8_t>(carrier.position.x + dx * step),
                  carrier.position.y};
    if (!dest.isOnPitch()) return 99;
    int e = 2 * countTacklezones(state, dest, carrier.teamSide);
    for (int sx : {dx, -dx}) {
        for (int sy : {-1, 1}) {
            Position slot{static_cast<int8_t>(dest.x + sx),
                          static_cast<int8_t>(dest.y + sy)};
            if (slot.isOnPitch()) {
                e += countTacklezones(state, slot, carrier.teamSide);
            }
        }
    }
    return e;
}

} // anonymous namespace

// See the header for why this is not a planner member any more (K9b, 08-18).
int corridorResistance(const GameState& state, const Player& carrier,
                       TeamSide mySide) {
    const int dx = forwardDx(mySide);
    int n = 0;
    state.forEachOnPitch(opponent(mySide), [&](const Player& p) {
        if (p.state != PlayerState::STANDING) return;
        int ahead = (p.position.x - carrier.position.x) * dx;
        if (ahead < 1 || ahead > CageAdvancePlanner::CORRIDOR_DEPTH) return;
        if (std::abs(p.position.y - carrier.position.y) >
            CageAdvancePlanner::CORRIDOR_HALF_WIDTH) return;
        ++n;
    });
    return n;
}

int corridorStrength(const GameState& state, const Player& carrier,
                     TeamSide mySide) {
    const int dx = forwardDx(mySide);
    int st = 0;
    state.forEachOnPitch(opponent(mySide), [&](const Player& p) {
        if (p.state != PlayerState::STANDING) return;
        int ahead = (p.position.x - carrier.position.x) * dx;
        if (ahead < 1 || ahead > CageAdvancePlanner::CORRIDOR_DEPTH) return;
        if (std::abs(p.position.y - carrier.position.y) >
            CageAdvancePlanner::CORRIDOR_HALF_WIDTH) return;
        st += p.stats.strength;
    });
    return st;
}

TempoSnapshot tempoSnapshot(const GameState& state, const Player& carrier,
                            TeamSide mySide) {
    TempoSnapshot t;
    const int ezX = (mySide == TeamSide::HOME) ? 25 : 0;
    const int dist = std::abs(carrier.position.x - ezX);
    const int turnsLeft = turnsLeftInclOf(state, mySide);
    const int usable = std::max(1, turnsLeft - CageAdvancePlanner::RESERVE_TURNS);

    t.distToEndzone = static_cast<int8_t>(std::min(dist, 127));
    t.turnsLeft = static_cast<int8_t>(turnsLeft);
    t.required = static_cast<float>(dist) / static_cast<float>(usable);

    const int resistance = corridorResistance(state, carrier, mySide);
    const int penalty = std::min(2, (resistance + 1) / 2);
    t.achievable = static_cast<float>(
        static_cast<int>(carrier.movementRemaining) +
        CageAdvancePlanner::CARRIER_GFI_MAX - penalty);
    return t;
}

CageSnapshot cageSnapshot(const GameState& state, const Player& carrier,
                          TeamSide mySide) {
    CageSnapshot c;
    const int dx = forwardDx(mySide);
    c.corners = c.cornersMarked = 0;
    c.orthoOccupied = c.orthoOurs = 0;
    c.aheadOccupied = c.aheadOurs = 0;

    // Rohy: 4 diagonály. Roh drží jen NÁŠ STOJÍCÍ hráč -- ležící tělo klec
    // nekryje a soupeřovo tělo tam vůbec nemá co dělat.
    for (int sx : {-1, 1}) {
        for (int sy : {-1, 1}) {
            Position slot{static_cast<int8_t>(carrier.position.x + sx),
                          static_cast<int8_t>(carrier.position.y + sy)};
            if (!slot.isOnPitch()) continue;
            const Player* p = state.getPlayerAtPosition(slot);
            if (!p || p->teamSide != mySide ||
                p->state != PlayerState::STANDING) continue;
            ++c.corners;
            if (countTacklezones(state, slot, mySide) > 0) ++c.cornersMarked;
        }
    }

    // Ortogonály MAJÍ být prázdné (11.08.). Tady se počítá KDOKOLI, protože
    // munici pro chain push dělá tělo, ne jeho dres -- a zvlášť se vede,
    // kolik z toho jsme my, protože to je ta vada, kterou 26.08. našel M11.
    for (auto d : {std::pair<int, int>{dx, 0}, {-dx, 0}, {0, -1}, {0, 1}}) {
        Position slot{static_cast<int8_t>(carrier.position.x + d.first),
                      static_cast<int8_t>(carrier.position.y + d.second)};
        if (!slot.isOnPitch()) continue;
        const Player* p = state.getPlayerAtPosition(slot);
        if (!p) continue;
        ++c.orthoOccupied;
        const bool ours = (p->teamSide == mySide);
        if (ours) ++c.orthoOurs;
        if (d.first == dx && d.second == 0) {
            c.aheadOccupied = 1;
            c.aheadOurs = ours ? 1 : 0;
        }
    }

    c.carrierTz = static_cast<int8_t>(
        countTacklezones(state, carrier.position, mySide));
    return c;
}

double riskEdge(const GameState& state, const Player& carrier) {
    // rezerva platí jen tam, kde ji plánovač bere v úvahu (kFeatSlackSafety) — jedna definice (review P232 nález 11)
    return cageFeatureOn(kFeatSlackSafety) && teamHasTimeSlack(state, carrier) ? kSafeBlitzThreat : kRiskEdgeNoSlack;
}

bool teamHasTimeSlack(const GameState& state, const Player& carrier, int* needOut, int* paceOut) {
    const TeamSide side = carrier.teamSide;
    std::vector<int> mas;
    state.forEachOnPitch(side, [&](const Player& p) {
        if (p.id != carrier.id && p.state == PlayerState::STANDING && CageAdvancePlanner::eligibleCornerPlayer(p)) {
            mas.push_back(p.stats.movement);
        }
    });
    std::sort(mas.begin(), mas.end());
    const int ma = std::max(1, static_cast<int>(carrier.stats.movement));
    const int mateMa = mas.empty() ? ma : mas[mas.size() / 2];
    const int pace = std::max(1, std::min(ma, mateMa) / 2);
    const int rest = distToEndzone(carrier.position, side) - (ma + 2);
    const int need = (rest > 0 ? (rest + pace - 1) / pace : 0) + 1;
    const int turnsLeftIncl = turnsLeftInclOf(state, side);
    if (needOut) *needOut = need;
    if (paceOut) *paceOut = pace;
    return need <= turnsLeftIncl - 2;
}

int missingSquares(const GameState& state, const Player& carrier) {
    int need = 0, pace = 0;
    teamHasTimeSlack(state, carrier, &need, &pace);
    const int turnsLeftIncl = turnsLeftInclOf(state, carrier.teamSide);
    const int ma = std::max(1, static_cast<int>(carrier.stats.movement));
    const int rest = distToEndzone(carrier.position, carrier.teamSide) - (ma + 2);
    return std::max(0, rest - pace * std::max(0, turnsLeftIncl - 1));
}

bool tdStillReachable(const GameState& state, const Player& carrier) {
    const TeamSide side = carrier.teamSide;
    std::vector<int> mas;
    state.forEachOnPitch(side, [&](const Player& p) {
        if (p.id != carrier.id && p.state == PlayerState::STANDING && CageAdvancePlanner::eligibleCornerPlayer(p))
            mas.push_back(p.stats.movement);
    });
    std::sort(mas.begin(), mas.end());
    const int ma = std::max(1, static_cast<int>(carrier.stats.movement));
    const int mateMa = mas.empty() ? ma : mas[mas.size() / 2];
    const int turnsLeftIncl = turnsLeftInclOf(state, side);
    if (turnsLeftIncl <= 0) return false;
    // nejvýš: klec tempem pohybu rohů po všechny tahy kromě posledního, v posledním doběh nosiče (MA + 2 GFI)
    return distToEndzone(carrier.position, side) <= std::min(ma, mateMa) * (turnsLeftIncl - 1) + ma + 2;
}

double forwardRiskEdge(const GameState& state, const Player& carrier) {
    return std::min(kForwardEdgeMax, kRiskEdgeNoSlack + kForwardEdgePerSquare * missingSquares(state, carrier));
}

int blitzReachOf(const Player& o) {
    if (o.state != PlayerState::STANDING && o.state != PlayerState::PRONE) return -1;
    int ma = o.stats.movement;
    // OPRAVENO 4.12.2026 (uživatel: „změň to podle php“) — tady bylo `if (ma < 3) return -1` (vstávání na hod se
    //   nepočítalo). Ř. 690-695: s MA < 3 vstane na 4+ a „may not move further squares unless he Goes For It“ ⇒
    //   nejhorší odpověď počítá vstání a 2 GFI. Parita s PHP `LearningAICoach::dosahSoupere`.
    if (o.state == PlayerState::PRONE && !o.hasSkill(SkillName::JumpUp)) ma = std::max(0, ma - 3);
    return ma + 2 - 1;                                                 // jedno pole stojí rána
}

bool anyOpponentReaches(const GameState& state, TeamSide mySide, Position sq) {
    bool reach = false;
    state.forEachOnPitch(opponent(mySide), [&](const Player& o) {
        if (reach) return;
        const int r = blitzReachOf(o);
        if (r >= 0 && o.position.distanceTo(sq) - 1 <= r) reach = true;
    });
    return reach;
}

// Jedna rána na nosiče (blitz / blok) nejlepším soupeřem, který může jednat. `cannotAct` = soupeři,
// kteří už v tomto tahu jednali (zablokovali roh) — ti na nosiče jít nemohou, ale stojí dál a
// asistují. Bez P228 jediná hrozba.
//   N24: rána jednoho soupeře `id` (nejlepší pole kolem nosiče) — hitByOpponent; singleHitThreat bere nejhoršího.
//   `sim` = kopie `state`, soupeř se v ní dočasně staví na pole kolem nosiče a vrací zpět.
static double hitByOpponent(GameState& sim, const GameState& state, const Player& carrier, int id,
                            const std::vector<Position>& around, double stopAbove) {
    auto downChance = [](int dice) {
        if (dice >= 3) return 0.70;
        if (dice == 2) return 0.55;
        if (dice == 1) return 0.33;
        if (dice == -2) return 0.11;
        return 0.04;
    };
    const bool crowdOn = extraFeatureOn(kN4aCrowdThreat);
    const bool standFirm = carrier.hasSkill(SkillName::StandFirm);
    double worst = 0.0;
    Player& o = sim.getPlayer(id);
    const PlayerState was = o.state;
    const int reach = blitzReachOf(o);
    if (reach < 0) return 0.0;
    const int ma = reach - 1;
    const Position home = o.position;
    if (home.distanceTo(carrier.position) - 1 > reach) return 0.0;
    const int8_t maWas = o.movementRemaining;
    const bool movedWas = o.hasMoved, actedWas = o.hasActed, sureFeetWas = o.sureFeetRerollUsedThisTurn;
    auto restore = [&] {
        o.position = home; o.state = was; o.movementRemaining = maWas; o.hasMoved = movedWas; o.hasActed = actedWas;
        o.sureFeetRerollUsedThisTurn = sureFeetWas;
    };
    // P395a (kontrola 23.12., nález 1): soupeř jde v SVÉM příštím tahu ⇒ Sure Feet má zase k dispozici (ř. 8541), jako
    //   `nextTurnSelf`; příznak z jeho minulého tahu by hrozbu podhodnotil.
    o.sureFeetRerollUsedThisTurn = false;
    o.state = PlayerState::STANDING;
    o.movementRemaining = static_cast<int8_t>(ma);
    o.hasMoved = false;
    o.hasActed = false;
    for (const Position& a : around) {
        double arrive;
        if (a == home) {
            arrive = 1.0;
        } else {
            if (sim.getPlayerAtPosition(a) || home.distanceTo(a) > reach) continue;
            // P349: čte se, nehledá (doktrína 3.9.; změřeno 8.12. na 409 stavech: čtené ≥ hledané všude, nad mez 0,15 jen 1,7 %)
            const double fail = readArrivalFail(sim, o, a, reach);
            if (fail < 0.0) continue;                              // nedojde
            arrive = 1.0 - fail;
        }
        o.position = a;
        const int dice = blockDiceCount(sim, o, sim.getPlayer(carrier.id));
        double hit = downChance(dice);
        // N4a: odtlačení do davu = míč pryč. Dav není volba útočníka, je POVINNÝ: nosič „must be pushed off the pitch
        // if there are no eligible empty squares on the pitch“ (ř. 650-651), a to i když je pole odtlačení obsazené
        // (řetěz platí jen tehdy, jsou-li VŠECHNA pole obsazená hráči, ř. 641-644, a žádné není mimo hřiště).
        // Juggernaut v blitzu (ř. 8190-8195): soupeři nesmí použít Fend, Stand Firm ani Wrestle a Both Down smí
        // útočník vzít jako Pushed ⇒ Stand Firm nosiče nepomůže. Block nosiče Juggernaut neruší, ale Both Down
        // může brát jako Pushed ⇒ u kraje odsun do davu i přes Block; mimo dav Block platí (uživatel 28.11.).
        const bool blitz = a != home;
        const bool jugg = blitz && o.hasSkill(SkillName::Juggernaut);
        if (crowdOn && !(standFirm && !jugg)) {
            Position three[3];
            const int onPitch = getPushbackSquares(a, carrier.position, three);
            if (onPitch < 3) {
                bool anyEmpty = false;
                for (int i = 0; i < onPitch; ++i) {
                    const Player* q = state.getPlayerAtPosition(three[i]);
                    if (!q || q->id == o.id) { anyEmpty = true; break; }   // útočníkovo domovské pole se uvolní
                }
                // Side Step (ř. 8470-8480): nosič volí pole odsunu sám a smí na kterékoli sousední, takže dav obejde —
                // ale jen když má vedle sebe aspoň jedno prázdné pole NA HŘIŠTI („may not use this skill if there are
                // no open squares on the pitch adjacent to this player“). Pole rány `a` je obsazené útočníkem,
                // jeho domovské pole je uvolněné (jen když útočník na `a` nestojí od začátku). Bez volného pole
                // platí běžný odsun ⇒ dav jako bez Side Step. Grab a Side Step se navzájem ruší (ř. 8151-8153,
                // block_handler.cpp:750) ⇒ útočník s Grabem Side Step nosiče vypíná.
                if (!anyEmpty && carrier.state == PlayerState::STANDING && carrier.hasSkill(SkillName::SideStep) &&
                    !o.hasSkill(SkillName::Grab)) {
                    for (const Position& q : around) {
                        if (q == a) continue;
                        const Player* qp = state.getPlayerAtPosition(q);
                        if (!qp || qp->id == o.id) { anyEmpty = true; break; }
                    }
                }
                if (!anyEmpty) {
                    // Block nosiče zachrání jen před Both Down; Wrestle útočníka ho přebije (oba na zem); Juggernaut Block
                    // neruší, jen Both Down smí vzít jako Pushed ⇒ tady (do davu) Block nepomůže.
                    const bool blockHolds = carrier.hasSkill(SkillName::Block) && !o.hasSkill(SkillName::Wrestle) && !jugg;
                    const double s = blockHolds ? 4.0 / 6.0 : 5.0 / 6.0;   // Pushed + Stumbles + Down (+ Both Down bez účinného Block)
                    const int n = std::max(1, std::abs(dice));
                    const double crowd = dice > 0 ? 1.0 - std::pow(1.0 - s, n) : std::pow(s, n);
                    hit = std::max(hit, crowd);
                }
            }
        }
        const double p = arrive * hit;
        o.position = home;
        if (p > worst) worst = p;
        if (worst > stopAbove) break;
    }
    restore();                                                    // soupeř zpět do stavu před výpočtem (sim sdílí singleHitThreat)
    return worst;
}

static std::vector<Position> squaresAround(const Player& carrier) {
    std::vector<Position> around;
    for (const Position& a : carrier.position.getAdjacent()) if (a.isOnPitch()) around.push_back(a);
    return around;
}

static double singleHitThreat(const GameState& state, const Player& carrier, double stopAbove,
                              const std::vector<int>& cannotAct) {
    if (!carrier.isOnPitch()) return 0.0;
    GameState sim = state.clone();
    const std::vector<Position> around = squaresAround(carrier);
    std::vector<int> oppIds;
    state.forEachOnPitch(opponent(carrier.teamSide), [&](const Player& o) {
        if (o.state == PlayerState::STANDING || o.state == PlayerState::PRONE) oppIds.push_back(o.id);
    });
    double worst = 0.0;
    for (int id : oppIds) {
        if (std::find(cannotAct.begin(), cannotAct.end(), id) != cannotAct.end()) continue;
        worst = std::max(worst, hitByOpponent(sim, state, carrier, id, around, stopAbove));
        if (worst > stopAbove) return worst;
    }
    return worst;
}

double opponentHitThreat(const GameState& state, const Player& carrier, int oppId) {
    if (!carrier.isOnPitch()) return 0.0;
    GameState sim = state.clone();
    return hitByOpponent(sim, state, carrier, oppId, squaresAround(carrier), 2.0);
}

void sortByCarrierDanger(const GameState& state, const Player& carrier, std::vector<int>& oppIds, bool dropHarmless) {
    const bool byDanger = extraFeatureOn(kN24MarkOnAdvance);           // vypnuto = dosavadní řazení podle vzdálenosti
    struct Key { double danger; int dist; int id; };
    std::vector<Key> keys;
    keys.reserve(oppIds.size());
    const bool needDanger = (byDanger && oppIds.size() > 1) || dropHarmless;
    std::optional<GameState> sim;
    if (needDanger && carrier.isOnPitch()) sim.emplace(state.clone());   // jedna kopie pro všechny (hitByOpponent vrací)
    const std::vector<Position> around = squaresAround(carrier);
    for (int id : oppIds) {
        const double d = sim ? hitByOpponent(*sim, state, carrier, id, around, 2.0) : 0.0;
        if (dropHarmless && d <= 0.0) continue;                          // ránu na nosiče dát nemůže
        keys.push_back({byDanger ? d : 0.0, static_cast<int>(state.getPlayer(id).position.distanceTo(carrier.position)), id});
    }
    std::sort(keys.begin(), keys.end(), [](const Key& a, const Key& b) {
        if (a.danger != b.danger) return a.danger > b.danger;
        return a.dist != b.dist ? a.dist < b.dist : a.id < b.id;
    });
    oppIds.clear();
    for (const Key& k : keys) oppIds.push_back(k.id);
}

// P228: výsledek bloku soupeře `att` na našeho hráče `corner`: odstraněn a soupeřův tah pokračuje
// (`removed`), nic se nestalo a pokračuje (`nothing`), nebo turnover soupeře (zbytek = 1 − obojí) — pak
// rána na nosiče nepřijde.
// OPRAVENO 27.10.2026 (review P228, nález 3): dřív se počítalo jen „odstraněn / neodstraněn“ a soupeřův
// tah šel dál vždy — Attacker Down a Both Down útočníka bez Block (oba turnover, pravidla ř. 366-371) se
// tvářily jako „roh drží, rána přijde“, Both Down bez Block útočníka dokonce jako „roh pryč, rána přijde“.
// Strany kostky (ř. pravidel Block): Attacker Down — turnover. Both Down — útočník s Wrestle položí oba
// bez turnoveru (ř. 8670-8677: „does not cause a turnover unless the active player was holding the
// ball“) ⇒ roh pryč; jinak útočník s Block stojí a roh padá, leda má Block (pak nic); útočník bez Block
// padá ⇒ turnover. 2× Pushed — odtlačen, leda Stand Firm (pak nic). Defender Stumbles — s Dodge (a útočník
// bez Tackle) jako Pushed, jinak sražen. Defender Down — sražen.
// Volí-li útočník (n kostek): roh pryč, je-li pryč na kterékoli; turnover, jen když jsou turnover všechny.
// Volí-li roh: turnover, je-li na kterékoli; roh pryč, jen když na všech.
struct CornerBlockOutcome { double removed; double nothing; };
static CornerBlockOutcome cornerBlockOutcome(const GameState& state, const Player& att, const Player& corner) {
    const bool sf = corner.hasSkill(SkillName::StandFirm);
    const bool dodges = corner.hasSkill(SkillName::Dodge) && !att.hasSkill(SkillName::Tackle);
    double r = 1.0 / 6.0, t = 1.0 / 6.0;                               // Defender Down · Attacker Down
    if (!sf) r += 2.0 / 6.0;                                           // Pushed
    if (!dodges || !sf) r += 1.0 / 6.0;                                // Stumbles: sražen, nebo odtlačen
    if (att.hasSkill(SkillName::Wrestle)) r += 1.0 / 6.0;              // Both Down
    else if (!att.hasSkill(SkillName::Block)) t += 1.0 / 6.0;
    else if (!corner.hasSkill(SkillName::Block)) r += 1.0 / 6.0;
    const int dice = blockDiceCount(state, att, corner);
    const int n = std::max(1, std::abs(dice));
    double R, T;
    if (dice > 0) { R = 1.0 - std::pow(1.0 - r, n); T = std::pow(t, n); }
    else { T = 1.0 - std::pow(1.0 - t, n); R = std::pow(r, n); }
    return {R, std::max(0.0, 1.0 - R - T)};
}

// ⭐ P228 ŠPINAVÝ ROH (uživatel 23.10.2026: „pokud nebude mít block na roh a následný blitz na balon —
//   tak může být roh špinavý — spočítej podle pravděpodobnosti nejhoršího soupeřova pohybu“; 23.10.:
//   „když jsou špinavé dva rohy — tak je stále jeden blitz na nosiče — jen pravděpodobnost sražení pak
//   může být vyšší“; schváleno 26.10. „1 ano“ s mezí kSafeBlitzThreat). Nejhorší odpověď soupeře v jeho
//   příštím tahu: bloky na naše hráče vedle nosiče, kteří stojí v jeho zóně (každý jiný blokař), a pak
//   JEDNA rána na nosiče hráčem, který ještě nejednal. Riziko = součet přes výsledky bloků (který roh
//   zmizel, který drží; turnover soupeře = rána nepřijde) × rána na desce bez odstraněných rohů. Soupeř
//   si vybere, které rohy napadne — bere se nejhorší volba. Čte se, nehledá: jen tento tah soupeře.
//   Napadají se nejvýš DVA rohy (uživatel: „když jsou špinavé dva rohy …“; review 27.10. nález 4: všech
//   2^k podmnožin až 8 sousedů stálo až 6561 výpočtů rány, test klece u zdi ×4 pomalejší). U dvou rohů se
//   zkusí obě pořadí výběru blokařů (review nález 11: hladově vybraný nejlepší pro první roh mohl být
//   jediný, kdo dosáhne na druhý).
double blitzThreat(const GameState& state, const Player& carrier, double stopAbove) {
    static const std::vector<int> kNone;
    const double plain = singleHitThreat(state, carrier, stopAbove, kNone);
    if (!extraFeatureOn(kP228DirtyCorner) || !carrier.isOnPitch() || plain > stopAbove) return plain;
    const TeamSide side = carrier.teamSide;
    const bool crowdOn = extraFeatureOn(kN4aCrowdThreat);
    std::vector<int> dirty;
    for (const Position& a : carrier.position.getAdjacent()) {
        const Player* p = a.isOnPitch() ? state.getPlayerAtPosition(a) : nullptr;
        if (p && p->teamSide == side && p->state == PlayerState::STANDING && countTacklezones(state, a, side) > 0)
            dirty.push_back(p->id);
    }
    if (dirty.empty()) return plain;
    const bool followOn = extraFeatureOn(kN7FollowUpThreat);
    // riziko pro dané rohy a dané blokaře (blockers[i] blokuje corners[i])
    auto riskFor = [&](const std::vector<int>& corners, const std::vector<int>& blockers) -> double {
        std::vector<std::pair<int, CornerBlockOutcome>> hits;
        for (size_t i = 0; i < corners.size(); ++i)
            hits.push_back({corners[i], cornerBlockOutcome(state, state.getPlayer(blockers[i]), state.getPlayer(corners[i]))});
        double risk = 0.0;
        const int h = static_cast<int>(hits.size());
        for (int gone = 0; gone < (1 << h); ++gone) {                    // které rohy blok odstranil
            double pr = 1.0;
            for (int i = 0; i < h; ++i) pr *= (gone & (1 << i)) ? hits[i].second.removed : hits[i].second.nothing;   // turnover soupeře do rizika nejde
            if (pr <= 0.0) continue;
            // Roh pryč z desky. Sražený by ležel na poli (pole by blokoval, jen bez zóny a asistence), odtlačený pole
            // uvolní — bere se horší z obou: pole volné (soupeř do něj může vstoupit a bít odtamtud).
            // N7 (29.11.2026, g0052): `follow` = rohy, na jejichž pole blokař udělal follow-up — blokař tam stojí (vedle
            //   nosiče: zóna, asistence útočníkovi) a jeho domovské pole je volné (ork #13 z (14,6) na (13,6) ⇒ Black Orc
            //   prošel přes (14,6) na (13,7) bez úhybu a srazil nosiče; model dřív nechal blokaře doma: 0,11 místo ~0,32).
            //   Follow-up volí útočník ⇒ bere se nejhorší podmnožina. Roh se Stand Firm pole neopouští ⇒ bez follow-upu.
            // deska bez odstraněných rohů: sražený leží na svém poli (lieInPlace), jinak pole volné
            auto boardWithout = [&](bool lieInPlace) {
                GameState sim = state.clone();
                for (int i = 0; i < h; ++i) {
                    if (!(gone & (1 << i))) continue;
                    Player& gone1 = sim.getPlayer(hits[i].first);
                    if (lieInPlace) { gone1.state = PlayerState::PRONE; continue; }
                    gone1.state = PlayerState::OFF_PITCH;
                    gone1.position = Position{-1, -1};
                }
                return sim;
            };
            int canFollow = 0;
            if (followOn)
                for (int i = 0; i < h; ++i)
                    if ((gone & (1 << i)) && !state.getPlayer(hits[i].first).hasSkill(SkillName::StandFirm)) canFollow |= 1 << i;
            GameState sim = boardWithout(false);
            double th = 0.0;
            for (int follow = canFollow;; follow = (follow - 1) & canFollow) {   // všechny podmnožiny canFollow
                // blokaři s follow-upem na poli rohu (posunout a vrátit — jedna deska pro všechny varianty)
                for (int i = 0; i < h; ++i)
                    sim.getPlayer(blockers[i]).position = (follow & (1 << i)) ? state.getPlayer(hits[i].first).position
                                                                            : state.getPlayer(blockers[i]).position;
                th = std::max(th, singleHitThreat(sim, sim.getPlayer(carrier.id), 2.0, blockers));
                if (follow == 0) break;
            }
            // N4a: pro odtlačení do davu je to naopak — sražený roh leží na svém poli a pole odtlačení nosiče OBSAZUJE
            // (ř. 639-651: bez prázdného pole na hřišti jde nosič mimo hřiště). U kraje hřiště (jen tam může pole odtlačení
            // ležet mimo hřiště) se proto počítá i varianta „sražený leží“ a bere se horší z obou.
            const Position cp = carrier.position;
            if (crowdOn && (cp.x == 0 || cp.x == Position::PITCH_WIDTH - 1 || cp.y == 0 || cp.y == Position::PITCH_HEIGHT - 1))
                // follow-up tu nehraje: sražený roh na svém poli zůstává, blokař na něj vstoupit nemůže
                th = std::max(th, singleHitThreat(boardWithout(true), carrier, 2.0, blockers));
            risk += pr * th;
        }
        return risk;
    };
    // kandidáti na blok rohu: stojící soupeři vedle něj, kromě už vybraných
    auto adjacentBlockers = [&](int cid, const std::vector<int>& taken) {
        std::vector<int> out;
        const Position cp = state.getPlayer(cid).position;
        state.forEachOnPitch(opponent(side), [&](const Player& o) {
            if (o.state == PlayerState::STANDING && o.position.distanceTo(cp) == 1 &&
                std::find(taken.begin(), taken.end(), o.id) == taken.end()) out.push_back(o.id);
        });
        return out;
    };
    const bool allBlockers = extraFeatureOn(kN7bAllBlockers);         // N7b: přiřazení blokařů ze všech (nezávisí na pořadí)
    auto evalOrder = [&](const std::vector<int>& corners) -> double {
        if (allBlockers) {
            // N7b: blokaře volí soupeř — follow-up rozhoduje, KTERÉ pole se uvolní, takže hladový výběr podle šance
            // odstranit roh nestačí (g0052: vybral by orka z (14,5), cestu otevřel ork z (14,6)) ⇒ všechny volby
            //   Rohy jsou 1 nebo 2; nad mezí `stopAbove` se dál nehledá (volající celou hodnotu nepotřebuje).
            double worst = -1.0;                                          // −1 = některý roh nemá kdo napadnout
            const std::vector<int> first = adjacentBlockers(corners[0], {});
            const std::vector<int> second = corners.size() > 1 ? adjacentBlockers(corners[1], {}) : std::vector<int>{};
            for (int b0 : first) {
                if (corners.size() == 1) { worst = std::max(worst, riskFor(corners, {b0})); }
                else for (int b1 : second) {
                    if (b1 == b0) continue;
                    worst = std::max(worst, riskFor(corners, {b0, b1}));
                    if (worst > stopAbove) return worst;
                }
                if (worst > stopAbove) return worst;
            }
            return worst;
        }
        std::vector<int> blockers;
        for (int cid : corners) {
            int bestId = -1;
            CornerBlockOutcome best{-1.0, 0.0};
            for (int b : adjacentBlockers(cid, blockers)) {
                const CornerBlockOutcome out = cornerBlockOutcome(state, state.getPlayer(b), state.getPlayer(cid));
                if (out.removed > best.removed + 1e-12 ||
                    (std::abs(out.removed - best.removed) <= 1e-12 && out.nothing > best.nothing)) { best = out; bestId = b; }
            }
            if (bestId < 0) return -1.0;                                  // roh nemá kdo napadnout
            blockers.push_back(bestId);
        }
        return riskFor(corners, blockers);
    };
    double worst = plain;
    const int k = static_cast<int>(dirty.size());
    for (int i = 0; i < k && worst <= stopAbove; ++i) {
        worst = std::max(worst, evalOrder({dirty[i]}));
        for (int j = i + 1; j < k && worst <= stopAbove; ++j) {
            worst = std::max(worst, evalOrder({dirty[i], dirty[j]}));
            if (worst <= stopAbove && !allBlockers)                     // N7b projde všechna přiřazení ⇒ pořadí nehraje roli
                worst = std::max(worst, evalOrder({dirty[j], dirty[i]}));
        }
    }
    return worst;
}

bool CageAdvancePlanner::eligibleCornerPlayer(const Player& p) {
    // Activation-reliability nega-traits: the corner job is a formation
    // commitment -- a corner that fails its activation roll (or roots) is a
    // hole in the cage exactly when the carrier stands behind it.
    if (p.hasSkill(SkillName::BoneHead)) return false;
    if (p.hasSkill(SkillName::ReallyStupid)) return false;
    if (p.hasSkill(SkillName::WildAnimal)) return false;
    if (p.hasSkill(SkillName::TakeRoot)) return false;
    // Deathroller-type: ejected when the drive ends -- never a structural
    // corner, whatever its other stats (generic over the skill, not the
    // roster name; NoHands alone would NOT disqualify a corner).
    if (p.hasSkill(SkillName::SecretWeapon)) return false;
    // Cannot hold a position deliberately at all.
    if (p.hasSkill(SkillName::BallAndChain)) return false;
    return true;
}

CageAdvancePlanner::CageAdvancePlanner(const ValueFunction* vf, MCTSConfig config,
                                       uint32_t seed)
    : config_(config), evaler_(vf, config, seed), dice_(seed + 8686) {}

CageAdvancePlanner::ProbeStats CageAdvancePlanner::probeMacro(const GameState& state,
                                                              const Macro& m) {
    ProbeStats r;
    int nTO = 0;
    double acts = 0.0;
    for (int k = 0; k < PROBE_K; ++k) {
        GameState sim = state.clone();
        auto res = greedyExpandMacro(sim, m, dice_);
        if (res.turnover) nTO++;
        acts += static_cast<double>(res.actions.size());
    }
    r.pto = static_cast<double>(nTO) / PROBE_K;
    r.meanActions = acts / PROBE_K;
    return r;
}

// N4b (uživatel 26.11.2026: „N4 v tísni proti orkům i možnost i stát na kraji jen se dvěma rohy - nejen na kraji celá klec“;
//   27.11.: „1 tíseň je, když nemáme kudy jinudy jít k TD a nemáme rezervu … 5 ne - klec vždy jen rohy a prázdno aby nešel
//   chainpush“). Smí nosič stát na poli `newPos` na samém kraji (y = 0 / 14)? Dosud ne (rohy musí mít řádek na obě strany).
//   Ano, když (1) je to jeho pole už teď (krok 0: dostavba na místě — jinak by se klec stojícího nosiče na kraji nikdy
//   nedostavila), nebo je tíseň = druhý průchod P232 (`riskyLimit` > 0, jiná cesta k TD nevyšla) a chybí aspoň jedno
//   pole (bez časové rezervy); a (2) klec je jen rohy a prázdno: na bocích (x ± 1, kraj) ani v díře (x, kraj ± 1)
//   nestojí náš hráč (jinak by šlo odtlačení řetězem). Dva vnitřní rohy (x ± dx, kraj ± 1) si ohlídá tryAssign
//   (feasible = aspoň dva rohy, na kraji jiná pole neexistují). Hrozbu po kroku (i vysurfování — N4a) hlídá volající
//   mezí `riskyLimit_`; výjimka pro Frenzy není (surf hrozí i bez něj).
static bool n4bEdgeCageOk(const GameState& state, const Player& carrier, Position newPos, int step, double riskyLimit) {
    if (!extraFeatureOn(kN4bEdgeCage) || (newPos.y != 0 && newPos.y != 14)) return false;
    const bool distress = riskyLimit > 0.0 && missingSquares(state, carrier) >= 1;
    if (step == 0 ? carrier.position != newPos : !distress) return false;
    const int inward = newPos.y == 0 ? 1 : -1;
    const Position guarded[3] = {{static_cast<int8_t>(newPos.x - 1), newPos.y},
                                 {static_cast<int8_t>(newPos.x + 1), newPos.y},
                                 {newPos.x, static_cast<int8_t>(newPos.y + inward)}};
    for (const Position& q : guarded) {
        const Player* o = state.getPlayerAtPosition(q);
        if (o && o->teamSide == carrier.teamSide && o->id != carrier.id) return false;
    }
    return true;
}

CageAdvancePlanner::AssignmentResult CageAdvancePlanner::tryAssign(
        const GameState& state, const Player& carrier, int step,
        const std::vector<int>& reservedPlayerIds, int dy, bool diceFreeReach,
        const Position* target) const {
    AssignmentResult res;
    TeamSide mySide = carrier.teamSide;
    int dx = forwardDx(mySide);

    // Carrier leg: `step` squares straight forward. Beyond MA the carrier
    // may take up to CARRIER_GFI_MAX real GFI rolls (tempo emergency, user
    // doctrine 2026-08-04) -- the caller decides whether the schedule
    // actually needs them and prices the risk in the probe stage.
    // step 0 = the carrier stays put and only the corners re-form around
    // him. That is the cage-FILL case (user, 2026-08-05: "fallback to search
    // is unacceptable -- the carrier running out of the cage on his own is a
    // fine fallback", ironically; the mandated minimum is posun -> doplnit ->
    // never a solo run).
    if (step < 0 || step > static_cast<int>(carrier.movementRemaining)
                              + CARRIER_GFI_MAX) {
        return res;
    }
    // P154 (07.10.2026): krok smí skončit o řádek vedle (šikmo) — když na poli rohu leží tělo
    // nebo stojí soupeř, klec se postaví o řádek jinde; nosič u kraje hřiště se tak dostane
    // z řádku, kde rohy nemají kam stát. Jen s krokem ≥ 1 (šikmý krok stojí stejně jako rovný).
    if (!target && dy != 0 && (step < 1 || std::abs(dy) > step)) return res;
    Position newPos = target ? *target
                             : Position{static_cast<int8_t>(carrier.position.x + dx * step),
                                        static_cast<int8_t>(carrier.position.y + dy)};
    if (!newPos.isOnPitch()) return res;
    if ((newPos.y < 1 || newPos.y > 13) && !n4bEdgeCageOk(state, carrier, newPos, step, riskyLimit_)) return res;  // corner rows must exist (N4b: kraj jen v tísni / už na něm stojí)
    // The carrier's target may hold a TEAMMATE: real formations right after
    // a pickup are scrum piles, and the untangling doctrine (user,
    // 2026-08-04) is "the ones in FRONT move first so they stop blocking".
    // The blocker is drafted into a corner slot below and vacates before the
    // carrier walks (dependency-ordered execution). An opponent on the
    // square stays a hard fail -- clearing bodies is BLITZ/search work.
    const Player* carrierBlocker = nullptr;
    if (const Player* occ = (step == 0) ? nullptr
                                        : state.getPlayerAtPosition(newPos)) {
        if (occ->teamSide != mySide) return res;
        if (!occ->canAct() || occ->hasMoved || occ->hasActed) return res;
        if (!eligibleCornerPlayer(*occ) || isReservedId(occ->id, reservedPlayerIds)) {
            return res;
        }
        carrierBlocker = occ;
    }
    // N9a (uživatel 29.11.2026: „připouštím riziko na roh ale nestavět nosiče vedle něj - jen roh“): krok nesmí skončit
    //   s nosičem vedle ležícího soupeře — vstane (3 pole) a bije z místa, bez úhybu a bez cesty, kterou by klec zavřela.
    //   Omráčený smí (v příštím tahu nevstane). Stání na místě (step 0) zůstává — nouzi řeší N9b (Guardy, faul).
    if (step > 0 && extraFeatureOn(kN9NoProneByCarrier)) {
        bool proneNext = false;
        state.forEachOnPitch(opponent(mySide), [&](const Player& o) {
            if (o.state == PlayerState::PRONE && o.position.distanceTo(newPos) == 1) proneNext = true;
        });
        if (proneNext) return res;
    }
    res.newCarrierPos = newPos;

    // Slots: front diagonal pair first (the screen the advance is for),
    // then the back pair.
    const Position slots[4] = {
        {static_cast<int8_t>(newPos.x + dx), static_cast<int8_t>(newPos.y - 1)},
        {static_cast<int8_t>(newPos.x + dx), static_cast<int8_t>(newPos.y + 1)},
        {static_cast<int8_t>(newPos.x - dx), static_cast<int8_t>(newPos.y - 1)},
        {static_cast<int8_t>(newPos.x - dx), static_cast<int8_t>(newPos.y + 1)},
    };

    auto isReserved = [&](int id) {
        return std::find(reservedPlayerIds.begin(), reservedPlayerIds.end(), id)
               != reservedPlayerIds.end();
    };

    // Candidate pool: free-to-act, skill-eligible, unreserved teammates.
    // ⭐ P154 (uživatel 07.10.2026: „ležící spoluhráč může vstát a dojít stát se rohem, pokud
    //   nevyžaduje dodge nebo riskantní hod“): do výběru patří i ležící hráč, který vstane bez
    //   hodu (MA ≥ 3, ř. 690-695, nebo Jump Up) — dosah má o tři pole kratší. Omráčený ne.
    auto standsUpFree = [](const Player& p) {
        return p.state == PlayerState::PRONE && !p.hasMoved && !p.hasActed &&
               (p.movementRemaining >= 3 || p.hasSkill(SkillName::JumpUp));
    };
    std::vector<const Player*> pool;
    state.forEachOnPitch(mySide, [&](const Player& p) {
        if (p.id == carrier.id) return;
        if (!standsUpFree(p) && (!p.canAct() || p.hasMoved || p.hasActed)) return;
        if (!eligibleCornerPlayer(p)) return;
        if (isReserved(p.id)) return;
        pool.push_back(&p);
    });

    std::vector<int> assignedIds;
    auto isAssigned = [&](int id) {
        return std::find(assignedIds.begin(), assignedIds.end(), id)
               != assignedIds.end();
    };

    // P154 (07.10.2026): KDO NA POLI ROHU UŽ STOJÍ, ZŮSTÁVÁ. Pole se obsazují od předních;
    // bez tohohle si přední pole „půjčilo“ hráče stojícího na zadním (je nejblíž) a na zadní
    // pak nemusel nikdo zbýt — klec se čtyřmi rohy se přestavěním změnila na tři.
    for (const Position& slot : slots) {
        if (!slot.isOnPitch()) continue;
        const Player* occ = state.getPlayerAtPosition(slot);
        if (occ && occ->teamSide == mySide && occ->id != carrier.id &&
            occ->state == PlayerState::STANDING) {
            pool.erase(std::remove(pool.begin(), pool.end(), occ), pool.end());
        }
    }

    int gfiBudget = 1;  // constraint 2: at most ONE corner on the allowance
    for (const Position& slot : slots) {
        SlotAssignment sa;
        sa.slot = slot;
        if (!slot.isOnPitch()) {
            res.open++;
            res.slots.push_back(sa);
            continue;
        }

        const Player* occ = state.getPlayerAtPosition(slot);
        if (occ && occ->teamSide != mySide) {
            // An opponent stands on the slot: open corner (clearing him is
            // the search/BLITZ fallback's job, not this dice-free plan's).
            res.open++;
            res.slots.push_back(sa);
            continue;
        }
        if (occ && occ->id == carrier.id) {  // cannot happen geometrically
            res.open++;
            res.slots.push_back(sa);
            continue;
        }
        if (occ && occ->teamSide == mySide && std::find(pool.begin(), pool.end(), occ) != pool.end() &&
            standsUpFree(*occ) && !isAssigned(occ->id)) {
            // leží přímo na poli rohu a vstane bez hodu ⇒ roh (makro „na vlastní pole“ = vstát)
            sa.playerId = occ->id;
            res.filled++;
            assignedIds.push_back(occ->id);
            pool.erase(std::remove(pool.begin(), pool.end(), occ), pool.end());
            res.slots.push_back(sa);
            continue;
        }
        if (occ && occ->state != PlayerState::STANDING) {
            // OPRAVENO 07.10.2026 (P154): ležící / omráčený spoluhráč na poli rohu se dosud
            // počítal jako stojící roh („a body on the slot is a corner regardless of who it
            // is“) — plán pak hlásil čtyři rohy a klec měla tři (trpaslíci: 10 rohů ve 40
            // poločasech). Roh je jen stojící hráč; pole je obsazené, roh zůstává otevřený.
            res.open++;
            res.slots.push_back(sa);
            continue;
        }
        if (occ && !isAssigned(occ->id)) {
            // A teammate already stands here and is not moving elsewhere:
            // the corner exists by staying put -- no macro, no dice. This
            // covers both pool members (consumed below so they are not
            // drafted away) and ineligible/spent teammates (a body on the
            // slot is a corner regardless of who it is).
            sa.playerId = occ->id;
            sa.stayPut = true;
            res.filled++;
            assignedIds.push_back(occ->id);
            pool.erase(std::remove(pool.begin(), pool.end(), occ), pool.end());
            res.slots.push_back(sa);
            continue;
        }
        // Slot is empty (or being vacated by an already-assigned mover):
        // draft the best remaining candidate. Reliability outranks skills
        // (constraint 2): no-GFI arrivals first, then distance, THEN
        // Guard/StandFirm as tiebreaks.
        const Player* best = nullptr;
        bool bestGfi = false;
        auto better = [&](const Player* a, bool aGfi,
                          const Player* b, bool bGfi) {
            if (aGfi != bGfi) return !aGfi;
            // Corner substitution (user 2026-08-04): a candidate standing in
            // an enemy tackle zone must DODGE out (dwarf AG2: ~50% fail) --
            // the probe then vetoes the whole plan. Prefer a FREE body for
            // the new corner and leave the engaged one standing where it
            // binds defenders. Block/blitz corner-release is the later,
            // complex layer (queued with the blitz-priority discussion).
            bool aFree = countTacklezones(state, a->position, mySide, a->id) == 0;
            bool bFree = countTacklezones(state, b->position, mySide, b->id) == 0;
            if (aFree != bFree) return aFree;
            // ⭐ P165 (uživatel 07.10.2026: „Stand Firm na rozích … agilní tým má místo Stand
            //   Firmu Side Step“; „blitzeři u trpaslíků nejsou vhodní na rohy“): kdo na roh
            //   dojde a nedá se z něj odtlačit, má přednost před bližším hráčem bez té dovednosti.
            //   Soupeř klec otevírá hlavně odtlačením rohů (76× odtlačen, 30× sražen, 07.10.).
            auto holdsCorner = [](const Player* p) {
                return p->hasSkill(SkillName::StandFirm) || p->hasSkill(SkillName::SideStep);
            };
            if (holdsCorner(a) != holdsCorner(b)) return holdsCorner(a);
            // Tempo sustainability (user design input 2026-08-03, wired
            // 2026-08-04): a corner slower than the planned step caps the
            // whole cage's pace NEXT turn -- prefer corners whose MA
            // sustains the step, above mere closeness (slow-strong pieces
            // stay great corners for a STATIC cage, but they throttle a
            // rolling one).
            bool aKeeps = static_cast<int>(a->stats.movement) >= step;
            bool bKeeps = static_cast<int>(b->stats.movement) >= step;
            if (aKeeps != bKeeps) return aKeeps;
            int da = a->position.distanceTo(slot);
            int db = b->position.distanceTo(slot);
            if (da != db) return da < db;
            // Straighter route first (Manhattan tiebreak): at equal Chebyshev
            // reach, a same-wing candidate walks an unobstructed lane while a
            // cross-cage candidate must thread between the carrier and the
            // standing corners -- observed to stop one square short and void
            // the whole plan. Reliability outranks skills (constraint 2), so
            // this sits ABOVE the Guard/StandFirm preference.
            int ma = std::abs(a->position.x - slot.x) + std::abs(a->position.y - slot.y);
            int mb = std::abs(b->position.x - slot.x) + std::abs(b->position.y - slot.y);
            if (ma != mb) return ma < mb;
            bool ga = a->hasSkill(SkillName::Guard);
            bool gb = b->hasSkill(SkillName::Guard);
            if (ga != gb) return ga;
            return a->id < b->id;
        };
        for (const Player* p : pool) {
            int d = p->position.distanceTo(slot);
            bool gfi;
            const bool prone = p->state == PlayerState::PRONE;
            if (prone) {
                // vstane (3 pole pohybu) a dojde bez hodu — GFI se ležícímu nepřidává
                const int reach = movementAfterStandUp(*p);
                if (d > reach) continue;
                GameState up = state.clone();
                Player& w = up.getPlayer(p->id);
                w.state = PlayerState::STANDING;
                w.movementRemaining = static_cast<int8_t>(reach);
                if (pathFailProb(up, w, slot, reach, Position{-1, -1}) > SAFE_PTO) continue;
                gfi = false;
            } else if (d <= static_cast<int>(p->movementRemaining)) {
                gfi = false;
                // ⭐ P154 (07.10.2026): NA ROH JEN TEN, KDO TAM DOJDE BEZ HODU. Dosud stačila
                //   vzdálenost; hráč vázaný v zóně soupeře pak dostal roh, kontrola „bez hodu“
                //   zahodila CELÝ krok a řadič nepostavil nic („plán nevyšel“: 27 z 77 nečistých
                //   tahů trpaslíků, 19 z 62 elfích, 40 poločasů TV1500). Teď takový hráč o roh
                //   nesoutěží — roh vezme jiný, nebo zůstane otevřený a zbylé tři se postaví.
                //   Hráč s Dodge smí jeden úhyb na 2+ (stejná mez jako při kontrole kroku).
                //   Cesta zastavěná spoluhráčem (−1) se tu nevyřazuje: ten se může hnout dřív.
                const double fail = pathFailProb(state, *p, slot, p->movementRemaining, Position{-1, -1});
                // ⭐ P190 (rozbor skavenů 09.10.2026; uživatel 07.10.: „…dojít stát se rohem, pokud
                //   nevyžaduje dodge nebo riskantní hod“). Úhyb na 2+ s Dodge se dosud pouštěl
                //   (strop 0,05) — a v 16 poločasech třikrát nevyšel: turnover uprostřed stavby
                //   klece, nosič zůstal sám. Na roh se teď chodí úplně bez hodu.
                const double ceil = (!cageFeatureOn(kFeatCornerNoDodge) && p->hasSkill(SkillName::Dodge))
                                        ? SAFE_PTO_DODGE_SKILL : SAFE_PTO;
                if (diceFreeReach && fail > ceil) continue;
                // P190: −1 = pole je v rozpočtu pohybu nedosažitelné (zeď soupeřů) — dosud prošlo,
                //   protože −1 vrací i pole, na kterém stojí spoluhráč (ten ho uvolní). Hráč pak
                //   vyrazil, uvízl v půli cesty a roh zůstal prázdný. Volné pole s −1 se nepřiděluje.
                if (diceFreeReach && fail < 0.0 && !state.getPlayerAtPosition(slot)) continue;
            } else if (d == static_cast<int>(p->movementRemaining) + 1 &&
                       gfiBudget > 0) {
                gfi = true;  // the single 1-GFI allowance (see header)
            } else {
                continue;  // out of reach -> cannot serve this slot
            }
            if (!best || better(p, gfi, best, bestGfi)) {
                best = p;
                bestGfi = gfi;
            }
        }
        if (!best) {
            res.open++;
            res.slots.push_back(sa);
            continue;
        }
        sa.playerId = best->id;
        sa.needsGfi = bestGfi;
        if (bestGfi) {
            gfiBudget--;
            res.gfi++;
        }
        res.filled++;
        assignedIds.push_back(best->id);
        pool.erase(std::remove(pool.begin(), pool.end(), best), pool.end());
        res.slots.push_back(sa);
    }

    // The carrier's target square holds a teammate who was NOT drafted into
    // any slot above: give him the nearest still-empty slot so he vacates
    // with a purpose (untangling doctrine). No slot for him -> no plan at
    // this step.
    if (carrierBlocker && !isAssigned(carrierBlocker->id)) {
        SlotAssignment* dest = nullptr;
        int bestD = 1000;
        for (auto& sa : res.slots) {
            if (sa.playerId >= 0 || !sa.slot.isOnPitch()) continue;
            if (state.getPlayerAtPosition(sa.slot) != nullptr) continue;
            int d = carrierBlocker->position.distanceTo(sa.slot);
            bool gfi = false;
            if (d > static_cast<int>(carrierBlocker->movementRemaining)) {
                if (d == static_cast<int>(carrierBlocker->movementRemaining) + 1 &&
                    gfiBudget > 0) {
                    gfi = true;
                } else {
                    continue;
                }
            }
            if (d < bestD) { bestD = d; dest = &sa; dest->needsGfi = gfi; }
        }
        if (!dest) return res;  // feasible stays false
        dest->playerId = carrierBlocker->id;
        if (dest->needsGfi) { gfiBudget--; res.gfi++; }
        res.filled++;
        res.open--;
        assignedIds.push_back(carrierBlocker->id);
    }

    // ⭐ P165 (uživatel 07.10.2026: „Stand Firm na rozích a MB na dvou protilehlých rozích“):
    //   když mají Mighty Blow právě dva rohoví hráči a nestojí proti sobě, prohodí se jeden z nich
    //   s rohem, který protilehlý je — jen mezi hráči, kteří se teprve přesouvají, bez GFI, a jen
    //   když oba na nové pole dosáhnou. Pořadí polí: [0] přední A, [1] přední B, [2] zadní A,
    //   [3] zadní B ⇒ protilehlé páry jsou (0,3) a (1,2).
    if (res.slots.size() == 4) {
        auto hasMb = [&](int i) {
            return res.slots[i].playerId >= 0 &&
                   state.getPlayer(res.slots[i].playerId).hasSkill(SkillName::MightyBlow);
        };
        auto movable = [&](int i) {
            return res.slots[i].playerId >= 0 && !res.slots[i].stayPut && !res.slots[i].needsGfi &&
                   res.slots[i].playerId != (carrierBlocker ? carrierBlocker->id : -1);
        };
        auto reaches = [&](int playerId, Position sq) {
            const Player& p = state.getPlayer(playerId);
            const int reach = (p.state == PlayerState::PRONE) ? movementAfterStandUp(p)
                                                              : static_cast<int>(p.movementRemaining);
            return p.position.distanceTo(sq) <= reach;
        };
        std::vector<int> mb;
        for (int i = 0; i < 4; ++i) if (hasMb(i)) mb.push_back(i);
        const int opposite[4] = {3, 2, 1, 0};
        if (mb.size() == 2 && opposite[mb[0]] != mb[1]) {
            // zkusit přesunout druhého na pole protilehlé prvnímu, pak prvního na pole protilehlé druhému
            for (int pass = 0; pass < 2; ++pass) {
                const int keep = mb[pass], move = mb[1 - pass], want = opposite[keep];
                if (!movable(move) || !movable(want)) continue;
                if (!reaches(res.slots[move].playerId, res.slots[want].slot) ||
                    !reaches(res.slots[want].playerId, res.slots[move].slot)) continue;
                std::swap(res.slots[move].playerId, res.slots[want].playerId);
                break;
            }
        }
    }

    // Feasibility: never degrade the standing cage, and keep at least a
    // 2-corner screen; a 3+-corner cage must stay 3+ after the move.
    int built = 0;
    for (auto& d : carrier.position.getAdjacent()) {
        if (!d.isOnPitch()) continue;
        if (std::abs(d.x - carrier.position.x) != 1 ||
            std::abs(d.y - carrier.position.y) != 1) continue;  // diagonals only
        const Player* p = state.getPlayerAtPosition(d);
        if (p && p->teamSide == mySide && p->state == PlayerState::STANDING) built++;
    }
    for (const auto& sa : res.slots) {
        if (sa.playerId >= 0 && countTacklezones(state, sa.slot, mySide) > 0) res.dirty++;
    }
    int minFilled = std::min(built, 3);
    res.feasible = (res.filled >= TRIGGER_MIN_CORNERS && res.filled >= minFilled);
    return res;
}


// Mandated minimum when the advance will not run (user, 2026-08-05: "fallback
// to search is unacceptable" -- the hierarchy is advance -> fill -> never a
// solo run, and "we cannot let the dwarves throw away the attempt at a TD in
// turn 1"). Measured 2026-08-11 with the gate forced on: the advance declines
// in 85% of ADVANCE turns (TEMPO_INSUFFICIENT 48%, DICEY 37%) and every one of
// those turns fell through to search(), which averages 1.73 squares against
// the plan's 5.00. Filling the cage where the carrier stands is strictly
// better than handing the turn over with the cage half-built.
//
// Deliberately dice-free and carrier-free: no GFI, no carrier move, so this
// can never itself cause the turnover it exists to prevent.
bool CageAdvancePlanner::n22On() const { return fourCornersFirst_ && extraFeatureOn(kN22FourCornersFirst); }

bool CageAdvancePlanner::n22Applies(const GameState& state, const Player& carrier, const std::vector<int>& reservedPlayerIds) {
    if (!n22On()) return false;
    if (n22Cache_ >= 0) return n22Cache_ == 1;
    bool ok = bb::blitzThreat(state, carrier) > 0.0;
    if (ok) {
        int need = 0;
        teamHasTimeSlack(state, carrier, &need);
        ok = need <= turnsLeftInclOf(state, carrier.teamSide) - 1;
    }
    if (ok) {
        const AssignmentResult stay = tryAssign(state, carrier, 0, reservedPlayerIds);
        ok = stay.filled - stay.gfi >= 4 && stayThreat(state, reservedPlayerIds) <= kSafeBlitzThreat;
    }
    n22Cache_ = ok ? 1 : 0;
    return ok;
}

bool CageAdvancePlanner::n22bMarkers(const GameState& state, const Player& carrier, const CageAdvancePlan& step,
                                     const std::vector<int>& reservedPlayerIds, std::vector<Macro>& marks) const {
    marks.clear();
    const bool dbg = getenv("BB_CAGE_DEBUG") != nullptr;
    if (!extraFeatureOn(kN22bLowAgMark) || !step.valid || step.carrierGfi > 0 ||
        step.filledCorners - step.gfiCorners != 3 || step.blitzThreat > kSafeBlitzThreat) {
        if (dbg && extraFeatureOn(kN22bLowAgMark))
            fprintf(stderr, "[cage] N22b ne: krok platný=%d GFI nosiče %d rohů %d (GFI %d) hrozba %.2f\n", (int)step.valid,
                    step.carrierGfi, step.filledCorners, step.gfiCorners, step.blitzThreat);
        return false;
    }
    // deska po kroku klece (jako hrozba plánu): soupeři, zóny i cesty markovačů se čtou až na ní (review 30.11.)
    GameState after = state.clone();
    Position cp = carrier.position;
    for (const Macro& m : step.macros) {
        Player& p = after.getPlayer(m.playerId);
        p.position = m.targetPos;
        p.hasMoved = true;
        if (m.playerId == carrier.id) cp = m.targetPos;
    }
    const TeamSide side = carrier.teamSide;
    std::vector<int> threats;                                             // dosáhnou na nosiče a nikdo je neoznačuje
    bool highAg = false, any = false;
    after.forEachOnPitch(opponent(side), [&](const Player& o) {
        const int reach = blitzReachOf(o);
        if (reach < 0 || o.position.distanceTo(cp) - 1 > reach) return;
        any = true;
        if (o.stats.agility > 2) highAg = true;                           // i označený: AG 3+ z zóny uhne
        if (o.state != PlayerState::STANDING || countTacklezones(after, o.position, o.teamSide) == 0) threats.push_back(o.id);
    });
    if (highAg || !any) {
        if (dbg) fprintf(stderr, "[cage] N22b ne: %s\n", highAg ? "v dosahu soupeř AG 3+" : "v dosahu nikdo");
        return false;
    }
    // Uživatel 2.12.2026 („1 ano“): volní hráči označí NEJNEBEZPEČNĚJŠÍ soupeře, kolik stihnou — ne všechny (dřív se
    //   chtěli označit všichni v dosahu, 7–10 proti Khemri ⇒ N22b nenastalo nikdy, ab17). Soupeř, kterého nikdo bez hodu
    //   neoznačí, se přeskočí; aspoň jeden označený musí být (jinak by to byl obyčejný krok se 3 rohy, který N22 nepouští).
    sortByCarrierDanger(after, after.getPlayer(carrier.id), threats, /*dropHarmless=*/true);   // kdo ránu dát nemůže, neoznačuje se
    int skipped = 0;
    for (int oid : threats) {
        const Player& o = after.getPlayer(oid);
        if (o.state == PlayerState::STANDING && countTacklezones(after, o.position, o.teamSide) > 0) continue;  // už ho kryje dřívější
        const Position op = o.position;
        int bestId = -1;
        Position bestSq{-1, -1};
        std::pair<int, int> bestKey{INT_MAX, INT_MAX};
        after.forEachOnPitch(side, [&](const Player& m) {
            if (m.id == carrier.id || !m.canAct() || m.state != PlayerState::STANDING || m.hasMoved || m.hasActed ||
                m.hasSkill(SkillName::WildAnimal) || m.position.distanceTo(cp) == 1 ||   // roh (i ten, co zůstává stát)
                std::find(reservedPlayerIds.begin(), reservedPlayerIds.end(), m.id) != reservedPlayerIds.end()) return;
            for (const Position& sq : op.getAdjacent()) {
                if (!sq.isOnPitch() || sq.distanceTo(cp) <= 1 || after.getPlayerAtPosition(sq)) continue;
                if (pathFailProb(after, m, sq, m.movementRemaining, Position{-1, -1}) != 0.0) continue;
                const int steps = pathStepsToward(after, m, sq, m.movementRemaining, Position{-1, -1});
                const std::pair<int, int> key{sq.distanceTo(cp), steps};   // jako planMarkers (P179): mezi soupeře a nosiče
                if (steps >= 0 && key < bestKey) { bestKey = key; bestId = m.id; bestSq = sq; }
            }
        });
        if (bestId < 0) { ++skipped; continue; }
        Macro mark{MacroType::REPOSITION, bestId, -1, bestSq};
        mark.cageManaged = true;                                          // bez hodu, žádné GFI
        marks.push_back(mark);
        Player& mp = after.getPlayer(bestId);
        mp.position = bestSq;
        mp.hasMoved = true;
    }
    if (!threats.empty() && marks.empty()) {
        if (dbg) fprintf(stderr, "[cage] N22b ne: z %zu soupeřů v dosahu nikoho nejde bez hodu označit\n", threats.size());
        return false;
    }
    if (dbg) fprintf(stderr, "[cage] N22b ANO: označeno %zu z %zu (bez označení %d)\n", marks.size(), threats.size(), skipped);
    return true;
}

CageAdvancePlan CageAdvancePlanner::buildFillOnly(
        const GameState& state, const std::vector<int>& reservedPlayerIds) {
    CageAdvancePlan plan;
    if (state.phase != GamePhase::PLAY) return plan;
    if (!state.ball.isHeld || state.ball.carrierId <= 0) return plan;
    const Player& carrier = state.getPlayer(state.ball.carrierId);
    if (carrier.teamSide != state.activeTeam || !carrier.isOnPitch()) return plan;
    if (carrier.state != PlayerState::STANDING) return plan;

    // A slot that would need a GFI is left open rather than killing the whole
    // fill -- the first cut rejected the plan outright whenever any single
    // corner needed a rush. Feasibility is still required: filling one corner
    // out of four is not a cage, and a lone body next to the carrier is the
    // formation problem the ADVANCE path already reports as NOT_APPLICABLE.
    AssignmentResult a = tryAssign(state, carrier, 0, reservedPlayerIds);
    if (!a.feasible) return plan;

    std::vector<Macro> macros;
    for (const auto& sa : a.slots) {
        if (sa.playerId < 0 || sa.stayPut || sa.needsGfi) continue;
        Macro m{MacroType::REPOSITION, sa.playerId, -1, sa.slot};
        m.cageManaged = true;
        macros.push_back(m);
    }
    if (macros.empty()) return plan;   // cage already whole, or nobody reaches

    plan.step = 0;
    plan.carrierGfi = 0;
    plan.filledCorners = a.filled;
    plan.openCorners = a.open;
    plan.macros = std::move(macros);
    plan.verdict = CageAdvanceVerdict::FILL_ONLY;
    plan.valid = true;
    // Review 08.10.2026 (H1): hrozba po dostavbě se tu nepočítala a zůstávala 0 — volající pak
    // četli „míč přežije jistě“ a TD při hrozbě (přes hod i předávkou) se nepřikázalo nikdy,
    // kdykoli klec nemohla postoupit a jen se dostavovala.
    {
        GameState projected = state.clone();
        for (const Macro& m : plan.macros) projected.getPlayer(m.playerId).position = m.targetPos;
        plan.blitzThreat = bb::blitzThreat(projected, projected.getPlayer(carrier.id));
        plan.blitzThreatKnown = true;
    }
    return plan;
}

// ⭐⭐ P232 VPŘED I S RIZIKEM (uživatel 28.10.2026: „jde o princip donutit se pohnout kupředu s míčem i přes riziko
//   a to riziko popsat — stejně jako jsme se donutili zvednout míč i přes riziko — cílem je dojít a dát TD“; obecně,
//   ne jen pro trpaslíky; „ano“ k: hranice podle času a „krok vpřed, který není rizikovější než stát, se zahraje“).
//   Pořadí: bezpečně vpřed (do 0,15, jak ho našel dosavadní plán) ⇒ vpřed s rizikem do hranice riskEdge (s časovou
//   rezervou 0,15, bez ní 0,30; v jednom průchodu nejdál vpřed, proti dosavadnímu kroku vpřed ten s nižší hrozbou) ⇒ vpřed, není-li hrozba vyšší než při stání
//   (dostavba na místě) a nemá-li dosavadní plán pole do hranice (bezpečný krok stranou / ústup) ⇒ dosavadní plán
//   (bezpečný ústup, dostavba, stání) — ale krok vpřed nad hranicí i nad stáním už ne: dřív ho postup „co nejdál bez
//   hodu“ hrál bez vážení rizika (klec šla na hrozbu 0,49, stát vycházelo 0,02). Riziko = hrozba rány na nosiče po
//   tahu (blitzThreat) — totéž číslo, kterým se rozhoduje; s hranicí a stáním ve výpisu BB_CAGE_DEBUG.
double CageAdvancePlanner::stayThreat(const GameState& state, const std::vector<int>& reservedPlayerIds,
                                      CageAdvancePlan* fillOut) {
    CageAdvancePlan fill = buildFillOnly(state, reservedPlayerIds);
    const double t = fill.valid ? fill.blitzThreat : bb::blitzThreat(state, state.getPlayer(state.ball.carrierId));
    if (fillOut) *fillOut = std::move(fill);
    return t;
}

CageAdvancePlan CageAdvancePlanner::riskyForward(const GameState& state, CageAdvancePlan plan,
                                                 const std::vector<int>& reservedPlayerIds, bool evenInScoringRange,
                                                 CageAdvancePlan* fillOut) {
    if (!cageFeatureOn(kFeatCleanCageSearch) || !state.ball.isHeld || state.ball.carrierId <= 0) return plan;
    // tytéž podmínky spuštění jako buildImpl (náš míč, cíl postup, nosič ještě nehrál) — jinak nic nepočítat
    const TurnGoal goal = classifyTurnGoal(state);
    if (goal != TurnGoal::ADVANCE_BALL && !(evenInScoringRange && goal == TurnGoal::SCORE_BALL)) return plan;
    const Player& carrier = state.getPlayer(state.ball.carrierId);
    if (!carrier.canAct() || carrier.hasMoved || carrier.hasActed) return plan;
    const int dx = forwardDx(carrier.teamSide);
    auto progress = [&](const CageAdvancePlan& p) {
        for (const Macro& m : p.macros)
            if (m.playerId == carrier.id && m.type == MacroType::REPOSITION) return (m.targetPos.x - carrier.position.x) * dx;
        return 0;
    };
    const bool dbg = getenv("BB_CAGE_DEBUG") != nullptr;
    const bool forward = plan.valid && plan.step >= 1 && progress(plan) >= 1;
    if (dbg && forward && !plan.blitzThreatKnown)
        fprintf(stderr, "[cage] P232 POZOR: krok vpřed s NESPOČTENOU hrozbou (výchozí %.2f) — verdikt %d, krok %d, rohů %d\n",
                plan.blitzThreat, static_cast<int>(plan.verdict), plan.step, plan.filledCorners);
    if (forward && plan.blitzThreat <= kSafeBlitzThreat) return plan;          // bezpečně vpřed
    // N22: ve fázi 2 se vpřed s rizikem (ani stranou / zpět) s méně než 4 rohy nejde, když na místě bezpečně stojí 4
    //   (uživatel 30.11.2026: „4 rohy mají přednost, pokud jdou provést“); build() dostaví klec na místě
    if ((!plan.valid || plan.filledCorners - plan.gfiCorners < 4) && n22Applies(state, carrier, reservedPlayerIds)) {
        if (dbg) fprintf(stderr, "[cage] N22: na místě 4 rohy, krok s méně rohy ne\n");
        if (fillOut) stayThreat(state, reservedPlayerIds, fillOut);
        CageAdvancePlan stand = plan;
        stand.valid = false;
        stand.verdict = CageAdvanceVerdict::NOT_APPLICABLE;
        stand.n22Stand = true;
        return stand;
    }
    // N3 (uživatel 23.11.2026: „vpřed s rizikem se jde pouze, pokud je šance dát TD … nesmí nastat, že bychom řekli, že
    //   už nestihneme dát TD v poločase, kdy máme celých 8 kol“): když TD v poločase stihnout nejde (např. soupeř skóroval
    //   ve 4. kole a trpaslíci nevyrovnají), riziko se nepodstupuje — platí dosavadní bezpečný plán (P178/P187).
    if (!tdStillReachable(state, carrier)) return plan;
    // N3 (uživatel 23.11.2026: „1 ano, 2 odstupňovat podle chybějících polí“): hranice kroku vpřed už nezávisí na
    //   časové rezervě (dřív s rezervou 0,15 ⇒ klec stála), je vždy aspoň 0,30 a v nouzi roste po polích, která chybějí.
    const double edge = forwardRiskEdge(state, carrier);
    double stay = -1.0;                                                         // počítá se, až je potřeba
    auto stayNow = [&]() {
        if (stay < 0.0) stay = stayThreat(state, reservedPlayerIds, fillOut);
        return stay;
    };
    // druhý průchod plánu s vyšší mezí; mez se vrátí i při výjimce
    auto pass = [&](double lim) {
        struct Reset { double& v; ~Reset() { v = 0.0; } } reset{riskyLimit_};
        riskyLimit_ = lim;
        return buildImpl(state, reservedPlayerIds, evenInScoringRange);
    };
    // krok vpřed z druhého průchodu nahradí dosavadní krok vpřed jen s nižší hrozbou (review P232 nález 5)
    auto better = [&](const CageAdvancePlan& r) {
        return r.valid && progress(r) >= 1 && !(forward && plan.blitzThreat <= r.blitzThreat);
    };
    auto say = [&](const char* what, const CageAdvancePlan& p) {
        if (dbg)
            fprintf(stderr, "[cage] P232 %s: nosič (%d,%d) postup %d, hrozba rány %.2f (hranice %.2f, stát %.2f)\n", what,
                    carrier.position.x, carrier.position.y, p.valid ? progress(p) : 0, p.valid ? p.blitzThreat : -1.0, edge, stay);
    };
    // 1) vpřed s rizikem do hranice (dosavadní krok vpřed do hranice se nechá, je-li bezpečnější)
    if (edge > kSafeBlitzThreat && !(forward && plan.blitzThreat <= edge)) {
        CageAdvancePlan risky = pass(edge);
        if (better(risky)) {
            risky.riskAccepted = true;
            say("vpřed s rizikem do hranice", risky);
            return risky;
        }
    }
    if (forward && plan.blitzThreat <= edge) {
        plan.riskAccepted = true;
        say("vpřed s rizikem do hranice (dosavadní plán)", plan);
        return plan;
    }
    // 2) vpřed, není-li horší než stát — jen když dosavadní plán nemá pole do hranice (bezpečný krok stranou / ústup
    //    má přednost před krokem vpřed s hrozbou 0,49 jen proto, že stát je taky 0,49)
    const bool altWithinEdge = plan.valid && plan.step >= 1 && plan.blitzThreat <= edge;
    if (!altWithinEdge && stayNow() > edge) {
        CageAdvancePlan risky = pass(stay);
        if (better(risky)) {
            risky.riskAccepted = true;
            say("vpřed, není horší než stát", risky);
            return risky;
        }
        if (forward && plan.blitzThreat <= stay) {
            plan.riskAccepted = true;
            say("vpřed, není horší než stát (dosavadní plán)", plan);
            return plan;
        }
    }
    // 3) N3 (uživatel 23.11.2026: „zůstat stát je vždy horší než podstoupit riziko a jít kupředu — stejně jako předtím
    //    AI odmítala zvednout míč, protože je to riskantnější než nedělat nic a prohrát“). Dřív se krok vpřed nad hranicí
    //    i nad stáním nehrál a klec stála (g0035: hrozba 0,50 proti hranici 0,30). Teď vpřed i nad hranicí — po pásmech
    //    o 0,10 nahoru, aby se z kroků vpřed vzal ten v nejnižším pásmu hrozby (v pásmu nejdál). Stání s užitkem (tah na
    //    mlácení zdi těsně před klecí — N1) řeší řadič mimo tento plán.
    // N3b (uživatel 29.11.2026: „1 ano“; g0121: postup o 1 pole s hrozbou 0,53, stát 0,11, potřeba 4 tahů ze zbývajících 5):
    //   nad hranicí jen tehdy, když stání v tomto tahu stojí TD — potřeba tahů tempem klece (teamHasTimeSlack) se do
    //   zbývajících bez tohoto tahu nevejde. Jinak dostavba na místě (build vezme fill ze stání).
    if (extraFeatureOn(kN3bTimeBinds)) {
        int need = 0;
        teamHasTimeSlack(state, carrier, &need);
        const int turnsLeftIncl = turnsLeftInclOf(state, carrier.teamSide);
        if (need <= turnsLeftIncl - 1) {
            stayNow();                                                   // fillOut = dostavba na místě
            if (dbg)
                fprintf(stderr, "[cage] N3b vpřed nad hranicí ne: stání TD nestojí (potřeba %d, zbývá %d), stát %.2f\n",
                        need, turnsLeftIncl, stay);
            if (!forward) return plan;                                   // stranou / ústup / stání — beze změny
            plan.valid = false;                                          // build() pak vezme dostavbu ze stání (fillOut)
            plan.macros.clear();
            return plan;
        }
    }
    for (double lim = edge + 0.10; lim < 1.0 + 1e-9; lim += 0.10) {
        if (forward && plan.blitzThreat <= lim) break;   // dosavadní krok vpřed je v tomto pásmu — stačí
        CageAdvancePlan risky = pass(std::min(1.0, lim));
        if (risky.valid && progress(risky) >= 1) {
            risky.riskAccepted = true;
            say("vpřed nad hranicí", risky);
            return risky;
        }
    }
    if (forward) {
        plan.riskAccepted = true;
        say("vpřed nad hranicí (dosavadní plán)", plan);
        return plan;
    }
    say(plan.valid && plan.step >= 1 ? "vpřed nejde, dosavadní plán (stranou / vzad)" : "vpřed nejde, klec stojí", plan);
    return plan;
}


// Thin wrapper: run the planner, then record what it decided. Every number
// below used to be computed and discarded, which made "the cage crawls with
// nobody in front of it" undiagnosable -- there was no telling a plan that
// runs and chooses to crawl from one that bails out with TEMPO_INSUFFICIENT
// and hands the turn to search(). Those two want opposite fixes.
CageAdvancePlan CageAdvancePlanner::build(const GameState& state,
                                          const std::vector<int>& reservedPlayerIds,
                                          bool evenInScoringRange, bool riskyForwardAllowed) {
    n22Cache_ = -1;
    CageAdvancePlan plan = buildImpl(state, reservedPlayerIds, evenInScoringRange);
    CageAdvancePlan fillP232;                    // dostavba spočtená v P232 (stání), ať se nepočítá dvakrát
    if (riskyForwardAllowed && extraFeatureOn(kP232RiskyForward))
        plan = riskyForward(state, std::move(plan), reservedPlayerIds, evenInScoringRange, &fillP232);
    if (!plan.valid) {
        CageAdvancePlan fill = fillP232.valid ? std::move(fillP232) : buildFillOnly(state, reservedPlayerIds);
        if (fill.valid) {
            fill.n22Stand = plan.n22Stand;
            fill.requiredPace = plan.requiredPace;
            fill.achievablePace = plan.achievablePace;
            fill.rawAchievableStep = plan.rawAchievableStep;
            fill.resistance = plan.resistance;
            plan = std::move(fill);
        }
    }
    if (getenv("BB_CAGE_DEBUG"))
        fprintf(stderr, "[cage] build: risky=%d platný=%d verdikt %d krok %d rohů %d hrozba %s%.2f\n", (int)riskyForwardAllowed,
                (int)plan.valid, static_cast<int>(plan.verdict), plan.step, plan.filledCorners,
                plan.blitzThreatKnown ? "" : "NEZNÁMÁ ", plan.blitzThreat);
    TurnPlanRecord& r = currentTurnPlanRecord();
    r.written = true;
    r.verdict = static_cast<uint8_t>(plan.verdict);
    r.requiredPace = static_cast<float>(plan.requiredPace);
    r.achievablePace = static_cast<float>(plan.achievablePace);
    r.rawAchievableStep = static_cast<int8_t>(plan.rawAchievableStep);
    r.step = static_cast<int8_t>(plan.step);
    r.resistance = static_cast<int8_t>(plan.resistance);
    r.filledCorners = static_cast<int8_t>(plan.filledCorners);
    r.openCorners = static_cast<int8_t>(plan.openCorners);
    r.carrierGfi = static_cast<int8_t>(plan.carrierGfi);
    if (plan.n22Stand) r.n22Stand = 1;   // jen plán, kterým klec jde (hodnoticí volání N22 nevidí)
    if (plan.n22bStep) r.n22bStep = 1;
    // build() běží v tahu víckrát ⇒ přepsat pokaždé (review N23: jinak zůstala hodnota z dřívějšího volání)
    r.blitzThreat = plan.valid && plan.blitzThreatKnown ? static_cast<float>(plan.blitzThreat) : -1.0f;
    if (state.ball.isHeld && state.ball.carrierId > 0) {
        const Player& c = state.getPlayer(state.ball.carrierId);
        if (c.teamSide == state.activeTeam && c.isOnPitch()) {
            r.distToEndzone = static_cast<int16_t>(distToEndzone(c.position, c.teamSide));
            r.turnsLeft = static_cast<int16_t>(turnsLeftInclOf(state, c.teamSide));
            r.exposure = static_cast<int8_t>(std::min(
                127, cageExposure(state, c, plan.step > 0 ? plan.step : 1)));
        }
    }
    return plan;
}

CageAdvancePlan CageAdvancePlanner::buildImpl(const GameState& state,
                                          const std::vector<int>& reservedPlayerIds,
                                          bool evenInScoringRange) {

    CageAdvancePlan plan;

    // --- Trigger: our held ball, ADVANCE goal, movable carrier, cage built.
    // P154/K3 (06.10.2026): `evenInScoringRange` = klec smí postoupit i v tahu označeném
    // SCORE_BALL (nosič do MA + 2 od TD). Volá se jen tehdy, když hledání v takovém tahu
    // neskórovalo a chce tah ukončit (CageController::beforeEndTurn).
    const TurnGoal goal = classifyTurnGoal(state);
    if (goal != TurnGoal::ADVANCE_BALL &&
        !(evenInScoringRange && goal == TurnGoal::SCORE_BALL)) return plan;
    const Player& carrier = state.getPlayer(state.ball.carrierId);
    if (!carrier.canAct() || carrier.hasMoved || carrier.hasActed) return plan;

    TeamSide mySide = carrier.teamSide;
    int dx = forwardDx(mySide);
    auto legsAreSafe = [&](CageAdvancePlan& candPlan, int step, const AssignmentResult& assign) -> bool {
        candPlan.step = step;
        candPlan.filledCorners = assign.filled;
        candPlan.openCorners = assign.open;
        candPlan.gfiCorners = assign.gfi;

        // --- Macros. Base order: front movers, back movers, carrier last
        // (risk-last -- the screen forms before the carrier commits, and a GFI
        // carrier leg stays at the very end). Execution order is then
        // SITUATIONAL (user doctrine 2026-08-04): whoever stands on another
        // mover's target square goes first, so pile-ups untangle front-first
        // instead of deadlocking the walk.
        std::vector<Macro> macros;
        std::vector<bool> macroGfi;
        for (const auto& sa : assign.slots) {
            if (sa.playerId < 0 || sa.stayPut) continue;
            Macro m{MacroType::REPOSITION, sa.playerId, -1, sa.slot};
            m.cageManaged = true;
            macros.push_back(m);
            macroGfi.push_back(sa.needsGfi);
        }
        if (candPlan.step > 0) {   // cage-fill (step 0) never moves the carrier
            Macro cm{MacroType::REPOSITION, carrier.id, -1, assign.newCarrierPos};
            cm.gfiAllowance = candPlan.carrierGfi;
            cm.cageManaged = true;
            macros.push_back(cm);
            macroGfi.push_back(false);
        }
        // Dependency sort (stable): repeatedly pick the first not-yet-placed
        // macro whose target square is not the CURRENT position of another
        // unplaced mover. A cycle (mutual swaps) falls back to base order.
        {
            std::vector<Macro> ordered;
            std::vector<bool> orderedGfi;
            std::vector<size_t> left(macros.size());
            for (size_t i = 0; i < left.size(); ++i) left[i] = i;
            while (!left.empty()) {
                size_t pickAt = 0;
                bool found = false;
                for (size_t li = 0; li < left.size() && !found; ++li) {
                    const Macro& cand = macros[left[li]];
                    bool blocked = false;
                    for (size_t lj = 0; lj < left.size(); ++lj) {
                        if (lj == li) continue;
                        const Player& other = state.getPlayer(macros[left[lj]].playerId);
                        if (other.position == cand.targetPos) { blocked = true; break; }
                    }
                    if (!blocked) { pickAt = li; found = true; }
                }
                if (!found) pickAt = 0;  // cycle: fall back to base order
                ordered.push_back(macros[left[pickAt]]);
                orderedGfi.push_back(macroGfi[left[pickAt]]);
                left.erase(left.begin() + pickAt);
            }
            macros = std::move(ordered);
            macroGfi = std::move(orderedGfi);
        }

        // Probe each macro on the EVOLVING projection (item13 pattern) -- step
        // k's safety only means anything given steps 1..k-1 -- then execute it
        // there to advance the occupancy picture.
        GameState projected = state.clone();
        for (size_t i = 0; i < macros.size(); ++i) {
            const Macro& m = macros[i];
            // The carrier's GFI leg is an ACCEPTED dice risk (tempo emergency):
            // it gets the relaxed ceiling, everything else stays dice-free.
            double ceiling = SAFE_PTO;
            // P154 (07.10.2026): roh s dovedností Dodge smí cestou jeden úhyb na 2+ (s přehozem
            // 1/36 = 2,8 %). Strop „bez hodu“ (2 %) elfům klec znemožňoval: vázaný elf odchází
            // úhybem na 2+ běžně (v partii 22 z 22), a plánovač kvůli němu zahodil krok — elfové
            // měli po tahu průměrně 1,1 rohu. Úhyby na 4+ a horší dál zastavuje strop P149;
            // úhyb na 3+ s přehozem (11 %) touto mezí neprojde. Nosiče se to netýká.
            if (m.playerId != carrier.id && state.getPlayer(m.playerId).hasSkill(SkillName::Dodge)) {
                ceiling = SAFE_PTO_DODGE_SKILL;
            }
            if (m.gfiAllowance == 1) ceiling = SAFE_PTO_GFI1;
            else if (m.gfiAllowance >= 2) ceiling = SAFE_PTO_GFI2;
            auto pr = probeMacro(projected, m);
            if (pr.pto > ceiling || pr.meanActions < 0.5) {
                if (getenv("BB_CAGE_DEBUG")) {
                    fprintf(stderr, "[cage DICEY] leg %zu/%zu player=%d gfi=%d "
                            "pto=%.3f ceil=%.3f meanActs=%.2f target=(%d,%d)\n",
                            i, macros.size(), m.playerId, m.gfiAllowance,
                            pr.pto, ceiling, pr.meanActions,
                            m.targetPos.x, m.targetPos.y);
                }
                candPlan.verdict = CageAdvanceVerdict::DICEY;
                candPlan.diceyLegIdx = static_cast<int>(i);
                candPlan.diceyPto = pr.pto;
                candPlan.diceyCeil = ceiling;
                candPlan.diceyMeanActs = pr.meanActions;
                candPlan.diagMacros = macros;
                candPlan.diagMacroCornerGfi.assign(macroGfi.begin(), macroGfi.end());
                return false;
            }
            // Execute on the projection. The macro is probed within its risk
            // ceiling, but the expansion still rolls real dice -- retry before
            // giving up on the plan (GFI legs fail a real fraction of attempts,
            // so they get more retries; the RISK is priced above, the retries
            // just need one clean sample to keep projecting).
            bool ok = false;
            int attempts = m.gfiAllowance > 0 ? 8 : 3;
            for (int attempt = 0; attempt < attempts && !ok; ++attempt) {
                GameState next = projected.clone();
                auto r = greedyExpandMacro(next, m, dice_);
                if (r.turnover || next.phase != GamePhase::PLAY ||
                    next.activeTeam != state.activeTeam) {
                    continue;
                }
                const Player& moved = next.getPlayer(m.playerId);
                int miss = moved.position.distanceTo(m.targetPos);
                // Movers must ARRIVE; the single 1-GFI corner walks dice-free
                // and may stop one square short (closes next turn -- header).
                int allowed = macroGfi[i] ? 1 : 0;
                if (miss > allowed) continue;
                projected = std::move(next);
                ok = true;
            }
            if (!ok) {
                if (getenv("BB_CAGE_DEBUG")) {
                    GameState dbg = projected.clone();
                    auto r = greedyExpandMacro(dbg, m, dice_);
                    const Player& moved = dbg.getPlayer(m.playerId);
                    fprintf(stderr, "[cage EXEC-FAIL] leg %zu/%zu player=%d gfi=%d "
                            "target=(%d,%d) endpos=(%d,%d) to=%d phase=%d acts=%zu\n",
                            i, macros.size(), m.playerId, m.gfiAllowance,
                            m.targetPos.x, m.targetPos.y, moved.position.x,
                            moved.position.y, (int)r.turnover, (int)dbg.phase,
                            r.actions.size());
                }
                candPlan.verdict = CageAdvanceVerdict::DICEY;
                candPlan.diceyLegIdx = static_cast<int>(i);
                candPlan.diceyPto = pr.pto;
                candPlan.diceyCeil = ceiling;
                candPlan.diceyMeanActs = pr.meanActions;
                candPlan.diceyExecFail = true;
                candPlan.diagMacros = macros;
                candPlan.diagMacroCornerGfi.assign(macroGfi.begin(), macroGfi.end());
                return false;
            }
        }

        candPlan.planValue = evaler_.evaluateLeaf(projected, mySide);
        if (projected.ball.isHeld && projected.ball.carrierId == carrier.id) {
            candPlan.blitzThreat = bb::blitzThreat(projected, projected.getPlayer(carrier.id));
            candPlan.blitzThreatKnown = true;
        }
        candPlan.macros = std::move(macros);
        candPlan.verdict = CageAdvanceVerdict::PLAN_READY;
        candPlan.valid = true;
        return true;
    };

    // ⭐⭐⭐ P174 (uživatel 08.10.2026: „cíl klece byl vždy — pokud stavíme klec, musí mít čtyři
    //   čisté rohy a nosiče uprostřed — zbytek není klec“; k hledání jen po přímce: „už jsem také
    //   několikrát chtěl, ať se opraví“). PLÁNOVAČ HLEDÁ POLE, NE KROK: všechna pole, kam nosič
    //   dojde bez hodu (bez GFI), kde nestojí v zóně soupeře a ne u postranní čáry; bere jen ta,
    //   kde čtyři různí hráči dojdou bez hodu na čtyři rohy a ŽÁDNÝ roh neleží v zóně soupeře.
    //   Z nich to nejdál vpřed (při shodě blíž středu). Dosud: krok jen rovně (od 07.10. o řádek
    //   vedle), dva až tři rohy se braly jako klec a čistota rohu se nekontrolovala — čtyři čisté
    //   rohy po tahu jen ve 29 % tahů, ačkoli takové pole existuje v 95,6 % kol (měření 19.08.).
    //   Když čistá klec nikde nevyjde, pokračuje se dosavadním postupem (nejmenší zlo).
    if (cageFeatureOn(kFeatCleanCageSearch)) {
        struct Cand { Position sq; int progress; AssignmentResult a; };
        const int budget = static_cast<int>(carrier.movementRemaining);
        // Kandidáti s postupem v daném rozmezí (vpřed ≥ 1; při ústupu ≤ 0).
        auto collect = [&](int minProgress, int maxProgress) {
            std::vector<Cand> out;
            for (int x = carrier.position.x - budget; x <= carrier.position.x + budget; ++x) {
                for (int y = carrier.position.y - budget; y <= carrier.position.y + budget; ++y) {
                    const Position sq{static_cast<int8_t>(x), static_cast<int8_t>(y)};
                    if (!sq.isOnPitch() || sq == carrier.position) continue;
                    const int progress = (sq.x - carrier.position.x) * dx;
                    if (progress < minProgress || progress > maxProgress) continue;
                    if (cageFeatureOn(kFeatSideline) && withinSidelineRows(sq.y, kCarrierSidelineRows) &&
                        std::abs(sq.y - 7) >= std::abs(carrier.position.y - 7) &&
                        !n4bEdgeCageOk(state, carrier, sq, 1, riskyLimit_)) continue;   // N4b: kraj v tísni (tryAssign hlídá zbytek)
                    if (countTacklezones(state, sq, mySide, carrier.id) > 0) continue;
                    // > 0 = cesta přes hod. Záměrně NE „!= 0“: −1 vrací i pole, na kterém teď stojí
                    // spoluhráč, a ten ho v plánu napřed uvolní (test CarrierTargetBlockedByTeammate…).
                    // Pole opravdu nedosažitelná vyřadí až drahá zkouška (legsAreSafe).
                    if (pathFailProb(state, carrier, sq, budget, Position{-1, -1}) > 0.0) continue;
                    const int step = carrier.position.distanceTo(sq);
                    AssignmentResult a = tryAssign(state, carrier, step, reservedPlayerIds, 0, true, &sq);
                    if (!a.feasible || a.filled - a.gfi < 2) continue;
                    out.push_back({sq, progress, std::move(a)});
                }
            }
            return out;
        };
        // jen vpřed; přeskupení na místě řeší dostavba klece
        std::vector<Cand> cands = collect(1, 99);
        // Pořadí, ve kterém se kandidáti zkoušejí (zkouška je drahá): napřed čtyři čisté rohy,
        // pak víc stojících rohů, pak dál vpřed, pak blíž středu.
        auto clean4 = [](const Cand& c) { return c.a.filled - c.a.gfi >= 4 && c.a.dirty == 0; };
        std::stable_sort(cands.begin(), cands.end(), [&](const Cand& p, const Cand& q) {
            if (clean4(p) != clean4(q)) return clean4(p);
            if (p.progress != q.progress) return p.progress > q.progress;
            const int fp = p.a.filled - p.a.gfi, fq = q.a.filled - q.a.gfi;
            if (fp != fq) return fp > fq;
            return std::abs(p.sq.y - 7) < std::abs(q.sq.y - 7);
        });
        // ⭐ Vybírá se podle toho, JAK DOBROU RÁNU na nosiče soupeř po tahu bude mít (blitzThreat),
        //   ne podle počtu rohů: nejdál vpřed mezi poli, kde soupeř na nosiče nedosáhne nebo má
        //   nejvýš ránu „dvě kostky, vybírá nosič“ (≤ 0,15). Uživatel 08.10.: „bojím se, že změnou
        //   pro čistou klec nebo nic se dostaneš do situace, kdy pohyb klece zpomalíš tak, že
        //   nedojde s trpaslíky vůbec“ — proto není podmínkou čistá klec, ale bezpečný nosič.
        const double kSafeThreat = kSafeBlitzThreat;
        // Mez hrozby, do které předvýběr a zkouška pole berou; P232 ji zvedá (vpřed i s rizikem).
        double limit = riskyLimit_ > 0.0 ? riskyLimit_ : kSafeThreat;
        // LEVNÝ PŘEDVÝBĚR: hrozba rány na desce, kde hráči rovnou stojí na přidělených polích
        // (bez zkoušení cest kostkami). Drahá zkouška „dojdou tam bez hodu a v tomto pořadí“
        // (48 pokusů na každý přesun) se pak dělá jen pro nejlepší kandidáty — první verze
        // zkoušela všechny a jeden plán trval i desítky sekund.
        struct Ranked { const Cand* c; double threat; };
        std::vector<Ranked> ranked;
        // Předvýběr je drahý (pro každého soupeře v dosahu hledání cesty na každé pole u nosiče) ⇒
        // jen prvních 24 kandidátů v pořadí výš a s koncem výpočtu, jakmile hrozba mez překročí.
        // (Bez omezení trval jeden plán při 80 kandidátech ~10 s.)
        // N4b: pole na samém kraji se bere jen do hranice kroku vpřed (forwardRiskEdge), ne do pásem až 1,0 — jinak by ho
        //   ve třetím průchodu P232 (mez roste po 0,10 až k 1,0) nepřevážila žádná hrozba, ani vysurfování z díry.
        auto limitAt = [&](Position sq) {
            return (extraFeatureOn(kN4bEdgeCage) && (sq.y == 0 || sq.y == 14)) ? std::min(limit, forwardRiskEdge(state, carrier)) : limit;
        };
        auto screen = [&](const Cand& c) {
            GameState proj = state.clone();
            for (const auto& sa : c.a.slots) {
                if (sa.playerId < 0 || sa.stayPut || sa.needsGfi) continue;
                Player& mv = proj.getPlayer(sa.playerId);
                mv.position = sa.slot;
                mv.state = PlayerState::STANDING;
            }
            proj.getPlayer(carrier.id).position = c.sq;
            proj.ball = BallState::carried(c.sq, carrier.id);
            const double lim = limitAt(c.sq);
            const double t = bb::blitzThreat(proj, proj.getPlayer(carrier.id), lim);
            if (t <= lim) ranked.push_back({&c, t});
        };
        // ⭐⭐ P177 (uživatel 08.10.2026: „rychlejší týmy mohou s klecí dojít spíše bezpečně než co
        //   nejdál — např. skaveni proti orkům, protože pak jim zbyde dost pohybu na TD později“;
        //   „skaveni a elfové stihnou TD za 2 kola … trpaslíci za 6“). ČASOVÁ REZERVA z pohybu, ne
        //   z rasy: kolik tahů tým na TD potřebuje = zbytek cesty po tempu klece (pomalejší z
        //   nosiče a typického spoluhráče, odpor soupeře bere zhruba polovinu kroku — trpaslíci
        //   změřeni 1,1–2,3 pole na tah) + poslední tah na doběh nosiče. Má-li tým rezervu i po
        //   tahu bez postupu a s jedním tahem v záloze, vybírá se NEJBEZPEČNĚJŠÍ pole (hrozba
        //   rány po dvacetinách), teprve pak nejdál; bez rezervy nejdál mezi bezpečnými, jako dosud.
        bool hasSlack = false;
        if (cageFeatureOn(kFeatSlackSafety)) {
            int need = 0, pace = 0;
            hasSlack = teamHasTimeSlack(state, carrier, &need, &pace);
            if (getenv("BB_CAGE_DEBUG")) {
                fprintf(stderr, "[cage] časová rezerva: potřebuje %d tahů (tempo %d), zbývá %d => %s; chybí %d polí, hranice vpřed %.2f\n",
                        need, pace, turnsLeftInclOf(state, mySide), hasSlack ? "rezerva" : "bez rezervy",
                        missingSquares(state, carrier), forwardRiskEdge(state, carrier));
            }
        }
        const size_t kScreenCap = 24;
        CageAdvancePlan best;
        bool haveBest = false;
        int bestProgress = -1;
        int tried = 0;
        // Zkouška kandidátů z předvýběru: seřadit a první čtyři projít draze (cesty, pořadí, hrozba).
        // N22 (viz krokovou větev níž): ve fázi 2 napřed pole, kam dojdou všechny 4 rohy; nejdál vpřed až mezi nimi
        bool fourFirst = n22Applies(state, carrier, reservedPlayerIds);   // pro ústup P187 se vypne (níž)
        auto four = [](const Cand& c) { return c.a.filled - c.a.gfi >= 4; };
        auto tryRanked = [&]() {
            std::stable_sort(ranked.begin(), ranked.end(), [&](const Ranked& p, const Ranked& q) {
                if (fourFirst && four(*p.c) != four(*q.c)) return four(*p.c);
                // N3 (uživatel 23.11.2026: „i když není nouze postupovat co nejvíce kupředu a bankovat“): dřív se s časovou
                //   rezervou bralo napřed nejbezpečnější pole — klec pak šla po 1–2 polích. Teď vždy nejdál vpřed.
                return p.c->progress > q.c->progress;                  // nejdál vpřed; při shodě pořadí výš
            });
            int n = 0;
            for (const Ranked& r : ranked) {
                if (++n > 4) break;
                ++tried;
                CageAdvancePlan candidate = plan;
                candidate.carrierGfi = 0;
                if (!legsAreSafe(candidate, carrier.position.distanceTo(r.c->sq), r.c->a)) continue;
                if (candidate.blitzThreat > limitAt(r.c->sq)) continue;
                best = std::move(candidate);
                bestProgress = r.c->progress;
                haveBest = true;
                return;
            }
        };
        for (size_t i = 0; i < cands.size() && i < kScreenCap; ++i) screen(cands[i]);
        tryRanked();
        // ⭐ P178 (uživatel 08.10.2026: „když nosič nemůže skórovat ani být v bezpečí — nesmí nastat“):
        //   prvních 24 polí „nejdál vpřed“ jsou u rychlého nosiče (dosah 7–9, kandidátů i 80) samá
        //   pole u soupeře. Když z nich bezpečný plán nevyšel, bližší pole se vůbec nezkoušela a
        //   plán spadl do „nejmenšího zla“ — nosič pak stál mimo klec v dosahu rány. Teď se v tom
        //   případě projde dalších 24 polí rovnoměrně ze VŠECH vzdáleností vpřed (z každé napřed
        //   nejlepší, pak druhé nejlepší …; pořadí uvnitř vzdálenosti je to výš).
        //   Review 08.10.: podmínkou je „plán nevyšel“, ne „předvýběr je prázdný“ — levný předvýběr
        //   je optimistický a pole, která jím prošla, mohou padnout až v drahé zkoušce.
        if (!haveBest && cands.size() > kScreenCap && cageFeatureOn(kFeatScreenSpread)) {
            ranked.clear();
            std::map<int, std::vector<const Cand*>, std::greater<int>> byProgress;
            for (size_t i = kScreenCap; i < cands.size(); ++i) byProgress[cands[i].progress].push_back(&cands[i]);
            size_t done = 0;
            for (size_t rank = 0; done < kScreenCap; ++rank) {
                bool any = false;
                for (const auto& [prog, v] : byProgress) {
                    (void)prog;
                    if (rank >= v.size() || done >= kScreenCap) continue;
                    any = true;
                    ++done;
                    screen(*v[rank]);
                }
                if (!any) break;
            }
            tryRanked();
        }
        // P232 druhý průchod (build → riskyForward): jen pole vpřed do meze riskyLimit_, nic dalšího.
        if (riskyLimit_ > 0.0) return haveBest ? best : plan;
        // N22: bezpečné pole vpřed má méně než 4 rohy, ale na místě 4 stojí ⇒ klec stojí (build() ji dostaví na místě)
        std::vector<Macro> marks;
        if (haveBest && fourFirst && best.filledCorners - best.gfiCorners < 4 &&
            n22bMarkers(state, carrier, best, reservedPlayerIds, marks)) {
            best.n22bStep = true;                          // N22b: krok se 3 rohy, 4. hráč označí soupeře s AG ≤ 2
            best.macros.insert(best.macros.end(), marks.begin(), marks.end());
        }
        if (haveBest && fourFirst && best.filledCorners - best.gfiCorners < 4 && !best.n22bStep) {
            if (getenv("BB_CAGE_DEBUG"))
                fprintf(stderr, "[cage] N22: vpřed jen %d rohy, na místě 4 — klec stojí\n", best.filledCorners - best.gfiCorners);
            CageAdvancePlan stand = plan;
            stand.verdict = CageAdvanceVerdict::NOT_APPLICABLE;
            stand.n22Stand = true;
            return stand;
        }
        if (haveBest) {
            if (getenv("BB_CAGE_DEBUG")) {
                fprintf(stderr, "[cage] bezpečná klec: nosič (%d,%d) vpřed o %d, rohů %d, hrozba rány %.2f, kandidátů %zu\n",
                        carrier.position.x, carrier.position.y, bestProgress, best.filledCorners - best.gfiCorners,
                        best.blitzThreat, cands.size());
            }
            return best;
        }
        // ⭐ P187 (nález testu invariantu 08.10.2026; uživatel: „když nosič nemůže skórovat ani být
        //   v bezpečí — nesmí nastat“; stavy útoku: „sestaví se klec, klec postupuje…“). Bezpečné
        //   pole vpřed není a nosič tam, kde stojí, čelí dobré ráně ⇒ klec se SESTAVÍ tam, kde to
        //   jde bezpečně — stranou nebo o pár polí vzadu, u spoluhráčů (co nejmenší ústup). Dosud
        //   se hledalo jen vpřed a plán spadl do „nejmenšího zla“: pomalý nosič bez klece popošel
        //   k soupeři se dvěma rohy (hrozba 0,33), ačkoli o pole vzadu vyšla klec se čtyřmi.
        //   Když nosiče ochrání už DOSTAVBA NA MÍSTĚ (hrozba po ní ≤ 0,15), neustupuje se.
        std::vector<Cand> back;
        bool unsafeHere = !haveBest && cageFeatureOn(kFeatSafeRetreat) &&
                          bb::blitzThreat(state, carrier, kSafeThreat) > kSafeThreat;
        if (unsafeHere) {
            CageAdvancePlan fill = buildFillOnly(state, reservedPlayerIds);
            if (fill.valid && fill.blitzThreat <= kSafeThreat) {
                // nosič stojí, klec se kolem něj dostaví a je v bezpečí — místo kroku vpřed do rány
                if (getenv("BB_CAGE_DEBUG")) {
                    fprintf(stderr, "[cage] vpřed bezpečno není, dostavba na místě ano (hrozba %.2f) — klec se dostaví a stojí\n", fill.blitzThreat);
                }
                return fill;
            }
        }
        if (unsafeHere) {
            back = collect(-budget, 0);
            std::stable_sort(back.begin(), back.end(), [&](const Cand& p, const Cand& q) {
                if (p.progress != q.progress) return p.progress > q.progress;      // co nejmenší ústup
                if (clean4(p) != clean4(q)) return clean4(p);
                return std::abs(p.sq.y - 7) < std::abs(q.sq.y - 7);
            });
            ranked.clear();
            for (size_t i = 0; i < back.size() && i < kScreenCap; ++i) screen(back[i]);
            fourFirst = false;   // ústup P187: co nejmenší, N22 řazení se na něj nevztahuje (review 30.11.)
            tryRanked();
            if (haveBest && getenv("BB_CAGE_DEBUG")) {
                fprintf(stderr, "[cage] klec se staví stranou / vzadu: nosič (%d,%d) o %d, hrozba rány %.2f\n",
                        carrier.position.x, carrier.position.y, bestProgress, best.blitzThreat);
            }
            if (haveBest) return best;
        }
        if (getenv("BB_CAGE_DEBUG")) {
            fprintf(stderr, "[cage] bezpečné pole pro klec nevyšlo (kandidátů %zu, bezpečných %zu, zkoušeno %d)\n", cands.size(), ranked.size(), tried);
        }
        // P177: bezpečné pole není a tým má časovou rezervu ⇒ do nebezpečí se nejde; klec se
        // dostaví na místě (build() → dostavba) a postoupí, až to půjde bezpečně nebo dojde rezerva.
        // ⚠️ Jen když je nosič v bezpečí TAM, KDE STOJÍ. Stojí-li v dosahu dobré rány a bezpečné pole
        //   není, čekáním o míč přijde („pokud hrozí blitz na nosiče a ztráta — je lepší dát TD
        //   dříve“) ⇒ pokračuje se dosavadním postupem co nejdál. První verze stála i tehdy:
        //   skaven 60 → 47 TD, soupeř skóroval první 46 → 57 (160 poločasů).
        // N3 (uživatel 23.11.2026: „1 ano“ — rezerva nesmí dovolit stání): dřív zde s časovou rezervou a nosičem v bezpečí
        //   klec stála („rezerva a nosič je v bezpečí — klec stojí“, 11 z 19 tahů rozboru M11). Teď plán pokračuje
        //   a P232 (riskyForward) zkusí krok vpřed do hranice forwardRiskEdge.
    }
    for (auto& d : carrier.position.getAdjacent()) {
        if (!d.isOnPitch()) continue;
        if (std::abs(d.x - carrier.position.x) != 1 ||
            std::abs(d.y - carrier.position.y) != 1) continue;
        const Player* p = state.getPlayerAtPosition(d);
        if (p && p->teamSide == mySide && p->state == PlayerState::STANDING)
            plan.builtCorners++;
    }
    // No minimum on ALREADY-built corners (user standard 2026-08-04: "build
    // a proper cage, always"): the cage is built AT THE CARRIER'S TARGET
    // square from whoever can reach the slots. builtCorners stays a
    // diagnostic; tryAssign's feasibility (>= TRIGGER_MIN_CORNERS slots
    // FILLED after the move, never degrading a standing cage) is the gate.

    // --- Tempo: computed, never a constant (constraint 1). Same
    // turnsLeft = 9 - turnNumber schedule simulate()'s idealDist pacing uses.
    int dist = distToEndzone(carrier.position, mySide);
    int turnsLeft = turnsLeftInclOf(state, mySide);
    // DIAG/EXPERIMENT (2026-08-06 tempo doctrine A/B, config_.cageGrind,
    // DEFAULT OFF -- no behavior change in production): option (a) "grind".
    // When the schedule cannot be met, push the cage at the max DICE-FREE
    // achievable step anyway instead of returning TEMPO_INSUFFICIENT.
    // Grind never spends carrier GFI: the schedule is unmeetable, so dice
    // risk buys nothing (banking never buys dice risk -- doctrine above).
    //
    // 2026-08-11: the "walk as far as you safely can when the schedule cannot
    // be met" branch is no longer config-gated. The user's hierarchy is
    // advance -> fill -> never a solo run, and his stated preference is "move
    // more squares forward when it is possible". Bailing out of the advance
    // put the turn back in search()'s hands, which manages 1.73 squares
    // against this planner's 5.00; now that a cage-FILL fallback exists
    // underneath, the branch below is the middle tier of that hierarchy
    // rather than an alternative to giving up.
    //
    // The 08-10 A/B that measured cageGrind at zero compared it against
    // fallback-to-search with no fill underneath, so it does not settle this
    // arrangement -- it still owes its own A/B.
    const bool grind = true;
    int usable = turnsLeft - RESERVE_TURNS;
    if (usable < 1) {
        if (!grind) {
            plan.verdict = CageAdvanceVerdict::TEMPO_INSUFFICIENT;
            return plan;
        }
        usable = 1;  // grind: keep the pace math defined; tempoFail below
    }
    plan.requiredPace = static_cast<double>(dist) / usable;

    // Opponent resistance in the advance corridor (constraint 1): each
    // screen body ahead costs an extra arc/block, i.e. pace. Hoisted out of
    // the planner on 08-18 (K9b) so it exists even when the gate does not run
    // -- ONE definition, used both here and by the per-turn snapshot.
    plan.resistance = corridorResistance(state, carrier, mySide);
    int penalty = std::min(2, (plan.resistance + 1) / 2);

    // Role-achievable raw step: the largest step the actual corner
    // assignment (incl. reformation reach and the GFI rules) sustains. The
    // ceiling comes from the CARRIER'S REAL MA (+ the GFI emergency reach),
    // never a constant -- corner sustainability emerges from tryAssign's
    // per-slot reach checks (user constraint 2026-08-03/04).
    AssignmentResult assign;
    int maxNoGfi = static_cast<int>(carrier.movementRemaining);
    for (int step = maxNoGfi + CARRIER_GFI_MAX; step >= 1; --step) {
        AssignmentResult a = tryAssign(state, carrier, step, reservedPlayerIds);
        if (a.feasible) {
            assign = std::move(a);
            plan.rawAchievableStep = step;
            break;
        }
    }
    plan.achievablePace = plan.rawAchievableStep - penalty;
    if (plan.rawAchievableStep < 1) {
        // No step has a feasible cage at the destination (not enough bodies
        // in reach) -- a formation problem, not a schedule one.
        plan.verdict = CageAdvanceVerdict::NOT_APPLICABLE;
        return plan;
    }
    const bool tempoFail = (plan.achievablePace < 1.0 ||
                            plan.achievablePace + 1e-9 < plan.requiredPace);
    if (tempoFail && !grind) {
        plan.verdict = CageAdvanceVerdict::TEMPO_INSUFFICIENT;
        return plan;
    }

    // Final step -- "bank while the corridor is clear" (user doctrine
    // 2026-08-04, applies to ALL bash-style drives, not just dwarfs):
    // resistance arrives MID-drive almost always, so a clear corridor is
    // walked at MAX dice-free pace to build schedule cushion; end-of-drive
    // overshoot is the existing stall logic's job. With opponents already
    // in the corridor the plan reverts to schedule pace (grind). Carrier
    // GFI squares are spent ONLY when the schedule cannot be met within
    // plain MA (tempo emergency) -- banking never buys dice risk.
    int finalStep;
    int scheduleStep = 1;   // hoisted: the exposure pass below needs the
                            // shortest step that still meets the schedule
    if (tempoFail) {
        // Grind branch (config_.cageGrind only): max dice-free step, no GFI.
        plan.grindMode = true;
        plan.carrierGfi = 0;
        finalStep = std::min(plan.rawAchievableStep, maxNoGfi);
        if (finalStep < 1) {
            plan.verdict = CageAdvanceVerdict::TEMPO_INSUFFICIENT;
            return plan;
        }
    } else {
        scheduleStep = std::clamp(static_cast<int>(std::ceil(plan.requiredPace - 1e-9)),
                                  1, static_cast<int>(plan.achievablePace));
        int bankStep = std::min(plan.rawAchievableStep, maxNoGfi);
        finalStep = (plan.resistance == 0) ? std::max(scheduleStep, bankStep)
                                           : scheduleStep;
        plan.carrierGfi = std::clamp(finalStep - maxNoGfi, 0, CARRIER_GFI_MAX);
    }

    // Pick the least exposed destination among the steps that cost us nothing.
    // Until now the planner had no notion of tackle zones at all -- corner
    // slots were purely geometric -- so the cage routinely parked itself
    // inside them.
    //
    // The bounds are the whole design, because tempo is the one thing we must
    // not trade away: we score in only 18-35% of matches, so reaching the
    // endzone at all is the binding constraint.
    //   upper: never add a GFI, never exceed what the corners can sustain;
    //   lower: never drop below the schedule -- but banking IS negotiable,
    //          since a banked square is a bonus and an unmarked carrier is
    //          not. In grind mode the schedule is already unmeetable, so
    //          shortening is off the table entirely.
    {
        const int loStep = tempoFail ? finalStep : std::min(scheduleStep, finalStep);
        const int hiStep = (plan.carrierGfi > 0)
                               ? finalStep
                               : std::min(plan.rawAchievableStep, maxNoGfi);
        int bestStep = finalStep;
        int bestExposure = cageExposure(state, carrier, finalStep);
        for (int s = hiStep; s >= loStep; --s) {   // ties keep the longer step
            if (s == finalStep) continue;
            const int e = cageExposure(state, carrier, s);
            if (e >= bestExposure) continue;
            if (!tryAssign(state, carrier, s, reservedPlayerIds).feasible) continue;
            bestStep = s;
            bestExposure = e;
        }
        finalStep = bestStep;
    }

    if (finalStep != plan.rawAchievableStep) {
        AssignmentResult a = tryAssign(state, carrier, finalStep, reservedPlayerIds);
        if (!a.feasible && plan.grindMode) {
            // grind: walk down to any feasible dice-free step
            for (int s = finalStep - 1; s >= 1 && !a.feasible; --s) {
                AssignmentResult a2 = tryAssign(state, carrier, s, reservedPlayerIds);
                if (a2.feasible) { a = std::move(a2); finalStep = s; }
            }
        }
        if (!a.feasible) {
            plan.verdict = CageAdvanceVerdict::TEMPO_INSUFFICIENT;
            return plan;
        }
        assign = std::move(a);
    }
    // ⭐ P154/K2 (06.10.2026): KDYŽ NEJDELŠÍ KROK NEVYJDE BEZ HODU, ZKUSIT KRATŠÍ.
    //   Dosud: jeden roh nedošel bez hodu (DICEY) ⇒ zahodil se CELÝ plán a klec nešla nikam;
    //   hledání pak pohnulo nosičem samotným a tah ukončilo (partie 02.10., tahy 5 a 7:
    //   krok 6, roh s 94 % / 85 % na turnover; uživatel v téže pozici postoupil o 2 pole
    //   se čtyřmi rohy). V celých hrách 30 ze 155 tahů s míčem (kniha P154).
    //   Teď: stejná kontrola „bez hodu“ pro krok finalStep, finalStep-1, … 1; bere se první,
    //   který projde. Když neprojde žádný, vrací se verdikt prvního pokusu (diagnostika).

    // ⭐ P154 (07.10.2026, uživatel: „hledej způsoby, jak zlepšit to, aby byla čistá klec na
    //   konci tahu“): ČISTÁ KLEC MÁ PŘEDNOST PŘED DÉLKOU KROKU. Nejdelší bezpečný krok se
    //   čtyřmi rohy se bere hned. Vyjde-li jen se dvěma nebo třemi, zkouší se dál kratší kroky
    //   (ne pod tempo, které rozvrh vyžaduje) a bere se ten s nejvíc rohy; při shodě delší.
    //
    // ⭐ P154 (07.10.2026, uživatel: „zkus dokončit co nejvíc možností ke zlepšení stavění čisté
    //   klece na konci tahu“):
    //   (1) KROK ŠIKMO — nevyjde-li krok rovně se čtyřmi rohy (na poli rohu leží tělo, stojí
    //       soupeř), zkusí se tentýž krok zakončený o řádek vedle, napřed směrem ke středu.
    //   (2) KROK NESMÍ MÍT MÉNĚ ROHŮ NEŽ KLEC NA MÍSTĚ, dokud rozvrh čekání snese. Změřeno
    //       07.10. (40 poločasů TV1500): jakmile plánovač přestal padat na hráčích vázaných
    //       v zóně, začal brát kroky se třemi rohy a opouštěl kvůli nim stojící čistou klec —
    //       čistých tahů trpaslíků 54 → 45 %. „Snese čekání“ = i s o tah méně stačí tempo,
    //       které klec umí (dist / (usable − 1) ≤ achievablePace).
    // P169 (07.10.2026): roh „na GFI“ smí zůstat pole před cílem a dojde až příští tah (viz
    // hlavička) — tento tah tedy rohem NENÍ. Plán s ním hlásil čtyři rohy a klec měla tři
    // (45 tahů „plán se čtyřmi rohy“ skončilo s méně rohy, 80 poločasů trpaslíků). Pro volbu
    // kroku a pro „klec je čistá“ se počítají jen rohy, které opravdu stojí.
    auto standing = [](const CageAdvancePlan& p) { return p.filledCorners - p.gfiCorners; };
    const AssignmentResult stayAssign = tryAssign(state, carrier, 0, reservedPlayerIds);
    const int stayFilled = stayAssign.filled - stayAssign.gfi;
    const bool canWait = usable >= 2 &&
                         static_cast<double>(dist) / (usable - 1) <= std::max(1.0, plan.achievablePace) + 1e-9;
    const int towardMiddle = (carrier.position.y < 7) ? 1 : -1;
    // ⭐ P131 / P169 krok 7 (uživatel 07.10.2026: „nezapomeň ani na situaci z naší hry, kdy nosič
    //   stál vedle okraje hřiště a byl vysurfován — a při Frenzy i z pole vedle okraje“).
    //   Nosič končí tah aspoň DVĚ pole od postranní čáry (řádky 2–12): z řádku 2 ho ani dvě
    //   odtlačení (Frenzy) do diváků nedostanou a rohy klece nestojí na krajním řádku. Stojí-li
    //   u kraje už teď, zkouší se napřed krok šikmo ke středu; krok, který by ho ke kraji
    //   přivedl, se nebere.
    auto nearSideline = [](int y) { return cageFeatureOn(kFeatSideline) && withinSidelineRows(y, kCarrierSidelineRows); };
    const bool carrierAtSideline = nearSideline(carrier.position.y);
    const int dyOrder[3] = {carrierAtSideline ? towardMiddle : 0, carrierAtSideline ? 0 : towardMiddle,
                            -towardMiddle};
    CageAdvancePlan bestSafe;
    bool haveSafe = false;
    CageAdvancePlan firstTry;
    bool haveFirst = false;
    // ⭐ N22 (rozbor ab14 30.11.2026: plán se 4 rohy ⇒ klec po tahu celá v 95 %; plán se 3 rohy ⇒ neúplná v 32 %; uživatel:
    //   „4 rohy mají přednost, pokud jdou provést — budou se hodit, že jsou blízko“, i když by nosič po kroku se 3 rohy byl
    //   v bezpečí). Jen ve fázi 2 — na nosiče teď někdo dosáhne; bez hrozby (fáze 1) klec spěchá vpřed i se 3 rohy
    //   (uživatel 08.10.: „nutné je rozlišit soupeř dosáhne / nedosáhne na nosiče“). Podmínky v n22Applies.
    const bool fourFirst = n22Applies(state, carrier, reservedPlayerIds);
    for (int step = finalStep; step >= 1; --step) {
        // pod požadované tempo kvůli rohům ne — leda by krok měl méně rohů, než kolik jich stojí (N22: než čtyři)
        if (haveSafe && step < scheduleStep && standing(bestSafe) >= stayFilled && !(fourFirst && standing(bestSafe) < 4))
            break;
        for (int dy : dyOrder) {
            if (nearSideline(carrier.position.y + dy) &&
                (!carrierAtSideline || dy == -towardMiddle)) continue;   // ke kraji ne
            AssignmentResult a;
            if (step == finalStep && dy == 0) {
                a = assign;
                // P169 krok 4 (07.10.2026): ani NEJDELŠÍ krok nesmí nosiče postavit do zóny
                // soupeře — dosud to hlídaly jen kratší kroky (po tahu s nosičem vedle soupeře
                // přišel míč ve 39 % případů, jinak v 9 %).
                if (cageFeatureOn(kFeatMarkers) && countTacklezones(state, a.newCarrierPos, mySide) > 0) continue;
            } else {
                a = tryAssign(state, carrier, step, reservedPlayerIds, dy);
                if (!a.feasible) continue;
                // Kratší krok nesmí nosiče postavit do zóny soupeře („blok na nosiče se nesmí
                // stávat vůbec", uživatel 20.08., kniha P42) — to raději dostavět klec na místě.
                if (countTacklezones(state, a.newCarrierPos, mySide) > 0) continue;
                if (dy != 0 && haveSafe && a.filled - a.gfi <= standing(bestSafe)) continue;
            }
            CageAdvancePlan candidate = plan;
            candidate.carrierGfi = std::clamp(step - maxNoGfi, 0, plan.carrierGfi);
            if (legsAreSafe(candidate, step, a)) {
                if (step != finalStep) candidate.shortenedFromStep = finalStep;
                if (!haveSafe || standing(candidate) > standing(bestSafe)) {
                    bestSafe = std::move(candidate);
                    haveSafe = true;
                }
                if (standing(bestSafe) >= 4) break;
                continue;
            }
            if (!haveFirst) { firstTry = std::move(candidate); haveFirst = true; }
        }
        if (haveSafe && standing(bestSafe) >= 4) break;
    }
    const bool n22Stand = haveSafe && fourFirst && standing(bestSafe) < 4;
    std::vector<Macro> marks;
    // N22b se vztahuje jen na stání N22 — čekání starším pravidlem (canWait: krok s méně rohy, než stojí) přebít nesmí
    const bool n22b = n22Stand && !(canWait && standing(bestSafe) < stayFilled) &&
                      n22bMarkers(state, carrier, bestSafe, reservedPlayerIds, marks);
    if (n22b) {
        bestSafe.n22bStep = true;
        bestSafe.macros.insert(bestSafe.macros.end(), marks.begin(), marks.end());
    }
    if (haveSafe && !n22b && ((canWait && standing(bestSafe) < stayFilled) || n22Stand)) {
        if (getenv("BB_CAGE_DEBUG")) {
            fprintf(stderr, "[cage] krok %d by měl %d rohy, na místě jich je %d — klec stojí\n",
                    bestSafe.step, standing(bestSafe), stayFilled);
        }
        CageAdvancePlan stand = plan;                  // neplatný ⇒ build() dostaví klec na místě
        stand.verdict = CageAdvanceVerdict::NOT_APPLICABLE;
        stand.n22Stand = n22Stand;
        return stand;
    }
    if (haveSafe) {
        if (getenv("BB_CAGE_DEBUG") && bestSafe.step != finalStep) {
            fprintf(stderr, "[cage] místo kroku %d se bere krok %d (rohů %d)\n", finalStep, bestSafe.step,
                    bestSafe.filledCorners);
        }
        return bestSafe;
    }
    return firstTry;
}

} // namespace bb
