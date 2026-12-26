#include <array>
#include <functional>
#include <cmath>
#include <optional>
#include <set>
#include "bb/one_cage.h"
#include <cstdio>
#include <cstdlib>
#include "bb/block_handler.h"
#include "bb/helpers.h"
#include "bb/pathfinder.h"
#include "bb/turn_planner.h"
#include "bb/turn_plan_record.h"
#include "bb/ttm_chain.h"
#include <algorithm>
#include <climits>
#include <cstdlib>
#include <tuple>

namespace bb {

namespace {

// ⭐ GFI PŘI DOBĚHU BLITZU DO ZDI (P229 prolomení, P233 zeď od kraje) — uživatel 30.10.2026: „jsem pro GFI pro blitz
//   na rozražení zdi“ (varianta: jen s týmovým přehozem po ruce, selhání nejvýš 10 %; jedno GFI s přehozem vždy, i ve
//   vánici — uživatel 30.10.: „povolil bych jedno GFI v blizzardu s RR“). OPRAVENO 30. 10. — dřív P229
//   GFI nehlídal vůbec (2× GFI i bez přehozu, selhání 31 %) a P233 porovnával kroky s MA bez pole za ránu (P82), takže
//   1× GFI šel bez přehozu. Pravidla ř. 1695-1697 (jedno až dvě pole navíc), ř. 1701-1706 (padlá jednička = turnover).
//   `steps` = kroky doběhu (blitzLandingDiceFree); rána stojí ještě jedno pole (block_handler.cpp, P82). Víc než
//   dvě GFI doběh nevrátí (pathfinder si pole za ránu rezervuje sám) a blitzující vždy stojí (freeToAct).
constexpr double kWallBlitzGfiMaxFail = 0.10;
int blitzGfiCount(const Player& p, int steps) { return std::max(0, steps + 1 - static_cast<int>(p.movementRemaining)); }
// Vědomě přísnější než pravidla: Loner (týmový přehoz na 4+) se počítá jako bez přehozu, Sure Feet se v bráně blitzu
//   (`wallBlitzGfiOk`, `cageBlitzGfiOk`) nepočítá (odhad cesty `gfiSuccess` ho od P395a počítá).
bool teamRerollFor(const GameState& state, const Player& p) {
    return state.getTeamState(p.teamSide).canUseReroll() && !p.hasSkill(SkillName::Loner);
}
// Ostatní blitzy řadiče (uvolnění klece, proboření cesty P172) — uživatel 30.10.2026: „povol jedno GFI obecně“.
//   OPRAVENO 30. 10. — dřív žádné GFI. Jedno GFI jen s týmovým přehozem po ruce (bez něj 1/6 turnover).
bool cageBlitzGfiOk(const GameState& state, const Player& p, int steps) {
    const int gfi = blitzGfiCount(p, steps);
    return gfi == 0 || (gfi == 1 && teamRerollFor(state, p));
}
bool wallBlitzGfiOk(const GameState& state, const Player& p, int steps) {
    const int gfi = blitzGfiCount(p, steps);
    if (gfi == 0) return true;
    if (!teamRerollFor(state, p)) return false;
    // jedno GFI s přehozem i ve vánici (11 %; uživatel 30.10.: „povolil bych jedno GFI v blizzardu s RR — je to
    //   zásadní pro celý tah“; vánice ř. 1489-1492: GFI padá na 1–2)
    if (gfi == 1) return true;
    return gfiSequenceFailProb(gfi, true, state.weather) <= kWallBlitzGfiMaxFail;
}

// Doběh blitzu těsně před ranou (review 30.10. nálezy 1 a 6): přehoz mohl mezi plánem a ranou padnout, nebo blitz bez
//   určeného pole doběhu (uvolnění klece, P172) už nedoběhne bez úhybu ⇒ jen TENTO blitz se přeskočí a zbytek tahu
//   (postup klece) běží dál — dřív by `stillValid` vzdal celý tah řadiče. Blitz s polem doběhu (zeď) bez doběhu bez
//   hodu dál hlídá `stillValid` jako dřív.
bool blitzRunStillOk(const GameState& state, const Macro& m) {
    const Player& a = state.getPlayer(m.playerId);
    const Player& d = state.getPlayer(m.targetId);
    if (a.position.distanceTo(d.position) <= 1) return true;
    Position landing{-1, -1};
    int steps = 0;
    if (!blitzLandingDiceFree(state, a, d.position, landing, steps)) return m.viaPos.isOnPitch();
    return m.viaPos.isOnPitch() ? wallBlitzGfiOk(state, a, steps) : cageBlitzGfiOk(state, a, steps);
}

int distToEndzone(Position pos, TeamSide side) {
    return std::abs(pos.x - ((side == TeamSide::HOME) ? 25 : 0));
}

int ceilDiv(int a, int b) { return (a + b - 1) / b; }

bool ourBall(const GameState& state) {
    if (!state.ball.isHeld || state.ball.carrierId <= 0) return false;
    const Player& c = state.getPlayer(state.ball.carrierId);
    return c.teamSide == state.activeTeam && c.isOnPitch();
}

bool freeToAct(const Player& p) {
    return p.isOnPitch() && p.state == PlayerState::STANDING && p.canAct() &&
           !p.hasMoved && !p.hasActed;
}

// ⭐ P211b (uživatel 15.10.2026: „Rat Ogre nemá být roh klece — a jako zaostalý se zkusí pohnout až
//   poté, co se provede blitz — jen pokud blitz není spuštěn, může pro pohyb využít akci blitz“;
//   „zaostalci nemusí být v plánu rovnou klece — můžou mít vlastní blok později po kleci“). Přesuny
//   řadiče (připravený hráč, zaostalci, markeři) jsou „bez hodu“ — u Wild Animal ale každá akce začíná
//   hodem (ř. 8666-8669: 1-3 akce propadá, +2 jen u Block/Blitz). Změřeno (evidence/p156b_20261015):
//   41× ho řadič přesunul, když byl blitz ještě volný, a 19× propadl. Řadič ho během tahu nebere
//   (může dostat vlastní blok s +2 v hledání); dojde až před koncem tahu (`wildAnimalLaggards`).
bool cageMayMove(const Player& p) {
    return freeToAct(p) && !p.hasSkill(SkillName::WildAnimal);
}

// Kolik soupeřů příští tah dosáhne ranou na pole `sq` (dosah jako v blitzThreat).
int threatsTo(const GameState& state, Position sq, TeamSide mySide) {
    int n = 0;
    state.forEachOnPitch(opponent(mySide), [&](const Player& o) {
        const int r = blitzReachOf(o);
        if (r >= 0 && o.position.distanceTo(sq) - 1 <= r) ++n;
    });
    return n;
}

// ⭐ P216 (uživatel 18.10.2026: „stejně jako řeší kdo jej blitzne a zkouší utéct z dosahu — tak zkouší
//   utéct i z možnosti obklíčit — rychlejší bude lépe utíkat z dosahu všech, agilnější bude možno přijmout
//   s Nerves of Steel v obklíčení a odskočit do prázdného pole a utéct“). Nejhorší odpověď soupeře: vedle
//   připraveného na poli `sq` se postaví každý, kdo tam příští tah dojde (`threatsTo`). Šance, že pak míč
//   z předávky chytí (zóny podle Nerves of Steel) a — je-li obstoupen — uhne do prázdného pole.
double readyMateChance(const GameState& state, const Player& p, Position sq, TeamSide side) {
    const int k = threatsTo(state, sq, side);
    GameState proj = state.clone();
    proj.getPlayer(p.id).position = sq;
    int ct = calculateCatchTarget(proj, proj.getPlayer(p.id), 1);
    if (!p.hasSkill(SkillName::NervesOfSteel)) ct = std::min(6, ct + k);
    double pc = (7 - ct) / 6.0;
    if (p.hasSkill(SkillName::Catch)) pc = 1.0 - (1.0 - pc) * (1.0 - pc);
    if (k == 0) return pc;
    const int dt = agilityRollTarget(p.stats.agility, 1);   // úhyb do pole bez zón: +1
    double pd = (7 - dt) / 6.0;
    if (p.hasSkill(SkillName::Dodge)) pd = 1.0 - (1.0 - pd) * (1.0 - pd);
    return pc * pd;
}

} // namespace

// P176: kolik GFI nosič na cestu k `dest` potřebuje (0, když dojde svým pohybem).
static int carrierGfiFor(const GameState& state, const Player& carrier, Position dest) {
    const int mr = static_cast<int>(carrier.movementRemaining);
    const int steps = pathStepsToward(state, carrier, dest, mr + maxGfiSquares(carrier), Position{-1, -1});
    return std::clamp(steps - mr, 0, 2);
}

// ⭐ P241 (uživatel 2.11.2026: „2 GFI jen pokud na něj nikdo nedosáhne“; „pokud nosič upadne daleko od
//   protihráčů … pád tolik nevadí“; 3.11.: „2x GFI má být výjimka, ne obecný pohyb“, levný pád = soupeř
//   nedosáhne na míč). Partie 1 (30.10.): O14 po předávce P213 ustoupil dozadu přes 2× GFI na (19,8), pád
//   s míčem 11/36 ≈ 31 % (ř. 1695-1697, 1701-1706), a na pole dosáhl H5 bez GFI. OPRAVENO 3. 11. — dřív P213
//   hlídal jen stupeň rizika celé cesty (do 3+), 2× GFI tedy prošlo vždy. Teď 2× GFI jen když:
//   (1) hráč tam stojí s míčem a žádný soupeř v příštím tahu nedoběhne vedle něj (anyOpponentReaches), nebo
//   (2) pád je levný: míč skončí nejvýš 2 pole od cíle (pád na poli GFI vedle cíle + odskok o 1, ř. 1701-1706)
//       a žádný soupeř na takové pole nedoběhne (MA + 2 GFI; ležící MA − 3, bez Jump Up).
//   Horizont: náš tah × dosah soupeře v jeho příštím tahu, nic dál. TD (zóna) se neomezuje — P213 do zóny nejde.
static bool fallIsCheap(const GameState& state, TeamSide side, Position sq) {
    bool cheap = true;
    state.forEachOnPitch(opponent(side), [&](const Player& o) {
        if (!cheap) return;
        const int r = blitzReachOf(o);                       // pole vedle cíle = dosah k míči − 1
        if (r >= 0 && static_cast<int>(o.position.distanceTo(sq)) <= r + 1 + 2) cheap = false;
    });
    return cheap;
}

bool doubleGfiAllowed(const GameState& state, const Player& p, Position dest, bool withBall) {
    if (!extraFeatureOn(kP241DoubleGfi) || carrierGfiFor(state, p, dest) < 2) return true;
    if (withBall && !anyOpponentReaches(state, p.teamSide, dest)) return true;
    return fallIsCheap(state, p.teamSide, dest);
}

double looseBallLossRisk(const GameState& state, TeamSide side, Position ball) {
    int nearest = 99;
    state.forEachOnPitch(opponent(side), [&](const Player& o) {
        if (o.state != PlayerState::STANDING) return;
        nearest = std::min(nearest, static_cast<int>(o.position.distanceTo(ball)));
    });
    if (nearest <= 2) return 0.56;
    if (nearest <= 5) return 0.38;
    return 0.14;
}

double carrierFallCost(const GameState& state, const Player& carrier, Position ball) {
    const double loss = looseBallLossRisk(state, carrier.teamSide, ball);
    const int target = agilityRollTarget(carrier.stats.agility, 1);   // zvednutí: +1
    double pick = (target - 1) / 6.0;
    if (carrier.hasSkill(SkillName::SureHands)) pick *= pick;
    const double tempo = teamHasTimeSlack(state, carrier) ? 0.0 : 0.5;
    return std::min(1.0, loss + (1.0 - loss) * pick * 0.5 + tempo);
}

std::vector<std::pair<int, Position>> cornersComing(const GameState& state, const Player& carrier, Position sq) {
    const TeamSide side = carrier.teamSide;
    std::vector<Position> slots;
    for (int cx : {-1, 1}) for (int cy : {-1, 1}) {
        const Position c{static_cast<int8_t>(sq.x + cx), static_cast<int8_t>(sq.y + cy)};
        if (c.isOnPitch()) slots.push_back(c);
    }
    std::vector<const Player*> mates;
    state.forEachOnPitch(side, [&](const Player& p) {
        if (p.id != carrier.id && p.state == PlayerState::STANDING) mates.push_back(&p);
    });
    const std::vector<Position> slots0 = slots;      // pevné pořadí pro mezipaměť
    auto serves = [&](const Player& p, Position c) {
        if (p.position == c) return true;
        const Player* occ = state.getPlayerAtPosition(c);
        if (occ && occ->id != carrier.id) return false;
        // Review 16.10.: P211b platí i pro výběr rohů — Wild Animal roh klece není („Rat Ogre nemá
        // být roh klece“); přesun do rohu by na 4+ v polovině případů propadl.
        if (!cageMayMove(p) || countTacklezones(state, p.position, side, p.id) > 0) return false;
        if (p.position.distanceTo(c) > static_cast<int>(p.movementRemaining)) return false;
        // P190 (rozbor skavenů 09.10.2026): dosud stačila vzdálenost — odhad hrozby po pohybu nosiče
        // pak počítal s rohy, které přes zeď soupeřů nedojdou (nosič po zvednutí odběhl před tým,
        // „rohy“ uvízly v půli cesty). Teď jen hráč, který na pole dojde bez hodu. Pole, na kterém
        // teď stojí nosič (uvolní ho), se bere podle vzdálenosti.
        if (!cageFeatureOn(kFeatCornerPathReach) || occ) return true;
        return pathFailProb(state, p, c, p.movementRemaining, Position{-1, -1}) == 0.0;
    };
    // „dojde“ se ptá drahý hledač cest ⇒ spočítat jednou pro každou dvojici (hráč, pole), ne při
    // každém pořadí polí znovu
    std::vector<std::vector<char>> can(mates.size(), std::vector<char>(slots.size(), -1));
    auto servesCached = [&](size_t pi, Position c) {
        size_t si = 0;
        while (si < slots0.size() && slots0[si] != c) ++si;
        char& v = can[pi][si];
        if (v < 0) v = serves(*mates[pi], c) ? 1 : 0;
        return v == 1;
    };
    // největší párování (nejvýš 4 pole): zkusit všechna pořadí polí hladově
    std::sort(slots.begin(), slots.end(), [](Position a, Position b) {
        return a.x != b.x ? a.x < b.x : a.y < b.y;
    });
    std::vector<std::pair<int, Position>> best;
    do {
        std::vector<std::pair<int, Position>> got;
        for (const Position& c : slots) {
            for (size_t pi = 0; pi < mates.size(); ++pi) {
                const Player* p = mates[pi];
                if (std::any_of(got.begin(), got.end(), [&](const auto& g) { return g.first == p->id; })) continue;
                if (!servesCached(pi, c)) continue;
                got.push_back({p->id, c});
                break;
            }
        }
        if (got.size() > best.size()) best = std::move(got);
    } while (best.size() < slots.size() &&
             std::next_permutation(slots.begin(), slots.end(), [](Position a, Position b) {
                 return a.x != b.x ? a.x < b.x : a.y < b.y;
             }));
    return best;
}

int cornersWithinReach(const GameState& state, const Player& carrier, Position sq) {
    return static_cast<int>(cornersComing(state, carrier, sq).size());
}

double carrierThreatAt(const GameState& state, const Player& carrier, Position sq, double stopAbove) {
    if (!anyOpponentReaches(state, carrier.teamSide, sq)) return 0.0;
    GameState proj = state.clone();
    for (const auto& [id, slot] : cornersComing(state, carrier, sq)) proj.getPlayer(id).position = slot;
    Player& c = proj.getPlayer(carrier.id);
    c.position = sq;
    c.state = PlayerState::STANDING;
    proj.ball = BallState::carried(sq, carrier.id);
    return blitzThreat(proj, c, stopAbove);
}

double loneCarrierThreatAt(const GameState& state, const Player& carrier, Position sq) {
    if (!anyOpponentReaches(state, carrier.teamSide, sq)) return 0.0;
    GameState proj = state.clone();
    Player& c = proj.getPlayer(carrier.id);
    c.position = sq;
    c.state = PlayerState::STANDING;
    proj.ball = BallState::carried(sq, carrier.id);
    return blitzThreat(proj, c);
}

double handOffTdChance(const GameState& state, const Player& carrier, const Player& receiver,
                       Position* via, Position* ez) {
    if (!carrier.isOnPitch() || !receiver.isOnPitch() || receiver.state != PlayerState::STANDING) return 0.0;
    // review 16.10.2026: předávka je jedna za tah — řadič by ji jinak po přeplánování nabídl podruhé
    if (state.getTeamState(carrier.teamSide).handOffUsedThisTurn) return 0.0;
    if (receiver.hasSkill(SkillName::NoHands) || !receiver.canAct() || receiver.hasMoved || receiver.hasActed) return 0.0;
    const TeamSide side = carrier.teamSide;
    // 1) nosič na pole vedle příjemce (svým pohybem, bez GFI)
    double p1 = 0.0;
    Position bestVia{-1, -1};
    if (carrier.position.distanceTo(receiver.position) == 1) {
        p1 = 1.0;
        bestVia = carrier.position;
    } else {
        for (const Position& v : receiver.position.getAdjacent()) {
            if (!v.isOnPitch() || state.getPlayerAtPosition(v)) continue;
            if (v.distanceTo(carrier.position) > static_cast<int>(carrier.movementRemaining)) continue;
            const double fail = pathFailProb(state, carrier, v, carrier.movementRemaining, Position{-1, -1});
            if (fail < 0.0) continue;
            if (1.0 - fail > p1) { p1 = 1.0 - fail; bestVia = v; }
        }
    }
    if (p1 <= 0.0) return 0.0;
    // 2) zachycení předávky
    const int target = calculateCatchTarget(state, receiver, 1);
    double p2 = (7 - target) / 6.0;
    // přehoz: Catch, jinak týmový přehoz, je-li v tomto tahu k dispozici (uživatel 08.10.2026:
    // „předávka nevyjde — počítej s team rerollem, pokud je k dispozici“)
    // Review P253 (SSOT): přes passCompletionChance (helpers.cpp) — dřív vlastní vzorec, který bral Catch i týmový
    // přehoz jako plný přehoz a ignoroval Loner příjemce (ř. 8287-8290).
    p2 = passCompletionChance(-1.0, p2, false, receiver.hasSkill(SkillName::Catch),
                              state.getTeamState(side).canUseReroll(), false,
                              receiver.hasSkill(SkillName::Loner)).withTeam;
    p2 *= animosityGiveChance(carrier, receiver);   // Animosity (ř. 7796-7811): na 1 předávka nebude
    // 3) příjemce do zóny
    double p3 = 0.0;
    Position bestEz{-1, -1};
    const int ezX = (side == TeamSide::HOME) ? 25 : 0;
    const int budget = static_cast<int>(receiver.movementRemaining) + maxGfiSquares(receiver);
    if (distToEndzone(receiver.position, side) > budget) return 0.0;
    for (int y = 0; y < 15; ++y) {
        const Position sq{static_cast<int8_t>(ezX), static_cast<int8_t>(y)};
        if (state.getPlayerAtPosition(sq)) continue;
        const double fail = pathFailProb(state, receiver, sq, budget, Position{-1, -1});
        if (fail < 0.0) continue;
        if (1.0 - fail > p3) { p3 = 1.0 - fail; bestEz = sq; }
    }
    if (p3 <= 0.0) return 0.0;
    if (via) *via = bestVia;
    if (ez) *ez = bestEz;
    return p1 * p2 * p3;
}

Position farthestSafeForward(const GameState& state, const Player& carrier, int budget, bool forCage) {
    const TeamSide side = carrier.teamSide;
    // Menší je lepší: (pro klec: hrozba rány na nosiče po tahu,) vzdálenost k TD zóně, pak kolik
    // soupeřů na pole dosáhne, pak odklon od středu hřiště.
    // Hrozba: 0 = v bezpečí (nikdo nedosáhne, nebo nejvýš rána „dvě kostky, vybírá nosič“ — čistá
    // klec i útěk z dosahu jsou stejně dobré a rozhodne vzdálenost), jinak po desetinách.
    using Rest = std::tuple<int, int, int>;
    using Key = std::pair<int, Rest>;
    auto restOf = [&](Position sq) {
        return Rest{distToEndzone(sq, side), threatsTo(state, sq, side), std::abs(sq.y - 7)};
    };
    // `cap`: stačí vědět, je-li pásmo hrozby nejvýš `cap` (výpočet pak končí dřív); −1 = celé
    auto riskOf = [&](Position sq, int cap) {
        if (!forCage) return 0;
        const double stop = cap < 0 ? 2.0 : std::max(kSafeBlitzThreat, cap / 10.0 + 0.05);
        const double t = carrierThreatAt(state, carrier, sq, stop);
        return t <= kSafeBlitzThreat ? 0 : static_cast<int>(10.0 * t + 0.5);
    };
    Position best = carrier.position;
    Key bestKey{riskOf(best, -1), restOf(best)};
    const Key startKey = bestKey;        // pole přes GFI musí být lepší než stát
    const int startDist = distToEndzone(carrier.position, side);
    // P176: nosič smí přidat GFI jen jako ÚTĚK Z DOSAHU — když pole bez hodu, které by jinak vzal,
    // v dosahu soupeře zůstává, pole přes GFI už ne, a pád by byl levný (šance pádu × cena pádu
    // nejvýš 5 %, viz carrierFallCost). Pád stojí i tah, a ten pomalý tým nemá: po první
    // verzi, kde GFI přidávalo jen vzdálenost, stouplo u trpaslíků „soupeř skóruje první“ z 28
    // na 38. Jen když `budget` je celý zbývající pohyb nosiče.
    const int extraGfi = (cageFeatureOn(kFeatFallValue) && budget == static_cast<int>(carrier.movementRemaining))
                             ? maxGfiSquares(carrier) : 0;
    Position bestRush{-1, -1};
    Rest bestRushRest{};
    bool bestRushBySureFeet = false;   // P395a místo 6: bez Sure Feet by tohle pole s hodem neprošlo
    for (int x = carrier.position.x - budget - extraGfi; x <= carrier.position.x + budget + extraGfi; ++x) {
        for (int y = carrier.position.y - budget - extraGfi; y <= carrier.position.y + budget + extraGfi; ++y) {
            const Position sq{static_cast<int8_t>(x), static_cast<int8_t>(y)};
            if (!sq.isOnPitch() || sq == carrier.position) continue;
            if (sq.y < 1 || sq.y > 13) continue;           // rohy klece musí mít kam stát
            // P131 / P169 krok 7: aspoň dvě pole od postranní čáry (surf, s Frenzy i z řádku
            // vedle kraje). Výjimka jen pro nosiče, který u kraje už stojí a jde ke středu.
            if (cageFeatureOn(kFeatSideline) && withinSidelineRows(sq.y, kCarrierSidelineRows) &&
                std::abs(sq.y - 7) >= std::abs(carrier.position.y - 7)) continue;
            if (distToEndzone(sq, side) > startDist) continue;   // nikdy dozadu
            if (state.getPlayerAtPosition(sq)) continue;
            if (countTacklezones(state, sq, side, carrier.id) > 0) continue;
            const Rest rest = restOf(sq);
            // levné vyřazení dřív než drahé výpočty: pole, které nemůže být lepší než dosud nejlepší
            const bool freeCouldWin = bestKey.first > 0 || rest < bestKey.second;
            const bool rushCouldWin = extraGfi > 0 && (bestRush.isOnPitch() ? rest < bestRushRest : Key{0, rest} < startKey);
            if (!freeCouldWin && !rushCouldWin) continue;
            // -1 = nedojde, > 0 = cesta vede přes hod (dodge nebo GFI)
            const double fail = pathFailProb(state, carrier, sq, budget + extraGfi, Position{-1, -1});
            if (fail < 0.0) continue;
            if (fail == 0.0) {
                if (!freeCouldWin) continue;
                const Key k{riskOf(sq, bestKey.first), rest};
                if (k < bestKey) { best = sq; bestKey = k; }
                continue;
            }
            if (!rushCouldWin) continue;
            // Review 08.10. (nález 5): přes hod smí nosič jen kvůli GFI — ne přes úhyb. Šance pádu
            // tedy nesmí být větší, než kolik dají samotná GFI na této cestě (1 GFI = 1/6, 2 = 11/36).
            // P395a (kontrola 23.12., nález 2): odhad cesty už počítá Sure Feet, mez proto taky (jinak by se brána
            //   pro Sure Feet hráče uvolnila a pustila úhyb). `carrierGfiFor` vrací 0–2.
            // P178: pád se cení celý (soupeř u míče + nezvednutí podle obratnosti + ztracený tah u
            // týmu bez časové rezervy); smí se riskovat nejvýš 5 %.
            // Měřidlo P395a místo 6: CELÉ rozhodnutí o poli (brána i cena pádu) se Sure Feet × bez. Tiká se jednou
            //   za VÝSLEDNOU volbu (kontrola č. 3, nález B): vrácené pole s hodem, které by bez Sure Feet neprošlo —
            //   dřív za každé zkoušené pole (40717 tiknutí na 31 jiných voleb).
            bool bySureFeet = false;
            {
                const int gfi = carrierGfiFor(state, carrier, sq);
                if (gfi < 1) continue;
                auto rushOkWith = [&](bool sureFeet) {   // zapnuté rameno = `fail` výše, jinak znovu bez SF
                    const bool prev = setP395aSureFeet(sureFeet);
                    const double f = (sureFeet == prev)
                                         ? fail
                                         : pathFailProb(state, carrier, sq, budget + extraGfi, Position{-1, -1});
                    const bool ok = f <= p395aGfiOnlyFail(carrier, gfi) + 1e-9 &&
                                    f * carrierFallCost(state, carrier, sq) <= 0.05;
                    setP395aSureFeet(prev);
                    return ok;
                };
                const bool armOn = p395aSureFeetOn();
                if (!rushOkWith(armOn)) continue;
                bySureFeet = armOn && carrier.hasSkill(SkillName::SureFeet) && !rushOkWith(false);
            }
            if (anyOpponentReaches(state, side, sq)) continue;     // i tam by na něj dosáhli
            bestRush = sq;
            bestRushRest = rest;
            bestRushBySureFeet = bySureFeet;
        }
    }
    if (bestRush.isOnPitch()) {
        // je pole bez hodu už bezpečné (hrozba v pásmu 0, nebo mimo dosah)? pak GFI netřeba
        const bool freeIsSafe = forCage ? bestKey.first == 0 : !anyOpponentReaches(state, side, best);
        if (!freeIsSafe) {
            if (bestRushBySureFeet) p395aTick(6);
            return bestRush;
        }
    }
    return best;
}

ReleaseDecision decideRelease(const GameState& state, const Player& carrier,
                              const CageAdvancePlanner& planner) {
    ReleaseDecision r;
    const TeamSide side = carrier.teamSide;
    r.dist = distToEndzone(carrier.position, side);
    r.turnsLeft = std::clamp(9 - state.getTeamState(side).turnNumber, 0, 8);
    const int ma = std::max(1, static_cast<int>(carrier.stats.movement));
    const int reach = ma + 2;   // odsud tah na TD dohraje MCTS (SCORE_BALL)

    for (int s = carrier.movementRemaining; s >= 1; --s) {
        // Odhad tempa klece: jen podle vzdálenosti (07.10.2026 — s přísným „bez hodu“ vyšel
        // krok kratší, klec „nestíhala“ a nosič se vypouštěl 16× místo 4× ve 40 poločasech).
        if (planner.tryAssign(state, carrier, s, {}, 0, /*diceFreeReach=*/false).feasible) { r.cageStep = s; break; }
    }
    const int penalty = std::min(2, (corridorResistance(state, carrier, side) + 1) / 2);
    r.futurePace = std::max(0, r.cageStep - penalty);

    // Klec: tento tah cageStep, pak futurePace, poslední tah sólo na TD.
    if (r.cageStep > 0) {
        const int rest = r.dist - r.cageStep - reach;
        int need = 1;
        if (rest > 0) need = (r.futurePace > 0) ? ceilDiv(rest, r.futurePace) + 1 : INT_MAX;
        r.cageMakesIt = need <= r.turnsLeft - 1;
    }
    // Sólo od tohoto tahu: každý tah MA, poslední tah na TD.
    const int soloRest = r.dist - reach;
    const int soloNeed = (soloRest > 0 ? ceilDiv(soloRest, ma) : 0) + 1;
    r.soloMakesIt = soloNeed <= r.turnsLeft;

    r.release = !r.cageMakesIt && r.soloMakesIt;
    // ⭐ P187 (nález testu invariantu 08.10.2026; uživatel: „když nosič nemůže skórovat ani být
    //   v bezpečí — nesmí nastat“, „rychlejší tým by měl být pouze ve stavech — klec v pořádku —
    //   a — nosič doběhne…“). „Klec nestíhá“ vyšlo i tehdy, když rohy jen zůstaly o tah pozadu
    //   (krok klece 0) — rychlý nosič ve 3. kole pak vyběhl sám dvě pole k soupeři (hrozba 0,55).
    //   Dokud má tým časovou rezervu, nosič se nevypouští: počká / ustoupí ke spoluhráčům.
    if (r.release && cageFeatureOn(kFeatReleaseNeedsNoSlack) && teamHasTimeSlack(state, carrier)) r.release = false;
    return r;
}

// ⭐ N5 VOLNÝ ZADNÍ ROH (rozbor M11 20.11.2026 N5; uživatel: „každý zadní roh zvlášť“, 26.11.: „N5 začni“). Zadní roh
//   (úhlopříčně vedle nosiče, o sloupec za ním ve směru útoku), jehož odchod z desky hrozbu rány na nosiče v příštím
//   soupeřově tahu (blitzThreat — týž výpočet jako plánovač) nezvýší: soupeř zezadu na nosiče nedojde ani bez něj. Takový
//   roh klec nedrží a smí pomáhat vpředu — rána N1 bez náhradníka, přesun hledáním, blok mimo pojistku P169, křídlo
//   a blitz u zdi (P230). Každý zadní roh se posuzuje zvlášť (druhý zůstává na desce). Čtení, ne hledání.
// N9a × N1 (uživatel 29.11.2026: „Simulovat odtlačení“): sražený soupeř v simulaci rány neleží na svém poli — odtlačí se
//   stejným výběrem pole jako skutečná rána (previewPushBack, směr volí útočník na `at`) a leží až tam; v davu je pryč.
//   Dřív ležel na místě ⇒ N9a (nosič ne vedle ležícího) zakázalo krok klece, kvůli kterému se bilo, a N1 nebilo vůbec.
//   Útočník po ráně stojí na `at` (follow-up se nemodeluje, jako dřív).
static void knockDownPushed(GameState& sim, int attId, Position at, int defId, bool isBlitz = false) {
    bool surf = false;
    sim = previewPushBack(sim, attId, defId, at, isBlitz, surf);   // isBlitz řídí Grab (review N21a nález 5)
    Player& d = sim.getPlayer(defId);
    if (surf) { d.state = PlayerState::OFF_PITCH; d.position = Position{-1, -1}; }
    else d.state = PlayerState::PRONE;
}

static bool freeBackCorner(const GameState& state, const Player& carrier, const Player& p) {
    if (!extraFeatureOn(kN5FreeBackCorner) || p.teamSide != carrier.teamSide || p.state != PlayerState::STANDING) return false;
    const int dir = carrier.teamSide == TeamSide::HOME ? 1 : -1;
    if ((p.position.x - carrier.position.x) * dir != -1 || std::abs(p.position.y - carrier.position.y) != 1) return false;
    GameState sim = state.clone();
    sim.getPlayer(p.id).position = Position{-1, -1};
    sim.getPlayer(p.id).state = PlayerState::OFF_PITCH;
    return blitzThreat(sim, sim.getPlayer(carrier.id)) <= blitzThreat(state, carrier) + 1e-9;
}

// Roh klece s Frenzy: po ráně musí následovat, takže blokem roh opustí.
static bool frenzyCorner(const Player& p, const Player& carrier) {
    return p.hasSkill(SkillName::Frenzy) && std::abs(p.position.x - carrier.position.x) == 1 &&
           std::abs(p.position.y - carrier.position.y) == 1;
}

// P154 (b) (uživatel 07.10.2026: „pokud je ta situace na konci poločasu — nosič musí vyběhnout,
// aby stihl TD“). Sólo od PŘÍŠTÍHO tahu potřebuje ceil((dist − (MA+2)) / MA) + 1 tahů; nevejde-li
// se to do tahů, které po tomto zbývají, čekat nejde.
static bool waitingCostsTheTouchdown(const GameState& state, const Player& carrier) {
    const int dist = distToEndzone(carrier.position, carrier.teamSide);
    const int ma = std::max(1, static_cast<int>(carrier.stats.movement));
    const int turnsAfterThis = std::clamp(8 - state.getTeamState(carrier.teamSide).turnNumber, 0, 8);
    const int rest = dist - (ma + 2);
    const int soloNeedIfWaiting = (rest > 0 ? (rest + ma - 1) / ma : 0) + 1;
    return soloNeedIfWaiting > turnsAfterThis;
}

CageController::CageController(const ValueFunction* vf, MCTSConfig config, uint32_t seed)
    : planner_(vf, config, seed), config_(config) {}

bool CageController::released(const GameState& state, const Player& carrier) const {
    const int score = state.homeTeam.score + state.awayTeam.score;
    return carrier.id == releasedCarrier_ && state.half == releasedHalf_ &&
           score == releasedScore_;
}

bool CageController::stillValid(const GameState& state, const Macro& m) const {
    if (m.type == MacroType::PICKUP) return stagedMacroStillValid(state, m, false);
    if (!ourBall(state)) return false;    // míč pryč ⇒ zbytek plánu nemá smysl
    if (m.type == MacroType::REPOSITION) return stagedMacroStillValid(state, m, true);
    if (m.type == MacroType::SCORE) return state.ball.carrierId == m.playerId && freeToAct(state.getPlayer(m.playerId));
    if (m.type == MacroType::HAND_OFF_SCORE) {
        return state.ball.carrierId == m.playerId && freeToAct(state.getPlayer(m.playerId)) &&
               freeToAct(state.getPlayer(m.targetId));
    }
    if (m.type == MacroType::BLOCK) {
        const Player& a = state.getPlayer(m.playerId);
        const Player& d = state.getPlayer(m.targetId);
        // kostky znovu těsně před ranou: předchozí rána nebo vypadlé křídlo je mohly změnit (review 27.10.)
        return freeToAct(a) && d.isOnPitch() && d.state == PlayerState::STANDING &&
               a.position.distanceTo(d.position) == 1 && hitAllowed(state, a, blockDiceCount(state, a, d));
    }
    if (m.type == MacroType::BLITZ) {
        const Player& a = state.getPlayer(m.playerId);
        const Player& d = state.getPlayer(m.targetId);
        if (!freeToAct(a) || !d.isOnPitch() || d.state != PlayerState::STANDING ||
            state.getTeamState(a.teamSide).blitzUsedThisTurn) return false;
        if (!m.viaPos.isOnPitch()) return true;   // pole doběhu neurčené (P154/P172): kostky hlídá jejich výběr
        const Player* there = state.getPlayerAtPosition(m.viaPos);
        if (there && there->id != a.id) return false;
        // doběh hry musí skončit na plánovaném poli — jinde kostky neplatí (review P233 F1)
        Position landing{-1, -1};
        int steps = 0;
        if (!blitzLandingDiceFree(state, a, d.position, landing, steps) || landing != m.viaPos) return false;
        GameState sim = state.clone();
        sim.getPlayer(a.id).position = m.viaPos;
        return hitAllowed(sim, a, blockDiceCount(sim, sim.getPlayer(a.id), sim.getPlayer(d.id)));
    }
    if (m.type == MacroType::FOUL) {   // N9b: faul na ležícího u nosiče — faulující stojí vedle, cíl pořád leží
        const Player& a = state.getPlayer(m.playerId);
        const Player& d = state.getPlayer(m.targetId);
        return a.isOnPitch() && a.state == PlayerState::STANDING && !a.hasActed && d.isOnPitch() &&
               (d.state == PlayerState::PRONE || d.state == PlayerState::STUNNED) &&
               a.position.distanceTo(d.position) == 1 && !state.getTeamState(a.teamSide).foulUsedThisTurn;
    }
    return false;
}

// ⭐ P418b1 (uživatel 24.12.2026: „3 pro celotah ano“) — SUCHÝ BĚH řetězu E v posledním tahu: spočítá nejlepší
//   řetěz (sběrač → předávka RS → hod spoluhráčem → doběh, `bestTtmChain`), porovná ho s dnešní možností a jen ho
//   započítá a vypíše (BB_CAGE_DEBUG). Chování se NEMĚNÍ — zařazení maker je b2/b3 (návrh P418b §2–3).
//   Srovnání (`alternative`) týmž modelem jako řetěz: volný míč „zvednout a doběhnout“, držený míč „nosič sám nebo
//   předávka a doběh“ (kontrola 25.12., N1 — dřív u drženého míče `lastTurnBestTd` bez týmového přehozu).
static void p418bDryRun(const GameState& state, bool ballLoose) {
    const TtmChainPlan plan = bestTtmChain(state);
    if (plan.pairs <= 0) return;
    double alternative = 0.0;
    if (plan.p > 0.0) alternative = ballLoose ? pickupAndRunChance(state) : heldBallChance(state);
    noteP418bDryRun(plan, ballLoose, alternative);
    if (std::getenv("BB_CAGE_DEBUG")) {
        const double* d = plan.part;
        std::fprintf(stderr, "[cage ctl] poslední kolo: řetěz E %.3f (sběrač %d → RS %d, vrhač %d, via (%d,%d), cíl (%d,%d)%s,"
                     " dílčí z/ch/RS/AH/f/rozptyl/př/doběh %.2f·%.2f/%.2f/%.2f/%.2f/%.2f/%.2f/%.2f/%.2f/%.2f, z pole původu %.3f) | %s %.2f"
                     " — suchý běh P418b1, nehraje se\n",
                     plan.p, plan.picker, plan.rs, plan.thrower, plan.via.x, plan.via.y, plan.aim.x, plan.aim.y,
                     plan.rsActed ? ", RS jednal" : "", d[kTcPathToBall], d[kTcPickup], d[kTcPathToVia], d[kTcCatch],
                     d[kTcActivation], d[kTcHungry], d[kTcFumble], d[kTcScatter], d[kTcLanding], d[kTcRun], d[kTcFromOrigin],
                     ballLoose ? "zvednout a doběhnout" : "nosič sám / předávka", alternative);
    }
}

void CageController::planStart(const GameState& state) {
    stage_ = Stage::DONE;
    const TurnGoal goal = classifyTurnGoal(state);

    if (goal == TurnGoal::PICKUP_BALL) {
        if (state.getTeamState(state.activeTeam).turnNumber >= 8) p418bDryRun(state, /*ballLoose=*/true);
        // Fáze 1: zvedá nejlepší z kandidátů, které nabízí i MCTS — napřed
        // ten, kdo k míči dojde bez hodu, pak Sure Hands, pak obratnost.
        std::vector<Macro> macros;
        getAvailableMacros(state, macros, config_.dauntlessInOffer);
        const Macro* best = nullptr;
        double bestFail = 2.0;
        auto handler = [&](const Player& p) {
            return (p.hasSkill(SkillName::SureHands) ? 100 : 0) + p.stats.agility;
        };
        for (const Macro& m : macros) {
            if (m.type != MacroType::PICKUP) continue;
            const Player& p = state.getPlayer(m.playerId);
            double fail = pathFailProb(state, p, m.targetPos,
                                       p.movementRemaining + maxGfiSquares(p), Position{-1, -1});
            if (fail < 0.0) fail = 1.0;
            // P154/K4 (06.10.2026): do rizika patří i HOD NA ZVEDNUTÍ, ne jen cesta k míči.
            // Dosud vyhrál ten, kdo k míči došel bez hodu, i když pak zvedal na 4+ a horší
            // (40 poločasů na main: 9 ze 42 zvednutí řadičem na 4+ a horší, tah se zvednutím
            // skončil turnoverem v 65 %). Sure Hands = přehoz zvednutí (bez něj se s přehozem
            // nepočítá — týmový reroll je zdroj celého tahu).
            {
                fail = 1.0 - (1.0 - fail) * pickupRollChance(state, p, m.targetPos);
            }
            if (!best || fail < bestFail - 1e-9 ||
                (std::abs(fail - bestFail) <= 1e-9 &&
                 handler(p) > handler(state.getPlayer(best->playerId)))) {
                best = &m;
                bestFail = fail;
            }
        }
        if (!best) return;
        Macro pick = *best;
        pick.cageManaged = true;   // expandPickup: po zvednutí co nejdál dopředu
        queue_ = {pick};
        phase_ = CagePhase::PICKUP;
        stage_ = Stage::AFTER_PICKUP;
        return;
    }

    // P150 (06.10.2026): stopa rozhodnutí řadiče pod BB_CAGE_DEBUG — proč tah klece není / je.
    const bool dbg = std::getenv("BB_CAGE_DEBUG") != nullptr;
    // P154/K3 (06.10.2026): tah označený SCORE_BALL (nosič do MA + 2 od TD) řadič dosud celý
    // přenechal hledání — a to ve středních kolech neskórovalo a tah ukončilo (partie 02.10.,
    // tahy 9 a 28: TD 0/20, klec stála). Teď: když nosič do zóny NEDOJDE BEZ HODU a není to
    // poslední kolo poločasu, jde klec dál jako v běžném postupu. Kdo dojde bez hodu, nebo
    // hraje poslední kolo, zůstává hledání (skórování se nebrání).
    // ⭐⭐ P180 (uživatel 08.10.2026: „nosič doběhne, případně předá nebo hodí někomu nachystanému
    //   dát TD“; rozhodnutí téhož dne: 1) „hrozbu ztráty míče řešíme dřívějším TD vždy“,
    //   2) „pokud je míč v bezpečí a máme čas — volíme zdržovat“). Nosič sám do zóny bez hodu
    //   nedojde. Je-li míč v bezpečí (hrozba rány ≤ 0,15 — i čistá klec s ranou „dvě kostky,
    //   vybírá nosič“) a tým má časovou rezervu, TD předávkou
    //   se nehraje (ani hledáním — dřív díra ve zdržování). Jinak stejné porovnání jako u TD přes
    //   hod: šance TD předávkou teď proti šanci, že míč přežije soupeřův tah (po našem nejlepším
    //   plánu klece); je-li TD aspoň stejně pravděpodobné a lepší než TD nosičem, přikáže ho řadič.
    //   Poslední kolo zůstává hledání (může najít i přihrávku).
    auto orderViaMate = [&](const Player& c) -> bool {
        if (!cageFeatureOn(kFeatScoreViaMate) || c.teamSide != state.activeTeam || !freeToAct(c)) return false;
        if (state.getTeamState(c.teamSide).turnNumber >= 8) return false;
        double pm = 0.0;
        int rid = -1;
        Position via{-1, -1}, ez{-1, -1};
        state.forEachOnPitch(c.teamSide, [&](const Player& m) {
            if (m.id == c.id) return;
            Position v{-1, -1}, e{-1, -1};
            const double p = handOffTdChance(state, c, m, &v, &e);
            if (p > pm) { pm = p; rid = m.id; via = v; ez = e; }
        });
        // Hrozba PO našem tahu (dostavba / postup klece), ne jak desku nechal soupeř. Review 08.10.
        // (M1): zdržování i porovnání se rozhodují z téže hrozby.
        double threat = blitzThreat(state, c);
        if (threat > kSafeBlitzThreat && rid >= 0) {
            const CageAdvancePlan after = advancePlan(state, /*evenInScoringRange=*/true, /*riskyForward=*/false);
            if (after.valid) threat = std::min(threat, after.blitzThreat);
        }
        // míč v bezpečí a je čas ⇒ nehraje se žádné TD přes spoluhráče — ani když příjemce pro
        // předávku není a šla by jen přihrávka (review M2)
        if (threat <= kSafeBlitzThreat && teamHasTimeSlack(state, c)) {
            mateStall_ = true;
            if (dbg) std::fprintf(stderr, "[cage ctl] míč v bezpečí (hrozba %.2f) a je čas — TD přes spoluhráče se zdržuje\n", threat);
            return false;
        }
        if (rid < 0) return false;
        double own = 0.0;
        {
            const int ezX = (c.teamSide == TeamSide::HOME) ? 25 : 0;
            const int budget = static_cast<int>(c.movementRemaining) + maxGfiSquares(c);
            for (int y = 0; y < 15; ++y) {
                const Position sq{static_cast<int8_t>(ezX), static_cast<int8_t>(y)};
                if (state.getPlayerAtPosition(sq)) continue;
                const double fail = pathFailProb(state, c, sq, budget, Position{-1, -1});
                if (fail >= 0.0) own = std::max(own, 1.0 - fail);
            }
        }
        if (own >= pm) return false;                      // nosič sám má aspoň stejnou šanci
        if (dbg) std::fprintf(stderr, "[cage ctl] TD předávkou %.2f (hráč %d) × míč přežije %.2f => %s\n", pm, rid,
                              1.0 - threat, pm >= 1.0 - threat ? "předat" : "klec");
        if (pm < 1.0 - threat) return false;
        Macro ho{MacroType::HAND_OFF_SCORE, c.id, rid, ez};
        ho.viaPos = via;
        phase_ = CagePhase::CAGE;
        queue_ = {ho};
        stage_ = Stage::DONE;
        return true;
    };
    // ⭐ P180 (6), uživatel 16.10.2026: „poslední kolo poločasu je poslední šance dát TD — vše pro dát
    //   TD — vyhledat nejbezpečnější možnost“. V posledním kole řadič přikáže cestu k TD s NEJVĚTŠÍ
    //   šancí: nosič sám (i přes GFI a úhyby), nebo předávka připravenému (příjemce i s GFI). Dosud tu
    //   rozhodovalo hledání a s nosičem daleko od zóny šla klec dál, jako by poločas pokračoval.
    //   Bez šance obojím (0) zůstává hledání — může najít přihrávku (P188).
    auto lastTurnBestTd = [&](const Player& c) -> bool {
        if (!cageFeatureOn(kFeatLastTurnBestTd) || c.teamSide != state.activeTeam || !freeToAct(c)) return false;
        if (state.getTeamState(c.teamSide).turnNumber < 8) return false;
        const int ezX = (c.teamSide == TeamSide::HOME) ? 25 : 0;
        double own = 0.0;
        Position ownSq{-1, -1};
        const int budget = static_cast<int>(c.movementRemaining) + maxGfiSquares(c);
        for (int y = 0; y < 15; ++y) {
            const Position sq{static_cast<int8_t>(ezX), static_cast<int8_t>(y)};
            if (state.getPlayerAtPosition(sq)) continue;
            const double fail = pathFailProb(state, c, sq, budget, Position{-1, -1});
            if (fail >= 0.0 && 1.0 - fail > own) { own = 1.0 - fail; ownSq = sq; }
        }
        double pm = 0.0;
        int rid = -1;
        Position via{-1, -1}, ez{-1, -1};
        state.forEachOnPitch(c.teamSide, [&](const Player& m) {
            if (m.id == c.id) return;
            Position v{-1, -1}, e{-1, -1};
            const double p = handOffTdChance(state, c, m, &v, &e);
            if (p > pm) { pm = p; rid = m.id; via = v; ez = e; }
        });
        if (dbg) std::fprintf(stderr, "[cage ctl] poslední kolo: TD nosičem %.2f, předávkou %.2f (hráč %d)\n", own, pm, rid);
        p418bDryRun(state, /*ballLoose=*/false);   // P418b1: jen měření, výsledek se nepoužije
        if (own <= 0.0 && pm <= 0.0) return false;
        phase_ = CagePhase::CAGE;
        if (pm > own) {
            Macro ho{MacroType::HAND_OFF_SCORE, c.id, rid, ez};
            ho.viaPos = via;
            queue_ = {ho};
        } else {
            queue_ = {Macro{MacroType::SCORE, c.id, -1, ownSq}};
        }
        stage_ = Stage::DONE;
        return true;
    };
    // ⭐ P213 (uživatel 16.10.2026: „pokud uteče — předat — pokud byl předtím v bezpečí — zdržovat“).
    //   Klec míč neochrání ani po nejlepším plánu (hrozba > 0,15) a spoluhráč po předávce s míčem
    //   doběhne tam, kam soupeř dobře nedosáhne (hrozba ≤ 0,15) ⇒ předat, je-li šance, že míč přežije
    //   (doběh nosiče × chycení × doběh příjemce × bezpečí příjemce), větší než v kleci. Nosič v bezpečí ⇒
    //   nic (zdržuje se jako dosud).
    //   17.10. (uživatel: „i útěk může obsahovat GFI“): doběh nosiče i příjemce smí mít GFI a úhyb do
    //   stupně 3+ (riskTier ≤ 1, celá cesta dohromady); jejich riziko se násobí do přežití míče.
    // P217 (3): `surviveOut` != nullptr ⇒ suchý běh — nic se nezařadí, vrátí šanci, že míč útěkem přežije
    //   (hody předávky a doběhů × nejlepší rána soupeře na příjemce).
    auto orderSafetyHandOff = [&](const Player& c, double* surviveOut = nullptr) -> bool {
        if (!cageFeatureOn(kFeatSafetyHandOff) || c.teamSide != state.activeTeam || !freeToAct(c)) return false;
        if (state.getTeamState(c.teamSide).handOffUsedThisTurn) return false;   // jedna předávka za tah
        // N20: útěk předávkou = začátek fáze 3 — jen když klec do konce poločasu nedojde (uživatel 30.11.: „pokud
        //   nastává situace, kdy máme čas dojít s klecí a děláme něco jiného — je někde problém“). Změřeno (ab13, trpaslíci,
        //   128 her): 38 útěků předávkou mimo TD, 11 skončilo turnoverem, zbytek příjemce odběhl většinou DOZADU.
        const bool n20 = extraFeatureOn(kN20EscapeIsPhase3);
        double threat = blitzThreat(state, c);
        if (threat <= kSafeBlitzThreat) return false;
        const CageAdvancePlan after = advancePlan(state, /*evenInScoringRange=*/true, /*riskyForward=*/false);
        if (after.valid) threat = std::min(threat, after.blitzThreat);
        if (threat <= kSafeBlitzThreat) return false;
        // „Čas máme“ = klec do konce poločasu dojde, NEBO tým má časovou rezervu: cageMakesIt je false i tehdy, když klec
        //   v tomto tahu jen nemůže udělat krok (soupeř na poli, N9a, krajní řádek) — týž háček jako P187 u decideRelease
        //   (review 30.11. nález 1). Po levných kontrolách hrozby (nález 5).
        if (n20 && (teamHasTimeSlack(state, c) || decideRelease(state, c, planner_).cageMakesIt)) return false;
        const TeamSide side = c.teamSide;
        // rezerva: předávka je hod, klec ne. N20 (varianta c): 0,15 — dosavadních 0,05 pustilo útěk, který v 29 % padl
        double best = 1.0 - threat + (n20 ? kN20EscapeMargin : 0.05);
        Macro pick;
        bool found = false;
        state.forEachOnPitch(side, [&](const Player& m) {
            if (m.id == c.id || m.state != PlayerState::STANDING || !m.canAct() || m.hasMoved || m.hasActed ||
                m.hasSkill(SkillName::NoHands) || !cageMayMove(m)) return;
            // 1) nosič na pole vedle příjemce — bez hodu
            Position via{-1, -1};
            double pvOk = 0.0;   // doběh nosiče k příjemci
            const bool rolls = extraFeatureOn(kP213EscapeRolls);
            const int carrierBudget = c.movementRemaining + (rolls ? maxGfiSquares(c) : 0);
            if (c.position.distanceTo(m.position) == 1) {
                via = c.position;
                pvOk = 1.0;
            } else {
                for (const Position& v : m.position.getAdjacent()) {
                    if (!v.isOnPitch() || state.getPlayerAtPosition(v)) continue;
                    if (v.distanceTo(c.position) > carrierBudget) continue;
                    const double pf = pathFailProb(state, c, v, carrierBudget, Position{-1, -1});
                    if (pf < 0.0 || riskTier(pf) > 1 || 1.0 - pf <= pvOk || (!rolls && pf != 0.0)) continue;
                    if (!doubleGfiAllowed(state, c, v, /*withBall=*/false)) continue;   // P241: po předávce míč nemá
                    via = v;
                    pvOk = 1.0 - pf;
                    if (pf == 0.0) break;
                }
            }
            if (!via.isOnPitch()) return;
            // 2) chycení (přehoz Catch / týmový jako u TD předávkou)
            const int target = calculateCatchTarget(state, m, 1);
            double pc = (7 - target) / 6.0;
            pc = passCompletionChance(-1.0, pc, false, m.hasSkill(SkillName::Catch),   // review P253: SSOT
                                      state.getTeamState(side).canUseReroll(), false,
                                      m.hasSkill(SkillName::Loner)).withTeam;
            pc *= animosityGiveChance(c, m);   // Animosity (ř. 7796-7811): na 1 předávka nebude
            if (pvOk * pc <= best) return;
            // 3) bezpečné pole příjemce — i s GFI a úhybem do 3+; napřed pole nejdál od soupeřů
            struct Sq { int key; Position sq; };
            std::vector<Sq> cands;
            const int budget = m.movementRemaining + (rolls ? maxGfiSquares(m) : 0);
            for (int x = m.position.x - budget; x <= m.position.x + budget; ++x)
                for (int y = std::max(1, m.position.y - budget); y <= std::min(13, m.position.y + budget); ++y) {
                    const Position sq{static_cast<int8_t>(x), static_cast<int8_t>(y)};
                    if (!sq.isOnPitch() || (sq != m.position && state.getPlayerAtPosition(sq))) continue;
                    if (countTacklezones(state, sq, side, m.id) > 0) continue;
                    if (distToEndzone(sq, side) < 1) continue;   // pole v zóně = TD, ne útěk (16.10. večer)
                    // N20: jen dopředu — útěk dozadu v útoku neskóruje ani nemá míč v kleci (uživatel 30.11.)
                    //   Měřeno od bližšího z polí nosiče a předávky (via): ani doběh k příjemci nesmí míč vrátit (nález 6).
                    if (n20 && distToEndzone(sq, side) >=
                                   std::min(distToEndzone(c.position, side), distToEndzone(via, side))) continue;
                    cands.push_back({threatsTo(state, sq, side) * 100 + distToEndzone(sq, side), sq});
                }
            std::sort(cands.begin(), cands.end(), [](const Sq& a, const Sq& b) { return a.key < b.key; });
            // napřed jen pole bez hodu; s hodem (do 3+) jen když bez hodu žádné bezpečné není
            // (uživatel 17.10.: „více riskantní pouze když není jiná možnost mín riskantní“)
            bool safeFound = false;
            for (int pass = 0; pass < (rolls ? 2 : 1) && !safeFound; ++pass) {
            int tried = 0;
            for (const Sq& q : cands) {
                const double pr = q.sq == m.position ? 0.0 : pathFailProb(state, m, q.sq, budget, Position{-1, -1});
                if (pr < 0.0 || riskTier(pr) > 1 || (pass == 0) != (pr == 0.0)) continue;
                if (pr > 0.0 && !doubleGfiAllowed(state, m, q.sq, /*withBall=*/true)) continue;   // P241
                if (++tried > 10) break;
                GameState proj = state.clone();
                proj.getPlayer(c.id).position = via;
                Player& pm = proj.getPlayer(m.id);
                pm.position = q.sq;
                proj.ball = BallState::carried(q.sq, m.id);
                const double tm = blitzThreat(proj, pm, kSafeBlitzThreat);
                if (tm > kSafeBlitzThreat) continue;
                safeFound = true;
                const double survive = pvOk * pc * (1.0 - pr) * (1.0 - tm);
                if (survive > best) {
                    best = survive;
                    pick = Macro{MacroType::HAND_OFF_SCORE, c.id, m.id, q.sq};
                    pick.viaPos = via;
                    found = true;
                }
                if (pass == 0) break;   // nejbezpečnější dosažitelné pole bez hodu
            }
            }
        });
        if (dbg) std::fprintf(stderr, "[cage ctl] P213: klec míč udrží %.2f, předávka kvůli bezpečí %s\n", 1.0 - threat,
                              found ? "ANO" : "ne");
        if (!found) return false;
        if (surviveOut) { *surviveOut = best; return true; }
        phase_ = CagePhase::CAGE;
        // N20: útěk předávkou = fáze 3 — ale až když míč příjemce opravdu má (next() povýší); předávka i chycení jsou hody
        //   a nevydařené (29 % v ab13) nesmí nechat příjemce ani nosiče „vypuštěné“ (review 30.11. nálezy 2–3)
        if (n20) pendingRelease_ = pick.targetId;
        queue_ = {pick};
        stage_ = Stage::DONE;
        return true;
    };
    // ⭐ P217 (3) (uživatel 19.10.2026: „dokud je bezpečná klec — nic jiného — pak útěk nebo TD, když klec
    //   nedojde nebo není bezpečná“; „přednost má to, co má nejnižší pravděpodobnost neúspěchu — počítej
    //   i naše kolo — dodge a GFI — i další kolo soupeře pro blitz na nosiče“; „počítej jen aktuální kolo
    //   a pak maximální odpověď oponenta v příštím kole — víc dopředu určitě ne a složitý výpočet taky ne“).
    //   Klec není bezpečná nebo nestihne dojít ⇒ každá varianta dostane šanci na úspěch: TD teď = hody
    //   tohoto tahu; klec / útěk / výběh = hody tohoto tahu × míč přežije nejlepší ránu soupeře. Hraje se
    //   nejvyšší. Útěk i výběh jen do bezpečí (hrozba ≤ 0,15; uživatel 08.10.: „když nosič nemůže skórovat
    //   ani být v bezpečí — nesmí nastat“), u výběhu hrozba bez rohů (za vybíhajícím nedojdou). Při shodě
    //   vyhrává dřívější v pořadí klec · útěk · výběh · předávka teď · TD teď (pozdější TD nechá soupeři méně
    //   tahů). Vrací true, když řadič tah zařadil; jinak `p217Cage` / `p217Run` řekne, co dělá zbytek.
    bool p217Cage = false, p217Run = false;
    auto bestChance = [&](const Player& c, bool walksIn) -> bool {
        if (!extraFeatureOn(kP217BestChance) || c.teamSide != state.activeTeam || !freeToAct(c)) return false;
        const TeamSide side = c.teamSide;
        if (state.getTeamState(side).turnNumber >= 8) return false;   // poslední kolo: lastTurnBestTd
        double threat = blitzThreat(state, c);
        // levná kontrola napřed: bezpečný už teď a (čas, nebo zdržování) ⇒ nic dalšího se nepočítá
        if (threat <= kSafeBlitzThreat && (walksIn || teamHasTimeSlack(state, c))) return false;
        const CageAdvancePlan cage = advancePlan(state, /*evenInScoringRange=*/true, /*riskyForward=*/false);
        if (cage.valid) threat = std::min(threat, cage.blitzThreat);
        const bool safe = threat <= kSafeBlitzThreat;
        if (safe && teamHasTimeSlack(state, c)) return false;  // bezpečná klec s časem — nic jiného
        if (safe && walksIn) return false;                     // zdržování (P175 / P217 (1))
        // klec dál — jen když do konce poločasu dojde (uživatel: „útěk nebo TD, když klec nedojde“)
        const bool cageArrives = decideRelease(state, c, planner_).cageMakesIt;
        double vCage = cageArrives ? 1.0 - threat : 0.0;
        if (cage.valid && cage.carrierGfi > 0) {
            for (const Macro& m : cage.macros) {
                if (m.playerId != c.id) continue;
                const double pf = pathFailProb(state, c, m.targetPos, c.movementRemaining + cage.carrierGfi, Position{-1, -1});
                if (pf >= 0.0) vCage *= 1.0 - pf;
            }
        }
        double vEsc = 0.0;
        const bool canEsc = orderSafetyHandOff(c, &vEsc);
        const Position dest = farthestSafeForward(state, c, c.movementRemaining);
        double vRun = 0.0;
        if (dest != c.position) {
            const double lone = loneCarrierThreatAt(state, c, dest);
            const double pf = pathFailProb(state, c, dest, c.movementRemaining, Position{-1, -1});
            if (lone <= kSafeBlitzThreat && pf >= 0.0) vRun = (1.0 - pf) * (1.0 - lone);
        }
        const int ezX = (side == TeamSide::HOME) ? 25 : 0;
        double vNow = 0.0;
        Position nowSq{-1, -1};
        const int budget = static_cast<int>(c.movementRemaining) + maxGfiSquares(c);
        for (int y = 0; y < 15; ++y) {
            const Position sq{static_cast<int8_t>(ezX), static_cast<int8_t>(y)};
            if (state.getPlayerAtPosition(sq)) continue;
            const double fail = pathFailProb(state, c, sq, budget, Position{-1, -1});
            if (fail >= 0.0 && 1.0 - fail > vNow) { vNow = 1.0 - fail; nowSq = sq; }
        }
        double vMate = 0.0;
        int rid = -1;
        Position via{-1, -1}, ez{-1, -1};
        state.forEachOnPitch(side, [&](const Player& m) {
            if (m.id == c.id) return;
            Position v{-1, -1}, e{-1, -1};
            const double p = handOffTdChance(state, c, m, &v, &e);
            if (p > vMate) { vMate = p; rid = m.id; via = v; ez = e; }
        });
        enum { CAGE, ESC, RUN, MATE, NOW } pick = CAGE;
        double best = vCage;   // 0 ⇒ klec mimo hru (nedojde)
        constexpr double eps = 1e-9;
        if (canEsc && vEsc > best + eps) { best = vEsc; pick = ESC; }
        if (vRun > best + eps) { best = vRun; pick = RUN; }
        if (rid >= 0 && vMate > best + eps) { best = vMate; pick = MATE; }
        if (nowSq.isOnPitch() && vNow > best + eps) { best = vNow; pick = NOW; }
        if (best <= 0.0) return false;   // nic nevychází ⇒ nerozhoduje se tu (dál jako dosud)
        if (dbg) std::fprintf(stderr, "[cage ctl] P217 šance na úspěch: klec %.2f · útěk %.2f · výběh %.2f · předávkou teď %.2f "
                              "· teď %.2f (hrozba %.2f, bezpečná %d) => %d\n", vCage, vEsc, vRun, vMate, vNow, threat, safe,
                              static_cast<int>(pick));
        switch (pick) {
            case CAGE: p217Cage = true; return false;
            case RUN: p217Run = true; return false;
            case ESC: return orderSafetyHandOff(c);
            case MATE: {
                Macro ho{MacroType::HAND_OFF_SCORE, c.id, rid, ez};
                ho.viaPos = via;
                phase_ = CagePhase::CAGE;
                queue_ = {ho};
                stage_ = Stage::DONE;
                return true;
            }
            case NOW:
                phase_ = CagePhase::CAGE;
                queue_ = {Macro{MacroType::SCORE, c.id, -1, nowSq}};
                stage_ = Stage::DONE;
                return true;
        }
        return false;
    };
    scoringRangeCage_ = false;
    if (goal == TurnGoal::SCORE_BALL && state.ball.isHeld && state.ball.carrierId > 0) {
        const Player& c = state.getPlayer(state.ball.carrierId);
        const bool lastTurn = state.getTeamState(c.teamSide).turnNumber >= 8;
        bool walksIn = false;
        Position scoreSq{-1, -1};            // pole zóny, podle kterého se rozhodlo — tam TD i půjde
        const int ezX = (c.teamSide == TeamSide::HOME) ? 25 : 0;
        for (int y = 0; y < 15 && !walksIn; ++y) {
            const Position sq{static_cast<int8_t>(ezX), static_cast<int8_t>(y)};
            if (state.getPlayerAtPosition(sq)) continue;
            walksIn = pathFailProb(state, c, sq, c.movementRemaining, Position{-1, -1}) == 0.0;
            if (walksIn) scoreSq = sq;
        }
        scoringRangeCage_ = !lastTurn && !walksIn && c.teamSide == state.activeTeam;
        // ⭐ P175, druhá polovina (uživatel 08.10.2026: „pokud hrozí blitz na nosiče a ztráta — je
        //   lepší dát TD dříve“; „toto by mohlo vrátit skavenům skórování“). Nosič do zóny dojde
        //   jen přes hod (GFI / úhyb). Dosud v takovém tahu vedla klec vždy (K3 z 06.10., psané
        //   pro trpaslíky). Teď se porovná: šance, že TD teď vyjde, proti šanci, že míč přežije
        //   soupeřův tah (1 − hrozba rány na nosiče). Je-li TD teď aspoň stejně pravděpodobné,
        //   klec nevede a skóruje se (rozhoduje hledání). Trpaslík v kleci má hrozbu kolem 2 %,
        //   takže dál čeká na jistotu; osamělý rychlý nosič s hrozbou 33–55 % běží pro TD.
        if (scoringRangeCage_ && cageFeatureOn(kFeatScoreEarly)) {
            double scoreNow = 0.0;
            const int budget = static_cast<int>(c.movementRemaining) + maxGfiSquares(c);
            for (int y = 0; y < 15; ++y) {
                const Position sq{static_cast<int8_t>(ezX), static_cast<int8_t>(y)};
                if (state.getPlayerAtPosition(sq)) continue;
                const double fail = pathFailProb(state, c, sq, budget, Position{-1, -1});
                if (fail >= 0.0 && 1.0 - fail > scoreNow) { scoreNow = 1.0 - fail; scoreSq = sq; }
            }
            double threat = blitzThreat(state, c);
            // Review 08.10.2026: hrozba na začátku tahu je hrozba na klec, jak ji nechal SOUPEŘ
            // (odtlačené rohy). Rozhoduje hrozba PO našem tahu — když klec tento tah dostavíme
            // nebo s ní postoupíme do bezpečí, míč přežije a přes hody se neběží.
            if (scoreNow > 0.0 && scoreNow >= 1.0 - threat && freeToAct(c)) {
                const CageAdvancePlan after = advancePlan(state, /*evenInScoringRange=*/true);
                if (after.valid) threat = std::min(threat, after.blitzThreat);
            }
            if (scoreNow > 0.0 && scoreNow >= 1.0 - threat) scoringRangeCage_ = false;
            if (dbg) std::fprintf(stderr, "[cage ctl] TD teď %.2f × míč přežije %.2f => %s\n", scoreNow, 1.0 - threat,
                                  scoringRangeCage_ ? "klec" : "skórovat hned");
        }
        // ⭐⭐ P175 (uživatel 08.10.2026: „obecně chci, ať s TD zdržujeme za všechny, ale jen v případě,
        //   kdy máme balon bezpečně v držení a nehrozí blitz na nosiče — na druhou stranu pokud
        //   hrozí blitz na nosiče a ztráta, je lepší dát TD dříve — toto je obojí obecné
        //   pravidlo“). Nosič by do zóny došel bez hodu, není poslední kolo poločasu a soupeř na
        //   něj v příštím tahu nedosáhne, nebo jen ranou „dvě kostky, vybírá nosič“ (hrozba ≤ 0,15; do 08.10. večer 0,05) ⇒ TENTO TAH SE
        //   NESKÓRUJE: nosič stojí, kolem něj se dostaví klec a skórovací makra ani pohyb nosiče
        //   hledání nedostane. Jakmile hrozba na začátku některého dalšího tahu stoupne, nebo
        //   přijde 8. kolo, skóruje se hned (rozhoduje hledání jako dosud).
        if (cageFeatureOn(kFeatStall) && walksIn && !lastTurn && c.teamSide == state.activeTeam &&
            freeToAct(c) && blitzThreat(state, c) <= kSafeBlitzThreat) {
            stalling_ = true;
            phase_ = CagePhase::CAGE;
            if (dbg) std::fprintf(stderr, "[cage ctl] zdržování TD: nosič v bezpečí (hrozba rány %.2f), kolo %d\n",
                                  blitzThreat(state, c), state.getTeamState(c.teamSide).turnNumber);
            CageAdvancePlan fill = stallPlan(state, c);
            if (fill.valid) queue_ = std::move(fill.macros);
            stage_ = Stage::AFTER_ADVANCE;
            return;
        }
        // ⭐⭐⭐ P178 (uživatel 08.10.2026: „aby nepřicházeli o míč později — tam má být kontrola, ať
        //   raději skórují, než zůstat jako cíl pro blitz“; „když nosič nemůže skórovat ani být
        //   v bezpečí — nesmí nastat“). Dosud v tahu, kde se nezdržuje, řadič ustoupil a skórování
        //   nechal na hledání — a to někdy neskórovalo (skaven, 80 poločasů: 2 ze 17 tahů s
        //   nosičem do 9 polí od zóny). Teď TD PŘIKÁŽE ŘADIČ: když nosič do zóny dojde bez hodu
        //   (a nezdržuje se — tedy hrozí rána nebo je poslední kolo), nebo když dojde jen přes
        //   hod a TD teď je aspoň stejně pravděpodobné jako to, že míč přežije soupeřův tah.
        //   Poslední kolo s TD jen přes hod zůstává hledání (může najít lepší šanci přihrávkou).
        if (lastTurn && !walksIn && lastTurnBestTd(c)) return;
        if (bestChance(c, walksIn)) return;                       // P217 (3)
        if (p217Cage || p217Run) scoringRangeCage_ = true;        // klec / výběh: TD se tento tah nehraje
        // P213 (uživatel 16.10. večer): útěk do bezpečí má PŘEDNOST před TD předávkou — hody jsou stejné
        // (chycení, případně úhyb a GFI), pozdější TD nechá soupeři méně kol na vyrovnání; TD předávkou
        // jen tehdy, když bezpečné pole mimo dosah soupeřů není. Poslední kolo zvlášť (výše: vždy TD).
        const bool p217Decided = p217Cage || p217Run;
        if (!p217Decided && extraFeatureOn(kP213EscapeFirst) && !lastTurn && !walksIn && orderSafetyHandOff(c)) return;
        if (!p217Decided && !walksIn && orderViaMate(c)) return;
        if (!p217Decided && cageFeatureOn(kFeatForceScore) && !scoringRangeCage_ && (walksIn || !lastTurn) &&
            c.teamSide == state.activeTeam && freeToAct(c)) {
            if (dbg) std::fprintf(stderr, "[cage ctl] TD příkazem řadiče (dojde bez hodu %d, poslední kolo %d)\n", walksIn, lastTurn);
            phase_ = CagePhase::CAGE;
            queue_ = {Macro{MacroType::SCORE, c.id, -1, scoreSq}};
            stage_ = Stage::DONE;
            return;
        }
        if (dbg) std::fprintf(stderr, "[cage ctl] SCORE_BALL: dojde bez hodu %d, poslední kolo %d => %s\n",
                              walksIn, lastTurn, scoringRangeCage_ ? "klec jde dál" : "rozhoduje hledání");
    }
    if (goal == TurnGoal::ADVANCE_BALL && state.ball.isHeld && state.ball.carrierId > 0 &&
        lastTurnBestTd(state.getPlayer(state.ball.carrierId))) return;
    if (goal == TurnGoal::ADVANCE_BALL && state.ball.isHeld && state.ball.carrierId > 0 &&
        bestChance(state.getPlayer(state.ball.carrierId), false)) return;   // P217 (3)
    const bool escapeFirst = extraFeatureOn(kP213EscapeFirst) && !p217Cage && !p217Run;
    if (goal == TurnGoal::ADVANCE_BALL && state.ball.isHeld && state.ball.carrierId > 0 && escapeFirst &&
        orderSafetyHandOff(state.getPlayer(state.ball.carrierId))) return;   // P213 před TD předávkou (16.10.)
    if (goal == TurnGoal::ADVANCE_BALL && state.ball.isHeld && state.ball.carrierId > 0 && !p217Cage && !p217Run &&
        orderViaMate(state.getPlayer(state.ball.carrierId))) return;
    if (goal == TurnGoal::ADVANCE_BALL && state.ball.isHeld && state.ball.carrierId > 0 && !escapeFirst && !p217Cage && !p217Run &&
        orderSafetyHandOff(state.getPlayer(state.ball.carrierId))) return;   // staré pořadí (jen měření)
    if (goal != TurnGoal::ADVANCE_BALL && !scoringRangeCage_) {
        if (dbg) std::fprintf(stderr, "[cage ctl] bez plánu: cíl tahu %d není ADVANCE_BALL\n", static_cast<int>(goal));
        return;
    }
    const Player& carrier = state.getPlayer(state.ball.carrierId);
    if (!freeToAct(carrier)) {
        if (dbg) std::fprintf(stderr, "[cage ctl] bez plánu: nosič %d už hrál nebo nestojí\n", carrier.id);
        return;
    }
    if (dbg) {
        const ReleaseDecision r = decideRelease(state, carrier, planner_);
        std::fprintf(stderr, "[cage ctl] nosič %d (%d,%d): do TD %d, tahů %d, krok klece %d, další tempo %d, "
                     "klec doběhne %d, sólo doběhne %d, už vypuštěn %d => %s\n",
                     carrier.id, carrier.position.x, carrier.position.y, r.dist, r.turnsLeft, r.cageStep,
                     r.futurePace, r.cageMakesIt, r.soloMakesIt, released(state, carrier),
                     (released(state, carrier) || r.release) ? "VÝBĚH (fáze 3)" : "KLEC (fáze 2)");
    }

    // P217 (3): volba klec / výběh přebíjí rozhodnutí podle vzdálenosti (decideRelease)
    if (!released(state, carrier) && !p217Run && (p217Cage || !decideRelease(state, carrier, planner_).release)) {
        phase_ = CagePhase::CAGE;
        // ⭐ P154 (uživatel 07.10.2026: „zkus dát všechny hráče na klec a na konci kdyžtak
        //   provést i blitz — blitz je sice jeden za kolo, ale bezpečí nosiče je důležitější
        //   než pravidlo využít blitz každé kolo“). NAPŘED KLEC ZE VŠECH VOLNÝCH HRÁČŮ: vyjde-li
        //   bez hodu se čtyřmi rohy (krokem, nebo už stojí), hraje se hned a uvolňovací rány,
        //   příchody pro asistenci ani blitz řadiče se nekonají — rány a blitz zbydou hledání
        //   na konec tahu. Dosud šly rány napřed a braly hráče, ze kterých se pak klec
        //   nepostavila („v dosahu jen ti, co hráli jinde“: hlavní důvod 44 ze 106 nečistých
        //   tahů trpaslíků, 40 poločasů TV1500). Uvolňuje se jen, když klec čtyři rohy nemá.
        CageAdvancePlan pre = planner_.build(state, {}, scoringRangeCage_);
        {
            int standing = 0;
            for (int cx : {-1, 1}) for (int cy : {-1, 1}) {
                const Player* q = state.getPlayerAtPosition({static_cast<int8_t>(carrier.position.x + cx),
                                                             static_cast<int8_t>(carrier.position.y + cy)});
                if (q && q->teamSide == carrier.teamSide && q->state == PlayerState::STANDING) ++standing;
            }
            const bool cleanByPlan = pre.valid && pre.filledCorners - pre.gfiCorners >= 4;   // roh na GFI tento tah nestojí
            // P169 krok 4 (07.10.2026): stojí-li u nosiče soupeř, klec „čistá“ není — napřed rány.
            const bool carrierMarked = cageFeatureOn(kFeatMarkers) &&
                                       countTacklezones(state, carrier.position, carrier.teamSide) > 0;
            // P172: klec, která stojí, ale nepostoupí („plán není“), zkratku nebere — pokračuje
            // se ranami na uvolnění a blitzem na proboření obrany níž.
            // P229: zeď přímo před klecí rozhoduje dřív než plán „klec napřed“ — ten by pomalejší
            // klec stáhl dozadu nebo poslal bokem (s P228 jsou rohy u zdi špinavé)
            wallClearing_ = false;
            if (!carrierMarked && extraFeatureOn(kP229WallBreak) && planWallBreak(state, carrier)) {
                stage_ = wallClearing_ ? Stage::WALL_CLEAR : Stage::AFTER_ADVANCE;   // P233: další rány do zdi, dokud jdou
                return;
            }
            if (!carrierMarked && (cleanByPlan || (!cageFeatureOn(kFeatPhaseOneBlitz) && !pre.valid && standing >= 4))) {
                if (!cleanByPlan) { stage_ = Stage::AFTER_ADVANCE; return; }
                if (dbg) std::fprintf(stderr, "[cage ctl] klec napřed: plán se čtyřmi rohy (krok %d, rohů %d)\n",
                                      pre.step, pre.filledCorners);
                queue_ = std::move(pre.macros);
                stage_ = Stage::AFTER_ADVANCE;
                return;
            }
        }
        // Klec čtyři rohy nemá ⇒ soupeř na poli rohu se napřed shodí (uživatel 02.10.).
        // ⭐ P169 krok 4 (uživatel 07.10.2026: „nosič stojí vedle soupeře — tohle jsem na konci
        //   našeho tahu měl za opravené“). NEBYLO: rány řadiče mířily jen na soupeře na ČTYŘECH
        //   úhlopříčných polích (rozích). Soupeř, který stál před nosičem, za ním nebo vedle
        //   něj, zůstal — a nosič v zóně nikam bez úhybu nemůže. Změřeno (trpaslíci, 160
        //   poločasů): po tahu s nosičem vedle soupeře přišel míč v dalším tahu v 33 z 84
        //   případů (39 %), jinak v 9 %. Teď se shazuje soupeř na KTERÉMKOLI z osmi polí.
        std::vector<Macro> macros;
        getAvailableMacros(state, macros, config_.dauntlessInOffer);
        std::vector<int> usedAttackers;
        for (const Position& d : carrier.position.getAdjacent()) {
            if (!d.isOnPitch()) continue;
            if (!cageFeatureOn(kFeatMarkers) && (std::abs(d.x - carrier.position.x) != 1 ||
                                                 std::abs(d.y - carrier.position.y) != 1)) continue;
            const Player* opp = state.getPlayerAtPosition(d);
            if (!opp || opp->teamSide == carrier.teamSide ||
                opp->state != PlayerState::STANDING) continue;
            // P169 krok 8 (07.10.2026): KDO HO ODTLAČÍ PRYČ OD NOSIČE. Dosud vyhrál hráč s Block,
            // pak síla — bez ohledu na to, kam odtlačení povede. Soupeř se odtlačuje směrem OD
            // útočníka: stojí-li útočník „za“ ním, tlačí ho k nosiči nebo kolem něj a soupeř u
            // nosiče zůstane (31 z 36 tahů s nosičem vedle soupeře: stál u něj už na začátku,
            // ve 20 z nich řadič ránu zahrál a soupeř tam byl dál). Pořadí: (1) po odtlačení
            // už u nosiče nestojí, (2) víc kostek pro nás, (3) Block, (4) síla.
            auto clearsCarrier = [&](const Player& a) {
                const int ddx = opp->position.x - a.position.x, ddy = opp->position.y - a.position.y;
                for (int rot = -1; rot <= 1; ++rot) {
                    // směr odtlačení a jeho dva sousedé (o 45°)
                    static const int ring[8][2] = {{1,0},{1,1},{0,1},{-1,1},{-1,0},{-1,-1},{0,-1},{1,-1}};
                    int at = 0;
                    for (int i = 0; i < 8; ++i) if (ring[i][0] == ddx && ring[i][1] == ddy) at = i;
                    const int k = (at + rot + 8) % 8;
                    const Position dest{static_cast<int8_t>(opp->position.x + ring[k][0]),
                                        static_cast<int8_t>(opp->position.y + ring[k][1])};
                    if (!dest.isOnPitch() || state.getPlayerAtPosition(dest)) continue;
                    if (dest.distanceTo(carrier.position) >= 2) return true;
                }
                return false;
            };
            auto rank = [&](const Player& a) {
                return 1000 * (cageFeatureOn(kFeatMarkers) && clearsCarrier(a) ? 1 : 0) + 100 * std::clamp(blockDiceCount(state, a, *opp), -3, 3) +
                       10 * (a.hasSkill(SkillName::Block) ? 1 : 0) + a.stats.strength;
            };
            const Macro* pickBlock = nullptr;
            for (const Macro& m : macros) {
                if (m.type != MacroType::BLOCK || m.targetId != opp->id) continue;
                if (m.playerId == carrier.id) continue;   // nosič nebojuje
                if (std::find(usedAttackers.begin(), usedAttackers.end(), m.playerId) !=
                    usedAttackers.end()) continue;
                const Player& a = state.getPlayer(m.playerId);
                if (!pickBlock || rank(a) > rank(state.getPlayer(pickBlock->playerId))) pickBlock = &m;
            }
            if (pickBlock) {
                queue_.push_back(*pickBlock);
                usedAttackers.push_back(pickBlock->playerId);
            }
        }
        // ⭐ P154 (a) (uživatel 07.10.2026: „uvolnit rohového blokem nebo blitzem — nebo jej
        //   nahradit volným“): spoluhráč, kterého drží v zóně jediný soupeř, na roh bez úhybu
        //   nedojde (16 % prázdných rohů, 40 poločasů na main). Soupeře mu z cesty shodí JINÝ
        //   náš hráč — jen bezpečnou ranou: 2+ kostky, které vybíráme my, a útočník má Block
        //   (pád útočníka jen na dvě lebky). Náhradu volným hráčem dělá výběr rohů v plánovači.
        {
            struct Freeing { const Macro* m; int freed; };
            std::vector<Freeing> cands;
            for (const Macro& m : macros) {
                if (m.type != MacroType::BLOCK || m.playerId == carrier.id) continue;
                const Player& a = state.getPlayer(m.playerId);
                const Player& d = state.getPlayer(m.targetId);
                if (!freeToAct(a) || !a.hasSkill(SkillName::Block)) continue;
                if (frenzyCorner(a, carrier)) continue;
                if (blockDiceCount(state, a, d) < 2) continue;
                int freed = 0;
                state.forEachOnPitch(carrier.teamSide, [&](const Player& t) {
                    if (t.id == a.id || t.id == carrier.id || !freeToAct(t)) return;
                    if (t.position.distanceTo(d.position) != 1) return;
                    // drží ho jen tenhle jeden soupeř?
                    if (countTacklezones(state, t.position, t.teamSide, t.id) == 1) ++freed;
                });
                if (freed > 0) cands.push_back({&m, freed});
            }
            std::stable_sort(cands.begin(), cands.end(),
                             [](const Freeing& x, const Freeing& y) { return x.freed > y.freed; });
            std::vector<int> usedTargets;
            for (const Macro& q : queue_) usedTargets.push_back(q.targetId);
            for (const Freeing& f : cands) {
                if (std::find(usedAttackers.begin(), usedAttackers.end(), f.m->playerId) != usedAttackers.end()) continue;
                if (std::find(usedTargets.begin(), usedTargets.end(), f.m->targetId) != usedTargets.end()) continue;
                queue_.push_back(*f.m);
                usedAttackers.push_back(f.m->playerId);
                usedTargets.push_back(f.m->targetId);
            }
        }
        // ⭐ P154 (a) pokračování (uživatel 07.10.2026: „využij i blitz a block pro uvolnění
        //   klece“, „nezapomeň na příchod pro asistenci u blitz a block“). Soupeř, který stojí
        //   na poli rohu nebo jako jediný drží našeho volného hráče, a bezpečná rána na něj
        //   zatím není: (A) volný spoluhráč PŘIJDE PRO ASISTENCI (bez hodu, na pole vedle
        //   soupeře), takže hráč s Block, který u soupeře už stojí, hází 2+ kostky, které
        //   vybíráme my; (B) jinak jeden BLITZ za tah: hráč s Block doběhne bez úhybu, nejvýš s 1× GFI
        //   s přehozem (30.10.), a z pole, kam dojde, má 2+ kostky; z kandidátů bez GFI, nejvíc kostek, nejkratší doběh.
        {
            const TeamSide side = carrier.teamSide;
            auto used = [&](int id) {
                return std::find(usedAttackers.begin(), usedAttackers.end(), id) != usedAttackers.end();
            };
            auto targeted = [&](int id) {
                for (const Macro& q : queue_) if (q.targetId == id) return true;
                return false;
            };
            std::vector<int> blockers;
            auto addBlocker = [&](int id) {
                if (std::find(blockers.begin(), blockers.end(), id) == blockers.end()) blockers.push_back(id);
            };
            for (const Position& sq : carrier.position.getAdjacent()) { // soupeř vedle nosiče (i na rohu)
                if (!sq.isOnPitch()) continue;
                if (!cageFeatureOn(kFeatMarkers) && (sq.x == carrier.position.x || sq.y == carrier.position.y)) continue;
                const Player* o = state.getPlayerAtPosition(sq);
                if (o && o->teamSide != side && o->state == PlayerState::STANDING) addBlocker(o->id);
            }
            state.forEachOnPitch(side, [&](const Player& t) {           // jediný držitel našeho volného hráče
                if (t.id == carrier.id || !freeToAct(t)) return;
                if (countTacklezones(state, t.position, side, t.id) != 1) return;
                for (const Position& sq : t.position.getAdjacent()) {
                    if (!sq.isOnPitch()) continue;
                    const Player* o = state.getPlayerAtPosition(sq);
                    if (o && o->teamSide != side && o->state == PlayerState::STANDING) addBlocker(o->id);
                }
            });
            bool blitzPlanned = state.getTeamState(side).blitzUsedThisTurn;
            for (int eid : blockers) {
                if (targeted(eid)) continue;
                const Player& e = state.getPlayer(eid);
                bool done = false;
                // (A) příchod pro asistenci
                state.forEachOnPitch(side, [&](const Player& a) {
                    if (done || a.id == carrier.id || !freeToAct(a) || used(a.id)) return;
                    if (!a.hasSkill(SkillName::Block) || a.position.distanceTo(e.position) != 1) return;
                    if (frenzyCorner(a, carrier)) return;
                    state.forEachOnPitch(side, [&](const Player& m) {
                        if (done || m.id == a.id || m.id == carrier.id || !cageMayMove(m) || used(m.id)) return;   // pomocník se přesouvá ⇒ ne Wild Animal (P211b)
                        if (countTacklezones(state, m.position, side, m.id) > 0) return;   // pomocník musí být volný
                        if (std::abs(m.position.x - carrier.position.x) == 1 &&
                            std::abs(m.position.y - carrier.position.y) == 1) return;      // roh zůstává rohem
                        for (const Position& sq : e.position.getAdjacent()) {
                            if (done) break;
                            if (!sq.isOnPitch() || state.getPlayerAtPosition(sq)) continue;
                            if (sq.distanceTo(m.position) > m.movementRemaining) continue;
                            if (pathFailProb(state, m, sq, m.movementRemaining, Position{-1, -1}) != 0.0) continue;
                            GameState trial = state.clone();
                            trial.getPlayer(m.id).position = sq;
                            if (blockDiceCount(trial, trial.getPlayer(a.id), trial.getPlayer(eid)) < 2) continue;
                            Macro mv{MacroType::REPOSITION, m.id, -1, sq};
                            mv.cageManaged = true;
                            queue_.push_back(mv);
                            queue_.push_back(Macro{MacroType::BLOCK, a.id, eid, {-1, -1}});
                            usedAttackers.push_back(m.id);
                            usedAttackers.push_back(a.id);
                            done = true;
                        }
                    });
                });
                if (done || blitzPlanned) continue;
                // (B) blitz — nejlepší kandidát (bez GFI, nejvíc kostek, nejkratší doběh; review 30.10. nález 2)
                int bzId = -1;
                std::tuple<int, int, int> bzKey{INT_MAX, INT_MAX, INT_MAX};
                state.forEachOnPitch(side, [&](const Player& b) {
                    if (done || b.id == carrier.id || !freeToAct(b) || used(b.id)) return;
                    if (!b.hasSkill(SkillName::Block) || b.position.distanceTo(e.position) <= 1) return;
                    if (std::abs(b.position.x - carrier.position.x) == 1 &&
                        std::abs(b.position.y - carrier.position.y) == 1) return;          // roh neblitzuje
                    Position landing{-1, -1};
                    int steps = 0;
                    if (!blitzLandingDiceFree(state, b, e.position, landing, steps)) return;
                    if (!cageBlitzGfiOk(state, b, steps)) return;                           // nejvýš 1× GFI s přehozem
                    GameState trial = state.clone();
                    trial.getPlayer(b.id).position = landing;
                    const int dice = blockDiceCount(trial, trial.getPlayer(b.id), trial.getPlayer(eid));
                    if (dice < 2) return;
                    const std::tuple<int, int, int> key{blitzGfiCount(b, steps), -dice, steps};
                    if (key < bzKey) { bzKey = key; bzId = b.id; }
                });
                if (bzId >= 0) {
                    queue_.push_back(Macro{MacroType::BLITZ, bzId, eid, {-1, -1}});
                    usedAttackers.push_back(bzId);
                    blitzPlanned = true;
                }
            }
        }
        // ⭐⭐ P172 — PRVNÍ FÁZE CELOTAHU (uživatel 07.10.2026: „první bude klec — kde bude v obsahu
        //   i blitz pro proboření obrany nebo blocky na uvolnění klece — pak se provede celý pohyb
        //   klece s nosičem — pak ostatní věci — např. blitz, když nebyl proveden — nakonec kdyžtak
        //   faul“). BLITZ NA PROBOŘENÍ OBRANY: když rány výš blitz nespotřebovaly, zkusí se, jestli
        //   by shození některého soupeře v cestě klece dalo lepší postup (víc stojících rohů, pak
        //   delší krok) než bez něj. Jen bezpečný blitz: hráč s Block, doběh bez úhybu, nejvýš 1× GFI s přehozem (30.10.),
        //   2+ kostky, které vybíráme my; roh klece ani nosič neblitzují. Postup klece se pak
        //   plánuje znovu na desce po ráně (planAdvance).
        {
            const TeamSide side = carrier.teamSide;
            const int fdx = (side == TeamSide::HOME) ? 1 : -1;
            bool blitzQueued = state.getTeamState(side).blitzUsedThisTurn;
            for (const Macro& q : queue_) blitzQueued |= (q.type == MacroType::BLITZ);
            auto planScore = [](const CageAdvancePlan& p) {
                return p.valid ? 100 * (p.filledCorners - p.gfiCorners) + p.step : -1;
            };
            if (!blitzQueued && cageFeatureOn(kFeatPhaseOneBlitz)) {
                std::vector<const Player*> inPath;
                state.forEachOnPitch(opponent(side), [&](const Player& o) {
                    if (o.state != PlayerState::STANDING) return;
                    const int ahead = (o.position.x - carrier.position.x) * fdx;
                    if (ahead < 1 || ahead > static_cast<int>(carrier.movementRemaining) + 2) return;
                    if (std::abs(o.position.y - carrier.position.y) > 3) return;
                    inPath.push_back(&o);
                });
                std::sort(inPath.begin(), inPath.end(), [&](const Player* a, const Player* b) {
                    return a->position.distanceTo(carrier.position) < b->position.distanceTo(carrier.position);
                });
                if (inPath.size() > 3) inPath.resize(3);
                const int base = planScore(pre);
                int bestScore = base, bestBlitzer = -1, bestTarget = -1, bestGfi = 9;
                for (const Player* o : inPath) {
                    // Napřed BEZ plánování vybrat jednoho blitzujícího na cíl (nejvíc kostek, pak
                    // nejkratší doběh) — plán klece se pak staví jen jednou na cíl. (První verze
                    // stavěla plán pro každou dvojici hráč × cíl: sada testů 90 s → 32 min.)
                    int pickId = -1, pickDice = 0, pickSteps = 99, pickGfi = 9;
                    Position pickLanding{-1, -1};
                    state.forEachOnPitch(side, [&](const Player& b) {
                        if (b.id == carrier.id || !freeToAct(b) || !b.hasSkill(SkillName::Block)) return;
                        for (const Macro& q : queue_) if (q.playerId == b.id) return;
                        if (std::abs(b.position.x - carrier.position.x) == 1 &&
                            std::abs(b.position.y - carrier.position.y) == 1) return;      // roh neblitzuje
                        if (countTacklezones(state, b.position, side, b.id) > 0) return;    // jen volný hráč
                        Position landing = b.position;
                        int steps = 0;
                        if (b.position.distanceTo(o->position) > 1) {
                            if (!blitzLandingDiceFree(state, b, o->position, landing, steps)) return;
                            if (!cageBlitzGfiOk(state, b, steps)) return;
                        }
                        GameState at = state.clone();
                        at.getPlayer(b.id).position = landing;
                        const int dice = blockDiceCount(at, at.getPlayer(b.id), at.getPlayer(o->id));
                        if (dice < 2) return;
                        // bez GFI před GFI (30.10.), pak nejvíc kostek, pak nejkratší doběh
                        const int gfi = b.position.distanceTo(o->position) > 1 ? blitzGfiCount(b, steps) : 0;
                        if (std::make_tuple(gfi, -dice, steps) < std::make_tuple(pickGfi, -pickDice, pickSteps)) {
                            pickId = b.id; pickDice = dice; pickSteps = steps; pickGfi = gfi; pickLanding = landing;
                        }
                    });
                    if (pickId < 0) continue;
                    GameState trial = state.clone();
                    Player& tb = trial.getPlayer(pickId);
                    tb.position = pickLanding;
                    tb.hasMoved = true;                                   // do klece už nepůjde
                    knockDownPushed(trial, pickId, pickLanding, o->id);   // sražený (odtlačený) soupeř zónu nemá
                    const int sc = planScore(planner_.build(trial, {}, scoringRangeCage_));
                    // při stejně dobrém plánu blitz bez GFI (review 30.10. nález 3)
                    if (sc > bestScore || (bestBlitzer > 0 && sc == bestScore && pickGfi < bestGfi)) {
                        bestScore = sc; bestBlitzer = pickId; bestTarget = o->id; bestGfi = pickGfi;
                    }
                }
                if (bestBlitzer > 0) {
                    if (dbg) std::fprintf(stderr, "[cage ctl] blitz na proboření: hráč %d na %d, plán %d -> %d\n",
                                          bestBlitzer, bestTarget, base, bestScore);
                    queue_.push_back(Macro{MacroType::BLITZ, bestBlitzer, bestTarget, {-1, -1}});
                }
            }
        }
        stage_ = Stage::AFTER_BLOCKS;
        return;
    }

    // Fáze 3: nosič co nejdál sám; markeři až podle místa, kam doopravdy došel.
    phase_ = CagePhase::RELEASE;
    releasedCarrier_ = carrier.id;
    releasedHalf_ = state.half;
    releasedScore_ = state.homeTeam.score + state.awayTeam.score;
    const Position dest = farthestSafeForward(state, carrier, carrier.movementRemaining);
    if (dbg) std::fprintf(stderr, "[cage ctl] výběh: nosič (%d,%d) -> (%d,%d)\n", carrier.position.x,
                          carrier.position.y, dest.x, dest.y);
    if (dest != carrier.position) {
        Macro run{MacroType::REPOSITION, carrier.id, -1, dest};
        run.cageManaged = true;
        run.gfiAllowance = carrierGfiFor(state, carrier, dest);
        queue_.push_back(run);
    }
    stage_ = Stage::AFTER_RUN;
}

// P154 (b): smí hledání zahrát tohle makro? Ne, když by rozebralo klec: (1) odvedlo roh klece,
// (2) pohnulo nosičem, kterého řadič v tomto tahu drží
// v kleci (postup nevyšel a čekáním o TD nepřijde) — kromě maker, která skórují nebo míč
// předávají, a kromě nosiče, který sám stojí v zóně soupeře (ústup z kontaktu má přednost:
// „blok na nosiče se nesmí stávat vůbec").
// P217 (1) (uživatel 19.10. k bezpečné kleci, ze které nosič dojde do zóny bez hodu: „pokud to jde —
// přibližujeme se k TD zóně“; k bezpečné kleci obecně: „postupujeme dopředu“ = bankování, doktrína
// 04.08./10.08. „druhé kolo bankuj a prorážej cestu kupředu“). Dosud zdržování (P175) klec jen dostavělo
// na místě a nosič stál. Teď klec postoupí stejným plánem jako v bankování (nejdelší krok bez hodu),
// pokud nosič zůstane před zónou (TD se v tomto tahu nehraje) a po kroku je dál v bezpečí. Jinak
// dostavba na místě jako dřív.
CageAdvancePlan CageController::stallPlan(const GameState& state, const Player& carrier) {
    if (extraFeatureOn(kP217StallBanks)) {
        CageAdvancePlan adv = advancePlan(state, /*evenInScoringRange=*/true);
        if (adv.valid && adv.step > 0 && adv.carrierGfi == 0 &&
            adv.step < distToEndzone(carrier.position, carrier.teamSide) && adv.blitzThreat <= kSafeBlitzThreat) {
            if (std::getenv("BB_CAGE_DEBUG")) {
                std::fprintf(stderr, "[cage ctl] zdržování bankuje: klec o %d pole k zóně (hrozba %.2f)\n", adv.step,
                             adv.blitzThreat);
            }
            return adv;
        }
    }
    return planner_.buildFillOnly(state, {});
}

bool CageController::forbidsCarrierMove(const GameState& state, const Macro& m) const {
    if (!ourBall(state)) return false;
    if (state.activeTeam != team_ || state.getTeamState(team_).turnNumber != turn_ || state.half != half_) return false;
    const Player& carrier = state.getPlayer(state.ball.carrierId);

    // P175: zdržování TD — v tomto tahu nosič neskóruje, nehýbe se a míč nepouští.
    if (stalling_) {
        const bool scoring = m.type == MacroType::SCORE || m.type == MacroType::BLITZ_AND_SCORE ||
                             macroPassesBall(m.type);
        const bool carrierActs = m.playerId == carrier.id &&
                                 (m.type == MacroType::ADVANCE || m.type == MacroType::REPOSITION);
        if (scoring || carrierActs || m.type == MacroType::ADVANCE) return true;
    }

    // P180: míč v bezpečí a tým má čas ⇒ TD se nehraje ani přes spoluhráče
    if (mateStall_ && macroPassesBall(m.type)) return true;
    // P230: zálohu vzadu hledání nepošle dopředu (k nosiči blíž než 2 sloupce) — přesunem (review 27.10. H1)
    //   ani blitzem či faulem na soupeře u klece (review 2: blitz stojí i týmový blitz, který záloha příští tah potřebuje)
    if (std::find(backups_.begin(), backups_.end(), m.playerId) != backups_.end()) {
        Position to{-1, -1};
        if (m.type == MacroType::REPOSITION) to = m.targetPos;
        else if ((m.type == MacroType::BLITZ || m.type == MacroType::FOUL) && m.targetId > 0)
            to = state.getPlayer(m.targetId).position;
        if (to.x >= 0 && (carrier.position.x - to.x) * ((carrier.teamSide == TeamSide::HOME) ? 1 : -1) < 2) return true;
    }
    // P232: hráče, který zůstal stát, protože by odchodem zvedl hrozbu na nosiče, hledání nepošle jinam
    if (std::find(threatHeld_.begin(), threatHeld_.end(), m.playerId) != threatHeld_.end() &&
        (m.type == MacroType::REPOSITION || m.type == MacroType::BLITZ || m.type == MacroType::FOUL) &&
        !(m.type == MacroType::REPOSITION && m.targetPos == state.getPlayer(m.playerId).position)) return true;
    // P180: hráče připraveného pro předávku hledání neodvádí
    if (m.type == MacroType::REPOSITION &&
        std::find(readyMates_.begin(), readyMates_.end(), m.playerId) != readyMates_.end() &&
        m.targetPos != state.getPlayer(m.playerId).position) return true;

    // Roh klece zůstává rohem: hráče, který po tahu řadiče stojí na úhlopříčce vedle nosiče,
    // hledání nepřesouvá jinam. Změřeno 07.10.: tam, kde nosič po kleci stál, klesly rohy
    // z 3,30 na 2,96 — 18× roh odešel přesunem. (Blok z místa roh smí; blitz hledání hráče
    // nejmenuje, ten se tu ohlídat nedá.)
    if (phase_ == CagePhase::CAGE && m.type == MacroType::REPOSITION && m.playerId > 0 &&
        m.playerId != carrier.id) {
        const Player& p = state.getPlayer(m.playerId);
        const bool isCorner = p.teamSide == carrier.teamSide && p.state == PlayerState::STANDING &&
                              std::abs(p.position.x - carrier.position.x) == 1 &&
                              std::abs(p.position.y - carrier.position.y) == 1;
        if (isCorner && m.targetPos != p.position && !freeBackCorner(state, carrier, p)) return true;
    }

    // Roh s Frenzy po ráně následovat MUSÍ (ř. 8134-8145) ⇒ blokem z rohu odejde. Ukázka 07.10.
    // (hra 7, kolo 2): oba Troll Slayeři stáli na rozích, oba zablokovali, klec spadla ze čtyř
    // rohů na dva a nosič pak vyběhl sám. Roh s Frenzy proto neblokuje.
    if (phase_ == CagePhase::CAGE && m.type == MacroType::BLOCK && m.playerId > 0 && m.playerId != carrier.id) {
        const Player& p = state.getPlayer(m.playerId);
        if (p.teamSide == carrier.teamSide && p.hasSkill(SkillName::Frenzy) &&
            std::abs(p.position.x - carrier.position.x) == 1 &&
            std::abs(p.position.y - carrier.position.y) == 1 && !freeBackCorner(state, carrier, p)) {
            return true;
        }
    }

    // ⭐ P169 (07.10.2026): ROH, KTERÝ STOJÍ, V TOMTO TAHU KLEC NEOPOUŠTÍ ANI PÁDEM. Změřeno
    //   (trpaslíci, 80 poločasů): ve 20 tazích stála na začátku klec se čtyřmi rohy, nosič
    //   se nehnul a po tahu měla rohů méně — 15× s turnoverem: rohový hráč blokoval a spadl,
    //   nebo fauloval. Roh proto smí jen BEZPEČNÝ blok (2+ kostky, které vybíráme my, a má
    //   Block; bez Frenzy — to hlídá podmínka výš) a nefauluje. Blitz rohu hlídá expandBlitz.
    if (cageFeatureOn(kFeatCornersPassive) && phase_ == CagePhase::CAGE && m.playerId > 0 &&
        m.playerId != carrier.id && (m.type == MacroType::BLOCK || m.type == MacroType::FOUL)) {
        const Player& p = state.getPlayer(m.playerId);
        const bool isCorner = p.teamSide == carrier.teamSide && p.state == PlayerState::STANDING &&
                              std::abs(p.position.x - carrier.position.x) == 1 &&
                              std::abs(p.position.y - carrier.position.y) == 1 && !freeBackCorner(state, carrier, p);
        if (isCorner) {
            if (m.type == MacroType::FOUL) return true;
            const bool safe = m.targetId > 0 && p.hasSkill(SkillName::Block) &&
                              blockDiceCount(state, p, state.getPlayer(m.targetId)) >= 2;
            if (!safe) return true;
        }
    }

    // P190 (rozbor skavenů 09.10.2026): nosič, který je v bezpečí, míč nepouští přihrávkou —
    // v měření přihrál z klece hráči stojícímu v zóně soupeře. (Přihrávka má vlastní sekci později.)
    if (cageFeatureOn(kFeatKeepBuiltCage) && phase_ == CagePhase::CAGE && m.type == MacroType::PASS_ACTION &&
        blitzThreat(state, carrier, kSafeBlitzThreat) <= kSafeBlitzThreat) return true;

    const bool movesCarrier = m.type == MacroType::ADVANCE ||
                              (m.type == MacroType::REPOSITION && m.playerId == carrier.id);
    if (!movesCarrier) return false;
    // Rozhoduje se ze STAVU DESKY ve chvíli volby, ne z toho, jak dopadl plán: ať už řadič plán
    // nedokončil, nebo ho vůbec nedělal — stojí-li nosič v kleci (aspoň tři rohy), hledání ho
    // z ní samotného nevyvede. (07.10.: příznak nastavený jen po nevydařeném postupu pustil
    // nosiče ven ve 34 ze 188 tahů — plán „vyšel“, ale nedohrál se, nebo se neplánoval.)
    const char* why = nullptr;
    if (phase_ == CagePhase::RELEASE || released(state, carrier)) why = "nosič je vypuštěn (fáze 3)";
    int corners = 0;
    for (int cx : {-1, 1}) for (int cy : {-1, 1}) {
        const Player* q = state.getPlayerAtPosition({static_cast<int8_t>(carrier.position.x + cx),
                                                     static_cast<int8_t>(carrier.position.y + cy)});
        if (q && q->teamSide == carrier.teamSide && q->state == PlayerState::STANDING) ++corners;
    }
    // P169 krok 3 (07.10.2026): „klec nemá ani tři rohy“ už nosiče hledání neuvolňuje — pole
    // pro nosiče bez klece vybírá řadič (planAdvance). Výjimky níž zůstávají.
    if (!why && corners < 3 && !cageFeatureOn(kFeatCarrierByCtl)) why = "klec nemá ani tři rohy";
    // P173: NOSIČ SMÍ JÍT TAM, KDE JE BEZPEČNĚJI NEŽ TADY — pro každou rasu stejně. Makro se
    // zkusí nanečisto (osm sad kostek): pád nebo ztráta míče = riziko 1, TD = 0, jinak hrozba
    // rány (carrierThreatAt) na poli, kde skončil, s rohy, které tam ještě dojdou. Tady = totéž
    // na poli, kde stojí. Rychlý tým tak uteče z dosahu (riziko 0), pomalý zůstane
    // v kleci — a nosič s jedním rohem nejde „kamkoli dopředu“, kde je to stejně zlé.
    if (!why && cageFeatureOn(kFeatCarrierByCtl)) {
        const double here = carrierThreatAt(state, carrier, carrier.position);
        double there = 0.0;
        bool endsOnEdge = false;
        const int samples = 8;
        for (int k = 0; k < samples; ++k) {
            GameState trial = state.clone();
            DiceRoller dice(static_cast<uint32_t>(7919 * (k + 1) + 31 * carrier.position.x + carrier.position.y +
                                                  101 * state.getTeamState(team_).turnNumber));
            const int scoreBefore = trial.homeTeam.score + trial.awayTeam.score;
            const MacroExpansionResult r = greedyExpandMacro(trial, m, dice);
            const bool scored = trial.homeTeam.score + trial.awayTeam.score > scoreBefore;
            const bool stillOurs = trial.ball.isHeld && trial.ball.carrierId > 0 &&
                                   trial.getPlayer(trial.ball.carrierId).teamSide == carrier.teamSide;
            if (scored) continue;
            if (r.turnover || !stillOurs) {
                // P176: pád není vždy ztráta míče — záleží, kdo je u něj (změřeno, looseBallLossRisk)
                const bool loose = !trial.ball.isHeld && trial.ball.position.isOnPitch();
                there += (loose && cageFeatureOn(kFeatFallValue))
                             ? carrierFallCost(trial, carrier, trial.ball.position) : 1.0;
                continue;
            }
            const Player& c2 = trial.getPlayer(trial.ball.carrierId);
            there += carrierThreatAt(trial, c2, c2.position);
            // krajní řádky: rohy klece tam nemají kam stát (a hrozí vyhození do davu)
            if (cageFeatureOn(kFeatKeepBuiltCage) && cageFeatureOn(kFeatSideline) &&
                withinSidelineRows(c2.position.y, kCarrierSidelineRows) &&
                std::abs(c2.position.y - 7) >= std::abs(carrier.position.y - 7)) endsOnEdge = true;
        }
        there /= samples;
        // ⭐ P190 (rozbor skavenů 09.10.2026): hledání odvádělo nosiče z DOSTAVĚNÉ klece pro zisk
        //   dvou setin („tady 0,05, po pohybu 0,03“) — klec měla 4 rohy, po pohybu 2. Stojí-li
        //   kolem nosiče aspoň tři rohy, musí být zisk znatelný (0,15 = rozdíl třídy rány);
        //   jinak platí dosavadní mez proti kmitání.
        const double margin = (cageFeatureOn(kFeatKeepBuiltCage) && corners >= 3) ? kSafeBlitzThreat : 0.02;
        if (!endsOnEdge && there + margin < here) {
            why = "tam je bezpečněji než tady";
            if (std::getenv("BB_CAGE_DEBUG")) {
                std::fprintf(stderr, "[cage ctl] riziko ztráty míče: tady %.2f, po pohybu %.2f\n", here, there);
            }
        }
    }
    // P169 krok 6: jen když sólo TD ještě stihne; nestihne-li ho ani tak, nosič z klece nejde.
    if (!why && waitingCostsTheTouchdown(state, carrier) &&
        (!cageFeatureOn(kFeatTimeRun) || decideRelease(state, carrier, planner_).soloMakesIt)) why = "čekáním by nestihl TD";
    if (!why && countTacklezones(state, carrier.position, carrier.teamSide) > 0) why = "nosič stojí v zóně soupeře";
    if (why && std::getenv("BB_CAGE_DEBUG")) {
        std::fprintf(stderr, "[cage ctl] hledání smí pohnout nosičem: %s\n", why);
    }
    return why == nullptr;
}

// P154/K2+K3 (06.10.2026): NEŽ HLEDÁNÍ UKONČÍ TAH, DOTÁHNOUT KLEC. Volá MacroMCTSPolicy,
// když hledání zvolí END_TURN a míč držíme. Dosud po odmítnutém plánu klece (nebo v tahu
// označeném SCORE_BALL, kde řadič ustoupil a hledání neskórovalo) nebyl žádný náhradní
// postup: nosič popošel sám a 8–9 hráčů zůstalo stát (partie 02.10., tahy 5, 7, 9, 28).
// Nosič ještě nehrál ⇒ postup klece (i v dosahu TD, když se neskórovalo), jinak / když
// postup nevyjde ⇒ aspoň dostavět rohy kolem nosiče tam, kde stojí. Vše bez hodu, jednou za tah.
static Position laggardSquare(const GameState& state, const Player& p, Position cp, const std::vector<Position>& taken);

// ⭐ P232 (uživatel 28.10.: riziko „popsat“ a „AI se jím řídí“): hrozba rány na nosiče, se kterou klec tah přijala,
//   nesmí vzrůst přesunem hráče mimo klec (zaostalec, záloha, připravený hráč, Wild Animal) — kdo stojí soupeři
//   v cestě k nosiči, zůstane (sonda 28.10.: plán 0,24, zaostalec odešel z cesty dopředu ⇒ po tahu 0,55). Přesuny
//   fronty od `from` se zkoušejí v jejich pořadí na desce, kde už stojí dříve přijaté; mez = hrozba teď + 0,01.
//   Záloha, jejíž cesta po vyřazení jiného přesunu chce hod, se taky vyřadí. Vyřazení hráči jdou do `held`
//   (hledání je pak nepošle jinam — forbidsCarrierMove).
void dropThreatRaisingMoves(const GameState& state, std::vector<Macro>& queue, size_t from,
                            const std::vector<int>& backups, std::vector<int>& held) {
    if (!extraFeatureOn(kP232KeepThreat) || !state.ball.isHeld || state.ball.carrierId <= 0) return;
    const int cid = state.ball.carrierId;
    GameState keep = state.clone();
    const double base = blitzThreat(keep, keep.getPlayer(cid));
    const bool dbg = std::getenv("BB_CAGE_DEBUG") != nullptr;
    std::vector<Macro> kept(queue.begin(), queue.begin() + static_cast<long>(std::min(from, queue.size())));
    for (size_t i = from; i < queue.size(); ++i) {
        const Macro& q = queue[i];
        if (q.type != MacroType::REPOSITION || q.playerId == cid) { kept.push_back(q); continue; }
        Player& p = keep.getPlayer(q.playerId);
        const bool isBackup = std::find(backups.begin(), backups.end(), q.playerId) != backups.end();
        if (isBackup && pathFailProb(keep, p, q.targetPos, p.movementRemaining, Position{-1, -1}) != 0.0) {
            held.push_back(q.playerId);
            continue;
        }
        const Position fromSq = p.position;
        p.position = q.targetPos;
        const double t = blitzThreat(keep, keep.getPlayer(cid), base + 0.02);
        if (t > base + 0.01) {
            p.position = fromSq;
            held.push_back(q.playerId);
            if (dbg)
                std::fprintf(stderr, "[cage ctl] P232 hráč %d zůstane: přesun na (%d,%d) by zvedl hrozbu na nosiče %.2f -> %.2f\n",
                             q.playerId, q.targetPos.x, q.targetPos.y, base, t);
            continue;
        }
        kept.push_back(q);
    }
    queue = std::move(kept);
}

// P211b: Wild Animal zaostalec dojde až před koncem tahu — tedy po blitzu, pokud se hrál. Zůstal-li
// týmový blitz nevyužitý, přesun ho ohlásí (+2 k hodu, ř. 8666-8669); táž primitivní nabídka jako
// u hledání (BLITZ bez cíle, rules_engine.cpp).
static void wildAnimalLaggards(const GameState& state, std::vector<Macro>& queue, const std::vector<int>& backups) {
    const Player& carrier = state.getPlayer(state.ball.carrierId);
    std::vector<Position> taken;
    for (const Macro& m : queue) taken.push_back(m.targetPos);
    std::vector<Action> actions;
    getAvailableActions(state, actions);
    bool blitzGiven = false;   // týmový blitz je jeden: ohlásí ho jen první Wild Animal ve frontě
    state.forEachOnPitch(carrier.teamSide, [&](const Player& p) {
        if (p.id == carrier.id || !freeToAct(p) || !p.hasSkill(SkillName::WildAnimal)) return;
        if (std::find(backups.begin(), backups.end(), p.id) != backups.end()) return;   // P230: záloha vzadu stojí
        const Position best = laggardSquare(state, p, carrier.position, taken);
        if (best == p.position) return;
        Macro m{MacroType::REPOSITION, p.id, -1, best};
        m.cageManaged = true;
        m.declareBlitz = !blitzGiven && std::any_of(actions.begin(), actions.end(), [&](const Action& a) {
            return a.type == ActionType::BLITZ && a.playerId == p.id && a.targetId < 0;
        });
        blitzGiven = blitzGiven || m.declareBlitz;
        queue.push_back(m);
        taken.push_back(best);
    });
}

bool CageController::beforeEndTurn(const GameState& state, Macro& out) {
    if (state.phase != GamePhase::PLAY || !ourBall(state)) return false;
    const int turn = state.getTeamState(state.activeTeam).turnNumber;
    if (endTurnTeam_ == state.activeTeam && endTurnTurn_ == turn && endTurnHalf_ == state.half) {
        return false;                       // v tomto tahu už jednou zkoušeno
    }
    endTurnTeam_ = state.activeTeam;
    endTurnTurn_ = turn;
    endTurnHalf_ = state.half;

    const Player& carrier = state.getPlayer(state.ball.carrierId);
    CageAdvancePlan plan;
    // Review 08.10.2026: ve zdržovacím tahu (P175) nosič stojí — i tady. Dosud se před koncem tahu
    // volal postup klece a nosič mohl popojít na pole s hrozbou do 0,15 (zdržuje se jen do 0,05).
    const bool stallingNow = stalling_ && team_ == state.activeTeam && turn_ == turn && half_ == state.half;
    if (freeToAct(carrier) && !released(state, carrier) && !stallingNow) {
        plan = advancePlan(state, /*evenInScoringRange=*/true);
    } else if (stallingNow && freeToAct(carrier)) {
        plan = stallPlan(state, carrier);
    } else {
        plan = planner_.buildFillOnly(state, {});
    }
    if (std::getenv("BB_CAGE_DEBUG")) {
        std::fprintf(stderr, "[cage ctl] před koncem tahu: verdikt %d, platný %d, krok %d, maker %zu\n",
                     static_cast<int>(plan.verdict), plan.valid, plan.step, plan.macros.size());
    }
    std::vector<Macro> q;
    if (plan.valid) q = std::move(plan.macros);
    const bool adoptPlan = !q.empty();
    const bool sameTurn = team_ == state.activeTeam && turn_ == turn && half_ == state.half;
    const size_t waFrom = q.size();
    wildAnimalLaggards(state, q, sameTurn ? backups_ : std::vector<int>{});
    // P232: ani Wild Animal zaostalec nezvedne hrozbu na nosiče (na desce po plánu klece: jen jeho přesuny)
    if (q.size() > waFrom) {
        GameState after = state.clone();
        for (size_t k = 0; k < waFrom; ++k) {
            if (q[k].type != MacroType::REPOSITION) continue;
            after.getPlayer(q[k].playerId).position = q[k].targetPos;
            if (q[k].playerId == carrier.id) after.ball = BallState::carried(q[k].targetPos, carrier.id);
        }
        std::vector<Macro> wa(q.begin() + static_cast<long>(waFrom), q.end());
        std::vector<int> held;
        dropThreatRaisingMoves(after, wa, 0, {}, held);
        q.resize(waFrom);
        q.insert(q.end(), wa.begin(), wa.end());
        if (sameTurn) threatHeld_.insert(threatHeld_.end(), held.begin(), held.end());
    }
    if (q.empty()) return false;
    // next() pozná nový tah podle těchto tří polí a frontu by zahodil — nesmí záležet na tom,
    // jestli se v tomto tahu už volal
    team_ = state.activeTeam;
    turn_ = turn;
    half_ = state.half;
    queue_ = std::move(q);
    idx_ = 0;
    strictQueue_ = false;
    stage_ = Stage::DONE;
    phase_ = CagePhase::CAGE;
    if (adoptPlan) ++adopted_;
    out = queue_[idx_++];
    return true;
}

void CageController::planAfterPickup(const GameState& state) {
    stage_ = Stage::AFTER_ADVANCE;   // P154 (c): i po zvednutí jdou volní zaostalci dopředu
    if (!ourBall(state)) return;
    CageAdvancePlan plan = planner_.buildFillOnly(state, {});
    if (plan.valid) queue_ = std::move(plan.macros);
}

// Plán, kterým klec opravdu jde (postup, dostavba, zdržování) a z něj hrozba po našem tahu (útěk, skórovat hned / klec):
//   jen tady platí N22 (4 rohy na místě před krokem s méně rohy). Hodnocení ran („posune se po ráně klec?“) volá
//   planner_.build bez N22 — potíže (uvolnění, proražení cesty) se řeší napřed (uživatel 30.11.2026).
CageAdvancePlan CageController::advancePlan(const GameState& state, bool evenInScoringRange, bool riskyForward) {
    struct Reset { CageAdvancePlanner& p; ~Reset() { p.setFourCornersFirst(false); } } reset{planner_};
    planner_.setFourCornersFirst(true);
    return planner_.build(state, {}, evenInScoringRange, riskyForward);
}

void CageController::planAdvance(const GameState& state) {
    stage_ = Stage::AFTER_ADVANCE;   // pak zaostalci (P154 c)
    if (!ourBall(state)) return;
    const Player& carrier = state.getPlayer(state.ball.carrierId);
    if (!freeToAct(carrier)) return;
    CageAdvancePlan plan = advancePlan(state, scoringRangeCage_);
    if (std::getenv("BB_CAGE_DEBUG")) {
        std::fprintf(stderr, "[cage ctl] plán postupu: verdikt %d, platný %d, krok %d, rohy stojí %d, po tahu %d, maker %zu\n",
                     static_cast<int>(plan.verdict), plan.valid, plan.step, plan.builtCorners,
                     plan.filledCorners, plan.macros.size());
    }
    // ⭐ P169 krok 6 (07.10.2026): VÝBĚH NA KONCI POLOČASU VOLÍ ŘADIČ, NE HLEDÁNÍ. Když by
    //   nosič ani po kroku klece nestihl TD („čekáním by nestihl“), hledání ho dosud smělo vést
    //   samo — kamkoli dopředu, i k soupeři a přes GFI: 14 takových tahů skončilo s 0–1 rohem a
    //   9× o míč hned přišel (trpaslíci, 80 poločasů). Teď stejný výběh jako ve fázi 3: co
    //   nejdál BEZ HODU, ne vedle soupeře, na pole, kam dosáhne nejméně soupeřů; spoluhráči pak
    //   jdou markovat ty, kdo na něj dosáhnou.
    // Jen když sólo od TOHOTO tahu TD ještě stihne — jinak výběh nic nezíská a klec míč chrání.
    if (cageFeatureOn(kFeatTimeRun) && waitingCostsTheTouchdown(state, carrier) &&
        decideRelease(state, carrier, planner_).soloMakesIt) {
        const int ma = std::max(1, static_cast<int>(carrier.stats.movement));
        const int turnsAfterThis = std::clamp(8 - state.getTeamState(carrier.teamSide).turnNumber, 0, 8);
        const int rest = distToEndzone(carrier.position, carrier.teamSide) - (plan.valid ? plan.step : 0) - (ma + 2);
        const int soloNeedAfterStep = (rest > 0 ? (rest + ma - 1) / ma : 0) + 1;
        if (soloNeedAfterStep > turnsAfterThis) {
            phase_ = CagePhase::RELEASE;
            releasedCarrier_ = carrier.id;
            releasedHalf_ = state.half;
            releasedScore_ = state.homeTeam.score + state.awayTeam.score;
            const Position dest = farthestSafeForward(state, carrier, carrier.movementRemaining);
            if (std::getenv("BB_CAGE_DEBUG")) {
                std::fprintf(stderr, "[cage ctl] výběh kvůli času: nosič (%d,%d) -> (%d,%d)\n",
                             carrier.position.x, carrier.position.y, dest.x, dest.y);
            }
            if (dest != carrier.position) {
                Macro run{MacroType::REPOSITION, carrier.id, -1, dest};
                run.cageManaged = true;
                run.gfiAllowance = carrierGfiFor(state, carrier, dest);
                queue_ = {run};
            }
            stage_ = Stage::AFTER_RUN;
            return;
        }
    }
    // ⭐ P154 (b) (uživatel 07.10.2026: „nosič dál jen s klecí“; obklíčená klec: „zůstat stát
    //   a uvolňovat ranami“; „pokud je ta situace na konci poločasu — nosič musí vyběhnout,
    //   aby stihl TD“). Postup klece nevyšel ⇒ nosič tento tah z klece nevybíhá — LEDAŽE by
    //   čekáním přišel o TD: sólo od příštího tahu potřebuje ceil((dist − (MA+2)) / MA) + 1
    //   tahů; nevejde-li se to do zbývajících, běží už teď.
    //
    // ⭐ P169 krok 3 (07.10.2026): NOSIČ SE HÝBE JEN TAM, KDE KOLEM NĚJ VZNIKNE KLEC. Když plán
    //   nevyšel nebo má méně než tři rohy, hledání dosud smělo nosičem pohnout samo („klec nemá
    //   ani tři rohy“) — a pohnulo jím kamkoli dopředu: klec pak byla čistá v 1 tahu z 21 a
    //   všech 11 ztrát míče ve vlastním tahu trpaslíků (160 poločasů) bylo právě tímhle
    //   pohybem. Teď pole vybírá řadič: bez hodu, ne vedle soupeře, ne dozadu, a to, kolem
    //   kterého se ještě v tomto tahu postaví nejvíc rohů (při shodě nejdál). Jde tam jen,
    //   když tím rohů přibude; rohy se pak dostaví jako po zvednutí míče.
    // Sjednoceno 08.10.2026 (review P181 nález 4): rozhoduje HROZBA RÁNY, ne počet rohů. Plán,
    // po kterém je nosič v bezpečí (i se dvěma rohy), platí; dřív ho „méně než tři rohy“ přebilo
    // a nosič šel sám jinam podle tabulky rohů.
    // P229: zeď přímo před klecí rozhoduje dřív než plán postupu — ten by pomalejší klec poslal
    // kolem zdi bokem, a to doktrína nechce (zeď ji dožene). Prolomení nejde ⇒ dál jako dřív.
    wallClearing_ = false;
    if (extraFeatureOn(kP229WallBreak) && planWallBreak(state, carrier)) {
        // nosič tento tah stojí; pak zaostalci (P233: napřed další rány do zdi, dokud jdou)
        stage_ = wallClearing_ ? Stage::WALL_CLEAR : Stage::AFTER_ADVANCE;
        return;
    }
    const bool planMoves = plan.valid && plan.step >= 1;
    // P232: krok vpřed s rizikem, který plánovač vědomě přijal (do hranice / není horší než stát), řadič nepřebije
    //   útěkem nosiče stranou ani úhybem — pořadí vpřed > stranou > stát > vzad (review P232 nález 1)
    const bool planSafe = planMoves && (plan.blitzThreat <= kSafeBlitzThreat || plan.riskAccepted);
    // N1: krok vpřed nevyšel bezpečně ⇒ napřed srazit soupeře, který ho ohrožuje, a plán postupu znovu (1× za tah)
    // N1c (uživatel 26.11.: „N1 - ano“): i krok přijatý s rizikem (P232) — rána jen tehdy, když po ní krok vyjde do 0,15
    const bool overRisk = planSafe && plan.riskAccepted && plan.blitzThreat > kSafeBlitzThreat && extraFeatureOn(kN1OverRisk);
    if ((!planSafe || overRisk) && !pathCleared_ && extraFeatureOn(kN1ClearPath) &&
        countTacklezones(state, carrier.position, carrier.teamSide, carrier.id) == 0 &&
        planPathClear(state, carrier, overRisk)) {
        pathCleared_ = true;
        stage_ = Stage::AFTER_BLOCKS;
        return;
    }
    // ⭐⭐ P190 (rozbor skavenů 09.10.2026: 61 % chybějících rohů = nosič začal tah V KONTAKTU se
    //   soupeřem, pole rohů drží soupeř nebo leží v jeho zónách, a řadič nosiči nedovolil nic —
    //   bez hodu z kontaktu odejít nejde; uživatel 08.10.: „u agilních týmů bude převažovat dodge
    //   a útěk daleko — bude u každého z týmů vyhodnoceno něco jiného jako bezpečnější“; „když
    //   nosič nemůže skórovat ani být v bezpečí — nesmí nastat“). Nosič stojí v zóně soupeře a
    //   plán klece ho neochrání ⇒ smí z kontaktu ÚHYBEM tam, kde je po tahu bezpečněji — kamkoli,
    //   i dozadu ke spoluhráčům. Cena = šance, že úhyb nevyjde × cena pádu + jinak hrozba rány
    //   na cílovém poli (s rohy, které tam dojdou). Jde jen, když je to znatelně lepší než stát.
    //   Z čísel hráče, ne z rasy: obratný s Dodge uhne skoro zadarmo, neohrabaný zůstane a bije se.
    if (cageFeatureOn(kFeatEscapeContact) && !planSafe &&
        countTacklezones(state, carrier.position, carrier.teamSide, carrier.id) > 0) {
        const TeamSide side = carrier.teamSide;
        const double here = planMoves ? plan.blitzThreat : carrierThreatAt(state, carrier, carrier.position);
        const double fallCost = carrierFallCost(state, carrier, carrier.position);
        const int budget = static_cast<int>(carrier.movementRemaining);
        struct Esc { Position sq; double fail; int back; };
        std::vector<Esc> escs;
        for (int x = carrier.position.x - budget; x <= carrier.position.x + budget; ++x) {
            for (int y = std::max(0, carrier.position.y - budget); y <= std::min(14, carrier.position.y + budget); ++y) {
                const Position sq{static_cast<int8_t>(x), static_cast<int8_t>(y)};
                if (!sq.isOnPitch() || sq == carrier.position || state.getPlayerAtPosition(sq)) continue;
                if (cageFeatureOn(kFeatSideline) && withinSidelineRows(sq.y, kCarrierSidelineRows) &&
                    std::abs(sq.y - 7) >= std::abs(carrier.position.y - 7)) continue;
                if (countTacklezones(state, sq, side, carrier.id) > 0) continue;
                const double fail = pathFailProb(state, carrier, sq, budget, Position{-1, -1});
                // nedojde / úhyb sám je dražší než stát / hod horší než 2+ (nevyjde častěji než jednou
                // ze šesti): neúspěch je turnover na ZAČÁTKU tahu, zbytek týmu by nehrál vůbec
                if (fail < 0.0 || fail * fallCost >= here || fail > 1.0 / 6.0 + 1e-9) continue;
                escs.push_back({sq, fail, distToEndzone(sq, side) - distToEndzone(carrier.position, side)});
            }
        }
        // napřed nejlevnější úhyb, pak co nejmenší ústup
        std::sort(escs.begin(), escs.end(), [](const Esc& a, const Esc& b) {
            if (std::abs(a.fail - b.fail) > 1e-9) return a.fail < b.fail;
            return a.back < b.back;
        });
        double bestCost = here;
        Position bestSq{-1, -1};
        std::tuple<int, int, int> bestTie{0, 0, 0};
        int costly = 0;                         // drahý výpočet hrozby jen pro pole v dosahu soupeře, nejvýš 30×
        for (const Esc& e : escs) {
            if (e.fail * fallCost >= bestCost) continue;
            const bool reachable = anyOpponentReaches(state, side, e.sq);
            if (reachable && ++costly > 30) continue;
            const double cost = e.fail * fallCost +
                                (reachable ? (1.0 - e.fail) * carrierThreatAt(state, carrier, e.sq) : 0.0);
            // při stejné ceně: kam dojde víc rohů, pak menší ústup, pak blíž středu
            const std::tuple<int, int, int> tie{-cornersWithinReach(state, carrier, e.sq), e.back, std::abs(e.sq.y - 7)};
            if (cost < bestCost - 1e-9 || (bestSq.isOnPitch() && std::abs(cost - bestCost) <= 1e-9 && tie < bestTie)) {
                bestCost = cost;
                bestSq = e.sq;
                bestTie = tie;
            }
        }
        if (bestSq.isOnPitch() && bestCost + 0.05 < here) {
            if (std::getenv("BB_CAGE_DEBUG")) {
                std::fprintf(stderr, "[cage ctl] nosič z kontaktu úhybem: (%d,%d) -> (%d,%d), riziko %.2f -> %.2f\n",
                             carrier.position.x, carrier.position.y, bestSq.x, bestSq.y, here, bestCost);
            }
            Macro run{MacroType::REPOSITION, carrier.id, -1, bestSq};
            run.cageManaged = true;
            queue_ = {run};
            stage_ = Stage::AFTER_PICKUP;      // pak dostavět rohy kolem nového místa, pak zaostalci
            return;
        }
    }
    if (!planSafe && cageFeatureOn(kFeatCarrierByCtl)) {
        const Position dest = farthestSafeForward(state, carrier, carrier.movementRemaining, /*forCage=*/true);
        // jde tam jen, když je tam bezpečněji (útěk z dosahu soupeře i klec se počítají stejně)
        const double here = planMoves ? plan.blitzThreat : carrierThreatAt(state, carrier, carrier.position);
        const double there = carrierThreatAt(state, carrier, dest);
        // P190: nosič, který je tam, kde stojí, v bezpečí (hrozba ≤ 0,15), sám neodbíhá — ani když
        // by o pár polí dál byl z dosahu úplně („do té doby má být v kleci“). Odběhl by spoluhráčům
        // a příští tah by klec nebylo z čeho postavit. Týž princip jako u hledání (forbidsCarrierMove).
        const bool safeHere = cageFeatureOn(kFeatKeepBuiltCage) && here <= kSafeBlitzThreat;
        if (dest != carrier.position && !safeHere && there + 0.02 < here) {
            if (std::getenv("BB_CAGE_DEBUG")) {
                std::fprintf(stderr, "[cage ctl] nosič ke kleci: (%d,%d) -> (%d,%d), riziko %.2f -> %.2f\n",
                             carrier.position.x, carrier.position.y, dest.x, dest.y, here, there);
            }
            Macro run{MacroType::REPOSITION, carrier.id, -1, dest};
            run.cageManaged = true;
            run.gfiAllowance = carrierGfiFor(state, carrier, dest);
            queue_ = {run};
            stage_ = Stage::AFTER_PICKUP;      // pak dostavět rohy kolem nového místa, pak zaostalci
            return;
        }
    }
    if (plan.valid) queue_ = std::move(plan.macros);
}

// ⭐ P229 (uživatel 26.10.2026: „když jsme silnější — dáme asistenty na 13,5 a 13,9 a přední rohy
//   block dopředu a pak blitz dopředu z 13,7 a skrz bariéru — když jsme rychlejší, ostatní kromě
//   předních rohů obíhají a pak se přesunou i bývalé přední rohy s dodge“; upřesnění: „silnější musíš
//   spočítat podle síly předních rohů a asistencí s případným guard — rychlejší spočítáš z MA — pozor
//   na průměr — počítej jen část týmu — trpaslíci proti orkům … jsou pomalejší — tak nemohou obíhat —
//   i když nespočítáš, že jsou silnější“).
//   Zeď = stojící soupeři ve sloupci dva kroky před nosičem (řádky nosiče ±2); musí stát aspoň před
//   oběma předními rohy, nebo před jedním a před nosičem.
//   RYCHLEJŠÍ = nejpomalejší z těch, kdo by obíhali (nosič a zadní rohy — přední rohy zůstávají a
//   přejdou až potom), má MA větší než nejrychlejší hráč zdi. Ne průměr týmu: u ještěrů by rychlí
//   skinkové zakryli pomalé sauruse, u zdi zase jeden pomalý zakryl rychlého.
//   SILNĚJŠÍ = každý přední roh má na soupeře před sebou aspoň 2 kostky, které volíme my — počítáno
//   s asistenty už na křídlech (asistence a Guard jako ve hře, `blockDiceCount`).
//   Prolamuje se, když jsme silnější, nebo nejsme rychlejší; jinak (rychlejší, ne silnější) rozhoduje
//   dosavadní řadič — útěk nosiče s půlkou klece (P228).
//   Pořadí jako v doktríně: (1) asistenti na křídla (vedle předních rohů, ven od nosiče) — napřed hráči
//   mimo klec, pak zadní rohy; jen bez hodu. Křídlo stojí v zóně krajního hráče zdi, takže sám
//   neasistuje, ale tím, že ho drží, ruší jeho asistenci soupeři. (2) bloky předních rohů dopředu —
//   ne tam, kde by volil obránce, a ne roh s Frenzy (P169). (3) blitz na soupeře před nosičem; blitzuje hráč, který bez hodu
//   dojde na pole před nosičem (jiné pole bez hodu jen, když tam nedojde nikdo). Nosič tento tah stojí.
//   Chybí-li přední rohy, pomalejší klec se dostaví na místě (prolomí příští tah); plánovač by ji
//   jinak s P228 poslal kolem zdi bokem nebo dozadu. Když nejde blok ani blitz, prolomení se
//   nehraje a rozhoduje dosavadní řadič.
// Rána u klece (P229 prolomení i P233 zeď od kraje) smí odtlačit (i řetězem) jen směrem od klece (uživatel 28.10.2026:
//   „ať si nezměníme klec na více hráčů“; 29.10.: „řetězový blok jen směrem od klece“). Pravidlo: NIKDO kromě útočníka
//   nesmí nově vstoupit na pole vedle nosiče (ani nosičovo pole) — soupeř ani náš hráč. Stačí to i na „náš hráč vedle
//   nosiče se pohnul“: řetěz začíná u obránce mimo tu zónu (zeď stojí dva sloupce před nosičem), takže jeho pole vždy
//   obsadí někdo, kdo do zóny nově vstoupil. Pole volí útočník a pushDestScore bere pole nejdál od nosiče, to ale
//   klec nechrání vždy (rána zezadu, Stand Firm v řetězu) ⇒ odtlačení se přehraje nanečisto týmiž funkcemi
//   (previewPushBack). Side Step volí obránce sám (v živé partii člověk) ⇒ nejhorší volba: má-li obránce Side Step
//   a volné sousední pole vedle nosiče, rána se nehraje (review 4). Volat mimo CoachChoiceScope (plánování).
// Šance, že rána obránce srazí (kostky z blockDiceCount: kladné volí útočník, záporné obránce). Na kostce: Defender Down
//   vždy, Stumbles bez Dodge (nebo s Tackle útočníka), Both Down bez Block obránce. Jen odhad pro N21a.
static double knockDownChance(const GameState& b, int attId, Position attPos, int defId) {
    GameState s = b.clone();
    s.getPlayer(attId).position = attPos;
    const Player& a = s.getPlayer(attId);
    const Player& d = s.getPlayer(defId);
    const int dice = blockDiceCount(s, a, d);
    const bool stumbles = !d.hasSkill(SkillName::Dodge) || a.hasSkill(SkillName::Tackle);
    const double p = (1.0 + (stumbles ? 2.0 : 0.0) + (d.hasSkill(SkillName::Block) ? 0.0 : 1.0)) / 6.0;
    const int n = std::max(1, std::abs(dice));
    return dice > 0 ? 1.0 - std::pow(1.0 - p, n) : std::pow(p, n);
}

bool hitKeepsCage(const GameState& b, int carrierId, int attId, Position attPos, int defId, bool isBlitz,
                  bool preventsThreat) {
    const Position cp = b.getPlayer(carrierId).position;
    const bool grab = b.getPlayer(attId).hasSkill(SkillName::Grab);   // Grab ruší Side Step (pushSkills)
    // hráč se Side Step, který se pohne (obránce, nebo kdokoli v řetězu), si pole volí sám ⇒ nejhorší volba
    auto sideStepIntoZone = [&](const Player& p) {
        if (grab || p.state != PlayerState::STANDING || !p.hasSkill(SkillName::SideStep)) return false;
        for (const Position& q : p.position.getAdjacent())
            if (q.isOnPitch() && q.distanceTo(cp) <= 1 && !b.getPlayerAtPosition(q) && q != attPos) return true;
        return false;
    };
    if (sideStepIntoZone(b.getPlayer(defId))) return false;
    bool surf = false;
    const GameState sim = previewPushBack(b, attId, defId, attPos, isBlitz, surf);
    bool ok = true;
    sim.forEachOnPitch(b.getPlayer(defId).teamSide, [&](const Player& p) {   // Side Step v řetězu (review 5)
        if (p.id != defId && b.getPlayer(p.id).position != p.position && sideStepIntoZone(b.getPlayer(p.id))) ok = false;
    });
    auto check = [&](const Player& p) {
        if (p.id == attId) return;
        if (p.position.distanceTo(cp) <= 1 && b.getPlayer(p.id).position != p.position) ok = false;
    };
    sim.forEachOnPitch(TeamSide::HOME, check);
    sim.forEachOnPitch(TeamSide::AWAY, check);
    if (!ok || preventsThreat || !extraFeatureOn(kN21aHitKeepsCorners)) return ok;
    // ⭐ N21a (rozbor 30.11.2026: v neúplných klecích fáze 2 „volný hráč blokoval“ 21/27 rohů — uživatel: „když blokoval,
    //   tak nebyl volný?“ — naše odtlačení postavilo soupeře vedle hráče, který měl doběhnout na roh). Rohy kolem nosiče,
    //   které v tomto tahu dojdou bez hodu (cornersComing: ne v zóně, dojde bez úhybu), před ranou × po ní. Po ráně:
    //   obránce STOJÍ na poli odtlačení (horší případ pro rohy), útočník je utracený. Ubere-li rána roh, smí jen když brání
    //   ohrožení nosiče (uživatel 30.11.: „povolit ránu, co ubere roh — jen když brání ohrožení nosiče“): hrozba po ráně
    //   (obránce sražený na poli odtlačení, rohy, co ještě dojdou) menší než bez rány.
    // `preventsThreat` (N1): rána je tam proto, aby krok klece byl bezpečný (N1 to ověřuje plánem po ráně) — brání
    //   ohrožení z definice a rohy se počítají kolem cíle kroku, ne tady (review N21a nález 3).
    // Rohy, které už stojí (naši na všech čtyřech polích), rána neubere (cornersComing bere stojícího vždy) ⇒ levný
    //   odchod; stejně tak, když nikdo odtlačený (ani řetěz) neskončí vedle našeho hráče (review nález 8).
    const Player& car = b.getPlayer(carrierId);
    int standing = 0;
    for (int cx : {-1, 1}) for (int cy : {-1, 1}) {
        const Player* q = b.getPlayerAtPosition({static_cast<int8_t>(cp.x + cx), static_cast<int8_t>(cp.y + cy)});
        if (q && q->teamSide == car.teamSide && q->state == PlayerState::STANDING) ++standing;
    }
    if (standing == 4) return true;
    bool nearOurs = false;
    sim.forEachOnPitch(b.getPlayer(defId).teamSide, [&](const Player& o) {
        if (b.getPlayer(o.id).position == o.position) return;
        sim.forEachOnPitch(car.teamSide, [&](const Player& m) {
            if (m.id != attId && m.id != carrierId && m.position.distanceTo(o.position) == 1) nearOurs = true;
        });
    });
    if (!nearOurs) return true;
    // Útočník: u bloku stojí na attPos už teď, u blitzu se tam teprve dostane ⇒ PŘED ranou stojí na attPos s pohybem
    //   (vedle obránce, roh odtud nedoběhne) v obou chvílích — plánu i zahrání (review nález 1; jinak by plán ránu
    //   pustil a těsně před zahráním ji tatáž kontrola zakázala). Po ráně je utracený (nález 6).
    auto spendAttacker = [&](GameState& g) {
        Player& a = g.getPlayer(attId);
        a.movementRemaining = 0;
        a.hasMoved = true;
        a.hasActed = true;
    };
    GameState pre = b.clone();
    pre.getPlayer(attId).position = attPos;
    GameState spent = sim;
    spendAttacker(spent);
    if (cornersWithinReach(spent, spent.getPlayer(carrierId), cp) >= cornersWithinReach(pre, pre.getPlayer(carrierId), cp))
        return true;
    // Brání ohrožení? Rána obránce srazí jen někdy: hrozba po ní = šance sražení × hrozba se sraženým + zbytek × hrozba
    //   s obráncem stojícím na poli odtlačení (review nález 4); proti hrozbě bez rány s mezí 0,02 proti kmitání (jako P173).
    GameState down = b.clone();
    knockDownPushed(down, attId, attPos, defId, isBlitz);
    spendAttacker(down);
    const double pKd = knockDownChance(b, attId, attPos, defId);
    const double after = pKd * carrierThreatAt(down, down.getPlayer(carrierId), cp) +
                         (1.0 - pKd) * carrierThreatAt(spent, spent.getPlayer(carrierId), cp);
    return after + 0.02 < carrierThreatAt(pre, pre.getPlayer(carrierId), cp);
}

bool CageController::planWallBreak(const GameState& state, const Player& carrier) {
    const TeamSide side = carrier.teamSide;
    const int dir = side == TeamSide::HOME ? 1 : -1;
    const Position cp = carrier.position;
    auto at = [&](int dx, int dy) { return Position{static_cast<int8_t>(cp.x + dx * dir), static_cast<int8_t>(cp.y + dy)}; };
    auto ours = [&](Position sq) -> const Player* {
        if (!sq.isOnPitch()) return nullptr;
        const Player* p = state.getPlayerAtPosition(sq);
        return p && p->teamSide == side && p->state == PlayerState::STANDING ? p : nullptr;
    };
    auto wallAt = [&](Position sq) -> const Player* {
        if (!sq.isOnPitch()) return nullptr;
        const Player* p = state.getPlayerAtPosition(sq);
        return p && p->teamSide != side && p->state == PlayerState::STANDING && !p->lostTacklezones ? p : nullptr;
    };

    // nosič vedle soupeře: napřed P190 (úhyb z kontaktu) / rány řadiče — zeď počká (review 27.10. nález 1)
    if (countTacklezones(state, cp, side, carrier.id) > 0) return false;
    // čekáním by nosič nestihl TD: rozhoduje výběh na konci poločasu, ne prolamování (review 27.10.)
    if (cageFeatureOn(kFeatTimeRun) && waitingCostsTheTouchdown(state, carrier)) return false;
    // Uživatel 27.10.2026: „A [prolomit] dělá pomalejší a B [obejít] dělá rychlejší — nic mezi — nejhorší je
    // nedělat nic“; „silnější prolamuje, i když je rychlejší“. Bezpečný krok kolem zdi se tu neporovnává.
    const Player* ahead[2] = {wallAt(at(2, -1)), wallAt(at(2, 1))};
    const Player* centre = wallAt(at(2, 0));
    if ((ahead[0] != nullptr) + (ahead[1] != nullptr) + (centre != nullptr) < 2) return false;

    // rychlejší: nosič + zadní rohy proti zdi (řádky nosiče ±2)
    int runnersMin = carrier.stats.movement;
    for (int dy : {-1, 1}) if (const Player* r = ours(at(-1, dy))) runnersMin = std::min<int>(runnersMin, r->stats.movement);
    int wallMax = 0;
    for (int dy = -2; dy <= 2; ++dy) if (const Player* w = wallAt(at(2, dy))) wallMax = std::max<int>(wallMax, w->stats.movement);
    const bool faster = runnersMin > wallMax;

    // přední rohy chybí: pomalejší klec zeď neobchází (plánovač by ji s P228 poslal bokem nebo
    // dozadu) — dostaví se na místě a prolamovat bude příští tah
    const Player* front[2] = {ours(at(1, -1)), ours(at(1, 1))};
    if (!front[0] || !front[1]) {
        if (faster) return false;
        CageAdvancePlan fill = planner_.buildFillOnly(state, {});
        // jen dostavba, která přední roh opravdu doplní (review 27.10. nález 9) — jinak rozhoduje plánovač
        const bool fillsFront = fill.valid && std::any_of(fill.macros.begin(), fill.macros.end(), [&](const Macro& m) {
            return m.targetPos == at(1, -1) || m.targetPos == at(1, 1);
        });
        if (!fillsFront) return false;
        if (std::getenv("BB_CAGE_DEBUG")) {
            std::fprintf(stderr, "[cage ctl] P229 zeď před klecí: běžci MA %d × zeď MA %d (ne rychlejší), přední rohy chybí ⇒ dostavba na místě (%zu)\n",
                         runnersMin, wallMax, fill.macros.size());
        }
        queue_ = std::move(fill.macros);
        return true;
    }

    // asistenti na křídla: napřed hráči mimo klec, pak zadní rohy; jen bez hodu
    std::vector<int> used{carrier.id, front[0]->id, front[1]->id};
    auto isUsed = [&](int id) { return std::find(used.begin(), used.end(), id) != used.end(); };
    auto inCage = [&](const Player& p) { return p.position.distanceTo(cp) == 1; };
    // N5: volný zadní roh smí i blitz u zdi; na křídla jde i tak až po hráčích mimo klec (pořadí uživatele 27.10.)
    auto holdsCage = [&](const Player& p) { return inCage(p) && !freeBackCorner(state, carrier, p); };
    std::vector<Macro> wings;
    GameState after = state;                      // deska s asistenty na křídlech (pro kostky bloků)
    for (int dy : {-2, 2}) {
        const Position sq = at(1, dy);
        if (!sq.isOnPitch() || state.getPlayerAtPosition(sq)) continue;
        const Player* best = nullptr;
        std::tuple<int, int> bestKey{INT_MAX, INT_MAX};
        state.forEachOnPitch(side, [&](const Player& p) {
            if (!cageMayMove(p) || isUsed(p.id)) return;
            const double fail = pathFailProb(state, p, sq, static_cast<int>(p.movementRemaining), Position{-1, -1});
            if (fail < 0.0 || fail > 1e-9) return;
            const std::tuple<int, int> key{inCage(p) ? 1 : 0, p.position.distanceTo(sq)};
            if (key < bestKey) { bestKey = key; best = &p; }
        });
        if (!best) continue;
        used.push_back(best->id);
        Macro m{MacroType::REPOSITION, best->id, -1, sq};
        m.cageManaged = true;
        wings.push_back(m);
        Player& moved = after.getPlayer(best->id);
        moved.position = sq;
        moved.hasMoved = true;          // křídlo je tah odehrané — roh už nedoběhne (review N21a nález 2)
        moved.movementRemaining = 0;
    }

    // silnější: oba přední rohy mají na soupeře před sebou 2+ kostky, které volíme my
    bool stronger = true;
    std::vector<Macro> blocks;
    for (int i = 0; i < 2; ++i) {
        if (!ahead[i]) { stronger = false; continue; }
        const int dice = blockDiceCount(after, after.getPlayer(front[i]->id), after.getPlayer(ahead[i]->id));
        // roh s Frenzy by musel za odsunutým do zdi a nechal díru u nosiče (P169) ⇒ neblokuje
        const bool canBlock = freeToAct(*front[i]) && !frenzyCorner(*front[i], carrier);
        // i blok rohu jen od klece (Side Step obránce na pole vedle nosiče, řetěz; 29.10.); zakázaný blok silou není
        //   (review 5: jinak by rychlejší neobíhal, i když rohy bít nesmějí)
        const bool keeps = canBlock && hitKeepsCage(after, carrier.id, front[i]->id, front[i]->position, ahead[i]->id, false);
        if (dice < 2 || !canBlock || !keeps) stronger = false;   // silnější = oba rohy opravdu bijí 2+ (nález 12)
        if (hitAllowed(state, *front[i], dice) && canBlock && keeps) blocks.push_back(Macro{MacroType::BLOCK, front[i]->id, ahead[i]->id, {-1, -1}});
    }
    if (faster && !stronger) return false;       // rychlejší obíhá (útěk podle P228)

    // blitz na soupeře před nosičem
    std::vector<Macro> blitz;
    if (centre && !state.getTeamState(side).blitzUsedThisTurn) {
        const Position frontSq = at(1, 0);
        const Player* best = nullptr;
        Position bestLanding{-1, -1};
        std::tuple<int, int, int, int, int> bestKey{INT_MAX, INT_MAX, INT_MAX, INT_MAX, INT_MAX};
        state.forEachOnPitch(side, [&](const Player& p) {
            if (!cageMayMove(p) || isUsed(p.id) || holdsCage(p)) return;
            Position landing{-1, -1};
            int steps = 0;
            if (!blitzLandingDiceFree(state, p, centre->position, landing, steps)) return;
            if (!wallBlitzGfiOk(state, p, steps)) return;
            if (state.getPlayerAtPosition(landing) && landing != p.position) return;
            // kostky z pole, odkud bude blokovat — asistence soupeře se počítají kolem něj (review 27.10. nález 5)
            // s asistenty už na křídlech (review 27.10. odp. nález 2)
            GameState sim = after.clone();
            sim.getPlayer(p.id).position = landing;
            const int dice = blockDiceCount(sim, sim.getPlayer(p.id), sim.getPlayer(centre->id));
            if (!hitAllowed(sim, p, dice)) return;
            if (!hitKeepsCage(sim, carrier.id, p.id, landing, centre->id, true)) return;   // ne zezadu do klece (29.10.)
            // bez GFI před GFI (review 30.10. nález 1: jinak riziko a přehoz, i když jde blitz bez hodu)
            // napřed hráč mimo klec, volný zadní roh (N5) až po nich (uživatel 27.10.: křídla napřed z hráčů mimo klec,
            //   pak zadní rohy; dřív bližší volný roh vyhrál a plán postupu o něj přišel — hra g0001 26.11.)
            const int cornerRank = (extraFeatureOn(kN5bOutsideFirst) && inCage(p)) ? 1 : 0;
            const std::tuple<int, int, int, int, int> key{cornerRank, landing == frontSq ? 0 : 1, blitzGfiCount(p, steps), -dice, steps};
            if (key < bestKey) { bestKey = key; best = &p; bestLanding = landing; }
        });
        if (best) {
            Macro bz{MacroType::BLITZ, best->id, centre->id, {-1, -1}};
            bz.viaPos = bestLanding;               // pro kontrolu kostek těsně před blitzem (stillValid)
            blitz.push_back(bz);
        }
    }
    if (blocks.empty() && blitz.empty()) {
        // nikdo nesmí bít (P229 kostky). P233 (uživatel 28.10.): pomalejší mlátí — zeď od kraje, s asistenty na 2 kostky
        //   naše, klec se toto kolo nepohne. Nejde-li ani to ⇒ přestavba po řadách (P230). Rychlejší a silnější sem
        //   nedojde (silnější = oba rohy bijí 2+ kostkami a kontrola klece ránu pustí ⇒ rána je).
        if (extraFeatureOn(kP233WallClear) && planWallClear(state)) {
            wallClearing_ = true;
            return true;
        }
        return extraFeatureOn(kP230WallShift) && planWallShift(state, carrier, {front[0]->id, front[1]->id});
    }

    if (std::getenv("BB_CAGE_DEBUG")) {
        std::fprintf(stderr, "[cage ctl] P229 zeď před klecí: běžci MA %d × zeď MA %d (%s), %s ⇒ prolomení: křídla %zu, bloky %zu, blitz %zu\n",
                     runnersMin, wallMax, faster ? "rychlejší" : "ne rychlejší", stronger ? "silnější" : "ne silnější",
                     wings.size(), blocks.size(), blitz.size());
    }
    for (const Macro& h : blocks) wallHits_.push_back({h.playerId, h.targetId});   // jen u přijatého plánu (review 5)
    for (const Macro& h : blitz) wallHits_.push_back({h.playerId, h.targetId});
    queue_ = std::move(wings);
    queue_.insert(queue_.end(), blocks.begin(), blocks.end());
    queue_.insert(queue_.end(), blitz.begin(), blitz.end());
    return true;
}

// ⭐ N1 „UVOLNIT CESTU, PAK KLEC“ (rozbor M11 20.11.2026, uživatel 21.11.: „N1 ano“; 23.11.: „zeď = kdo brání“). Stání klece:
//   řadič rozhodl KLEC, plán postupu vrátil 0 maker nebo krok nad hranicí rizika (P232) a nosič zůstal stát — a v žádném
//   z 19 takových tahů se nezkusilo napřed odstranit soupeře, který krok vpřed ohrožuje (P229 řeší jen zeď 2+ hráčů ve
//   sloupci 2). Teď: kandidáti = stojící soupeři se zónami 2–3 sloupce před nosičem (řady ±3). Pro každého se deska
//   přehraje nanečisto s ním sraženým (PRONE — příští tah může vstát, stejně jako po ráně) a plánovač postupu se spustí
//   znovu. Vybere se ten, po jehož sražení plán postoupí bezpečně (krok ≥ 1, hrozba ≤ 0,15 nebo vědomě přijatý krok
//   P232), s nejnižší hrozbou. Rána: blok hráče, který u něj už stojí, na 2+ kostky naše; jinak blitz (doběh bez hodu,
//   nejvýš jedno GFI s přehozem, kostky z pole dopadu). Obojí jen směrem od klece (hitKeepsCage). Čtení, ne hledání:
//   jeden průchod kandidátů, žádný strom. Po ráně řadič spočítá plán postupu znovu (Stage::AFTER_BLOCKS), nejvýš 1× za tah.
// ⭐ N1b (uživatel 25.11.: „pokud blitzujeme rohem klece - musíme mít v záloze náhradníka pro ten roh - block jednou kostkou
//   s block nebo wrestle povoluji“). (a) Rána na 1 kostku jen útočníkem s Block nebo Wrestle (hitAllowed). (b) Rohem klece
//   (hráč vedle nosiče) smí blitz, a rána na 1 kostku i blokem, jen se zálohou: deska nanečisto po ráně v nejhorším
//   případě bez turnoveru (útočník na poli dopadu, odehraný; při 1 kostce i ležící — Wrestle) a plán postupu musí i tak
//   vyjít bezpečně, A k tomu musí být náhradník: jiný volný hráč mimo klec, který na uvolněné pole rohu dojde bez hodu.
//   Přednost mají hráči mimo klec a 2+ kostky.
// Blitz řadiče klece na soupeře `d` (N1, N2b — jedno místo): doběh bez hodu (jedno GFI s přehozem), kostky z pole dopadu
//   2+ nebo (wider, N1b) 1 s Block/Wrestle, odtlačení od klece (hitKeepsCage). Přednost: hráč mimo klec 0, volný zadní roh
//   1 (N5), roh 2 — roh jen když `cornerOk` (záloha N1b) ho pustí; bez `cornerOk` roh nikdy. Klíč: role, GFI, −kostky, kroky.
//   `moveOk` (N2b) dostane i kostky z pole dopadu — při 1 kostce počítá s ležícím blitzujícím (Both Down s Wrestle).
using BlitzKey = std::tuple<int, int, int, int>;
static bool bestCageBlitzer(const GameState& state, const Player& carrier, const Player& d, bool wider,
                            const std::function<bool(const Player&, Position, int)>& cornerOk, const Player*& best,
                            Position& bestLanding, BlitzKey& bestKey,
                            const std::function<bool(const Player&, Position, int)>& moveOk = nullptr,
                            bool preventsThreat = false) {
    const Position cp = carrier.position;
    best = nullptr;
    bestKey = BlitzKey{INT_MAX, INT_MAX, INT_MAX, INT_MAX};
    state.forEachOnPitch(carrier.teamSide, [&](const Player& p) {
        if (p.id == carrier.id || !cageMayMove(p)) return;
        const int rank = p.position.distanceTo(cp) != 1 ? 0 : freeBackCorner(state, carrier, p) ? 1 : 2;
        if (rank == 2 && !cornerOk) return;
        Position landing{-1, -1};
        int steps = 0;
        if (!blitzLandingDiceFree(state, p, d.position, landing, steps)) return;
        if (!cageBlitzGfiOk(state, p, steps)) return;
        if (state.getPlayerAtPosition(landing) && landing != p.position) return;
        GameState sim = state.clone();
        sim.getPlayer(p.id).position = landing;
        const int dice = blockDiceCount(sim, sim.getPlayer(p.id), sim.getPlayer(d.id));
        if (!hitAllowed(sim, p, dice) || (dice < 2 && !wider)) return;
        if (moveOk && !moveOk(p, landing, dice)) return;
        if (!hitKeepsCage(sim, carrier.id, p.id, landing, d.id, true, preventsThreat)) return;
        if (rank == 2 && !cornerOk(p, landing, dice)) return;
        const BlitzKey key{rank, blitzGfiCount(p, steps), -dice, steps};
        if (key < bestKey) { bestKey = key; best = &p; bestLanding = landing; }
    });
    return best != nullptr;
}

thread_local long g_n1[2][6] = {};   // po stranách [domácí, hosté] (audit 27.11.); [0] vyzkoušeno, [1] cíl, [2] blok, [3] blitz, [4] 1 kostka, [5] rohem
void takeN1PathClear(long* out12) { for (int k = 0; k < 2; ++k) for (int i = 0; i < 6; ++i) { out12[6 * k + i] = g_n1[k][i]; g_n1[k][i] = 0; } }

bool CageController::planPathClear(const GameState& state, const Player& carrier, bool strict) {
    const TeamSide side = carrier.teamSide;
    const int dir = side == TeamSide::HOME ? 1 : -1;
    const Position cp = carrier.position;
    long* n1 = g_n1[side == TeamSide::HOME ? 0 : 1];
    ++n1[0];
    auto planSafeOn = [&](const CageAdvancePlan& p) {
        return p.valid && p.step >= 1 && (p.blitzThreat <= kSafeBlitzThreat || (p.riskAccepted && !strict));
    };
    struct Cand { int id; double threat; int step; };
    std::vector<Cand> cands;
    state.forEachOnPitch(side == TeamSide::HOME ? TeamSide::AWAY : TeamSide::HOME, [&](const Player& o) {
        if (o.state != PlayerState::STANDING || o.lostTacklezones) return;
        const int dx = (o.position.x - cp.x) * dir;
        if (dx < 2 || dx > 3 || std::abs(o.position.y - cp.y) > 3) return;
        // útočník zatím neznámý ⇒ odtlačení od pole vedle soupeře na straně nosiče (nosič jen pro výpočet, vrací se)
        GameState sim = state.clone();
        const Position from{static_cast<int8_t>(o.position.x - (o.position.x > cp.x) + (o.position.x < cp.x)),
                            static_cast<int8_t>(o.position.y - (o.position.y > cp.y) + (o.position.y < cp.y))};
        knockDownPushed(sim, carrier.id, from, o.id);
        sim.getPlayer(carrier.id).position = cp;
        const CageAdvancePlan p = planner_.build(sim, {}, scoringRangeCage_);
        if (planSafeOn(p)) cands.push_back({o.id, p.blitzThreat, p.step});
    });
    if (cands.empty()) return false;
    ++n1[1];
    std::sort(cands.begin(), cands.end(), [](const Cand& a, const Cand& b) {
        if (std::abs(a.threat - b.threat) > 1e-9) return a.threat < b.threat;
        return a.step > b.step;
    });
    // N5: volný zadní roh klec nedrží (rána bez náhradníka); přednost: mimo klec 0, volný zadní roh 1, roh 2
    auto rank = [&](const Player& p) { return p.position.distanceTo(cp) != 1 ? 0 : freeBackCorner(state, carrier, p) ? 1 : 2; };
    auto inCage = [&](const Player& p) { return rank(p) == 2; };
    // N1b záloha za roh: po ráně (útočník `attId` na `at`, odehraný; 1 kostka ⇒ i ležící) a sraženém cíli plán stále bezpečný
    // deska po ráně: útočník na poli rány (odehraný; 1 kostka ⇒ i ležící), cíl sražený (cornerCovered i N1d)
    auto boardAfterHit = [](const GameState& base, int attId, Position at, int defId, int dice) {
        GameState sim = base.clone();
        Player& a = sim.getPlayer(attId);
        a.position = at;
        a.hasMoved = a.hasActed = true;
        knockDownPushed(sim, attId, at, defId);
        if (dice < 2) sim.getPlayer(attId).state = PlayerState::PRONE;
        return sim;
    };
    auto cornerCovered = [&](int attId, Position at, int defId, int dice) {
        // náhradník: jiný volný hráč mimo klec, který na uvolněné pole rohu dojde bez hodu (plánovač sám by zadní roh
        // někdy oželel — test CornerBlitzesOnlyWithAReplacementForTheCorner; uživatel chce zálohu vždy)
        const Position corner = state.getPlayer(attId).position;
        const GameState sim = boardAfterHit(state, attId, at, defId, dice);   // roh uvolněný, cíl sražený
        bool spare = false;
        std::vector<Position> reach;
        sim.forEachOnPitch(side, [&](const Player& r) {
            if (spare || r.id == attId || r.id == carrier.id || !cageMayMove(r) || inCage(r)) return;
            reach.clear();
            diceFreeReach(sim, r, reach);
            spare = std::find(reach.begin(), reach.end(), corner) != reach.end();
        });
        return spare && planSafeOn(planner_.build(sim, {}, scoringRangeCage_));
    };
    const bool wider = extraFeatureOn(kN1bWiderHit) || extraFeatureOn(kN6UnifiedHit);   // N6: 1 kostka s Block / Wrestle všude
    // N6: roh klece blitzuje až ve 2. průchodu — jen když v 1. průchodu nikdo jiný (mimo klec, volný zadní roh) žádnou
    //   ránu na žádného kandidáta nemá; a vždy jen se zálohou (cornerCovered). Bez N6 jeden průchod jako dřív.
    const bool n6 = extraFeatureOn(kN6UnifiedHit);
    for (int pass = 0; pass < (n6 ? 2 : 1); ++pass)
    for (const Cand& c : cands) {
        const Player& d = state.getPlayer(c.id);
        // (1) blok hráče, který u něj už stojí — napřed hráči mimo klec, pak víc kostek, pak Block. `board` = deska, na
        //   které se bije (N1d: s pomocníkem), `minDice` 2 = jen 2+ kostky; pořadí v kleci (rank) vždy podle desky tahu.
        struct BlockPick { int id = -1; std::tuple<int, int, int> key{INT_MAX, INT_MAX, INT_MAX}; };
        auto bestStandingBlock = [&](const GameState& board, int minDice, int excludeId) {
            BlockPick pick;
            const Player& t = board.getPlayer(d.id);
            board.forEachOnPitch(side, [&](const Player& a) {
                if (a.id == carrier.id || a.id == excludeId || !freeToAct(a) || a.position.distanceTo(t.position) != 1) return;
                if (frenzyCorner(a, carrier)) return;
                const int dice = blockDiceCount(board, a, t);
                if (dice < minDice || !hitAllowed(board, a, dice)) return;   // 2+ kostky, nebo 1 s Block/Wrestle (N1b)
                if (!hitKeepsCage(board, carrier.id, a.id, a.position, d.id, false, /*preventsThreat=*/true)) return;
                const Player& here = state.getPlayer(a.id);
                if (dice < 2 && inCage(here) && !cornerCovered(a.id, a.position, d.id, dice)) return;
                const std::tuple<int, int, int> key{rank(here), -dice, a.hasSkill(SkillName::Block) ? 0 : 1};
                if (key < pick.key) { pick.key = key; pick.id = a.id; }
            });
            return pick;
        };
        // rána do fronty (s pomocníkem N1d napřed): čítač N1 [2] blok / [3] blitz, [4] 1 kostka, [5] rohem
        auto playHit = [&](MacroType type, int attId, Position via, int dice, int attRank, std::vector<Macro> pre) {
            ++n1[type == MacroType::BLOCK ? 2 : 3];
            if (dice == 1) ++n1[4];
            if (attRank == 2) ++n1[5];
            if (std::getenv("BB_CAGE_DEBUG"))
                std::fprintf(stderr, "[cage ctl] N1 uvolnit cestu: %s%s %d -> %d na %d kostky (hrozba po %.2f, krok %d)\n",
                             pre.empty() ? "" : "s pomocníkem (N1d) ", type == MacroType::BLOCK ? "blok" : "blitz",
                             attId, d.id, dice, c.threat, c.step);
            Macro hit{type, attId, d.id, {-1, -1}};
            if (type == MacroType::BLITZ) hit.viaPos = via;
            wallHits_.push_back({hit.playerId, hit.targetId});
            pre.push_back(hit);
            queue_ = std::move(pre);
        };
        const BlockPick block = pass == 1 ? BlockPick{} : bestStandingBlock(state, wider ? 1 : 2, -1);   // 2. průchod jen blitz rohem
        const bool blitzFree = !state.getTeamState(side).blitzUsedThisTurn;
        const bool oneDieBlock = block.id >= 0 && std::get<1>(block.key) == -1;
        auto playBlock = [&]() { playHit(MacroType::BLOCK, block.id, {-1, -1}, -std::get<1>(block.key), std::get<0>(block.key), {}); };
        // N1d (uživatel 29.11.2026: „AI má vždy preferovat přijde pomoc a pak blitz na 2 kostky - když je pomocník k ruce“).
        //   Pořadí ran v 1. průchodu: (a) blok z místa na 2+ kostky · (b) blitz na 2+ kostky bez pomoci · (c) pomocník mimo
        //   klec bez hodu na pole vedle cíle (asistenci počítá blockDiceCount — pole v zóně jiného soupeře ji nedá, Guard ano),
        //   pak blok z místa na 2+ (blitz zůstane), jinak blitz na 2+; pomocník nesmí plán po ráně zhoršit (planSafeOn s cílem
        //   na zemi) · (d) blok na 1 kostku (N1b) · (e) blitz na 1 kostku (N1b, níž). Bez N1d jako dřív: blok, pak blitz.
        //   ⏳ kniha: sjednotit pomocníka s planStart (A) a P233 addAssists do jedné funkce (simplify 29.11.).
        const bool n1d = extraFeatureOn(kN1dAssistFirst) && pass == 0;
        if (block.id >= 0 && !(n1d && oneDieBlock)) { playBlock(); return true; }        // (a), bez N1d i 1 kostka
        if (n1d) {
            const Player* plain = nullptr;
            Position plainLanding{-1, -1};
            BlitzKey plainKey;
            if (blitzFree && bestCageBlitzer(state, carrier, d, false, nullptr, plain, plainLanding, plainKey, nullptr, true)) {   // (b)
                playHit(MacroType::BLITZ, plain->id, plainLanding, -std::get<2>(plainKey), std::get<0>(plainKey), {});
                return true;
            }
            // (c) kandidáti pomocník × pole × rána; plán po ráně (drahý build) až v pořadí blok > víc kostek > kratší cesta
            struct Help { int id; Position sq; int hitter; Position landing; bool block; int dice; int rank; int steps; };
            std::vector<Help> helps;
            std::vector<Position> reach;
            state.forEachOnPitch(side, [&](const Player& h) {
                if (h.id == carrier.id || !cageMayMove(h) || inCage(h) || h.position.distanceTo(d.position) == 1) return;
                if (h.position.distanceTo(d.position) - 1 > static_cast<int>(h.movementRemaining)) return;   // nedojde
                reach.clear();
                diceFreeReach(state, h, reach);
                for (const Position& sq : reach) {
                    if (sq.distanceTo(d.position) != 1 || sq.distanceTo(cp) <= 1 || state.getPlayerAtPosition(sq)) continue;
                    GameState sim = state.clone();
                    Player& hs = sim.getPlayer(h.id);
                    hs.position = sq;
                    hs.hasMoved = hs.hasActed = true;
                    const int steps = sq.distanceTo(h.position);
                    const BlockPick bp = bestStandingBlock(sim, 2, h.id);
                    if (bp.id >= 0) {
                        helps.push_back({h.id, sq, bp.id, sim.getPlayer(bp.id).position, true, -std::get<1>(bp.key),
                                         std::get<0>(bp.key), steps});
                        continue;
                    }
                    const Player* bz = nullptr;
                    Position landing{-1, -1};
                    BlitzKey key;
                    if (blitzFree && bestCageBlitzer(sim, sim.getPlayer(carrier.id), sim.getPlayer(d.id), false, nullptr, bz, landing, key, nullptr, true))
                        helps.push_back({h.id, sq, bz->id, landing, false, -std::get<2>(key), std::get<0>(key), steps});
                }
            });
            std::stable_sort(helps.begin(), helps.end(), [](const Help& x, const Help& y) {
                if (x.block != y.block) return x.block;
                if (x.dice != y.dice) return x.dice > y.dice;
                return x.steps < y.steps;
            });
            for (const Help& hp : helps) {
                GameState sim = state.clone();
                sim.getPlayer(hp.id).position = hp.sq;
                sim.getPlayer(hp.id).hasMoved = sim.getPlayer(hp.id).hasActed = true;
                if (!planSafeOn(planner_.build(boardAfterHit(sim, hp.hitter, hp.landing, d.id, hp.dice), {}, scoringRangeCage_)))
                    continue;
                Macro help{MacroType::REPOSITION, hp.id, -1, hp.sq};
                help.cageManaged = true;
                playHit(hp.block ? MacroType::BLOCK : MacroType::BLITZ, hp.hitter, hp.landing, hp.dice, hp.rank, {help});
                return true;
            }
            if (oneDieBlock) { playBlock(); return true; }                                    // (d)
        }
        // (2) blitz: doběh bez hodu (jedno GFI s přehozem), kostky z pole dopadu; rohem klece jen se zálohou (N1b)
        if (!blitzFree) continue;
        std::function<bool(const Player&, Position, int)> cornerOk;
        if (n6 ? pass == 1 : wider) cornerOk = [&](const Player& p, Position at, int dice) { return cornerCovered(p.id, at, d.id, dice); };
        if (n1d && !wider && !cornerOk) continue;          // (e) by hledal se stejnými podmínkami jako (b), který nevyšel
        const Player* best = nullptr;
        Position bestLanding{-1, -1};
        BlitzKey bestBz;
        if (bestCageBlitzer(state, carrier, d, wider, cornerOk, best, bestLanding, bestBz, nullptr, true) &&
            (pass == 0 || std::get<0>(bestBz) == 2)) {
            playHit(MacroType::BLITZ, best->id, bestLanding, -std::get<2>(bestBz), std::get<0>(bestBz), {});
            return true;
        }
    }
    return false;
}

// ⭐ N2b „BLITZ DO PRUHU SE MUSÍ ZAHRÁT“ (uživatel 26.11.2026: „1 má se zahrát když se vybere - nevybírat z jiných“; k N2
//   z 25.11.: „vyhodnocení blitzu pro klec má vždy přednost“). Ověření N2 (64+64 her): nabídka blitzu do pruhu vzrostla
//   na 90 %, ale hledání ho zahrálo jen ve 43 % (orkové) — ve 105 tazích s míčem a soupeřem v pruhu nebyl žádný blitz.
//   Teď ho zahraje řadič: po postupu klece, před zaostalci (turnover v blitzu už postup nezmaří; zaostalci by volné hráče
//   odvedli dopředu a blitzovat by neměl kdo — test OneCageLaneBlitz), soupeř v pruhu před
//   NOVÝM polem nosiče (1–3 sloupce, řady ±2), nejbližší k nosiči; blitzující jako u N1 (bestCageBlitzer) — rohy klece
//   ne (klec musí stát na konci tahu), volný zadní roh (N5) ano.
thread_local long g_n2b[2][6] = {};   // po stranách [domácí, hosté] (audit 27.11.)
// ⛔ N2b VYPNUTO (uživatel 27.11.2026: „1 ano“ k vypnutí po A/B 128+128 her: výhry proti elfům 12 → 4, TD soupeřů
//   43 → 58, turnovery s míčem u orků 9 → 14 %; blitzů do pruhu ve hře skoro beze změny). Zapnout jen výslovně
//   (testy, A/B: set_n2b_lane_blitz(True) / N2B_ON=1); čítač g_n2b běží i vypnutý.
static bool g_n2bEnabled = false;
void setN2bLaneBlitzEnabled(bool on) { g_n2bEnabled = on; }
bool n2bLaneBlitzEnabled() { return g_n2bEnabled; }
void takeN2bLaneBlitz(long* out12) { for (int k = 0; k < 2; ++k) for (int i = 0; i < 6; ++i) { out12[6 * k + i] = g_n2b[k][i]; g_n2b[k][i] = 0; } }

// Zeď (P233) = souvislý úsek stojících soupeřů se zónami ve sloupci dva před nosičem, který zasahuje do řádků
//   nosiče ±1, aspoň dva hráči (review F5: odtržený hráč o tři řádky dál zdí není). lo..hi = řádky úseku.
static const Player* wallPlayerAt(const GameState& state, TeamSide side, int wx, int y) {
    const Position sq{static_cast<int8_t>(wx), static_cast<int8_t>(y)};
    if (!sq.isOnPitch()) return nullptr;
    const Player* p = state.getPlayerAtPosition(sq);
    return p && p->teamSide != side && p->state == PlayerState::STANDING && !p->lostTacklezones ? p : nullptr;
}
static bool wallSpan(const GameState& state, const Player& carrier, int& lo, int& hi) {
    const TeamSide side = carrier.teamSide;
    const int wx = carrier.position.x + 2 * (side == TeamSide::HOME ? 1 : -1);
    int seed = -1;
    for (int dy : {0, -1, 1}) if (wallPlayerAt(state, side, wx, carrier.position.y + dy)) { seed = carrier.position.y + dy; break; }
    if (seed < 0) return false;
    lo = hi = seed;
    while (wallPlayerAt(state, side, wx, lo - 1)) --lo;
    while (wallPlayerAt(state, side, wx, hi + 1)) ++hi;
    return hi - lo + 1 >= 2;
}

bool CageController::planLaneBlitz(const GameState& state) {
    // čítač běží i s vypnutým N2b (základna pro srovnání ramen A/B); bit rozhoduje až o zařazení blitzu
    if (!ourBall(state)) return false;
    const Player& carrier = state.getPlayer(state.ball.carrierId);
    const TeamSide side = carrier.teamSide;
    long* n2b = g_n2b[side == TeamSide::HOME ? 0 : 1];
    // zdržování TD (P175): míč je v bezpečí a cestu není třeba čistit — blitz by jen riskoval turnover
    if (stalling_) { ++n2b[2]; return false; }
    if (state.getTeamState(side).blitzUsedThisTurn) { ++n2b[3]; return false; }
    const int dir = side == TeamSide::HOME ? 1 : -1;
    const Position cp = carrier.position;
    // o ranách do zdi před klecí rozhoduje P233 (2 kostky naše, od kraje) — N2b na zeď nesahá
    int wlo = -1, whi = -1;
    const bool wall = wallSpan(state, carrier, wlo, whi);
    const int wx = cp.x + 2 * dir;
    std::vector<const Player*> lane;
    state.forEachOnPitch(opponent(side), [&](const Player& o) {
        if (o.state != PlayerState::STANDING || o.lostTacklezones) return;
        if (wall && o.position.x == wx && o.position.y >= wlo && o.position.y <= whi) return;
        const int dx = (o.position.x - cp.x) * dir;
        if (dx >= 1 && dx <= 3 && std::abs(o.position.y - cp.y) <= 2) lane.push_back(&o);
    });
    if (std::getenv("BB_CAGE_DEBUG"))
        std::fprintf(stderr, "[cage ctl] N2b: nosič (%d,%d), v pruhu %zu soupeřů\n", cp.x, cp.y, lane.size());
    if (lane.empty()) { ++n2b[4]; return false; }
    ++n2b[0];
    std::sort(lane.begin(), lane.end(), [&](const Player* a, const Player* b) {
        return std::make_tuple(a->position.distanceTo(cp), a->id) < std::make_tuple(b->position.distanceTo(cp), b->id);
    });
    // ⭐ N2b2 (uživatel 27.11.2026: „n2b vrat naše 2 kostky - oddělí se“): blitz do pruhu jen na 2+ kostky naše — je
    //   nepovinný (klec už postoupila), 1 kostka s Block jen přidá riziko turnoveru (A/B ab8: rány na 1 kostku po postupu
    //   u orků 99 → 145, pád útočníka 2 → 9, turnovery s míčem 33 → 58). N1 (cesta pro klec) má 1 kostku s Block dál.
    const bool wider = !extraFeatureOn(kN2bTwoDice) && (extraFeatureOn(kN1bWiderHit) || extraFeatureOn(kN6UnifiedHit));
    // Kdo blitzovat nesmí: hráč, kterého v tomto tahu čeká jiná úloha klece — roh přes GFI odložený na konec tahu
    //   (P230 deferredGfi_), připravený hráč (P180) a záloha (P230); a hráč držený P232 (threatHeld_ — plní se hlavně
    //   v zaostalcích, kteří jdou až po N2b, takže tady chytí jen držení z hledání). Doběh nesmí zvednout hrozbu na
    //   nosiče (P232, stejná mez jako dropThreatRaisingMoves); základ = hrozba ze začátku čištění zdi, když P233 už
    //   bilo (wallThreat_), ať se tolerance nesčítá. Při 1 kostce počítá s ležícím blitzujícím (Both Down s Wrestle).
    auto has = [](const std::vector<int>& v, int id) { return std::find(v.begin(), v.end(), id) != v.end(); };
    const bool keep = extraFeatureOn(kP232KeepThreat);
    double base = keep ? blitzThreat(state, carrier) : 0.0;
    if (keep && wallThreat_ >= 0.0) base = std::min(base, wallThreat_);
    auto moveOk = [&](const Player& p, Position landing, int dice) {
        if (has(threatHeld_, p.id) || has(readyMates_, p.id) || has(backups_, p.id)) return false;
        for (const Macro& g : deferredGfi_) if (g.playerId == p.id) return false;
        if (!keep) return true;
        GameState sim = state.clone();
        Player& a = sim.getPlayer(p.id);
        a.position = landing;
        if (dice < 2) a.state = PlayerState::PRONE;
        return blitzThreat(sim, sim.getPlayer(carrier.id), base + 0.02) <= base + 0.01;
    };
    for (const Player* d : lane) {
        const Player* best = nullptr;
        Position landing{-1, -1};
        BlitzKey key;
        if (!bestCageBlitzer(state, carrier, *d, wider, nullptr, best, landing, key, moveOk)) continue;
        ++n2b[1];
        if (!g_n2bEnabled || !extraFeatureOn(kN2bLaneBlitzPlay)) return false;
        if (std::getenv("BB_CAGE_DEBUG"))
            std::fprintf(stderr, "[cage ctl] N2b blitz do pruhu: %d -> %d z (%d,%d)\n", best->id, d->id, landing.x, landing.y);
        Macro bz{MacroType::BLITZ, best->id, d->id, {-1, -1}};
        bz.viaPos = landing;
        wallHits_.push_back({bz.playerId, bz.targetId});   // rány řadiče: před ranou znovu hitKeepsCage (wallHitKeepsCage)
        queue_ = {bz};
        return true;
    }
    ++n2b[5];   // v pruhu soupeř, ale blitzujícího nikdo (doběh, kostky, držení, hrozba)
    return false;
}

// ⭐ P233 ZEĎ OD KRAJE (uživatel 28.10.2026 k zdi pěti hráčů před klecí orků bez Block: „já bych volil blitz na
//   14,5 — s pomocí, když by nebyly dvě kostky jinak — tím by se pak otevřela možnost mlátit block linemanem na 13,6
//   na dvě kostky a postupně bych přidával asistence — ať můžeme mlátit zeď block na dvě kostky — cíl by byl očistit
//   zeď za cenu, že se toto kolo nepohne dopředu“; „postup od kraje dál mlátit zeď postupně“; „nezapomenout, ať si
//   asistencemi nezměníme klec na více hráčů, kteří by v kleci byli navíc a škodili možností chain push“).
//   Zeď = stojící soupeři se zónami ve sloupci dva před nosičem (řádky nosiče ±3). Cíl = krajní hráč zdi (po každé
//   ráně je krajní zase jiný — tím se postupuje od kraje dovnitř). Rána: blok hráčem, který u cíle už stojí (rohy
//   klece nenásledují — P154), jinak týmový blitz hráčem mimo klec. Asistenti se přidávají po jednom (ten, kdo kostky
//   zlepší nejvíc), dokud nejsou 2+ kostky naše; jen bez hodu, jen hráči mimo klec a nikdo na pole vedle nosiče.
//   Vyhrává rána s nejméně asistenty, pak blok před blitzem (blitz se šetří), pak bližší řádek k nosiči.
bool CageController::planWallClear(const GameState& state) {
    if (!extraFeatureOn(kP233WallClear) || !ourBall(state)) return false;
    const Player& carrier = state.getPlayer(state.ball.carrierId);
    const TeamSide side = carrier.teamSide;
    const int dir = side == TeamSide::HOME ? 1 : -1;
    const Position cp = carrier.position;
    const bool dbg = std::getenv("BB_CAGE_DEBUG") != nullptr;
    // nosič vedle soupeře (třeba po odtlačení řetězem): napřed úhyb / rány řadiče, ne další rány do zdi (review F8)
    if (countTacklezones(state, cp, side, carrier.id) > 0) return false;
    // ZEĎ = souvislý úsek stojících soupeřů ve sloupci dva před nosičem, který zasahuje do řádků nosiče ±1 (review F5:
    //   odtržený hráč o tři řádky dál zdí není; úsek se hledá až k jeho skutečným koncům)
    const int wx = cp.x + 2 * dir;
    auto wallAt = [&](int y) { return wallPlayerAt(state, side, wx, y); };
    int lo = -1, hi = -1;
    if (!wallSpan(state, carrier, lo, hi)) return false;   // zeď už není (jeden hráč klec nezastaví)
    std::vector<const Player*> ends{wallAt(lo), wallAt(hi)};
    const bool blitzFree = !state.getTeamState(side).blitzUsedThisTurn;
    auto nextToCarrier = [&](Position sq) { return sq.distanceTo(cp) <= 1; };
    // kdo bije a kdo asistuje: bez hodu na aktivaci a bez povinného druhého bloku (review F9)
    auto reliable = [](const Player& p) {
        return !p.hasSkill(SkillName::Frenzy) && !p.hasSkill(SkillName::BoneHead) &&
               !p.hasSkill(SkillName::ReallyStupid) && !p.hasSkill(SkillName::WildAnimal);
    };
    auto movable = [&](const Player& p) {
        return p.id != carrier.id && cageMayMove(p) && reliable(p) && !nextToCarrier(p.position) &&
               std::find(threatHeld_.begin(), threatHeld_.end(), p.id) == threatHeld_.end();
    };
    // hrozba ze začátku čištění, ne z poslední rány — jinak by každá rána mohla přidat dalších +0,01 (review 2)
    if (extraFeatureOn(kP232KeepThreat) && wallThreat_ < 0) wallThreat_ = blitzThreat(state, carrier);
    const double threatNow = wallThreat_;

    struct Hit { std::vector<Macro> assists; Macro hit; int dice = -9; bool blitz = false; int rowDist = 99; int gfi = 0; int steps = 0; };
    std::optional<Hit> best;
    auto better = [](const Hit& a, const Hit& b) {
        // N6: rána na 2+ kostky před ranou na 1 kostku s Block / Wrestle (bez N6 jiné než 2+ nejsou)
        return std::make_tuple(a.dice < 2, a.assists.size(), a.blitz, a.rowDist, a.gfi, a.steps) <
               std::make_tuple(b.dice < 2, b.assists.size(), b.blitz, b.rowDist, b.gfi, b.steps);   // bez GFI dřív (30.10.)
    };
    // síla rány: kostky, při shodě čistý rozdíl asistencí (review F3: jeden asistent kostky nezmění, dva ano)
    auto strength = [&](const GameState& b, int attId, Position attPos, int defId) {
        GameState t = b.clone();
        t.getPlayer(attId).position = attPos;
        const Player& a = t.getPlayer(attId);
        const Player& d = t.getPlayer(defId);
        const int net = countAssists(t, d.position, a.teamSide, a.id, d.id, d.id) -
                        countAssists(t, attPos, d.teamSide, d.id, a.id, a.id);
        return std::make_pair(blockDiceCount(t, a, d), net);
    };
    // Asistenti po jednom, dokud nejsou 2+ kostky naše. `board` = deska s útočníkem NA JEHO POLI (cesty asistentů
    //   počítají s ním, review F2); kostky se počítají s útočníkem na poli rány `attPos`.
    auto addAssists = [&](GameState& board, int attId, Position attPos, int defId, std::vector<Macro>& out) {
        auto cur = strength(board, attId, attPos, defId);
        for (int round = 0; round < 3 && cur.first < 2; ++round) {
            const Position tp = board.getPlayer(defId).position;
            std::vector<Position> squares;                 // u cíle, nebo u soupeře, který cíli asistuje (zruší jeho pomoc)
            auto addAround = [&](Position c) {
                for (const Position& sq : c.getAdjacent())
                    if (sq.isOnPitch() && sq != attPos && !board.getPlayerAtPosition(sq) && !nextToCarrier(sq) &&
                        std::find(squares.begin(), squares.end(), sq) == squares.end()) squares.push_back(sq);
            };
            addAround(tp);
            for (const Position& n : tp.getAdjacent()) {
                const Player* o = n.isOnPitch() ? board.getPlayerAtPosition(n) : nullptr;
                if (o && o->teamSide != side && o->state == PlayerState::STANDING) addAround(n);
            }
            std::pair<int, int> bestS = cur;
            int bestMover = -1, bestDist = INT_MAX;
            Position bestSq{-1, -1};
            board.forEachOnPitch(side, [&](const Player& p) {
                if (p.id == attId || !movable(state.getPlayer(p.id)) || p.position != state.getPlayer(p.id).position) return;
                for (const Position& sq : squares) {
                    const int dist = p.position.distanceTo(sq);
                    if (dist > static_cast<int>(p.movementRemaining)) continue;
                    Player& mv = board.getPlayer(p.id);
                    const Position from = mv.position;
                    mv.position = sq;                                      // levně: posunout a vrátit (review F10)
                    const auto st = strength(board, attId, attPos, defId);
                    mv.position = from;
                    if (st <= cur) continue;                               // jen kdo ránu zlepší
                    if (!(st > bestS || (st == bestS && dist < bestDist))) continue;
                    if (pathFailProb(board, p, sq, static_cast<int>(p.movementRemaining), Position{-1, -1}) != 0.0) continue;
                    bestS = st; bestMover = p.id; bestSq = sq; bestDist = dist;
                }
            });
            if (bestMover < 0) break;
            Player& moved = board.getPlayer(bestMover);
            moved.position = bestSq;
            moved.hasMoved = true;          // asistent je tah odehraný — roh už nedoběhne (review N21a nález 2)
            moved.movementRemaining = 0;
            Macro m{MacroType::REPOSITION, bestMover, -1, bestSq};
            m.cageManaged = true;
            out.push_back(m);
            cur = bestS;
        }
        return cur.first;
    };
    // Řetězové odtlačení se NEzakazuje (uživatel 29.10.2026: „nevidím zádrhel — proč by se nemělo dělat řetězové
    //   odtlačení“); dřív (review F6) se rána bez volného pole odtlačení nehrála. Klec hlídá hitKeepsCage.
    // Přesuny rány nesmí zvednout hrozbu na nosiče (P232, review F4)
    auto keepsThreat = [&](const GameState& b) {
        return !extraFeatureOn(kP232KeepThreat) || blitzThreat(b, b.getPlayer(carrier.id)) <= threatNow + 0.01;
    };

    // Kostky rány: 2+ naše (asistenti se přidávají, dokud nejsou). N6: jedno pravidlo s ostatními ranami řadiče — když
    //   2 nevyjdou, stačí 1 kostka útočníkem s Block / Wrestle (hitAllowed); asistenti pak jen ti, bez nichž by ani
    //   ta 1 nebyla (bez užitku se nikdo nepřesouvá): od posledního se zkouší vynechat — zůstanou-li kostky, jde pryč.
    auto wallDiceOk = [&](GameState& board, const Player& a, Position from, int targetId, Hit& h) {
        if (h.dice >= 2) return true;
        if (!extraFeatureOn(kN6UnifiedHit) || !hitAllowed(board, board.getPlayer(a.id), h.dice)) return false;
        auto boardWith = [&](const std::vector<Macro>& as) {
            GameState g = state.clone();
            for (const Macro& m : as) {   // asistent je tah odehraný — roh už nedoběhne (review N21a nález 2)
                Player& q = g.getPlayer(m.playerId);
                q.position = m.targetPos;
                q.hasMoved = true;
                q.movementRemaining = 0;
            }
            return g;
        };
        for (size_t k = h.assists.size(); k-- > 0;) {
            std::vector<Macro> without = h.assists;
            without.erase(without.begin() + static_cast<long>(k));
            GameState g = boardWith(without);
            g.getPlayer(a.id).position = from;
            if (blockDiceCount(g, g.getPlayer(a.id), g.getPlayer(targetId)) == h.dice) h.assists = std::move(without);
        }
        board = boardWith(h.assists);
        return true;
    };
    for (const Player* target : ends) {
        const int rowDist = std::abs(target->position.y - cp.y);
        // blok hráčem, který u cíle už stojí (bez pohybu)
        state.forEachOnPitch(side, [&](const Player& a) {
            if (a.id == carrier.id || !freeToAct(a) || !reliable(a) || a.position.distanceTo(target->position) != 1) return;
            GameState board = state.clone();
            Hit h;
            h.dice = addAssists(board, a.id, a.position, target->id, h.assists);
            if (!wallDiceOk(board, a, a.position, target->id, h)) return;
            if (!keepsThreat(board) || !hitKeepsCage(board, carrier.id, a.id, a.position, target->id, false)) return;
            h.hit = Macro{MacroType::BLOCK, a.id, target->id, {-1, -1}};
            h.rowDist = rowDist;
            if (!best || better(h, *best)) best = std::move(h);
        });
        // týmový blitz hráčem mimo klec
        if (!blitzFree) continue;
        state.forEachOnPitch(side, [&](const Player& a) {
            if (!movable(a)) return;
            Position landing{-1, -1};
            int steps = 0;
            if (!blitzLandingDiceFree(state, a, target->position, landing, steps)) return;
            if (!wallBlitzGfiOk(state, a, steps)) return;
            if (nextToCarrier(landing) || (state.getPlayerAtPosition(landing) && landing != a.position)) return;
            GameState board = state.clone();
            Hit h;
            h.dice = addAssists(board, a.id, landing, target->id, h.assists);
            if (!wallDiceOk(board, a, landing, target->id, h)) return;
            // doběh znovu na desce s asistenty: musí skončit na tomtéž poli a bez hodu (review F1)
            Position again{-1, -1};
            int steps2 = 0;
            if (!blitzLandingDiceFree(board, board.getPlayer(a.id), target->position, again, steps2) || again != landing ||
                !wallBlitzGfiOk(board, board.getPlayer(a.id), steps2)) return;
            GameState after = board.clone();
            after.getPlayer(a.id).position = landing;
            if (!keepsThreat(after) || !hitKeepsCage(after, carrier.id, a.id, landing, target->id, true)) return;
            h.hit = Macro{MacroType::BLITZ, a.id, target->id, {-1, -1}};
            h.hit.viaPos = landing;
            h.blitz = true;
            h.rowDist = rowDist;
            h.steps = steps2;
            h.gfi = blitzGfiCount(a, steps2);
            if (!best || better(h, *best)) best = std::move(h);
        });
    }
    if (!best) {
        if (dbg) std::fprintf(stderr, "[cage ctl] P233 zeď od kraje: rána na 2 kostky naše (N6: nebo 1 s Block/Wrestle) nejde (zeď %d)\n", hi - lo + 1);
        return false;
    }
    if (dbg) {
        const Player& t = state.getPlayer(best->hit.targetId);
        std::fprintf(stderr, "[cage ctl] P233 zeď od kraje: %s hráčem %d na (%d,%d), kostky %d, asistentů %zu\n",
                     best->blitz ? "blitz" : "blok", best->hit.playerId, t.position.x, t.position.y, best->dice, best->assists.size());
    }
    queue_ = std::move(best->assists);
    queue_.push_back(best->hit);
    wallHits_.push_back({best->hit.playerId, best->hit.targetId});
    return true;
}

// ⭐ P230 (partie 27.10.2026, `evidence/play_20261027_zed/zaver.md`; uživatel: „šel bych do cílové situace,
//   kdy je celá klec OK na místě s nižším Y — první všechny zadní hráče až na jednoho poslat blíž k míči
//   dopředu — další volné dopředu — další na sousedy se zdí, ať se zeď pak nemůže hnout k našemu nosiči“;
//   „zadní rohy na volnější křídlo, kudy bude moct běžet nosič k TD zóně soupeře“; „klec má být jen čtyři
//   rohy“; „jestli by na roh došel někdo bez GFI … asi by měl přednost“; „A [prolomit] dělá pomalejší …
//   nejhorší je nedělat nic“; když bezpečné pole není: „vzít pole“ s nejnižším rizikem).
//   Cíl = pole ve STEJNÉM sloupci jako nosič, o 1–4 řady výš nebo níž (nosič ne na krajních dvou řadách),
//   kam nosič dojde bez hodu a kolem kterého stojí všechny čtyři rohy. Rohem je i hráč, který na rohu už stojí
//   (i vázaný přední roh). Prázdné rohy obsadí hráči podle nejlepšího přiřazení (napřed bez hodu, nejvýš
//   jeden roh přes jedno GFI bez úhybu). Na polích přímo vedle nosiče po přestavbě nestojí nikdo z našich
//   (review 27.10.: dřív tam při posunu o řadu zůstal vázaný roh). Pak volní hráči na pole vedle hráčů zdi,
//   které nikdo nedrží. Cesty se počítají postupně na desce po předchozích přesunech (review: dřív jen na
//   výchozí desce). Vyhrává nejnižší hrozba rány na nosiče po přestavbě i s vazači (P228), pak méně GFI,
//   volnější křídlo (méně soupeřů v dosahu pole před cílem), bližší pole. Pořadí: rohy bez hodu (a kdo musí od
//   nosiče odejít), nosič, vazači, zaostalci a až úplně nakonec roh přes GFI (nepovedené GFI = turnover). Do strany,
//   stát, nebo ustoupit o sloupec — viz pořadí u výběru níže (kP230ShiftCap; bez něj vždy do strany: „nejhorší je
//   nedělat nic“).
WallShiftChoice wallShiftChoice(std::optional<double> side, double stay, std::optional<double> back, double edge) {
    if (side && *side <= edge) return WallShiftChoice::SIDE;
    if (stay <= edge) return WallShiftChoice::STAY;
    if (back && *back <= kSafeBlitzThreat) return WallShiftChoice::BACK;
    // bez bezpečného pole nejnižší hrozba — ale ne vyšší než stát (P232: přesun, který je rizikovější než stát, ne;
    //   review P232 nález 2)
    if (side && (!back || *side <= *back) && *side <= stay) return WallShiftChoice::SIDE;
    if (back && *back <= stay) return WallShiftChoice::BACK;
    return WallShiftChoice::STAY;
}

bool CageController::planWallShift(const GameState& state, const Player& carrier, const std::vector<int>& bound) {
    const TeamSide side = carrier.teamSide;
    const TeamSide opp = side == TeamSide::HOME ? TeamSide::AWAY : TeamSide::HOME;
    const int dir = side == TeamSide::HOME ? 1 : -1;
    const Position cp = carrier.position;
    const bool dbg = std::getenv("BB_CAGE_DEBUG") != nullptr;
    auto isBound = [&](int id) { return std::find(bound.begin(), bound.end(), id) != bound.end(); };
    auto contains = [](const std::vector<int>& v, int id) { return std::find(v.begin(), v.end(), id) != v.end(); };
    // kandidáti na přesun: smí se hýbat, není nosič ani vázaný přední roh; nejbližší napřed (strop počtu)
    std::vector<const Player*> movers;
    state.forEachOnPitch(side, [&](const Player& p) {
        if (p.id == carrier.id || isBound(p.id) || !cageMayMove(p)) return;
        movers.push_back(&p);
    });
    // dojde bez hodu (0), přes jedno GFI bez úhybu (1), nebo nedojde (-1) — na desce `b`
    auto reachCost = [&](const GameState& b, const Player& p, Position sq) -> int {
        const int ma = static_cast<int>(p.movementRemaining);
        const double free = pathFailProb(b, p, sq, ma, Position{-1, -1});
        if (free == 0.0) return 0;
        // přesně jedno GFI a žádný úhyb (review 27.10.): v MA se tam nedojde vůbec a cesta o krok delší má
        // šanci neúspěchu přesně jednoho GFI (2+, se Sure Feet přehoz) — úhyb nebo druhé GFI by ji zvýšily
        if (free >= 0.0 || maxGfiSquares(p) < 1) return -1;
        // P395a (kontrola 23.12., nález 2): mez i odhad cesty se Sure Feet stejně — dřív mez 1/36 se Sure Feet proti
        //   odhadu bez něj (1/6) se nikdy nesešly, hráč se Sure Feet přes GFI nešel nikdy.
        const double g = pathFailProb(b, p, sq, ma + 1, Position{-1, -1});
        const int cost = (g >= 0.0 && std::abs(g - p395aGfiOnlyFail(p, 1)) < 1e-6) ? 1 : -1;
        // Měřidlo místo 7: hráč se Sure Feet přes jedno GFI smí — do P395a vždy −1 (srovnání ramen by dalo z konstrukce
        //   0: s ramenem i bez se mez a odhad shodnou; kontrola č. 2, nález A).
        if (cost == 1 && p395aSureFeetOn() && p.hasSkill(SkillName::SureFeet)) p395aTick(7);
        return cost;
    };
    struct Pick { Position target; std::vector<Macro> queue; double threat; int gfi; int crowd; int dist; std::vector<Macro> gfiLast; };
    std::optional<Pick> best, bestBack;
    auto key = [](const Pick& p) { return std::make_tuple(std::lround(p.threat * 1000), p.gfi, p.crowd, p.dist); };
    // cíle: do strany ve stejném sloupci (o 1–4 řady) a o sloupec dozadu (rovně nebo o řadu) — ústup do čisté klece
    struct Target { Position t; int k; bool back; };
    std::vector<Target> targets;
    for (int k = 1; k <= 4; ++k)
        for (int sgn : {-1, 1}) targets.push_back({Position{cp.x, static_cast<int8_t>(cp.y + sgn * k)}, k, false});
    if (extraFeatureOn(kP230ShiftCap))
        for (int d : {0, -1, 1})
            targets.push_back({Position{static_cast<int8_t>(cp.x - dir), static_cast<int8_t>(cp.y + d)}, 1, true});
    for (const Target& tg : targets) {
        {
            const Position t = tg.t;
            const int k = tg.k;
            if (!t.isOnPitch() || withinSidelineRows(t.y, kCarrierSidelineRows) || state.getPlayerAtPosition(t)) continue;
            // levné předfiltry (review 27.10.): nosič tam bez hodu dojde už na výchozí desce (přesuny rohů
            // na x ± 1 mu cestu sloupcem nezavřou), a vedle cíle nestojí nikdo z našich, kdo se pohnout nesmí
            if (k > static_cast<int>(carrier.movementRemaining)) continue;
            if (pathFailProb(state, carrier, t, static_cast<int>(carrier.movementRemaining), Position{-1, -1}) != 0.0) continue;
            bool stuckNext = false;
            for (const Position& o : {Position{static_cast<int8_t>(t.x + 1), t.y}, Position{static_cast<int8_t>(t.x - 1), t.y},
                                      Position{t.x, static_cast<int8_t>(t.y + 1)}, Position{t.x, static_cast<int8_t>(t.y - 1)}}) {
                const Player* q = o.isOnPitch() ? state.getPlayerAtPosition(o) : nullptr;
                if (q && q->teamSide == side && q->id != carrier.id &&
                    std::none_of(movers.begin(), movers.end(), [&](const Player* m) { return m->id == q->id; })) stuckNext = true;
            }
            if (stuckNext) continue;
            std::array<Position, 4> corners;
            int ci = 0;
            for (int cx : {-1, 1}) for (int cy : {-1, 1})
                corners[ci++] = Position{static_cast<int8_t>(t.x + cx), static_cast<int8_t>(t.y + cy)};
            // rohy, které už stojí (i vázaný přední roh), a prázdné rohy
            std::vector<int> fixed;
            std::vector<Position> empty;
            bool ok = true;
            for (const Position& c : corners) {
                if (!c.isOnPitch()) { ok = false; break; }
                const Player* q = state.getPlayerAtPosition(c);
                if (!q) { empty.push_back(c); continue; }
                if (q->teamSide == side && q->state == PlayerState::STANDING && q->id != carrier.id) fixed.push_back(q->id);
                else { ok = false; break; }
            }
            if (!ok) continue;
            // kandidáti na prázdné rohy: kdo na některý dojde, nejbližších 6 (kdo už je rohem, zůstává)
            std::vector<const Player*> cand;
            for (const Player* p : movers) {
                if (contains(fixed, p->id)) continue;
                if (std::any_of(empty.begin(), empty.end(), [&](const Position& e) { return reachCost(state, *p, e) >= 0; }))
                    cand.push_back(p);
            }
            std::sort(cand.begin(), cand.end(), [&](const Player* a, const Player* b) {
                return a->position.distanceTo(t) < b->position.distanceTo(t);
            });
            if (cand.size() > 6) cand.resize(6);
            if (cand.size() < empty.size()) continue;
            // nejlepší přiřazení (levně: bez hrozby): napřed méně GFI, pak kratší cesty; pořadí rohy bez hodu →
            // nosič → roh přes GFI; každý výběr hráčů na rohy jen jednou
            struct Assign { GameState sim; std::vector<Macro> freeMoves, gfiMoves; Macro run; int gfi; int distSum; };
            std::optional<Assign> pick;
            std::set<std::vector<int>> seen;
            std::vector<int> idx(cand.size());
            for (size_t a = 0; a < idx.size(); ++a) idx[a] = static_cast<int>(a);
            do {
                std::vector<int> prefix(idx.begin(), idx.begin() + static_cast<long>(empty.size()));
                if (!seen.insert(prefix).second) continue;
                Assign as{state.clone(), {}, {}, Macro{MacroType::REPOSITION, carrier.id, -1, t}, 0, 0};
                as.run.cageManaged = true;
                bool good = true;
                std::vector<std::pair<const Player*, Position>> later;
                for (size_t e = 0; e < empty.size() && good; ++e) {
                    const Player& p = *cand[prefix[e]];
                    const int cost = reachCost(as.sim, as.sim.getPlayer(p.id), empty[e]);
                    if (cost < 0) { good = false; break; }
                    if (cost == 1) { later.push_back({&p, empty[e]}); continue; }
                    Macro m{MacroType::REPOSITION, p.id, -1, empty[e]};
                    m.cageManaged = true;
                    as.freeMoves.push_back(m);
                    as.distSum += p.position.distanceTo(empty[e]);
                    as.sim.getPlayer(p.id).position = empty[e];
                }
                if (!good || later.size() > 1) continue;
                // kdo z volných stojí přímo vedle cíle a rohem není, odejde bez hodu jinam (ne vedle nosiče)
                for (const Player* p : movers) {
                    if (!good) break;
                    const Player& sp = as.sim.getPlayer(p->id);
                    if (std::abs(sp.position.x - t.x) + std::abs(sp.position.y - t.y) != 1) continue;
                    Position away{-1, -1};
                    int bestD = INT_MAX;
                    for (int x = sp.position.x - sp.movementRemaining; x <= sp.position.x + sp.movementRemaining; ++x)
                        for (int y = sp.position.y - sp.movementRemaining; y <= sp.position.y + sp.movementRemaining; ++y) {
                            const Position sq{static_cast<int8_t>(x), static_cast<int8_t>(y)};
                            if (!sq.isOnPitch() || as.sim.getPlayerAtPosition(sq) || sq.distanceTo(t) <= 1) continue;
                            if (pathFailProb(as.sim, sp, sq, static_cast<int>(sp.movementRemaining), Position{-1, -1}) != 0.0) continue;
                            const int d = sp.position.distanceTo(sq);
                            if (d < bestD) { bestD = d; away = sq; }
                        }
                    if (!away.isOnPitch()) { good = false; break; }
                    Macro m{MacroType::REPOSITION, p->id, -1, away};
                    m.cageManaged = true;
                    as.freeMoves.push_back(m);
                    as.sim.getPlayer(p->id).position = away;
                }
                if (!good) continue;
                if (pathFailProb(as.sim, as.sim.getPlayer(carrier.id), t, static_cast<int>(carrier.movementRemaining), Position{-1, -1}) != 0.0) continue;
                as.sim.getPlayer(carrier.id).position = t;
                as.sim.ball = BallState::carried(t, carrier.id);
                for (const auto& [p, c] : later) {
                    // roh přes GFI se hraje až na konci tahu; tady se jen ověří, že na výsledné desce dojde
                    if (reachCost(as.sim, as.sim.getPlayer(p->id), c) != 1) { good = false; break; }
                    Macro m{MacroType::REPOSITION, p->id, -1, c};
                    m.cageManaged = true;
                    m.gfiAllowance = 1;
                    as.gfiMoves.push_back(m);
                    as.distSum += p->position.distanceTo(c);
                    ++as.gfi;
                }
                if (!good) continue;
                // „klec má být jen čtyři rohy“: nikdo z našich přímo vedle nosiče
                bool orth = false;
                for (int dx = -1; dx <= 1; ++dx) for (int dy = -1; dy <= 1; ++dy) {
                    if ((dx == 0) == (dy == 0)) continue;
                    const Player* q = as.sim.getPlayerAtPosition({static_cast<int8_t>(t.x + dx), static_cast<int8_t>(t.y + dy)});
                    if (q && q->teamSide == side) orth = true;
                }
                if (orth) continue;
                if (!pick || std::make_pair(as.gfi, as.distSum) < std::make_pair(pick->gfi, pick->distSum)) pick = std::move(as);
            } while (std::next_permutation(idx.begin(), idx.end()));
            if (!pick) continue;
            GameState& sim = pick->sim;
            // vazači zdi: hráči soupeře před novou klecí, které nikdo nedrží
            std::vector<int> busy{carrier.id};
            for (int id : bound) busy.push_back(id);
            for (int id : fixed) busy.push_back(id);
            for (const Macro& m : pick->freeMoves) busy.push_back(m.playerId);
            for (const Macro& m : pick->gfiMoves) busy.push_back(m.playerId);
            std::vector<Macro> binders;
            for (const Macro& m : pick->freeMoves) busy.push_back(m.playerId);   // i odvedení od nosiče
            state.forEachOnPitch(opp, [&](const Player& w0) {
                const Player& w = sim.getPlayer(w0.id);
                if (w.state != PlayerState::STANDING || w.lostTacklezones) return;
                if (std::abs(w.position.x - (t.x + 2 * dir)) > 1 || std::abs(w.position.y - t.y) > 3) return;
                bool held = false;
                sim.forEachOnPitch(side, [&](const Player& o) {
                    if (o.id != carrier.id && o.state == PlayerState::STANDING && o.position.distanceTo(w.position) == 1) held = true;
                });
                if (held) return;
                const Player* pk = nullptr;
                Position pkSq{-1, -1};
                int pkD = INT_MAX;
                for (const Player* p : movers) {
                    if (contains(busy, p->id)) continue;
                    const Player& sp = sim.getPlayer(p->id);
                    for (const Position& sq : w.position.getAdjacent()) {
                        if (!sq.isOnPitch() || sim.getPlayerAtPosition(sq) || sq.distanceTo(t) <= 1) continue;
                        if (pathFailProb(sim, sp, sq, static_cast<int>(sp.movementRemaining), Position{-1, -1}) != 0.0) continue;
                        const int d = sp.position.distanceTo(sq);
                        if (d < pkD) { pkD = d; pk = p; pkSq = sq; }
                    }
                }
                if (!pk) return;
                busy.push_back(pk->id);
                Macro m{MacroType::REPOSITION, pk->id, -1, pkSq};
                m.cageManaged = true;
                binders.push_back(m);
                sim.getPlayer(pk->id).position = pkSq;
            });
            // roh přes GFI na desce s vazači: dojde ještě? Pak ho postav (hrozba počítá s hotovou klecí).
            bool gfiOk = true;
            for (const Macro& m : pick->gfiMoves) {
                if (reachCost(sim, sim.getPlayer(m.playerId), m.targetPos) != 1) { gfiOk = false; break; }
                sim.getPlayer(m.playerId).position = m.targetPos;
            }
            if (!gfiOk) continue;
            const double threat = blitzThreat(sim, sim.getPlayer(carrier.id));
            const Position ahead{static_cast<int8_t>(t.x + 2 * dir), t.y};
            int crowd = 0;
            state.forEachOnPitch(opp, [&](const Player& o) {
                if (o.state == PlayerState::STANDING && o.position.distanceTo(ahead) <= static_cast<int>(o.stats.movement) + 2) ++crowd;
            });
            std::vector<Macro> queue = pick->freeMoves;
            queue.push_back(pick->run);
            queue.insert(queue.end(), binders.begin(), binders.end());
            Pick local{t, std::move(queue), threat, pick->gfi, crowd, k, pick->gfiMoves};
            std::optional<Pick>& slot = tg.back ? bestBack : best;
            if (!slot || key(local) < key(*slot)) slot = std::move(local);
        }
    }
    // ⭐ Pořadí (uživatel 27.10.2026: „jsem pro posun do boku s rizikem okolo 0,2 — posun kupředu je víc než stát
    //   nebo dozadu“; ano k návrhu: do strany do 0,20 — od 28.10. hranice podle času riskEdge (P232) —, ústup jen do
    //   bezpečí 0,15; bez bezpečného pole „vzít pole“
    //   s nejnižším rizikem): do strany do hranice riskEdge (P232: podle času) ⇒ jinak stát, je-li na místě hrozba do ní
    //   (dostaví se běžně) ⇒ jinak o sloupec dozadu do čisté klece (do kSafeBlitzThreat) ⇒ jinak nejnižší hrozba.
    if (extraFeatureOn(kP230ShiftCap)) {
        CageAdvancePlan fill;
        const double stay = planner_.stayThreat(state, {}, &fill);   // stát = po dostavbě na místě (jako P232)
        const WallShiftChoice c = wallShiftChoice(best ? std::optional<double>(best->threat) : std::nullopt, stay,
                                                  bestBack ? std::optional<double>(bestBack->threat) : std::nullopt,
                                                  riskEdge(state, carrier));
        if (dbg)
            std::fprintf(stderr, "[cage ctl] P230: do strany %.2f, na místě %.2f, dozadu %.2f (-1 = nejde) ⇒ %d\n", best ? best->threat : -1.0,
                         stay, bestBack ? bestBack->threat : -1.0, static_cast<int>(c));
        if (c == WallShiftChoice::STAY) {                     // klec stojí a dostaví se na místě (review P232 nález 4)
            queue_ = fill.valid ? std::move(fill.macros) : std::vector<Macro>{};
            strictQueue_ = false;
            return true;
        }
        if (c == WallShiftChoice::BACK) best = std::move(bestBack);
    }
    if (!best) return false;
    if (dbg) {
        std::fprintf(stderr, "[cage ctl] P230 klec po řadách: nosič (%d,%d) -> (%d,%d), hrozba %.2f, GFI %d, soupeřů před cílem %d, maker %zu\n",
                     cp.x, cp.y, best->target.x, best->target.y, best->threat, best->gfi, best->crowd, best->queue.size());
    }
    queue_ = std::move(best->queue);
    deferredGfi_ = std::move(best->gfiLast);   // roh přes GFI až po zaostalcích (planLaggards)
    strictQueue_ = true;
    return true;
}

// Kam zaostalec `p` dojde dopředu bez hodu (P154 c): nejvýš 3 sloupce před nosiče, ne do kontaktu,
// co nejblíž spoluhráči. `p.position` = není kam, nebo `p` zaostalcem není.
static Position laggardSquare(const GameState& state, const Player& p, Position cp, const std::vector<Position>& taken) {
    const TeamSide side = p.teamSide;
    const int dx = (side == TeamSide::HOME) ? 1 : -1;
    if ((cp.x - p.position.x) * dx <= 1) return p.position;               // není zaostalec
    if (countTacklezones(state, p.position, side, p.id) > 0) return p.position;   // vázaný: řeší rány
    const int budget = p.movementRemaining;
    // OPRAVENO 7. 12. 2026 — zaostalec směl na krajní řadu (sonda P342: (20,0)). Doktrína P131 (uživatel 03.10.:
    //   „nestoupat na kraj hřiště - a když mám frenzy tak ne ani o jedno vedle“): na řadě 0/14 stačí Pushed a hráč
    //   je v davu; soupeř s Frenzy dotlačí druhým blokem i z řady 1/13.
    const int edgeRows = sidelineRowsAgainst(state, side);            // kolik řad od kraje je zakázaných
    Position best = p.position;
    long bestKey = LONG_MAX;
    for (int x = 0; x < 26; ++x) {
        if ((x - p.position.x) * dx <= 0) continue;                    // jen dopředu
        if ((x - cp.x) * dx > 3) continue;                             // nejvýš 3 sloupce před nosiče
        for (int y = 0; y < 15; ++y) {
            if (cageFeatureOn(kFeatSideline) && withinSidelineRows(y, edgeRows)) continue;
            const Position sq{static_cast<int8_t>(x), static_cast<int8_t>(y)};
            if (sq.distanceTo(p.position) > budget) continue;
            if (state.getPlayerAtPosition(sq)) continue;
            if (std::find(taken.begin(), taken.end(), sq) != taken.end()) continue;
            if (countTacklezones(state, sq, side, p.id) > 0) continue; // ne do kontaktu
            // uživatel 27.10.2026: „klec má být jen čtyři rohy“ — na pole přímo vedle nosiče nikdo
            if (std::abs(sq.x - cp.x) + std::abs(sq.y - cp.y) == 1) continue;
            if (pathFailProb(state, p, sq, budget, Position{-1, -1}) != 0.0) continue;
            int nearMate = 99;
            state.forEachOnPitch(side, [&](const Player& m) {
                if (m.id == p.id || m.state != PlayerState::STANDING) return;
                nearMate = std::min(nearMate, static_cast<int>(m.position.distanceTo(sq)));
            });
            for (const Position& t : taken) nearMate = std::min(nearMate, static_cast<int>(t.distanceTo(sq)));
            const int ahead = (x - cp.x) * dx;                          // co nejvíc dopředu
            const long key = -1000L * ahead + 100L * std::max(0, nearMate - 2) +
                             10L * sq.distanceTo(cp) + std::abs(y - 7);
            if (key < bestKey) { bestKey = key; best = sq; }
        }
    }
    return best;
}

// ⭐ P230 záloha vzadu (uživatel 27.10.2026: „vzadu nechat zálohu, co může blitznout soupeře, když nám on
//   sebere míč — jednoho nebo dva, ať pokryjí šířku plochy“; v partii: „první všechny zadní hráče až na jednoho
//   poslat blíž k míči dopředu“). Vzadu = 2+ sloupce za nosičem, mimo zóny soupeře. Řada y je pokrytá, když
//   na pole (sloupec nosiče, y) záloha příští tah dojde blitzem (pohyb + 1). Šířka = řady 1–13 (0 a 14 jsou
//   u postranní čáry). Co už vzadu stojí a v tahu hrálo, nebo je zálohou z dřívějška v tahu, pokrývá napřed.
//   Chybí-li pokrytí, zůstane vzadu jeden ze zaostalců (nejlépe pokrývající pole bez hodu, co nejblíž
//   nosiči); nepokryje-li šířku jeden, zkusí se dvojice. Celkem nejvýš dva. Wild Animal smí zálohou zůstat
//   jen na místě (přesun během tahu klece ho stojí hod).
namespace {
constexpr int kBackupRowLo = 1, kBackupRowHi = 13;
struct BackupSpot { const Player* p; Position sq; int far; int behindCols; int moved; };
int uncoveredRows(const std::vector<std::pair<Position, int>>& guards, Position cp) {
    int n = 0;
    for (int y = kBackupRowLo; y <= kBackupRowHi; ++y) {
        const Position t{cp.x, static_cast<int8_t>(y)};
        if (std::none_of(guards.begin(), guards.end(), [&](const auto& g) {
                return static_cast<int>(g.first.distanceTo(t)) <= g.second + 1; })) ++n;
    }
    return n;
}
}  // namespace

static std::vector<Macro> planBackups(const GameState& state, const Player& carrier, const std::vector<int>& busy,
                                      std::vector<Position>& taken, std::vector<int>& backups) {
    const TeamSide side = carrier.teamSide;
    const int dx = (side == TeamSide::HOME) ? 1 : -1;
    const Position cp = carrier.position;
    auto isBusy = [&](int id) { return std::find(busy.begin(), busy.end(), id) != busy.end(); };
    auto isBackup = [&](int id) { return std::find(backups.begin(), backups.end(), id) != backups.end(); };
    auto behindFree = [&](const Player& p, Position sq) {
        return (cp.x - sq.x) * dx >= 2 && countTacklezones(state, sq, side, p.id) == 0;
    };
    std::vector<std::pair<Position, int>> guards;            // kdo už vzadu kryje: pole, pohyb
    std::vector<BackupSpot> spots;
    state.forEachOnPitch(side, [&](const Player& p) {
        if (p.id == carrier.id || p.state != PlayerState::STANDING || isBusy(p.id)) return;
        if (!behindFree(p, p.position)) return;
        if (isBackup(p.id) || !freeToAct(p)) { guards.push_back({p.position, p.stats.movement}); return; }
        const bool mayMove = cageMayMove(p);
        const int budget = mayMove ? p.movementRemaining : 0;
        for (int x = p.position.x - budget; x <= p.position.x + budget; ++x) {
            for (int y = p.position.y - budget; y <= p.position.y + budget; ++y) {
                const Position sq{static_cast<int8_t>(x), static_cast<int8_t>(y)};
                if (!sq.isOnPitch() || !behindFree(p, sq)) continue;
                if (sq != p.position) {
                    if (state.getPlayerAtPosition(sq)) continue;
                    if (std::find(taken.begin(), taken.end(), sq) != taken.end()) continue;
                    if (pathFailProb(state, p, sq, budget, Position{-1, -1}) != 0.0) continue;
                }
                spots.push_back({&p, sq, std::max(0, static_cast<int>(sq.distanceTo(cp)) - static_cast<int>(p.stats.movement)),
                                 (cp.x - x) * dx, static_cast<int>(sq.distanceTo(p.position))});
            }
        }
    });
    // na hráče a řadu jen nejlepší pole (blíž nosiči, méně chůze) — dvojice se pak hledá z desítek polí, ne stovek
    std::sort(spots.begin(), spots.end(), [](const BackupSpot& a, const BackupSpot& b) {
        return std::make_tuple(a.p->id, a.sq.y, a.far, a.behindCols, a.moved) <
               std::make_tuple(b.p->id, b.sq.y, b.far, b.behindCols, b.moved);
    });
    spots.erase(std::unique(spots.begin(), spots.end(), [](const BackupSpot& a, const BackupSpot& b) {
                    return a.p == b.p && a.sq.y == b.sq.y; }), spots.end());
    const int base = uncoveredRows(guards, cp);
    // „jednoho nebo dva“: místo zabere jen ten, kdo kryje řadu, kterou jiný už vzadu nekryje (review 2, nález 4 —
    //   dva, kteří hráli na stejném křídle, nesmí zablokovat zálohu na druhé křídlo)
    int needed = 0;
    for (size_t i = 0; i < guards.size(); ++i) {
        auto rest = guards;
        rest.erase(rest.begin() + static_cast<long>(i));
        if (uncoveredRows(rest, cp) > base) ++needed;
    }
    const int slots = 2 - needed;
    if (slots <= 0 || base == 0 || spots.empty()) return {};
    using Key = std::tuple<int, int, int, int, int>;
    auto keyOf = [&](std::initializer_list<const BackupSpot*> ss) {
        auto g = guards;
        int far = 0, cols = 0, moved = 0, ma = 0;
        for (const BackupSpot* s : ss) {
            g.push_back({s->sq, s->p->stats.movement});
            far += s->far; cols += s->behindCols; moved += s->moved; ma -= s->p->stats.movement;
        }
        return Key{uncoveredRows(g, cp), far, cols, moved, ma};
    };
    std::vector<const BackupSpot*> best;
    Key bestKey{INT_MAX, 0, 0, 0, 0};
    for (const BackupSpot& s : spots) {
        const Key k = keyOf({&s});
        if (k < bestKey) { bestKey = k; best = {&s}; }
    }
    if (std::get<0>(bestKey) > 0 && slots >= 2) {                // jeden šířku nepokryje ⇒ dvojice
        // druhý zůstane vzadu, JEN když pokryje víc řad („všechny zadní až na jednoho dopředu“; review 2, M-1)
        std::vector<const BackupSpot*> pair;
        Key pairKey{INT_MAX, 0, 0, 0, 0};
        for (size_t i = 0; i < spots.size(); ++i)
            for (size_t j = i + 1; j < spots.size(); ++j) {
                if (spots[i].p == spots[j].p || spots[i].sq == spots[j].sq) continue;
                const Key k = keyOf({&spots[i], &spots[j]});
                if (k < pairKey) { pairKey = k; pair = {&spots[i], &spots[j]}; }
            }
        if (std::get<0>(pairKey) < std::get<0>(bestKey)) { bestKey = pairKey; best = pair; }
    }
    if (std::get<0>(bestKey) >= base) return {};                 // nic nepřidá
    std::vector<Macro> out;
    for (const BackupSpot* s : best) {
        backups.push_back(s->p->id);
        taken.push_back(s->sq);
        if (s->sq != s->p->position) {
            Macro m{MacroType::REPOSITION, s->p->id, -1, s->sq};
            m.cageManaged = true;
            out.push_back(m);
        }
        if (std::getenv("BB_CAGE_DEBUG"))
            std::fprintf(stderr, "[cage ctl] záloha vzadu %d -> (%d,%d)\n", s->p->id, s->sq.x, s->sq.y);
    }
    return out;
}

// Kolik rohů klec příští tah obsadí bez hodu (cornersWithinReach na desce „začátek příštího tahu“; měřítko pro srovnání
//   před × po přesunu, ne počet rohů). Dvě čísla zvlášť — klec stojí (`here`, kolem `cp`) a klec postoupí o pole
//   (`ahead`); přesun nesmí ubrat ani v jednom (součet by ztrátu u stojící klece schoval ziskem vpředu; review 2.12. č. 5).
//   Projekce: naši hráči bez akcí s pohybem MA; zbytek pohybu z tohoto tahu navíc jen ten, kdo ještě opravdu půjde
//   (`movesNow` — volný zaostalý; připravený, záloha, roh ani podržený P232 ne — review 2.12., nález 1). Kdo stojí
//   v zóně soupeře, roh bez úhybu nedoplní ani nedrží — ani roh, na kterém už stojí (bere se jako ležící: pole zabrané,
//   roh chybí; uživatel 2.12.: roh v zóně soupeře „musel by uhýbat“). Ležící soupeř (ne omráčený) se bere jako stojící:
//   v svém tahu vstane — nejhorší odpověď se čte (N9b/N9c staví hráče vedle ležícího). Postup o pole jen bez hodu: pole
//   vpřed volné (soupeř ani náš ležící/omráčený na něm; náš stojící uhne), nosič MA 1+ a ne v zóně soupeře. Žádné hledání dopředu — jen dosah a cesta.
//   Zjednodušení (stejná před i po, počet jen podhodnotí ⇒ pravidlo spíš pustí): náš ležící hráč zůstane ležet (vstát
//   by mohl), soupeř bez zón (Bone-head…) je nezíská zpět, kdo `movesNow` nesplní, zbytek pohybu nedostane (zaostalý
//   vedle nosiče — `eligible` N24 ho vylučuje, ač zaostalcem jde).
struct NextTurnCorners { int here = 0, ahead = 0; };
static bool fewerCorners(const NextTurnCorners& a, const NextTurnCorners& b) { return a.here < b.here || a.ahead < b.ahead; }

static NextTurnCorners nextTurnCorners(const GameState& board, int carrierId, Position cp,
                                       const std::function<bool(const Player&)>& movesNow) {
    GameState proj = board.clone();
    const TeamSide side = proj.getPlayer(carrierId).teamSide;
    std::vector<int> ids;
    proj.forEachOnPitch(side, [&](const Player& p) {
        if (p.id != carrierId) ids.push_back(p.id);
    });
    std::vector<int> prone;
    proj.forEachOnPitch(opponent(side), [&](const Player& o) {
        if (o.state == PlayerState::PRONE) prone.push_back(o.id);
    });
    for (int id : prone) proj.getPlayer(id).state = PlayerState::STANDING;
    for (int id : ids) {
        Player& p = proj.getPlayer(id);
        const int left = movesNow(p) ? p.movementRemaining : 0;
        if (p.state == PlayerState::STANDING && countTacklezones(proj, p.position, side, p.id) > 0)
            p.state = PlayerState::PRONE;
        p.hasMoved = false;
        p.hasActed = false;
        p.movementRemaining = static_cast<decltype(p.movementRemaining)>(left + p.stats.movement);
    }
    const Player& c = proj.getPlayer(carrierId);
    const Position ahead{static_cast<int8_t>(cp.x + (side == TeamSide::HOME ? 1 : -1)), cp.y};
    const Player* onAhead = ahead.isOnPitch() ? proj.getPlayerAtPosition(ahead) : nullptr;
    const bool aheadFree = !onAhead || (onAhead->teamSide == side && onAhead->state == PlayerState::STANDING);   // náš stojící uhne
    const bool canAdvance = ahead.isOnPitch() && aheadFree && c.stats.movement >= 1 &&
                            countTacklezones(proj, cp, side, carrierId) == 0;
    return {cornersWithinReach(proj, c, cp), canAdvance ? cornersWithinReach(proj, c, ahead) : 0};
}

// N9b/N9c (uživatel 2.12.2026: „ano — jsme ve fázi klece — všichni potřební jdou na klec — případný blitz s pomocí, pokud
//   je potřeba — před — ostatní úkoly po pohybu klece“): přesun k ležícímu soupeři (Guard, faulující) se zahodí, když bez
//   něj klec příští tah obsadí bez hodu víc rohů (nextTurnCorners; tento tah už nikdo dál nejde). Kdo zůstane, roh doplní.
//   Hladově v pořadí přesunů; základ se po přijatém přesunu posune (může i vzrůst — další se měří proti němu).
static const std::function<bool(const Player&)> kNoneMoves = [](const Player&) { return false; };   // tento tah už nikdo

static void dropCornerCostingMoves(const GameState& after, int carrierId, std::vector<Macro>& moves) {
    const Position cp = after.getPlayer(carrierId).position;
    const auto& noneMoves = kNoneMoves;
    GameState b = after.clone();
    NextTurnCorners base = nextTurnCorners(b, carrierId, cp, noneMoves);
    std::vector<Macro> kept;
    for (const Macro& m : moves) {
        if (m.type != MacroType::REPOSITION) { kept.push_back(m); continue; }
        Player& p = b.getPlayer(m.playerId);
        const Position home = p.position;
        p.position = m.targetPos;
        const NextTurnCorners corners = nextTurnCorners(b, carrierId, cp, noneMoves);
        if (fewerCorners(corners, base)) {
            p.position = home;
            if (std::getenv("BB_CAGE_DEBUG"))
                std::fprintf(stderr, "[cage ctl] N9 #%d zůstává: potřebný na roh příštího tahu\n", m.playerId);
            continue;
        }
        base = corners;
        kept.push_back(m);
    }
    moves = std::move(kept);
}

// Markovači (P179 výběh, N24 postup klece): soupeři, kteří příští tah dojdou k nosiči a ještě nikým markovaní nejsou,
//   dostanou souseda — volného hráče `mayMark`, bez hodu, nejlépe na pole mezi soupeřem a nosičem.
//   `byDanger`: pořadí od nejnebezpečnějšího (sortByCarrierDanger; N24 vypnuto = vzdálenost), jinak podle vzdálenosti.
//   `cage` (N24 při postupu klece): na pole vedle nosiče nikdo (klec = rohy a prázdno); soupeř, který ránu na nosiče
//   dát nemůže (nebezpečnost 0), se nemarkuje; deska se po každém
//   markovači posune (cesty dalších a „už markovaný“ se čtou na ní); markovač, který by zvedl hrozbu na nosiče, se
//   nebere (týž práh jako P232 — dropThreatRaisingMoves) a zkusí se další. Rezerva rohů (uživatel 2.12.2026 „1 ano“ k
//   „N24 smí označovat jen hráči, kteří nebudou potřeba na rohy klece v příštím tahu“; ab18: markovač zůstal v zóně
//   soupeře a příští tah roh nedoplnil): markovač, bez kterého klec příští tah obsadí méně rohů (nextTurnCorners), se
//   nebere a jde jako zaostalý za klecí. Bez `cage` dosavadní P179 (výběh).
//   `blocked` = pole slíbená jiným (záloha, připravený).
std::vector<Macro> markThreats(const GameState& board, const Player& carrier,
                               const std::function<bool(const Player&)>& mayMark, bool byDanger, bool cage,
                               const std::vector<Position>& blocked) {
    const TeamSide side = carrier.teamSide;
    const Position cp = carrier.position;
    GameState b = board.clone();
    std::vector<int> threats;
    // jen stojící: ležícího u nosiče / u rohu řeší N9b/N9c (Guardy kolem, faul) — volné hráče jim N24 nebere (make check 2.12.)
    b.forEachOnPitch(opponent(side), [&](const Player& o) {
        if (o.state != PlayerState::STANDING) return;
        if (countTacklezones(b, o.position, o.teamSide) > 0) return;  // už markovaný
        if (o.position.distanceTo(cp) - 1 > blitzReachOf(o)) return;
        threats.push_back(o.id);
    });
    if (byDanger) {
        sortByCarrierDanger(b, b.getPlayer(carrier.id), threats, /*dropHarmless=*/cage);
    } else {
        std::sort(threats.begin(), threats.end(), [&](int a, int c) {
            return b.getPlayer(a).position.distanceTo(cp) < b.getPlayer(c).position.distanceTo(cp);
        });
    }
    const bool vet = cage && extraFeatureOn(kP232KeepThreat);
    const double base = vet ? blitzThreat(b, b.getPlayer(carrier.id)) : 0.0;
    NextTurnCorners cornersBase = cage ? nextTurnCorners(b, carrier.id, cp, mayMark) : NextTurnCorners{};
    std::vector<Macro> out;
    std::vector<int> usedMarkers;
    std::vector<Position> usedSquares = blocked;
    const bool toward = cageFeatureOn(kFeatMarkerToward);
    for (int oid : threats) {
        std::vector<int> neededHere;   // rezerva rohů: potřebný na roh z pole v zóně tohoto soupeře je potřebný z každého
        const Player& o = b.getPlayer(oid);
        if (cage && countTacklezones(b, o.position, o.teamSide) > 0) continue;  // pokryl ho dřívější markovač
        // ⭐ P179 (uživatel 08.10.2026: „vypustíme nosiče dopředu a zkusíme dát souseda všem
        //   protihráčům, co by na něj dosáhli — nejlépe ve směru k nosiči, ať zavazí co nejvíce“).
        //   Napřed pole NEJBLÍŽ NOSIČI (mezi soupeřem a nosičem), při shodě to, kam je to nejblíž.
        struct Cand { std::pair<int, int> key; int id; Position sq; };
        std::vector<Cand> cands;
        b.forEachOnPitch(side, [&](const Player& m) {
            if (m.id == carrier.id || !mayMark(m)) return;
            if (std::find(usedMarkers.begin(), usedMarkers.end(), m.id) != usedMarkers.end()) return;
            for (const Position& sq : o.position.getAdjacent()) {
                if (!sq.isOnPitch() || b.getPlayerAtPosition(sq)) continue;
                if (cage && sq.distanceTo(cp) <= 1) continue;
                if (std::find(usedSquares.begin(), usedSquares.end(), sq) != usedSquares.end()) continue;
                if (pathFailProb(b, m, sq, m.movementRemaining, Position{-1, -1}) != 0.0) continue;
                const int steps = pathStepsToward(b, m, sq, m.movementRemaining, Position{-1, -1});
                if (steps >= 0) cands.push_back({{toward ? sq.distanceTo(cp) : 0, steps}, m.id, sq});
            }
        });
        // první s nejmenším klíčem (jako dřív: při shodě ten, koho forEachOnPitch potkal dřív)
        std::stable_sort(cands.begin(), cands.end(), [](const Cand& x, const Cand& y) { return x.key < y.key; });
        for (const Cand& c : cands) {
            if (std::find(neededHere.begin(), neededHere.end(), c.id) != neededHere.end()) continue;
            if (vet) {
                Player& mp = b.getPlayer(c.id);
                const Position home = mp.position;
                mp.position = c.sq;
                const double t = blitzThreat(b, b.getPlayer(carrier.id), base + 0.02);
                mp.position = home;
                if (t > base + 0.01) continue;                        // P232: hrozba by vzrostla ⇒ jiný markovač / pole
            }
            NextTurnCorners corners;
            if (cage) {                                               // rezerva rohů: potřebný na roh příštího tahu
                Player& mp = b.getPlayer(c.id);
                const Position home = mp.position;
                const bool moved = mp.hasMoved;
                mp.position = c.sq;                                   // jako po přijetí (níže): na poli, už táhl
                mp.hasMoved = true;
                corners = nextTurnCorners(b, carrier.id, cp, mayMark);
                mp.position = home;
                mp.hasMoved = moved;
                if (fewerCorners(corners, cornersBase)) {
                    // v zóně soupeře ho projekce položí z každého pole u něj; soupeř bez zón (Bone-head) — jen toto pole
                    if (countTacklezones(b, c.sq, side, c.id) > 0) neededHere.push_back(c.id);
                    continue;
                }
            }
            Macro mark{MacroType::REPOSITION, c.id, -1, c.sq};
            mark.cageManaged = true;   // markování je bez hodu, žádné GFI navrch
            out.push_back(mark);
            usedMarkers.push_back(c.id);
            usedSquares.push_back(c.sq);
            if (cage) {
                Player& mp = b.getPlayer(c.id);
                mp.position = c.sq;
                mp.hasMoved = true;
                cornersBase = corners;                                // deska je teď ta změřená ⇒ nový základ
            }
            break;
        }
    }
    return out;
}

// ⭐ P342 (uživatel 5.12.2026: „N24 je bonus — projekci slaď s tím, co se děje pak — ať dojdou i do plánu i do realizace
//   — žádný složitý výpočet“; „1 ano“). markThreats vybírá s projekcí, ve které zaostalci ještě dojdou (zbytek pohybu,
//   `mayMark`); P232 pak některého podrží a roh příštího tahu chybí. Proto po P232 jednou: skutečná deska po tahu, už
//   nikdo nejde (kNoneMoves) — markovač na svém poli × markovač na poli zaostalce. Ubere-li markovač rohy (stojící klec
//   nebo postup o pole, fewerCorners), stáhne se (planLaggards).
bool markerCostsCorners(const GameState& after, int carrierId, int markerId, Position laggardSq) {
    const Position cp = after.getPlayer(carrierId).position;
    GameState asLaggard = after.clone();
    asLaggard.getPlayer(markerId).position = laggardSq;
    return fewerCorners(nextTurnCorners(after, carrierId, cp, kNoneMoves),
                        nextTurnCorners(asLaggard, carrierId, cp, kNoneMoves));
}

// P342 krok (review 8.12.2026, nálezy 1–4: dřív se zkoušel jen poslední markovač, pole zaostalce i jeho cesta se počítaly
//   na desce před tahem, P232 kontroloval jen jeho přesun proti desce, kde markovač už chyběl — hrozba na nosiče tak
//   mohla vzrůst nad mez P232 — a když P232 přesun zaostalce vyřadil, markovač zůstal stát na startu: ani markování,
//   ani roh). Teď: markovači od posledního; deska `rest` = celá fronta i `late` bez tohoto markovače (stojí na startu),
//   na ní pole zaostalce a cesta k němu (přesun jde na konec fronty, ostatní už stojí). Stáhne se, jen když (a) jako
//   zaostalý klec příští tah obsadí víc rohů (markerCostsCorners) a (b) hrozba na nosiče na konci tahu bez markování
//   nepřekročí mez P232 (hrozba teď + 0,01). Jinak markuje dál. Nejvýš jeden, jednou (uživatel: „žádný složitý výpočet“).
int withdrawCostlyMarker(const GameState& state, std::vector<Macro>& queue, size_t from, const std::vector<int>& markers,
                         const std::vector<Macro>& late, const std::vector<Position>& taken) {
    if (!state.ball.isHeld || state.ball.carrierId <= 0) return -1;
    const int cid = state.ball.carrierId;
    const Position cp = state.getPlayer(cid).position;
    const bool p232 = extraFeatureOn(kP232KeepThreat);
    const double base = p232 ? blitzThreat(state, state.getPlayer(cid)) : 0.0;
    for (size_t i = queue.size(); i-- > from;) {
        const Macro mk = queue[i];
        if (mk.type != MacroType::REPOSITION || std::find(markers.begin(), markers.end(), mk.playerId) == markers.end())
            continue;
        GameState rest = state.clone();
        for (size_t j = 0; j < queue.size(); ++j)
            if (j != i && queue[j].type == MacroType::REPOSITION && queue[j].playerId != cid)
                rest.getPlayer(queue[j].playerId).position = queue[j].targetPos;
        for (const Macro& d : late) rest.getPlayer(d.playerId).position = d.targetPos;
        std::vector<Position> others;
        for (const Position& t : taken)
            if (t != mk.targetPos) others.push_back(t);
        const Position lag = laggardSquare(rest, rest.getPlayer(mk.playerId), cp, others);
        GameState after = rest.clone();
        after.getPlayer(mk.playerId).position = mk.targetPos;
        if (!markerCostsCorners(after, cid, mk.playerId, lag)) continue;
        rest.getPlayer(mk.playerId).position = lag;
        if (p232) {
            const double t = blitzThreat(rest, rest.getPlayer(cid), base + 0.02);
            if (t > base + 0.01) {
                if (std::getenv("BB_CAGE_DEBUG"))
                    std::fprintf(stderr, "[cage ctl] P342 markovač %d zůstane: bez markování hrozba na nosiče %.2f -> %.2f\n",
                                 mk.playerId, base, t);
                continue;
            }
        }
        queue.erase(queue.begin() + static_cast<long>(i));
        if (lag != state.getPlayer(mk.playerId).position) {
            Macro m{MacroType::REPOSITION, mk.playerId, -1, lag};
            m.cageManaged = true;
            queue.push_back(m);
        }
        if (std::getenv("BB_CAGE_DEBUG"))
            std::fprintf(stderr, "[cage ctl] P342 markovač %d stažen: jako zaostalý (%d,%d) klec příští tah víc rohů\n",
                         mk.playerId, lag.x, lag.y);
        return mk.playerId;
    }
    return -1;
}

// ⭐ P154 (c) (uživatel 07.10.2026: „držet zbytek týmu u klece — respektive PŘED klecí — ať se
//   nosič může přesunout dopředu do nové klece — pak co nejdříve dořešit pohyb zaostalců co
//   nejvíce dopředu“). Po tahu klece: kdo stojí volně a zůstal víc než pole za nosičem, jde bez
//   hodu dopředu — nejvýš tři sloupce před nosiče (z hráčů před nosičem se příští tah staví nová
//   klec), ne do kontaktu, a co nejblíž spoluhráči („vedle sebe nebo o jedno“ = těžší blok).
void CageController::planLaggards(const GameState& state) {
    stage_ = Stage::DONE;
    if (!ourBall(state)) return;
    const size_t ownFrom = queue_.size();    // přesuny tohoto kroku (P232 je kontroluje od tohoto místa)
    const Player& carrier = state.getPlayer(state.ball.carrierId);
    const TeamSide side = carrier.teamSide;
    const Position cp = carrier.position;
    std::vector<Position> taken;
    for (const Macro& d : deferredGfi_) taken.push_back(d.targetPos);   // P230: roh přes GFI přijde na konec
    // ⭐⭐ P180 — PŘIPRAVENÝ HRÁČ (uživatel 08.10.2026: „nosič doběhne, případně předá nebo hodí někomu
    //   nachystanému dát TD“; „pokud hráč dojde se chystat a nedojde tvořit roh — má se jít
    //   chystat“). Po tahu klece se JEDEN volný hráč (rohem není — rohy už odehrály) postaví na
    //   pole, ze kterého příští tah dojde do zóny bez hodu, kam k němu nosič příští tah dojde
    //   předat, a kde na něj soupeř nedosáhne dobrou ranou. Jen z pohybu, obratnosti a desky —
    //   žádné pravidlo podle rasy; pomalému týmu takové pole většinou nevyjde. Stojí-li už na
    //   takovém poli, zůstane. Jen když nosič sám příští tah do zóny nedojde.
    // Review 08.10. (M3, M4): chystá se nejvýš JEDEN hráč za tah (dostavba po zvednutí míče volá
    // tento krok podruhé) a nikdy ten, kdo ještě může dostavět roh — rohy mají přednost.
    std::vector<int> neededForCorners;
    for (const auto& [id, slot] : cornersComing(state, carrier, cp)) {
        (void)slot;
        neededForCorners.push_back(id);
    }
    if (readyMates_.empty() && cageFeatureOn(kFeatReadyMate) &&
        distToEndzone(cp, side) > static_cast<int>(carrier.stats.movement)) {
        // P180 (9), uživatel 16.10.2026: „preferujeme ne, ale zahrnujeme i ano“ ⇒ první klíč = potřebuje
        //   příjemce na doběh do zóny GFI (0 / 1): pole s GFI se zkusí, až když žádné bez hodu neprojde.
        // P216: první klíč = stupeň rizika nejhorší odpovědi (obstoupení); stupeň 2 (4+ a hůř) jen v záloze níže.
        const bool surround = cageFeatureOn(kFeatReadySurround);
        struct Cand { int id; Position sq; std::tuple<int, int, int, int, int, int> key; };
        std::vector<Cand> cands;
        state.forEachOnPitch(side, [&](const Player& p) {
            if (p.id == carrier.id || !cageMayMove(p) || p.hasSkill(SkillName::NoHands)) return;
            if (std::find(backups_.begin(), backups_.end(), p.id) != backups_.end()) return;   // P230 záloha vzadu
            if (countTacklezones(state, p.position, side, p.id) > 0) return;
            if (std::find(neededForCorners.begin(), neededForCorners.end(), p.id) != neededForCorners.end()) return;   // roh (stojí, nebo ho dostaví)
            // P180 (7): „kdo netvoří klec a neblitzují“ — kdo už má v tahu klece jinou akci (blitz, rána, roh), se nechystá
            if (std::any_of(queue_.begin(), queue_.end(), [&](const Macro& q) { return q.playerId == p.id; })) return;
            const int target = calculateCatchTarget(state, p, 1);
            double pc = (7 - target) / 6.0;
            if (p.hasSkill(SkillName::Catch)) pc = 1.0 - (1.0 - pc) * (1.0 - pc);
            const int budget = p.movementRemaining;
            for (int x = p.position.x - budget; x <= p.position.x + budget; ++x) {
                for (int y = std::max(2, p.position.y - budget); y <= std::min(12, p.position.y + budget); ++y) {
                    const Position sq{static_cast<int8_t>(x), static_cast<int8_t>(y)};
                    if (!sq.isOnPitch()) continue;
                    const int toEz = distToEndzone(sq, side);
                    const int gfiNeed = toEz > static_cast<int>(p.stats.movement) ? 1 : 0;
                    if ((gfiNeed && !cageFeatureOn(kFeatReadyMateGfi)) ||
                        toEz > static_cast<int>(p.stats.movement) + maxGfiSquares(p) || toEz < 1) continue;
                    if (sq.distanceTo(cp) - 1 > static_cast<int>(carrier.stats.movement) || sq.distanceTo(cp) < 2) continue;
                    if (sq != p.position) {
                        if (state.getPlayerAtPosition(sq)) continue;
                        if (pathFailProb(state, p, sq, budget, Position{-1, -1}) != 0.0) continue;
                    }
                    if (countTacklezones(state, sq, side, p.id) > 0) continue;
                    int tier = 0;
                    double chance = pc;
                    if (surround) {
                        chance = readyMateChance(state, p, sq, side);
                        tier = riskTier(1.0 - chance);
                    }
                    // Animosity (ř. 7796-7811): na 1 předávka nebude — pořadí ji započte, stupeň rizika ne (míč zůstane
                    // nosiči, ztráta to není)
                    chance *= animosityGiveChance(carrier, p);
                    cands.push_back({p.id, sq, {tier, gfiNeed, threatsTo(state, sq, side), -static_cast<int>(chance * 100.0),
                                                static_cast<int>(sq.distanceTo(cp)), static_cast<int>(sq.distanceTo(p.position))}});
                }
            }
        });
        std::sort(cands.begin(), cands.end(), [](const Cand& a, const Cand& b) { return a.key < b.key; });
        // P180 (7), uživatel 16.10.2026: „u elfů všichni, kdo netvoří klec a neblitzují a dojdou — postaví
        //   se o dvě od sebe, ať obránce nemůže markovat dva jedním svým“; „platí pro agilní spíše než
        //   rychlé“ ⇒ víc připravených jen AG 4+ (první může být kdokoli); mezi nimi aspoň 3 pole, aby
        //   žádné pole nesousedilo s dvěma (jinak by jeden obránce uprostřed markoval oba).
        const bool multi = cageFeatureOn(kFeatReadyMany);
        int tried = 0;
        for (const Cand& c : cands) {
            if (++tried > 24) break;                                  // zkouška hrozby je drahá
            if (std::find(readyMates_.begin(), readyMates_.end(), c.id) != readyMates_.end()) continue;
            if (std::get<0>(c.key) > 1) continue;                    // obklíčený jen v záloze níže
            if (!readyMates_.empty()) {
                if (!multi || state.getPlayer(c.id).stats.agility < 4) continue;
                bool tooClose = false;
                for (int r : readyMates_)
                    for (const Macro& q : queue_)
                        if (q.playerId == r && q.type == MacroType::REPOSITION && q.targetPos.distanceTo(c.sq) < 3) tooClose = true;
                for (int r : readyMates_)
                    if (state.getPlayer(r).position.distanceTo(c.sq) < 3 &&
                        std::none_of(queue_.begin(), queue_.end(), [&](const Macro& q) { return q.playerId == r; })) tooClose = true;
                if (tooClose || std::find(taken.begin(), taken.end(), c.sq) != taken.end()) continue;
            }
            GameState proj = state.clone();
            Player& pp = proj.getPlayer(c.id);
            pp.position = c.sq;
            if (blitzThreat(proj, pp, kSafeBlitzThreat) > kSafeBlitzThreat) continue;
            readyMates_.push_back(c.id);
            if (c.sq != state.getPlayer(c.id).position) {
                Macro m{MacroType::REPOSITION, c.id, -1, c.sq};
                m.cageManaged = true;
                queue_.push_back(m);
            }
            taken.push_back(c.sq);
            if (std::getenv("BB_CAGE_DEBUG")) {
                std::fprintf(stderr, "[cage ctl] připravený hráč %d -> (%d,%d)\n", c.id, c.sq.x, c.sq.y);
            }
            if (!multi) break;                                        // další už jen agilní (výše)
        }
        // ⭐ P216 záloha (uživatel 18.10.: „blitz je jeden a připravených může být více … když nejde nachystat
        //   tak ať jednoho blitznou a další obklíčí — tak je stejně chystej“; „když bude více hráčů volných se
        //   nachystat — tak může být“): žádné pole neprošlo ⇒ chystají se VŠICHNI volní, kdo dojdou, i přes
        //   hrozbu rány a obklíčení; mezi každými dvěma aspoň dvě pole („ať žádné dva nechytí jeden oponent —
        //   např. Rat Ogre s Prehensile Tail nebo Spawn s Tentacles“).
        if (readyMates_.empty() && extraFeatureOn(kP216ReadyAnyway)) {
            for (const Cand& c : cands) {
                if (std::find(readyMates_.begin(), readyMates_.end(), c.id) != readyMates_.end()) continue;
                if (std::any_of(taken.begin(), taken.end(), [&](const Position& t) { return t.distanceTo(c.sq) < 3; })) continue;
                readyMates_.push_back(c.id);
                if (c.sq != state.getPlayer(c.id).position) {
                    Macro m{MacroType::REPOSITION, c.id, -1, c.sq};
                    m.cageManaged = true;
                    queue_.push_back(m);
                }
                taken.push_back(c.sq);
                if (std::getenv("BB_CAGE_DEBUG"))
                    std::fprintf(stderr, "[cage ctl] připravený hráč (záloha) %d -> (%d,%d)\n", c.id, c.sq.x, c.sq.y);
            }
        }
    }
    // P230 záloha vzadu: vybere se napřed (pole do `taken`), přesune se až po zaostalcích
    //   („první všechny zadní hráče až na jednoho poslat blíž k míči dopředu“)
    std::vector<Macro> backupMoves;
    if (extraFeatureOn(kP230Backup)) {
        std::vector<int> busy = readyMates_;
        busy.insert(busy.end(), neededForCorners.begin(), neededForCorners.end());
        for (const Macro& q : deferredGfi_) busy.push_back(q.playerId);
        backupMoves = planBackups(state, carrier, busy, taken, backups_);
    }
    const size_t laggardsFrom = queue_.size();
    // ⭐ N24 (uživatel 2.12.2026: „3 ano vždy“ — při každém postupu klece, i ve fázi 3, volní hráči označí soupeře,
    //   „co mají nejvyšší možnost sebrat nám míč“; N10 29.11.: „markovač má přednost před zaostalcem, který by šel vpřed
    //   za klecí“, „když někdo zbyde“). Pořadí: rohy (plán klece) → připravený (P180) → záloha vzadu (P230) → markovači
    //   od nejnebezpečnějšího soupeře → zbytek jde za klecí. Markovač není roh ani na pole vedle nosiče (klec = rohy a
    //   prázdno), jde bez hodu; P232 ho hlídá už při výběru (markThreats) a znovu níže spolu se zaostalci. Markuje jen ten,
    //   koho klec příští tah na roh nepotřebuje (rezerva rohů v markThreats).
    std::vector<int> markers;
    if (extraFeatureOn(kN24MarkOnAdvance)) {
        std::vector<int> used;
        GameState board = boardAfterQueue(state, carrier.id, used);
        // zálohy už na svých polích: jejich přesun může přijít i před markovače (přeřazení níže) — cesty markovačů kolem nich
        for (const Macro& bm : backupMoves) board.getPlayer(bm.playerId).position = bm.targetPos;
        auto listedId = [](const std::vector<int>& v, int id) { return std::find(v.begin(), v.end(), id) != v.end(); };
        auto eligible = [&](const Player& m) {
            return m.position.distanceTo(cp) > 1 && !listedId(used, m.id) && !listedId(readyMates_, m.id) &&
                   !listedId(backups_, m.id) && !listedId(neededForCorners, m.id) && !listedId(threatHeld_, m.id) &&
                   cageMayMove(m);
        };
        const std::vector<Macro> marks = markThreats(board, board.getPlayer(carrier.id), eligible, /*byDanger=*/true,
                                                     /*cage=*/true, taken);
        for (const Macro& m : marks) {
            queue_.push_back(m);
            taken.push_back(m.targetPos);
            markers.push_back(m.playerId);
        }
        if (!marks.empty() && std::getenv("BB_CAGE_DEBUG"))
            std::fprintf(stderr, "[cage ctl] N24 %zu markovačů\n", marks.size());
    }
    state.forEachOnPitch(side, [&](const Player& p) {
        if (p.id == carrier.id || !cageMayMove(p) || std::find(markers.begin(), markers.end(), p.id) != markers.end() ||
            std::find(readyMates_.begin(), readyMates_.end(), p.id) != readyMates_.end() ||
            std::find(backups_.begin(), backups_.end(), p.id) != backups_.end()) return;
        const Position best = laggardSquare(state, p, cp, taken);
        if (best == p.position) return;
        Macro m{MacroType::REPOSITION, p.id, -1, best};
        m.cageManaged = true;                                              // bez GFI navrch
        queue_.push_back(m);
        taken.push_back(best);
    });
    // cesta zálohy se počítala před zaostalci — kdo ji teď zatarasí, pošle zálohu před sebe (review 2, nález 6)
    if (!backupMoves.empty()) {
        GameState sim = state.clone();
        for (size_t i = laggardsFrom; i < queue_.size(); ++i) {
            const Macro& q = queue_[i];
            if (q.type == MacroType::REPOSITION) sim.getPlayer(q.playerId).position = q.targetPos;
        }
        for (const Macro& b : backupMoves) {
            const Player& bp = state.getPlayer(b.playerId);
            if (pathFailProb(sim, bp, b.targetPos, bp.movementRemaining, Position{-1, -1}) == 0.0)
                queue_.push_back(b);
            else
                queue_.insert(queue_.begin() + static_cast<long>(laggardsFrom), b);
        }
    }
    // P232: jedno místo pro připravené hráče, zaostalce i zálohy (od začátku fronty tohoto kroku), v pořadí fronty
    {
        const size_t before = threatHeld_.size();
        dropThreatRaisingMoves(state, queue_, ownFrom, backups_, threatHeld_);
        for (size_t k = before; k < threatHeld_.size(); ++k)    // vyřazený připravený hráč už připravený není
            readyMates_.erase(std::remove(readyMates_.begin(), readyMates_.end(), threatHeld_[k]), readyMates_.end());
    }
    // ⭐ P342: projekce markovačů = realizace — po P232 jednou skutečná deska (i roh přes GFI na svém poli, jak ho plán
    //   počítá); poslední markovač, bez kterého klec příští tah obsadí víc rohů, se stáhne a jde jako zaostalý (P232
    //   hlídá i jeho přesun). Jen jeden, jednou — žádné další kolo (uživatel: „žádný složitý výpočet“).
    if (!markers.empty()) withdrawCostlyMarker(state, queue_, ownFrom, markers, deferredGfi_, taken);
    // P230: roh přes GFI až úplně na konec tahu — nepovede-li se, nepřijdeme o nic dalšího (review 27.10.)
    queue_.insert(queue_.end(), deferredGfi_.begin(), deferredGfi_.end());
    deferredGfi_.clear();
}



void CageController::planMarkers(const GameState& state) {
    stage_ = Stage::DONE;
    if (!ourBall(state)) return;
    const Player& carrier = state.getPlayer(state.ball.carrierId);
    // výběh: s N24 jen pořadí od nejnebezpečnějšího; pravidla klece (ne vedle nosiče…) tu neplatí — klec už není
    const std::vector<Macro> marks = markThreats(state, carrier, [](const Player& m) { return cageMayMove(m); },
                                                 extraFeatureOn(kN24MarkOnAdvance), /*cage=*/false);
    queue_.insert(queue_.end(), marks.begin(), marks.end());
}


// N9b/N9c společné: nejbližší volné pole vedle ležícího na `tp`, kam hráč na desce `b` dojde bez hodu (mimo `taken`);
//   0 = už stojí vedle, −1 = nikam. Pole vedle nosiče (`cp`) ne: klec jsou jen rohy a prázdno (uživatel 27.11.: „klec vždy
//   jen rohy a prázdno aby nešel chainpush“; review N9c nález 2).
static int reachNextTo(const GameState& b, const Player& p, Position tp, Position cp, const std::vector<Position>& taken,
                       Position& sq) {
    if (p.position.distanceTo(tp) == 1) { sq = p.position; return 0; }
    int best = INT_MAX;
    for (const Position& a : tp.getAdjacent()) {
        if (!a.isOnPitch() || b.getPlayerAtPosition(a) || a.distanceTo(cp) == 1) continue;
        if (std::find(taken.begin(), taken.end(), a) != taken.end()) continue;
        if (pathFailProb(b, p, a, p.movementRemaining, Position{-1, -1}) != 0.0) continue;
        const int steps = pathStepsToward(b, p, a, p.movementRemaining, Position{-1, -1});
        if (steps >= 0 && steps < best) { best = steps; sq = a; }
    }
    return best == INT_MAX ? -1 : best;
}

namespace {
struct PronePick { int id; Position sq; int steps; };
bool bySteps(const PronePick& a, const PronePick& b) { return a.steps < b.steps; }
bool listedId(const std::vector<int>& v, int id) { return std::find(v.begin(), v.end(), id) != v.end(); }
Macro cageMove(int id, Position sq) {
    Macro mv{MacroType::REPOSITION, id, -1, sq};
    mv.cageManaged = true;
    return mv;
}
}  // namespace

// P232 (dropThreatRaisingMoves) mohl vyhodit dřívější přesun — ten hráč zůstal na svém poli. Pozdější přesuny se proto
//   ověří znovu v pořadí na desce z ponechaných: cílové pole volné a cesta bez hodu, jinak přesun padá (review N9c nález 3).
static void keepRollFreeMoves(const GameState& after, std::vector<Macro>& moves) {
    GameState b = after.clone();
    std::vector<Macro> kept;
    for (const Macro& m : moves) {
        const Player& p = b.getPlayer(m.playerId);
        if (b.getPlayerAtPosition(m.targetPos) ||
            pathFailProb(b, p, m.targetPos, p.movementRemaining, Position{-1, -1}) != 0.0) continue;
        b.getPlayer(m.playerId).position = m.targetPos;
        kept.push_back(m);
    }
    moves.swap(kept);
}

// Guardy (seřazené podle kroků) na pole kolem ležícího na `tp`: pole se počítá znovu na desce `b` po dřívějších přesunech
//   (dřívější volbu mohl sebrat jiný); kdo už stojí vedle, asistuje z místa. Přesuny do `moves`, deska `b` se posouvá;
//   `assigned` = kdo u ležícího je (i ten, kdo už stál vedle — k dalšímu ležícímu ho N9c neodvede; review nález 4).
static void placeGuardsAround(GameState& b, const std::vector<PronePick>& guards, Position tp, Position cp,
                              std::vector<Position>& taken, std::vector<Macro>& moves, std::vector<int>& assigned) {
    for (const PronePick& g : guards) {
        if (g.steps == 0) { assigned.push_back(g.id); continue; }
        Position sq{-1, -1};
        if (reachNextTo(b, b.getPlayer(g.id), tp, cp, taken, sq) <= 0) continue;
        assigned.push_back(g.id);
        taken.push_back(sq);
        b.getPlayer(g.id).position = sq;
        moves.push_back(cageMove(g.id, sq));
    }
}

// Deska po přesunech, které fronta řadiče už má (zaostalci, markovači, roh přes GFI) + kdo je už zadaný (fronta, GFI rohu).
GameState CageController::boardAfterQueue(const GameState& state, int carrierId, std::vector<int>& used) const {
    GameState after = state.clone();
    for (const Macro& q : queue_) {
        used.push_back(q.playerId);
        if (q.type == MacroType::REPOSITION && q.playerId != carrierId) after.getPlayer(q.playerId).position = q.targetPos;
    }
    for (const Macro& d : deferredGfi_) used.push_back(d.playerId);
    return after;
}

// Volný hráč pro N9b/N9c: ne nosič, ne roh (i volný zadní roh: klec se kvůli ležícímu nerozbíjí), ne zadaný, ne záloha
//   (P230), ne podržený P232, ne připravený (P180).
bool CageController::freeForProne(const Player& p, const Player& carrier, const std::vector<int>& used) const {
    const bool corner = std::abs(p.position.x - carrier.position.x) == 1 && std::abs(p.position.y - carrier.position.y) == 1;
    return p.id != carrier.id && cageMayMove(p) && !corner && !listedId(used, p.id) && !listedId(backups_, p.id) &&
           !listedId(threatHeld_, p.id) && !listedId(readyMates_, p.id);
}

// N9b (uživatel 29.11.2026: „pokud by měl být ležící u nosiče - zkusit na konci tahu faul ale předtím okolo guardy“):
//   N9a krok klece vedle ležícího soupeře nepustí, ale klec, která stojí (jiná cesta nebyla), u něj zůstat může — vstane
//   a bije bez úhybu. Po zaostalcích (klec) / markovačích (výběh) proto: volní hráči s Guard na volná pole vedle ležícího
//   (asistují faulu i přes cizí zónu a příští tah ubírají jeho ráně kostky), pak faul hráčem, který došel bez hodu a není
//   roh ani nosič. Omráčený se nefauluje (příští tah nevstane). Faul je poslední makro ŘADIČE; zbytek tahu hraje hledání —
//   vyloučení za dvojici je turnover, který ho ukončí dřív (i bez dostavby v beforeEndTurn); riziko uživatel přijal.
//   Review 29.11.: cesty na desce po přesunech fronty; přesuny N9b hlídá P232 (nezvednou hrozbu na nosiče); nebere se
//   hráč, kterého P232 podržel, připravený hráč (P180), záloha (P230) ani roh přes GFI.
// Fáze klece (N9b/N9c po postupu): přesun hráče na `to` by klec příští tah připravil o roh (dropCornerCostingMoves).
//   `base` = nextTurnCorners desky `after` (spočítá se jednou pro všechny kandidáty).
static NextTurnCorners cornersNow(const GameState& after, int carrierId) {
    return nextTurnCorners(after, carrierId, after.getPlayer(carrierId).position, kNoneMoves);
}
static bool moveCostsCorner(const GameState& after, int carrierId, const NextTurnCorners& base, int playerId, Position to) {
    GameState b = after.clone();
    b.getPlayer(playerId).position = to;
    return fewerCorners(nextTurnCorners(b, carrierId, after.getPlayer(carrierId).position, kNoneMoves), base);
}

void CageController::planProneFoul(const GameState& state, bool cagePhase) {
    if (!extraFeatureOn(kN9bProneFoul) || !ourBall(state)) return;
    const Player& carrier = state.getPlayer(state.ball.carrierId);
    const TeamSide side = carrier.teamSide;
    if (state.getTeamState(side).foulUsedThisTurn) return;
    std::vector<int> used;
    const GameState after = boardAfterQueue(state, carrier.id, used);
    // cíl: ležící vedle nosiče, jehož rána po vstání by byla nejsilnější (kostky proti nosiči)
    int targetId = -1, bestDice = INT_MIN;
    after.forEachOnPitch(opponent(side), [&](const Player& o) {
        if (o.state != PlayerState::PRONE || o.position.distanceTo(carrier.position) != 1) return;
        GameState sim = after.clone();
        sim.getPlayer(o.id).state = PlayerState::STANDING;
        const int dice = blockDiceCount(sim, sim.getPlayer(o.id), sim.getPlayer(carrier.id));
        if (dice > bestDice) { bestDice = dice; targetId = o.id; }
    });
    if (targetId < 0) return;
    const Position tp = after.getPlayer(targetId).position;
    std::vector<Position> taken;
    std::vector<PronePick> guards, others;
    after.forEachOnPitch(side, [&](const Player& p) {
        if (!freeForProne(p, carrier, used)) return;
        Position sq{-1, -1};
        const int steps = reachNextTo(after, p, tp, carrier.position, taken, sq);
        if (steps >= 0) (p.hasSkill(SkillName::Guard) ? guards : others).push_back({p.id, sq, steps});
    });
    std::sort(guards.begin(), guards.end(), bySteps);
    std::sort(others.begin(), others.end(), bySteps);
    // fáze klece: potřebný na roh příštího tahu k ležícímu nejde ani jako faulující — faulovat může další (review 2.12. č. 3).
    //   Vzácné: rohy, na které kdo dojde, obsadila klec už při postupu; potřebný vznikne jen změnou desky uprostřed tahu
    //   (rána P233 odtlačí soupeře, jehož zóna hráče držela; zaostalý uvolní cestu). Kdo už stojí vedle (0 kroků), zůstává.
    if (cagePhase) {
        const NextTurnCorners base = cornersNow(after, carrier.id);
        auto needed = [&](const PronePick& pk) { return pk.steps > 0 && moveCostsCorner(after, carrier.id, base, pk.id, pk.sq); };
        guards.erase(std::remove_if(guards.begin(), guards.end(), needed), guards.end());
        others.erase(std::remove_if(others.begin(), others.end(), needed), others.end());
    }
    // faulující: napřed nejbližší hráč bez Guard (Guard asistuje), jinak nejbližší Guard
    PronePick fouler{-1, {-1, -1}, 0};
    if (!others.empty()) fouler = others.front();
    else if (!guards.empty()) { fouler = guards.front(); guards.erase(guards.begin()); }
    if (fouler.id < 0) return;
    taken.push_back(fouler.sq);
    std::vector<Macro> moves;                                         // Guardy, pak faulující — v pořadí provedení
    GameState b = after.clone();
    std::vector<int> assigned;
    placeGuardsAround(b, guards, tp, carrier.position, taken, moves, assigned);
    bool foulOk = true;
    if (fouler.steps > 0) {                                           // cesta faulujícího znovu, až Guardy stojí
        const Player& f = b.getPlayer(fouler.id);
        foulOk = !b.getPlayerAtPosition(fouler.sq) &&
                 pathFailProb(b, f, fouler.sq, f.movementRemaining, Position{-1, -1}) == 0.0;
        if (foulOk) moves.push_back(cageMove(fouler.id, fouler.sq));
    }
    // fáze klece: rohy příštího tahu napřed (i společně — dva přesuny, každý zvlášť bez ztráty), pak P232: přesun N9b
    //   nesmí zvednout hrozbu na nosiče (kdo stojí soupeři v cestě, zůstane); cesty bez hodu se pak ověří znovu v pořadí
    //   (review 2.12. č. 2: zahozený přesun nechá hráče stát na jeho poli, třeba v cestě pozdějšímu)
    //   Společně hladově s faulujícím napřed (faul je cíl N9b, Guardy mu asistují): stojí-li Guard a faulující dohromady roh,
    //   zůstane Guard (review 2.12. II č. 2). Pořadí provedení (Guardy, pak faulující) se nemění.
    if (cagePhase) {
        std::vector<Macro> check;
        for (const Macro& m : moves) if (m.playerId == fouler.id) check.push_back(m);
        for (const Macro& m : moves) if (m.playerId != fouler.id) check.push_back(m);
        dropCornerCostingMoves(after, carrier.id, check);
        std::vector<Macro> kept;
        for (const Macro& m : moves)
            if (std::any_of(check.begin(), check.end(), [&](const Macro& k) { return k.playerId == m.playerId; })) kept.push_back(m);
        moves.swap(kept);
    }
    std::vector<int> held;
    dropThreatRaisingMoves(after, moves, 0, {}, held);
    threatHeld_.insert(threatHeld_.end(), held.begin(), held.end());
    keepRollFreeMoves(after, moves);
    if (listedId(held, fouler.id)) foulOk = false;
    if (fouler.steps > 0 && std::none_of(moves.begin(), moves.end(), [&](const Macro& m) { return m.playerId == fouler.id; }))
        foulOk = false;                                               // přesun faulujícího po P232 neprošel
    queue_.insert(queue_.end(), moves.begin(), moves.end());
    if (!foulOk) return;                                              // Guardy kolem i bez faulu: ubírají kostky příští tah
    queue_.push_back({MacroType::FOUL, fouler.id, targetId, {-1, -1}});
    if (std::getenv("BB_CAGE_DEBUG"))
        std::fprintf(stderr, "[cage ctl] N9b faul #%d na ležícího #%d vedle nosiče\n", fouler.id, targetId);
}

// N9c (uživatel 29.11.2026: „připouštím riziko na roh ale nestavět nosiče vedle něj - jen roh“, k tomu „předtím okolo
//   guardy“): neomráčený soupeř leží vedle ROHU klece, ne vedle nosiče (tam N9a krok nepustí). Riziko na roh uživatel
//   přijal; aby ale po vstání nedostal na nosiče 2 kostky, jdou volní hráči s Guard na pole kolem něj: odchod mu stojí úhyb
//   a jeho rána z pole vedle něj má proti sobě jejich obrannou asistenci (Guard asistuje i ze zóny). Jen ležící, který po
//   vstání k nosiči blitzem dojde (blitzReachOf, jako hrozba). Bez faulu (faul je N9b u nosiče; jeden za tah). Přesuny hlídá P232.
//   Review 30.11.: leží-li neomráčený i vedle NOSIČE a N9b může faulovat, N9c ustoupí — Guardy patří nebezpečnějšímu
//   (nález 1). Koho P232 podrží tady, nejde ani k N9b (threatHeld_: jeho odchod hrozbu zvedá — záměr, nález 5).
void CageController::planCornerProneGuards(const GameState& state, bool cagePhase) {
    if (!extraFeatureOn(kN9cCornerProneGuards) || !ourBall(state)) return;
    const Player& carrier = state.getPlayer(state.ball.carrierId);
    const TeamSide side = carrier.teamSide;
    const Position cp = carrier.position;
    std::vector<int> used;
    const GameState after = boardAfterQueue(state, carrier.id, used);
    if (extraFeatureOn(kN9bProneFoul) && !state.getTeamState(side).foulUsedThisTurn) {
        bool byCarrier = false;
        after.forEachOnPitch(opponent(side), [&](const Player& o) {
            if (o.state == PlayerState::PRONE && o.position.distanceTo(cp) == 1) byCarrier = true;
        });
        if (byCarrier) return;
    }
    auto isCorner = [&](Position q) { return std::abs(q.x - cp.x) == 1 && std::abs(q.y - cp.y) == 1; };
    std::vector<const Player*> targets;
    after.forEachOnPitch(opponent(side), [&](const Player& o) {
        if (o.state != PlayerState::PRONE || o.position.distanceTo(cp) < 2) return;
        // týž dosah jako hrozba (vstání 3 MA; MA < 3 vstává na hod ⇒ −1). Soused rohu je od nosiče nejvýš 2 pole a
        //   nejmenší kladný dosah (MA 3) je 1 ⇒ stačí dosah ≥ 0.
        if (blitzReachOf(o) < 0) return;
        bool byCorner = false;
        after.forEachOnPitch(side, [&](const Player& c) {
            if (c.id != carrier.id && c.state == PlayerState::STANDING && isCorner(c.position) &&
                c.position.distanceTo(o.position) == 1) byCorner = true;
        });
        if (byCorner) targets.push_back(&o);
    });
    if (targets.empty()) return;
    std::sort(targets.begin(), targets.end(), [&](const Player* a, const Player* b) {
        const int da = a->position.distanceTo(cp), db = b->position.distanceTo(cp);
        return da != db ? da < db : a->id < b->id;
    });
    std::vector<Position> taken;
    std::vector<Macro> moves;
    std::vector<int> assigned;
    GameState b = after.clone();
    for (const Player* o : targets) {
        const Position tp = o->position;
        std::vector<PronePick> guards;
        // fáze klece: Guard potřebný na roh příštího tahu se k ležícímu ani nevybere — jeho pole zůstane dalším
        //   (review 2.12. II č. 3); společná kontrola níže hlídá dvojice
        const NextTurnCorners base = cagePhase ? cornersNow(b, carrier.id) : NextTurnCorners{};
        b.forEachOnPitch(side, [&](const Player& p) {
            if (!p.hasSkill(SkillName::Guard) || !freeForProne(p, carrier, used) || listedId(assigned, p.id)) return;
            Position sq{-1, -1};
            const int steps = reachNextTo(b, p, tp, cp, taken, sq);
            if (steps > 0 && cagePhase && moveCostsCorner(b, carrier.id, base, p.id, sq)) return;
            if (steps >= 0) guards.push_back({p.id, sq, steps});
        });
        std::sort(guards.begin(), guards.end(), bySteps);
        placeGuardsAround(b, guards, tp, cp, taken, moves, assigned);
    }
    if (cagePhase) dropCornerCostingMoves(after, carrier.id, moves);   // rohy příštího tahu napřed (viz N9b)
    std::vector<int> held;
    dropThreatRaisingMoves(after, moves, 0, {}, held);
    threatHeld_.insert(threatHeld_.end(), held.begin(), held.end());
    keepRollFreeMoves(after, moves);
    if (moves.empty()) return;
    queue_.insert(queue_.end(), moves.begin(), moves.end());
    if (std::getenv("BB_CAGE_DEBUG"))
        std::fprintf(stderr, "[cage ctl] N9c %zu Guardů kolem ležících u rohu (%zu)\n", moves.size(), targets.size());
}

// Rána do zdi těsně před zahráním: odtlačení stále jen od klece (rány rohů P229 a asistenti mezitím postavení mění; review 4)
// `cornersToo` = false: jen odtlačení od klece (bez N21a) — rozliší „rána by klec rozbila“ od „rána by ubrala roh“.
static bool wallHitKeepsCage(const GameState& state, const Macro& m, bool cornersToo = true) {
    if (m.type != MacroType::BLOCK && m.type != MacroType::BLITZ) return true;
    const Position from = (m.type == MacroType::BLITZ && m.viaPos.isOnPitch()) ? m.viaPos : state.getPlayer(m.playerId).position;
    return hitKeepsCage(state, state.ball.carrierId, m.playerId, from, m.targetId, m.type == MacroType::BLITZ,
                        /*preventsThreat=*/!cornersToo);
}

// P233: rána do zdi jen na 2+ kostky naše, i útočníkem s Block (stillValid pustí s Block i 1 kostku — review 2).
//   N6: jedno pravidlo pro všechny rány řadiče ⇒ i do zdi 2+, nebo 1 s Block / Wrestle (hitAllowed).
static bool wallHitDiceOk(const GameState& state, const Macro& m) {
    if (m.type != MacroType::BLOCK && m.type != MacroType::BLITZ) return true;
    GameState sim = state.clone();
    if (m.type == MacroType::BLITZ && m.viaPos.isOnPitch()) sim.getPlayer(m.playerId).position = m.viaPos;
    const int dice = blockDiceCount(sim, sim.getPlayer(m.playerId), sim.getPlayer(m.targetId));
    return extraFeatureOn(kN6UnifiedHit) ? hitAllowed(sim, sim.getPlayer(m.playerId), dice) : dice >= 2;
}

bool CageController::next(const GameState& state, Macro& out) {
    if (state.phase != GamePhase::PLAY) return false;
    const int turn = state.getTeamState(state.activeTeam).turnNumber;
    if (team_ != state.activeTeam || turn_ != turn || half_ != state.half) {
        team_ = state.activeTeam;
        turn_ = turn;
        half_ = state.half;
        stage_ = Stage::START;
        phase_ = CagePhase::NONE;
        queue_.clear();
        idx_ = 0;
        ballOursAtTurnStart_ = ourBall(state);
        lateFillDone_ = false;
        strictQueue_ = false;
        deferredGfi_.clear();
        stalling_ = false;
        mateStall_ = false;
        readyMates_.clear();
        backups_.clear();          // P230: záloha platí jen v tahu, kdy ji řadič vybral (po zahození fronty zůstává)
        threatHeld_.clear();       // P232: kdo zůstal stát kvůli hrozbě na nosiče — jen v tomto tahu
        wallThreat_ = -1.0;        // P233: hrozba ze začátku čištění zdi — jen v tomto tahu
        wallHits_.clear();
        pathCleared_ = false;      // N1: uvolnění cesty nejvýš jednou za tah
        laneBlitzDone_ = false;    // N2b: blitz do pruhu nejvýš jednou za tah
        pendingRelease_ = -1;      // N20: útěk předávkou čeká na míč jen v tahu, kdy se hrál
    }
    // N20: míč po útěku předávkou opravdu u příjemce ⇒ fáze 3 do konce držení (released() podle id, poločasu, skóre)
    if (pendingRelease_ > 0 && ourBall(state) && state.ball.carrierId == pendingRelease_) {
        releasedCarrier_ = pendingRelease_;
        releasedHalf_ = state.half;
        releasedScore_ = state.homeTeam.score + state.awayTeam.score;
        phase_ = CagePhase::RELEASE;
        pendingRelease_ = -1;
    }
    // ⭐ P169 krok 9 (07.10.2026): MÍČ ZVEDLO HLEDÁNÍ ⇒ ROHY SE STAVÍ HNED POTOM. Když řadič na
    //   začátku tahu zvednutí nenabídl (míč v zóně soupeře, napřed rána) a míč pak zvedlo
    //   hledání, řadič už byl „hotov“ a klec nestavěl nikdo: 14 z 25 zvednutí po 1. kole,
    //   žádný přesun na roh, nosič s 0–1 rohem (trpaslíci, 80 poločasů). Teď se po takovém
    //   zvednutí jednou za tah dostaví rohy kolem nosiče a zaostalci jdou dopředu.
    if (cageFeatureOn(kFeatLateFill) && stage_ == Stage::DONE && idx_ >= queue_.size() && !ballOursAtTurnStart_ && !lateFillDone_ &&
        ourBall(state)) {
        lateFillDone_ = true;
        phase_ = CagePhase::CAGE;
        stage_ = Stage::AFTER_PICKUP;
        if (std::getenv("BB_CAGE_DEBUG")) std::fprintf(stderr, "[cage ctl] míč zvedlo hledání: dostavba rohů\n");
    }

    for (int guard = 0; guard < 6; ++guard) {
        if (idx_ < queue_.size()) {
            const Macro& m = queue_[idx_];
            // P230: přestavba klece po řadách platí jen celá — hráč, který na své pole nedošel, nechal klec
            // napůl ⇒ zbytek přestavby nehrát (review 27.10. nález 5)
            const bool broken = strictQueue_ && idx_ > 0 && queue_[idx_ - 1].type == MacroType::REPOSITION &&
                                state.getPlayer(queue_[idx_ - 1].playerId).position != queue_[idx_ - 1].targetPos;
            const bool wallHit = std::find(wallHits_.begin(), wallHits_.end(), std::make_pair(m.playerId, m.targetId)) != wallHits_.end() &&
                                 (m.type == MacroType::BLOCK || m.type == MacroType::BLITZ);
            const bool cageBroken = wallHit && ourBall(state) && !wallHitKeepsCage(state, m);
            // N21a: rána do zdi, která by teď (po předchozích ranách — každá se plánovala sama, review N21a nález 7) ubrala
            //   roh, se jen vynechá; plán klece zůstává (dřív by ji zahodilo „rána rozbije klec“ a zbytek tahu hledání)
            if (!broken && cageBroken && stillValid(state, m) && wallHitKeepsCage(state, m, /*cornersToo=*/false)) {
                ++idx_;
                continue;
            }
            if (!broken && m.type == MacroType::BLITZ && stillValid(state, m) && !blitzRunStillOk(state, m)) {
                ++idx_;                    // GFI bez přehozu / úhyb: jen tento blitz se nehraje, tah řadiče jde dál (30.10.)
                continue;
            }
            if (!broken && stage_ == Stage::WALL_CLEAR && ourBall(state) && (!stillValid(state, m) || !wallHitDiceOk(state, m) || cageBroken)) {
                // P233: rána nevyšla na 2 kostky naše (asistent nedošel…) ⇒ nebije se; zaostalci jako po ranách (review F7)
                queue_.clear();
                idx_ = 0;
                stage_ = Stage::AFTER_ADVANCE;
                continue;
            }
            if (broken || !stillValid(state, m) || cageBroken) {   // plán se rozešel s deskou ⇒ zbytek tahu MCTS
                readyMates_.clear();       // připravený se možná nepřesunul ⇒ hledání ho nedrží (review M6)
                strictQueue_ = false;
                deferredGfi_.clear();
                queue_.clear();
                idx_ = 0;
                stage_ = Stage::DONE;
                return false;
            }
            out = m;
            ++idx_;
            return true;
        }
        queue_.clear();
        idx_ = 0;
        strictQueue_ = false;
        switch (stage_) {
            case Stage::START:        planStart(state); break;
            case Stage::AFTER_PICKUP: planAfterPickup(state); break;
            case Stage::AFTER_BLOCKS: planAdvance(state); break;
            case Stage::AFTER_ADVANCE:   // N2b: po postupu napřed jednou blitz do pruhu (zaostalci by volné hráče odvedli)
                if (!laneBlitzDone_) {
                    laneBlitzDone_ = true;
                    if (planLaneBlitz(state)) break;
                }
                planLaggards(state);            // …včetně markovačů N24 (před zaostalci, kteří jen jdou za klecí)
                planCornerProneGuards(state, /*cagePhase=*/true);   // N9c: Guardy u ležícího vedle rohu (před faulem N9b — faul je poslední)
                planProneFoul(state, /*cagePhase=*/true);   // N9b: až po zaostalcích (klec)…
                break;
            case Stage::AFTER_RUN:    planMarkers(state); planCornerProneGuards(state, false); planProneFoul(state, false); break;   // …i po markovačích (výběh; bez rohů — klec není, review 2.12. č. 1)
            case Stage::WALL_CLEAR:   // P233: další rána do zdi, dokud jde; pak zaostalci
                if (!planWallClear(state)) stage_ = Stage::AFTER_ADVANCE;
                break;
            case Stage::DONE:         return false;
        }
        if (!queue_.empty()) {
            ++adopted_;
            TurnPlanRecord& rec = currentTurnPlanRecord();
            rec.written = true;
            rec.adopted = true;
        }
    }
    return false;
}

} // namespace bb
