#include <array>
#include <functional>
#include "bb/macro_actions.h"
#include "bb/one_cage.h"
#include "bb/big_guy_handler.h"
#include "bb/move_handler.h"   // Q3: rozpad turnoveru uvnitr uteku (03.09.)
#include "bb/action_resolver.h"
#include "bb/helpers.h"
#include "bb/block_handler.h"   // SSOT 5.11.: Wrestle a stěny kostky jako resolver
#include "bb/cage_advance.h"   // P248: blitzThreat — nejhorší odpověď soupeře na lovce
#include "bb/pathfinder.h"     // nextStepToward -- BFS pro movePlayerToward (09.09.2026)
#include <algorithm>
#include <optional>
#include <map>
#include <tuple>
#include <cmath>

namespace bb {

// --- Helper functions ---

static int endzoneX(TeamSide side) {
    return (side == TeamSide::HOME) ? 25 : 0;
}

static int distToEndzone(Position pos, TeamSide side) {
    return std::abs(pos.x - endzoneX(side));
}

// Direction toward endzone: +1 or -1 in X
static int forwardDx(TeamSide side) {
    return (side == TeamSide::HOME) ? 1 : -1;
}

// Find the ball carrier for the active team, or nullptr
static const Player* findCarrier(const GameState& state) {
    if (!state.ball.isHeld || state.ball.carrierId <= 0) return nullptr;
    const Player& p = state.getPlayer(state.ball.carrierId);
    if (p.teamSide != state.activeTeam) return nullptr;
    if (!p.isOnPitch()) return nullptr;
    return &p;
}

// Dopredna deklarace -- definice je az u `expandReposition` (r. ~3350). KLEC/K5
// (nabidka ustupu NOSICI, r. ~1430) potrebuje TENTYZ pocet, jakym se ceni
// Q3 utek a W-GFI: dve kopie tehoz pravidla se rozejdou (poucení z M1/N10,
// `endBlockActivation`).
static int teammatesStillToAct(const GameState& state, int excludePlayerId,
                               TeamSide side);

// ⭐⭐⭐ P149 (06.10.2026, uživatel: „1 ano“): STROP NA ÚHYB. Makra BLITZ, REPOSITION
//   a PICKUP (doplněno týž den: „úhyby při zvedání míče mají mít také strop“)
//   nesmí vést přes úhyb na 4+ a horší. Zkouška na partii 02.–03.10.
//   (evidence/zkouska_ai_plan_20261006.md): úhyby na 4+ a horší shazovaly 30 %
//   trpasličích a 56 % elfích tahů a šly právě z těchto dvou maker (cesty DO 2–4 zón),
//   často jako první akce tahu. Neúspěšný úhyb je turnover = ztráta aktivací všech,
//   kdo ještě nehráli.
//   Výjimky (schválené): (a) je to POSLEDNÍ aktivace tahu — neúspěch už nic dalšího
//   nestojí; (b) v posledním kole poločasu, když jde o míč. Makra, která skórují
//   (SCORE, BLITZ_AND_SCORE, ...), strop nemají vůbec.
//   Strop se váže na CÍL HODU (4+), ne na pravděpodobnost — reroll z dovednosti Dodge ho neposouvá.
//   Známé meze (kniha P157): strop cestu ZAKÁŽE, ale hledání cesty o něm neví, takže
//   bezpečnou delší obchůzku nenajde; chůze se zastaví i uvnitř zóny, do které vešla zdarma.
//   Přepínač je zapnutý; vypnout jde jen kvůli párovému měření „před / po“.
constexpr int kDodgeCapTarget = 4;
thread_local bool g_dodgeCapEnabled = true;
thread_local long g_dodgeCapStops[3] = {0, 0, 0};   // [0] zastavená chůze, [1] vyřazený blitzující, [2] blitz bez nabídky (P157c)
void setDodgeCapEnabled(bool on) { g_dodgeCapEnabled = on; }
thread_local unsigned g_cageFeaturesOff = 0;
void setCageFeaturesOff(unsigned mask) { g_cageFeaturesOff = mask; }
unsigned cageFeaturesOff() { return g_cageFeaturesOff; }
static uint64_t g_extraFeaturesOff = 0;
static bool g_sideFeaturesOn = false;
// jedna maska pro obě strany — ruší i masky po stranách (audit 27.11.: jinak by je SideFeatureScope tiše přepsal)
void setExtraFeaturesOff(uint64_t mask) { g_extraFeaturesOff = mask; g_sideFeaturesOn = false; }
uint64_t extraFeaturesOff() { return g_extraFeaturesOff; }
// Masky po stranách (27.11.2026): A/B úpravy jen pro jednu stranu — soupeř hraje beze změny. Dřív maska platila
//   oběma stranám (obě AI mají řadič klece), takže A/B měřilo „obě strany s úpravou“ proti „obě bez“.
static uint64_t g_sideMask[2] = {0, 0};
static bool g_sideN2b[2] = {false, false};
void setSideFeatures(uint64_t homeOff, uint64_t awayOff, bool n2bHome, bool n2bAway) {
    g_sideFeaturesOn = true;
    g_sideMask[0] = homeOff; g_sideMask[1] = awayOff;
    g_sideN2b[0] = n2bHome; g_sideN2b[1] = n2bAway;
}
// Úprava čtená až při provedení akce (blok: odsun, následování, přehoz, Stand Firm — mimo SideFeatureScope):
//   při maskách po stranách maska strany, která volbu dělá (audit 27.11.2026), jinak jedna maska.
bool extraFeatureOnFor(TeamSide side, ExtraFeature f) {
    if (!g_sideFeaturesOn) return extraFeatureOn(f);
    return (g_sideMask[side == TeamSide::HOME ? 0 : 1] & f) == 0;
}
SideFeatureScope::SideFeatureScope(TeamSide side)
    : active_(g_sideFeaturesOn), savedMask_(g_extraFeaturesOff), savedN2b_(n2bLaneBlitzEnabled()) {
    if (!active_) return;
    const int i = side == TeamSide::HOME ? 0 : 1;
    g_extraFeaturesOff = g_sideMask[i];
    setN2bLaneBlitzEnabled(g_sideN2b[i]);
}
SideFeatureScope::~SideFeatureScope() {
    if (!active_) return;
    g_extraFeaturesOff = savedMask_;
    setN2bLaneBlitzEnabled(savedN2b_);
}
static long g_p250[3] = {0, 0, 0};
// P302 krok 2 / P305: pole z `squares`, na kterém má soupeř nejmenší šanci zvednout míč (shoda ⇒ bližší hráči);
// `what` je kopie desky — hráč se na kandidáty jen přesune a na konci vrátí.
static std::pair<Position, double> hardestSquareForOpponent(GameState& what, const Player& p,
                                                          const std::vector<Position>& squares, TeamSide oppSide) {
    Position best{-1, -1};
    int bestD = 99;
    double bestChance = 2.0;
    for (const Position& q : squares) {
        const int dq = p.position.distanceTo(q);
        what.getPlayer(p.id).position = q;                // co kdyby tu stál
        const double c = opponentPickupChance(what, oppSide);
        if (c < bestChance - 1e-12 || (c < bestChance + 1e-12 && dq < bestD)) { bestChance = c; bestD = dq; best = q; }
    }
    what.getPlayer(p.id).position = p.position;
    return {best, bestChance};
}

// P305: čítače měření — přečíst do `out` a vynulovat (velikost z pole, ne napsaná podruhé).
template <size_t N> static void takeCounters(long (&g)[N], long* out) { for (size_t i = 0; i < N; ++i) { out[i] = g[i]; g[i] = 0; } }
static long g_p302[2] = {0, 0};   // P302: [0] obestoupení na jiné pole než nejbližší, [1] obestoupení nenabídnuto (šanci soupeře nesníží)
void takeP302(long* out2) { takeCounters(g_p302, out2); }
void noteP250(int i) { ++g_p250[i]; }
void takeP250(long* out3) { takeCounters(g_p250, out3); }
static long g_p253[2] = {0, 0};
void takeP253(long* out2) { takeCounters(g_p253, out2); }
thread_local bool g_foulOnlyLast = true;
void setFoulOnlyLastEnabled(bool on) { g_foulOnlyLast = on; }
void takeDodgeCapStops(long* out3) {
    for (int i = 0; i < 3; ++i) { out3[i] = g_dodgeCapStops[i]; g_dodgeCapStops[i] = 0; }
}
// P220: zastavení agilního před kontaktem. `g_p220Stops` = každé rozbalení (i simulace hledání a klece),
// ne dotaz nabídky; `g_p220RealStops` = jen skutečně hraný tah — přičítá ho macro_mcts.cpp rozdílem kolem
// rozbalení vybraného makra (jako g_k6Noop). Pro měření „kolikrát se to stalo ve hře“ jen to druhé.
thread_local long g_p220Stops = 0;
thread_local long g_p220RealStops = 0;
long p220StopsTotal() { return g_p220Stops; }
void addP220RealStops(long n) { g_p220RealStops += n; }
long takeP220RealStops() { const long v = g_p220RealStops; g_p220RealStops = 0; return v; }

// Kolik hráčů strany v tomto tahu ještě může začít aktivaci (stojící i ležící, kdo ještě
// nehrál ani se nepohnul). Jedno místo pro strop na úhyb i pro cenu turnoveru v hledání.
int activationsStillAvailable(const GameState& state, TeamSide side, int excludePlayerId) {
    int n = 0;
    state.forEachOnPitch(side, [&](const Player& p) {
        if (p.id != excludePlayerId && !p.hasActed && !p.hasMoved && p.canAct()) ++n;
    });
    return n;
}

// Cíl hodu, od kterého se úhyb nehraje (4), nebo 0 = strop se na tuhle aktivaci nevztahuje.
static int dodgeCapFor(const GameState& state, const Player& mover, bool aboutTheBall) {
    if (!g_dodgeCapEnabled) return 0;
    // Poslední aktivace = nikdo další už hrát nebude (activationsStillAvailable). ⛔ Ne přes `teammatesStillToAct`: hráč,
    // který se právě přesunul, má `hasActed` ještě false (uzavře mu ho až první akce dalšího
    // hráče, action_resolver.cpp), takže by výjimka po přesunu spoluhráče nenastala (review H2).
    if (activationsStillAvailable(state, mover.teamSide, mover.id) == 0) return 0;
    if (aboutTheBall && state.getTeamState(mover.teamSide).turnNumber >= 8) return 0;
    return kDodgeCapTarget;
}

// Score a MOVE action: lower is better.
// Prefers: close to target, no enemy TZ, no GFI.
// LEAP do makrove chuze (rodina M), 26.08.2026. Default OFF -- pri OFF je
// admise bajtove identicka s dneskem, takze nulovy test je cisty.
// ⛔ Deklarace MUSI byt nad findMoveToward, ktery citac inkrementuje;
// ostatni ramena jsou deklarovana az u svych setteru nize a to tu neslo.
// ⭐⭐ W-CIL (02.09.): rozpad vydanych REPOSITION cilu PO VETVICH.
//   thread_local stejne jako ostatni citace -- MCTS hleda paralelne.
// ⭐ Q19 (02.09.): kolikrat se BLITZ_AND_SCORE vubec NABIDNE.
//   ⚠️ Tohle je pocet V HLEDANI (getAvailableMacros bezi v kazde simulaci),
//     takze se to NESMI cist jako „kolikrat to sla zahrat" -- je to mira
//     toho, jak casto ta nabidka v prostoru tahu vubec je.
thread_local long g_basOfferSearch = 0;

// W-GFI (02.09.): kdyz chuze skonci na LIMITU (dosel pohyb), jak DALEKO
//   jeste byla od cile. Kbelíky: [0] 1 pole, [1] 2 pole, [2] 3 pole,
//   [3] 4 a vic, [4] uz na cili (nemelo by nastat).
//   PROC: GFI kupuje 2 pole (3 se Sprintem). Kbelíky 1 a 2 jsou tedy tim,
//   co by GFI ZACHRANILO; kbelík 4+ je mimo dosah i s nim.
//   Bez tohoto rozpadu je „limit 181 152" cislo, ze ktereho se neda
//   rozhodnout -- muze znamenat „staci krok" i „chybi pul hriste".
thread_local long g_mwLimitDist[5] = {0,0,0,0,0};

thread_local long g_repTot[BB_REP_BRANCHES]  = {0};
thread_local long g_repOwn[BB_REP_BRANCHES]  = {0};   // obsazeno NASIM telem
thread_local long g_repOpp[BB_REP_BRANCHES]  = {0};   // obsazeno SOUPEREM
thread_local long g_repTz[BB_REP_BRANCHES]   = {0};   // volne, ale v souperove TZ
thread_local long g_repSelf[BB_REP_BRANCHES] = {0};   // cil == vlastni pole
// W-DOSAH (02.09.): meri se na strane NABIDKY, ne chuze -- tady vim, KTERA
//   vetev cil vydala, a merim primo pricinu misto nasledku.
//   Uzivatel: „kdyz ma roh MA 4 nebo 5, tak spocitas hned, jestli dojde pres
//   hriste." Presne to se tu pocita: vzdalenost cile proti rozpoctu hrace.
thread_local long g_repFar[BB_REP_BRANCHES]  = {0};   // dal nez movementRemaining
thread_local long g_repFarG[BB_REP_BRANCHES] = {0};   // dal i s GFI (uplne mimo)
thread_local long g_repMissSum[BB_REP_BRANCHES] = {0};// suma chybejicich poli (jen far)
// ⭐⭐ Uzivatel 02.09.: „mimo dosah mas pocitat proti vzdalenosti do cile a MA
//   s GFI na kazde kolo a pocet zbyvajicich kol." Mel pravdu -- „nedojdu TED"
//   neni vada: GFI se obnovuje kazde kolo, takze hrac dojde priste. Vada je
//   az cil, na ktery se neda dojit ANI DO KONCE PULE.
thread_local long g_repNever[BB_REP_BRANCHES] = {0};
// ⭐⭐⭐ W-DOSAH INVARIANT (04.09.2026, uzivatel 02.09.: „2 nesmi existovat").
//   Kolikrat byla nabidka ZABLOKOVANA, protoze cil neslo dosahnout ani do
//   konce pule. Zvlast pole, mimo stride-8 `g_rep*` (ten uz jednou dostal
//   vadu z prepocitani stride pri rozsireni) -- novy citac se radeji pripoji
//   samostatnym akcesorem, nez aby se sahalo znovu na existujici pole.
thread_local long g_repBlocked[BB_REP_BRANCHES] = {0};

thread_local bool g_leapWalk[2] = {false, false};
thread_local long g_leapWalkPicks = 0;

static int scoreMoveAction(const GameState& state, const Action& a,
                           Position target, int playerId) {
    const Player& p = state.getPlayer(playerId);
    int dist = a.target.distanceTo(target);

    // Enemy tackle zones at destination
    int destTZ = countTacklezones(state, a.target, p.teamSide);

    // Currently in TZ? (leaving requires dodge regardless of destination)
    bool currentlyInTZ = countTacklezones(state, p.position, p.teamSide) > 0;

    // GFI penalty: movementRemaining <= 0 means GFI roll needed
    bool needsGfi = (p.movementRemaining <= 0);

    // Score: distance * 10 + TZ penalty + GFI penalty
    // Distance is primary (each square = 10 points)
    // TZ penalty must exceed distance savings (10 per square) to prefer going around
    int score = dist * 10;

    // LEAP (26.08.2026) -- mluvi TOUTEZ menou jako MOVE, jinak se uvnitr
    // jednoho vyberu porovnava hruska s jablkem.
    //   6 * (leapTarget - 1) == 36 * p_fail: AG4 wardancer (cil 3+) = +12,
    //   tedy tak drahy jako jeden hlidany krok; AG3 (cil 4+) = +18.
    // ZADNY odchozi dodge se neuctuje (l. 8277-8278): tahle funkce dodge
    // neoceňuje ani u MOVE (plati ho resolver), takze uspora se projevi sama.
    // Cil hodu je BEZ modifikatoru za TZ cile (l. 8276-8277) -- destTZ se
    // proto pricita jen k POZICNI cene mezicile, ne k obtiznosti hodu.
    if (a.type == ActionType::LEAP) {
        score += 6 * (calculateLeapTarget(p) - 1);
        // Skok stoji 2 pole MA; kolik z nich je nad ramec => GFI hody.
        int gfiRolls = std::max(0, 2 - std::max(0, static_cast<int>(p.movementRemaining)));
        score += 8 * gfiRolls;
        if (a.target != target) {
            if (destTZ > 0) score += (currentlyInTZ ? 12 : 20) * destTZ;
            if (a.target.y <= 1 || a.target.y >= 13) score += 6;
        }
        return score;
    }
    // Stepping ONTO the walk's target square is never penalized for tackle
    // zones or sidelines (2026-08-04): the macro that chose the target owns
    // that risk decision (cage corners deliberately stand next to
    // defenders), and the pre-execution probes price it. Penalizing the
    // final square made walkers stop one short of any marked slot forever.
    if (a.target == target) {
        if (needsGfi) score += 8;
        return score;
    }
    // Straight-route tiebreak (2026-08-04, sibling of the cage corner-pick
    // Manhattan tiebreak): at equal Chebyshev distance the adjacency order
    // used to pick a DIAGONAL drift first, wasting a square of walk budget --
    // an exact-reach walk (dist == MA+GFI, e.g. the cage carrier's tempo-
    // emergency leg) then stops one square off target every time. The
    // surplus is capped under one distance point so it can never override
    // a genuinely shorter or safer square.
    int manhattan = std::abs(a.target.x - target.x) + std::abs(a.target.y - target.y);
    score += std::min(manhattan - dist, 9);
    if (destTZ > 0 && !currentlyInTZ) {
        score += 20 * destTZ;  // Entering enemy TZ from safe = very bad
    } else if (destTZ > 0) {
        // Already dodging: prefer TZ-free dest even if 1 square farther
        // 12 > 10 means going around (1 sq farther, 0 TZ) beats through (1 sq closer, 1 TZ)
        score += 12 * destTZ;
    }
    if (needsGfi) {
        score += 8;  // GFI is risky
    }
    // Sideline penalty: avoid Y=0 and Y=14 (Frenzy crowd-surf risk)
    if (a.target.y <= 1 || a.target.y >= 13) {
        score += 6;  // mild sideline avoidance
    }
    return score;
}

// Find available MOVE action toward a target position.
// Prefers safe routes (avoids enemy tackle zones and GFI).
// ⭐⭐⭐ W-CIL (02.09.): prevede cil „jdi k TOMUHLE HRACI" na pole, na kterem
//   se DA STAT.
//
//   PROC: v pohybu nema cil na hraci vyznam -- na hrace se stoupnout neda
//   (nabidka dava jen prazdna pole, a `findMoveToward` vybira jen z nabidky),
//   takze takovy cil je NEDOSAZITELNY Z KONSTRUKCE. Chuze k nemu dojde na
//   dosah, pak uz nedokaze zmensit vzdalenost, a spusti se pojistka proti
//   smycce. Kdo chce hrace uderit, dela blok nebo blitz -- jinou akci.
//   Uzivatel 02.09.: „ted resime pohyb a ne blitz - tak mi 'jdi na pole
//   obsazene souperem' nesedi."
//
//   ⭐ TACKLEZONY SE VZDYCKY MINIMALIZUJI -- a stalo to jedno premysleni navic.
//     Nejdriv jsem tu mel prepinac „znackovac v souperove zone BYT CHCE".
//     Jenze kdo stoji VEDLE soupere, je v jeho zone UZ TIM -- vsichni kandidati
//     ji maji >= 1. Minimalizace tedy nevybira „mimo zonu", ale pole s nejmene
//     DALSIMI soupeři navic. To chce roh klece i znackovac stejne.
//   ⛔ Prepinac proto zrusen misto toho, aby se nosil nepouzity: dnes rano
//     jsem mazal `getValidMoveTargets` presne za tohle (mrtva volba zestarne).
//
//   ⭐⭐⭐ `cornersOnly` -- uzivatel 02.09.: „roh klece musi byt PRESNE roh
//     a musi byt presne 4 rohy a nikdo dalsi vedle nosice."
//     ⇒ Roh je VYHRADNE DIAGONALA. Ortogonalni soused nosice neni roh, a
//       navic tam podle te definice nema stat NIKDO. Kdyby doprovod mohl
//       skoncit na ortogonale, oprava by aktivne vyrabela porusenou klec.
//     Znackovac k souperi naproti tomu bere KTERYKOLI sousedni pole -- jde
//     mu o tacklezonu, ne o tvar.
//
//   ⛔ Vraci {-1,-1}, kdyz zadne volne sousedni pole neni (hrac je obklopeny).
//     Volajici pak nabidku VYNECHA -- vydat nedosazitelny cil je horsi nez
//     nevydat zadny.
//
//   ⚠️ Deterministicke: poradi `getAdjacent()` je pevne a rozhoduje se jen
//     podle cisel, zadny hod. Pod CRN musi obe ramena dostat totez.
//   ⛔⛔⛔ K4 (10.09.2026): DOSAH JE FILTR, NE TIEBREAK.
//     Skore tu bylo `-tz * 100 - distanceTo(from)`, tedy tacklezona prevazila
//     vzdalenost STOKRAT ⇒ vybral se roh o osm poli dal, jen aby se usetrila
//     jedna zona. ⭐ Je to ZRCADLO vady, kterou uz M14b opravovalo v
//     `pickApproachStep` (`vzdalenost*100 + TZ*12`, „vzdalenost prevazi
//     STOKRAT") -- jen obracene.
//     ⇒ ZMERENO: vetev 6 (rohy nasi klece) vydala 31 000 cilu a **58,1 % z nich
//       bylo mimo dosah** v tomhle kole, 28,6 % i s GFI. Nejvic cilu ze vsech
//       vetvi, a pres polovinu nedosazitelnych -- taz trida jako `T5.35a`/`B5`.
//     ⇒ `maxDist` je proto TVRDY FILTR (Chebyshev, GFI ZAMERNE mimo -- tataz
//       konvence jako `B5`: sirsi mez by nabizela nedokoncitelny tah).
//       `maxDist < 0` = bez filtru (zpetne kompatibilni volani).
static Position standableNextTo(const GameState& state, Position anchor,
                                TeamSide mySide, Position from,
                                bool cornersOnly, int maxDist = -1) {
    Position best{-1, -1};
    int bestScore = INT32_MIN;
    for (auto& apos : anchor.getAdjacent()) {
        if (!apos.isOnPitch()) continue;
        // Roh = diagonala: obe souradnice se lisi o 1. Ortogonalni soused ma
        // jednu shodnou, a rohem NENI (podminka K-a).
        if (cornersOnly && (apos.x == anchor.x || apos.y == anchor.y)) continue;
        if (state.getPlayerAtPosition(apos)) continue;   // musi byt VOLNE
        // ⛔⛔ POZOR NA TRETI PARAMETR (chyba, kterou jsem 02.09. udelal):
        //   `friendlySide` je strana toho, KDO TAM STOJI, a funkce pocita jeho
        //   PROTIVNIKY. Tedy `mySide` = kolik SOUPEROVYCH tacklezon na to pole
        //   dosahuje. Kdyz jsem predal `opponent(mySide)`, pocital jsem NASE
        //   vlastni zony -- a roh je diagonala naseho nosice, takze ho nas
        //   nosic pokryva VZDYCKY => vyslo presne 100 %, coz to prozradilo.
        const int tz = countTacklezones(state, apos, mySide);
        // Hlavni kriterium je ucel (tacklezony), druhotne blizkost k hraci,
        // ktery tam ma dojit -- kazde pole navic je pole, ktere muze chybet.
        if (maxDist >= 0 && apos.distanceTo(from) > maxDist) continue;
        // ⛔⛔ K4c (10.09.2026): OZNACENY ROH NENI ROH -- a proto se nenabizi.
        //   Doktrina je zapsana v `cage_advance.cpp:29-33` a cituje pravidlo
        //   ("none of the five may end the turn in a tackle zone"): roh
        //   v souperove tacklezone klec NEKRYJE, protoze ho souper vyblokuje
        //   a klec se otevre.
        //   ⇒ ZMERENO, ze to neni teoreticke: po `K4` (dosah jako filtr) stoupl
        //     podil cilu "volne v TZ" u vetve 6 ze 7,4 % na **17,0 %**
        //     (2 640 z 15 517) -- z mensi, blizke mnoziny kandidatu castěji
        //     nezbyde cisty roh. Bez tohohle by `K4` vymenilo "nedosazitelne
        //     ciste rohy" za "dosazitelne SPINAVE".
        //   ⚠️ Plati JEN pro `cornersOnly` (roh klece). Znackovac (`false`)
        //     v souperove zone STAT MUSI -- to je jeho ucel.
        if (cornersOnly && tz > 0) continue;
        const int score = -tz * 100 - apos.distanceTo(from);
        if (score > bestScore) { bestScore = score; best = apos; }
    }
    return best;
}

static bool findMoveToward(const std::vector<Action>& actions, int playerId,
                           Position target, Action& bestMove,
                           const GameState* state = nullptr,
                           Position avoid = {-1, -1}) {
    int bestScore = 9999;
    bool found = false;

    // --- LEAP admise (26.08.2026, rameno setLeapWalkArm, default OFF) ------
    // Bez predikatu by greedy krokove skore srovnavalo akci o DVOU polich
    // s akci o jednom a na volnem hristi by "vyhodne" skakalo tam, kam se
    // dojde zadarmo dvema kroky. Skok ma cenu jen tam, kde neco NAHRAZUJE:
    //   (a) hrac stoji v nepratelske TZ  -> skok nahrazuje dodge (l. 8277-8278)
    //   (b) zadny MOVE nesnizuje vzdalenost -> je obezdeny a skok je jedina cesta
    bool allowLeap = false;
    if (state) {
        const Player& mv = state->getPlayer(playerId);
        if (leapWalkArm(mv.teamSide)) {
            if (countTacklezones(*state, mv.position, mv.teamSide) > 0) {
                allowLeap = true;                     // (a)
            } else {
                int here = mv.position.distanceTo(target);
                bool anyProgress = false;
                for (auto& a : actions) {
                    if (a.type != ActionType::MOVE || a.playerId != playerId) continue;
                    if (avoid.x >= 0 && a.target == avoid) continue;
                    if (a.target.distanceTo(target) < here) { anyProgress = true; break; }
                }
                allowLeap = !anyProgress;             // (b)
            }
        }
    }

    for (auto& a : actions) {
        bool isLeap = (a.type == ActionType::LEAP);
        if (isLeap && !allowLeap) continue;
        if (!isLeap && a.type != ActionType::MOVE) continue;
        if (a.playerId != playerId) continue;
        // Hard exclusion (item 11): a square the caller must never enter,
        // even as a mere waypoint -- landing on a loose ball's square
        // auto-triggers a real pickup roll regardless of intent.
        if (avoid.x >= 0 && a.target == avoid) continue;

        int score;
        if (state) {
            score = scoreMoveAction(*state, a, target, playerId);
        } else {
            // Fallback: pure distance (no safety check)
            score = a.target.distanceTo(target) * 10;
        }

        if (score < bestScore) {
            bestScore = score;
            bestMove = a;
            found = true;
        }
    }
    // Tika az kdyz skok VYHRAL vyber -- pouhe pripusteni mezi kandidaty by
    // tikalo i tam, kde stejne vyhral MOVE, a citac by prestal znamenat
    // "zmenena volba".
    if (found && bestMove.type == ActionType::LEAP) ++g_leapWalkPicks;
    return found;
}

// Check if a player is standing, on pitch, free to act
// Kryti po blitzu (30.09.2026): kolik soupera muze pristi kolo dojit na pole
// sousedici se `sq` -- MA (lezici -3 za vstani, Jump Up ne) + GFI. Geometricky,
// bez tel v ceste: je to MEZ nejhorsi odpovedi, ne predpoved. Omraceni v pristim
// kole nejednaji.
static int enemiesThatReachNextTurn(const GameState& state, Position sq, TeamSide mySide) {
    int n = 0;
    state.forEachOnPitch(opponent(mySide), [&](const Player& e) {
        if (e.state != PlayerState::STANDING && e.state != PlayerState::PRONE) return;
        int ma = e.rooted ? 0 : e.stats.movement;
        if (e.state == PlayerState::PRONE && !e.hasSkill(SkillName::JumpUp)) ma -= 3;
        const int reach = std::max(0, ma) + maxGfiSquares(e);
        if (e.position.distanceTo(sq) - 1 <= reach) ++n;
    });
    return n;
}

static int standingMatesAround(const GameState& state, Position sq, TeamSide mySide, int selfId) {
    int n = 0;
    for (const Position& a : sq.getAdjacent()) {
        if (!a.isOnPitch()) continue;
        const Player* m = state.getPlayerAtPosition(a);
        if (m && m->id != selfId && m->teamSide == mySide && m->state == PlayerState::STANDING) ++n;
    }
    return n;
}

static bool isFreeToAct(const Player& p) {
    return p.canAct() && !p.hasMoved;
}

// See takeDauntlessOfferEvalsInSearch(): incremented only on the candidate arm, since
// the branch that touches it is gated on dauntlessInOffer.
thread_local long g_dauntlessOffers = 0;

// --- P35 arm: price the blitz block from the square the blitzer LANDS on ---
//
// getBlockDiceCount counts DEFENDER assists around the attacker's square. For a
// plain BLOCK that square is where the block is thrown from, so it is right. For
// a BLITZ it is not: action_resolver.cpp:86-118 walks the blitzer adjacent to
// the target FIRST and block_handler.cpp:491 counts the assists there. A blitzer
// standing in the open has zero defender assists at home and can pick up several
// on arrival -- so the ranking that chooses WHICH blitzer to send prices a block
// that is not the one thrown.
//
// The executor already knows this: the comment at action_resolver.cpp:89-91 says
// "fewer enemies next to the blitzer = fewer defender assists on the block, see
// getBlockDiceCount", which is why pickApproachStep is TZ-aware. The route
// respected the dependency; the candidate ranking did not. Corpus 2026-08-19,
// 27 928 reconstructed blitzes: the dice bracket changes in 16.2 % of them and
// flips from "we choose" to "the opponent chooses" in 9.7 % -- most often
// +1 -> -2, about 0.9 blitzes per game thrown with the sign reversed.
//
// Per side, default off, so an A/B pairs cleanly. The counter ticks only when
// the arm actually changes which blitzer is sent, i.e. it is a null-arm test in
// the sense of 2026-08-17: zero means both arms ran the same code.
// --- P38 arm: the carrier's destination square is derived from the cage it
// would produce, instead of the cage being fitted around wherever the carrier
// happened to stop (user, 2026-08-19: "podle toho, kde bude stat nosic v nasem
// kole, prece dopocitame vse vcetne toho, aby byly rohy ciste").
//
// expandAdvance picks a y-offset by counting tackle zones along the route and
// nothing else: the four squares that will BE the cage never enter the choice.
// Corpus 2026-08-19, 19 964 turns: a reachable square from which a full clean
// cage can be built -- four corners, all clean, no other neighbour of the
// carrier, and four free bodies that can actually reach those corners -- exists
// in 95.6 % of turns, and in 25.7 % of those the carrier is already standing on
// one. We satisfy the rule in 2.7 %. Body budget blocks it in 3.7 %, the
// opponent in 0.7 %; the rest is the choice of square.
//
// ⚠️ Tempo is not for sale here. K9a (schedule floor) is the strongest
// predictor we have (20.7 sigma), so the arm only ever ranks squares that give
// up AT MOST ONE square of forward progress against the best available -- it
// changes WHICH square the carrier ends on, not how far it goes.
// ⭐ M12, KROK 1 (30.08.2026): MĚŘIDLO, KTERÉ NEMĚNÍ CHOVÁNÍ.
// Otázka zní: kolikrát `ADVANCE` rezignuje (záložní smyčka stáhne `steps` na 0)
// a KOLIKRÁT Z TOHO existovalo volné pole bez tacklezóny s postupem >= 1
// uvnitř rozpočtu, jen MIMO PŘÍMKU? To rozhodne, jestli je (A/C) VADA, nebo
// taktická volba -- a rozhodne to měřením, ne úvahou.
// ⛔ Schválně mimo rameno: měřidlo nesmí viset na tom, jestli se rozhoduje
//    (T5.34). Tenhle čítač tiká v PRODUKCI, i když jsou všechna ramena vypnutá.
// ⭐ Q3, KROK 1 (30.08.2026): MĚŘIDLO KE VSTÁVÁNÍ, které NEMĚNÍ CHOVÁNÍ.
// Q3 je zodpovězená doktrinálně (21.08., tři větve a cena na hráči), ale
// plánovač neexistuje -- `P45` vstávání nabízí BEZPODMÍNEČNĚ a jeho vlastní
// komentář to přiznává. Než se začne oceňovat, je potřeba vědět, jak často
// se vstává v té DRAHÉ situaci: vedle stojícího soupeře, kde se hráč převede
// z „stojím ho blitz" na „dávám mu blok zadarmo".
// ⛔ Měří se NABÍDKA i PROVEDENÍ zvlášť, a rozdíl mezi nimi je ta odpověď:
//   nabídka je bezpodmínečná, takže když provedení tu drahou situaci samo
//   obchází, hledání ji už umí ocenit a plánovač je méně naléhavý.
thread_local long g_standOffered = 0;
thread_local long g_standOfferedNextToEnemy = 0;
// ⭐ 30.08. (uživatel): „vstát vedle někoho s MB je ještě horší než jen vstát
//   vedle někoho." Jeden koš na všechny sousedy je TÁŽ chyba průměrování, jakou
//   zakazuje pravidlo `OCEŇOVÁNÍ`: soused s Mighty Blow / Claw / Piling On
//   nemá stejnou cenu jako obyčejný -- zvedá hod na zbroj i na zranění, takže
//   „dostanu ránu zdarma" se u něj mění na „dostanu DRAHOU ránu zdarma".
thread_local long g_standOfferedNextToHitter = 0;
// Q3 krok A (31.08.2026): druha moznost -- VSTAT A ODEJIT. Meri se ZVLAST,
// kolikrat se nabidla a kolikrat NESLA (zadne pole bez tacklezony v dosahu),
// protoze "moznost neexistuje" a "moznost se nevybrala" jsou RUZNE nalezy.
// ⭐⭐ Q3 (03.09.2026): CO STOJI VSTAVANI. Noc 02.->03.09. skoncila -0,0933
//   (-10,86 sigma). Pri prehodnoceni se ukazaly TRI vady, a zadnou z nich
//   ta noc nemerila:
//   (1) `worstReplyCost` ocenuje jen CILOVE pole -- dodge ani GFI ne, pritom
//       odchod z kontaktu vzdy vyvola dodge (move_handler.cpp:104) a rameno
//       planuje i s GFI => az tri hody, kazdy neuspech TURNOVER CELEMU TYMU.
//   (2) `stayEarnsItsKeep` zna jen dva pripady, oba vazane na mic -- ZED v nem
//       neni (uzivatel 03.09.: „vstat a nechat se prastit je dulezite zachovat
//       pro trpaslika ve stene").
//   (3) rameno dela DVE VECI NARAZ: prida moznost utect A odebere „zustat".
//       ⇒ noc nemuze rict, ktera pulka skodila. Uzivatel 03.09.: „to je proti
//         zasade jedna zmena a kontrola."
//   ⭐ Meri se OBE VETVE, jinak je cislo neinterpretovatelne: „utek ma X %
//     turnoveru" nic nerika bez „zustat ma Y %".
thread_local long g_q3EscTried = 0, g_q3EscTurnover = 0;
// ⭐ Rozpad turnoveru UVNITR uteku. Celkovy rozpad (POHYB/TURNOVER-PRICINA)
//   je pres cely beh vcetne bezne chuze, takze se utekum PRIPSAT NESMI.
//   Tady se citace ctou tesne pred chuzi a tesne po ni, takze rozdil patri
//   vyhradne tomuhle jednomu makru.
thread_local long g_q3EscDodge = 0, g_q3EscGfi = 0;
// Kolikrat se utek NENABIDL, protoze by v prumeru stal vic nez jednu aktivaci.
thread_local long g_q3EscTooRisky = 0;
// Kolikrat pojistku zabrala ZED (telo drzi hrozbu, ktera mi ohrozuje mic/nosice).
thread_local long g_q3StayWall = 0;
// ⭐ 03.09.: rameno Q3-O ODEBIRA nabidku "zustat". `armChangedOffer` tikne
//   jednou za hrace at rameno udela jednu vec nebo obe, takze se z nej
//   NEDA precist, jak casto se odebiralo. Vlastni citac -- jinak by noc
//   Q3-O merila zmenu, jejiz objem nezname.
thread_local long g_q3StayRemoved = 0;
thread_local long g_q3StayTried = 0, g_q3StayTurnover = 0;

thread_local long g_standEscapeOffered = 0;
thread_local long g_standEscapeImpossible = 0;

// ============================================================================
// Q3 KROK B (31.08.2026): OCENENI TRI VETVI VSTAVANI -- rameno, default OFF.
//
// ⭐ DOKTRINA (uzivatel, 20.08. a znovu 30.08.): vetev se oceni NEJSILNEJSI
//   odpovedi, kterou souper OPRAVDU MA, omezenou vzacnosti zdroje:
//     blitz 1/kolo · faul 1/kolo (zvlastni pridel) · BLOK NEOMEZENE
//   ⇒ poradi nejhorsi odpovedi na tri vetve vstavani:
//     vstat a zustat vedle -> BLOK ZDARMA (neomezeny)      nejhorsi
//     vstat a odejit       -> BLITZ (1/kolo, jen na dosah) stredni
//     zustat lezet         -> FAUL (1/kolo, zvlast)        nejlevnejsi
//
// ⭐ ZMERENO 31.08. (evidence/q3_standup_response_20260831.txt), takze to
//   NENI uvaha: na vstale hrace dopada odveta z 78,2 % jako BLOK a jen
//   z 21,8 % jako blitz, a 54,7 % ran konci srazenim. Kdyby to bylo
//   obracene, tohle rameno by nemelo duvod existovat.
//
// ⛔ RAMENO NEDELA "vzdy utec". Bere jen vetev, kterou doktrina oznacuje za
//   PRISNE NEJHORSI a u ktere zaroven existuje nahrada: vstat a zustat vedle
//   soupere, ktery ma MightyBlow / Claw / PilingOn (uzivatel 30.08.: "vstat
//   vedle nekoho s MB je jeste horsi nez jen vstat vedle nekoho"), kdyz je
//   kam utect. Bez uteku se nabidka NEBERE -- alternativa by byla zustat
//   lezet a to je absence nabidky, ne jina nabidka.
// ⚠️ "Zustat lezet" ma vlastni cenu (chybejici telo v kleci), kterou tahle
//   meridla NEZMERI. Proto se rameno drzi jen tam, kde je nahrada.
// ============================================================================
// ⛔ M14b (01.09.2026) -- NASAZENO DO PRODUKCE 09.09.2026, nepodmineny.
//   Puvodni plocha cena (K=2 TZ, K=1 GFI) byla ZAMITNUTA dvema merenimi
//   (parove A/B -0,1667 +- 0,1076; hladova chuze z 97,6 % uz optimalni).
//   Opravena na pravdepodobnostni cenu (viz pathfinder.cpp, dve kola
//   kalibrace 08.-09.09.), sonda 09.09. na 80 parech vysla na win-rate
//   nerozhodnuta (-0,0250 +- 0,0235), ale mechanismova metrika
//   (`takeBlitzOutcome`, action_resolver.cpp) potvrdila, ze uspesnost
//   bloku je nezmenena (~46 % obe politiky) a BFS dokoncuje vic blitzu --
//   kod dela to, co ma. Nasazeno na tomhle zaklade (stejne zduvodneni jako
//   P9c, `c10caee2`), ne na prokazanem chess zisku z rozhodne noci.
//   Prepinac (`setBlitzPathArm`/`blitzPathArm`/`g_blitzPath`) odstranen.

// ⭐ M13 NASAZENO 02.09.2026 — rameno `setProneActionArm` odebrano po noci
// 01.->02.09. (2 400 paru): +0,0048 +- 0,0084, tedy neodlisitelne od nuly.
// Citac picku ZUSTAVA jako DIAGNOSTIKA (tyz princip jako cageSnapshot,
// T5.34: meridlo nesmi viset na tom, jestli se rozhoduje) -- rika, jak casto
// lezici hraci vubec jednaji, a to je udaj o desce, ne o rameni.
thread_local long g_proneActionPicks = 0;
void noteProneActionTaken() { ++g_proneActionPicks; }
long takeProneActionPicksInSearch() {
    long v = g_proneActionPicks; g_proneActionPicks = 0; return v;
}

thread_local bool g_standPricing[2] = {false, false};
thread_local long g_standPricingRepicks = 0;

void setStandUpPricingArm(TeamSide side, bool on) {
    g_standPricing[side == TeamSide::HOME ? 0 : 1] = on;
}

// ⭐⭐⭐ Q3 KROK D (03.09.2026): RAMENO ROZDELENO NA DVE.
//   Uzivatel 03.09.: „Q3 porovnava hodne veci naraz — to je proti zasade
//   jedna zmena a kontrola." Mel pravdu a kod si to sam priznaval
//   („rameno dela DVE veci"). Noc 02.->03.09. proto nemohla rict, ktera
//   pulka zpusobila -0,0933.
//
//   Q3-N (`standUpEscapeArm`)  = jen PRIDA nabidku „vstat a odejit",
//     vcetne ceny dodge a pojistky. Nabidka „zustat" se NIKDY neodebira.
//   Q3-O (`standUpRemoveStayArm`) = teprve ODEBIRA „zustat", kdyz je utek
//     levnejsi a nejde o zed. ⛔ Bez Q3-N nema smysl a sam se nezapina.
//
//   ⇒ Dve noci misto jedne, ale prvni z nich konecne rekne neco, co jde
//     priradit. Puvodni `standUpPricingArm` zustava jako „obe naraz",
//     aby sla vcerejsi noc reprodukovat.
thread_local bool g_standUpEscapeArm[2] = {false, false};
thread_local bool g_standUpRemoveStayArm[2] = {false, false};

// ⭐⭐⭐ W-GFI (04.09.2026, NASAZENO DO PRODUKCE 09.09.2026, nepodmineny).
//   Volny hrac miřici na REPOZICI (bezpecnost/screen/marker/roh) dřív GFI
//   NIKDY nedostal -- pausalni zakaz, presne tvar vady jako Q3 pred
//   rozdelenim. Nahrazeno POCITANOU cenou: GFI se povoli jen kdyz
//   `P_fail(cela cesta) * zbyvajici aktivace < 1` (tyz tvar jako Q3-N).
//   Cena neni "telo na zemi" -- selhany GFI je VZDY turnover
//   (move_handler.cpp:216), tedy stoji VSECHNY zbyvajici aktivace tymu.
//   Mechanismus opraven ve trech kolech 09.09. (chuze na BFS, gap na
//   skutecnou cestu misto prime vzdalenosti, riziko na CELOU cestu vcetne
//   dodge pres tacklezony, ne jen GFI) -- z povolenych GFI dosel na cil
//   85,3 %, turnover jen 14,7 % (drive 71,9/28,1, jeste drive 22,0/24,5 na
//   rozbite chuzi). Win-rate sonda (80 paru) vysla nerozhodnuta a hlucna
//   (viz task_queue.md, W-GFI) -- nasazeno na mechanismovem dokladu a
//   uzivatelove doktrine (*„s GFI trpaslik dojde s micem k TD casteji nez
//   bez -- stoji za riziko"*), stejny duvod jako M14b/P9c, ne na
//   prokazanem chess zisku. Přepinac odstranen.
// ⭐ "rameno jednalo" pro tenhle arm: kolikrat GFI skutecne povolilo krok
//   navic, ktery by bez ramene nebyl. Musi se napojit i na cislo modu v
//   harnessu (viz `modeHasArmSignal/Counter`, oprava 03.09. -- treti
//   vyskyt tehoz tvaru za tri dny), jinak leak test krici na vlastni rameno.
thread_local long g_repositionGfiGranted = 0;
// ⭐ Rozpad prilezitosti: kolikrat gap>0 vubec nastal (jen kdyz je rameno
//   zapnute -- viz volajici kod), a z toho kolikrat cena rekla "moc drahe".
//   `granted + tooRisky` MUSI souhlasit s `opportunity` -- pozitivni kontrola,
//   stejny tvar jako W-DOSAH BLOKOVANO/NIKDY (03.-04.09.).
thread_local long g_repositionGfiOpportunity = 0;
thread_local long g_repositionGfiTooRisky = 0;
// 09.09.2026 (PREREG_CHECKLIST): MĚŘIT PŘÍMO TO, CO ARM DĚLÁ, ne jen "kolikrát
// se rozhodl" -- z granted případů, kolik SKUTEČNĚ dojde na cíl a kolik
// skončí turnoverem (GFI padne). Bez tohohle by šlo znát jen frekvenci
// rozhodnutí, ne jeho cenu/přínos.
thread_local long g_repositionGfiReached = 0, g_repositionGfiTurnover = 0;
// ⭐ ROZPAD ZBYTKU (09.09.2026) (ani dosel, ani
//   turnover) podle toho, ktery g_mw* bucket u tehle konkretni chuze tikl:
//   LIMIT = dosel pohyb (podporuje hypotezu "gap je prima vzdalenost, ne
//   skutecna cesta"), NOSTEP = BFS nenasla zadne zlepseni (genuinne
//   zablokovany cil), OTHER = zbytek pripadu (nemel by prakticky nastat).
thread_local long g_repositionGfiZbytekLimit = 0, g_repositionGfiZbytekNoStep = 0,
                  g_repositionGfiZbytekOther = 0;
// ⭐ Uzivatel 09.09.: „26 % turnover je dost -- je to GFI nebo dodge?"
//   Rozpad prislusnosti turnoveru z granted-GFI pokusu podle prvniho
//   priciny, ktera se lisi (takeMoveTurnoverCause pred/po, stejny vzor
//   jako Q3 vyse).
thread_local long g_repositionGfiTurnoverDodge = 0, g_repositionGfiTurnoverGfi = 0,
                  g_repositionGfiTurnoverOther = 0;

void takeRepositionGfiStats(long* out5) {
    out5[0] = g_repositionGfiOpportunity;
    out5[1] = g_repositionGfiGranted;
    out5[2] = g_repositionGfiTooRisky;
    out5[3] = g_repositionGfiReached;
    out5[4] = g_repositionGfiTurnover;
    g_repositionGfiOpportunity = g_repositionGfiGranted = g_repositionGfiTooRisky
        = g_repositionGfiReached = g_repositionGfiTurnover = 0;
}
void takeRepositionGfiZbytekBreakdown(long* out3) {
    out3[0] = g_repositionGfiZbytekLimit;
    out3[1] = g_repositionGfiZbytekNoStep;
    out3[2] = g_repositionGfiZbytekOther;
    g_repositionGfiZbytekLimit = g_repositionGfiZbytekNoStep = g_repositionGfiZbytekOther = 0;
}
void takeRepositionGfiTurnoverCause(long* out3) {
    out3[0] = g_repositionGfiTurnoverDodge;
    out3[1] = g_repositionGfiTurnoverGfi;
    out3[2] = g_repositionGfiTurnoverOther;
    g_repositionGfiTurnoverDodge = g_repositionGfiTurnoverGfi = g_repositionGfiTurnoverOther = 0;
}

void setStandUpEscapeArm(TeamSide side, bool on) {
    g_standUpEscapeArm[static_cast<int>(side)] = on;
}
bool standUpEscapeArm(TeamSide side) {
    // Q3-N je zapnute i tehdy, kdyz bezi stare slepene rameno.
    return g_standUpEscapeArm[static_cast<int>(side)] || standUpPricingArm(side);
}
void setStandUpRemoveStayArm(TeamSide side, bool on) {
    g_standUpRemoveStayArm[static_cast<int>(side)] = on;
}
bool standUpRemoveStayArm(TeamSide side) {
    // ⛔ Odebirani „zustat" bez nabidnuteho uteku by hrace jen uveznilo.
    return standUpEscapeArm(side)
        && (g_standUpRemoveStayArm[static_cast<int>(side)] || standUpPricingArm(side));
}

bool standUpPricingArm(TeamSide side) {
    return g_standPricing[side == TeamSide::HOME ? 0 : 1];
}

// Tika jen kdyz rameno OPRAVDU zmenilo nabidku (vzalo vetev "vstat a zustat").
// Nula pres matchup = obe ramena nabidla totez => nulovy test.
long takeStandUpPricingRepicksInSearch() {
    long v = g_standPricingRepicks; g_standPricingRepicks = 0; return v;
}

long takeStandOfferedInSearch() {
    long v = g_standOffered; g_standOffered = 0; return v;
}
long takeStandOfferedNextToEnemyInSearch() {
    long v = g_standOfferedNextToEnemy; g_standOfferedNextToEnemy = 0; return v;
}
long takeStandOfferedNextToHitterInSearch() {
    long v = g_standOfferedNextToHitter; g_standOfferedNextToHitter = 0; return v;
}

// ⭐ Q3: [0] utek zkusen [1] z toho TURNOVER [2] „vstat a zustat" zkuseno [3] z toho TURNOVER
void takeQ3StandUpCost(long* out9) {
    out9[0]=g_q3EscTried;  out9[1]=g_q3EscTurnover;
    out9[2]=g_q3StayTried; out9[3]=g_q3StayTurnover;
    out9[4]=g_q3EscDodge;  out9[5]=g_q3EscGfi;
    out9[6]=g_q3EscTooRisky;
    out9[7]=g_q3StayWall;
    out9[8]=g_q3StayRemoved;
    g_q3EscTried=g_q3EscTurnover=g_q3StayTried=g_q3StayTurnover=0;
    g_q3EscDodge=g_q3EscGfi=g_q3EscTooRisky=g_q3StayWall=0;
    g_q3StayRemoved=0;
}

long takeStandEscapeOfferedInSearch() {
    long v = g_standEscapeOffered; g_standEscapeOffered = 0; return v;
}

long takeStandEscapeImpossibleInSearch() {
    long v = g_standEscapeImpossible; g_standEscapeImpossible = 0; return v;
}

thread_local long g_advanceResigned = 0;        // smyčka stáhla steps na 0
thread_local long g_advanceResignedButSideFree = 0;  // ...a přitom bylo volno vedle

long takeAdvanceResignedInSearch() {
    long v = g_advanceResigned; g_advanceResigned = 0; return v;
}
long takeAdvanceResignedButSideFreeInSearch() {
    long v = g_advanceResignedButSideFree; g_advanceResignedButSideFree = 0; return v;
}

// ⭐⭐⭐ KLEC/P9 (10.09.2026): KTERA VETEV VYBRALA CIL NOSICE?
//   P9 ma zmereny strop „pole, ze ktereho vyjde plna cista klec a na jehoz
//   rohy dosahnou ctyri nase tela, existuje v 95,6 % kol -- plnime 2,7 %".
//   ⛔ Nez se do vyberu cile prida klecove kriterium, musi se vedet, KDE se
//     ten cil vlastne bere: `armChoseSquare` je za ramenem `cageAwareAdvance`,
//     ktere je DEFAULT OFF, takze v produkci rozhoduje bud primkova smycka,
//     nebo 2D zaloha (M12/A+C). Opravovat vetev, ktera nebezi, je presne ta
//     chyba, kterou dnesek uz jednou nachytal u `cage_advance.cpp`.
thread_local long g_advTgtLine = 0;      // cil dala PRIMKOVA smycka
thread_local long g_advTgtSquare = 0;    // cil dala 2D zaloha (M12/A+C)
thread_local long g_advTgtNone = 0;      // ADVANCE rezignoval uplne
thread_local long g_advTgtLineCage = 0;  // K3: sken PREBIL primku (stejny postup, cistsi rohy)
long takeAdvanceTargetCageOverrode() { long v=g_advTgtLineCage; g_advTgtLineCage=0; return v; }
long takeAdvanceTargetSourceLine()   { long v=g_advTgtLine;   g_advTgtLine=0;   return v; }
long takeAdvanceTargetSourceSquare() { long v=g_advTgtSquare; g_advTgtSquare=0; return v; }
long takeAdvanceTargetSourceNone()   { long v=g_advTgtNone;   g_advTgtNone=0;   return v; }

thread_local bool g_cageAwareAdvance[2] = {false, false};
thread_local long g_cageAwareAdvancePicks = 0;
// ⭐ REPICKY KLECOVÉHO KRITÉRIA (30.08.2026) -- vlastní čítač pro (B).
// ⛔ PROČ NESTAČÍ `g_cageAwareAdvancePicks`: tiká i PLACEBU, protože oba
//   projdou týž blok. V běhu „rameno proti placebu" (mode 12) by tedy obě
//   strany hlásily „rameno jednalo" a leak test i jmenovatel by ztratily
//   smysl. Tenhle čítač tiká, JEN kdyz kritérium ZMĚNILO VOLBU oproti tomu,
//   co by se vybralo bez něj -- táž oprava, jakou dostalo P35 (25.08.)
//   a B2 (27.08.) z téhož důvodu.
thread_local long g_cageCritRepicks = 0;

thread_local bool g_placeboAdvance[2] = {false, false};

void setCageAwareAdvanceArm(TeamSide side, bool on) {
    const int i = side == TeamSide::HOME ? 0 : 1;
    g_cageAwareAdvance[i] = on;
    // P40: the two arms differ by ONE predicate, so having both on would
    // measure their sum and call it either name. Turning one on clears the
    // other by construction rather than by remembering to.
    if (on) g_placeboAdvance[i] = false;
}

// P40 placebo: same search, no cage criterion. Shares the pick counter with
// P38 on purpose -- the counter answers "did the arm move the target square",
// which is the same question for both, and a matchup with zero picks is a null
// arm either way.
void setPlaceboAdvanceArm(TeamSide side, bool on) {
    const int i = side == TeamSide::HOME ? 0 : 1;
    g_placeboAdvance[i] = on;
    if (on) g_cageAwareAdvance[i] = false;
}

bool placeboAdvanceArm(TeamSide side) {
    return g_placeboAdvance[side == TeamSide::HOME ? 0 : 1];
}

bool cageAwareAdvanceArm(TeamSide side) {
    return g_cageAwareAdvance[side == TeamSide::HOME ? 0 : 1];
}

long takeCageAwareAdvancePicksInSearch() {
    long v = g_cageAwareAdvancePicks;
    g_cageAwareAdvancePicks = 0;
    return v;
}

long takeCageCritRepicksInSearch() {
    long v = g_cageCritRepicks; g_cageCritRepicks = 0; return v;
}



void setLeapWalkArm(TeamSide side, bool on) {
    g_leapWalk[side == TeamSide::HOME ? 0 : 1] = on;
}

bool leapWalkArm(TeamSide side) {
    return g_leapWalk[side == TeamSide::HOME ? 0 : 1];
}

long takeLeapWalkPicksInSearch() {
    long v = g_leapWalkPicks;
    g_leapWalkPicks = 0;
    return v;
}


// ⛔ 30.08.: čítače ramene B2 odstraněny spolu s ramenem. 01.09. totéž pro
// P35 (`g_blitzLandingRepicks`) -- rameno nasazeno, čítač odešel s ním.
// Poučení z obou ale PLATÍ a drží se u `g_proneActionPicks`
// a `g_standPricingRepicks`: čítač musí tikat, jen když se ZMĚNILA VOLBA,
// ne když se jen lišila cena -- jinak noc hlásí „rameno jednalo" o rameni,
// které se jen dívalo.


// ⭐ DIAGNOSTIKA, NE RAMENO (30.08.2026). Vypínač `setWrestlePricingArm` padl
// spolu s nasazením ceny -- čítač zůstal. Je to týž princip jako u `T5.34`
// (`cageSnapshot`): MĚŘIDLO NESMÍ VISET NA TOM, JESTLI SE ROZHODUJE. Bez něj
// by na otázku „jak často vůbec oceňujeme blok proti obránci, který Wrestle
// POUŽIJE" neuměl odpovědět nikdo -- a nula z chybějícího měřidla se od nuly
// z chybějícího jevu nepozná.
thread_local long g_wrestleDefenderPriced = 0;

long takeWrestleDefenderPricedInSearch() {
    long v = g_wrestleDefenderPriced;
    g_wrestleDefenderPriced = 0;
    return v;
}

// ⭐ DIAGNOSTIKA, NE RAMENO (07.09.2026). Vypinac `setBlitzContinuationArm`
// padl spolu s nasazenim M1/N10 -- citac zustal, tyz princip jako u ceny
// Wrestle (B2, 30.08.) a u picku lezicich (M13, 02.09.): MERIDLO NESMI VISET
// NA TOM, JESTLI SE ROZHODUJE. Tika tri veci, ktere jsou od ted vlastnost
// desky, ne ramene: aktivace nechana otevrena, follow-up odmitnut, ustup
// nabidnut. Bez nej by na otazku „jak casto blitzujici vubec pokracuje"
// neumel odpovedet nikdo -- a nula z chybejiciho meridla se od nuly
// z chybejiciho jevu nepozna.
thread_local long g_blitzContinuationEvents = 0;

void noteBlitzContinuationEvent() { ++g_blitzContinuationEvents; }

long takeBlitzContinuationEventsInSearch() {
    long v = g_blitzContinuationEvents;
    g_blitzContinuationEvents = 0;
    return v;
}

// ⭐⭐ KLEC/K5 (10.09.2026): ustup NOSICE po vlastnim blitzu -- DVA citace,
//   protoze nabidka je OCENENA a jeden citac by o pricine nuly nerekl nic.
//   ELIGIBLE = jmenovatel: nosic blitzoval, STOJI V KONTAKTU a ma pohyb.
//   OFFERED  = z toho ty, ktere presly cenou (Q3 mez `P_fail * zbyvajici < 1`).
//   ⛔ Rozdil ELIGIBLE-OFFERED ma DVE priciny naraz: „nebylo kam" (zadne
//     volne pole mimo vsechny tacklezony) a „prilis drahe". Kdo bude cist
//     nulu OFFERED, musi je odlisit jinak (napr. K5 sondou), ne z tehle
//     dvojice -- rika se to tady, aby se to necetlo jako jedna pricina.
//   ⭐ Bez jmenovatele by nula OFFERED byla necitelna
//     ([[feedback_zero_needs_a_positive_control]]), bez tisku v harnessu by
//     citac byl past ([[feedback_arm_counter_needs_mode_wiring]]).
thread_local long g_carrierRetreatEligible = 0;
thread_local long g_carrierRetreatOffered  = 0;
long takeCarrierRetreatEligibleInSearch() {
    long v = g_carrierRetreatEligible;
    g_carrierRetreatEligible = 0;
    return v;
}

long takeCarrierRetreatOfferedInSearch() {
    long v = g_carrierRetreatOffered;
    g_carrierRetreatOffered = 0;
    return v;
}

long takeDauntlessOfferEvalsInSearch() {
    long v = g_dauntlessOffers;
    g_dauntlessOffers = 0;
    return v;
}

// 2026-08-17 (P21): the same instrument for the hand-off swap. The corpus logs
// ZERO hand-offs in 3000 games while the situation the swap was written for
// occurs in at least 329 of our turns and the policy takes it in 18.3 % of
// planted positions. "Never offered" and "offered and never chosen" are
// different defects with different fixes -- the first is the gate, the second
// is the leaf evaluation -- and nothing could tell them apart.
thread_local long g_handOffOffers = 0;

long takeHandOffOfferEvalsInSearch() {
    long v = g_handOffOffers;
    g_handOffOffers = 0;
    return v;
}

// Count block dice for attacker vs defender
// attPos: the square the attacker throws the block FROM. Defaults to where he
// stands, which is correct for a BLOCK; a BLITZ must pass the landing square,
// because that is where block_handler will count the defender's assists (P35).
// Síla útočníka po úpravách a před asistencemi (Horns +1 při blitzu). Jedno místo pro práh kostek
// i pro rozdíl sil u Dauntless (P227) — ř. 8031-8033 „before any assists but after all other modifiers“.
static int modifiedAttackST(const Player& att, bool isBlitz) {
    return att.stats.strength + (isBlitz && att.hasSkill(SkillName::Horns) ? 1 : 0);
}

static int getBlockDiceCount(const GameState& state, const Player& att, const Player& def,
                             bool isBlitz, bool dauntlessInOffer,
                             Position attPos = Position{-1, -1}, bool countOffer = true) {
    if (attPos.x < 0) attPos = att.position;
    int attST = modifiedAttackST(att, isBlitz);
    int defST = def.stats.strength;
    // Dauntless, the same way block_handler resolves it: before assists, and
    // equalising onto the opponent's pre-assist strength. Leaving it out here
    // priced a Slayer beside a Black Orc as ST3 against ST4 -- uphill, negative
    // dice, offer discarded -- for a block that resolves at equal strength 83%
    // of the time (d6 + 3 > 4 is a 2+). The Slayer was never offered a block he
    // would mostly have won the strength contest for.
    //
    // The gate takes the equalised value rather than a probability-weighted one
    // because failing the roll is not a turnover, only a worse block, and the
    // search rolls the real Dauntless die when it expands the macro. The job
    // here is to stop excluding the option, not to price it exactly.
    //
    // It matters most exactly where it is most likely: the roll is a 2+ against
    // ST4, a 3+ against ST5 and a 4+ against a ST6 Treeman -- and orcs are the
    // only side we face fielding four ST4 Black Orcs.
    if (dauntlessInOffer && att.hasSkill(SkillName::Dauntless) && defST > attST) {
        attST = defST;
        // Mechanism counter, diagnostics only. A measurement has to be able to
        // show that the thing it measures actually happened -- the hand-off run
        // this morning reported "0 hand-offs" across 3000 games because the
        // event did not exist, and read as "no effect" rather than "no change".
        // The branch is only reachable with the flag on, i.e. in the candidate
        // arm, so the count needs no per-policy plumbing.
        if (countOffer) ++g_dauntlessOffers;
    }
    int attAssists = countAssists(state, def.position, att.teamSide,
                                  att.id, def.id, def.id);
    int defAssists = countAssists(state, attPos, def.teamSide,
                                  def.id, att.id, att.id);
    BlockDiceInfo info = getBlockDiceInfo(attST + attAssists, defST + defAssists);
    return info.attackerChooses ? info.count : -info.count;
}

// Fraction of a single block die's 6 faces that are bad for the attacker
// (ATTACKER_DOWN always; BOTH_DOWN too unless the attacker has Block --
// mirrors block_handler.cpp's shouldRerollBlock). A simplified proxy for
// the chooser -- doesn't model defender Block/Dodge/Tackle nuance the way
// autoChooseBlockDie's scoreFace does, deliberately: this runs on every
// macro expansion during MCTS (thousands of times per search), so it needs
// to stay cheap, not skill-exact.
// B2 (25.08.2026): `defenderCanWrestle` je druhá polovina téhle otázky a do
// 25.08. tu nebyla. BB2016 ř. 8670-8676: Wrestle položí OBA hráče "even if one
// or both have the Block skill" -- útočníkův Block ho tedy před BOTH_DOWN
// NEZACHRÁNÍ a špatné jsou obě tváře kostky, ne jedna.
// ⚠️ Wrestle je VOLBA obránce, ne mechanika. Předpokládá se, že ji použije,
// když se mu vyplatí -- což u nositele BEZ Blocku platí vždy: padl by tak jako
// tak, a Placed Prone navíc nemá hod na zbroj. Korpus to potvrzuje: 4 923
// ze 4 923 Both Down proti `Lineman +Wrestle` položilo OBĚ těla.
// ⛔ U obránce, který má Block I Wrestle, je to skutečná volba a 2/6 je pak
// PŘÍSNÝ odhad; takového nositele ale žádná korpusová sestava nemá.
static double blockDieBadFraction(bool attackerHasBlock, bool defenderCanWrestle) {
    if (defenderCanWrestle) return 2.0 / 6.0;
    return attackerHasBlock ? (1.0 / 6.0) : (2.0 / 6.0);
}

// Estimated probability that the block itself goes badly for the attacker,
// from a diceCount as returned by getBlockDiceCount (positive = attacker
// chooses N dice, negative = defender chooses N dice).
static double estimateBlockFailChance(int diceCount, bool attackerHasBlock,
                                      bool defenderCanWrestle = false) {
    int n = std::abs(diceCount);
    if (n == 0) return 1.0;
    double bad = blockDieBadFraction(attackerHasBlock, defenderCanWrestle);
    if (diceCount > 0) {
        // Attacker picks the best of n dice -> fails only if ALL n are bad.
        return std::pow(bad, n);
    }
    // Defender picks the worst-for-attacker of n dice -> fails if ANY is bad.
    return 1.0 - std::pow(1.0 - bad, n);
}

// Approximate fail-probability for the APPROACH move to a square adjacent
// to `target` -- a mover with no Dodge skill crossing a crowded midfield
// can easily be riskier than the block itself, but expandBlitz's scoring
// historically had zero visibility into this (item 14). Walks the SAME
// route the BLITZ executor will actually take (pickApproachStep, shared --
// unified per the item7 post-implementation review so the estimate can't
// drift from execution again), accumulating dodge fail chance (via
// calculateDodgeTarget) for each square left while standing in an enemy
// tackle zone, plus GFI fail chance (1/6, natural 1) for each square
// beyond movementRemaining.
// landingOut (optional): the square the mover ends up on, i.e. the square the
// blitz block is actually thrown from. Same walk as the executor -- handing it
// back here is what keeps the P35 dice estimate from drifting away from the
// route again.
// ============================================================================
// Q3 KROK B (31.08.2026): NEJHORSI SOUPEROVA ODPOVED -- POCITANA, NE MERENA.
//
// ⭐ UZIVATEL 31.08.: "souperova nejhorsi odpoved se neda overit, dokud ji
//   soupere nenaucime -- ale co je spatne na tom mit to spocitane matematikou?"
//   Nic. Naopak: MERENI odpovida na otazku o SOUPEROVI, ne o vetvi.
//   Nas souper je nase vlastni AI, takze zmerene "co udelal" je DOLNI ODHAD
//   toho, co UDELAT SLO -- a ten se zlepsi pokazde, kdyz zesili soupere, cimz
//   by se ocenení pod nohama hybalo. Pocitany worst case je na sile soupere
//   NEZAVISLY a je to konzervativni mez, presne jak doktrina zada.
//   ⇒ Meridla z q3_standup_response_20260831 tuhle funkci NEOVERUJI a nemohou;
//     ukazuji jen, ze uz i dnesni slaby souper tu vetev trestá.
//
// Vzacnost zdroju (uzivatel 30.08.): blok NEOMEZENE · blitz 1/kolo ·
// faul 1/kolo (zvlastni pridel, takze neni tak vzacny jako blitz).
// Nasobky nize proto NEJSOU ladici parametry -- rikaji, kolikrat tutez ranu
// souper OPRAVDU muze zopakovat.
// ============================================================================
namespace {

// P(obrance jde k zemi) podle poctu blokovych kostek. Zaporne = vybira souper.
double knockdownChanceFromDice(int dice) {
    switch (dice) {
        case -3: return 0.09;
        case -2: return 0.14;
        case -1: return 0.28;   // jedna kostka, vybira nas souper
        case  1: return 0.44;   // jedna kostka
        case  2: return 0.69;
        default: return dice >= 3 ? 0.83 : 0.44;
    }
}

// Nasobek za to, ze rana od TOHOHLE hrace boli vic (uzivatel 30.08.:
// "vstat vedle nekoho s MB je jeste horsi nez jen vstat vedle nekoho").
double hurtAmplifier(const Player& e) {
    double amp = 1.0;
    if (e.hasSkill(SkillName::MightyBlow)) amp += 0.35;
    if (e.hasSkill(SkillName::Claw))       amp += 0.35;
    if (e.hasSkill(SkillName::PilingOn))   amp += 0.25;
    return amp;
}

// Vzacnost: blok muze souper hodit KAZDYM sousedem a nic ho to nestoji;
// blitz jen JEDNOU za kolo, takze tuz ranu "zaplati" a nemuze ji dat jinam.
constexpr double kBlockWeight = 1.00;
constexpr double kBlitzWeight = 0.45;
constexpr double kFoulWeight  = 0.30;

} // namespace

// Kolik nas stoji, kdyz nas hrac `p` stoji (nebo lezi) na poli `q`.
// Vraci NEJSILNEJSI odpoved, kterou souper opravdu ma -- ne prumer, ne to,
// co by nas soucasny souper skutecne zahral.
static double worstReplyCost(const GameState& state, const Player& p,
                             Position q, bool standing) {
    const TeamSide mySide = p.teamSide;
    double worst = 0.0;
    // OPRAVENO 19.12.2026 (P389): kostky se počítaly s `p` na jeho SOUČASNÉM poli, i když se hodnotí pole `q`
    //   (únik, přesun) — asistence kolem `q` se nečetly. Teď `p` stojí v kopii na `q`.
    //   Kopie jen když je potřeba (kontrola P389 č. 2, LOW): `p` už na `q` stojí ⇒ bez kopie; jinak až u prvního soupeře
    //   v dosahu.
    std::optional<GameState> moved;
    auto at = [&]() -> const GameState& {
        if (q == p.position) return state;
        if (!moved) { moved.emplace(state.clone()); moved->getPlayer(p.id).position = q; }
        return *moved;
    };

    state.forEachOnPitch(opponent(mySide), [&](const Player& e) {
        if (e.state != PlayerState::STANDING || e.lostTacklezones) return;
        const int d = e.position.distanceTo(q);

        if (!standing) {
            // Lezici se NEDA blokovat ani blitzovat -- da se jen FAULOVAT,
            // a to jednou za kolo. r. 674-676 + katalog akci.
            if (d <= 1) {
                worst = std::max(worst, kFoulWeight * hurtAmplifier(e));
            }
            return;
        }

        if (d <= 1) {
            // BLOK ZDARMA: neomezeny zdroj, souper za nej neplati nicim.
            const GameState& a = at();
            const int dice = getBlockDiceCount(a, a.getPlayer(e.id), a.getPlayer(p.id), false, false);
            worst = std::max(worst, kBlockWeight * knockdownChanceFromDice(dice) * hurtAmplifier(e));
        } else if (d <= static_cast<int>(e.stats.movement) + maxGfiSquares(e)) {
            // BLITZ: dosah vcetne GFI (P37), ale jen JEDEN za kolo.
            // OPRAVENO 19.12.2026 (P389, kontrola M3; uživatel: „vždy musí počítat z místa sousedícího s cílem blocku
            //   při blitzu“): kostky se braly z pole, kde soupeř stojí, a jako blok (bez Horns). Teď se ČTOU z nejlepšího
            //   volného pole vedle `q` (soupeř si dopad vybere), jako blitz. Bez hledání cesty (nejhorší se čte).
            const GameState& a = at();
            const Player& pq = a.getPlayer(p.id);
            int dice = 0;
            bool from = false;
            for (int dx = -1; dx <= 1; ++dx)
                for (int dy = -1; dy <= 1; ++dy) {
                    const Position s{static_cast<int8_t>(q.x + dx), static_cast<int8_t>(q.y + dy)};
                    if ((dx == 0 && dy == 0) || !s.isOnPitch()) continue;
                    const Player* occ = a.getPlayerAtPosition(s);
                    if (occ && occ->id != e.id) continue;
                    const int ds = getBlockDiceCount(a, a.getPlayer(e.id), pq, true, false, s);
                    dice = from ? std::max(dice, ds) : ds;
                    from = true;
                }
            if (!from) return;   // kolem `q` není volné pole ⇒ blitz nemá odkud
            worst = std::max(worst, kBlitzWeight * knockdownChanceFromDice(dice) * hurtAmplifier(e));
        }
    });
    return worst;
}

double worstReplyCostForTest(const GameState& state, const Player& p, Position q) {
    return worstReplyCost(state, p, q, true);
}

// ⭐ P211 (uživatel 15.10.2026: „s gutter runnery utéct z dosahu, ať se nenechají mlátit — stejné
//   pravidlo platí i pro elfy s Dodge, obecně agilní“). Změřeno (evidence/p156b_20261015): gutter
//   runner, který tah začal v kontaktu a tah skončil bez turnoveru, nedostal 233× žádný přesun.
//   Agilní (Dodge nebo AG 4+) stojící hráč v kontaktu dostane přesun na pole bez cizí tacklezony,
//   ne na kraj hřiště:
//   - v útoku (míč máme my) tam, kam soupeř dosáhne nejslabší ranou (`worstReplyCost`, i mimo dosah
//     blitzu);
//   - v obraně (uživatel 15.10.: „elfové mají utíkat z kontaktu do 2col obrany“; P132, partie 02.10.:
//     „přední řada s JEDNÍM prázdným polem od soupeře, druhá hned za ní“, hloubka = minimum, které
//     vynutí blitz místo bloku) do sloupce o dva za čelem soupeřů, se kterými je v kontaktu, nebo
//     do sloupce hned za ním; přednost má přední.
//   ⛔ 15.10. (A/B p211_20261015: turnoverů z útěků 18 → 47) útěk až NA KONCI TAHU (`endOfTurnEscape`,
//   uživatel: „útěk z kontaktu až na konec tahu“) — turnover pak nestojí žádnou aktivaci spoluhráčů.
//   {-1,-1} = není kam, nebo by to nepomohlo.
// P219b: cena za to, že odskokem pustíme soupeře ze své tackle zóny. Návrh 0,15 počítal i blitz na novém poli,
// ten je ale už v `worstReplyCost` nového pole (obrana: 0,45 × 0,44 = 0,20) ⇒ 0,05: AG4 proti stejné síle
// odskočí (0,33 < 0,39), AG3 zůstane (0,46), AG3 proti Mighty Blow odskočí (0,51 < 0,54) — jak chce uživatel.
constexpr double kReleaseCost = 0.05;

int sidelineRowsAgainst(const GameState& state, TeamSide side) {
    bool oppFrenzy = false;
    state.forEachOnPitch(side == TeamSide::HOME ? TeamSide::AWAY : TeamSide::HOME,
                         [&](const Player& o) { oppFrenzy = oppFrenzy || o.hasSkill(SkillName::Frenzy); });
    return oppFrenzy ? 2 : 1;
}

static Position agileEscapeSquare(const GameState& state, const Player& p) {
    // P219b (uživatel 19.10.2026: „AG 3 bez dodge je samo na hraně a elfové s AG 4 mají odskakovat skoro
    //   všude“; „AG 3 by mělo dodgovat jen pokud např. stojí u MB“; „AG3 bez dodge jo proti MB“; „umíš
    //   porovnat rizika — porovnej — přepočti“ → „ano — přepiš to tak“). Dosud odskakoval jen Dodge nebo
    //   AG 4+ a vždy. Teď kdokoli, ale jen když se odskok vyplatí: úhyb selže × pád (1,0) + vyjde × nejhorší
    //   rána na novém poli < nejhorší rána na místě − cena za puštění soupeře ze zóny (kReleaseCost).
    if (!extraFeatureOn(kP219bEscapeByRisk) && !p.hasSkill(SkillName::Dodge) && p.stats.agility < 4) return {-1, -1};
    const int budget = p.movementRemaining;
    if (budget <= 0) return {-1, -1};
    const TeamSide mySide = p.teamSide;
    const bool offense = state.ball.isHeld && state.ball.carrierId > 0 &&
                         state.getPlayer(state.ball.carrierId).teamSide == mySide;
    // obrana: směr k naší zóně a čelo soupeřů v kontaktu s hráčem
    const int dir = endzoneX(opponent(mySide)) > p.position.x ? 1 : -1;
    int front = -1;
    for (const Position& a : p.position.getAdjacent()) {
        const Player* o = a.isOnPitch() ? state.getPlayerAtPosition(a) : nullptr;
        if (!o || o->teamSide == mySide || o->state != PlayerState::STANDING) continue;
        if (front < 0 || (o->position.x - front) * dir > 0) front = o->position.x;
    }
    const double stayCost = worstReplyCost(state, p, p.position, true);
    struct Cand { int column; double cost; int steps; Position pos; };
    std::vector<Cand> cands;
    // OPRAVENO 8. 12. 2026 (review, týž princip jako P345) — tady bylo jen „ne na řadu 0/14“; doktrína P131 (uživatel
    //   03.10.: „a když mám frenzy tak ne ani o jedno vedle“) proti Frenzy zakazuje i řadu 1/13.
    const int edgeRows = sidelineRowsAgainst(state, mySide);
    for (int dx = -budget; dx <= budget; ++dx) {
        for (int dy = -budget; dy <= budget; ++dy) {
            const Position c{static_cast<int8_t>(p.position.x + dx), static_cast<int8_t>(p.position.y + dy)};
            if (!c.isOnPitch() || withinSidelineRows(c.y, edgeRows)) continue;   // ne na kraj (vytlačení do publika)
            if (state.getPlayerAtPosition(c) != nullptr) continue;
            if (countTacklezones(state, c, mySide) > 0) continue;
            int column = 0;
            if (!offense) {
                column = (c.x - front) * dir - 2;                     // 0 = přední řada, 1 = druhá
                if (column < 0 || column > 1) continue;
            }
            // Uživatel 16.10.2026 (review P212 (4)): „od nosiče a míče utíkat nemá“ — při volném míči
            // útěk nesmí hráče od míče vzdálit.
            if (!state.ball.isHeld && state.ball.position.isOnPitch() &&
                c.distanceTo(state.ball.position) > p.position.distanceTo(state.ball.position)) continue;
            const double cost = worstReplyCost(state, p, c, true);
            if (offense && cost >= stayCost - 1e-9) continue;          // v útoku jen tam, kde to pomůže
            if (extraFeatureOn(kP219bEscapeByRisk) && cost >= stayCost - kReleaseCost) continue;   // P219b: nemá smysl
            cands.push_back({column, cost, p.position.distanceTo(c), c});
        }
    }
    // obrana: co nejkratší odskok (zůstat v řadě, ne utéct o šest řad stranou a nechat díru —
    // zachyceno na skavenech 15.10.), slabší odpověď až při shodě; útok: slabší odpověď napřed
    std::sort(cands.begin(), cands.end(), [offense](const Cand& a, const Cand& b) {
        return offense ? std::tie(a.cost, a.steps) < std::tie(b.cost, b.steps)
                       : std::tie(a.column, a.steps, a.cost) < std::tie(b.column, b.steps, b.cost);
    });
    const Position avoid = state.ball.isHeld ? Position{-1, -1} : state.ball.position;
    int tries = 0;
    for (const Cand& c : cands) {
        if (++tries > 8) break;   // cesta (BFS) jen k nejlepším polím
        // P219b: riziko odskoku (pád = jisté sražení) proti riziku zůstat. P395a měřidlo: místo 5.
        const bool go = p395aDecide(5, p, [&] {
            const double fail = pathFailProb(state, p, c.pos, budget, avoid);
            if (fail < 0.0) return false;
            return !(extraFeatureOn(kP219bEscapeByRisk) && fail * 1.0 + (1.0 - fail) * c.cost >= stayCost - kReleaseCost);
        });
        if (!go) continue;
        return c.pos;
    }
    return {-1, -1};
}

// P211e: nejbližší pole k `around` (do 3 polí), které neleží v cizí tacklezoně, je volné a není na
// kraji hřiště; při shodě blíž hráči. {-1,-1} = žádné.
static Position nearestSquareOutOfContact(const GameState& state, Position around, const Player& p) {
    const int edgeRows = sidelineRowsAgainst(state, p.teamSide);   // 8.12.2026: proti Frenzy i řada 1/13 (P131)
    for (int r = 0; r <= 3; ++r) {
        Position best{-1, -1};
        int bestFromPlayer = 999;
        for (int dx = -r; dx <= r; ++dx) {
            for (int dy = -r; dy <= r; ++dy) {
                if (std::max(std::abs(dx), std::abs(dy)) != r) continue;
                const Position c{static_cast<int8_t>(around.x + dx), static_cast<int8_t>(around.y + dy)};
                if (!c.isOnPitch() || withinSidelineRows(c.y, edgeRows)) continue;
                const Player* occ = state.getPlayerAtPosition(c);
                if (occ && occ->id != p.id) continue;
                if (countTacklezones(state, c, p.teamSide) > 0) continue;
                const int d = p.position.distanceTo(c);
                if (d < bestFromPlayer) { bestFromPlayer = d; best = c; }
            }
        }
        if (best.x >= 0) return best;
    }
    return {-1, -1};
}

static double estimateApproachFailChance(const GameState& state, const Player& mover,
                                          Position target, Position* landingOut = nullptr) {
    if (landingOut) *landingOut = mover.position;
    // OPRAVENO 19.12.2026 (kontrola A4+P380, nález 4): sousedící = 0 i u ležícího s MA ≤ 3 — po vstání mu nezbude pole
    //   (ř. 690-695) a blok v blitzu stojí jedno (ř. 550) ⇒ GFI, pád = turnover. Hod na vstání (MA < 3) není turnover ⇒
    //   ten v `estimateBlitzOdds` jako ztráta úspěchu.
    // OPRAVENO 19.12.2026 (nezávislá kontrola P387, LOW): GFI pevně 1/6 — ve vánici padá na 1–2 (ř. 1701-1703, `gfiTarget`).
    //   Přehoz (Sure Feet, týmový) se v tomhle odhadu nepočítá nikde (záměrně opatrný odhad), proto ani tady. Pozor:
    //   odhad cesty (`gfiSuccess`, pathfinder.cpp) Sure Feet od P395a (22.12.2026) počítá ⇒ tytéž cesty tu vycházejí
    //   rizikovější než při čtení cesty (kontrola P395a, nález 7 — sjednocení je úkol P395i).
    const double gfiFail = (gfiTarget(state.weather) - 1) / 6.0;
    if (mover.position.distanceTo(target) <= 1) return movementAfterStandUp(mover) - 1 < 0 ? gfiFail : 0.0;

    Position cur = mover.position;
    // The blitz block itself costs 1 MP (CRP) -- reserve it so a
    // budget-tight approach correctly prices the trailing GFI risk.
    // ⛔⛔ M13b (01.09.2026): LEZICIMU SE MUSI ODECIST VSTANI.
    //   Do dneska tu stalo `mover.movementRemaining - 1`, takze lezici MA6 se
    //   ocenil, jako by mel po rezerve na blok PET poli -- ma DVE (r. 690-695,
    //   vstani stoji tri). GFI riziko proto zacalo pricitat o TRI pole pozdeji
    //   a lezici blitzer se jevil BEZPECNEJSI, NEZ JE.
    //   Do 31.08. to byla spici vada (lezici blitzovat nesmel); M13 ji
    //   probudila -- tataz trida jako Bone Head hozeny za kazde pole, kterou
    //   probudilo P45. Bez teto opravy by noc 01.09. merila M13 PRIZNIVEJI,
    //   nez zaslouzi, protoze planovac lezici blitzery podcenuje v riziku.
    int moveLeft = movementAfterStandUp(mover) - 1;
    double failChance = 0.0;
    // ⭐ M6/B3(a) (09.09.2026): DOVEDNOST DODGE JE REROLL, A CENA O NEM MUSI VEDET.
    //   r. 8078-8090: "is allowed to re-roll the D6 if he fails to dodge out of
    //   any of an opposing player's tackle zones. However, the player may only
    //   re-roll ONE failed Dodge roll PER TURN." Limit je NA HRACE, ne na tym --
    //   zadna kolize s akcemi ostatnich, takze se da ocenit dopredne po krocich.
    //   Do dneska tudy prochazela hola pravdepodobnost, takze skaven/elf s Dodge
    //   se do vyberu blitzujiciho hlasil PRESNE TAK RIZIKOVE jako trpaslik bez ni.
    //
    // ⛔⛔ REROLL SE UTRATI AZ ZA SELHANY HOD, NE ZA PRILEZITOST K NEMU.
    //   Prvni verze teto opravy (09.09., pred korekci) odepsala pravo na reroll
    //   na PRVNIM pripustnem kroku bez ohledu na vysledek. To je spatne: dodge,
    //   ktery vyjde uz prirozene, dovednost NEspotrebuje a reroll je dal k
    //   dispozici pro pozdejsi dodge v teze ceste. Cesta se dvema dodgi se tim
    //   ocenovala DRAZ, nez je.
    // ⇒ Proto DVOUSTAVOVY DOPREDNY PRUCHOD, ne jeden skalar:
    //     R = P(vsechny dosavadni dodge vysly PRIROZENE, reroll netknuty)
    //     S = P(vsechny dosavadni dodge vysly, ale reroll uz je pryc)
    //   Krok s prirozenou pst. selhani `p` (q = 1-p) a pripustnosti `e`
    //   (`e` = soused s Tackle tady reroll NErusi, r. 8566-8571 -- je to
    //   geometricky fakt o poli, nezavisly na tom, jestli reroll jeste je):
    //     e:  S' = R*p*q + S*q ;  R' = R*q      (z R se da selhat a rerollem se
    //                                            zachranit -> reroll se utrati)
    //     !e: S' = S*q         ;  R' = R*q      (dovednost se tu pouzit nesmi)
    //   Na konci je P(cesta prosla bez dodge-selhani) = R + S.
    // ⭐ Pro cestu, kde je `e` vsude true, se to redukuje presne na uzavreny
    //   tvar z `task_queue.md` M6·B3(a): Pi(1-p_i) * (1 + Sum p_i). Tenhle
    //   pruchod je jeho zobecneni -- zvlada i to, ze Tackle rusi dovednost jen
    //   na NEKTERYCH polich cesty, coz uzavreny tvar neumi. Test to overuje.
    // ⚠️ Hrac BEZ dovednosti jde puvodni vetvi (jeden skalar, zadny reroll),
    //   aby se jeho cena nezmenila ani o ULP -- na te je postavena nasazena
    //   cesta M14b. Matematicky by dvoustavovy pruchod dal totez (S zustane 0,
    //   R = Pi q_i), takze to nejsou dva vzorce, jen dve vetve jednoho.
    const bool hasDodge = mover.hasSkill(SkillName::Dodge);
    double rerollLive = 1.0;   // R
    double rerollGone = 0.0;   // S

    Player walker = mover;   // review P77: nese spotrebovany Break Tackle
    for (int guard = 0; guard < 20 && cur.distanceTo(target) > 1; ++guard) {
        Position next = pickApproachStep(state, mover, cur, target);
        if (next.x < 0) return 1.0;  // executor would fail the blitz outright

        if (countTacklezones(state, cur, mover.teamSide) > 0) {
            int dodgeTarget = calculateDodgeTarget(state, walker, next, cur);
            // review P77: Break Tackle jen na prvni uhyb, kde se Sila pouzije.
            spendBreakTackleOnDodge(walker);
            double dodgeFail = std::clamp((dodgeTarget - 1) / 6.0, 0.0, 5.0 / 6.0);
            if (!hasDodge) {
                failChance += dodgeFail * (1.0 - failChance);
            } else {
                const double q = 1.0 - dodgeFail;
                if (!tackleNegatesDodgeReroll(state, mover, cur)) {
                    rerollGone = rerollLive * dodgeFail * q + rerollGone * q;
                } else {
                    rerollGone = rerollGone * q;
                }
                rerollLive = rerollLive * q;   // az PO S, ktere stare R potrebuje
            }
        }
        if (moveLeft <= 0) {
            failChance += gfiFail * (1.0 - failChance);
        }
        moveLeft -= 1;
        cur = next;
        if (landingOut) *landingOut = cur;
    }
    // Bez dovednosti uz `failChance` nese oboji (dodge i GFI) jako driv.
    // S dovednosti nese jen GFI a dodge cast se pripoji stejnou OR-kombinaci:
    // prezit = P(dodge OK) * P(GFI OK).
    if (!hasDodge) return failChance;
    return 1.0 - (rerollLive + rerollGone) * (1.0 - failChance);
}

// P149: smí tento blitzující na cíl? Ne, když jeho doběh vede přes úhyb na 4+ a horší
// (kromě výjimek v dodgeCapFor), a ne, když k cíli vůbec nedojde (hra by blitz spálila).
// ⛔ Cestu čte `blitzApproachHitsDodgeCap` přehráním smyčky hry. `estimateApproachFailChance`
//   výš oceňuje starou hladovou cestu `pickApproachStep` — první verze stropu se o ni opřela
//   a Runner 5 v tahu 5 partie 02.10. dál blitzoval přes úhyby 5+, 4+, 4+ (kniha P155).
// Hlídá se při výběru blitzujícího (pickBlitzer) — v rozbalení i v nabídce (P196, 15.10.2026).
// Strop úhybu doběhu `blitzer` → `target` (0 = bez stropu). Jedno místo pro výběr blitzujícího i pro hru
// (`expandBlitz` → `setBlitzDodgeCap`, P157a), aby přehrání doběhu a skutečný doběh hledaly s týmž stropem.
static int blitzDodgeCapValue(const GameState& state, const Player& blitzer, const Player& target) {
    const bool aboutTheBall = state.ball.isHeld && state.ball.carrierId == target.id;
    if (aboutTheBall && target.teamSide != blitzer.teamSide && extraFeatureOn(kP249fCarrierNoDodgeCap)) return 0;
    return dodgeCapFor(state, blitzer, aboutTheBall);
}

static bool blitzDodgeCapped(const GameState& state, const Player& blitzer, const Player& target) {
    const bool aboutTheBall = state.ball.isHeld && state.ball.carrierId == target.id;
    // P249f (uživatel 5.11.2026: „jestliže je riziko přes třetinu, AI šanci zahodí, ale člověk se po ní vrhne — uprav,
    //   ať i AI bere i tyto šance“): na soupeřova nosiče strop úhybu neplatí (dřív jen v posledním kole). Cena pádu je
    //   v odhadu blitzu (approachFail) a blitz jde až na konec tahu (P249e).
    if (aboutTheBall && target.teamSide != blitzer.teamSide && extraFeatureOn(kP249fCarrierNoDodgeCap)) {
        if (dodgeCapFor(state, blitzer, true) != 0) noteP249Extra(4);
        return false;
    }
    const int cap = dodgeCapFor(state, blitzer, aboutTheBall);
    if (cap == 0) return false;
    bool reaches = true;
    const bool hit = blitzApproachHitsDodgeCap(state, blitzer, target.position, cap, &reaches);
    return hit || !reaches;
}

// Kostky bloku z místa, kde útočník stojí: kladné = vybírá útočník, záporné = vybírá obránce.
// Veřejná obálka pro řadič klece (P154), bez Dauntless a bez přirážek blitzu.
int blockDiceCount(const GameState& state, const Player& attacker, const Player& defender) {
    return getBlockDiceCount(state, attacker, defender, false, false);
}

int blockDiceCountAsOffered(const GameState& state, const Player& attacker, const Player& defender) {
    return getBlockDiceCount(state, attacker, defender, false, true, Position{-1, -1}, false);
}

// N2: soupeř v pruhu postupu klece — 1–3 sloupce před nosičem ve směru útoku, řady ±2 (týž pruh, který čte N1).
static bool inCageLane(const Player& def, const Player& carrier) {
    const int dirX = carrier.teamSide == TeamSide::HOME ? 1 : -1;
    const int dx = (def.position.x - carrier.position.x) * dirX;
    return dx >= 1 && dx <= 3 && std::abs(def.position.y - carrier.position.y) <= 2;
}

bool inCageLaneForTest(const Player& def, const Player& carrier) { return inCageLane(def, carrier); }

thread_local long g_n2[2][3] = {};   // po stranách [domácí, hosté] (audit 27.11.)
void takeN2LaneBlitz(long* out6) { for (int k = 0; k < 2; ++k) for (int i = 0; i < 3; ++i) { out6[3 * k + i] = g_n2[k][i]; g_n2[k][i] = 0; } }

bool hitAllowed(const GameState& state, const Player& attacker, int dice) {
    if (dice >= 2) return true;
    if (dice != 1) return false;
    if (attacker.hasSkill(SkillName::Block)) return true;
    const bool holdsBall = state.ball.isHeld && state.ball.carrierId == attacker.id;
    return attacker.hasSkill(SkillName::Wrestle) && !holdsBall;
}

// Combined estimate used to rank blitzer candidates for a fixed target:
// block-dice risk and approach risk are treated as independent enough for
// a cheap combination. Lower is better (0 = certain success).
// Testovaci pristup k oceneni DOBEHU. Vystaveno schvalne: bez nej by se
// M13b (vstani se musi odecist) dalo hlidat jen neprimo pres volbu blitzujiciho,
// a takovy test by prosel i pri spatne cene, kdyz by volba nahodou vysla stejne.
double blitzApproachRiskForTest(const GameState& state, const Player& mover,
                                const Player& target) {
    return estimateApproachFailChance(state, mover, target.position);
}

// P211c: šance blitzu ze dvou stran — `fail` = náš hráč cestou nebo při bloku spadne (turnover),
// `success` = doběhne a soupeř skončí na zemi nebo přijde o míč.
// P379b: `surf` = z pole, kam blitz dojde, pošle rána cíl do davu (u nosiče jen rozhodnutí při shodě, viz pickBlitzer).
struct BlitzOdds { double fail; double success; bool surf = false; };

// ⭐ P211c (uživatel 15.10.2026: „výpočet doběhne × srazí“). Na jedné kostce: soupeř jde k zemi,
//   nebo nosič pustí míč. Rozhodnutí kostky jako resolver (block_handler.cpp):
//     Defender Down — vždy; Defender Stumbles — ne, když má Dodge a útočník nemá Tackle
//     (ř. 8086-8092, 8566-8571), pak je to odsun; Pushed — jen Strip Ball na nosiče bez Sure Hands
//     (ř. 8517-8521, 8543-8546); Both Down — Wrestle kohokoli (oba k zemi, ř. 8670-8676),
//     jinak soupeř padá, nemá-li Block; Attacker Down — nikdy.
//   ⛔ Frenzy (druhý blok po odsunu) se nepočítá — odhad je u Frenzy nižší, než je.
static double blockDieKnockFraction(const GameState& state, const Player& att, const Player& def) {
    // SSOT 5.11.2026: tatáž rozhodnutí jako resolver (blockFaceDownsOrStrips, block_handler.cpp); Pushed jsou 2 stěny.
    using F = BlockDiceFace;
    double faces = 0.0;
    for (F f : {F::DEFENDER_DOWN, F::DEFENDER_STUMBLES, F::PUSHED, F::PUSHED, F::BOTH_DOWN, F::ATTACKER_DOWN})
        if (blockFaceDownsOrStrips(state, f, att, def, /*isBlitz=*/true)) faces += 1.0;
    return faces / 6.0;
}

// P379b: stupně skóre cíle v nabídce BLITZ (uživatel 16.12.2026: „sražení nosiče > surf nosiče > surf jiného > vše
//   ostatní“). Ostatní složky skóre (kostky ×2, kraj, hrozba, soused nosiče) dají dohromady pod 50 ⇒ pořadí stupňů drží.
constexpr int kBlitzTierCarrier = 100;   // soupeřův nosič v obraně; v útoku pruh klece (N2 „vždy přednost“)
constexpr int kBlitzTierSurf = 50;       // surf jiného hráče

// P380 (16.12. + review P379c nález 3, 19.12.2026): pole, ze kterého blitz bije = chůze hry (`blitzLandingSquare` se
//   stropem úhybu blitzu, jak ho nastaví `expandBlitz`); stojící vedle cíle bije z místa. false = hra k cíli nedojde.
//   JEDNO místo pro kostky, stěny i surf odhadu blitzu (dřív kostky z hladové cesty `estimateApproachFailChance`).
static bool blitzLanding(const GameState& state, const Player& blitzer, const Player& target, Position& from) {
    from = blitzer.position;
    if (from.distanceTo(target.position) <= 1) return true;
    return blitzLandingSquare(state, blitzer, target.position, from, blitzDodgeCapValue(state, blitzer, target));
}

// P379b: pošle rána z pole `from` (pole dopadu, `blitzLanding`) cíl do davu? Cíl u čáry jen na krajní řadě / sloupci
//   (jinak dav nikdy).
static bool blitzSurfFrom(const GameState& state, const Player& blitzer, const Player& target, Position from) {
    const Position t = target.position;
    if (target.teamSide == blitzer.teamSide || target.state != PlayerState::STANDING ||
        surfStoppedByDefender(blitzer, target, /*isBlitz=*/true))
        return false;
    if (t.x > 0 && t.x < Position::PITCH_WIDTH - 1 && t.y > 0 && t.y < Position::PITCH_HEIGHT - 1) return false;
    GameState occ = state;
    occ.getPlayer(blitzer.id).position = from;
    return blockPushesIntoCrowd(occ, from, t);
}

static bool blitzSurfLanding(const GameState& state, const Player& blitzer, const Player& target, Position& from) {
    return blitzLanding(state, blitzer, target, from) && blitzSurfFrom(state, blitzer, target, from);
}

// P379b: podíl stěn, po kterých cíl z pole rány do davu skončí v davu = stěny, které ho odtlačí: Defender Down,
//   Defender Stumbles, Pushed ×2 = 4/6 (uživatel 16.12.2026: „ta šance je 4/6“). Both Down nikoho neodtlačí (a srazí
//   i útočníka) ⇒ ne; jen když z něj Juggernaut v blitzu udělá Pushed (`aiJuggernautFace` se stavem, kde útočník stojí
//   na poli rány `from`). OPRAVENO 16. 12. — první verze brala i Both Down jako sražení (5/6).
static double blockDieSurfFraction(const GameState& state, const Player& att, const Player& def, Position from) {
    using F = BlockDiceFace;
    GameState occ = state;
    occ.getPlayer(att.id).position = from;
    const Player& a = occ.getPlayer(att.id);
    const Player& d = occ.getPlayer(def.id);
    double faces = 0.0;
    for (F f : {F::DEFENDER_DOWN, F::DEFENDER_STUMBLES, F::PUSHED, F::PUSHED, F::BOTH_DOWN, F::ATTACKER_DOWN}) {
        const F g = aiJuggernautFace(f, a, d, /*isBlitz=*/true, &occ);
        const bool pushed = g == F::DEFENDER_DOWN || g == F::DEFENDER_STUMBLES || g == F::PUSHED;
        if (pushed) faces += 1.0;
    }
    return faces / 6.0;
}

// count: tikat diagnostický čítač ceny proti Wrestle (g_wrestleDefenderPriced). Review 16.10.: jen při
// rozbalení makra, ne při sestavování nabídky (P196 volá pickBlitzer i tam) — čítač by se jinak nafoukl
// o dotazy nabídky a měřil by něco jiného než dřív.
// Nález 4 kontroly 19.12.2026: ležící s MA < 3 (bez Jump Up) vstává hodem (ř. 690-695); nevyjde ⇒ blitz se nestane.
//   Jediné místo pro `estimateBlitzOdds` i riziko pruhu (`laneTierFor`, kontrola P389 č. 3).
static double standUpFailChance(const GameState& state, const Player& p) {
    return p.state == PlayerState::PRONE && !p.hasSkill(SkillName::JumpUp) && p.movementRemaining < 3
               ? std::clamp((standUpTarget(state, p) - 1) / 6.0, 0.0, 1.0)
               : 0.0;
}
static BlitzOdds estimateBlitzOdds(const GameState& state, const Player& blitzer,
                                   const Player& target, bool count = true) {
    // Risk estimate and feature extraction keep the raw strengths: they describe
    // the block as thrown, not whether to offer it.
    double approachFail = estimateApproachFailChance(state, blitzer, target.position);
    // ⛔ OPRAVENO 19.12.2026 (P380): kostky (asistence obránce u útočníka) i náhled odtlačení stěn se brali z pole, kam
    //   dojde hladová cesta výš — hra jde `blitzLandingSquare` (P379 pole rány do davu), S13 nezávislé kontroly 0,444
    //   místo 4/6. Teď z pole dopadu hry; kde hra nedojde, zůstává pole hladové cesty (blitz tam nabídka nepustí, P149).
    //   Riziko doběhu `approachFail` dál z hladové cesty — viz kniha P380; převod na chůzi hry = P392 (odloženo).
    Position landing;
    const bool reached = blitzLanding(state, blitzer, target, landing);
    // OPRAVENO 19.12.2026 (kontrola A4+P380, nález 2): kde hra nedojde (nebo dojde bez pohybu na blok), úspěch 0 —
    //   dřív pole hladové cesty a úspěch > 0 (P149 dosah hlídá jen se stropem ≠ 0). Zbývá riziko doběhu.
    if (!reached) return {approachFail, 0.0, false};
    int diceCount = getBlockDiceCount(state, blitzer, target, true, false,
                                      landing);   // P35: VZDY z ciloveho pole
    // B2: obráncův Wrestle se do ceny promítne jen POD RAMENEM, aby šel rozdíl
    // změřit párovým A/B. Čítač tiká jen tam, kde se cena OPRAVDU liší -- tedy
    // když útočník Block má; bez Blocku vychází 2/6 v obou případech.
    //
    // ⛔ 27.08.: PODMÍNKA MUSÍ BÝT TÁŽ JAKO V RESOLVERU. Do dneška tu stálo
    //   pouhé `target.hasSkill(Wrestle)` -- tedy „Wrestle MÁ", ne „Wrestle by
    //   POUŽIL". Dokud Block+Wrestle neměl nikdo, byl v tom rozdíl nulový;
    //   27.08. dostaly všechny týmy dva linemany s Wrestle a u trpaslíka jsou
    //   to Longbeardi, kteří Block MAJÍ, takže ta větev ožila.
    //   Resolver (`block_handler.cpp`, case BOTH_DOWN) rozhoduje takto:
    //     defWantsWrestle = Wrestle && (!Block || attHasBall)   ⛔ STAV DO 16.10.2026 — dnes viz defenderWouldWrestle
    //   -- obránce s Blockem by Both Down přestál VESTOJE a útočníka složil,
    //   což je lepší než jít k zemi s ním; sáhne po Wrestle jen tehdy, když
    //   útočník drží míč (jeho položení je turnover).
    //   ⇒ Kdyby vybírač počítal 2/6 i tam, kde by obránce Wrestle NEPOUŽIL,
    //     oceňuje JINOU VĚC, NEŽ SE PAK STANE -- táž vada, před kterou varuje
    //     `autoChooseBlockDie` o dvě stě řádků výš.
    // ⛔ OPRAVENO 5.11.2026 (revize P249, SSOT): tady stálo `Wrestle && (!Block || útočník drží míč)` — pravidlo
    //   z doby PŘED rozhodnutím uživatele 16.10.2026 („pokud má obránce wrestle a útočník block — tak obránce použije“),
    //   resolver už četl nové. Odhad tak u obránce s Block + Wrestle proti útočníkovi s Block nepočítal Both Down jako
    //   pád obou (ř. 8670-8676) — nosiče podceňoval a riziko bloku taky. Teď jediné místo: defenderWouldWrestle.
    const bool defWouldWrestle = defenderWouldWrestle(blitzer, target, /*isBlitz=*/true);
    const bool defWrestle = defWouldWrestle;
    if (count && defWrestle && blitzer.hasSkill(SkillName::Block)) ++g_wrestleDefenderPriced;
    double blockFail = estimateBlockFailChance(diceCount, blitzer.hasSkill(SkillName::Block),
                                               defWrestle);
    // P211c (15.10.2026): Wild Animal po ohlášení blitzu hází k6 +2, na 1 akce propadá
    // (ř. 8666-8669) — není to turnover, ale blitz se nestane. Dřív tu hod chyběl.
    // Ostatní hody na aktivaci (`activationFailChance`) = P392 (odloženo, vlastní měřidlo).
    const double wildFail = blitzer.hasSkill(SkillName::WildAnimal) ? 1.0 / 6.0 : 0.0;
    // Nález 4 kontroly 19.12.2026: ležící s MA < 3 (bez Jump Up) vstává hodem (ř. 690-695); nevyjde ⇒ blitz se nestane,
    //   turnover to není (jako Wild Animal výš).
    const double standFail = standUpFailChance(state, blitzer);
    GameState occ = state;   // P380: stěny jako resolver z pole rány (Juggernaut + Wrestle náhled odtlačení)
    occ.getPlayer(blitzer.id).position = landing;
    double k = blockDieKnockFraction(occ, occ.getPlayer(blitzer.id), occ.getPlayer(target.id));
    // ⭐ P379b (uživatel 16.12.2026: „1 ano“ — surf je úspěch stejně jako sražení; „sražení nosiče > surf nosiče > surf
    //   jiného > vše ostatní“). Z pole, kam blitz opravdu dojde (`blitzLandingSquare` = chůze hry včetně P379 pole rány
    //   do davu), pošle rána cíl do davu (ř. 639, 650-651) ⇒ úspěch = stěna, která ho odtlačí (DD, DS, Pushed ×2 = 4/6;
    //   Both Down jen přes volbu Juggernautu jako resolver). Dřív se počítalo jen sražení a výběr blitzujícího surf
    //   neznal (situace P377 D: blitzoval ten, komu pole zevnitř nestálo GFI navíc, surf 0 z 1000).
    //   Na nosiče rozhoduje dál jen sražení / vyražení míče; surf rozhodne jen při shodě (pickBlitzer).
    const bool surf = reached && blitzSurfFrom(state, blitzer, target, landing);
    const bool carrier = state.ball.isHeld && state.ball.carrierId == target.id;
    if (surf && !carrier) k = blockDieSurfFraction(state, blitzer, target, landing);
    const int n = std::abs(diceCount);
    const double knock = n == 0 ? 0.0
                       : diceCount > 0 ? 1.0 - std::pow(1.0 - k, n)   // vybíráme my: stačí jedna
                                       : std::pow(k, n);              // vybírá soupeř: musí všechny
    return {1.0 - (1.0 - blockFail) * (1.0 - approachFail),
            (1.0 - approachFail) * (1.0 - wildFail) * (1.0 - standFail) * knock, surf};
}

// ⭐ P227 (uživatel 21.10.2026: „Tři proti nedává smysl ani proti nosiči“; ke dvěma proti „3b“ = jen na
//   nosiče). Smí AI tohoto hráče poslat blitzem na tento cíl? Kostky podepsaně jako getBlockDiceCount
//   (− = volí obránce) z pole, ze kterého hra opravdu bude blokovat (`blitzLandingSquare` přehraje
//   chůzi blitzu, P35). Obránce volí ze 3+ ⇒ nikdy; ze 2 ⇒ jen na soupeřova nosiče míče. Dřív se
//   blitz do kostek, kde volí obránce, nabízel i vybíral bez prahu: 22 ze 184 blitzů, z toho jen 3
//   na nosiče, sražen 1, turnover 9 (evidence/prazdne_blitzy_20261021).
//   JEDINÉ místo pravidla — volá ho výběr blitzujícího (pickBlitzer, tím i nabídka BLITZ přes P196),
//   skóre cíle v nabídce BLITZ, BLITZ_AND_SCORE (nabídka i rozbalení) a greedyPolicy (policies.cpp —
//   hraje ji i makro AI jako záchranu, GREEDY_FALLBACK; sonda tudy našla blitz 2 proti mimo nosiče).
//   Pole dopadu = přehrání chůze hry (`blitzLandingSquare`; P380 19.12.2026 tak počítá i estimateBlitzOdds).
//     První verze se opřela o hladovou cestu `pickApproachStep` a sonda našla 8 blitzů 2 proti mimo nosiče
//     (předpovězený dopad jinde než skutečný, evidence/p227_20261021).
//   ⛔ Netýká se ohlášení blitzu bez cíle (Wild Animal, P156) — tam se žádné kostky nehází.
//   Kdo k cíli nedojde, toho pravidlo nesoudí (blitz stejně nejde — hlídá to nabídka hry a P149).
//   ⭐ Dauntless (uživatel 26.10.2026 „2 ano“ — varianta „c: podle šance“ z 23.10.): blitz, který
//     práh neprojde, smí AI zkusit, když se Dauntless povede aspoň ve 2 ze 3 případů A kostky po
//     úspěchu práh projdou. Pravidla ř. 8023-8033: D6 + síla > síla soupeře (obě před asistencemi,
//     po ostatních úpravách — tedy i s Horns) ⇒ stejná síla; šance (6 − rozdíl) / 6 ≥ 2/3 ⇔ rozdíl ≤ 2.
//     Dřív se Dauntless v prahu nepočítal vůbec (kostky bez něj).
// P227 práh z daného pole dopadu (P389: nabídka ho má spočítané — `blitzDiceFromLanding`, nepřehrává chůzi znovu).
static bool blitzDiceAllowedFrom(const GameState& state, const Player& blitzer, const Player& target, Position landing) {
    if (!extraFeatureOn(kP227BlitzDice)) return true;
    const bool onCarrier = state.ball.isHeld && state.ball.carrierId == target.id;
    auto passes = [&](int dice) { return dice > -2 || (dice == -2 && onCarrier); };
    if (passes(getBlockDiceCount(state, blitzer, target, true, false, landing))) return true;
    if (!blitzer.hasSkill(SkillName::Dauntless)) return false;
    const int gap = target.stats.strength - modifiedAttackST(blitzer, true);
    if (gap <= 0 || gap > 2) return false;
    return passes(getBlockDiceCount(state, blitzer, target, true, true, landing, /*countOffer=*/false));   // dotaz prahu, ne nabídka
}

bool blitzDiceAllowed(const GameState& state, const Player& blitzer, const Player& target, bool macroDodgeCap) {
    if (!extraFeatureOn(kP227BlitzDice)) return true;
    Position landing;
    // OPRAVENO 19.12.2026 (kontrola A4+P380, nález 3b): přehrání bez stropu, i když makro hraje se stropem
    //   (`expandBlitz`) ⇒ práh četl kostky z jiného pole, než ze kterého hra bije.
    if (!blitzLandingSquare(state, blitzer, target.position, landing,
                            macroDodgeCap ? blitzDodgeCapValue(state, blitzer, target) : 0)) return true;
    return blitzDiceAllowedFrom(state, blitzer, target, landing);
}

// ⭐ P389 (uživatel 19.12.2026: „jak může počítat kostky blitzu z místa startu pohybu při blitz — vždy musí počítat
//   z místa sousedícího s cílem blocku při blitzu — toto sjednoť na počítání podle kostek z místa kam dojde v plánu
//   i exekuci“): kostky blitzu z pole dopadu. `macroDodgeCap` = chůze se stropem úhybu jako makro (`expandBlitz`);
//   surová akce BLITZ (MCTS po akcích, policies) jde bez stropu (kontrola P389, M1: se stropem nesedělo 12 % akcí).
//   kBlitzUnreachable = hra k cíli nedojde (blitz tam nebije).
int blitzDiceFromLanding(const GameState& state, const Player& blitzer, const Player& target, bool dauntlessInOffer,
                         bool macroDodgeCap, Position* landingOut) {
    // levný předfiltr: mimo dosah pohybu + GFI chůzi nepřehrávat (nabídka volá pro každou dvojici blitzující × cíl)
    if (blitzer.position.distanceTo(target.position) - 1 > blitzer.movementRemaining + maxGfiSquares(blitzer))
        return kBlitzUnreachable;
    Position from = blitzer.position;
    if (from.distanceTo(target.position) > 1 &&
        !blitzLandingSquare(state, blitzer, target.position, from,
                            macroDodgeCap ? blitzDodgeCapValue(state, blitzer, target) : 0))
        return kBlitzUnreachable;
    if (landingOut) *landingOut = from;
    return getBlockDiceCount(state, blitzer, target, true, dauntlessInOffer, from);
}

// Aktivace hráče s hodem velkého hráče (týž výčet jako `action_resolver.cpp`, hody na začátku akce): pomocník „bez hodu“
//   takový být nesmí (kontrola P389, H2: Bone-head se samými jedničkami nedošel a blitz šel na 1 kostku).
static bool activationRolls(const Player& p) {
    return p.hasSkill(SkillName::BoneHead) || p.hasSkill(SkillName::ReallyStupid) || p.hasSkill(SkillName::WildAnimal) ||
           p.hasSkill(SkillName::TakeRoot) || p.hasSkill(SkillName::Bloodlust);
}
// Kontrola P389 č. 2: šance, že hod na aktivaci (`activationRolls`) akci zastaví — blitz se pak nestane (turnover to není).
//   Hody jako big_guy_handler.cpp: Bone-head, Take Root 2+; Really Stupid 4+, se spoluhráčem vedle (ne Really Stupid) 2+;
//   Wild Animal při bloku a blitzu 2+ (k6 +2). Bloodlust akci nezastaví (kousnutí až potom) ⇒ nepočítá se. Hodil-li už
//   v tomto tahu, nehází znovu. Týmový přehoz se nepočítá (jako u doběhu).
static double activationFailChance(const GameState& state, const Player& p) {
    if (p.bigGuyCheckedThisTurn) return 0.0;
    double pass = 1.0;
    if (p.hasSkill(SkillName::BoneHead)) pass *= 5.0 / 6.0;
    if (p.hasSkill(SkillName::ReallyStupid)) pass *= reallyStupidHasHelper(state, p) ? 5.0 / 6.0 : 0.5;
    if (p.hasSkill(SkillName::WildAnimal)) pass *= 5.0 / 6.0;
    if (p.hasSkill(SkillName::TakeRoot) && !p.rooted) pass *= 5.0 / 6.0;
    return 1.0 - pass;
}

// ⭐ P389 pomocník k blitzu do pruhu klece (uživatel 19.12.2026: „pokud je na jednu kostku -- přidejme útočníkovi
//   pomocníka -- ať jsou ty kostky dvě -- stále chci preferovat podporu pohybu klece kupředu před surfem“; převod do C++:
//   „návrh pro C++ sedí“). Obdoba PHP `CoachHeuristics::pomocnikKBlitzuDoPruhu` a N1d (one_cage.cpp). Pomocník: náš volný
//   hráč (nejednal, nehnul se), bez hodu na aktivaci (`activationRolls`), ne nosič, ne `blitzer`, ne roh klece; dojde BEZ
//   HODU (`diceFreeReach`) na volné pole vedle cíle, ne vedle nosiče, a blitz z pole dopadu (s pomocníkem na místě) má 2+
//   kostky. Víc kostek, pak bližší pole (vzdálenost polí, ne délka cesty).
//   Výkon (kontrola P389, M2: nabídka +75 %): kostky se napřed odhadnou z pole dopadu bez pomocníka (jedna kopie stavu,
//   pomocník se do ní jen přesouvá) a celou chůzí se ověří až nejlepší kandidát. Pole dopadu samo pomocníkovi nedáváme
//   (blitzující by šel jinam — odhad by neplatil).
static bool laneBlitzHelper(const GameState& state, const Player& blitzer, const Player& target, int& helperId,
                            Position& square) {
    if (!state.ball.isHeld || state.ball.carrierId <= 0) return false;
    const Player& carrier = state.getPlayer(state.ball.carrierId);
    const Position cp = carrier.position;
    Position landing;
    if (!blitzLanding(state, blitzer, target, landing)) return false;
    struct Cand { int dice; int dist; int id; Position sq; };
    std::vector<Cand> cands;
    GameState sim = state.clone();
    std::vector<Position> reach;
    state.forEachOnPitch(blitzer.teamSide, [&](const Player& h) {
        if (h.id == carrier.id || h.id == blitzer.id || !isFreeToAct(h) || h.hasSkill(SkillName::BallAndChain) ||
            activationRolls(h))
            return;
        if (std::abs(h.position.x - cp.x) == 1 && std::abs(h.position.y - cp.y) == 1) return;   // roh klece
        if (h.position.distanceTo(target.position) - 1 > static_cast<int>(h.movementRemaining)) return;   // nedojde
        reach.clear();
        diceFreeReach(state, h, reach);
        Player& hs = sim.getPlayer(h.id);
        for (const Position& sq : reach) {
            if (sq.distanceTo(target.position) != 1 || sq.distanceTo(cp) <= 1 || sq == landing ||
                state.getPlayerAtPosition(sq))
                continue;
            hs.position = sq;
            const int dice = getBlockDiceCount(sim, sim.getPlayer(blitzer.id), sim.getPlayer(target.id), true, false,
                                               landing);
            if (dice >= 2) cands.push_back({dice, sq.distanceTo(h.position), h.id, sq});
        }
        hs.position = h.position;
    });
    std::stable_sort(cands.begin(), cands.end(), [](const Cand& x, const Cand& y) {
        return x.dice != y.dice ? x.dice > y.dice : x.dist < y.dist;
    });
    for (const Cand& c : cands) {   // ověření celou chůzí (pomocník může stát blitzujícímu v cestě)
        Player& hs = sim.getPlayer(c.id);
        const Position orig = hs.position;
        hs.position = c.sq;
        const int dice = blitzDiceFromLanding(sim, sim.getPlayer(blitzer.id), sim.getPlayer(target.id));
        hs.position = orig;
        if (dice >= 2) { helperId = c.id; square = c.sq; return true; }
    }
    return false;
}

// P389: přednost pruhu klece pro dvojici blitzující × cíl (uživatel 19.12.2026, „3 ano“): doběh s rizikem ≤ 0,5 a 2+
//   kostky z pole dopadu, nebo 1 kostka s pomocníkem k ruce. `dice` = `blitzDiceFromLanding` dvojice. Nabídka i rozbalení
//   se ptají TÉHOŽ (kontrola P389, H1: nabídka dala přednost za jednoho blitzujícího, rozbalení hodilo jiným na 1 kostku).
enum class LaneTier { None, Dice, Helper };
// OPRAVENO 19.12.2026 (kontrola P389 č. 2, nález 1): riziko doběhu se bralo z `estimateApproachFailChance` (stará hladová
//   cesta `pickApproachStep`, ne chůze hry) — 210 dvojic přednost nedostalo, ač doběh vycházel, 19 ji dostalo s doběhem
//   pod 40 %. Teď z téže chůze jako hra (`blitzApproachWalkFail`, týž strop úhybu jako `expandBlitz`).
static LaneTier laneTierForImpl(const GameState& state, const Player& blitzer, const Player& target, int dice);
static LaneTier laneTierFor(const GameState& state, const Player& blitzer, const Player& target, int dice) {
    if (dice < 1) return LaneTier::None;
    return p395aDecide(2, blitzer, [&] { return laneTierForImpl(state, blitzer, target, dice); });   // P395a měřidlo
}
static LaneTier laneTierForImpl(const GameState& state, const Player& blitzer, const Player& target, int dice) {
    const double walkFail =
        blitzApproachWalkFail(state, blitzer, target.position, blitzDodgeCapValue(state, blitzer, target));
    if (walkFail < 0.0) return LaneTier::None;
    // Blitz se nestane, když selže doběh, nebo když blitzující neprojde hodem na aktivaci (kontrola P389 č. 2: Really
    //   Stupid bez spoluhráče vedle = polovina blitzů propadne, a riziko 0,333 z chůze to nevidělo).
    // OPRAVENO 20.12.2026 (kontrola P389 č. 3, MEDIUM): i hod na vstání ležícího s MA < 3 (`standUpFailChance`, týž jako
    //   v `estimateBlitzOdds`) — repro: ležící MA 2, chůze 0,167, změřeno 0,599, přednost přesto dostal.
    // Bez týmového přehozu (kontrola č. 3: přehozy v pásmu 0,3–0,7 nadhodnotí riziko o 0,24) — chyba jde k opatrnosti.
    //   Sure Feet se od P395a (22.12.2026) počítá (`gfiSuccess` v `blitzApproachWalkFail`); dřív nadhodnocoval o 0,14.
    if (1.0 - (1.0 - walkFail) * (1.0 - activationFailChance(state, blitzer)) * (1.0 - standUpFailChance(state, blitzer)) >
        0.5)
        return LaneTier::None;
    if (dice >= 2) return LaneTier::Dice;
    int hId = -1;
    Position hSq{-1, -1};
    return laneBlitzHelper(state, blitzer, target, hId, hSq) ? LaneTier::Helper : LaneTier::None;
}

int laneTierForTest(const GameState& state, const Player& blitzer, const Player& target) {
    return static_cast<int>(laneTierFor(state, blitzer, target, blitzDiceFromLanding(state, blitzer, target)));
}

// Kontrola P389 č. 3 (LOW): kostky, se kterými nabídka počítá stupeň pruhu — bez Dauntless, jako potvrzení
//   (`laneBlitzerPick` přes `blitzDiceFromLanding`); `offerDice` mají Dauntless, je-li v nabídce zapnutý.
static int offerLaneTierDice(const GameState& state, const Player& blitzer, const Player& def, Position landing,
                             int offerDice, bool dauntlessInOffer) {
    return dauntlessInOffer && blitzer.hasSkill(SkillName::Dauntless)
               ? getBlockDiceCount(state, blitzer, def, true, false, landing)
               : offerDice;
}

int offerLaneTierForTest(const GameState& state, const Player& blitzer, const Player& target) {
    Position landing{-1, -1};
    const int dice = blitzDiceFromLanding(state, blitzer, target, /*dauntlessInOffer=*/true, true, &landing);
    if (dice == kBlitzUnreachable) return 0;
    return static_cast<int>(
        laneTierFor(state, blitzer, target, offerLaneTierDice(state, blitzer, target, landing, dice, true)));
}

// P389 měřidlo: rozbalení blitzu do pruhu klece — [0] na 1 kostku přišel napřed pomocník, [1] pomocník cestou padl
//   (turnover), [2] na 2+ kostky z pole dopadu bez pomocníka, [3] pojistka: stupeň pruhu dal pomocníka, rozbalení ho
//   nenašlo (kontrola č. 6 — má být vždy 0; jinak se výběry rozešly). `g_p389All` tiká v každém rozbalení (i v hledání);
//   skutečný tah = rozdíl kolem rozbalení v macro_mcts.cpp (jako P220) ⇒ `g_p389Real`.
static thread_local long g_p389All[kP389Counters] = {};
static thread_local long g_p389Real[kP389Counters] = {};
void p389Snapshot(long* out) { for (int i = 0; i < kP389Counters; ++i) out[i] = g_p389All[i]; }
void addP389Real(const long* before) { for (int i = 0; i < kP389Counters; ++i) g_p389Real[i] += g_p389All[i] - before[i]; }
void takeP389LaneHelper(long* out) { for (int i = 0; i < kP389Counters; ++i) { out[i] = g_p389Real[i]; g_p389Real[i] = 0; } }

// Find nearest free standing teammate to a position (excluding specific player)
static const Player* findNearestFreePlayer(const GameState& state, Position target,
                                            int excludeId = -1) {
    const Player* best = nullptr;
    int bestDist = 999;
    state.forEachOnPitch(state.activeTeam, [&](const Player& p) {
        if (p.id == excludeId) return;
        if (!isFreeToAct(p)) return;
        if (p.hasSkill(SkillName::BallAndChain)) return;
        int d = p.position.distanceTo(target);
        if (d < bestDist) {
            bestDist = d;
            best = &p;
        }
    });
    return best;
}

// ⭐⭐⭐ KLEC/K6 (10.09.2026): vysledek volby cile pro `ADVANCE`. Jediny zdroj
//   pro nabidku i pro rozbaleni -- definice a duvod u `computeAdvanceTarget`.
struct AdvanceTargetPlan {
    Position target{-1, -1};
    int steps = 0;            // <= 0 => `ADVANCE` nema kam jit (rezignace)
    int origSteps = 0;
    bool armChoseSquare = false;
    // Diagnostika jen jako PRIZNAKY: citace tika `expandAdvance`, ne nabidka.
    bool armRepickedTarget = false;   // g_cageAwareAdvancePicks
    bool armCritRepick = false;       // g_cageCritRepicks
    bool tgtLine = false;             // g_advTgtLine
    bool tgtCageOverrode = false;     // g_advTgtLineCage
    bool tgtSquare = false;           // g_advTgtSquare
    bool sideFree = false;            // g_advanceResignedButSideFree (M12)
};
static AdvanceTargetPlan computeAdvanceTarget(const GameState& state,
                                             const Player& carrier);
static bool carrierCanAdvance(const GameState& state, const Player& carrier);

// --- Macro Generation ---

// ⭐⭐ P245 (uživatel 2.11. a 4.11.2026): OBRANA ZAVAZÍ NOSIČI. *„poslat obranu tak aby zavazela nosiči co
//   nejvíce - lze spočítat“* · *„nosič - zvlášť agilní nebo zoufalý v posledním kole - může udělat dodge …
//   ať mu nenecháme cestu s ne příliš riskantním dodge“* · návrh odsouhlasen *„1 ano, 2 ano, 3 ano“*.
//   Partie 2 (30.–31.10.): nosič orků na (19,0) u čáry, zástěna stála na pevných řádcích 3–11 a řadu 0 nezavřel
//   nikdo ⇒ TD. Zástěna (12) a hlídka zóny (11) teď volí z polí, kam obránce dojde bez hodu a mimo kontakt,
//   to, po kterém má nosič v PŘÍŠTÍM tahu nejmenší šanci na TD (úhyby i GFI, jak je útok počítá vlastnímu
//   nosiči) a mimo poslední kolo soupeře pak nejdál od zóny po cestě s neúspěchem do 1/3 (hranice útěku P213).
//   Při shodě zůstává cíl, který dala původní větev. Bezpečnost (9) zůstává vzadu.
static long g_p245[4] = {0, 0, 0, 0};
void takeP245Obstruct(long* out4) { for (int i = 0; i < 4; ++i) { out4[i] = g_p245[i]; g_p245[i] = 0; } }
constexpr double kP245CarrierRisk = 1.0 / 3.0;   // „rozumné riziko“ nosiče — totéž, co útok bere při útěku (P213)

// P245 bod 3, režim podle týmů (uživatel 4.11.: „problém nastane u skavenů … a wardancer u elfů — parametrizuj podle
//   soupeř je silnější a my rychlejší nebo agilnější s hunterem na nosiče“; lovec = AG ≥ 4 + Strip Ball + Wrestle, „lovec by měl mít obojí“).
//   Strip Ball: nosič pustí míč i při Pushed a Defender Stumbles (ř. 8517-8521), u Both Down ne; Wrestle: při Both Down
//   jdou oba k zemi bez turnoveru (ř. 8670-8678) ⇒ nosič na zemi míč pustí. Lovec se tak u 2 kostek proti srazí/oloupí
//   častěji a agilní tým si pokus může dovolit ⇒ zůstává P227 „3b“ (2 proti na nosiče se nabízí). Ostatní konzervativně.
static bool carrierHunter(const Player& b) {
    return b.stats.agility >= 4 && b.hasSkill(SkillName::StripBall) && b.hasSkill(SkillName::Wrestle);   // uživatel: „lovec by měl mít obojí“
}
// P249 (uživatel 4.11.2026: „B4 musí mít prioritu a brána nesmí jít proti ní“; spec ČÁST 14.2 B4): umí soupeřova
//   nosiče v tomto tahu zablokovat někdo z našich zdarma, bez blitzu? Stojící soused, který ještě nehrál a má zóny;
//   ležící jen s Jump Up (ř. 8200-8204: „may also declare a Block Action while Prone“ — bez něj blokovat nesmí).
static bool someoneBlocksCarrierForFree(const GameState& state, TeamSide me, const Player& carrier) {
    bool found = false;
    // 5.11.2026 (uživatel: „bojím se, že nastavíš statické číslo rizika … a AI nepůjde sebrat míč soupeři“): soused se
    //   počítá jen tehdy, když se mu blok na nosiče opravdu NABÍDNE (P227/P249b: 3 proti nikdy) — jinak by B4 neplatilo,
    //   brána P245 (< 1/2) blitz zakázala a nosiče by nezkusil nikdo.
    state.forEachOnPitch(me, [&](const Player& p) {
        if (found || p.position.distanceTo(carrier.position) != 1 || !blocksThisTurnForFree(p)) return;
        const int dice = getBlockDiceCount(state, p, carrier, false, false);
        if (hitAllowed(state, p, dice) || (extraFeatureOn(kP249bCarrierBlock) && (dice == 1 || dice == -2))) found = true;
    });
    return found;
}
static long g_p249[3] = {0, 0, 0};
static long g_p249x[kP249ExtraSlots] = {0, 0, 0, 0, 0};   // viz macro_actions.h
void noteP249Extra(int i) { ++g_p249x[i]; }
void takeP249Extra(long* out5) { for (int i = 0; i < kP249ExtraSlots; ++i) { out5[i] = g_p249x[i]; g_p249x[i] = 0; } }
void takeP249CarrierBlitzFirst(long* out3) { for (int i = 0; i < 3; ++i) { out3[i] = g_p249[i]; g_p249[i] = 0; } }
static bool teamFasterOrMoreAgile(const GameState& state, TeamSide me) {
    double ma[2] = {0, 0}, ag[2] = {0, 0}; int n[2] = {0, 0};
    for (const Player& p : state.players) {
        if (!p.isOnPitch() || p.state != PlayerState::STANDING) continue;
        const int i = (p.teamSide == me) ? 0 : 1;
        ma[i] += p.stats.movement; ag[i] += p.stats.agility; ++n[i];
    }
    if (n[0] == 0 || n[1] == 0) return false;
    return ma[0] / n[0] > ma[1] / n[1] || ag[0] / n[0] > ag[1] / n[1];
}

// ⭐ P248 (uživatel 4.11.2026): LOVEC JE VZÁCNÝ — CHRÁNIT. *„tím se zároveň stane vzácným a bude jej potřeba chránit
//   krom situace s příležitostí sebrat balon“*; blok/blitz na jiného než nosiče *„smí, když spočítáme šanci pro revanč
//   pod mezí — může se stát, že bychom jinak neměli jak využít blitz v kole“*; postavení *„může stát blíže za hradbou
//   svých, přes kterou jej soupeř neblitzne“*; mez 0,15 odsouhlasena (*„čísla počítej ze situací“* ⇒ ověřit měřením).
//   Revanš = nejhorší rána soupeře na lovce v jeho příštím tahu, čtená (`blitzThreat`: doběh i přes úhyby našimi
//   zónami × kostky). Sebrání míče (shodit + zvednout + zeď) patří do celotahu (A18) — tady se blitz na nosiče nemění.
// 5.11.2026 (uživatel: „mez 0,30 ano“): 0,15 → 0,30 podle měření (evidence/p248_20261104/vysledek.md): pod hrozbou 0,30
//   soupeř lovce nesrazil ani jednou (0 ze 156), 0,30–0,45 1,5 %, 0,45–0,60 14 %. Hrozba je horní mez nejhorší rány.
constexpr double kP248HunterSafe = 0.30;
static long g_p248[3] = {0, 0, 0};   // [0] blok lovce nenabídnut, [1] lovec jako blitzující vynechán, [2] lovec stažen za hradbu
void takeP248Hunter(long* out3) { for (int i = 0; i < 3; ++i) { out3[i] = g_p248[i]; g_p248[i] = 0; } }

static bool hunterExposedAt(const GameState& state, const Player& hunter, Position at) {
    GameState sim = state;
    sim.getPlayer(hunter.id).position = at;
    return blitzThreat(sim, sim.getPlayer(hunter.id), kP248HunterSafe) > kP248HunterSafe;
}

// Nejbližší pole k soupeřovu nosiči, kam lovec dojde bez hodu a kde je nejhorší rána soupeře ≤ mez. Krátký výpočet:
//   pole se berou od nejbližšího k nosiči a první bezpečné vyhrává; kam žádný soupeř nedoběhne, je bezpečné hned, jinak
//   plný výpočet rány (nejvýš kP248Probe polí — hradba); žádné ⇒ `fallback`.
static Position hunterLurkSquare(const GameState& state, const Player& hunter, const Player& carrier, Position fallback) {
    constexpr int kP248Probe = 12;
    std::vector<Position> reach;
    diceFreeReach(state, hunter, reach);
    reach.push_back(hunter.position);
    std::sort(reach.begin(), reach.end(), [&](Position a, Position b) {
        return a.distanceTo(carrier.position) < b.distanceTo(carrier.position);
    });
    int probes = 0;
    for (const Position& q : reach) {
        if (q.distanceTo(carrier.position) <= 1) continue;          // vedle nosiče = v kontaktu, to je útok, ne číhání
        if (!anyOpponentReaches(state, hunter.teamSide, q)) return q;   // nikdo nedoběhne ⇒ bezpečné bez počítání rány
        // sem soupeř dosáhne vzdáleností — rozhoduje hradba (úhyby přes naše zóny) a kostky; plný výpočet jen pro pár polí
        if (probes < kP248Probe && (++probes, !hunterExposedAt(state, hunter, q))) return q;
    }
    return fallback;
}

static bool carrierLastTurn(const GameState& state, const Player& carrier) {
    return state.getTeamState(carrier.teamSide).turnNumber + 1 >= 8;   // jeho příští tah je poslední v poločase
}

// Lepší (pro obranu) je menší šance na TD; mimo poslední kolo při shodě větší vzdálenost od zóny.
static bool outlookBetterForDefense(const CarrierOutlook& a, const CarrierOutlook& b, bool lastTurn) {
    if (a.tdChance < b.tdChance - 1e-9) return true;
    if (a.tdChance > b.tdChance + 1e-9) return false;
    return !lastTurn && a.bestDistance > b.bestDistance;
}

static Position obstructSquare(const GameState& state, const Player& p, const Player& carrier, Position fallback) {
    // ⛔ Uživatel 4.11.: „zase děláš dlouhé hledání místo krátkého počítání nej možnosti?“ ⇒ žádné zkoušení
    //   polí. Nosičova nejlepší cesta se spočítá JEDNOU; obránce si stoupne tak, aby jeho tackle zóna padla
    //   na její nejbližší pole od nosiče, kam dojde bez hodu a mimo kontakt (při shodě pole, které jich
    //   kryje nejvíc). Pak jediná kontrola: není-li to pro obranu lepší než stav teď (obránce, kde stojí), zůstává
    //   cíl původní větve (P349, uživatel 8.12.: dva stavy — cíl původní větve se už nesrovnává).
    ++g_p245[0];
    const bool lastTurn = carrierLastTurn(state, carrier);
    std::vector<Position> route;   // od cíle k nosiči
    GameState sim = state;
    Player& me = sim.getPlayer(p.id);
    const Player& simCarrier = sim.getPlayer(carrier.id);
    // P245 dva stavy (uživatel 8.12.2026: „najdu nej cestu pro nosiče — to zablokuje náš — pak se zkontroluje, že se šance
    //   nosiče zhoršila — dva stavy, ne více“): výhled teď (z hledání trasy) × výhled s obráncem na trase. Náš obránce
    //   dojde, kam ho posíláme (jen pole bez hodu) — nic dalšího se nepočítá. Dřív třetí stav: obránce na cíli původní větve.
    // Hlídač P349: jediná schválená výjimka — trasa soupeřova nosiče je mechanismus P245 (čtení bez trasy by ho vypnulo).
    const OffTurnSearchAllowed allow("P245 zástěna: trasa soupeřova nosiče, 2 stavy (uživatel 8.12.2026)");
    const CarrierOutlook now = carrierNextTurnOutlook(state, carrier, kP245CarrierRisk, &route);
    if (route.empty()) return fallback;
    std::vector<Position> reach;
    diceFreeReach(state, p, reach);
    Position best{-1, -1};
    for (auto r = route.rbegin(); r != route.rend() && best.x < 0; ++r) {   // od nosiče k zóně
        int bestCover = 0;
        for (const Position& q : reach) {
            if (q.distanceTo(*r) > 1 || countTacklezones(state, q, p.teamSide) > 0) continue;
            int cover = 0;
            for (const Position& t : route) cover += q.distanceTo(t) <= 1;
            if (cover > bestCover) { bestCover = cover; best = q; }
        }
    }
    if (best.x < 0 || best == fallback) return fallback;
    me.position = best;
    const CarrierOutlook withBest = carrierNextTurnOutlook(sim, simCarrier, kP245CarrierRisk);
    if (!outlookBetterForDefense(withBest, now, lastTurn)) return fallback;
    ++g_p245[1];
    return best;
}

static bool pickBlitzer(const GameState& state, const Macro& macro, const std::vector<Action>& actions,
                        Action& out, bool count, const std::function<bool(const Player&)>* require = nullptr);
static bool laneBlitzerPick(const GameState& state, int targetId, const std::vector<Action>& actions, Action& out,
                            LaneTier& tier);

// ⭐ P242b (uživatel 3.11.2026: „pojistka v obraně má být tak daleko jak doběhne nejvíc dopředu soupeř - ať
//   může reagovat - ne zbytečně být vzadu mimo“). OPRAVENO 3. 11. — dřív pevně ve vlastní zóně (řádek 7):
//   v partii 2 catcher lidí odběhl na (25,7), 13 polí od míče, i když pomalí orkové (MA 5) tam v příštím
//   tahu nedoběhli. Teď sloupec, kam nejdál k naší zóně doběhne kterýkoli soupeř v příštím tahu
//   (stojící MA + 2 GFI, ležící MA − 3 + 2, bez Jump Up; omráčený nikam) — nejvýš sama zóna.
//   Uživatel 3.11.: „počítej s nejhorším od soupeře - tedy i s přihrávkou“ ⇒ dosah KAŽDÉHO soupeře, ne jen
//   nosiče: spoluhráč doběhne do své hloubky a míč tam chytí (přihrávka), nebo míč dostane z ruky a doběhne
//   potom (předávka) — obojí končí nejdál tam, kam doběhne on. (Throw Team-Mate a Sprint se nepočítají.)
//   Horizont: jen příští tah soupeře (dosah se čte, nehledá).
int safetyDepthX(const GameState& state, TeamSide mySide) {
    const int ez = endzoneX(opponent(mySide));
    const int dir = forwardDx(opponent(mySide));          // kam soupeř útočí (k naší zóně)
    int deepest = ez - dir * 25;                           // „nikdo nikam“ = na druhém konci
    state.forEachOnPitch(opponent(mySide), [&](const Player& o) {
        const int r = blitzReachOf(o);
        if (r < 0) return;
        const int x = o.position.x + dir * (r + 1);        // r + 1 = celý dosah pohybu (MA + 2)
        if ((x - deepest) * dir > 0) deepest = x;
    });
    if ((deepest - ez) * dir > 0) deepest = ez;            // dál než zóna nejde
    return std::clamp(deepest, 0, 25);
}

// ─── P268 (uživatel 9.11.2026: „bomba i hod spoluhráčem“) ───────────────────────────────────────────────────
// Bomba: cílové pole srazí vždy, sousední na 4+ (ř. 7968-7972); sražený hráč týmu na tahu = turnover (ř. 7956-7958).
// Cíl: bomb_model.cpp chooseBombTarget (cena bombSquareValue, pravítko napřed, Hail Mary jen bez našeho do 4 polí).
// Kolik to opravdu stojí, rozhodne hledání.
// Hod spoluhráčem: sousední stojící nosič míče s Right Stuff, hod na prázdné pole (rychlá/krátká, ttmTargetLegal)
// aspoň kTtmMinGain sloupců k endzóně — hozený se vždy 3× rozptýlí (ř. 8609-8612), a když přistane a ještě netáhl,
// smí táhnout dál (Right Stuff ř. „may take an Action later this turn“), takže hod jeho běh prodlouží. Mezi
// takovými nejblíž endzóně, při shodě s méně zónami soupeře (přistání −1 za zónu). Hody ne-nosičů se nenabízejí.
constexpr int kTtmMinGain = 4;
static void offerBombAndTtmMacros(const GameState& state, TeamSide mySide, std::vector<Macro>& out) {
    const TeamState& myTeam = state.getTeamState(mySide);
    state.forEachOnPitch(mySide, [&](const Player& p) {
        // P316: hod spoluhráčem smí i ležící (resolver ho napřed postaví, ř. 670-676); bomba jen stojící (ř. 7953-7954)
        if (!p.canDeclareAction()) return;
        if (p.state == PlayerState::STANDING && p.hasSkill(SkillName::Bombardier) && !p.hasMoved) {
            // pravidla výběru (pravítko, Hail Mary až potom, cena ≥ 1, náš mimo výbuch, P418i-1 kladná očekávaná hodnota
            //   hodu s fumble a rozptylem) na jednom místě s hodem dál
            const BombChoice c = chooseBombTarget(state, p, false);
            if (c.pos.x >= 0) out.push_back({MacroType::BOMB, p.id, -1, c.pos});
        }
        if (p.hasSkill(SkillName::ThrowTeamMate) && !myTeam.passUsedThisTurn && state.ball.isHeld) {
            const Player& carrier = state.getPlayer(state.ball.carrierId);
            if (!canBeThrownBy(p, carrier)) return;
            int bestDist = distToEndzone(carrier.position, mySide) - kTtmMinGain + 1;
            int bestTz = 99;
            Position bestPos{-1, -1};
            for (int dx = -7; dx <= 7; ++dx)
                for (int dy = -7; dy <= 7; ++dy) {
                    const Position t{static_cast<int8_t>(p.position.x + dx), static_cast<int8_t>(p.position.y + dy)};
                    // levné kontroly napřed (dosah tabulkou), zóny jen kandidátovi, který se s nejlepším porovná
                    if (!t.isOnPitch() || !ttmTargetLegal(p, t)) continue;
                    const int d = distToEndzone(t, mySide);
                    if (d > bestDist || state.getPlayerAtPosition(t)) continue;
                    const int tz = countTacklezones(state, t, mySide);
                    if (d < bestDist || (bestPos.x >= 0 && tz < bestTz)) {
                        bestDist = d; bestTz = tz; bestPos = t;
                    }
                }
            if (bestPos.x >= 0) out.push_back({MacroType::THROW_TEAM_MATE, p.id, carrier.id, bestPos});
        }
    });
}

static void buildMacroOffer(const GameState& state, std::vector<Macro>& out,
                            bool dauntlessInOffer) {
    out.clear();

    if (state.phase != GamePhase::PLAY) return;

    TeamSide mySide = state.activeTeam;
    const TeamState& myTeam = state.getTeamState(mySide);

    // Always: END_TURN
    out.push_back({MacroType::END_TURN, -1, -1, {-1, -1}});

    // ⭐ P71 (30.09.2026), uzivatel: "blood lust -- priorita je dostat se vedle
    //   tralla". Hladovy upir s otevrenou aktivaci, ktery vedle Thralla nestoji,
    //   dostane JEDINE: dojit na nejblizsi volne pole vedle Thralla (i za GFI).
    //   Kdyby jednal kdokoli jiny, aktivace upira konci a bez Thralla je to
    //   rezervy + turnover (r. 7942-7945).
    if (state.currentActivationId > 0) {
        const Player& v = state.getPlayer(state.currentActivationId);
        if (v.teamSide == mySide && v.bloodlustHungry && v.isOnPitch() &&
            !v.hasActed && adjacentThrall(state, v) < 0) {
            // OPRAVENO 26.10.2026 — tady byl pohyb oříznutý na nulu (`max(0, MA)`); upír, který už šel přes
            // GFI, má MA v záporu a zbývá mu jen MA + GFI (move_handler.cpp). Dosah se tak nadsazoval.
            const int reach = static_cast<int>(v.movementRemaining) + maxGfiSquares(v);
            Position best{-1, -1};
            int bestDist = 99;
            state.forEachOnPitch(mySide, [&](const Player& t) {
                if (t.id == v.id || t.hasSkill(SkillName::Bloodlust)) return;
                for (const Position& sq : t.position.getAdjacent()) {
                    if (!sq.isOnPitch() || state.getPlayerAtPosition(sq) != nullptr) continue;
                    const int d = v.position.distanceTo(sq);
                    if (d <= reach && d < bestDist) { bestDist = d; best = sq; }
                }
            });
            if (best.x >= 0) {
                Macro m{MacroType::REPOSITION, v.id, -1, best};
                // OPRAVENO 26.10.2026 — strop byl natvrdo 2; se Sprintem jsou GFI tři (ř. 8487-8490) a `reach`
                // je už počítal, takže se nabídla cesta, na kterou povolené GFI nestačily.
                m.gfiAllowance = std::min(maxGfiSquares(v), std::max(0, bestDist - std::max(0, static_cast<int>(v.movementRemaining))));
                out.push_back(m);
                return;
            }
        }
    }

    // STAND UP (2026-08-21). Prone players were invisible to this whole layer:
    // isFreeToAct() requires STANDING, so no macro ever touched them and
    // nobody ever got up -- 1 067 of 280 719 prone player-turns on the
    // 3 000-game corpus (0.4 %), at EVERY MA, not just the Treeman's 2. Each
    // knockdown therefore removed a body for the rest of the drive, for both
    // teams. Emitted as a REPOSITION onto the player's own square; the walk in
    // movePlayerToward now treats "prone and already there" as unfinished.
    // Deliberately NO new MacroType: MACRO_COUNT is a positional feature-vector
    // width, and this fix must not move it.
    // ⚠️ UNCONDITIONAL ON PURPOSE, AND THAT IS NOT THE FINAL SHAPE. Standing up
    // next to an enemy converts the player from "costs them a BLITZ" into
    // "gives them a free BLOCK" (user doctrine 2026-08-20), so it is strictly
    // more expensive than staying down; sometimes the point is to stand and
    // dodge AWAY (a dwarf beside a Mighty Blow orc) -- and only if that body is
    // needed elsewhere. See Q3 in evidence/task_queue.md; this is the version
    // that makes the rule reachable, not the version that prices it.
    state.forEachOnPitch(mySide, [&](const Player& p) {
        if (p.state != PlayerState::PRONE) return;
        if (p.hasActed || p.hasMoved) return;   // P93: zony akci nebrani
        if (p.hasSkill(SkillName::BallAndChain)) return;
        // Q3 měřidlo: nabídnuto -- a je vedle něj STOJÍCÍ soupeř?
        ++g_standOffered;
        bool nextToEnemy = false, nextToHitter = false;
        for (const Position& adj : p.position.getAdjacent()) {
            if (!adj.isOnPitch()) continue;
            const Player* e = state.getPlayerAtPosition(adj);
            if (!e || e->teamSide == mySide || e->state != PlayerState::STANDING) continue;
            nextToEnemy = true;
            if (e->hasSkill(SkillName::MightyBlow) || e->hasSkill(SkillName::Claw) ||
                e->hasSkill(SkillName::PilingOn)) {
                nextToHitter = true; break;   // horší případ, dál hledat netřeba
            }
        }
        if (nextToEnemy) ++g_standOfferedNextToEnemy;
        if (nextToHitter) ++g_standOfferedNextToHitter;

        // Q3 krok B: nabidka "vstat a ZUSTAT" se vypousti VZDY, krome jedineho
        // pripadu pod ramenem -- viz komentar u `setStandUpPricingArm`.
        // Rozhodnuti se musi udelat AZ POTOM, co je znamo, jestli utek vubec
        // existuje, jinak by rameno bralo nabidku i tam, kde nahrada neni.
        bool offerStay = true;
        // Tika JEDNOU za hrace, i kdyz rameno zmenilo obe veci naraz --
        // jinak by se jeden zasah pocital dvakrat a jmenovatel by lhal.
        bool armChangedOffer = false;

        // ⭐ Q3 KROK A (31.08.2026): DRUHA MOZNOST -- VSTAT A ODEJIT.
        // Uzivatelova doktrina (20.08.): vstat vedle soupere meni hrace
        // z "stoji je BLITZ" na "dava jim BLOK ZDARMA", takze je to prisne
        // drazsi nez zustat lezet; nekdy je pointa vstat a ODSKOCIT
        // (trpaslik vedle orka s Mighty Blow).
        // ⛔ Ta moznost do dneska v MAKRO vrstve NEEXISTOVALA: obecna
        //   REPOSITION smycka zada isFreeToAct() (tedy STOJICIHO) A zadneho
        //   souseda, takze lezici u soupere dostal jedinou nabidku -- vstat
        //   a zustat. Rozhodovalo se tedy mezi DVEMA moznostmi ze TRI.
        //   Tohle je verze, ktera moznost ZPRISTUPNUJE; ocenit ji je krok B.
        // ⚠️ Nabizi se JEN vedle soupere: bez kontaktu neni pred cim utikat
        //   a obecna smycka si stojiciho hrace prevezme sama v pristim kole.
        // Q3: cela vetev "vstat a odejit" (krok A) i jeji ocenení (krok B) sedi
        // pod JEDNIM vypinacem. Nabidnout utek bez ocenení je pulka zmeny --
        // planovac by dostal moznost navic, ale duvod, proc si ji vybrat, ne.
        // Q3 (uživatel 25.11.2026: „ocenění vstávání je jasné — odskočení je pro agilní tým, vstát a zavazet pro
        //   silnější“): pro agilního hráče obě půlky (Q3-N odskok + Q3-O odebrání „zůstat“) zapnuté; neagilní vstává
        //   a zavazí jako dosud. Měřeno 06.–07.09.: dw-dw ekvivalence (trpaslík bez Dodge), we-we 4× víc použití.
        const bool agileEscape = extraFeatureOn(kQ3AgileEscape) && isAgilePlayer(p);
        if (nextToEnemy && (standUpEscapeArm(mySide) || agileEscape)) {
            const int budget = movementAfterStandUp(p) + maxGfiSquares(p);
            const bool priced = true;
            Position best{-1, -1};
            bool q3TooRisky = false;
            int bestSteps = 99;
            double bestCost = 1e9;
            for (int dx = -budget; dx <= budget; ++dx) {
                for (int dy = -budget; dy <= budget; ++dy) {
                    if (dx == 0 && dy == 0) continue;
                    Position cand{static_cast<int8_t>(p.position.x + dx),
                                  static_cast<int8_t>(p.position.y + dy)};
                    if (!cand.isOnPitch()) continue;
                    if (state.getPlayerAtPosition(cand) != nullptr) continue;
                    const int steps = p.position.distanceTo(cand);
                    if (steps > budget) continue;
                    // Cilem je VEN Z KONTAKTU, ne "o kus dal": pole s cizi
                    // tacklezonou by hrace nechalo v teze situaci.
                    if (countTacklezones(state, cand, mySide) > 0) continue;
                    if (priced) {
                        // ⭐ Pod ramenem se pole vybira podle NEJHORSI ODPOVEDI,
                        //   ne podle vzdalenosti. Pole bez tacklezony jeste
                        //   nemusi byt bezpecne -- souper na nej muze dosahnout
                        //   BLITZEM, a to zadna vzdalenost nerekne.
                        const double c = worstReplyCost(state, p, cand, true);
                        if (c < bestCost || (c == bestCost && steps < bestSteps)) {
                            bestCost = c; bestSteps = steps; best = cand;
                        }
                    } else if (steps < bestSteps) {
                        bestSteps = steps; best = cand;
                    }
                }
            }
            // ⭐⭐⭐ Q3 KROK B2 (03.09.2026): CENA DODGE. Noc 02.->03.09. skoncila
            //   -0,0933 a merenim se ukazalo PROC: utek konci TURNOVEREM ve
            //   42,83 % (zustat v 0,00 %), a z tech turnoveru je 94,3 % DODGE.
            //   `worstReplyCost` pritom ocenuje jen CILOVE pole -- cestu ven ne.
            //
            //   ⛔ Turnover se NEDA prevest do jednotek `worstReplyCost`
            //     (pravdepodobnost srazeni x poskozeni JEDNOHO hrace), aniz by
            //     se vymyslela „hodnota jedne aktivace". Proto se neprevadi:
            //     pouzije se jako PODMINKA, ne jako scitanec.
            //
            //   ⭐ Obe strany se daji spocitat v AKTIVACICH:
            //     ZUSTAT stoji NEJVYS JEDNU aktivaci -- hrac spadne a je na kole
            //       mimo (a priste plati 3 pole za vstani). Mez z pravidel.
            //     UTECT stoji P(dodge selze) x pocet spoluhracu, kteri jeste nesli
            //       -- turnover ukonci kolo VSEM.
            //   ⇒ Utek se smi vzit jen kdyz  P_fail * zbyvajici < 1.
            //
            //   ⭐ Reprodukuje to doktrinu S2.14 „bezpecne akce prvni, rizikove
            //     posledni" (spec r. 173) — a to je duvod, proc: turnover na
            //     zacatku kola stoji vsechny zbyvajici aktivace, na konci nic.
            //   ⛔ Zadna ladici konstanta: P_fail z `calculateDodgeTarget`,
            //     zbyvajici z `hasActed`, mez 1 z pravidel.
            if (best.x >= 0) {
                const int dodgeTarget = calculateDodgeTarget(state, p, best, p.position);
                // D6: uspech pri hodu >= target. Cil <=1 znamena jistotu,
                // cil >=7 nemoznost -- oboji se orizne.
                const int need = std::clamp(dodgeTarget, 1, 7);
                double pFail = (need - 1) / 6.0;
                // ⭐ M6/B3(a) (09.09.2026): DODGE JE REROLL. r. 8078-8090 dava
                //   hraci s dovednosti Dodge jeden reroll na NEUSPESNY dodge za
                //   kolo (limit je na hrace, ne na tym) -- utek tady je JEDINY
                //   dodge, takze reroll je k dispozici cely a selhat musi oba
                //   hody. Souper s Tackle vedle vychoziho pole ho rusi
                //   (r. 8566-8571) -- tataz podminka, jakou hodi resolver.
                // ⛔ Bez toho se skavenovi/elfovi zapovidal utek pri teze cene
                //   jako trpaslikovi, ackoli ho ma znatelne levnejsi.
                if (p.hasSkill(SkillName::Dodge) &&
                    !tackleNegatesDodgeReroll(state, p, p.position)) {
                    pFail *= pFail;
                }

                int remaining = 0;
                state.forEachOnPitch(mySide, [&](const Player& mate) {
                    if (mate.id != p.id && !mate.hasActed && mate.canAct()) ++remaining;
                });

                if (pFail * remaining >= 1.0) {
                    // Utek by v prumeru stal vic nez jednu aktivaci ⇒ nenabizi se.
                    ++g_q3EscTooRisky;
                    q3TooRisky = true;
                }
            }
            // ⛔⛔ 03.09.: PRVNI VERZE ZDE NASTAVILA best={-1,-1}, cimz spadla do
            //   vetve „utek neexistuje" a zvedla `g_standEscapeImpossible`.
            //   Radek Q3/UTEK pak hlasil „NEBYLO KAM 7136 = 96,7 % situaci bez
            //   uniku" — a to je NEPRAVDA: uteky existovaly, jen byly prilis
            //   rizikove. Dve ruzne veci ve stejnem citaci.
            //   ⇒ Zamitnuti pro riziko se drzi ZVLAST (`q3TooRisky`).
            if (best.x >= 0 && !q3TooRisky) {
                ++g_standEscapeOffered;
                // ⛔⛔ AUDIT 01.09.: SIGNAL BYL NEUPLNY. Citac tikal jen kdyz
                //   rameno VZALO nabidku "zustat" -- jenze rameno dela DVE
                //   veci a druha je, ze nabidku "odejit" vubec PRIDA (cely
                //   tenhle blok je pod vypinacem). Par, kde rameno jen pridalo
                //   utek a planovac si ho vybral, by hlasil "arm acted 0" nad
                //   POHNUTOU hrou => LEAK TEST BY KRICEL NA VLASTNI RAMENO
                //   a noc by se nesmela precist.
                //   ⇒ Signal je "rameno ZMENILO NABIDKU", at uz jakkoli.
                //   Tataz vada jako u M13 (31.08.) -- druhe rameno za dva dny.
                armChangedOffer = true;
                out.push_back({MacroType::REPOSITION, p.id, -1, best});
                // ⭐ Rameno bere nabidku "vstat a zustat" jen tehdy, kdyz je
                //   POCITANE nejhorsi odpovedi PRISNE DRAZ nez utek. Zadna
                //   heuristika typu "ma MB" -- MightyBlow uz sedi uvnitr
                //   `hurtAmplifier`, a stejne tak sila, pocet asistenci
                //   a dosah blitzu, ktere by se z priznaku vycist nedaly.
                // ⚠️ Prah 1e-9 je jen ochrana proti rovnosti v plovouci
                //   carce, ne ladici parametr: pri SHODNE cene se nabidka
                //   NEBERE, protoze "zustat" ma vlastni hodnotu (telo drzi
                //   pole v kleci), kterou tenhle vypocet nezna.
                // ⛔⛔ CENA JE RELATIVNI, NE ABSOLUTNI (uzivatel 31.08.:
                //   "blok zdarma, kdyz zavazim postupu ballcarriera, je
                //   relativni cena"). `worstReplyCost` umi jen RIZIKO; neumi,
                //   CO TO TELO NA TOM POLI DELA. Kdyz stanim znacim souperova
                //   nosice nebo drzim roh vlastni klece, je blok zdarma cena,
                //   kterou PLATIM ZA NECO -- a vetev se brat nesmi.
                //   ⇒ Bez teto podminky by rameno rozpustilo prave ty pozice,
                //     kvuli kterym se telo zvedá.
                bool stayEarnsItsKeep = false;
                if (state.ball.isHeld && state.ball.carrierId > 0) {
                    const Player& bc = state.getPlayer(state.ball.carrierId);
                    if (bc.isOnPitch()) {
                        const int dToCarrier = p.position.distanceTo(bc.position);
                        if (bc.teamSide != mySide && dToCarrier <= 1) {
                            stayEarnsItsKeep = true;   // znacim souperova nosice
                        } else if (bc.teamSide == mySide && dToCarrier <= 2) {
                            stayEarnsItsKeep = true;   // drzim roh vlastni klece
                        }
                    }
                }

                // ⭐⭐⭐ Q3 KROK C (03.09.2026): ZEĎ. Uzivatel: „vstat a nechat se
                //   prastit je dulezite zachovat pro trpaslika ve stene."
                //   Obe podminky vyse jsou vazane na MIC (jeho nosic / nas roh).
                //   Telo v obranne linii pri vzdalenem mici dostalo false a
                //   rameno mu zrusilo nabidku zustat ⇒ ROZPOUSTELO ZED.
                //   V kodu u te pojistky bylo vlastni varovani, ze se to stane.
                //
                //   ⭐ Doktrina: „L neni rozestaveni ani screen, je to ODEBIRANI
                //     UNIKOVYCH POLI" (spec r. 2481) a S7.2 (r. 247): pocet
                //     unikovych poli nosice musi kazde kolo klesat.
                //   ⇒ Telo si drzi misto, kdyz jeho tacklezona lezi na nekom,
                //     kdo OHROZUJE to, o co se hraje — ne jen na nosici.
                //
                //   ⚠️ TOHLE JE ZJEDNODUSENA VERZE. Fable 03.09. navrhl merit
                //     hodnotu tela jako ZDRAZENI SOUPEROVA PRUCHODU (Dijkstra
                //     za soupere, po jeho nejlepsim jednom blitzu). To je
                //     spravnejsi — zachyti i druhou radu sloupce, kde je
                //     marginalni prispevek jednoho tela nulovy — ale bezi to
                //     v KAZDEM rolloutu. Tahle verze je O(hraci), ne O(cest).
                //   ⛔ NEZACHYCUJE: telo ve druhe rade, ktere nesousedi s
                //     hrozbou, ale zavira cestu ZA prvni radou. To je znamy
                //     zbytek a patri k mereni, ne k odhadu.
                if (!stayEarnsItsKeep) {
                    // Kdo je hrozba, plyne z vetve rozvrhu (spec r. 95-107):
                    //   souper drzi mic  -> jeho nosic (uz vyresen vyse)
                    //   drzime my        -> kazdy souper s dosahem na naseho nosice
                    //   mic volny        -> souper s dosahem na mic
                    Position objective{-1, -1};
                    bool haveObjective = false;
                    if (state.ball.isHeld && state.ball.carrierId > 0) {
                        const Player& bc = state.getPlayer(state.ball.carrierId);
                        if (bc.isOnPitch() && bc.teamSide == mySide) {
                            objective = bc.position; haveObjective = true;
                        }
                    } else if (state.ball.isOnPitch()) {
                        objective = state.ball.position; haveObjective = true;
                    }
                    if (haveObjective) {
                        state.forEachOnPitch(opponent(mySide), [&](const Player& e) {
                            if (stayEarnsItsKeep) return;
                            if (e.state != PlayerState::STANDING || e.lostTacklezones) return;
                            // dosah vcetne GFI -- tyz vypocet jako u blitzu
                            const int reach = e.movementRemaining
                                            + (e.rooted ? 0 : maxGfiSquares(e));
                            if (e.position.distanceTo(objective) > reach + 1) return;
                            // Drzim ho svou tacklezonou prave ted?
                            if (p.position.distanceTo(e.position) != 1) return;
                            // A na unikovem poli uz bych ho nedrzel?
                            if (best.x >= 0 && best.distanceTo(e.position) <= 1) return;
                            stayEarnsItsKeep = true;
                            ++g_q3StayWall;
                        });
                    }
                }
                if (priced && (standUpRemoveStayArm(mySide) || agileEscape) && !stayEarnsItsKeep &&
                    worstReplyCost(state, p, p.position, true) > bestCost + 1e-9) {
                    offerStay = false;
                    armChangedOffer = true;
                    ++g_q3StayRemoved;
                }
            } else if (!q3TooRisky) {
                ++g_standEscapeImpossible;
            }
        }

        if (offerStay) out.push_back({MacroType::REPOSITION, p.id, -1, p.position});
        if (armChangedOffer) ++g_standPricingRepicks;
    });

    const Player* carrier = findCarrier(state);
    bool iHaveBall = (carrier != nullptr);
    bool ballOnGround = !state.ball.isHeld && state.ball.isOnPitch();

    // M1/N10 second half (25.08.2026): the blitzer whose activation is STILL
    // OPEN. resolveBlock now leaves hasActed clear for a blitzer who is still
    // on his feet (l. 347-350, "the block may be made at any point during the
    // move"), but the general REPOSITION loop below rejects him TWICE:
    // isFreeToAct() demands !hasMoved, and the loop returns early for anyone
    // adjacent to a standing enemy -- which is exactly what a blitzer is once
    // he has thrown his block. Permission without an offer is the P45 shape
    // again (a finished resolver nobody can reach), so the retreat is emitted
    // HERE, separately, leaving the general gates untouched.
    //
    // M9 measured the size on 18 000 games (24.08.): 4.09 blitzes a game end
    // with the blitzer stuck in contact although he has MA left AND a free
    // square to go to, and it happens to AV7 pieces (Wardancer, Catcher,
    // Gutter Runner) 1.5x more often than to AV9.
    //
    // `usedBlitz` is the marker rather than hasMoved: it means "declared a
    // blitz", so this cannot hand a second move to everyone who merely walked.
    //
    // ⚠️ SCOPE -- this is the RETREAT only. The user's other case, "the carrier
    // opens his own lane with a blitz and runs through it", needs SCORE/ADVANCE
    // to accept a mid-activation player and is a bigger change; that half is
    // still out of scope.
    // ⚠️ No GFI: a retreat bought with a Go For It is a gamble, not hygiene,
    // and M9's ceiling counted only squares reachable on real movement.
    //
    // ⭐ M1/N10 NASAZENO 07.09.2026 -- rameno odebrano, nabidka ustupu je
    // PRODUKCE (noc 27.->28.08.: +0,0177 +- 0,0069, >2,5 sigma, 6/6 predpovedi).
    //
    // ============================================================================
    // ⭐⭐⭐ KLEC/K5 (10.09.2026): NOSIC UZ NENI VYNECHANY -- USTUP SE MU CENI.
    //
    // Zmereno dnes (`evidence/carrier_marked_end_20260910.md`): NA KONCI NASEHO
    // KOLA stoji nosic vedle stojiciho soupere v 24,6 % kol (trpaslik), a to
    // souperi dava BLOK NA MIC ZDARMA -- neomezene, na rozdil od blitzu (jeden
    // za kolo). Rozpad podle udalosti: nosic se do kontaktu VBLOKOVAL SAM
    // v 38,6 % (nejvetsi jednotliva pricina), vubec nejednal 57,7 %, nas vlastni
    // push 2,9 %, chuze ho tam nechala 0,5 %. K5 resi tu prvni polozku.
    //
    // ⭐ Vynechani nosice VYSE bylo KOLATERAL, ne rozhodnuti: SCOPE komentar ho
    //   odriznul kvuli DRUHEMU pripadu ("otevre si blitzem uličku a probehne
    //   ji"), ktery potrebuje SCORE/ADVANCE. K5 ale ulicku NECHCE -- chce
    //   presne tenhle ustup, tedy uz hotovy a nasazeny mechanismus.
    //
    // ⛔⛔ PROC SE TO NESMI JEN ODGATOVAT: obycejnemu blitzujicimu stoji
    //   SELHANY ustup jednu AKTIVACI (spadne). Nosici stoji MIC: z tacklezony
    //   se vzdy vychazi dodgem (v jedne je z definice) a selhany dodge polozi
    //   mic na zem = TURNOVER. Ustup se tedy musi OCENIT, ne povolit.
    //
    // ⭐ Cena se bere HOTOVYM PRAVIDLEM, ne novou konstantou -- tataz mez jako
    //   Q3 utek (r. ~1250) a W-GFI (`expandReposition`):
    //       ZUSTAT stoji nejvys JEDNU aktivaci (mez z pravidel),
    //       USTOUPIT stoji P_fail x pocet spoluhracu, kteri jeste nesli
    //         (turnover ukonci kolo VSEM),
    //   ⇒ nabidne se jen kdyz  P_fail * zbyvajici < 1.
    //   `zbyvajici` dava `teammatesStillToAct` z `hasActed`, mez 1 z pravidel.
    //   `P_fail` ma DVA CLENY (VYSTUPNI dodge + zbytek cesty) -- proc, a proc
    //   `pathFailProb` sama nestaci, je zmerene a rozepsane az u vypoctu nize.
    //   ⛔ Zadna ladici konstanta.
    //
    // ⚠️⚠️ TATO MEZ NOSICUV PRIPAD PODCENUJE, A JE TO ZNAMY SMER CHYBY.
    //   Q3 mez porovnava aktivace s aktivacemi. U nosice ale selhani nestoji
    //   jen zbyvajici aktivace -- stoji MIC (souper ho muze sebrat a odnest),
    //   coz je vic. ⇒ Pouzita mez je PERMISIVNI: nabidne ustup i tam, kde by
    //   ho ball-aware cena uz zamitla. Verze, ktera umi ocenit ztratu mice
    //   (ne jen ztracene aktivace), je SAMOSTATNA polozka -- tady se schvalne
    //   nevymysli, protoze „hodnota mice v aktivacich" je presne ten druh
    //   prevodu, ktery Q3 komentar odmita (viz r. ~1240).
    //   ⚠️ Uvaha o VELIKOSTI te chyby je HYPOTEZA (moje, ne merena):
    //     smer je dany (mic > aktivace), velikost nikdo nezmeril.
    //
    // ⭐ Rozpocet ceny je `reach` == `movementRemaining`, tedy BEZ GFI -- tim se
    //   „no GFI" kontrakt drzi SAM: kdyz cesta na geometricky cil nevejde do
    //   pohybu, `pathFailProb` vrati -1 a nabidka nevznikne, takze
    //   `expandReposition` uz nema komu GFI pridelit.
    // ============================================================================
    state.forEachOnPitch(mySide, [&](const Player& p) {
        if (!p.canAct() || !p.usedBlitz) return;
        if (p.hasSkill(SkillName::BallAndChain)) return;
        if (p.movementRemaining <= 0) return;
        if (countTacklezones(state, p.position, mySide) == 0) {
            // ⭐ KRYTI (uzivatel 30.09.2026): "wardancer blitzne a neda follow,
            //   at nemusi pak davat dodge, a vrati se schovat za svoje
            //   linemany." Nevystaveny blitzujici dosud nedostal NIC (obecna
            //   smycka REPOSITION ho vyradi pres hasMoved). Nabidne se pole
            //   mimo zony, dosazitelne bez GFI, na ktere dosahne NEJMIN
            //   soupera (doktrina: ocenuj nejhorsi odpovedi soupere); pri
            //   shode vedle vic vlastnich stojicich, pak nejblizsi. Jen kdyz
            //   je lepsi nez zustat stat.
            const auto key = [&](Position sq) {
                return std::make_tuple(enemiesThatReachNextTurn(state, sq, mySide),
                                       -standingMatesAround(state, sq, mySide, p.id),
                                       p.position.distanceTo(sq));
            };
            const int reach = p.movementRemaining;
            Position cover{-1, -1};
            auto bestKey = key(p.position);
            for (int dy = -reach; dy <= reach; ++dy) {
                for (int dx = -reach; dx <= reach; ++dx) {
                    Position cand{static_cast<int8_t>(p.position.x + dx),
                                  static_cast<int8_t>(p.position.y + dy)};
                    if (cand == p.position || !cand.isOnPitch()) continue;
                    if (state.getPlayerAtPosition(cand) != nullptr) continue;
                    if (countTacklezones(state, cand, mySide) != 0) continue;
                    const auto k = key(cand);
                    if (k < bestKey) { bestKey = k; cover = cand; }
                }
            }
            if (cover.x >= 0) {
                noteBlitzContinuationEvent();
                out.push_back({MacroType::REPOSITION, p.id, -1, cover});
            }
            return;
        }

        // Jmenovatel K5: nosic po blitzu, v kontaktu, s pohybem. Tika PRED
        // hledanim pole, takze rozdil proti OFFERED nese obe priciny
        // (nebylo kam / prilis drahe) -- viz komentar u citace.
        const bool isCarrier = (iHaveBall && p.id == carrier->id);
        if (isCarrier) ++g_carrierRetreatEligible;

        // Nearest free square that is outside EVERY enemy tackle zone. The
        // target is geometric and the executor walks it, exactly like every
        // other REPOSITION target here -- if the walk stalls, the blitzer ends
        // up no worse than he already is.
        int reach = p.movementRemaining;
        Position best{-1, -1};
        int bestDist = 99;
        for (int dy = -reach; dy <= reach; ++dy) {
            for (int dx = -reach; dx <= reach; ++dx) {
                if (dx == 0 && dy == 0) continue;
                Position cand{static_cast<int8_t>(p.position.x + dx),
                              static_cast<int8_t>(p.position.y + dy)};
                if (!cand.isOnPitch()) continue;
                if (state.getPlayerAtPosition(cand) != nullptr) continue;
                if (countTacklezones(state, cand, mySide) != 0) continue;
                int d = p.position.distanceTo(cand);
                if (d < bestDist) { bestDist = d; best = cand; }
            }
        }
        if (best.x >= 0) {
            if (isCarrier) {
                // ============================================================
                // ⭐⭐⭐ K5 CENA MA JEDEN CLEN: `pathFailProb`. TENHLE ODSTAVEC
                //   JE HISTORIE -- proc mela dva a proc uz nema.
                //
                // 10.09.2026 dopoledne tu stal DRUHY clen `pEscape` (vlastni
                //   dodge z `calculateDodgeTarget` od hracova pole, umocneny
                //   pri Dodge bez Tackle) spojeny s `pathFailProb` jako
                //   nezavisla udalost. Nebyl to model, byla to NAHRADA ZA
                //   VADU: `pathFailProb` vracela pro ustup z kontaktu PRESNE
                //   0,0000 pro AG 1..4 (zmereno sondou, test_macro_actions.cpp),
                //   pritom resolver hazi 5+ (AG1) az 2+ (AG4). Bez druheho
                //   clenu by cena byla DEKORACE: 0 * cokoli < 1 plati vzdy.
                // ⭐ PRICINA vady: `riskWeightedDijkstra`/`pathFailProb`
                //   uctovaly dodge pri VSTUPU do tacklezony, ale pravidla ho
                //   uctuji pri VYSTUPU z ni (rules_bb2016.txt r. 480-486:
                //   „In order to LEAVE a square that is in one or more
                //   opposing tackle zones, a player must dodge out of the
                //   square ... EVEN IF there aren't any tackle zones on the
                //   square you are moving to."). Ustupove pole je z DEFINICE
                //   mimo vsechny tacklezony, takze „vstupni" brana na nem
                //   neuctovala NIC. Obtiznost se naopak bere z CILE
                //   (r. 503-505) a to `calculateDodgeTarget` uz delala dobre.
                // ⛔⛔⛔ BRANA JE OPRAVENA (10.09.2026, pathfinder.cpp -- oba
                //   gaty prehozene na OPOUSTENE pole) A NAHRADA JE TIM PRYC.
                //   Vynutila si to prave ta vada, na kterou sama upozornovala:
                //   varovala, ze pri VICEKROKOVEM ustupu, jehoz prvni krok
                //   dosedne do tacklezony, se ten krok uctuje DVAKRAT (tady
                //   jako vystup, v `pathFailProb` jako vstup). Po oprave uz to
                //   neni hranicni pripad, ale SYSTEMATICKY dvojity zapocet:
                //   prvni krok `pathFailProb` uctuje dodge z hracova
                //   VLASTNIHO pole -- presne to, co uctoval `pEscape`.
                // ⇒ Zustava JEDEN clen a Q3-tvar zamitnuti (nize):
                //   `pFail * teammatesStillToAct >= 1.0` ⇒ nenabizet.
                // ⭐ Cislo je zamerne SHODNE s resolverem: pro jednokrokovy
                //   ustup na ciste pole vrati `pathFailProb` presne
                //   (`calculateDodgeTarget` - 1)/6, a s dovednosti Dodge bez
                //   Tackle jeji kvadrat. Hlida to test
                //   `K5PathFailProbAlonePricesTheEscapeDodge`, ktery je
                //   prepsanou verzi te puvodni sondy na vadu.
                // ============================================================
                // Rozpocet BEZ GFI, zadne blokovane pole (nosic mic DRZI,
                // takze na hristi zadny volny mic k obchazeni neni).
                const double pFail = pathFailProb(state, p, best, reach,
                                                  Position{-1, -1});
                // pFail < 0: cil neni dosazitelny na cisty pohyb ⇒ neda se
                // ocenit, tedy se ani nenabizi (GFI by z hygieny udelal
                // hazard). ⭐ Tahle podminka POHLTILA drivejsi ranou kontrolu
                // `nextStepToward`: `pathFailProb >= 0` znamena, ze cil sam je
                // v rozpoctu dosazitelny, a pak k nemu prvni krok existuje
                // vzdy -- `nextStepToward` je z obou podminek ta slabsi.
                if (pFail < 0.0) return;

                const int remaining = teammatesStillToAct(state, p.id, mySide);
                if (pFail * remaining >= 1.0) return;
                ++g_carrierRetreatOffered;
            }
            noteBlitzContinuationEvent();
            out.push_back({MacroType::REPOSITION, p.id, -1, best});
        }
    });

    // SCORE: carrier can reach endzone with MA + 2 GFI
    if (iHaveBall && carrier->canAct()) {
        int dist = distToEndzone(carrier->position, mySide);
        int maxReach = carrier->movementRemaining + maxGfiSquares(*carrier); // +2 GFI
        if (dist <= maxReach && dist > 0) {
            out.push_back({MacroType::SCORE, carrier->id, -1, {-1, -1}});
        }
    }

    // HAND_OFF_SCORE: carrier stuck/in heavy TZ, nearby teammate can score
    // 2026-08-17 (P4/P26): hand-off má vlastní limit na kolo, ne sdílený s pass.
    if (iHaveBall && carrier->canAct() && !myTeam.handOffUsedThisTurn) {
        int carrierDist = distToEndzone(carrier->position, mySide);
        int carrierMaxReach = carrier->movementRemaining + maxGfiSquares(*carrier);
        int carrierTZ = countTacklezones(state, carrier->position, carrier->teamSide);
        bool carrierStuck = (carrierDist > carrierMaxReach) || (carrierTZ >= 2 && carrierDist > 0);

        if (carrierStuck) {
            state.forEachOnPitch(mySide, [&](const Player& teammate) {
                if (teammate.id == carrier->id) return;
                if (teammate.state != PlayerState::STANDING) return;
                if (teammate.hasActed) return;
                if (teammate.hasSkill(SkillName::NoHands)) return;

                // ⛔⛔ B5 (09.09.2026): DOSAH BYL NATVRDO 2 -- NABIDKA UZSI NEZ
                //   EXECUTOR. Pravidlo r. 1679-1682: „You may move before
                //   performing the hand-off, but once you attempt to hand-off
                //   the ball, you may not move the player performing the
                //   Hand-Off Action any further." ⇒ nosic smi k prijemci dojit
                //   CELYM zbytkem pohybu, ne jednim krokem.
                //   `expandHandOffScore` (krok 1) to uz umi -- vola
                //   `movePlayerToward(..., carrier.movementRemaining)`, tedy
                //   rozpocet `movementRemaining` kroku. Nabidka ale pripoustela
                //   jen `adjDist <= 2` (= jeden krok do sousedstvi).
                //   ⇒ Tataz trida jako M4 Sprint / P45 vstavani / F12 Leap:
                //     „akce se nenabidne, i kdyz ji resolver umi provest."
                //   ⭐ Mez je EXECUTORUV rozpocet, ne pravidlove maximum:
                //     adjacency je vzdalenost 1, takze nosic musi ujit
                //     `adjDist - 1` poli => `adjDist <= movementRemaining + 1`.
                //     GFI se ZAMERNE nepricita -- `movePlayerToward` dostane
                //     `movementRemaining` a pres nej nejde, takze sirsi mez by
                //     nabizela tah, ktery executor nedokonci (tataz vada, jakou
                //     ma BLITZ_AND_SCORE zuzeni z `maxReach + 3`, viz nize).
                int adjDist = carrier->position.distanceTo(teammate.position);
                if (adjDist > carrier->movementRemaining + 1) return;

                int receiverDist = distToEndzone(teammate.position, mySide);
                int receiverMaxReach = teammate.movementRemaining + maxGfiSquares(teammate);
                if (receiverDist > 0 && receiverDist <= receiverMaxReach) {
                    out.push_back({MacroType::HAND_OFF_SCORE, carrier->id, teammate.id, {-1, -1}});
                }
            });
        }
    }

    // PASS_SCORE: carrier stuck, pass (longer range) to teammate who can score
    if (iHaveBall && carrier->canAct() && !myTeam.passUsedThisTurn) {
        int carrierDist = distToEndzone(carrier->position, mySide);
        int carrierMaxReach = carrier->movementRemaining + maxGfiSquares(*carrier);
        int carrierTZ = countTacklezones(state, carrier->position, carrier->teamSide);
        bool carrierStuck = (carrierDist > carrierMaxReach) || (carrierTZ >= 2 && carrierDist > 0);

        if (carrierStuck) {
            int bestScore = -999;
            int bestTargetId = -1;
            state.forEachOnPitch(mySide, [&](const Player& teammate) {
                if (teammate.id == carrier->id) return;
                if (teammate.state != PlayerState::STANDING) return;
                if (teammate.hasActed) return;
                if (teammate.hasSkill(SkillName::NoHands)) return;

                int passDist = carrier->position.distanceTo(teammate.position);
                if (passDist < 2 || passDist > 10) return; // hand-off is separate; max pass ~10

                int receiverDist = distToEndzone(teammate.position, mySide);
                int receiverMaxReach = teammate.movementRemaining + maxGfiSquares(teammate);
                if (receiverDist <= 0 || receiverDist > receiverMaxReach) return;

                int score = teammate.stats.agility * 5 - passDist;
                if (teammate.hasSkill(SkillName::Catch)) score += 5;
                if (score > bestScore) {
                    bestScore = score;
                    bestTargetId = teammate.id;
                }
            });
            if (bestTargetId > 0) {
                out.push_back({MacroType::PASS_SCORE, carrier->id, bestTargetId, {-1, -1}});
            }
        }
    }

    // CHAIN_SCORE: carrier passes to relay, relay hand-offs to scorer near endzone
    // 2026-08-17 (P4/P26): potřebuje OBĚ akce volné -- přihrávku i hand-off.
    // Dokud sdílely jeden příznak, byl tenhle řetěz nesplnitelný z definice:
    // krok 1 spálil to, co potřeboval krok 2. Nabídnut 270× za 3 000 her,
    // dokončen ani jednou.
    if (iHaveBall && carrier->canAct() && !myTeam.passUsedThisTurn
        && !myTeam.handOffUsedThisTurn) {
        int carrierDist = distToEndzone(carrier->position, mySide);
        int carrierMaxReach = carrier->movementRemaining + maxGfiSquares(*carrier);
        bool carrierStuck = (carrierDist > carrierMaxReach);

        if (carrierStuck) {
            int bestChainScore = -999;
            int bestRelayId = -1, bestScorerId = -1;

            state.forEachOnPitch(mySide, [&](const Player& relay) {
                if (relay.id == carrier->id) return;
                if (relay.state != PlayerState::STANDING || relay.hasActed) return;
                if (relay.hasSkill(SkillName::NoHands)) return;

                int passDist = carrier->position.distanceTo(relay.position);
                if (passDist < 1 || passDist > 10) return;

                state.forEachOnPitch(mySide, [&](const Player& scorer) {
                    if (scorer.id == carrier->id || scorer.id == relay.id) return;
                    if (scorer.state != PlayerState::STANDING || scorer.hasActed) return;
                    if (scorer.hasSkill(SkillName::NoHands)) return;

                    // B5 (09.09.2026), tataz vada jako u HAND_OFF_SCORE vyse:
                    //   `expandChainScore` (krok 2) posila relay ke skorerovi
                    //   pres `movePlayerToward(..., relay.movementRemaining)`,
                    //   nabidka ale pripoustela jen `adjDist <= 2`. Chytani
                    //   prihravky nestoji pohyb, takze `movementRemaining` je
                    //   v okamziku nabidky totez co pri behu.
                    int adjDist = relay.position.distanceTo(scorer.position);
                    if (adjDist > relay.movementRemaining + 1) return;

                    int scorerDist = distToEndzone(scorer.position, mySide);
                    int scorerMaxReach = scorer.movementRemaining + maxGfiSquares(scorer);
                    if (scorerDist <= 0 || scorerDist > scorerMaxReach) return;

                    int score = relay.stats.agility * 3 + scorer.stats.agility * 5
                              + scorer.stats.movement - passDist * 2;
                    if (relay.hasSkill(SkillName::Catch)) score += 5;
                    if (scorer.hasSkill(SkillName::Catch)) score += 3;
                    if (score > bestChainScore) {
                        bestChainScore = score;
                        bestRelayId = relay.id;
                        bestScorerId = scorer.id;
                    }
                });
            });

            if (bestRelayId > 0 && bestScorerId > 0) {
                Macro m{MacroType::CHAIN_SCORE, carrier->id, bestRelayId, {-1, -1}};
                m.thirdId = bestScorerId;
                out.push_back(m);
            }
        }
    }

    // ADVANCE: carrier can move forward but can't score
    // ⭐⭐⭐ KLEC/K6 krok 3 (10.09.2026): NENABIZET MAKRO, KTERE NIC NEUDELA.
    //   Do dneska stacilo `dist > maxReach` a `movementRemaining > 0`; jestli
    //   `expandAdvance` vubec ma kam slapnout, se nikdo neptal. Kdyz nemel,
    //   rozbaleni vratilo prazdno a `macro_mcts.cpp` na prazdny plan vracel
    //   `END_TURN` -- propadlo tedy CELE ZBYTEK KOLA. Krok 2 to jisti i tak,
    //   ale spravne je tu nabidku vubec nedavat.
    // ⛔ Test se NEKOPIRUJE: `carrierCanAdvance` je tenka obalka nad tim TYMZ
    //   `computeAdvanceTarget`, ktery cil pak opravdu spocita.
    if (iHaveBall && carrier->canAct() && carrier->movementRemaining > 0) {
        int dist = distToEndzone(carrier->position, mySide);
        int maxReach = carrier->movementRemaining + maxGfiSquares(*carrier);
        if (dist > maxReach && carrierCanAdvance(state, *carrier)) {
            out.push_back({MacroType::ADVANCE, carrier->id, -1, {-1, -1}});
        }
    }

    // CAGE se už nenabízí (P126, 02.10.2026): klec řídí CageController
    // (bb/one_cage.h) mimo search. Hodnota v MacroType zůstává kvůli
    // indexům naučených vah policy.

    // BLITZ: not used this turn, at least one standing enemy
    // Defense-aware: prioritizes ball carrier and scoring threats
    if (!myTeam.blitzUsedThisTurn) {
        // Soupeř má míč. Volný míč = na zemi, nebo při Blitz! místo dopadu (`looseBallSquare`, jako
        // REPOSITION níž). OPRAVENO 02.10. (druhé review) — dřív `!ballOnGround`, takže kopající v
        // bonusovém kole blitzovali jako obrana proti nosiči, kterého nikdo nemá.
        bool onDef = !iHaveBall && !looseBallSquare(state).isOnPitch();
        int oppCarrierId = (state.ball.isHeld && state.ball.carrierId > 0)
                            ? state.ball.carrierId : -1;

        // Score each target (best blitzer for each)
        struct BlitzCandidate {
            int targetId;
            int bestScore;
            bool lane = false;   // N2: v pruhu postupu klece (počítá se i s vypnutým N2 — kvůli čítači)
            int scoreNoLaneTier = -999;   // P389: nejlepší skóre bez přednosti pruhu (když ji pickBlitzer nepotvrdí)
            size_t ord = 0;               // P389 (kontrola č. 4, L1): pořadí výčtu — remízy po snížení jako první seřazení
        };
        std::vector<BlitzCandidate> candidates;
        std::vector<int> unreachable;   // P389: cíle, ke kterým žádný blitzující nedojde (P157c je zkusí bez stropu)

        state.forEachOnPitch(opponent(mySide), [&](const Player& def) {
            if (def.state != PlayerState::STANDING) return;

            int targetBestScore = -999;
            int targetBestNoLane = -999;   // P389

            state.forEachOnPitch(mySide, [&](const Player& blitzer) {
                // M13 krok C (31.08.2026): BLITZ smi i LEZICI (r. 676 --
                // blitz neni Block Action). `isFreeToAct` zada STANDING, takze
                // makro vrstva by lezici blitzery vynechala, zatimco surova
                // vrstva (rules_engine, krok B) uz je nabizi. Ten nesoulad je
                // horsi nez obe krajnosti: rollouty by ocenovaly tahy, ktere
                // planovac nikdy nemuze vybrat.
                // ⚠️ !hasMoved zustava: kdo se uz hnul, blitz deklarovat nemuze.
                if (!blitzer.canDeclareAction() || blitzer.hasMoved) return;
                if (blitzer.hasSkill(SkillName::BallAndChain)) return;
                // P389: nosič blitz makro nehraje (pickBlitzer, P154) ⇒ ani skóre cíle nedává (plán = exekuce)
                if (state.ball.isHeld && state.ball.carrierId == blitzer.id) return;
                // Dosah se zkrati o vstani; pod 3 MA je vstani hod na 4+ a
                // pohyb pak nula, takze blok plati GFI (r. 690-695).
                if (blitzer.state == PlayerState::PRONE) {
                    const int gfiB = blitzer.rooted ? 0 : maxGfiSquares(blitzer);
                    if (movementAfterStandUp(blitzer) + gfiB
                        < blitzer.position.distanceTo(def.position)) return;
                }

                // P389 (uživatel 19.12.2026): kostky z pole, kam blitz dojde (dřív z pole, kde blitzující stojí);
                //   kam hra nedojde, tam blitz nebije — dvojice se do skóre cíle nepočítá.
                Position landing{-1, -1};   // jedno pole dopadu pro kostky, surf i práh P227 (chůze jednou)
                const int dice = blitzDiceFromLanding(state, blitzer, def, dauntlessInOffer, true, &landing);
                if (dice == kBlitzUnreachable) {
                    if (std::find(unreachable.begin(), unreachable.end(), def.id) == unreachable.end())
                        unreachable.push_back(def.id);
                    return;
                }
                int score = dice * 2;
                bool laneTier = false;   // P389: skóre obsahuje přednost pruhu klece

                // Sideline trap: target near sideline = fewer escape routes
                if (def.position.y <= 2 || def.position.y >= Position::PITCH_HEIGHT - 3) {
                    score += 3;
                } else if (def.position.y <= 4 || def.position.y >= Position::PITCH_HEIGHT - 5) {
                    score += 1;
                }

                if (onDef) {
                    // DEFENSE: ball carrier is top priority
                    // ⭐ P379b (uživatel 16.12.2026: „sražení nosiče > surf nosiče > surf jiného > vše ostatní“): stupeň,
                    //   ne váha. OPRAVENO 16. 12. — tady bylo +10; nosič s kostkou proti (−4 + 10) mohl skončit za cílem
                    //   se dvěma kostkami u kraje bez naší zóny (4 + 3 + 2).
                    if (def.id == oppCarrierId) {
                        score += kBlitzTierCarrier;
                    }
                    // Opponent scoring threat (can score this turn)
                    int oppEzX = (def.teamSide == TeamSide::HOME) ? 25 : 0;
                    int distEz = std::abs(def.position.x - oppEzX);
                    if (def.stats.movement + 2 >= distEz) {
                        score += 4;
                    }
                    // Free opponent (no friendly TZ on them) — more dangerous
                    if (countTacklezones(state, def.position, def.teamSide) == 0) {
                        score += 2;
                    }
                } else {
                    // ⭐⭐⭐ KOHO BLITZOVAT V ÚTOKU: SOUSEDA NAŠEHO NOSIČE
                    //   (uživatel 10.09.2026: „koho blitzovat -- je odpověď:
                    //   souseda našeho nosiče, ať nosič trpaslík nemusí
                    //   dodgovat.")
                    //
                    // ⛔ DO 10.09. TU BYLO `distanceTo(...) <= 2` S PRÉMIÍ +2,
                    //   tedy KATEGORIÁLNÍ CHYBA: soupeř, který nosiči dává blok
                    //   ZDARMA, měl stejnou váhu jako ten o dvě pole dál, který
                    //   neohrožuje nic bez vlastního blitzu.
                    // ⭐ Rozdíl je PRAVIDLOVÝ, ne odhad: soused hází blok
                    //   zdarma a NEOMEZENĚ (r. 674-676 hlídají jen pohyb),
                    //   kdežto na dvě pole musí utratit svůj JEDINÝ blitz.
                    //   Táž „dvě různé tvrdosti" jako v `P42`.
                    // ⭐⭐ A VÝPLATA ODSTRANĚNÍ JE, ŽE NOSIČ ODEJDE BEZ DODGE:
                    //   `calculateDodgeTarget` = `6 - AG + TZ` (helpers.cpp:104)
                    //   ⇒ trpasličí nosič (AG 2) potřebuje **4+ i na čistém
                    //   poli, tedy padá v 50 %**, a selhaný dodge znamená MÍČ
                    //   NA ZEMI. Elf (AG 4) má 2+ a k tomu reroll z Dodge.
                    //   ⇒ Hodnota tohohle pravidla je největší přesně u
                    //   pomalých neobratných sestav, které skutečně hrajeme.
                    // ⚠️ A v útoku se nabízí JEN JEDEN cíl (`maxBlitz = 1`
                    //   níž), takže tohle skóre nerozhoduje o preferenci, ale
                    //   o tom, koho vůbec LZE blitznout.
                    // ⚠️ VÁHA (8) je moje odvození, ne uživatelova věta:
                    //   škálou je `+10` za soupeřova nosiče v obraně, tedy
                    //   nejcennější cíl vůbec; uvolnění vlastního nosiče je
                    //   srovnatelné, ne cennější. Rozdělení kategorií je
                    //   pravidlové, velikost je k přeměření.
                    const int distToCarrier =
                        iHaveBall ? def.position.distanceTo(carrier->position) : 99;
                    if (distToCarrier == 1) {
                        score += 8;   // markuje nosiče: blok ZDARMA, neomezeně
                    } else if (distToCarrier <= 2) {
                        score += 2;   // hrozí, ale musí na to svůj jediný blitz
                    }
                    // ⭐ N2 (uživatel 25.11.2026: „1 A - vyhodnocení blitzu pro klec má vždy přednost“): soupeř v pruhu
                    //   postupu klece (1–3 sloupce před nosičem ve směru útoku, řady ±2 — týž pruh, který čte N1) dostane
                    //   prémii větší než všechny ostatní složky útoku dohromady (kraj +3, soused nosiče +8, soupeřův nosič
                    //   +5) ⇒ v útoku jde jediný nabízený blitz napřed na něj. Do 25.11. vyhrával soupeř u kraje (+3)
                    //   i 9 polí od nosiče (rozbor M11, g0035).
                    // P379b: +20 → stupeň kBlitzTierCarrier, aby pruh klece zůstal nad surfem (kBlitzTierSurf).
                    // P388/P389 (uživatel 19.12.2026): přednost pruhu jen na 2+ kostky z pole dopadu, nebo na 1 kostku
                    //   s pomocníkem k ruce (`laneBlitzHelper`, rozbalení ho přivede napřed), a jen s doběhem ≥ 50 %
                    //   („3 ano“ — riskantní blitz přednost nemá); jinak další priority (surf, ostatní).
                    // Kontrola P389 č. 2 (rychlost): stupeň pruhu se počítá, jen když by mohl zvednout skóre cíle.
                    if (iHaveBall && inCageLane(def, *carrier) && extraFeatureOn(kN2CageLaneBlitz) &&
                        score + kBlitzTierCarrier + kBlitzTierSurf > targetBestScore &&
                        laneTierFor(state, blitzer, def, offerLaneTierDice(state, blitzer, def, landing, dice, dauntlessInOffer)) !=
                            LaneTier::None) {
                        score += kBlitzTierCarrier;
                        laneTier = true;
                    }
                    if (state.ball.isHeld && state.ball.carrierId == def.id) {
                        score += 5;
                    }
                }

                // ⭐ P379b: surf jiného hráče než nosiče (rána z pole, kam blitz dojde, ho pošle do davu, ř. 639, 650-651)
                //   je druhý stupeň — pod nosičem v obraně a pruhem klece v útoku, nad vším ostatním.
                if (def.id != oppCarrierId && blitzSurfFrom(state, blitzer, def, landing)) score += kBlitzTierSurf;

                // P227: dvojice, kde by kostky volil obránce ze 3+ (ze 2 mimo nosiče), se do skóre cíle
                // nezapočítá. Kostky z pole dopadu jako ve výběru blitzujícího (pickBlitzer); počítá se
                // jen u dvojice, která by skóre cíle zvedla.
                const int scoreNoLane = score - (laneTier ? kBlitzTierCarrier : 0);
                if ((score > targetBestScore || scoreNoLane > targetBestNoLane) &&
                    !blitzDiceAllowedFrom(state, blitzer, def, landing))
                    return;

                targetBestScore = std::max(targetBestScore, score);
                targetBestNoLane = std::max(targetBestNoLane, scoreNoLane);
            });

            if (targetBestScore > -999) {
                candidates.push_back({def.id, targetBestScore, !onDef && iHaveBall && inCageLane(def, *carrier),
                                      targetBestNoLane, candidates.size()});
            }
        });

        // Sort by score descending
        const auto byScore = [](const BlitzCandidate& a, const BlitzCandidate& b) { return a.bestScore > b.bestScore; };
        std::stable_sort(candidates.begin(), candidates.end(), byScore);

        // On defense: top 2 targets for MCTS choice; on offense: top 1
        // P196 (15.10.2026): jen cíle, na které někdo opravdu smí (pickBlitzer, týž výběr jako
        // rozbalení) — v pořadí skóre se bere první proveditelný, ne první vůbec (jinak tým o blitz
        // přijde, i když na jiný cíl dosáhne; P157 c).
        const size_t maxBlitz = onDef ? 2 : 1;
        std::vector<Action> actions;
        getAvailableActions(state, actions);
        // P389 (kontrola P389, H1): přednost pruhu platí, jen když ji potvrdí výběr blitzujícího, kterým rozbalení hraje
        //   (`laneBlitzerPick`); jinak cíl dostane skóre bez ní. Dřív stačila kterákoli dvojice a `pickBlitzer` pak vybral
        //   jiného blitzujícího na 1 kostku bez pomocníka (6 porušení v 1 050 pozicích kontroly).
        // OPRAVENO 20.12.2026 (kontrola P389 č. 3, HIGH rychlost: nabídka útoku ×1,97): potvrzuje se líně, až když na cíl
        //   dojde řada v nabídce (`confirmLaneAt`), ne každý kandidát předem. Nepotvrzené skóre je horní mez skutečného ⇒
        //   cíl na řadě s potvrzeným (nebo žádným) stupněm je skutečné maximum zbytku; nepotvrzený se sníží, zbytek
        //   se znovu seřadí a na řadě je znovu nejlepší. Dřívější pozice se tím nemění (skóre jen klesají).
        // OPRAVENO 20.12.2026 (kontrola P389 č. 4, L1): zbytek se řadí podle (skóre, pořadí výčtu `ord`), ne stabilně
        //   podle skóre — snížený cíl by jinak zůstal před cílem téhož skóre s nižším pořadím a remízu by vyhrál
        //   (2 z 1 500 pozic jiný cíl než při potvrzení všech předem).
        std::vector<char> laneConfirmed(candidates.size(), 0);
        const auto confirmLaneAt = [&](size_t i) {
            while (i < candidates.size()) {
                BlitzCandidate& c = candidates[i];
                if (laneConfirmed[i] || c.bestScore == c.scoreNoLaneTier) return;
                Action ignored;
                LaneTier tier;
                if (laneBlitzerPick(state, c.targetId, actions, ignored, tier)) { laneConfirmed[i] = 1; return; }
                c.bestScore = c.scoreNoLaneTier;
                laneConfirmed[i] = 1;
                std::vector<std::pair<BlitzCandidate, char>> tail;
                for (size_t j = i; j < candidates.size(); ++j) tail.emplace_back(candidates[j], laneConfirmed[j]);
                std::stable_sort(tail.begin(), tail.end(),
                                 [](const auto& a, const auto& b) {
                                     return a.first.bestScore != b.first.bestScore ? a.first.bestScore > b.first.bestScore
                                                                                   : a.first.ord < b.first.ord;
                                 });
                for (size_t j = i; j < candidates.size(); ++j) {
                    candidates[j] = tail[j - i].first;
                    laneConfirmed[j] = tail[j - i].second;
                }
            }
        };
        // P249 (B4): soupeřův nosič, ke kterému nikdo z našich nesousedí ⇒ blitz je jediný nástroj, jak se k němu
        //   dostat, a jde jen na něj. Platí, když na něj někdo opravdu smí (pickBlitzer, P227 v kandidátech) a blitz
        //   má aspoň nějakou šanci; jinak zůstává nabídka jako dřív. Brána P245 se tu neuplatní.
        bool b4 = false;
        if (onDef && extraFeatureOn(kP249CarrierBlitzFirst) && state.ball.isHeld && state.ball.carrierId > 0) {
            const Player& c = state.getPlayer(state.ball.carrierId);
            if (c.teamSide != mySide && !someoneBlocksCarrierForFree(state, mySide, c)) {
                for (const auto& cand : candidates) {
                    if (cand.targetId != c.id) continue;
                    Action a;
                    const Macro cm{MacroType::BLITZ, -1, c.id, {-1, -1}};
                    if (pickBlitzer(state, cm, actions, a, /*count=*/false) &&
                        estimateBlitzOdds(state, state.getPlayer(a.playerId), c, false).success > 0.0) b4 = true;
                    break;
                }
            }
        }
        if (b4) ++g_p249[0];
        size_t offered = 0;
        for (size_t i = 0; i < candidates.size() && offered < maxBlitz; ++i) {
            confirmLaneAt(i);
            const Macro m{MacroType::BLITZ, -1, candidates[i].targetId, {-1, -1}};
            if (b4 && m.targetId != state.ball.carrierId) { ++g_p249[1]; continue; }
            Action ignored;
            if (!pickBlitzer(state, m, actions, ignored, /*count=*/false)) continue;
            if (onDef && extraFeatureOn(kP245CarrierBlitzGate) && state.ball.isHeld &&
                state.ball.carrierId == m.targetId) {
                // P245 bod 3: útok na nosiče (úhyb + blitz, často 2 kostky proti) jen se šancí srazit ≥ 1/2;
                //   jinak zavazet. Výjimka: nosič by jinak skóroval s šancí > 1/2 — pak i horší pokus.
                // P249: když platí B4, brána proti němu nejde — jen se započte, že by blitz zakázala.
                const Player& tgt = state.getPlayer(m.targetId);
                const Player& blitzer = state.getPlayer(ignored.playerId);
                const bool hunterMode = carrierHunter(blitzer) && teamFasterOrMoreAgile(state, mySide);
                const double hit = estimateBlitzOdds(state, blitzer, tgt, false).success;
                if (!hunterMode && hit < 0.5) {
                    // P349 (review M1): „stejně by skóroval“ se čte (≥ hledané ⇒ při pochybnosti horší pokus povolen)
                    if (readCarrierTdChance(state, tgt) > 0.5) ++g_p245[3];
                    else if (b4) ++g_p249[2];
                    else { ++g_p245[2]; continue; }
                }
            }
            out.push_back(m);
            ++offered;
            if (!onDef && iHaveBall) {   // N2 čítač: nabídka v útoku s míčem; cíl v pruhu; v pruhu byl kandidát
                long* n2 = g_n2[mySide == TeamSide::HOME ? 0 : 1];
                ++n2[0];
                if (candidates[i].lane) ++n2[1];
                if (std::any_of(candidates.begin(), candidates.end(), [](const BlitzCandidate& c) { return c.lane; })) ++n2[2];
            }
        }
        // P157c (uživatel 25.11.: „3 ano“): tah bez blitzu jen kvůli stropu — bez stropu by se nějaký cíl nabídl.
        //   P389: i cíle, které nabídka vyřadila jako nedosažitelné (pole dopadu se stropem úhybu nenašla).
        if (offered == 0 && (!candidates.empty() || !unreachable.empty()) && g_dodgeCapEnabled) {
            g_dodgeCapEnabled = false;
            for (const BlitzCandidate& c : candidates)   // kontrola P389 č. 3 (LOW): bez opakování téhož cíle
                if (std::find(unreachable.begin(), unreachable.end(), c.targetId) == unreachable.end())
                    unreachable.push_back(c.targetId);
            bool withoutCap = false;
            for (size_t i = 0; i < unreachable.size() && !withoutCap; ++i) {
                Action ignored;
                withoutCap = pickBlitzer(state, Macro{MacroType::BLITZ, -1, unreachable[i], {-1, -1}},
                                         actions, ignored, /*count=*/false);
            }
            g_dodgeCapEnabled = true;
            if (withoutCap) ++g_dodgeCapStops[2];
        }
    }

    // BLITZ_AND_SCORE: carrier can almost reach endzone, but opponent blocks path
    // Blitz the blocker out of the way, then move carrier to score
    //
    // ⛔ T5.35a (27.08.2026): DOSAH SE UŽ NEPŘIPOČÍTÁVÁ „S REZERVOU".
    //   Podmínka zněla `dist <= maxReach + 3`. To `+3` je fudge ke slovu
    //   „almost" v komentáři výše -- jenže krok 2 tohohle makra nosiče
    //   DOVEDE DO ENDZÓNY, a „skoro" TD nedává. Změřeno na korpusu 25.08.
    //   (3 000 her, M10): z 1 281 nabídek jich 944 padlo do kol, kde je
    //   BLITZ_AND_SCORE jediná skórující cesta -- a ve VŠECH 944 byl nosič
    //   dál než `MA + 2 GFI`, průměrně 10,0 pole. TD tam padlo 0,6 % a bylo
    //   JEDNO, co nosič udělal (blitz 0/21, blok bez kroku 0/376, jen krok
    //   4/328, nic 2/219; turnover shodně 32-38 %).
    //   ⇒ Nabízel se tah, který v tom kole nelze dokončit -- a P27 na tom
    //     vzorku deset dní měřilo „vadu ve volbě". Vada je v ADMISI.
    //   ⇒ Šlo tedy jen o to, přestat měřit vlastní šum: to, co zbude, je
    //     teprve vzorek, kde jde něco rozeznat.
    // ⚠️ GFI se bere STEJNĚ jako v rules_engine.cpp:36 a pathfinder.cpp:39
    //   (Sprint dává tři), aby zúžení neodmítlo nabídku, kterou hráč
    //   SKUTEČNĚ dokáže doběhnout. Blok při blitzu stojí pole pohybu, ale
    //   platí ho zpravidla SPOLUHRÁČ: výběr blitzujícího se od nosiče
    //   schválně odklání (expandBlitzAndScore, tie-break `isCarrier`).
    if (iHaveBall && carrier->canAct() && !myTeam.blitzUsedThisTurn) {
        int dist = distToEndzone(carrier->position, mySide);
        int gfi = carrier->rooted ? 0
                : maxGfiSquares(*carrier);
        int maxReach = carrier->movementRemaining + gfi;

        // Carrier can't directly score (SCORE not available) or would need to go through enemies
        if (dist > 0 && dist <= maxReach) {
            // Find opponent on the path between carrier and endzone
            int bestBlocker = -1;
            int bestBlockerDist = 999;
            state.forEachOnPitch(opponent(mySide), [&](const Player& def) {
                if (def.state != PlayerState::STANDING) return;
                // Is the defender roughly between carrier and endzone?
                int defDist = distToEndzone(def.position, mySide);
                int carrierDistEz = distToEndzone(carrier->position, mySide);
                if (defDist >= carrierDistEz) return; // defender is behind carrier
                // Is defender close to carrier's path (within 2 Y)?
                int yDiff = std::abs(def.position.y - carrier->position.y);
                if (yDiff > 2) return;
                // Is defender in carrier's TZ or blocking the direct path?
                int xDist = std::abs(def.position.x - carrier->position.x);
                if (xDist <= 2 && xDist + yDiff <= 3) {
                    int totalDist = xDist + yDiff;
                    if (totalDist < bestBlockerDist) {
                        bestBlockerDist = totalDist;
                        bestBlocker = def.id;
                    }
                }
            });

            // P227: jen když na blokujícího smí aspoň jeden blitzující (týž práh jako rozbalení).
            if (bestBlocker > 0 && extraFeatureOn(kP227BlitzDice)) {
                std::vector<Action> actions;
                getAvailableActions(state, actions);
                const Player& blocker = state.getPlayer(bestBlocker);
                bool anyAllowed = false;
                for (const Action& a : actions) {
                    if (a.type != ActionType::BLITZ || a.targetId != bestBlocker) continue;
                    // + strop úhybu jako rozbalení (nezávislá kontrola P387 19.12.2026) — jinak nabídka, která se nerozbalí
                    anyAllowed = blitzDiceAllowed(state, state.getPlayer(a.playerId), blocker, true) &&
                                 !blitzDodgeCapped(state, state.getPlayer(a.playerId), blocker);
                    if (anyAllowed) break;
                }
                if (!anyAllowed) bestBlocker = -1;
            }
            if (bestBlocker > 0) {
                ++g_basOfferSearch;
                out.push_back({MacroType::BLITZ_AND_SCORE, carrier->id, bestBlocker, {-1, -1}});
            }
        }
    }

    // BLOCK: favorable block (2+ dice, attacker chooses)
    state.forEachOnPitch(mySide, [&](const Player& att) {
        // OPRAVENO 17.11.2026 (P304 bod 2, uživatel „ano“) — tu stálo `!att.canAct()` (jen STOJÍCÍ), takže ležící s Jump Up
        //   blok z lehu (ř. 8199-8204) od AI nikdy nedostal, i když ho primitivní BLOCK nabízel. Stav hlídá `mayBlockNow`.
        if (att.hasActed) return;
        if (att.state != PlayerState::STANDING && !extraFeatureOn(kP304ProneBlock)) return;   // rameno měření
        if (!mayBlockNow(att)) return;   // P196: táž podmínka jako primitivní BLOCK (rules_engine.h)
        if (att.hasSkill(SkillName::BallAndChain)) return;

        auto adj = att.position.getAdjacent();
        for (auto& pos : adj) {
            if (!pos.isOnPitch()) continue;
            const Player* def = state.getPlayerAtPosition(pos);
            if (!def || def->teamSide == mySide) continue;
            if (def->state != PlayerState::STANDING) continue;

            // One-die blocks were not merely rejected, they were never
            // generated -- the search could not weigh one even when it was
            // the right play. For a player with Block that is wrong: Both
            // Down costs him nothing, so the only turnover face left is
            // Attacker Down at 1/6, against a 4.6% casualty chance per
            // knockdown on AV8. The dwarf guide puts it plainly -- Block and
            // Tackle "make even 1D blocks with confidence" -- and a team of
            // AV9 Blockers throwing 1.26 blocks a turn is the reason our
            // attrition funnel starts too narrow to produce casualties
            // (2026-08-11: 0.87 casualties and 0.14 deaths a game, with the
            // casualty table itself verified exact against CRP).
            //
            // Without Block a one-die block is a 1/3 turnover and stays out,
            // and so do uphill blocks where the defender picks the die
            // (negative count). The ball carrier is excluded outright: his
            // turnovers are the ones that end drives.
            int dice = getBlockDiceCount(state, att, *def, false, dauntlessInOffer);
            const bool carrierOnOneDie = dice == 1 && state.ball.isHeld && state.ball.carrierId == att.id;
            // P249b (uživatel 4.11.2026: „i když je šance pod polovinu jen málo — stále preferuji zkusit jej srazit“;
            //   „Grunner na nosiče … jde vždy na 2 proti — vyhýbá se 3 proti“): na soupeřova nosiče se blok nabízí
            //   i na 1 kostku bez Block a na 2 proti (obránce volí ze 2), nikdy na 3 proti. Turnover tu váží míč.
            const bool onOppCarrier = state.ball.isHeld && state.ball.carrierId == def->id;
            const bool carrierAnyChance = extraFeatureOn(kP249bCarrierBlock) && onOppCarrier && !carrierOnOneDie &&
                                          (dice == 1 || dice == -2);
            if (carrierAnyChance && !(hitAllowed(state, att, dice) && !carrierOnOneDie)) noteP249Extra(0);
            if ((hitAllowed(state, att, dice) && !carrierOnOneDie) || carrierAnyChance) {
                // P248: lovec blokuje jiného než nosiče jen s revanší pod mezí (stojí, kde je).
                if (extraFeatureOn(kP248HunterGuard) && carrierHunter(att) &&
                    !(state.ball.isHeld && state.ball.carrierId == def->id) &&
                    hunterExposedAt(state, att, att.position)) { ++g_p248[0]; continue; }
                out.push_back({MacroType::BLOCK, att.id, def->id, {-1, -1}});
            }
        }
    });

    // PICKUP: ball on ground, top-2 pickers by AG/distance/skills.
    // A single bestPicker candidate left the search with no alternative
    // recoverer at all: per-turn ground recovery sat at ~28% and the
    // near-ball pickup miss at 82% across two independent minings
    // (evidence/fable_replay_mining_findings.md 07-02, _20260714 07-14;
    // master-list item 7). The macro list is emitted BEST-FIRST -- the
    // prior-floor split in macro_mcts.cpp (expand(), case PICKUP) relies
    // on this ordering contract.
    if (ballOnGround) {
        const Player* bestPicker = nullptr;
        int bestPickerScore = -999;
        const Player* secondPicker = nullptr;
        int secondPickerScore = -999;
        // Gate: a second picker more than 25 points behind (~1.5 pips of
        // pickup chance, ~5 squares of extra distance) is categorically
        // worse -- emitting it would only donate floored prior mass.
        constexpr int kSecondPickerMaxGap = 25;

        state.forEachOnPitch(mySide, [&](const Player& p) {
            // M5/A7 (29.08.2026): lezici hrac smi vstat a UTRATIT ZBYTEK
            // pohybu -- r. 668-671, "at a cost of THREE SQUARES of his
            // movement ... The player may take ANY Action other than a Block
            // Action". P45 udelal vstavani dosazitelnym, ale jen NA MISTE
            // (REPOSITION na vlastni pole), takze lezici hrac u volneho mice
            // se k nemu ten tah nikdy nedostal. Executor to umi uz ted:
            // `movePlayerToward` bere "prone a uz na cili" jako nedokoncene,
            // postavi ho a pokracuje. Chybela jen NABIDKA -- tataz trida jako
            // F12 Leap, P45 vstavani a M4 Sprint.
            const bool prone = (p.state == PlayerState::PRONE);
            if (prone) {
                if (p.hasActed || p.hasMoved) return;   // P93: zony akci nebrani
            } else if (!isFreeToAct(p)) {
                return;
            }
            if (p.hasSkill(SkillName::BallAndChain)) return;
            if (p.hasSkill(SkillName::NoHands)) return;

            // Rozpocet po vstani. Jump Up (r. 8196-8198) vstava zdarma;
            // pod 3 MA je vstani na 4+ a `resolveStandUp` pak nuluje pohyb
            // (move_handler.cpp:390, "any further step must be a GFI"), takze
            // zbytek je v obou tech pripadech presne to, co zbyde.
            const int afterStand = movementAfterStandUp(p);

            int dist = p.position.distanceTo(state.ball.position);
            int maxReach = afterStand + maxGfiSquares(p);
            if (dist > maxReach) return;

            // Rank by the COMPUTED chance of coming up with the ball, not by
            // a linear AG/skill proxy (2026-08-07, user doctrine "prefer the
            // reliable handler"). The proxy was blind to what makes a pickup
            // hard in practice: tackle zones ON THE BALL and weather. Those
            // hurt a low-AG body disproportionately (a marked ball costs an
            // AG2 dwarf a third of his chance but an AG4 runner far less),
            // so on exactly the situations the staged planner kept failing
            // (mined g0003) the proxy still nominated the nearest dwarf.
            // Priced by the engine's own target formula evaluated at the
            // ball square, plus Sure Hands' personal reroll; the team reroll
            // is deliberately NOT assumed (shared scarce resource). Distance
            // stays secondary at ~1 square = 5 chance points, keeping the
            // old trade-off (1 AG pip ~ 3.3 squares).
            double chance = pickupRollChance(state, p, state.ball.position);
            // P250 (uživatel 5.11.2026; rozbor A18: z 21 turnoverů po vyraženém míči 15 padlo na úhybu cestou, 6 na
            //   zvednutí): cena zvedače je šance CELÉ akce — doběh bez pádu (úhyby a GFI) × zvednutí.
            if (extraFeatureOn(kP250PickerPathRisk) && dist > 0) {
                const double pathFail = pathFailProb(state, p, state.ball.position, maxReach, Position{-1, -1});
                if (pathFail > 0.0) { chance *= (1.0 - pathFail); ++g_p250[0]; }
            }
            int score = static_cast<int>(std::lround(chance * 100.0)) - dist * 5;

            if (score > bestPickerScore) {
                secondPickerScore = bestPickerScore;
                secondPicker = bestPicker;
                bestPickerScore = score;
                bestPicker = &p;
            } else if (score > secondPickerScore) {
                secondPickerScore = score;
                secondPicker = &p;
            }
        });

        if (!bestPicker) {
            // findNearestFreePlayer() is a generic helper (also used for CAGE
            // movement, where "can't reach this turn" is fine) -- it has no
            // reach or NoHands check. For PICKUP specifically, an unreachable
            // or NoHands fallback pick would emit a macro that's a guaranteed
            // wasted action (2026-07-02, project_bloodbowl_roadmap_20260702
            // Tier 1 item 3, Opus 4.8 finding). Apply the same checks the main
            // loop above already applies before accepting the fallback.
            const Player* fallback = findNearestFreePlayer(state, state.ball.position);
            if (fallback && !fallback->hasSkill(SkillName::NoHands) &&
                fallback->position.distanceTo(state.ball.position) <= fallback->movementRemaining + maxGfiSquares(*fallback)) {
                bestPicker = fallback;
            }
        }
        if (bestPicker) {
            out.push_back({MacroType::PICKUP, bestPicker->id, -1, state.ball.position});
        }
        // P250 (uživatel 5.11.2026: „pokud by se mělo zvedat s vysokým rizikem, je lepší míč obestoupit“): přesun bez hodu
        //   na pole vedle volného míče pro dva nejbližší volné hráče — nabídka vedle zvednutí, vybere MCTS.
        if (extraFeatureOn(kP250Surround)) {
            // ⭐ P302 krok 2 (12.11.2026): krok 1 změřil, že obestoupení na NEJBLIŽŠÍ pole škodí (šance soupeře míč mít
            //   +0,022, +2σ). Pole se vybírá podle šance soupeře míč zvednout (`opponentPickupChance` s hráčem na tom poli)
            //   a přesun se nabídne jen, když ji proti dnešku sníží.
            const bool worst = extraFeatureOn(kP302SurroundWorst);
            const TeamSide oppSide = opponent(mySide);
            const double baseChance = worst ? opponentPickupChance(state, oppSide) : 0.0;
            std::vector<std::pair<int, const Player*>> near;
            state.forEachOnPitch(mySide, [&](const Player& p) {
                if (!isFreeToAct(p) || p.state != PlayerState::STANDING) return;
                if (p.position.distanceTo(state.ball.position) <= 1) return;               // už stojí u míče
                near.push_back({p.position.distanceTo(state.ball.position), &p});
            });
            std::sort(near.begin(), near.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
            // P304 (review 16.11.2026): jedna kopie desky na celé hledání (dřív kopie celého GameState na každé pole
            //   v horké cestě MCTS); hráč se na kandidáta jen přesune a po hledání vrátí.
            std::optional<GameState> what;
            // P305: soupeř míč zvednout nemůže ⇒ žádné pole jeho šanci nesníží — po polích se nehledá (čítače stejné)
            const bool search = worst && baseChance > 1e-9;
            if (search) what.emplace(state);
            int offeredSurround = 0;
            for (const auto& [d, p] : near) {
                if (offeredSurround >= 2) break;
                std::vector<Position> reach;
                diceFreeReach(state, *p, reach);
                std::vector<Position> squares;                    // pole vedle míče, kam dojde bez hodu
                Position nearest{-1, -1};
                int nearestD = 99;
                for (const Position& q : reach) {
                    if (q.distanceTo(state.ball.position) != 1) continue;
                    squares.push_back(q);
                    const int dq = p->position.distanceTo(q);
                    if (dq < nearestD) { nearestD = dq; nearest = q; }
                }
                if (nearest.x < 0) continue;
                Position pick = nearest;
                if (worst) {
                    const auto [best, bestChance] = search ? hardestSquareForOpponent(*what, *p, squares, oppSide)
                                                           : std::pair<Position, double>{nearest, baseChance};
                    if (!(bestChance < baseChance - 1e-9)) { ++g_p302[1]; continue; }   // soupeři nic neztíží
                    if (best != nearest) ++g_p302[0];
                    pick = best;
                }
                out.push_back({MacroType::REPOSITION, p->id, -1, pick});
                ++offeredSurround; ++g_p250[1];
            }
        }
        // Secondary picker: only from the main loop (never from the
        // findNearestFreePlayer fallback -- secondPicker stays null there).
        if (secondPicker &&
            bestPickerScore - secondPickerScore <= kSecondPickerMaxGap) {
            out.push_back({MacroType::PICKUP, secondPicker->id, -1, state.ball.position});
        }
    }

    // PASS: have ball, the relevant action not used, teammate in range
    // 2026-08-17 (P4/P26): tohle makro se při expanzi provede jako HAND_OFF,
    // když je cíl soused, a jako hod jinak -- takže se hlídá ten limit, který
    // se opravdu spotřebuje. Vnější podmínka pustí dál, dokud je volný aspoň
    // jeden z nich; rozhodne se uvnitř, až je známá vzdálenost.
    if (iHaveBall && carrier->canAct()
        && !(myTeam.passUsedThisTurn && myTeam.handOffUsedThisTurn)) {
        // P253: nabídky se sbírají a teprve pak vydají — když aspoň jedna vyjde jen se skilly (Pass/Catch),
        // vypadnou ty, které stojí na týmovém přehozu (uživatel: „preferovat má skill pass a catch“).
        // Review P253: jen v rámci stejného druhu (hod × předání) a jen když nabídka bez týmového přehozu vede
        // aspoň stejně blízko k endzóně — „preferovat“, ne zahodit lepší plán (např. přihrávku do skórovací zóny).
        struct PassOffer { int targetId; bool skillOk; bool emergency; bool handOff; int targetDist; };
        std::vector<PassOffer> passOffers;
        state.forEachOnPitch(mySide, [&](const Player& target) {
            if (target.id == carrier->id) return;
            if (target.state != PlayerState::STANDING) return;
            int dist = carrier->position.distanceTo(target.position);
            int targetDist = distToEndzone(target.position, mySide);
            int carrierDist = distToEndzone(carrier->position, mySide);
            // P266 (uživatel 9.11.2026: „hail mary když je oponent daleko“): spoluhráč mimo pravítko vpřed, u cíle
            //   do 3 polí žádný stojící soupeř ⇒ Hail Mary (3 rozptyly, nikdo nesebere). Cenu neodhaduje — rozhodne
            //   hledání; nespotřebuje týmový přehoz, proto skillOk (přednost P253 ho nevyřadí).
            if (!myTeam.passUsedThisTurn && passTargetLegal(state, *carrier, target.position).hailMary) {
                if (hailMaryPassWorthOffering(state, *carrier, target))
                    passOffers.push_back({target.id, true, false, false, targetDist});
                return;
            }
            if (dist > 10 || dist < 1) return;

            // "Ahead of the carrier" is the right gate for a THROW, whose point
            // is ground. It is the wrong gate for a hand-off, whose point is
            // getting the ball off a man who should not be holding it -- and
            // pricing hand-offs correctly (38dcad6) without fixing the gate
            // made things worse, not better: measured over 3000 games, the
            // Longbeard share of carrying turns went from 1-4% up to 6-10%,
            // because any Longbeard standing one square further forward was a
            // legal target for a Runner. The offer answered "is he ahead" when
            // the question is "is he a better pair of hands".
            //
            // So the swap has its own gate, as the fix queue specified: the
            // criterion is "the carrier is wrong", not "the receiver is nicer".
            // Wrong means AG2 without Sure Hands -- our Longbeards, Blockers and
            // Slayers, who fumble a dodge half the time and have nothing to
            // re-roll it with. Better means a genuinely safer pair of hands,
            // not one point of anything. And the ball may not go backwards to
            // get there.
            const bool handOff = dist == 1;
            if (handOff ? myTeam.handOffUsedThisTurn : myTeam.passUsedThisTurn) return;
            auto poorHands = [](const Player& p) {
                return p.stats.agility <= 2 && !p.hasSkill(SkillName::SureHands);
            };
            // For a hand-off the swap gate REPLACES the ground gate rather than
            // joining it. Gating on "ahead" alone is what let a Runner give the
            // ball to a Longbeard standing one square further up, and forward is
            // the direction the damage actually ran in.
            const bool swap = poorHands(*carrier) && !poorHands(target) &&
                              targetDist <= carrierDist;
            if (!handOff && targetDist >= carrierDist) return;   // throws need ground

            // A pass was offered to anyone with the ball, at any agility,
            // toward any team-mate ahead of him. For this side that is a
            // standing invitation to lose the drive: measured on the 08-11
            // corpus, 21 turnovers came from our own AG2 throws and catches.
            // Two rolls at AG2 complete about a quarter of the time
            // (quick pass 50% x catch 50%); even a Runner to a Runner is 44%.
            //
            // So it is offered only when it is likely to work, OR when the
            // half ends without it anyway -- the user's rule is that dwarves
            // pass "only in an emergency". Emergency is not a mood: it is the
            // last two turns, the carrier out of reach of the endzone, and a
            // team-mate who is not.
            // P257: legalita na jednom místě (helpers.cpp passTargetLegal); Hail Mary se tu nenabízí (jako dřív)
            const PassLegality leg = passTargetLegal(state, *carrier, target.position);
            if (!leg.legal || leg.hailMary) return;
            const PassRange range = leg.band;
            // P256: modifikátory hodu z téhož místa jako resolver (helpers.cpp throwRollMods)
            const int throwTarget = agilityRollTarget(carrier->stats.agility, throwRollMods(state, *carrier, range));
            // chycení: totéž místo jako engine (helpers.cpp calculateCatchTarget) — +1 za přesnou přihrávku
            // i za předání (resolveHandOff), Diving Catch jen u přesné přihrávky
            const int catchTarget = calculateCatchTarget(state, target, 1, !handOff);
            auto chance = [](int t) {
                return (7.0 - static_cast<double>(t)) / 6.0;
            };
            // expandPass() performs a HAND_OFF whenever the target is adjacent
            // and only falls back to a throw beyond that -- but this filter
            // priced every offer as a throw, so it was vetoing an action nobody
            // was ever going to take. resolveHandOff (pass_handler.cpp) has no
            // throw roll at all and catches at the same +1 the accurate-pass
            // branch here already assumes, so at distance 1 the completion
            // chance simply IS the catch chance.
            //
            // Longbeard AG2 -> Blitzer AG3 in the clear was priced
            // 0.50 x 0.67 = 33% and thrown away; the hand-off it would have
            // performed is 67%. The comment above concedes the same thing
            // about "even a Runner to a Runner is 44%" -- that pair is 67% too.
            // Under the old price no hand-off between any two dwarves we field
            // cleared 0.5, so the macro was dead in every turn of every game,
            // and with it the only way to get the ball off a carrier who should
            // not be holding it (measured 2026-08-13).
            // P253: s přehozy, jak je engine opravdu hodí (P247) — dřív bez přehozů, takže brána odmítala
            // přihrávky, které s Pass / Catch / týmovým přehozem dojdou (AG3 krátká k volnému AG3: 0,33 × s
            // týmovým přehozem ~0,47; s Pass a Catch ~0,62).
            // Animosity (ř. 7796-7811): na 1 míč nepoletí (zůstane nosiči) — šance, že předání vůbec proběhne
            const double anim = animosityGiveChance(*carrier, target);
            PassChance pc = passCompletionChance(
                handOff ? -1.0 : chance(throwTarget), chance(catchTarget),
                carrier->hasSkill(SkillName::Pass), target.hasSkill(SkillName::Catch),
                myTeam.canUseReroll(), carrier->hasSkill(SkillName::Loner), target.hasSkill(SkillName::Loner));
            pc.withTeam *= anim;
            pc.skillOnly *= anim;
            // vypínač kP253PassPricing (měření P253): vypnuto = dřívější cena bez přehozů a bez přednosti skillů
            const bool p253 = extraFeatureOn(kP253PassPricing);
            const double rawComplete = anim * (handOff ? chance(catchTarget) : chance(throwTarget) * chance(catchTarget));
            const double complete = p253 ? pc.withTeam : rawComplete;

            const int turnsLeft = 9 - myTeam.turnNumber;
            const bool emergency =
                turnsLeft <= 2 &&
                carrierDist > static_cast<int>(carrier->movementRemaining) + 2 &&
                targetDist <= static_cast<int>(target.stats.movement) + 2;

            // A hand-off must clear BOTH gates: it has to be a swap worth making
            // and likely to arrive. The emergency clause stays common to both --
            // the half ends without it either way.
            const bool worthIt = handOff ? (swap && complete >= 0.5)
                                         : (complete >= 0.5);
            if (p253 && (worthIt && !emergency) && rawComplete < 0.5) ++g_p253[0];   // P253 čítač (pozitivní kontrola)
            if (worthIt || emergency) {
                const bool skillOk = !p253 || (handOff ? (swap && pc.skillOnly >= 0.5) : (pc.skillOnly >= 0.5));
                passOffers.push_back({target.id, skillOk, emergency, handOff, targetDist});
            }
        });
        // P260: nejbližší nabídka bez týmového přehozu zvlášť pro hod [0] a předání [1] (O(n) místo O(n²))
        int minSkillDist[2] = {1 << 20, 1 << 20};
        for (const PassOffer& s : passOffers)
            if (s.skillOk) minSkillDist[s.handOff] = std::min(minSkillDist[s.handOff], s.targetDist);
        for (const PassOffer& o : passOffers) {
            // P253: přednost nabídky, která týmový přehoz nespotřebuje
            const bool preferredElsewhere = !o.skillOk && !o.emergency && minSkillDist[o.handOff] <= o.targetDist;
            if (preferredElsewhere) { ++g_p253[1]; continue; }
            if (o.handOff) ++g_handOffOffers;   // P21, see takeHandOffOfferEvalsInSearch() — až vydaná nabídka
            out.push_back({MacroType::PASS_ACTION, carrier->id, o.targetId, {-1, -1}});
        }
    }

    // P268 (uživatel 9.11.2026: „bomba i hod spoluhráčem“) — dřív hlavní AI bombu ani hod spoluhráčem neměla.
    offerBombAndTtmMacros(state, mySide, out);

    // FOUL: foul not used, prone/stunned enemy adjacent
    if (!myTeam.foulUsedThisTurn) {
        state.forEachOnPitch(mySide, [&](const Player& fouler) {
            // P316 (uživatel 24.11.: „2 ano, 3 ano“): faulovat smí i ležící — resolver ho napřed postaví
            //   (ř. 670-676; foul pole pohybu nestojí, ř. 1839-1843); asistence počítá `resolveFoul` (ř. 1844-1851).
            if (!fouler.canDeclareAction()) return;
            if (fouler.hasSkill(SkillName::BallAndChain)) return;

            auto adj = fouler.position.getAdjacent();
            for (auto& pos : adj) {
                if (!pos.isOnPitch()) continue;
                const Player* target = state.getPlayerAtPosition(pos);
                if (!target || target->teamSide == mySide) continue;
                if (target->state != PlayerState::PRONE &&
                    target->state != PlayerState::STUNNED) continue;
                out.push_back({MacroType::FOUL, fouler.id, target->id, {-1, -1}});
                return; // one foul macro per fouler is enough
            }
        });
    }

    // REPOSITION: free (no adjacent enemies) standing player
    // Smart targeting: carrier protection, safety player, defensive screen
    int myEndzone = endzoneX(opponent(mySide));  // our own endzone to defend
    // Volný míč pro obklíčení: na zemi, nebo při Blitz! místo dopadu (uživatel 02.10. #3 — dřív
    // kopající v bonusovém kole bránili, jako by míč nebyl). PICKUP výš zůstává jen pro míč na zemi.
    const Position loosePos = looseBallSquare(state);
    const bool ballLoose = loosePos.isOnPitch();
    bool onDefense = !iHaveBall && !ballLoose;
    bool receiverPlaced = false;
    bool hunterPlaced = false;
    bool cageTagPlaced = false;
    bool interceptPlaced = false;
    bool safetyPlaced = false;
    bool markerPlaced = false;
    int turnsLeft = std::max(0, 9 - myTeam.turnNumber);
    int endzoneGuardCount = 0;
    int screenSlot = 0;
    // ⭐ W-CIL merenie 02.09.: ktera vetev cil vydala. Cislo odpovida
    //   poradi prirazeni `target = ...` v retezu nize; 0 = zadna (nemelo by nastat).
    int repBranch = 0;

    // Pre-compute defensive info
    const Player* oppCarrierPtr = nullptr;
    int oppScoringThreatCount = 0;
    if (onDefense) {
        if (state.ball.isHeld && state.ball.carrierId > 0) {
            oppCarrierPtr = &state.getPlayer(state.ball.carrierId);
            if (!oppCarrierPtr->isOnPitch()) oppCarrierPtr = nullptr;
        }
        state.forEachOnPitch(opponent(mySide), [&](const Player& op) {
            if (op.state != PlayerState::STANDING) return;
            int oppEzX = (op.teamSide == TeamSide::HOME) ? 25 : 0;
            int dist = std::abs(op.position.x - oppEzX);
            if (op.stats.movement + 2 >= dist &&
                countTacklezones(state, op.position, op.teamSide) == 0) {
                oppScoringThreatCount++;
            }
        });
    }

    state.forEachOnPitch(mySide, [&](const Player& p) {
        if (!isFreeToAct(p)) return;
        if (p.hasSkill(SkillName::BallAndChain)) return;
        if (iHaveBall && p.id == carrier->id) return; // carrier has SCORE/ADVANCE

        // Check if player is free (no adjacent enemies)
        bool hasAdjacentEnemy = false;
        auto adj = p.position.getAdjacent();
        for (auto& pos : adj) {
            if (!pos.isOnPitch()) continue;
            const Player* other = state.getPlayerAtPosition(pos);
            if (other && other->teamSide != mySide && other->state == PlayerState::STANDING) {
                hasAdjacentEnemy = true;
                break;
            }
        }
        if (hasAdjacentEnemy) return;   // P211: útěk agilních z kontaktu až na konci tahu (endOfTurnEscape)

        Position target;

        if (ballLoose) {
            // Loose ball: surround it -- stand ADJACENT, never on the ball's
            // own square. Any move landing there auto-triggers a real pickup
            // roll (move_handler.cpp), which would make this the one
            // REPOSITION that secretly gambles; an actual pickup attempt is
            // the PICKUP macro's job (item 11). Already adjacent = already
            // denying, stay put.
            if (p.position.distanceTo(loosePos) == 1) {
                repBranch = 1;
                target = p.position;
            } else {
                Position bestAdj{-1, -1};
                int bestDist = 999;
                for (auto& apos : loosePos.getAdjacent()) {
                    if (!apos.isOnPitch()) continue;
                    if (state.getPlayerAtPosition(apos) != nullptr) continue;
                    int d = p.position.distanceTo(apos);
                    if (d < bestDist) {
                        bestDist = d;
                        bestAdj = apos;
                    }
                }
                if (bestAdj.x < 0) return;  // ball fully surrounded
                repBranch = 2;
                target = bestAdj;
            }
        } else if (iHaveBall) {
            // Offense: support carrier (cage corners, screen ahead, receiver setup)
            int dx = forwardDx(mySide);
            int carrierDist = p.position.distanceTo(carrier->position);
            int ezX = endzoneX(mySide);

            // Hunter/shield split: fast players (MA≥7) pressure opponent scoring threats
            // while slow players stay as shields near carrier
            if (!hunterPlaced && p.stats.movement >= 7 && carrierDist > 4) {
                Position huntTarget = carrier->position;
                int bestThreat = -999;
                state.forEachOnPitch(opponent(mySide), [&](const Player& opp) {
                    if (opp.state != PlayerState::STANDING) return;
                    int threat = opp.stats.movement * 2 + opp.stats.agility;
                    if (countTacklezones(state, opp.position, opp.teamSide) == 0) threat += 5;
                    if (threat > bestThreat) {
                        bestThreat = threat;
                        huntTarget = opp.position;
                    }
                });
                repBranch = 3;
                target = huntTarget;
                hunterPlaced = true;
            }
            // Receiver setup: when ≤2 turns left, send fast player near endzone
            // as a pass/hand-off target for next turn's scoring chain
            else if (!receiverPlaced && turnsLeft <= 2 && p.stats.movement >= 6 &&
                carrierDist > 3) {
                int recvY = carrier->position.y + ((p.position.y > carrier->position.y) ? 2 : -2);
                recvY = std::clamp(recvY, 2, 12);
                int recvX = ezX - dx * 3; // 3 squares from endzone (reachable next turn)
                recvX = std::clamp(recvX, 1, 24);
                repBranch = 4;
                target = {static_cast<int8_t>(recvX), static_cast<int8_t>(recvY)};
                receiverPlaced = true;
            } else if (carrierDist <= 3) {
                // Already near carrier — move to cage/screen position ahead of carrier
                repBranch = 5;
                target = {static_cast<int8_t>(carrier->position.x + dx * 2),
                          static_cast<int8_t>(carrier->position.y)};
            } else {
                // ⭐⭐⭐ W-CIL/vetev 6 (02.09.): DRIV `target = carrier->position`.
                //   Zmereno: 71 229 cilu, z toho 100 % obsazenych -- vzdycky
                //   nasim vlastnim nosicem. Na hrace se v pohybu stoupnout NEDA
                //   (nabidka dava jen prazdna pole), takze ten cil byl
                //   nedosazitelny Z KONSTRUKCE: chuze k nemu dosla na dosah,
                //   pak uz nezmensila vzdalenost a spustila pojistku proti
                //   smycce. Uzivatel 02.09.: „v pohybu mi 'jdi na pole obsazene
                //   souperem' nesedi" -- a s vlastnim nosicem je to totez.
                //
                //   ⭐ Spravny cil je ROH KLECE, a roh je podle uzivatele
                //     (02.09.) VYHRADNE DIAGONALA: „roh musi byt presne roh
                //     a nikdo dalsi vedle nosice" -- ortogonalni pole u nosice
                //     maji zustat PRAZDNA (podminka K-c). Proto `cornersOnly`.
                //   ⭐ A `wantEnemyTz=false`: roh v souperove tacklezone byt
                //     nesmi.
                repBranch = 6;
                const Position corner = standableNextTo(
                    state, carrier->position, mySide, p.position,
                    /*cornersOnly=*/true,
                    /*maxDist=*/static_cast<int>(p.movementRemaining));
                // ⛔ Kdyz zadny volny cisty roh neni, nabidku VYNECHAME.
                //   Vydat nedosazitelny cil je horsi nez nevydat zadny: stal
                //   by hraci cely jeho pohyb a skoncil by na pojistce.
                if (corner.x < 0) return;
                target = corner;
            }
        } else if (onDefense) {
            // Defense: safety + marker on carrier + endzone guard + screen
            Position oppBallPos = state.ball.isOnPitch() ? state.ball.position
                : Position{static_cast<int8_t>(endzoneX(mySide)), 7};

            // Strategy 0: Cage corner tag — break opponent cage (one player at a time)
            bool usedCageTag = false;
            if (!cageTagPlaced && oppCarrierPtr != nullptr) {
                int cageCount = 0;
                state.forEachOnPitch(opponent(mySide), [&](const Player& opp) {
                    if (opp.id == oppCarrierPtr->id) return;
                    if (opp.state != PlayerState::STANDING) return;
                    if (oppCarrierPtr->position.distanceTo(opp.position) == 1) cageCount++;
                });
                if (cageCount >= 2) {
                    Position bestCorner = oppCarrierPtr->position;
                    int minFriendlyTZ = 999;
                    for (auto& apos : oppCarrierPtr->position.getAdjacent()) {
                        if (!apos.isOnPitch()) continue;
                        if (state.getPlayerAtPosition(apos)) continue;
                        int friendlyTZ = countTacklezones(state, apos, opponent(mySide));
                        if (friendlyTZ < minFriendlyTZ) {
                            minFriendlyTZ = friendlyTZ;
                            bestCorner = apos;
                        }
                    }
                    if (bestCorner.x != oppCarrierPtr->position.x ||
                        bestCorner.y != oppCarrierPtr->position.y) {
                        repBranch = 7;
                        target = bestCorner;
                        cageTagPlaced = true;
                        usedCageTag = true;
                    }
                }
            }
            // Strategies 0.5-4: only when cage tag not used this iteration
            if (!usedCageTag) {
            // Strategy 0.5: Intercept lane -- put a defender between the
            // carrier and the defended endzone in the carrier's ACTUAL Y
            // lane. The fixed safety spot (y=7) and the fixed screen Ys
            // {3,5,7,9,11} never cover a carrier sprinting the flank
            // (y=1-2 / 12-13), so nothing ever actually stood in his lane
            // (research_fable_20260709 section 3b, "screen=0" hole). One
            // interceptor per generation pass; cheap point geometry only,
            // no pathfinding -- MCTS arbitrates whether the macro is used.
            bool usedIntercept = false;
            if (!interceptPlaced && oppCarrierPtr != nullptr) {
                int dxOpp = forwardDx(opponent(mySide)); // carrier's attack direction
                // Intercept point: halfway between the carrier and the
                // defended endzone (same X idiom as Strategy 4's screenX),
                // in the carrier's own lane, clamped off the sidelines.
                int laneX = (oppCarrierPtr->position.x + myEndzone) / 2;
                // 8.12.2026: proti Frenzy i řada 1/13 pryč (doktrína P131, sidelineRowsAgainst) — dřív vždy 1..13
                const int edge = sidelineRowsAgainst(state, mySide);
                int laneY = std::clamp(static_cast<int>(oppCarrierPtr->position.y), edge, 14 - edge);
                Position lane{static_cast<int8_t>(std::clamp(laneX, 1, 24)),
                              static_cast<int8_t>(laneY)};
                // Gate: only a defender who is goal-side of the carrier
                // (2-square slack to cut back in) and can reach the lane
                // within two activations commits to it; everyone else
                // falls through to Strategies 1-4 unchanged.
                bool goalSide =
                    (p.position.x - oppCarrierPtr->position.x) * dxOpp >= -2;
                if (goalSide && p.position.distanceTo(lane) <= p.stats.movement * 2) {
                    repBranch = 8;
                    target = lane;
                    interceptPlaced = true;
                    usedIntercept = true;
                }
            }
            if (!usedIntercept) {
            // Strategy 1: Safety player (fast, near our endzone)
            if (!safetyPlaced && p.stats.movement >= 6) {
                repBranch = 9;
                target = {static_cast<int8_t>(extraFeatureOn(kP242SafetyDepth) ? safetyDepthX(state, mySide) : myEndzone),
                          static_cast<int8_t>(7)};
                safetyPlaced = true;
            }
            // Strategy 2: Pressure marker — move toward opponent carrier
            else if (!markerPlaced && oppCarrierPtr != nullptr) {
                // ⭐⭐⭐ W-CIL/vetev 10 (02.09.): DRIV `target = oppCarrier->position`.
                //   Zmereno: 26 022 cilu, z toho 100 % obsazenych SOUPEREM.
                //   Uzivatel 02.09.: „ted resime pohyb a ne blitz - tak mi
                //   'jdi na pole obsazene souperem' nesedi." Ma pravdu doslova:
                //   na soupere se stoupnout neda, a kdo ho chce uderit, dela
                //   BLOK nebo BLITZ -- jinou akci. Tenhle cil tedy nevyjadroval
                //   zamer, byl proste spatne napsany.
                //
                //   Znackovat znamena STAT VEDLE NEJ, tedy na volnem sousednim
                //   poli. ⚠️ Na rozdil od rohu klece tu NENI `cornersOnly`:
                //   znackovat jde z ortogonaly i z diagonaly stejne dobre,
                //   tacklezona plati na vsech osm smeru.
                repBranch = 10;
                // ⚠️ K4: `maxDist` se tu ZAMERNE NEDAVA. Zmereno, ze i tahle
                //   vetev ma 50,0 % cilu mimo dosah (a safety 69,6 %, endzone
                //   guard 76,9 % vc. 16,3 % NIKDY), ale u markovani/safety muze
                //   byt vicekolovy pochod legitimni zamer, kdezto ROH KLECE ma
                //   smysl jen kdyz stoji NA KONCI TOHOHLE tahu. Pet obrannych
                //   testu to potvrdilo tim, ze na filtr spadly.
                //   ⇒ Vedeno jako `K4b`, opravovat se to bude s vlastnim
                //     dukazem, ne paskalne s rohy klece.
                const Position spot = standableNextTo(
                    state, oppCarrierPtr->position, mySide, p.position,
                    /*cornersOnly=*/false);
                // ⛔ Kdyz je jejich nosic uplne obklopeny, znackovat uz neni kam
                //   -- a je to dobra zprava, ne chyba. Nabidku vynechame.
                if (spot.x < 0) return;
                target = spot;
                markerPlaced = true;
            }
            // Strategy 3: Endzone guard — prevent one-turn TD
            else if (oppScoringThreatCount > 0 && endzoneGuardCount < 2) {
                int guardX = myEndzone + forwardDx(mySide) * 4;
                int guardY = (endzoneGuardCount == 0) ? 5 : 9;
                repBranch = 11;
                target = {static_cast<int8_t>(std::clamp(guardX, 1, 24)),
                          static_cast<int8_t>(guardY)};
                endzoneGuardCount++;
            }
            // Strategy 4: Defensive screen — evenly spread between ball and endzone
            else {
                int screenX = (oppBallPos.x + myEndzone) / 2;
                static const int screenYs[] = {3, 5, 7, 9, 11};
                int screenY = screenYs[screenSlot % 5];
                screenSlot++;
                repBranch = 12;
                target = {static_cast<int8_t>(std::clamp(screenX, 1, 24)),
                          static_cast<int8_t>(screenY)};
            }
            // P248: lovec v obraně číhá co nejblíž nosiči za hradbou (revanš ≤ mez), ne v pevné roli.
            if (extraFeatureOn(kP248HunterGuard) && oppCarrierPtr != nullptr && carrierHunter(p)) {
                const Position lurk = hunterLurkSquare(state, p, *oppCarrierPtr, target);
                if (lurk != target) { ++g_p248[2]; target = lurk; }
            }
            // P245: zástěna a hlídka zóny zavazí nosiči (viz obstructSquare).
            if (extraFeatureOn(kP245Obstruct) && oppCarrierPtr != nullptr && (repBranch == 11 || repBranch == 12) &&
                oppCarrierPtr->state == PlayerState::STANDING) {
                target = obstructSquare(state, p, *oppCarrierPtr, target);
            }
            } // end !usedIntercept
            } // end !usedCageTag
        } else {
            // Move forward toward center
            int dx = forwardDx(mySide);
            repBranch = 13;
            target = {static_cast<int8_t>(p.position.x + dx * 3),
                      static_cast<int8_t>(7)}; // center Y
        }

        // ⭐ P211e (uživatel 15.10.2026: „1 i 2 oprav — pro všechny hráče“). Obranné cíle s pevnou
        //   souřadnicí (průsek 8, bezpečnost 9, hlídka zóny 11, zástěna 12) nehlídaly, jestli pole
        //   neleží v cizí tacklezoně: 135 přesunů došlo na cíl, který sám stál v kontaktu
        //   (evidence/p211e_20261015). Cíl se posune na nejbližší pole mimo kontakt; značení nosiče (10)
        //   a roh jeho klece (7) míří do kontaktu záměrně a zůstávají.
        if (onDefense && (repBranch == 8 || repBranch == 9 || repBranch == 11 || repBranch == 12) &&
            countTacklezones(state, target, mySide) > 0) {
            target = nearestSquareOutOfContact(state, target, p);
            if (target.x < 0) return;   // kolem cíle samý kontakt ⇒ nabídku vynecháme
        }

        // ⭐⭐ W-CIL MERIDLO (02.09.): u KAZDEHO vydaneho cile zaznamenej, ktera
        //   vetev ho vydala a v jakem stavu to pole je. Bez toho by se opravovalo
        //   poslepu -- nektere vetve mirí na obsazene pole ZAMERNE (`carrier->position`
        //   = „jdi k nemu"), u jinych je to vada.
        //   ⛔ Nezavisle na logovani i na jakemkoli rameni (princip T5.34).
        if (repBranch >= 0 && repBranch < BB_REP_BRANCHES) {
            // W-DOSAH: dosahne na ten cil vubec v TOMHLE kole, a do konce pule?
            if (target != p.position) {
                const int need = p.position.distanceTo(target);
                const int budget = p.movementRemaining;
                const int gfi = p.rooted ? 0 : maxGfiSquares(p);
                if (need > budget) {
                    ++g_repFar[repBranch];
                    g_repMissSum[repBranch] += (need - budget);
                    if (need > budget + gfi) ++g_repFarG[repBranch];
                    // Rozpocet do konce pule: tohle kolo zbytek pohybu + GFI,
                    // kazde dalsi kolo plne MA + GFI znovu.
                    const long lifetime = (long)budget + gfi
                        + (long)turnsLeft * ((long)p.stats.movement + gfi);
                    if ((long)need > lifetime) {
                        ++g_repNever[repBranch];
                        // ⭐⭐⭐ 04.09.: INVARIANT, ne jen mereni (uzivatel 02.09.:
                        //   „2 nesmi existovat"). Cil nedosazitelny ani do konce
                        //   pule se NESMI nabidnout -- vydat ho by hrace stalo
                        //   cely jeho pohyb a skoncil by na pojistce proti smycce.
                        //   ⛔ NEORIZAT podle movementRemaining samotneho -- to by
                        //   zabilo kazdy vicekolovy plan (uzivatel predem
                        //   varoval, spec zadani_20260903.md); orizava se jen
                        //   tenhle strukturalni pripad, kdy nepomuze ani zbytek
                        //   pule. Vetve 5, 7, 8 (a po 02.09. i 6) tohle nikdy
                        //   nepotkaly, protoze cil pocitaji OD HRACE -- tenhle
                        //   blok je predloha pro zbyvajici pevne souradnice.
                        ++g_repBlocked[repBranch];
                        return;  // nabidka se NEVYDA
                    }
                }
            }
            ++g_repTot[repBranch];
            if (target == p.position) {
                ++g_repSelf[repBranch];
            } else {
                const Player* occ = state.getPlayerAtPosition(target);
                if (occ) {
                    if (occ->teamSide == mySide) ++g_repOwn[repBranch];
                    else                          ++g_repOpp[repBranch];
                } else if (countTacklezones(state, target, mySide) > 0) {
                    // `mySide` = kolik SOUPEROVYCH zon na pole dosahuje.
                    // ⛔ Do 02.09. tu bylo `opponent(mySide)`, tedy NASE zony:
                    //   sloupec „volne v TZ" meril neco jineho, nez tvrdil.
                    ++g_repTz[repBranch];
                }
            }
        }
        // ⭐ P242a (uživatel 3.11.2026 „a ano“): cíl, na kterém stojí SPOLUHRÁČ, je zastaralý (partie 2:
        //   pole (18,7) obsadil hráč 17, který šel dřív) — na obsazené pole dojít nejde a hráč by jen
        //   promrhal aktivaci. Nenabízí se; hledání vybere jinou akci. Cíl na SOUPEŘOVĚ poli zůstává
        //   („jdi k němu“ — chůze dojde vedle, P242 část 1).
        if (extraFeatureOn(kP242OwnOccupied) && target != p.position) {
            const Player* occ = state.getPlayerAtPosition(target);
            if (occ && occ->teamSide == mySide) return;
        }
        out.push_back({MacroType::REPOSITION, p.id, -1, target});
    });
}

// ⭐ P165 / P154 (uživatel 08.10.2026: „nosič nesmí dělat nebezpečné věci — blokovat, faulovat, …“).
//   Makra BLOCK a FOUL, která by zahrál hráč držící míč, se nenabízejí vůbec: při ráně může
//   padnout on (míč je venku a je to turnover), při faulu hrozí vyloučení. Blitz nosiče hlídá
//   výběr blitzujícího (expandBlitz); skórující BLITZ_AND_SCORE zůstává — je to cesta k TD.
//   Jedno místo, kudy prochází celá nabídka (hledání, řadič klece i záchrana K6).
static bool repositionCanStart(const GameState& state, const Macro& macro);
static bool pickupCanStart(const GameState& state, const Macro& macro);
static bool scoreCanStart(const GameState& state, const Macro& macro);
static bool advanceCanStart(const GameState& state, const Macro& macro);

static void offerBeforeFeasibility(const GameState& state, std::vector<Macro>& out,
                                   bool dauntlessInOffer) {
    buildMacroOffer(state, out, dauntlessInOffer);
    // ⭐ P162 (uživatel 07.10.2026: „faulovat se smí až na konci tahu — je obecné pravidlo, které
    //   můžeš přidat hned“). Vyloučení za faul je turnover; dokud má hrát ještě někdo jiný,
    //   faul se nenabízí. Změřeno 07.10. (80 útočných poločasů TV1500): 47 ze 169 turnoverů
    //   trpaslíků bylo vyloučení za faul (28 %), u elfů 22 ze 177. Faul bez jména hráče
    //   (vybírá ho až provedení) se nabízí, až když zbývá jediná aktivace.
    if (g_foulOnlyLast && state.phase == GamePhase::PLAY) {
        out.erase(std::remove_if(out.begin(), out.end(), [&](const Macro& m) {
                      if (m.type != MacroType::FOUL) return false;
                      return m.playerId > 0
                                 ? activationsStillAvailable(state, state.activeTeam, m.playerId) > 0
                                 : activationsStillAvailable(state, state.activeTeam) > 1;
                  }),
                  out.end());
    }
    if (!state.ball.isHeld || state.ball.carrierId <= 0) return;
    const int carrierId = state.ball.carrierId;
    if (state.getPlayer(carrierId).teamSide != state.activeTeam) return;
    out.erase(std::remove_if(out.begin(), out.end(), [&](const Macro& m) {
                  return (m.type == MacroType::BLOCK || m.type == MacroType::FOUL) && m.playerId == carrierId;
              }),
              out.end());
}

// ⭐ P196 (15.10.2026): NABÍDKA = JEN PROVEDITELNÉ. Makro, jehož rozbalení nedá ani jednu akci,
//   hledání ocení, jako by se stalo; když na něj padne volba, tah skončí („no_actions“, 7,6 % tahů,
//   evidence/p196_20261015). BLITZ se ptá téhož výběru blitzujícího (pickBlitzer), REPOSITION, PICKUP,
//   SCORE a ADVANCE téže chůze (nextWalkStep) k témuž cíli, kam pak rozbalení jde; BLOCK `mayBlockNow`
//   (rules_engine.h).
//   Test MacroActions.EveryOfferedMacroExpandsToAnAction.
void getAvailableMacros(const GameState& state, std::vector<Macro>& out,
                        bool dauntlessInOffer) {
    offerBeforeFeasibility(state, out, dauntlessInOffer);
    // BLITZ hlídá už generátor (bere první proveditelný cíl v pořadí, ne první vůbec).
    // PASS_SCORE začíná primitivní přihrávkou nosiče na příjemce (expandPassScore) — bez ní nic.
    std::vector<Action> actions;
    bool haveActions = false;
    auto hasPrimitive = [&](ActionType t, int playerId, int targetId) {
        if (!haveActions) { getAvailableActions(state, actions); haveActions = true; }
        for (const Action& a : actions)
            if (a.type == t && a.playerId == playerId && a.targetId == targetId) return true;
        return false;
    };
    out.erase(std::remove_if(out.begin(), out.end(), [&](const Macro& m) {
                  if (m.type == MacroType::PASS_SCORE) return !hasPrimitive(ActionType::PASS, m.playerId, m.targetId);
                  if (m.type == MacroType::SCORE) return !scoreCanStart(state, m);
                  if (m.type == MacroType::ADVANCE) return !advanceCanStart(state, m);
                  if (m.type == MacroType::REPOSITION) return !repositionCanStart(state, m);
                  if (m.type == MacroType::PICKUP) return !pickupCanStart(state, m);
                  return false;
              }),
              out.end());
    // P156 (15.10.2026): k přesunu hráče s Wild Animal i varianta s ohlášeným blitzem (2+ místo 4+,
    // stojí týmový blitz) — kterou zahrát, rozhodne hledání. Jen kde rozbalení ohlášení provede: táž
    // primitivní nabídka (BLITZ bez cíle, rules_engine.cpp).
    const size_t n = out.size();
    for (size_t i = 0; i < n; ++i) {
        const Macro& m = out[i];
        if (m.type != MacroType::REPOSITION || m.declareBlitz) continue;
        if (!state.getPlayer(m.playerId).hasSkill(SkillName::WildAnimal)) continue;
        if (!hasPrimitive(ActionType::BLITZ, m.playerId, -1)) continue;
        Macro v = m;
        v.declareBlitz = true;
        out.push_back(v);
    }
}

// --- Macro Expansion ---

// P157d (25.11.) — MĚŘIDLO: úhyb na 4+ a horší ve SKUTEČNĚ hraném tahu podle makra, které ho udělalo. Řádek =
// MacroType, sloupec [0] strop platil, [1] výjimka poslední aktivace, [2] výjimka „jde o míč“ v 8. tahu.
// Typ nastavuje macro_mcts.cpp při výběru makra pro skutečný tah; počítá game_simulator.cpp u akce, kterou hra opravdu
// provede (ne simulace hledání). Blitz se tu neobjeví (celou cestu jde action_resolver v jedné akci). ⚠️ Typ makra se
// nenuluje: platí pro hru macro_mcts × macro_mcts; s jinou politikou soupeře by jeho tahy nesly poslední typ.
thread_local int g_realMacroType = -1;
// Řádek: tah, hráč, z x,y, na x,y, cíl hodu, MacroType, druh (jako sloupec čítače).
thread_local std::vector<std::array<int, 9>> g_dodge4RealLog;
thread_local long g_dodge4Real[static_cast<int>(MacroType::MACRO_COUNT)][3] = {};
void setRealExpansionMacro(int type) { g_realMacroType = type; }
void takeDodge4Real(long* out) {
    for (int t = 0; t < static_cast<int>(MacroType::MACRO_COUNT); ++t)
        for (int k = 0; k < 3; ++k) { out[t * 3 + k] = g_dodge4Real[t][k]; g_dodge4Real[t][k] = 0; }
}
void noteRealDodge4(const GameState& state, const Action& action) {
    if (g_realMacroType < 0 || action.type != ActionType::MOVE || action.playerId <= 0) return;
    const Player& p = state.getPlayer(action.playerId);
    if (!p.isOnPitch() || action.target == p.position ||
        countTacklezones(state, p.position, p.teamSide) == 0) return;
    const int tgt = calculateDodgeTarget(state, p, action.target, p.position);
    if (tgt < kDodgeCapTarget) return;
    const int k = dodgeCapFor(state, p, false) == 0 ? 1 : (dodgeCapFor(state, p, true) == 0 ? 2 : 0);
    ++g_dodge4Real[g_realMacroType][k];
    g_dodge4RealLog.push_back({state.getTeamState(p.teamSide).turnNumber, p.id, p.position.x, p.position.y,
                               action.target.x, action.target.y, tgt, g_realMacroType, k});
}
void takeDodge4RealLog(std::vector<std::array<int, 9>>& out) { out.swap(g_dodge4RealLog); g_dodge4RealLog.clear(); }

// Execute a single action, add to result, return true if turnover
static bool executeAndRecord(GameState& state, const Action& action,
                             DiceRollerBase& dice, MacroExpansionResult& result) {
    result.actions.push_back(action);
    const bool wasHungry = action.playerId > 0 && state.getPlayer(action.playerId).bloodlustHungry;
    ActionResult ar = executeAction(state, action, dice, nullptr);
    if (ar.turnover) {
        result.turnover = true;
        return true;
    }
    // P71: upir prave vyhladovel a Thralla vedle nema -- makro konci, aby
    // dalsi rozhodnuti (jedina nabidka: k Thrallovi) prislo driv, nez dojde jinam.
    if (action.playerId > 0 && !wasHungry) {
        const Player& v = state.getPlayer(action.playerId);
        if (v.bloodlustHungry && v.isOnPitch() && adjacentThrall(state, v) < 0) return true;
    }
    return false;
}

// Find and execute MOVE actions for playerId toward target, up to maxSteps.
// Uses state-aware scoring to avoid enemy tackle zones (prefers safe routes).
// ⭐ MERIDLO MAKROVE CHUZE (01.09.2026, uzivatel: "zkontroluj poradne vsechno
//   okolo pohybu"). `movePlayerToward` ma ctyri mista, kde se VZDA, a kazde
//   znamena neco jineho:
//     NENASEL  findMoveToward nevratil krok (obsazeno / mimo rozpocet)
//     OBCHAZKA cesta by se vzdalila o vic nez JEDNO pole => makro SELZE CELE.
//              ⛔ Podezrele: screen nebo klec vynuti dvoupolovou obchazku
//                 a hrac se nehne vubec. Merime nez opravujeme.
//     SMYCKA   krok zpet na predchozi pole bez priblizeni
//     STOJI    akce vratila ok(), ale hrac se nepohnul (Tentacles)
//     LIMIT    dosel maxSteps
thread_local long g_mwNoStep = 0, g_mwDetour = 0, g_mwLoop = 0,
                  g_mwStuck = 0, g_mwLimit = 0;
// ⛔ 02.09.: `smycka 158 170` NEMA JMENOVATEL. Pocet vzdani sam o sobe nerika
//   nic, dokud nevim, kolik chuzi naopak DOJDE -- tataz vada jako u turnoveru
//   z lehu, kde chybela reference ze stoje.
//   K tomu PROFIL situace, kdy se smycka spusti: kolik kroku uz hrac udelal
//   (0 = nerozesel se vubec, 3+ = opravdu oscilace po pokroku) a jak daleko
//   od cile stal. ⭐ ZADNA HYPOTEZA PREDEM -- 01.09. jich pet selhalo.
thread_local long g_mwArrived = 0;
thread_local long g_mwLoopSteps = 0, g_mwLoopStep0 = 0, g_mwLoopDist = 0;

// ⭐ ZACHYCENI SITUACE, NE JEN POCTU (02.09.2026, uzivatel: „mas k te smycce
//   i priklad ze hry?"). Citac rekne KOLIK, ne CO -- a nad cislem se neda
//   diskutovat. Dumpuje se prvnich N pripadu: pozice vsech hracu, cil chuze,
//   kolik kroku uz hrac udelal. Vic nez N se zahazuje, aby z toho nebyly
//   gigabajty (v rolloutech se chuze vola miliony krat).
// ⚠️ Zapina se promennou prostredi BB_WALKLOOP_DUMP=<soubor>, takze v beznem
//   behu i v NOCI je to UPLNE VYPNUTE a nic to nestoji.
thread_local int  g_wlDumpLeft = -1;      // -1 = jeste nezjisteno
thread_local FILE* g_wlDumpFile = nullptr;

static void dumpWalkLoop(const GameState& st, const Player& p,
                         Position target, int step, int dist) {
    if (g_wlDumpLeft < 0) {
        const char* path = getenv("BB_WALKLOOP_DUMP");
        if (!path) { g_wlDumpLeft = 0; return; }
        g_wlDumpFile = fopen(path, "a");
        g_wlDumpLeft = g_wlDumpFile ? 300 : 0;
    }
    if (g_wlDumpLeft <= 0 || !g_wlDumpFile) return;
    --g_wlDumpLeft;
    fprintf(g_wlDumpFile, "{\"mover\":%d,\"side\":%d,\"from\":[%d,%d],"
            "\"target\":[%d,%d],\"step\":%d,\"dist\":%d,\"mv\":%d,"
            "\"ball\":[%d,%d],\"held\":%s,\"players\":[",
            p.id, p.teamSide == TeamSide::HOME ? 0 : 1,
            p.position.x, p.position.y, target.x, target.y, step, dist,
            static_cast<int>(p.movementRemaining),
            st.ball.position.x, st.ball.position.y,
            st.ball.isHeld ? "true" : "false");
    bool first = true;
    for (const Player& q : st.players) {
        if (!q.isOnPitch()) continue;
        fprintf(g_wlDumpFile, "%s{\"id\":%d,\"s\":%d,\"x\":%d,\"y\":%d,\"st\":%d}",
                first ? "" : ",", q.id, q.teamSide == TeamSide::HOME ? 0 : 1,
                q.position.x, q.position.y, static_cast<int>(q.state));
        first = false;
    }
    fprintf(g_wlDumpFile, "]}\n");
    fflush(g_wlDumpFile);
}
void takeMoveWalkBailout(long* out5) {
    out5[0]=g_mwNoStep; out5[1]=g_mwDetour; out5[2]=g_mwLoop;
    out5[3]=g_mwStuck;  out5[4]=g_mwLimit;
    g_mwNoStep=g_mwDetour=g_mwLoop=g_mwStuck=g_mwLimit=0;
}
// ⭐⭐ W-CIL (02.09.): rozpad vydanych REPOSITION cilu PO VETVICH.
//   Proc po vetvich: nekterym vetvim je obsazenost CILE vlastni -- `target =
//   carrier->position` znamena „jdi k nosici", ne „postav se na nej". Souhrnne
//   cislo „X %% cilu je obsazenych" by tedy michalo VADU s ZAMEREM.
//   ⛔ Meri se v okamziku VYDANI nabidky, ne pri chuzi: az chuze dojde, muze
//     tam uz stat nekdo jiny, a to je jina otazka (viz walkloop_finding).
long takeBlitzAndScoreOffersInSearch() { long v=g_basOfferSearch; g_basOfferSearch=0; return v; }

void takeMoveWalkLimitDist(long* out5) {
    for (int q = 0; q < 5; ++q) { out5[q] = g_mwLimitDist[q]; g_mwLimitDist[q] = 0; }
}

void takeRepositionBlocked(long* outN) {
    for (int b = 0; b < BB_REP_BRANCHES; ++b) {
        outN[b] = g_repBlocked[b];
        g_repBlocked[b] = 0;
    }
}

void takeRepositionTargets(long* out8xN) {
    for (int b = 0; b < BB_REP_BRANCHES; ++b) {
        out8xN[b*8+0]=g_repTot[b];  out8xN[b*8+1]=g_repOwn[b];
        out8xN[b*8+2]=g_repOpp[b];  out8xN[b*8+3]=g_repTz[b];
        out8xN[b*8+4]=g_repSelf[b];
        out8xN[b*8+5]=g_repFar[b];  out8xN[b*8+6]=g_repFarG[b];
        out8xN[b*8+7]=g_repNever[b];
        g_repTot[b]=g_repOwn[b]=g_repOpp[b]=g_repTz[b]=g_repSelf[b]=0;
        g_repFar[b]=g_repFarG[b]=g_repMissSum[b]=g_repNever[b]=0;
    }
}

void takeMoveWalkProfile(long* out4) {
    out4[0]=g_mwArrived; out4[1]=g_mwLoopSteps;
    out4[2]=g_mwLoopStep0; out4[3]=g_mwLoopDist;
    g_mwArrived=g_mwLoopSteps=g_mwLoopStep0=g_mwLoopDist=0;
}

// P149: krok, který by znamenal úhyb na `dodgeCap`+ a horší, se neudělá. Brána je pole, které se
// OPOUŠTÍ (jako v move_handler a pathFailProb).
static bool walkStepHitsDodgeCap(const GameState& state, const Player& p, Position dest, int dodgeCap) {
    return dodgeCap > 0 && dest != p.position && countTacklezones(state, p.position, p.teamSide) > 0 &&
           calculateDodgeTarget(state, p, dest, p.position) >= dodgeCap;
}

// Jeden krok makrové chůze (bez LEAP ramene), bez kostek: co by chůze teď udělala.
// P196 (15.10.2026): JEDINÉ místo pro chůzi (`movePlayerToward`) i pro nabídku (`walkCanStart`) —
// nabídka dávala REPOSITION / PICKUP, jejichž první krok chůze odmítla (strop úhybu P149, žádná
// cesta, cíl = vlastní pole stojícího), a rozbalení vrátilo prázdný plán. `count` = tikat čítače chůze
// (jen skutečná chůze, ne dotaz nabídky).
enum class WalkStep { ARRIVED, STEP, STOP };

// ⭐ P220 (uživatel 20.10.2026: „bez plánu asistence pro blitz [agilní] nemají [docházet k soupeři a označit ho]
//   vůbec“; markování nosiče v obraně smí; platí pro všechny agilní). Diagnostika (evidence/p220_20261020):
//   „jen došel do kontaktu“ elfové 48 na 100 tahů, skaveni 23. Agilní = AG4+, nebo AG3 s Dodge.
//   Smí skončit přesun v zóně soupeře na `sq` jen jako (a) marker jejich nosiče, nebo (b) asistence bloku, který
//   v tomto tahu ještě může přijít: u soupeře X na sousedním poli stojí spoluhráč, který ještě nehrál, nebo
//   na X dosáhne blitzem (pohyb + GFI), dokud je blitz volný. Asistence podle pravidel ř. 1662–1668: asistent
//   nesmí být v zóně jiného soupeře než X (Guard smí). (c) vlastní blok/blitz chůzí neprochází.
//   Čte se jen stav, neplánuje se: „blok může přijít“, ne „blok přijde“.
static bool p220MustAvoidContact(const GameState& state, const Player& p, Position sq) {
    if (!extraFeatureOn(kP220AgileNoContact)) return false;
    if (!isAgilePlayer(p)) return false;
    const TeamSide me = p.teamSide;
    if (state.ball.isHeld && state.ball.carrierId > 0) {   // (a)
        const Player& c = state.getPlayer(state.ball.carrierId);
        if (c.teamSide != me && c.isOnPitch() && c.position.distanceTo(sq) == 1) return false;
    }
    const bool blitzFree = !state.getTeamState(me).blitzUsedThisTurn;
    for (const Position& a : sq.getAdjacent()) {             // (b)
        const Player* x = a.isOnPitch() ? state.getPlayerAtPosition(a) : nullptr;
        if (!x || x->teamSide == me || x->state != PlayerState::STANDING || x->lostTacklezones) continue;
        if (!p.hasSkill(SkillName::Guard) && countTacklezones(state, sq, me, x->id) > 0) continue;
        bool blockable = false;
        state.forEachOnPitch(me, [&](const Player& m) {
            if (blockable || m.id == p.id || !isFreeToAct(m) || m.state != PlayerState::STANDING) return;
            const int d = m.position.distanceTo(x->position);
            // Blitz: d − 1 kroků na pole vedle X a blok sám „costs one square of movement“ (ř. 549-550) ⇒ d.
            blockable = d == 1 || (blitzFree && d <= m.movementRemaining + maxGfiSquares(m));
        });
        if (blockable) return false;
    }
    return true;
}
// Kontakt se soupeřem při přesunu. `Free` = bez omezení. `EnRoute` = P211e (níž). `EnRouteAgileEnd` = navíc
// P220: agilní hráč přesun nekončí v kontaktu. KAŽDÝ přesun z řadiče / plánovače klece (`cageManaged`: rohy,
// nosič, markeři hrozeb P179, zaostalci, pomocníci — one_cage.cpp, cage_advance.cpp) má jen `EnRoute`:
// o poli rozhoduje plánovač, ne chůze — jinak by chůze přesun zastavila, rozbalení vrátilo prázdno
// a `abandonTurn` zahodil celý plán klece (review P220 23.10., MEDIUM).
enum class Contact { Free, EnRoute, EnRouteAgileEnd };

// P211e (uživatel 15.10.2026: „1 i 2 oprav — pro všechny hráče“): `Contact::EnRoute` = krok do cizí
// tacklezony jen na samotný cíl. Změřeno (evidence/p211e_20261015): 112 přesunů ke vzdálenému nosiči
// soupeře uvízlo cestou v kontaktu s jiným soupeřem — hráč tah odehrál a stál u něj na ránu.
static WalkStep nextWalkStep(const GameState& state, const Player& p, Position target, int budget,
                             Position avoid, int dodgeCap, Action& out, bool count,
                             Contact contact = Contact::Free) {
    if (!p.isOnPitch() || p.lostTacklezones) return WalkStep::STOP;
    // A PRONE player standing on the target square has NOT arrived -- he
    // still has to get up. Before 2026-08-21 this returned "arrived", so a
    // REPOSITION onto one's own square was a silent no-op and the macro
    // layer had no way to stand anybody up at all.
    if (p.position == target && p.state != PlayerState::PRONE) {
        if (count) ++g_mwArrived;
        return WalkStep::ARRIVED;
    }
    if (target == p.position) {
        // Vstavani NA MISTE (PRONE, viz vyse): neni kam jit, jen se postavit. `nextStepToward`
        // cestu nehleda (uz na cili), takze se MOVE na vlastni pole sestavi rovnou -- presne akce,
        // kterou by z `getAvailableActions` vybral i puvodni hladovy vyber (vzdalenost 0 vyhrava).
        if (budget <= 0) return WalkStep::STOP;
        out = Action{ActionType::MOVE, p.id, -1, target};
    } else {
        Position next;
        // P157a/b (uživatel 25.11.: „1 ano, 2 ano“): strop jako zakázaná hrana; chůze, která k cíli nedojde, míří
        //   na nejbližší pole MIMO zóny soupeře (volná chůze by jinak v zóně skončila označená; přesun s P211e
        //   by zastavil dřív, než musí). Přesuny klece (`Contact::EnRoute`, pole volí plánovač) beze změny.
        if (!nextStepToward(state, p, target, budget, avoid, next, dodgeCap,
                            /*endOutsideZones=*/dodgeCap > 0 && contact != Contact::EnRoute)) {
            if (count) ++g_mwNoStep;
            return WalkStep::STOP;
        }
        out = Action{ActionType::MOVE, p.id, -1, next};
    }
    if (walkStepHitsDodgeCap(state, p, out.target, dodgeCap)) {
        if (count) ++g_dodgeCapStops[0];
        return WalkStep::STOP;
    }
    if (contact != Contact::Free && out.target != target && countTacklezones(state, out.target, p.teamSide) > 0)
        return WalkStep::STOP;   // P211e: zůstat na posledním volném poli
    // P220: agilní přesun nekončí v kontaktu — zůstane na posledním volném poli (vstání na místě se nepočítá)
    if (contact == Contact::EnRouteAgileEnd && out.target == target && target != p.position &&
        countTacklezones(state, target, p.teamSide) > 0 && p220MustAvoidContact(state, p, target)) {
        if (count) ++g_p220Stops;
        return WalkStep::STOP;
    }
    return WalkStep::STEP;
}

// Udělá chůze aspoň jeden krok? (dotaz nabídky; LEAP rameno = nevíme, nabídka zůstává)
static bool walkCanStart(const GameState& state, const Player& p, Position target, int maxSteps,
                         Position avoid, int dodgeCap, Contact contact = Contact::Free) {
    if (leapWalkArm(p.teamSide)) return true;
    // Rozbalení napřed vrátí zóny hráči, kterému chybí z minula (greedyExpandMacro, P79/P93) —
    // dotaz musí počítat s týmž hráčem.
    Player mover = p;
    mover.regainTacklezonesAtActionStart();
    Action ignored;
    return nextWalkStep(state, mover, target, maxSteps, avoid, dodgeCap, ignored, /*count=*/false,
                        contact) == WalkStep::STEP;
}

// Má rozbalení ADVANCE aspoň 2 úhyby (táž chůze nextWalkStep k témuž cíli jako movePlayerToward v expandAdvance), když
// všechny hody projdou? Úhyb = krok z pole v zóně soupeře. Pohyb, hasMoved a Break Tackle se spotřebují jako
// v move_handler.cpp (replayBlitzApproach v pathfinder.cpp) — cesta se po každém kroku hledá znovu s tím, co zbývá
// (review N23: bez toho brala GFI zdarma). LEAP rameno chodí jinudy ⇒ false (jako walkCanStart).
static bool advanceHasTwoDodges(const GameState& state, const Player& carrier) {
    const AdvanceTargetPlan plan = computeAdvanceTarget(state, carrier);
    if (plan.steps <= 0 || leapWalkArm(carrier.teamSide)) return false;
    GameState s = state.clone();
    Player& mover = s.getPlayer(carrier.id);
    mover.regainTacklezonesAtActionStart();
    int dodges = 0;
    for (int left = plan.steps + 2; left > 0 && dodges < 2; --left) {
        Action a;
        if (nextWalkStep(s, mover, plan.target, left, Position{-1, -1}, 0, a, /*count=*/false) != WalkStep::STEP) break;
        if (a.target == mover.position) break;   // vstání na místě
        if (countTacklezones(s, mover.position, mover.teamSide) > 0) {
            ++dodges;
            spendBreakTackleOnDodge(mover);
        }
        mover.position = a.target;
        mover.hasMoved = true;
        --mover.movementRemaining;
    }
    return dodges >= 2;
}

// ⭐ N23 (uživatel 1.12.2026: „1 ano“ k „hledání nesmí vést nosiče přes 2 a víc úhybů, dokud jde rána na toho, kdo ho
//   drží v zóně“; doktrína „napřed dořešit potíže a pak posunout nosiče“). ab14 g0009 p2 k6 a g0000 p1 k7: nosič ve
//   2–3 zónách šel ADVANCE přes dva úhyby, druhý padl ⇒ turnover, míč ztracen, i když rána na markujícího šla.
//   Volá se na kořeni hledání nad tím, co kořen smí hrát (po vetu řadiče klece — zakázaná rána se tak nepočítá;
//   review N23). Napřed levné podmínky, chůze nakonec. Platí i v posledním tahu poločasu: ADVANCE do zóny nedojde
//   (nabízí se jen mimo dosah TD), dva úhyby tam nic nekoupí (uživatelovo „8. kolo“ se týkalo předávky na TD).
//   Jen ADVANCE — SCORE (TD v tomto tahu) a ústup nosiče po vlastním blitzu (REPOSITION) N23 nemění.
bool n23DropsCarrierAdvance(const GameState& state, const std::vector<Macro>& playable) {
    if (!extraFeatureOn(kN23HitBeforeDodges) || !state.ball.isHeld || state.ball.carrierId <= 0) return false;
    const Player& c = state.getPlayer(state.ball.carrierId);
    if (c.teamSide != state.activeTeam || !c.isOnPitch()) return false;
    const bool advance = std::any_of(playable.begin(), playable.end(), [&](const Macro& m) {
        return m.type == MacroType::ADVANCE && m.playerId == c.id;
    });
    if (!advance || countTacklezones(state, c.position, c.teamSide) == 0) return false;
    const bool hitOnMarker = std::any_of(playable.begin(), playable.end(), [&](const Macro& m) {
        if ((m.type != MacroType::BLOCK && m.type != MacroType::BLITZ) || m.targetId <= 0) return false;
        const Player& t = state.getPlayer(m.targetId);
        return t.teamSide != c.teamSide && t.isOnPitch() && t.state == PlayerState::STANDING && !t.lostTacklezones &&
               t.position.distanceTo(c.position) == 1;
    });
    return hitOnMarker && advanceHasTwoDodges(state, c);
}

static bool movePlayerToward(GameState& state, int playerId, Position target,
                              DiceRollerBase& dice, MacroExpansionResult& result,
                              int maxSteps = 12, Position avoid = {-1, -1},
                              int dodgeCap = 0, Contact contact = Contact::Free) {
    Position lastPos{-1, -1};  // Detect loops -- jen LEAP vetev nize, BFS nebloudi z konstrukce
    for (int step = 0; step < maxSteps; ++step) {
        const Player& p = state.getPlayer(playerId);

        // ⭐⭐⭐ 09.09.2026 (W-GFI nalez): BFS (`nextStepToward`, M14b
        //   zobecnene pro obecny pohyb) MISTO hladoveho findMoveToward/
        //   scoreMoveAction -- ten se muze zaseknout/bloudit/vzdat, i kdyz
        //   cesta existuje (presne ctyri vzdani nize -- NENASEL/OBCHAZKA/
        //   SMYCKA/LIMIT jsou vsechny artefakty jednokrokoveho vyberu bez
        //   pameti cesty). W-GFI sonda 09.09. to potvrdila: z GFI povoleneho
        //   pohybu doslo na cil jen 22 %, 63 % skoncilo bloudenim (ne
        //   turnoverem) -- presne tahle trida vady.
        //   LEAP (`leapWalkArm`, default OFF v produkci, parkovano na
        //   uzivatelovo rozhodnuti od 27.08.) zustava na stare ceste -- BFS
        //   neumi skakat pres tela a prepisovat mereni parkovaneho ramene by
        //   bylo predcasne.
        Action bestMove;
        if (!leapWalkArm(p.teamSide)) {
            const WalkStep w = nextWalkStep(state, p, target, maxSteps - step, avoid, dodgeCap, bestMove, true,
                                            contact);
            if (w == WalkStep::ARRIVED) return true;
            if (w == WalkStep::STOP) return false;
        } else {
            if (!p.isOnPitch() || p.lostTacklezones) return false;
            if (p.position == target && p.state != PlayerState::PRONE) { ++g_mwArrived; return true; }
            std::vector<Action> actions;
            getAvailableActions(state, actions);
            if (!findMoveToward(actions, playerId, target, bestMove, &state, avoid)) { ++g_mwNoStep; return false; }

            // Allow sideways moves to dodge around opponents, but don't go too far
            int currentDist = p.position.distanceTo(target);
            int moveDist = bestMove.target.distanceTo(target);
            if (moveDist > currentDist + 1) { ++g_mwDetour; return false; } // max 1 square detour
            if (moveDist >= currentDist && bestMove.target == lastPos) {
                ++g_mwLoop;
                g_mwLoopSteps += step;          // kolik kroku uz hrac udelal
                if (step == 0) ++g_mwLoopStep0; // vubec se nerozesel
                g_mwLoopDist += currentDist;    // jak daleko od cile stal
                dumpWalkLoop(state, p, target, step, currentDist);
                return false;
            } // loop

            lastPos = p.position;
            if (walkStepHitsDodgeCap(state, p, bestMove.target, dodgeCap)) { ++g_dodgeCapStops[0]; return false; }
        }

        Position before = p.position;
        // ⚠️ `p` je REFERENCE -- po akci uz ukazuje na NOVY stav. Stav pred
        //   akci se proto musi zkopirovat, jinak je porovnani nize no-op.
        const PlayerState beforeState = p.state;
        if (executeAndRecord(state, bestMove, dice, result)) return false;

        // ⛔ GUARD "USPECH BEZ POHYBU" (26.08.2026, treti misto Leapu).
        // resolveLeap pri chyceni Tentacles vraci ok() a hrac se NEPOHNE
        // (move_handler.cpp; l. 8586-8587 jmenuje leap vyslovne). Blitzova
        // smycka tenhle guard ma uz od doby, kdy ji Tentacles potkaly;
        // makrova chuze ho nemela, protoze do ni zadna "ok-ale-stojim" akce
        // dosud nevedla. Pripustenim LEAPu se ta cesta OTEVIRA -- bez guardu
        // by smycka tocila naprazdno az do maxSteps (leapUsedThisTurn sice
        // brani druhemu skoku, ale mrtve iterace zustavaji).
        // ⛔⛔ VSTANI NENI "USPECH BEZ POHYBU" (01.09.2026).
        //   Vstavaci makro je REPOSITION na VLASTNI pole: hrac vstane a pozice
        //   se nezmeni, takze tenhle guard to vyhodnotil jako "nepohnul se"
        //   a vratil SELHANI -- prestoze vstani probehlo. Dalsi iterace by
        //   pritom spravne vratila uspech (`position == target && !PRONE`).
        //   ⇒ Makro vrstva hlasila KAZDE VSTANI jako neuspech.
        //   Vada vznikla 26.08., kdy se guard pridal kvuli Leapu/Tentacles,
        //   a rozbila vstavani, ktere pribylo 21.08. (P45). Po M13 (31.08.)
        //   je vstavani jeste castejsi.
        //   ⚠️ Guard sam je spravny a zustava -- jen se stav PRONE -> STANDING
        //     pocita jako POKROK, protoze jim je.
        if (state.getPlayer(playerId).position == before &&
            state.getPlayer(playerId).state == beforeState) { ++g_mwStuck; return false; }
    }
    ++g_mwLimit;
    {
        const int miss = state.getPlayer(playerId).position.distanceTo(target);
        if (miss <= 0)      ++g_mwLimitDist[4];
        else if (miss == 1) ++g_mwLimitDist[0];
        else if (miss == 2) ++g_mwLimitDist[1];
        else if (miss == 3) ++g_mwLimitDist[2];
        else                ++g_mwLimitDist[3];
    }
    return false;
}

// Kam jde nosič při SCORE: pole koncové zóny s nejméně zónami na přímé cestě (nebo `macro.targetPos`).
// P196 (15.10.2026): jediné místo pro rozbalení i pro nabídku (`scoreCanStart`).
static Position scoreTarget(const GameState& state, const Macro& macro) {
    const Player& carrier = state.getPlayer(macro.playerId);
    int targetX = endzoneX(carrier.teamSide);
    int dx = forwardDx(carrier.teamSide);

    // Evaluate TZ exposure for different Y-target routes, pick safest
    int bestY = carrier.position.y;
    int bestTZ = 999;

    for (int yOff = -2; yOff <= 2; ++yOff) {
        int testY = carrier.position.y + yOff;
        if (testY < 1 || testY > 13) continue; // avoid sidelines

        // Count enemy TZ along approximate path
        int tzSum = 0;
        int cx = carrier.position.x;
        int cy = carrier.position.y;
        // Hard iteration cap as defense-in-depth: cx/cy each converge
        // monotonically toward (targetX, testY) by exactly one square per
        // step, so a legitimate on-pitch carrier never needs more than
        // PITCH_WIDTH + PITCH_HEIGHT steps. Bail rather than spin if that
        // invariant is ever violated again (e.g. by a future bug reintroducing
        // an off-pitch/invalid carrier here).
        constexpr int MAX_TZ_PROBE_STEPS = Position::PITCH_WIDTH + Position::PITCH_HEIGHT;
        int guard = 0;
        while ((cx != targetX || cy != testY) && guard++ < MAX_TZ_PROBE_STEPS) {
            if (cy < testY) cy++;
            else if (cy > testY) cy--;
            if (cx != targetX) cx += dx;
            Position p{static_cast<int8_t>(cx), static_cast<int8_t>(cy)};
            if (p.isOnPitch()) {
                tzSum += countTacklezones(state, p, carrier.teamSide);
            }
        }
        if (tzSum < bestTZ) {
            bestTZ = tzSum;
            bestY = testY;
        }
    }

    Position target{static_cast<int8_t>(targetX), static_cast<int8_t>(bestY)};
    // P178 (review 08.10.2026): řadič klece TD přikazuje podle konkrétního pole zóny (kam nosič
    // dojde bez hodu / s nejlepší šancí) — makro pak musí jít TAM. Vlastní volba výš zná jen
    // řádky ±2 a neptá se, je-li pole volné.
    if (macro.targetPos.isOnPitch() && macro.targetPos.x == targetX) target = macro.targetPos;

    return target;
}

static bool scoreCanStart(const GameState& state, const Macro& macro) {
    const Player& carrier = state.getPlayer(macro.playerId);
    return carrier.isOnPitch() &&
           walkCanStart(state, carrier, scoreTarget(state, macro), 14, Position{-1, -1}, 0);
}

static bool advanceCanStart(const GameState& state, const Macro& macro) {
    const Player& carrier = state.getPlayer(macro.playerId);
    const AdvanceTargetPlan plan = computeAdvanceTarget(state, carrier);   // čistá funkce, bez čítačů
    return plan.steps > 0 && walkCanStart(state, carrier, plan.target, plan.steps + 2, Position{-1, -1}, 0);
}

static MacroExpansionResult expandScore(GameState& state, const Macro& macro,
                                         DiceRollerBase& dice) {
    MacroExpansionResult result;
    const Player& carrier = state.getPlayer(macro.playerId);

    // Guard against a stale SCORE macro replayed against a carrier who is no
    // longer on pitch. replayToNode replays a macro path open-loop (fresh
    // dice each MCTS iteration), so the player cached in macro.playerId can
    // have been KO'd/crowd-surfed off pitch by an earlier macro *in this
    // same replay* even though the macro itself was only ever generated for
    // an on-pitch carrier. Without this check carrier.position is the
    // {-1,-1} off-pitch sentinel, and the TZ-probe walk below assumes
    // position.x is between the carrier and their own endzone -- for an
    // AWAY carrier (dx=-1, targetX=0) starting at x=-1, cx walks away from
    // 0 and only terminates after a signed-integer-overflow wraparound
    // (confirmed via gdb on a live hang: cx observed at 224583956 mid-spin,
    // i.e. ~4 billion iterations in, ~100-200s of wall time and technically
    // undefined behavior). Mirrors the same guard expandBlitzAndScore
    // already has before its own movePlayerToward call (:934).
    if (!carrier.isOnPitch()) return result;

    const Position target = scoreTarget(state, macro);
    movePlayerToward(state, macro.playerId, target, dice, result, 14);
    return result;
}

// Can any standing opponent reach the carrier with a blitz on their next
// activation?
//
// P37 (31.08.2026) -- BB2016 l. 347-350: "Blitz: The player may move a number
// of squares equal to their MA. He may make one block during the move. The
// block ... 'costs' one square of movement." So reaching a carrier at
// chebyshev distance d costs d-1 squares to close plus 1 for the block = d.
// The test was `d <= MA`, which is right for the movement but FORGETS GOING
// FOR IT: l. 8487-8490 grants 2 more squares (3 with Sprint), and l. 8577-8578
// takes them away from a rooted player. A blitz on GFI is a normal blitz.
// ⇒ the reach is `d <= MA + maxGfiSquares(opp)`.
//
// Why it matters where it is read: this decides whether the carrier keeps
// movement in reserve (carrierStallAwareSteps). Understating the opponent's
// reach makes the carrier hold movement back in exactly the turns where the
// blitz is already coming -- the reserve buys nothing and the exposure is paid.
//
// ⚠️ Feature f63 (carrier_blitzable, feature_extractor.cpp:356-362) uses the
// OLD approximation and is deliberately left alone: it is a network input, so
// changing it shifts the input distribution under an already-trained policy.
// The two are no longer the same test -- see ledger row P37.
//
// ⚠️ Prone opponents are still skipped. Per l. 674-676 a prone player MAY
// declare a Blitz Action (standing up costs 3 of his MA), so this understates
// reach for them too -- but our engine cannot play that yet, so counting it
// here would predict a blitz the opponent is unable to make. Belongs to M13.
static bool carrierIsBlitzable(const GameState& state, const Player& carrier) {
    bool blitzable = false;
    state.forEachOnPitch(opponent(carrier.teamSide), [&](const Player& opp) {
        if (blitzable) return;
        if (opp.state != PlayerState::STANDING) return;
        const int reach = static_cast<int>(opp.stats.movement) + maxGfiSquares(opp);
        if (opp.position.distanceTo(carrier.position) <= reach) {
            blitzable = true;
        }
    });
    return blitzable;
}

// Stall-aware step budget for a ball carrier's own movement: advance just
// enough to reach the endzone by the last turn of the half, keeping the rest
// of the carrier's movement in reserve so teammates still have a decision
// window to form a cage around them (unless the half is about to end, in
// which case a full sprint is worth the exposure).
int carrierStallAwareSteps(const GameState& state, const Player& carrier,
                           const TeamState& myTeam) {
    int dist = distToEndzone(carrier.position, carrier.teamSide);
    int turnsRemaining = std::max(1, 9 - myTeam.turnNumber); // turns left including this one

    // Target: advance dist/turnsRemaining per turn (arrive on last turn)
    // Add small buffer for GFI (2 per turn)
    int idealStepsThisTurn = std::max(1, (dist + turnsRemaining - 1) / turnsRemaining);

    // Don't exceed remaining movement, don't use more than half MA (save for cage/dodge)
    int mvRemaining = static_cast<int>(carrier.movementRemaining);
    int maxSafe = std::max(1, mvRemaining / 2);
    int steps = std::min(idealStepsThisTurn, maxSafe);
    // Holding movement back only buys a cage if the carrier is still standing
    // there next turn. Once an opponent is already in blitz range that reserve
    // buys nothing, so spend it: same full-sprint branch as the last 2 turns.
    if (turnsRemaining <= 2 || carrierIsBlitzable(state, carrier)) {
        steps = std::min(idealStepsThisTurn, mvRemaining);
    }
    return steps;
}

// --- P38 helpers ---------------------------------------------------------
//
// Score the cage a candidate carrier square would produce. The three clauses
// of the rule (K29**, spec 15.0b) are scored as a CONJUNCTION with the corner
// count leading, because three corners out of four are not 75 % of a cage --
// they are an open cage. Deliberately cheap: this runs inside MCTS expansion.
static int cageScoreForSquare(const GameState& state, const Player& carrier,
                              Position cand) {
    static const int DX[4] = {-1, -1, 1, 1};
    static const int DY[4] = {-1, 1, -1, 1};
    static const int OX[4] = {-1, 1, 0, 0};
    static const int OY[4] = {0, 0, -1, 1};
    const TeamSide theirs = opponent(carrier.teamSide);

    // (3) no other neighbour of the carrier: the four orthogonal squares empty,
    // and no opponent anywhere in the eight.
    for (int i = 0; i < 4; ++i) {
        Position o{static_cast<int8_t>(cand.x + OX[i]),
                   static_cast<int8_t>(cand.y + OY[i])};
        if (!o.isOnPitch()) continue;
        const Player* p = state.getPlayerAtPosition(o);
        if (p && p->id != carrier.id) return -1;
    }

    Position corners[4];
    int nCorners = 0;
    for (int i = 0; i < 4; ++i) {
        Position c{static_cast<int8_t>(cand.x + DX[i]),
                   static_cast<int8_t>(cand.y + DY[i])};
        if (!c.isOnPitch()) continue;          // sideline: the corner cannot exist
        const Player* p = state.getPlayerAtPosition(c);
        if (p && p->teamSide == theirs) return -1;   // corner held by the opponent
        // (2) clean: no standing opponent beside the corner square
        bool dirty = false;
        state.forEachOnPitch(theirs, [&](const Player& e) {
            if (e.state == PlayerState::STANDING && e.position.distanceTo(c) <= 1) dirty = true;
        });
        if (dirty) return -1;
        corners[nCorners++] = c;
    }
    if (nCorners < 4) return -1;               // fewer than four corners exist at all

    // (1) four bodies that can actually reach those four corners. Greedy is
    // enough for 4x N and stays cheap; a body already standing on a corner
    // counts as its own filler.
    bool used[32] = {false};
    int filled = 0;
    for (int c = 0; c < 4; ++c) {
        int bestId = -1, bestDist = 999;
        state.forEachOnPitch(carrier.teamSide, [&](const Player& b) {
            if (b.id == carrier.id) return;
            if (b.state != PlayerState::STANDING) return;
            if (b.id >= 0 && b.id < 32 && used[b.id]) return;
            int d = b.position.distanceTo(corners[c]);
            if (d > b.movementRemaining) return;
            if (d < bestDist) { bestDist = d; bestId = b.id; }
        });
        if (bestId < 0) break;
        used[bestId] = true;
        ++filled;
    }
    if (filled < 4) return -1;
    return 1;   // all three clauses hold
}

// ⭐⭐⭐ KLEC/K6 krok 3 (10.09.2026): JEDEN ZDROJ CILE PRO `ADVANCE`.
//   Nabidka v `getAvailableMacros` a rozbaleni v `expandAdvance` se musi na
//   otazce „ma nosic kam jit?" shodnout AZ NA BIT. Proto tu neni druha kopie
//   vzorce, ale jedna funkce, kterou volaji oba -- dve kopie jednoho vzorce
//   uz tenhle repozitar kously dvakrat (commit `131a1779` a `pathFailProb`
//   v `496f5a03`).
// ⛔ FUNKCE JE CISTA: nic nemeni a NETIKA zadny citac. Citace zustavaji ve
//   `expandAdvance`, jinak by je nabidka (volana v KAZDEM uzlu MCTS) rozredila
//   a `P9` invariant „soucet = vsechna volani expandAdvance" by prestal platit.
static AdvanceTargetPlan computeAdvanceTarget(const GameState& state,
                                              const Player& carrier) {
    AdvanceTargetPlan plan;
    int dx = forwardDx(carrier.teamSide);
    const auto& myTeam = state.getTeamState(carrier.teamSide);

    int steps = carrierStallAwareSteps(state, carrier, myTeam);

    int targetX = carrier.position.x + dx * steps;
    targetX = std::clamp(targetX, 1, 24); // stay on pitch
    // Bias Y toward center (7)
    int targetY = carrier.position.y;
    if (targetY < 5) targetY++;
    else if (targetY > 9) targetY--;

    Position target{static_cast<int8_t>(targetX), static_cast<int8_t>(targetY)};
    // P38: the square is chosen by the cage it produces, not by arithmetic on x
    // plus a one-square nudge toward the centre. Candidates are limited to the
    // SAME stall-aware step budget, and to within one square of the best forward
    // progress available inside it -- tempo (K9a, 20.7 sigma) is not for sale;
    // what changes is which square, not how far.
    bool armChoseSquare = false;
    const bool placebo = placeboAdvanceArm(state.activeTeam);
    if (cageAwareAdvanceArm(state.activeTeam) || placebo) {
        const int budget = steps;
        int maxProgress = 0;
        for (int ox = -budget; ox <= budget; ++ox) {
            for (int oy = -budget; oy <= budget; ++oy) {
                Position cand{static_cast<int8_t>(carrier.position.x + ox),
                              static_cast<int8_t>(carrier.position.y + oy)};
                if (!cand.isOnPitch()) continue;
                if (state.getPlayerAtPosition(cand)) continue;
                int prog = dx * (cand.x - carrier.position.x);
                if (prog > maxProgress) maxProgress = prog;
            }
        }
        // Výběr jako funkce kritéria, aby šel spočítat KONTRAFAKTUÁL:
        // „co bych vybral, kdyby se klec neposuzovala".
        auto pickSquare = [&](bool useCrit) {
            Position b{-1, -1};
            int bp = 0;
            for (int ox = -budget; ox <= budget; ++ox) {
                for (int oy = -budget; oy <= budget; ++oy) {
                    Position cand{static_cast<int8_t>(carrier.position.x + ox),
                                  static_cast<int8_t>(carrier.position.y + oy)};
                    if (!cand.isOnPitch()) continue;
                    if (state.getPlayerAtPosition(cand)) continue;
                    int prog = dx * (cand.x - carrier.position.x);
                    if (prog < 1 || prog < maxProgress - 1) continue;
                    // A carrier parked in a tackle zone hands over a free block
                    // on the ball -- the same guard the fallback below applies.
                    if (countTacklezones(state, cand, carrier.teamSide) > 0) continue;
                    // ⭐ P40: THE one functional difference between the two arms.
                    if (useCrit && cageScoreForSquare(state, carrier, cand) < 0) continue;
                    if (prog > bp) { bp = prog; b = cand; }
                }
            }
            return b;
        };
        const Position best = pickSquare(/*useCrit=*/!placebo);
        // Repick: kritérium tiká, jen kdyz volbu ZMĚNILO. Počítá se jen tam,
        // kde kritérium skutečně běží (tedy ne u placeba).
        if (!placebo && best != pickSquare(/*useCrit=*/false)) plan.armCritRepick = true;
        if (best.x >= 0) {
            armChoseSquare = true;
            if (best != target) {
                plan.armRepickedTarget = true;
                target = best;
            }
        }
    }

    // The walk's final square is exempt from TZ scoring on the premise that
    // the macro which chose it owns the risk (cage corners deliberately stand
    // next to defenders, probes price it). ADVANCE has no such pricing: the
    // target is pure arithmetic, and a carrier parked in a tackle zone hands
    // the opponent a free block on the ball. Pull the target back to the
    // nearest unoccupied TZ-free square; if none exists ahead, don't advance
    // at all and let the search's other macros handle the turn.
    const int origSteps = steps;   // M12 krok 1: rozpočet PŘED snižováním
    bool sideFree = false;
    while (!armChoseSquare && steps > 0 &&
           (state.getPlayerAtPosition(target) != nullptr ||
            countTacklezones(state, target, carrier.teamSide) > 0)) {
        --steps;
        targetX = std::clamp(carrier.position.x + dx * steps, 1, 24);
        target.x = static_cast<int8_t>(targetX);
    }
    // ⭐ KLEC/P9 diagnostika: primkova smycka uspela (cil drzi a je pruchozi).
    //   Tika PRED 2D zalohou, takze `line + square + none` = vsechna volani.
    if (!armChoseSquare && steps > 0) plan.tgtLine = true;

    // ⭐ M12/A+C (30.08.2026): KDYŽ PŘÍMKA NEVEDE, HLEDEJ VEDLE.
    //   Smyčka výš mění jen `x` a `y` nechává, takže zavřená přímka pro ni
    //   znamená „nikam nelze" -- a `ADVANCE` se vzdá, i když je volno o pole
    //   stranou. Změřeno v produkci (krok 1, 6 párů dw-dw): z 9202 rezignací
    //   jich 8294 = 90,1 % mělo volné pole bez TZ mimo přímku. Vzdát postup,
    //   když je kam jít, se jako záměr obhájit nedá => je to VADA.
    //
    // ⛔ ROZSAH JE PŘESNĚ TA VADA, NIC VÍC. Z ramene P38 se sem NEBERE ani
    //   klecové kritérium `cageScoreForSquare` (to je okruh KLEC), ani okno
    //   „do jednoho pole od nejlepšího postupu". Tohle je jen „nerezignuj,
    //   když existuje volné pole vpřed" -- podmínky zůstávají tytéž, co má
    //   smyčka: volné pole, bez soupeřovy tacklezóny, postup >= 1.
    // ⭐⭐⭐ KLEC/K3 (10.09.2026): CÍL NOSIČE ZNÁ ZAPLNITELNOST ROHŮ.
    //   `P9` má změřený strop: pole, ze kterého vyjde **plná čistá klec**,
    //   existuje v **95,6 %** kol -- a plníme ho ve **2,7 %**. Rozpočet těl
    //   brání jen ve 3,7 %, soupeř v 0,7 % ⇒ není to „nemáme koho poslat",
    //   je to VOLBA POLE.
    // ⭐ A `K2` změřilo, KDE se ta volba dělá: **přímková smyčka rozhoduje
    //   v 65,7 %** volání *(9 019 volání, 4 páry)*, 2D záloha ve 21,3 %.
    //   ⇒ Kritérium proto NESMÍ zůstat jen v záloze; ta řeší pětinu případů.
    //   Proto se sken pouští VŽDY, ne jen `když steps <= 0`.
    //
    // ⛔⛔ ROZSAH: POSTUP ZŮSTÁVÁ PRIMÁRNÍ. Sken maximalizuje `prog` nad týmž
    //   čtvercem, takže `bestProg >= steps` vždy -- postup se nemůže zkrátit.
    //   Klec je až TIEBREAK mezi stejně daleko vedoucími poli, a `drift` až
    //   za ní. Bez toho by z opravy bylo „chodit do stran za klec", což je
    //   jiná změna a musela by se měřit zvlášť.
    // ⚠️ „Zaplnitelnost" je GEOMETRICKÁ: roh se počítá, když je na hřišti,
    //   PRÁZDNÝ a MIMO soupeřovu tacklezónu -- tedy „čistý roh" z definice
    //   `P9`. ⛔ Dosažitelnost našimi těly se tu ZÁMĚRNĚ neřeší: v `P9` ji
    //   měřil zvlášť ("rozpočet těl brání ve 3,7 %"), je to malá složka, a
    //   reachability dotaz na čtyři rohy každého kandidáta by v MCTS stál
    //   řádově víc než celý zbytek téhle funkce.
    if (!armChoseSquare) {
        Position best{-1, -1};
        int bestProg = 0, bestCorners = -1, bestDrift = 99;
        for (int ox = -origSteps; ox <= origSteps; ++ox) {
            for (int oy = -origSteps; oy <= origSteps; ++oy) {
                Position cand{static_cast<int8_t>(carrier.position.x + ox),
                              static_cast<int8_t>(carrier.position.y + oy)};
                if (!cand.isOnPitch()) continue;
                if (state.getPlayerAtPosition(cand)) continue;
                const int prog = dx * (cand.x - carrier.position.x);
                if (prog < 1) continue;
                if (countTacklezones(state, cand, carrier.teamSide) > 0) continue;
                // Kolik ze ctyr diagonal by slo obsadit CISTYM rohem.
                int corners = 0;
                for (int sx : {-1, 1}) {
                    for (int sy : {-1, 1}) {
                        Position slot{static_cast<int8_t>(cand.x + sx),
                                      static_cast<int8_t>(cand.y + sy)};
                        if (!slot.isOnPitch()) continue;
                        if (state.getPlayerAtPosition(slot)) continue;
                        if (countTacklezones(state, slot, carrier.teamSide) > 0) continue;
                        ++corners;
                    }
                }
                // Nejdál vpřed; při shodě nejvíc čistých rohů; teprve pak to,
                // co se nejmíň uhne od přímky.
                const int drift = std::abs(oy);
                if (prog > bestProg ||
                    (prog == bestProg && corners > bestCorners) ||
                    (prog == bestProg && corners == bestCorners && drift < bestDrift)) {
                    bestProg = prog; bestCorners = corners; bestDrift = drift; best = cand;
                }
            }
        }
        // ⛔⛔ ROZSAH -- A JE UŽŠÍ, NEŽ PRVNÍ VERZE TÉHLE ZMĚNY.
        //   První pokus adoptoval sken, kdykoli `bestProg >= steps`. To ale
        //   nebyl tiebreak: u testu `AdvanceTargetPulledBackFromEnemyTZ` nosič
        //   skončil na **x=15 místo 12**, tedy o TŘI POLE DÁL, protože mimo
        //   přímku bylo pole bez TZ. To je jiná a větší změna — „zvyšuj postup
        //   uhnutím z přímky, i když přímka vede" — a musí se měřit zvlášť
        //   *(vedeno jako `K3b`)*. Sem nepatří.
        // ⇒ Rozlišují se proto DVA případy:
        //   · přímka NEVEDE (`steps <= 0`) ⇒ chová se to jako dosud (M12/A+C):
        //     vezmi cokoli s postupem >= 1, jinak by `ADVANCE` rezignoval.
        //   · přímka VEDE ⇒ adoptuj **jen při STEJNÉM postupu a STRIKTNĚ
        //     čistších rozích** než má cíl na přímce. Postup se nemůže ani
        //     zkrátit, ani prodloužit; mění se jen VOLBA mezi stejně dobrými.
        int lineCorners = -1;
        if (steps > 0) {
            lineCorners = 0;
            for (int sx : {-1, 1}) {
                for (int sy : {-1, 1}) {
                    Position slot{static_cast<int8_t>(target.x + sx),
                                  static_cast<int8_t>(target.y + sy)};
                    if (!slot.isOnPitch()) continue;
                    if (state.getPlayerAtPosition(slot)) continue;
                    if (countTacklezones(state, slot, carrier.teamSide) > 0) continue;
                    ++lineCorners;
                }
            }
        }
        const bool lineWorked = (steps > 0);
        const bool adopt = best.x >= 0 &&
            (lineWorked ? (bestProg == steps && bestCorners > lineCorners)
                        : (bestProg >= 1));
        if (adopt) {
            target = best;
            steps = std::max(bestProg, std::abs(best.y - carrier.position.y));
            if (lineWorked) plan.tgtCageOverrode = true; else plan.tgtSquare = true;
        }
    }
    if (steps <= 0) {
        // ⭐ M12 krok 1: TADY `ADVANCE` rezignuje. Než se vrátíme, zeptáme se,
        //   jestli to bylo nutné -- prohledáme TÝŽ rozpočet ve ČTVERCI a
        //   hledáme volné pole bez TZ, které vede vpřed. Je to jen čtení
        //   stavu, nic se nemění.
        const int budget0 = origSteps;
        for (int ox = -budget0; ox <= budget0 && !sideFree; ++ox) {
            for (int oy = -budget0; oy <= budget0; ++oy) {
                Position cand{static_cast<int8_t>(carrier.position.x + ox),
                              static_cast<int8_t>(carrier.position.y + oy)};
                if (!cand.isOnPitch()) continue;
                if (state.getPlayerAtPosition(cand)) continue;
                if (dx * (cand.x - carrier.position.x) < 1) continue;
                if (countTacklezones(state, cand, carrier.teamSide) > 0) continue;
                sideFree = true; break;
            }
        }
    }

    plan.target = target;
    plan.steps = steps;
    plan.origSteps = origSteps;
    plan.armChoseSquare = armChoseSquare;
    plan.sideFree = sideFree;
    return plan;
}

// ⭐ KLEC/K6: `canAdvance` je PRESNE „rozbaleni by dalo pohyb", cteno z tehoz
//   vzorce, ktery ten pohyb pak spocita. Nabidka v `getAvailableMacros` se na
//   nic jineho ptat nesmi.
static bool carrierCanAdvance(const GameState& state, const Player& carrier) {
    return computeAdvanceTarget(state, carrier).steps > 0;
}

static MacroExpansionResult expandAdvance(GameState& state, const Macro& macro,
                                           DiceRollerBase& dice) {
    MacroExpansionResult result;
    const Player& carrier = state.getPlayer(macro.playerId);
    const AdvanceTargetPlan plan = computeAdvanceTarget(state, carrier);

    // Citace az TADY -- `computeAdvanceTarget` je cista, viz jeji hlavicka.
    if (plan.armRepickedTarget) ++g_cageAwareAdvancePicks;
    if (plan.armCritRepick)     ++g_cageCritRepicks;
    if (plan.tgtLine)           ++g_advTgtLine;
    if (plan.tgtCageOverrode)   ++g_advTgtLineCage;
    if (plan.tgtSquare)         ++g_advTgtSquare;

    if (plan.steps <= 0) {
        ++g_advanceResigned;
        ++g_advTgtNone;   // KLEC/P9: cil nedala ani primka, ani ctverec
        if (plan.sideFree) ++g_advanceResignedButSideFree;
        return result;
    }

    movePlayerToward(state, macro.playerId, plan.target, dice, result, plan.steps + 2);
    return result;
}

// Kdo provede makro BLITZ: nejbezpečnější blitzující na cíl (kostky + doběh), který projde stropem
// na úhyb. P196 (15.10.2026): jediné místo pro rozbalení i pro nabídku — nabídka dávala cíl, na který
// nikdo nesměl (nedosáhne, nosič, roh klece, strop úhybu), a rozbalení vrátilo prázdný plán.
// `actions` = getAvailableActions(state); `count` = tikat čítač stropu (jen skutečné rozbalení).
static bool pickBlitzer(const GameState& state, const Macro& macro, const std::vector<Action>& actions,
                        Action& out, bool count, const std::function<bool(const Player&)>* require) {
    const Player& target = state.getPlayer(macro.targetId);

    bool found = false;
    // P35: with the arm on, the same ranking is also run the old way, purely so
    // the counter can say whether the arm changed anything. Zero repicks over a
    // matchup means the two arms executed the same decision -- the null-arm test
    // of 2026-08-17, which is what makes a paired delta readable at all.
    // ⭐ P35 NASAZENO 01.09.2026 (noc 31.08.: jednostranne +0,0073 +- 0,0060,
    //   skoda na urovni prahu vyloucena). Rameno odebrano -- default-OFF
    //   rameno, ktere neskodi, je jen dalsi hotova vec, o ktere nikdo nevi
    //   (B2, 30.08., tyz duvod).
    // P149: kandidáti seřazení od nejmenšího rizika; bere se první, jehož doběh nevede přes
    // úhyb na 4+ a horší (strop se počítá jen pro ty, na které přijde řada).
    std::vector<std::pair<BlitzOdds, Action>> ranked;
    for (auto& a : actions) {
        if (a.type != ActionType::BLITZ || a.targetId != macro.targetId) continue;
        const Player& blitzer = state.getPlayer(a.playerId);
        // Prefer the candidate least likely to fail (block dice + approach
        // path combined), not just the most dice + shortest raw distance --
        // item 14: raw dice/distance alone can pick a low-agility, no-Dodge
        // blitzer through a crowded midfield over a safer alternative.
        ranked.emplace_back(estimateBlitzOdds(state, blitzer, target, count), a);
    }
    // ⭐ P211c (uživatel 15.10.2026: „výpočet doběhne × srazí“): napřed kdo soupeře nejspíš srazí
    //   (nebo mu vyrazí míč), při shodě kdo méně riskuje. Dřív jen riziko — gutter runner se silou 2
    //   a Blockem sám padal málokdy, ale málokdy i srazil (p156b: 177 z 551 blitzů skavenů).
    // P379b (uživatel 16.12.2026: „sražení nosiče > surf nosiče“): při shodě napřed ten, kdo cíl pošle do davu (u ne-nosiče
    //   je surf už v `success`, tady rozhodne jen u nosiče), pak kdo méně riskuje.
    // ⛔ OPRAVENO 19.12.2026 (P379c, nezávislá kontrola P379b, situace S6/S6b): u ne-nosiče se řadilo jen podle
    //   `success`, takže sražení jiného hráče na 2–3 kostkách (0,75 / 0,875) přebilo surf jiného na 1 kostce (0,667).
    //   Uživatel 18.12.: „dáváš přednost surf protihráče před sražením — souhlasím“ ⇒ u ne-nosiče napřed kdo surfuje,
    //   pak šance; u nosiče napřed šance srazit, surf jen při shodě.
    const bool carrierTarget = state.ball.isHeld && state.ball.carrierId == target.id;
    std::stable_sort(ranked.begin(), ranked.end(), [carrierTarget](const auto& x, const auto& y) {
        if (!carrierTarget && x.first.surf != y.first.surf) return x.first.surf;
        if (std::abs(x.first.success - y.first.success) > 1e-9) return x.first.success > y.first.success;
        if (x.first.surf != y.first.surf) return x.first.surf;
        return x.first.fail < y.first.fail;
    });
    // P154 (07.10.2026): roh klece neblitzuje, když to může udělat někdo jiný — blitz ho z rohu
    // odvede (6× za 40 poločasů). Dva průchody: napřed kandidáti mimo rohy, pak teprve rohy.
    auto isCageCorner = [&](const Player& p) {
        if (!state.ball.isHeld || state.ball.carrierId <= 0 || state.ball.carrierId == p.id) return false;
        const Player& c = state.getPlayer(state.ball.carrierId);
        return c.teamSide == p.teamSide && c.state == PlayerState::STANDING &&
               std::abs(p.position.x - c.position.x) == 1 && std::abs(p.position.y - c.position.y) == 1;
    };
    // P169 (07.10.2026): druhý průchod (rohy) jen pro makro, které si blitzujícího samo určilo.
    // Blitz bez jména roh klece nevezme vůbec — „bezpečí nosiče je důležitější než pravidlo
    // využít blitz každé kolo“ (uživatel 07.10.).
    const int passes = (macro.playerId > 0 || !cageFeatureOn(kFeatCornersPassive)) ? 2 : 1;
    for (int pass = 0; pass < passes && !found; ++pass) {
        for (const auto& ranking : ranked) {
            const Action& a = ranking.second;
            const Player& cand = state.getPlayer(a.playerId);
            if (macro.playerId > 0 && a.playerId != macro.playerId) continue;   // makro si blitzujícího určilo
            if (require && !(*require)(cand)) continue;   // P389: jen blitzující s předností pruhu (laneBlitzerPick)
            // P154 (07.10.2026): NOSIČ MÍČE NEBLITZUJE. Výběr „nejmenší riziko“ bral i nosiče —
            // ve 29 ze 183 tahů s klecí vyběhl blitzem z klece ven (40 poločasů na main).
            // Blitz nosiče se skórováním je samostatné makro BLITZ_AND_SCORE, to se netýká.
            if (state.ball.isHeld && state.ball.carrierId == a.playerId) continue;
            if ((pass == 0) == isCageCorner(cand) && macro.playerId <= 0) continue;
            if (!blitzDiceAllowed(state, cand, target, true)) continue;   // P227
            if (blitzDodgeCapped(state, cand, target)) { if (count) ++g_dodgeCapStops[1]; continue; }
            // P248: lovec blitzuje jiného než nosiče jen s revanší pod mezí na poli, odkud blokuje.
            if (extraFeatureOn(kP248HunterGuard) && carrierHunter(cand) &&
                !(state.ball.isHeld && state.ball.carrierId == target.id)) {
                Position landing{-1, -1};
                if (!blitzLandingSquare(state, cand, target.position, landing, blitzDodgeCapValue(state, cand, target)) ||
                    hunterExposedAt(state, cand, landing)) {
                    if (count) ++g_p248[1];
                    continue;
                }
            }
            out = a;
            found = true;
            break;
        }
    }

    return found;
}

// P389: blitzující s předností pruhu klece na cíl `targetId` — týž výběr (`pickBlitzer`, pořadí podle šance) jen mezi
//   blitzujícími, pro které `laneTierFor` platí; napřed 2+ kostky z pole dopadu (`tier` Dice), pak 1 kostka s pomocníkem
//   (`tier` Helper). Volá ho nabídka (potvrzení přednosti) i rozbalení (kdo hraje) — kontrola P389, H1.
static bool laneBlitzerPick(const GameState& state, int targetId, const std::vector<Action>& actions, Action& out,
                            LaneTier& tier) {
    const Player& target = state.getPlayer(targetId);
    const Macro m{MacroType::BLITZ, -1, targetId, {-1, -1}};
    std::map<int, LaneTier> known;   // kontrola P389 č. 2 (rychlost): stupeň každého blitzujícího jednou pro oba průchody
    for (const LaneTier want : {LaneTier::Dice, LaneTier::Helper}) {
        const std::function<bool(const Player&)> req = [&](const Player& b) {
            auto it = known.find(b.id);
            if (it == known.end())
                it = known.emplace(b.id, laneTierFor(state, b, target, blitzDiceFromLanding(state, b, target))).first;
            return it->second == want;
        };
        if (pickBlitzer(state, m, actions, out, /*count=*/false, &req)) { tier = want; return true; }
    }
    tier = LaneTier::None;
    return false;
}

static MacroExpansionResult expandReposition(GameState& state, const Macro& macro, DiceRollerBase& dice);
static MacroExpansionResult expandBlitz(GameState& state, const Macro& macro,
                                         DiceRollerBase& dice) {
    MacroExpansionResult result;
    std::vector<Action> actions;
    getAvailableActions(state, actions);
    Action bestBlitzAction{};
    if (!pickBlitzer(state, macro, actions, bestBlitzAction, /*count=*/true)) return result;

    // P389 (uživatel 19.12.2026): cíl v pruhu klece ⇒ blitzující s předností pruhu, týž výběr jako nabídka
    //   (`laneBlitzerPick`): napřed 2+ kostky z pole dopadu; jinak na 1 kostku napřed pomocník bez hodu vedle cíle
    //   (přesun řadiče klece, cageManaged, jako N1d), pak blitz na 2+ kostky. Nikdo takový ⇒ obyčejný výběr
    //   (`pickBlitzer` výš) — cíl pak přednost pruhu nedostal a vyhrál jinou prioritou (surf, ostatní).
    //   Makro s určeným blitzujícím (macro.playerId > 0) si ho nechá.
    if (macro.playerId <= 0 && extraFeatureOn(kN2CageLaneBlitz) && state.ball.isHeld && state.ball.carrierId > 0) {
        const Player& carrier = state.getPlayer(state.ball.carrierId);
        const Player& target = state.getPlayer(bestBlitzAction.targetId);
        Action laneAction;
        LaneTier tier = LaneTier::None;
        int hId = -1;
        Position hSq{-1, -1};
        if (carrier.teamSide == state.activeTeam && inCageLane(target, carrier) &&
            laneBlitzerPick(state, target.id, actions, laneAction, tier)) {
            if (tier == LaneTier::Dice) {
                ++g_p389All[2];
                bestBlitzAction = laneAction;
            } else if (laneBlitzHelper(state, state.getPlayer(laneAction.playerId), target, hId, hSq)) {
                // Kontrola P389 č. 5 (L5): pomocník ze stupně pruhu (`laneTierFor`) se tu hledá znovu; kdyby se oba
                //   výběry rozešly, zůstane obyčejný výběr (`pickBlitzer` výš), ne přesun hráče −1.
                ++g_p389All[0];
                Macro help{MacroType::REPOSITION, hId, -1, hSq};
                help.cageManaged = true;
                const MacroExpansionResult h = expandReposition(state, help, dice);
                result.actions.insert(result.actions.end(), h.actions.begin(), h.actions.end());
                if (h.turnover) { ++g_p389All[1]; result.turnover = true; return result; }
                actions.clear();
                getAvailableActions(state, actions);
                if (laneBlitzerPick(state, target.id, actions, laneAction, tier) && tier == LaneTier::Dice)
                    bestBlitzAction = laneAction;
                else if (!pickBlitzer(state, macro, actions, bestBlitzAction, /*count=*/false))
                    return result;
            } else {
                ++g_p389All[3];   // pojistka (kontrola č. 6): výběry se rozešly — čítač to ukáže, nezůstane to tiché
            }
        }
    }

    // P157a: doběh jde s týmž stropem, se kterým ho `pickBlitzer` přehrál (obchůzka místo úhybu 4+).
    setBlitzDodgeCap(blitzDodgeCapValue(state, state.getPlayer(bestBlitzAction.playerId),
                                        state.getPlayer(bestBlitzAction.targetId)));
    executeAndRecord(state, bestBlitzAction, dice, result);
    setBlitzDodgeCap(0);
    return result;
}

// Blitzující pro BLITZ_AND_SCORE (uvolnění cesty nosiči): nejmenší riziko, při shodě ne nosič. P389: jedno místo pro
//   rozbalení i příznak [11] (kontrola P389, M3 — příznak počítal blok NOSIČE z jeho pole místo blitzu blitzujícího).
static bool pickBasBlitzer(const GameState& state, const Macro& macro, const std::vector<Action>& actions,
                           Action& bestBlitz) {
    const Player& blocker = state.getPlayer(macro.targetId);
    const int carrierId = macro.playerId;
    // Find the best blitzer for this target: least likely to fail (block
    // dice + approach path, item 14), tie-broken toward non-carrier so the
    // ball carrier isn't risked on the blitz when an equally-safe teammate
    // is available.
    bool foundBlitz = false;
    double bestScore = -2.0; // worse than any real -fail (min -1.0)
    // P35 applies here too: BLITZ_AND_SCORE picks a blitzer the same way, so
    // leaving this call site alone would price the same block two ways
    // depending on which macro asked -- exactly the split the arm exists to close.

    for (auto& a : actions) {
        if (a.type != ActionType::BLITZ) continue;
        if (a.targetId != macro.targetId) continue;
        const Player& blitzer = state.getPlayer(a.playerId);
        // Tady jde o uvolnění cesty nosiči (odsun stačí), proto dál jen riziko.
        if (!blitzDiceAllowed(state, blitzer, blocker, true)) continue;   // P227
        // OPRAVENO 19.12.2026 (nezávislá kontrola P387): doběh jde se stropem úhybu (nález 3a), výběr ho ale nehlídal —
        //   kde cesta pod stropem není, hra blitz týmu označí a pak vrátí neúspěch (action_resolver.cpp), blitz propadl
        //   (453 × 18 na 2 504 rozbaleních). Týž filtr jako `pickBlitzer`.
        if (blitzDodgeCapped(state, blitzer, blocker)) continue;
        double fail = estimateBlitzOdds(state, blitzer, blocker).fail;
        bool isCarrier = (a.playerId == carrierId);
        double score = -fail + (isCarrier ? 0.0 : 0.001);
        if (score > bestScore) {
            bestScore = score;
            bestBlitz = a;
            foundBlitz = true;
        }
    }

    return foundBlitz;
}

static MacroExpansionResult expandBlitzAndScore(GameState& state, const Macro& macro,
                                                  DiceRollerBase& dice) {
    MacroExpansionResult result;

    // Step 1: Find a blitzer and blitz the blocker out of the way
    const Player& blocker = state.getPlayer(macro.targetId);
    int carrierId = macro.playerId;

    std::vector<Action> actions;
    getAvailableActions(state, actions);

    Action bestBlitz{};
    const bool foundBlitz = pickBasBlitzer(state, macro, actions, bestBlitz);

    if (!foundBlitz) return result; // can't blitz, abort

    // Execute the blitz. OPRAVENO 19.12.2026 (kontrola A4+P380, nález 3a): doběh se stropem úhybu jako `expandBlitz` —
    //   odhad i P227 počítají pole dopadu se stropem, chůze šla bez něj (blitzující (0,6) → cíl (0,9): odhad 1 kostka
    //   z (1,9), hra −2 z (0,8)).
    setBlitzDodgeCap(blitzDodgeCapValue(state, state.getPlayer(bestBlitz.playerId), blocker));
    const bool blitzTurnover = executeAndRecord(state, bestBlitz, dice, result);
    setBlitzDodgeCap(0);
    if (blitzTurnover) return result;

    // After blitz, continue with any follow-up moves/blocks from the blitz action
    // The blitz action may generate further MOVE/BLOCK actions
    for (int step = 0; step < 12; ++step) {
        // The blitz may have surfed/KO'd the blocker off the pitch, leaving
        // its position at the {-1,-1} sentinel. findMoveToward would then
        // walk the blitzer toward that square. Today the chase is unreachable
        // -- resolveBlock leaves the blitzer with hasActed=true on every path,
        // so no MOVE is generated for it after a completed block -- but that
        // is a non-local invariant of block_handler's bookkeeping, not of this
        // loop. Bail locally rather than depend on it (same defense-in-depth
        // idiom as MAX_TZ_PROBE_STEPS above). break, not return: Step 2
        // (carrier scores) must still run.
        if (!blocker.isOnPitch()) break;
        // Ř. 347-350: blok tohoto blitzu už padl (BLITZ ho hodí sám, když dojde) ⇒ dál jen nosič.
        // Dřív tu blitzující blokoval týž cíl podruhé, protože engine druhý BLOCK nabízel.
        if (state.getPlayer(bestBlitz.playerId).blitzBlockThrown) break;
        actions.clear();
        getAvailableActions(state, actions);

        // If we can block the target, do it
        bool blocked = false;
        for (auto& a : actions) {
            if (a.type == ActionType::BLOCK && a.playerId == bestBlitz.playerId &&
                a.targetId == macro.targetId) {
                if (executeAndRecord(state, a, dice, result)) return result;
                blocked = true;
                break;
            }
        }
        if (blocked) break;

        // Move blitzer toward target
        Action moveAction;
        if (!findMoveToward(actions, bestBlitz.playerId, blocker.position, moveAction, &state))
            break;
        if (executeAndRecord(state, moveAction, dice, result)) return result;
    }

    // Step 2: Now move the carrier to score
    const Player& carrier = state.getPlayer(carrierId);
    if (!carrier.isOnPitch() || carrier.lostTacklezones) return result;
    if (!carrier.canAct()) return result;

    int targetX = endzoneX(carrier.teamSide);
    Position target{static_cast<int8_t>(targetX), carrier.position.y};
    movePlayerToward(state, carrierId, target, dice, result, 14);
    return result;
}

static MacroExpansionResult expandBlock(GameState& state, const Macro& macro,
                                         DiceRollerBase& dice) {
    MacroExpansionResult result;

    std::vector<Action> actions;
    getAvailableActions(state, actions);

    for (auto& a : actions) {
        if (a.type == ActionType::BLOCK && a.playerId == macro.playerId &&
            a.targetId == macro.targetId) {
            executeAndRecord(state, a, dice, result);
            return result;
        }
    }
    return result;
}

// Chůze k míči: rozpočet = pohyb + GFI (výběr zvedajícího je připouští), strop úhybu.
// P149 (uživatel 06.10.: „úhyby při zvedání míče mají mít také strop“): cesta k míči i běh
// po zvednutí nevedou přes úhyb na 4+ a horší. Jde o míč ⇒ v posledním kole poločasu strop
// neplatí; poslední aktivace tahu také ne (dodgeCapFor). Hod na zvednutí strop neřeší (P154/K4).
// P196: jediné místo pro rozbalení i pro nabídku.
struct PickupWalk { int maxSteps; int dodgeCap; };
static PickupWalk pickupWalk(const GameState& state, const Player& picker) {
    return {picker.movementRemaining + maxGfiSquares(picker), dodgeCapFor(state, picker, /*aboutTheBall=*/true)};
}

static bool pickupCanStart(const GameState& state, const Macro& macro) {
    const Player& picker = state.getPlayer(macro.playerId);
    const PickupWalk w = pickupWalk(state, picker);
    return walkCanStart(state, picker, macro.targetPos, w.maxSteps, Position{-1, -1}, w.dodgeCap);
}

static MacroExpansionResult expandPickup(GameState& state, const Macro& macro,
                                          DiceRollerBase& dice) {
    MacroExpansionResult result;
    // Candidate generation (getAvailableMacros) admits pickers up to
    // movementRemaining+2 squares away (2 GFI) -- the move-to-ball step must
    // allow the same reach, or a picker legitimately selected at distance
    // 9-11 (e.g. MA9 Skaven Gutter Runners) walks the previously-hardcoded
    // 8 steps, stops short, and wastes the whole activation with the ball
    // still loose (project_bloodbowl_audit_findings_20260703 finding 6).
    const PickupWalk walk = pickupWalk(state, state.getPlayer(macro.playerId));
    const int pickupDodgeCap = walk.dodgeCap;
    movePlayerToward(state, macro.playerId, macro.targetPos, dice, result, walk.maxSteps,
                     Position{-1, -1}, pickupDodgeCap);
    if (result.turnover) return result;

    // After pickup: if we now have the ball, advance toward endzone.
    // Same stall-aware throttle as expandAdvance — a fresh pickup must not
    // burn the carrier's entire remaining movement on a naked dash, or the
    // team never gets a decision window to form a cage around them.
    const Player& p = state.getPlayer(macro.playerId);
    // P126 (jedna klec, fáze 1, uživatel 02.10.2026): nosič po zvednutí jde CO
    // NEJDÁL dopředu, bez hodu a ne vedle soupeře -- rohy se postaví kolem něj
    // potom (CageController). Brzda níže je pro zvednutí bez klece.
    if (macro.cageManaged && state.ball.isHeld && state.ball.carrierId == macro.playerId &&
        p.isOnPitch() && p.movementRemaining > 0 && !p.lostTacklezones) {
        const int budget = p.movementRemaining;
        const Position dest = farthestSafeForward(state, p, budget, /*forCage=*/cageFeatureOn(kFeatPickupForCage));
        if (dest != p.position) {
            // P176: cíl smí ležet o „levné“ GFI dál (farthestSafeForward to hlídá) — krokový rozpočet
            // se o ně prodlouží
            const int steps = pathStepsToward(state, p, dest, budget + maxGfiSquares(p), Position{-1, -1});
            movePlayerToward(state, macro.playerId, dest, dice, result, std::max(budget, steps),
                             Position{-1, -1}, pickupDodgeCap);
        }
        return result;
    }
    if (state.ball.isHeld && state.ball.carrierId == macro.playerId &&
        p.isOnPitch() && p.movementRemaining > 0 && !p.lostTacklezones) {
        const auto& myTeam = state.getTeamState(p.teamSide);
        int steps = carrierStallAwareSteps(state, p, myTeam);
        int targetX = endzoneX(p.teamSide);
        int targetY = p.position.y;
        if (targetY < 5) targetY++;
        else if (targetY > 9) targetY--;
        Position target{static_cast<int8_t>(targetX), static_cast<int8_t>(targetY)};
        movePlayerToward(state, macro.playerId, target, dice, result, steps,
                         Position{-1, -1}, pickupDodgeCap);
    }
    return result;
}

static MacroExpansionResult expandPass(GameState& state, const Macro& macro,
                                        DiceRollerBase& dice) {
    MacroExpansionResult result;

    std::vector<Action> actions;
    getAvailableActions(state, actions);

    // Try HAND_OFF first (safer), then PASS
    for (ActionType passType : {ActionType::HAND_OFF, ActionType::PASS}) {
        for (auto& a : actions) {
            if (a.type == passType && a.playerId == macro.playerId &&
                a.targetId == macro.targetId) {
                executeAndRecord(state, a, dice, result);
                return result;
            }
        }
    }
    return result;
}

// P268: bomba a hod spoluhráčem — cíl volí nabídka (offerBombAndTtmMacros), akce se provede přímo (rules_engine
// nabízí TTM jen po mřížce, takže hledat ji v seznamu by cíl měnilo). Legalitu hlídá resolver.
static MacroExpansionResult expandDirect(GameState& state, const Action& a, DiceRollerBase& dice) {
    MacroExpansionResult result;
    executeAndRecord(state, a, dice, result);
    return result;
}

static MacroExpansionResult expandFoul(GameState& state, const Macro& macro,
                                        DiceRollerBase& dice) {
    MacroExpansionResult result;

    std::vector<Action> actions;
    getAvailableActions(state, actions);

    for (auto& a : actions) {
        if (a.type == ActionType::FOUL && a.playerId == macro.playerId &&
            a.targetId == macro.targetId) {
            executeAndRecord(state, a, dice, result);
            return result;
        }
    }
    return result;
}

// ⭐⭐⭐ W-GFI (04.09.2026): pravdepodobnost, ze `gfiSquares` GFI hodu za
//   sebou VŠECHNY neuspeji -- tedy ze aktivace skonci turnoverem kvuli GFI.
//   ⛔ NENÍ to proste `1 - (1-p)^n` -- tymovy reroll (`TeamState::canUseReroll`,
//   team_state.h) je omezen na JEDEN ZA CELE KOLO, ne jeden na hod, a
//   `attemptRoll` (helpers.cpp) ho automaticky spotrebuje na PRVNI hod, ktery
//   ho potrebuje. Kdyz je pri vstupu do teto aktivace jeste volny, kryje jen
//   TEN prvni neuspech v cestě -- druhy GFI uz jede bez nej.
//   Odvozeni OBECNE pro N hodu s volnym rerollem, reroll kryje jen PRVNI
//   neuspech, at uz nastane na kterekoli pozici (08.09.2026, rozsireno
//   z puvodniho hardcoded N<=2 kvuli Sprintu -- viz nize):
//     P(uspech) = P(0 neuspechu) + P(prave 1 neuspech, reroll ho zachrani)
//               = s^N + N*p*s^(N-1)*s = s^N * (1 + N*p)
//   Prave 1 neuspech muze nastat na kterekoli z N pozici (N moznosti),
//   ostatnich N-1 hodu musi projit napoprve (s^(N-1)) a reroll na tom
//   jednom musi taky projit (dalsi s). Overeno zpetne na N=1 a N=2 proti
//   puvodnim rucne odvozenym vzorcum -- shoda presna (viz test).
//   ⭐ Ktery prehoz `rerollAvailable` znamena, urcuje volajici: odhad cesty
//   (`gfiSuccess`, pathfinder.cpp) sem od P395a (22.12.2026) posila Sure Feet
//   hrace (jeden prehoz za kolo = tentyz vzorec); tymovy prehoz se tam
//   nepocita. Volajici s tymovym prehozem (one_cage, W-GFI) Sure Feet
//   nepocitaji -- `attemptRoll` ho pouzije JAKO PRVNI a tymovy zustane volny
//   dele, takze vynechani jen NADHODNOCUJE riziko.
//   ⛔⛔ 08.09.2026: puvodni verze mela N natvrdo jen 1 nebo 2 ("volajici drzi
//   vstup v [0,2]"), s komentarem, ktery predpokladal, ze vic GFI poli v
//   jedne aktivaci nenastane. M14b (pathfinder.cpp) narazil na PROTIPRIKLAD:
//   hrac se Sprintem smi az 3 GFI pole (`maxGfiSquares`), a puvodni funkce
//   by pro N=3 spadla do vetve pro N=2 -- tedy CENILA TRETI POLE JAKO
//   ZDARMA. Obecny vzorec tohle opravuje bez zvlastniho pripadu.
double gfiSequenceFailProb(int gfiSquares, bool rerollAvailable, Weather weather) {
    if (gfiSquares <= 0) return 0.0;
    const double p = (gfiTarget(weather) - 1) / 6.0;   // pád na 1 (vánice 1-2), ř. 1701-1703, 1489-1491
    const double s = 1.0 - p;
    const double sn = std::pow(s, gfiSquares);
    if (!rerollAvailable) return 1.0 - sn;
    return 1.0 - sn * (1.0 + gfiSquares * p);
}

// ⭐ Kolik spoluhracu jeste ceka na aktivaci -- tyz vypocet jako u Q3-N
//   uteku (macro_actions.cpp, ~r. 990), tam overeny.
static int teammatesStillToAct(const GameState& state, int excludePlayerId,
                               TeamSide side) {
    int remaining = 0;
    state.forEachOnPitch(side, [&](const Player& mate) {
        if (mate.id != excludePlayerId && !mate.hasActed && mate.canAct()) ++remaining;
    });
    return remaining;
}

// Parametry chůze REPOSITION: rozpočet kroků, pole, kam nevstoupit, strop úhybu. P196 (15.10.2026):
// jediné místo pro rozbalení i pro nabídku (`repositionCanStart`). `count` = tikat čítače W-GFI
// (jen skutečné rozbalení).
// contact: P211e — přesun nevstoupí do cizí tacklezony jinde než na cíli (všichni hráči); P220 — agilní
// nekončí v kontaktu (ne u přesunů z plánovače klece, viz `Contact`).
struct RepositionWalk { int maxSteps; Position avoid; int dodgeCap; int localGfiAllowance; Contact contact; };
static RepositionWalk repositionWalk(const GameState& st, const Macro& macro, bool count) {
    // Candidate generation (getAvailableMacros) hands out REPOSITION targets
    // with no reach check at all (safety/screen spots are routinely 5-10+
    // squares away), but the walk here was hardcoded to maxSteps=4 -- any
    // player repositioning farther than 4 squares stopped short every single
    // turn, so defensive screens/safeties never actually formed
    // (research_fable_20260709 section 3b; same bug class as the PICKUP step
    // cap fix, 2899cd5). Cap at the player's real movement budget instead.
    // Deliberately NO +2 GFI headroom (unlike expandPickup): REPOSITION is
    // the only dice-free macro, and a failed GFI on a free repositioning
    // player is pure downside with no ball at stake. Exception (2026-08-04):
    // macro.gfiAllowance (0-2) opts a SPECIFIC walk into real GFI rolls --
    // set only by the cage-advance planner for the ball carrier in a tempo
    // emergency, where not arriving loses the drive anyway.
    // Loose ball: never step onto its square, not even as a waypoint --
    // the auto-pickup in move_handler.cpp would turn this dice-free macro
    // into a real gamble (item 11). Spocitano DRIV nez W-GFI gap nize,
    // protoze skutecna cesta (pathStepsToward) musi vedet o stejnem
    // vyhybani jako pozdejsi chuze -- jinak by se meril jiny problem, nez
    // jaky pak resi `nextStepToward`.
    Position avoid = st.ball.isHeld ? Position{-1, -1} : st.ball.position;
    // ⭐⭐⭐ W-GFI rameno (04.09.2026, default OFF, setRepositionGfiArm):
    //   misto pausalniho zakazu se rozhoduje POCITANOU cenou -- tyz tvar
    //   jako Q3-N. `gap` = kolik GFI poli by zavrelo mezeru mezi hracem a
    //   cilem (0-2, dal GFI nepomuze -- viz `+ std::clamp(...,0,2)` nize).
    //   ⛔ Cena NENI "telo na zemi" -- selhany GFI je VZDY turnover
    //   (move_handler.cpp:216), tedy stoji VSECHNY zbyvajici aktivace tymu.
    //
    //   ⛔⛔⛔ 09.09.2026: `need` byla PRIMA vzdalenost (`distanceTo`), ne
    //   skutecna cesta kolem prekazek. Mereno (`ab_wgfi_20260909_probe/`,
    //   80 paru): 98,5 % "zbytku" (ani dosel, ani turnover) bylo LIMIT --
    //   hrac dostal presne tolik kroku navic, kolik by stacilo vzdusnou
    //   carou, a skutecna cesta byla delsi. `pathStepsToward` uz tu
    //   informaci ma (stejna BFS, kterou pak pouzije `nextStepToward`) --
    //   staci se ji zeptat MISTO distanceTo.
    int localGfiAllowance = 0;
    {
        const Player& mover = st.getPlayer(macro.playerId);
        // ⛔⛔⛔ 09.09.2026 (nalezeno pri kontrole dopadu nasazeni): `macro.
        //   gfiAllowance` NESTACI k rozliseni -- cage-advance nastavuje
        //   gfiAllowance JEN na tom jednom rohu, ktery GFI dostane; ostatni
        //   rohy (deliberately BEZ GFI, at zustanou "open") maji gfiAllowance
        //   == 0 uplne stejne jako obycejne volne makro, ktere o GFI jeste
        //   nikdo nerozhodl. W-GFI by na ne PŘIDALO vlastni GFI navrch a
        //   rozbilo by cage-advance invariant "nejvyš JEDEN roh"
        //   (`GfiAllowanceAtMostOneCornerRestOpen`,
        //   `CageIsBuiltFromScratchAtCarrierDestination` to chytily hned).
        //   ⇒ `cageManaged` je explicitni znacka "o GFI uz nekdo rozhodl",
        //   nezavisla na tom, jestli to rozhodnuti bylo 0 nebo vic.
        if (!macro.cageManaged && macro.targetPos != mover.position) {
            // Rozpocet pro mereni: pohyb + max mozne GFI (2) -- staci na to,
            // aby se poznalo "dosahne s GFI" od "nedosahne, ani kdyby melo
            // vsechny 2 pole". Presahuje-li hrac Sprintem 2 (smi 3), gap se
            // stejne klampuje na 2 nize -- teto meritce na tom nezalezi.
            const int probeBudget = static_cast<int>(mover.movementRemaining) + 2;
            const int need = pathStepsToward(st, mover, macro.targetPos,
                                             probeBudget, avoid);
            // need < 0: cil neni dosazitelny ani s max GFI -- GFI by tu byl
            // cisty risk bez zisku (dice se hodi, i kdyz cesta nikam nevede),
            // takze se NEPOVOLUJE vubec (gap zustava 0).
            const int gap = (need < 0) ? 0
                : std::clamp(need - static_cast<int>(mover.movementRemaining), 0, 2);
            if (gap > 0) {
                if (count) ++g_repositionGfiOpportunity;
                // ⛔⛔⛔ 09.09.2026 (uzivatel: "riskantni dodge se ma taky
                //   vyhodnotit a kdyztak neprovest"): PUVODNE tu stalo
                //   `gfiSequenceFailProb(gap, ...)` -- cenilo JEN GFI. Zmereno
                //   (`ab_wgfi_20260909_probe_v2/`): z turnoveru granted-GFI
                //   pokusu bylo DODGE 70,9 %, GFI jen 29,1 % -- cesta k cili
                //   casto vede pres tacklezonu a rameno tohle riziko vubec
                //   necenilo. `pathFailProb` cini CELKOVE riziko cesty
                //   (dodge + GFI dohromady), stejnym rozpoctem jako `need`
                //   vyse -- takze pFail*zbyvajici < 1 ted skutecne odpovida
                //   celkove cene, ne jen jejimu GFI kouskem.
                const int remaining = teammatesStillToAct(st, mover.id, mover.teamSide);
                const bool grant = p395aDecide(4, mover, [&] {   // P395a měřidlo: místo 4
                    const double pFail = pathFailProb(st, mover, macro.targetPos, probeBudget, avoid);
                    return pFail >= 0.0 && pFail * remaining < 1.0;
                });
                if (grant) {
                    localGfiAllowance = gap;
                    if (count) ++g_repositionGfiGranted;
                } else {
                    if (count) ++g_repositionGfiTooRisky;
                }
            }
        }
    }
    int maxSteps = st.getPlayer(macro.playerId).movementRemaining
                   + std::clamp(std::max(macro.gfiAllowance, localGfiAllowance), 0, 2);
    // Pojistka (21.08.): vstávací makro má cíl == vlastní pole hráče. Kdyby na
    // něm ležel volný míč, `avoid` by tu JEDINOU akci vetoval, expanze by
    // vrátila prázdno a MacroMCTSPolicy z toho udělá END_TURN -- tedy zahodí
    // zbytek kola CELÉHO týmu. Vstáváním se na pole nevstupuje, jen se na něm
    // hráč zvedá, takže tu žádný pickup hrozit nemůže.
    if (macro.targetPos == st.getPlayer(macro.playerId).position) {
        avoid = Position{-1, -1};
    }
    // P149: přesun nikdy přes úhyb na 4+ a horší (výjimky v dodgeCapFor). „Jde o míč“ =
    // přesouvá se sám nosič, nebo cíl sousedí s míčem / jeho nosičem.
    const bool aboutTheBall = st.ball.isOnPitch() &&
        ((st.ball.isHeld && st.ball.carrierId == macro.playerId) ||
         macro.targetPos.distanceTo(st.ball.position) <= 1);
    return {maxSteps, avoid, dodgeCapFor(st, st.getPlayer(macro.playerId), aboutTheBall), localGfiAllowance,
            macro.cageManaged ? Contact::EnRoute : Contact::EnRouteAgileEnd};
}

static bool repositionCanStart(const GameState& state, const Macro& macro) {
    const RepositionWalk w = repositionWalk(state, macro, /*count=*/false);
    return walkCanStart(state, state.getPlayer(macro.playerId), macro.targetPos, w.maxSteps, w.avoid, w.dodgeCap,
                        w.contact);
}

bool endOfTurnEscape(const GameState& state, Macro& out) {
    if (state.phase != GamePhase::PLAY) return false;
    bool found = false;
    state.forEachOnPitch(state.activeTeam, [&](const Player& p) {
        if (found || !isFreeToAct(p) || (state.ball.isHeld && state.ball.carrierId == p.id)) return;
        if (countTacklezones(state, p.position, p.teamSide) == 0) return;   // jen v kontaktu
        // Review 16.10.: hráč vedle našeho nosiče je roh klece — neutíká, jinak klec na konci tahu
        // sám rozebere (u elfů je agilní každý: AG4). Dřív se vyřazoval jen nosič.
        if (state.ball.isHeld && state.ball.carrierId > 0) {
            const Player& c = state.getPlayer(state.ball.carrierId);
            if (c.teamSide == p.teamSide && c.position.distanceTo(p.position) == 1) return;
            // Uživatel 16.10.2026: od nosiče neutíká ani v obraně — kdo značí soupeřova nosiče,
            // zůstává (nosič pak musí uhýbat).
            if (c.teamSide != p.teamSide && c.state == PlayerState::STANDING &&
                c.position.distanceTo(p.position) == 1) return;
        }
        const Position esc = agileEscapeSquare(state, p);
        if (esc.x < 0) return;
        const Macro m{MacroType::REPOSITION, p.id, -1, esc};
        if (!repositionCanStart(state, m)) return;   // táž chůze jako rozbalení (úhyb 4+ ne, P149)
        out = m;
        found = true;
    });
    return found;
}

static MacroExpansionResult expandReposition(GameState& state, const Macro& macro,
                                              DiceRollerBase& dice) {
    MacroExpansionResult result;
    // Review 16.10.: ohlásit jen, je-li týmový blitz ještě volný — makro mohlo vzniknout dřív, než ho
    // spotřebovalo jiné (druhý Wild Animal ve frontě klece, zastaralé makro při replayToNode);
    // executeAction legalitu neověřuje, takže dřív šly dva blitzy v jednom tahu.
    if (macro.declareBlitz && !state.getTeamState(state.activeTeam).blitzUsedThisTurn) {
        // P156: napřed ohlásit blitz bez cíle (Wild Animal s +2). Neprošel-li hod, akce propadla.
        const Action declare{ActionType::BLITZ, macro.playerId, -1, state.getPlayer(macro.playerId).position};
        if (executeAndRecord(state, declare, dice, result)) return result;
        if (state.getPlayer(macro.playerId).hasActed) return result;
    }
    const RepositionWalk walk = repositionWalk(state, macro, /*count=*/true);
    const int localGfiAllowance = walk.localGfiAllowance;
    // ⭐⭐ Q3 MERIDLO (03.09.): rozliseni se dela PRED chuzi -- potom uz hrac
    //   lezici neni. „Vstat a zustat" ma cil == vlastni pole (viz vyse),
    //   „vstat a odejit" cokoli jineho.
    const Player& q3p = state.getPlayer(macro.playerId);
    const bool q3WasProne = (q3p.state == PlayerState::PRONE);
    const bool q3Leaving  = (macro.targetPos != q3p.position);
    if (q3WasProne) { if (q3Leaving) ++g_q3EscTried; else ++g_q3StayTried; }

    // ⛔⛔ 03.09.: PRVNI VERZE BYLA SPATNE. `takeMoveTurnoverCause` vraci
    //   NAAKUMULOVANY soucet od posledniho cteni, ne prispevek tohohle makra.
    //   Cetl jsem ho jen PO chuzi a cely soucet pripsal uteku => sectly se
    //   turnovery z celeho behu, opakovane (DODGE 2 617 490 z 3 001 uteku).
    //   Prozradil to sloupec „jine", ktery vysel ZAPORNY.
    //   ⇒ Musi se cist PRED i PO a brat ROZDIL. Cteni hodnoty vraci zpatky,
    //     aby souhrnny radek zustal netknuty.
    long q3Before[3] = {0,0,0};
    if (q3WasProne && q3Leaving) {
        takeMoveTurnoverCause(q3Before);
        addBackMoveTurnoverCause(q3Before);
    }

    // ⭐ POTVRZENO 09.09.2026 (4 páry, 9 911/10 061 = 98,5 % zbytku je LIMIT):
    //   jestli ZBYTEK (ani dosel, ani turnover) je LIMIT (dosel pohyb -- gap
    //   pocitany z prime vzdalenosti nestaci na skutecnou cestu) nebo neco
    //   jineho (NENASEL apod. -- genuinne zablokovany cil). Ctou se holе
    //   thread_local citace primo (bez resetu), takze normalni beh harnessu
    //   (takeMoveWalkBailout) neni nijak dotcen.
    const long mwLimitBefore = g_mwLimit, mwNoStepBefore = g_mwNoStep;
    // ⭐ Uživatel 09.09.: „26 % turnover je dost — je to GFI nebo dodge?"
    //   Stejny vzor jako Q3 (cist PRED i PO, brat rozdil -- viz komentar
    //   vyse) -- BFS cesta muze projit tacklezonou (dodge), ne jen hodit
    //   GFI za hranici MA, takze se to neda uhodnout, musi se zmerit.
    long gfiTOBefore[3] = {0,0,0};
    if (localGfiAllowance > 0) {
        takeMoveTurnoverCause(gfiTOBefore);
        addBackMoveTurnoverCause(gfiTOBefore);
    }

    movePlayerToward(state, macro.playerId, macro.targetPos, dice, result,
                     walk.maxSteps, walk.avoid, walk.dodgeCap, walk.contact);

    // 09.09.2026: mechanismova metrika W-GFI -- jen z pripadu, kdy arm GFI
    // skutecne POVOLIL (ne kdy jen mel prilezitost), zjisti se, jestli krok
    // navic dovedl hrace na cil, nebo skoncil turnoverem (GFI padlo).
    if (localGfiAllowance > 0) {
        if (result.turnover) {
            ++g_repositionGfiTurnover;
            long gfiTOAfter[3];
            takeMoveTurnoverCause(gfiTOAfter);
            addBackMoveTurnoverCause(gfiTOAfter);   // souhrnny radek zustava netknuty
            if (gfiTOAfter[0] > gfiTOBefore[0]) ++g_repositionGfiTurnoverDodge;
            else if (gfiTOAfter[1] > gfiTOBefore[1]) ++g_repositionGfiTurnoverGfi;
            else ++g_repositionGfiTurnoverOther;
        }
        else if (state.getPlayer(macro.playerId).position == macro.targetPos)
            ++g_repositionGfiReached;
        else {
            if (g_mwLimit > mwLimitBefore) ++g_repositionGfiZbytekLimit;
            else if (g_mwNoStep > mwNoStepBefore) ++g_repositionGfiZbytekNoStep;
            else ++g_repositionGfiZbytekOther;
        }
    }

    if (q3WasProne && result.turnover) {
        if (q3Leaving) {
            ++g_q3EscTurnover;
            long q3After[3];
            takeMoveTurnoverCause(q3After);
            addBackMoveTurnoverCause(q3After);   // souhrnny radek zustava netknuty
            g_q3EscDodge += (q3After[0] - q3Before[0]);
            g_q3EscGfi   += (q3After[1] - q3Before[1]);
        } else ++g_q3StayTurnover;
    }
    return result;
}

static MacroExpansionResult expandEndTurn(GameState& state, const Macro& /*macro*/,
                                           DiceRollerBase& dice) {
    MacroExpansionResult result;
    Action endTurn{ActionType::END_TURN, -1, -1, {-1, -1}};
    executeAndRecord(state, endTurn, dice, result);
    return result;
}

static MacroExpansionResult expandHandOffScore(GameState& state, const Macro& macro,
                                                DiceRollerBase& dice) {
    MacroExpansionResult result;
    int carrierId = macro.playerId;
    int receiverId = macro.targetId;
    if (carrierId <= 0 || receiverId <= 0) return result;

    const Player& receiver = state.getPlayer(receiverId);
    if (!receiver.isOnPitch()) return result;

    // Step 1: Move carrier adjacent to receiver (if not already adjacent)
    {
        const Player& carrier = state.getPlayer(carrierId);
        if (!carrier.isOnPitch() || !carrier.canAct()) return result;
        int dist = carrier.position.distanceTo(receiver.position);
        // P180: řadič klece nese pole předávky, podle kterého šanci spočítal — jít TAM
        // (stejná vada jako dřív u SCORE: rozhodnuto podle jedné cesty, hráno jinou).
        const bool viaGiven = macro.viaPos.isOnPitch() && macro.viaPos.distanceTo(receiver.position) == 1;
        // P213 útěk (cíl příjemce mimo zónu): řadič počítal doběh nosiče i s GFI; P180 (TD) bez GFI.
        const bool escape = macro.targetPos.isOnPitch() && macro.targetPos.x != endzoneX(carrier.teamSide) &&
                            extraFeatureOn(kP213EscapeRolls);
        if (viaGiven && carrier.position != macro.viaPos) {
            movePlayerToward(state, carrierId, macro.viaPos, dice, result,
                             carrier.movementRemaining + (escape ? maxGfiSquares(carrier) : 0));
            if (result.turnover) return result;
        } else if (!viaGiven && dist > 1) {
            movePlayerToward(state, carrierId, receiver.position, dice, result,
                             carrier.movementRemaining);
            if (result.turnover) return result;
        }
    }

    // Step 2: Execute HAND_OFF
    {
        std::vector<Action> actions;
        getAvailableActions(state, actions);
        bool executed = false;
        for (auto& a : actions) {
            if (a.type == ActionType::HAND_OFF && a.playerId == carrierId &&
                a.targetId == receiverId) {
                if (executeAndRecord(state, a, dice, result)) return result;
                executed = true;
                break;
            }
        }
        if (!executed) return result;
    }

    // Step 3: Move receiver to score
    if (!state.ball.isHeld || state.ball.carrierId != receiverId) return result;
    const Player& newCarrier = state.getPlayer(receiverId);
    if (!newCarrier.isOnPitch() || !newCarrier.canAct()) return result;

    int targetX = endzoneX(newCarrier.teamSide);
    Position target{static_cast<int8_t>(targetX), newCarrier.position.y};
    if (macro.targetPos.isOnPitch() && macro.targetPos.x == targetX) target = macro.targetPos;   // P180
    // P213 (16.10.2026): předávka kvůli bezpečí míče — cíl příjemce není zóna, ale bezpečné pole,
    // na které řadič klece spočítal doběh (17.10.: i s GFI a úhybem do 3+ — „i útěk může obsahovat GFI“).
    if (macro.targetPos.isOnPitch() && macro.targetPos.x != targetX) {
        movePlayerToward(state, receiverId, macro.targetPos, dice, result,
                         newCarrier.movementRemaining + (extraFeatureOn(kP213EscapeRolls) ? maxGfiSquares(newCarrier) : 0));
        return result;
    }
    movePlayerToward(state, receiverId, target, dice, result, 14);
    return result;
}

static MacroExpansionResult expandPassScore(GameState& state, const Macro& macro,
                                             DiceRollerBase& dice) {
    MacroExpansionResult result;
    int carrierId = macro.playerId;
    int receiverId = macro.targetId;
    if (carrierId <= 0 || receiverId <= 0) return result;

    // Step 1: Pass to receiver
    std::vector<Action> actions;
    getAvailableActions(state, actions);

    bool passed = false;
    for (auto& a : actions) {
        if (a.type == ActionType::PASS && a.playerId == carrierId &&
            a.targetId == receiverId) {
            if (executeAndRecord(state, a, dice, result)) return result;
            passed = true;
            break;
        }
    }
    if (!passed) return result;

    // Step 2: Move receiver to endzone (if catch succeeded)
    if (!state.ball.isHeld || state.ball.carrierId != receiverId) return result;
    const Player& rcv = state.getPlayer(receiverId);
    if (!rcv.isOnPitch() || rcv.lostTacklezones) return result;

    int targetX = endzoneX(rcv.teamSide);
    Position target{static_cast<int8_t>(targetX), rcv.position.y};
    movePlayerToward(state, receiverId, target, dice, result, 14);
    return result;
}

static MacroExpansionResult expandChainScore(GameState& state, const Macro& macro,
                                              DiceRollerBase& dice) {
    MacroExpansionResult result;
    int carrierId = macro.playerId;
    int relayId   = macro.targetId;
    int scorerId  = macro.thirdId;
    if (carrierId <= 0 || relayId <= 0 || scorerId <= 0) return result;

    // Step 1: Pass to relay
    std::vector<Action> actions;
    getAvailableActions(state, actions);
    bool passed = false;
    for (auto& a : actions) {
        if (a.type == ActionType::PASS && a.playerId == carrierId &&
            a.targetId == relayId) {
            if (executeAndRecord(state, a, dice, result)) return result;
            passed = true;
            break;
        }
    }
    if (!passed) return result;
    if (!state.ball.isHeld || state.ball.carrierId != relayId) return result;

    // Step 2: Relay moves adjacent to scorer and hand-offs
    const Player& relay = state.getPlayer(relayId);
    if (!relay.isOnPitch() || !relay.canAct()) return result;

    const Player& scorer = state.getPlayer(scorerId);
    if (!scorer.isOnPitch()) return result;

    // Move relay adjacent to scorer
    if (relay.position.distanceTo(scorer.position) > 1) {
        movePlayerToward(state, relayId, scorer.position, dice, result, relay.movementRemaining);
        if (result.turnover) return result;
    }

    // Hand-off to scorer
    actions.clear();
    getAvailableActions(state, actions);
    for (auto& a : actions) {
        if (a.type == ActionType::HAND_OFF && a.playerId == relayId &&
            a.targetId == scorerId) {
            if (executeAndRecord(state, a, dice, result)) return result;
            break;
        }
    }
    if (!state.ball.isHeld || state.ball.carrierId != scorerId) return result;

    // Step 3: Scorer moves to endzone
    const Player& sc = state.getPlayer(scorerId);
    if (!sc.isOnPitch() || !sc.canAct()) return result;
    int targetX = endzoneX(sc.teamSide);
    Position target{static_cast<int8_t>(targetX), sc.position.y};
    movePlayerToward(state, scorerId, target, dice, result, 14);
    return result;
}

MacroExpansionResult greedyExpandMacro(GameState& state, const Macro& macro,
                                       DiceRollerBase& dice) {
    // P79/P93: makro je ohlaseni akce. Executory nize (movePlayerToward, plany
    // s nosicem) koncí, jakmile hrac nema zony -- tim hlidaji NEUSPECH kontroly
    // big guye behem makra. Hrac, kteremu zony chybi uz z minula, by se k hodu
    // jinak nikdy nedostal.
    // OPRAVENO 7. 12. 2026 (R11, ASan stack-buffer-overflow v riskWeightedDijkstra) — dřív se makro rozbalilo
    //   i pro hráče mimo hřiště: `replayToNode` přehrává větev hledání s novými kostkami a dřívější makro větve
    //   mohlo hráče vyřadit (KO, zranění, dav); hledání cesty pak startovalo z (-1,-1) a zapisovalo mimo pole.
    //   Hráč mimo hřiště akci nemá (dřív to hlídal jen SCORE).
    if (macro.playerId > 0 && !state.getPlayer(macro.playerId).position.isOnPitch()) return {};
    if (macro.playerId > 0) state.getPlayer(macro.playerId).regainTacklezonesAtActionStart();
    switch (macro.type) {
        case MacroType::SCORE:       return expandScore(state, macro, dice);
        case MacroType::ADVANCE:     return expandAdvance(state, macro, dice);
        case MacroType::BLITZ:       return expandBlitz(state, macro, dice);
        case MacroType::BLOCK:       return expandBlock(state, macro, dice);
        case MacroType::PICKUP:      return expandPickup(state, macro, dice);
        case MacroType::PASS_ACTION: return expandPass(state, macro, dice);
        case MacroType::FOUL:        return expandFoul(state, macro, dice);
        case MacroType::REPOSITION:  return expandReposition(state, macro, dice);
        case MacroType::END_TURN:    return expandEndTurn(state, macro, dice);
        case MacroType::BLITZ_AND_SCORE: return expandBlitzAndScore(state, macro, dice);
        case MacroType::HAND_OFF_SCORE:  return expandHandOffScore(state, macro, dice);
        case MacroType::PASS_SCORE:      return expandPassScore(state, macro, dice);
        case MacroType::CHAIN_SCORE:     return expandChainScore(state, macro, dice);
        case MacroType::BOMB:            return expandDirect(state, {ActionType::BOMB_THROW, macro.playerId, -1, macro.targetPos}, dice);
        case MacroType::THROW_TEAM_MATE: return expandDirect(state, {ActionType::THROW_TEAM_MATE, macro.playerId,
                                                                     macro.targetId, macro.targetPos}, dice);
        default:                     return {};
    }
}

// --- Macro Feature Extraction ---

void extractMacroFeatures(const GameState& state, const Macro& macro, float* out) {
    for (int i = 0; i < NUM_ACTION_FEATURES; ++i) out[i] = 0.0f;

    int typeIdx = static_cast<int>(macro.type);

    // [0-9] one-hot macro type (BLITZ_AND_SCORE shares BLITZ slot, HAND_OFF_SCORE shares SCORE slot)
    if (macro.type == MacroType::BLITZ_AND_SCORE) {
        out[static_cast<int>(MacroType::BLITZ)] = 1.0f;
    } else if (macro.type == MacroType::BOMB) {                 // P268: sráží jako blok
        out[static_cast<int>(MacroType::BLOCK)] = 1.0f;
    } else if (macro.type == MacroType::THROW_TEAM_MATE) {      // P268: hod
        out[static_cast<int>(MacroType::PASS_ACTION)] = 1.0f;
    } else if (macro.type == MacroType::HAND_OFF_SCORE ||
               macro.type == MacroType::PASS_SCORE ||
               macro.type == MacroType::CHAIN_SCORE) {
        out[static_cast<int>(MacroType::SCORE)] = 1.0f;
    } else if (typeIdx >= 0 && typeIdx < 10) {
        out[typeIdx] = 1.0f;
    }

    TeamSide mySide = state.activeTeam;

    // [10] scoring_potential
    if (macro.type == MacroType::SCORE || macro.type == MacroType::BLITZ_AND_SCORE ||
        macro.type == MacroType::HAND_OFF_SCORE ||
        macro.type == MacroType::PASS_SCORE ||
        macro.type == MacroType::CHAIN_SCORE) {
        out[10] = 1.0f;
    } else if (macro.type == MacroType::ADVANCE && macro.playerId > 0) {
        const Player& p = state.getPlayer(macro.playerId);
        if (p.isOnPitch()) {
            int dist = distToEndzone(p.position, mySide);
            int ma = p.movementRemaining + maxGfiSquares(p);
            out[10] = std::min(1.0f, static_cast<float>(ma) / static_cast<float>(std::max(dist, 1)));
        }
    }

    // [11] block_dice_quality
    if ((macro.type == MacroType::BLOCK || macro.type == MacroType::BLITZ ||
         macro.type == MacroType::BLITZ_AND_SCORE) &&
        macro.targetId > 0 && macro.playerId > 0) {
        const Player& att = state.getPlayer(macro.playerId);
        const Player& def = state.getPlayer(macro.targetId);
        if (att.isOnPitch() && def.isOnPitch()) {
            // P389: blitz z pole dopadu (nedojde ⇒ nejhorší, −3: blitz tam nebije, je to propadlá akce — kontrola L2).
            //   BLITZ_AND_SCORE: `playerId` je nosič, blitzuje jiný (`pickBasBlitzer`, týž výběr jako rozbalení);
            //   nikdo ⇒ −3. Dřív blok nosiče z jeho pole.
            int dice = kBlitzUnreachable;
            if (macro.type == MacroType::BLOCK) {
                dice = getBlockDiceCount(state, att, def, false, false);
            } else if (macro.type == MacroType::BLITZ) {
                dice = blitzDiceFromLanding(state, att, def);
            } else {
                std::vector<Action> acts;
                getAvailableActions(state, acts);
                Action bas{};
                if (pickBasBlitzer(state, macro, acts, bas))
                    dice = blitzDiceFromLanding(state, state.getPlayer(bas.playerId), def);
            }
            if (dice == kBlitzUnreachable) dice = -3;
            out[11] = static_cast<float>(dice) / 3.0f;
        }
    } else if (macro.type == MacroType::BLITZ && macro.targetId > 0 && macro.playerId <= 0) {
        // Blitz with unspecified blitzer — estimate based on target
        out[11] = 0.3f; // default moderate quality
    }

    // [12] player_strength / 7
    if (macro.playerId > 0) {
        const Player& p = state.getPlayer(macro.playerId);
        out[12] = p.stats.strength / 7.0f;
    }

    // [13] risk_level (probability of failure estimate)
    switch (macro.type) {
        case MacroType::END_TURN:
            out[13] = 0.0f; // no risk
            break;
        case MacroType::BLOCK:
            out[13] = 0.15f; // low risk for favorable block
            break;
        case MacroType::BLITZ:
            out[13] = 0.25f; // moderate (movement + block)
            break;
        case MacroType::BLITZ_AND_SCORE:
            out[13] = 0.35f; // higher risk (blitz + movement to score)
            break;
        case MacroType::SCORE:
            // Risk depends on distance (GFIs)
            if (macro.playerId > 0) {
                const Player& p = state.getPlayer(macro.playerId);
                if (p.isOnPitch()) {
                    int dist = distToEndzone(p.position, mySide);
                    // OPRAVENO 26.10.2026 — bylo `dist - MA` i se záporným MA (po GFI), takže GFI vycházelo o
                    // jedno navíc za každou už použitou; při MA ≤ 0 je každé další pole právě jedna GFI.
                    int gfis = std::max(0, dist - std::max(0, static_cast<int>(p.movementRemaining)));
                    out[13] = static_cast<float>(gfis) * 0.17f; // ~1/6 per GFI
                }
            }
            break;
        case MacroType::PICKUP:
            out[13] = 0.33f; // pickup roll
            break;
        case MacroType::PASS_ACTION:
            out[13] = 0.4f; // catch + interception risk
            break;
        case MacroType::PASS_SCORE:
            out[13] = 0.40f; // pass accuracy + catch + interception risk
            break;
        case MacroType::CHAIN_SCORE:
            out[13] = 0.55f; // pass + catch + hand-off + catch — highest risk
            break;
        case MacroType::FOUL:
            out[13] = 0.08f; // ejection risk
            break;
        case MacroType::BOMB:
            out[13] = 0.17f; // P268: fumble 1/6 ⇒ výbuch u házeče
            break;
        case MacroType::THROW_TEAM_MATE:
            out[13] = 0.5f;  // P268: hod −1 + přistání nosiče, pád = turnover
            break;
        default:
            out[13] = 0.1f;
            break;
    }

    // [14] positional_gain
    if (macro.type == MacroType::SCORE || macro.type == MacroType::BLITZ_AND_SCORE ||
        macro.type == MacroType::HAND_OFF_SCORE ||
        macro.type == MacroType::PASS_SCORE ||
        macro.type == MacroType::CHAIN_SCORE) {
        out[14] = 1.0f;
    } else if (macro.type == MacroType::ADVANCE && macro.playerId > 0) {
        const Player& p = state.getPlayer(macro.playerId);
        if (p.isOnPitch()) {
            int steps = std::max(1, p.movementRemaining / 2);
            out[14] = std::min(1.0f, static_cast<float>(steps) / 6.0f);
        }
    } else if (macro.type == MacroType::REPOSITION) {
        out[14] = 0.3f;
    }
}


int riskTier(double pFail) {
    if (pFail <= 1.0 / 6.0 + 1e-9) return 0;
    if (pFail <= 1.0 / 3.0 + 1e-9) return 1;
    return 2;
}

// ⭐ P159 (17.10.2026, uživatel: „vše musí jít vyhodnotit hned - pravděpodobnost risku“): pravděpodobnost,
//   že akce skončí turnoverem, SPOČÍTANÁ z hodů — žádné zkušební hry. Hody v jedné akci se skládají
//   („pokud potřebuju dodge i GFI počítám celou náročnost“). Zvednutí míče se NEPOČÍTÁ (uživatel:
//   „zvednutí míče je zvlášť - i Khemri musí zkusit zvednout míč a jít s ním do TD zóny“), jen cesta k němu.
//   −1 = akce, které se odklad netýká (skórování, klec, přihrávka, faul, postup nosiče) nebo cesta nevede.
bool blitzOpensPathWithBallSafe(const GameState& state, const Macro& blitz) {
    if (blitz.type != MacroType::BLITZ || blitz.targetId <= 0) return false;
    const TeamSide me = state.activeTeam;
    // (1) míč v bezpečí: drží ho náš hráč a žádný soupeř na něj nedosáhne
    if (!state.ball.isHeld || state.ball.carrierId <= 0) return false;
    const Player& carrier = state.getPlayer(state.ball.carrierId);
    if (carrier.teamSide != me || anyOpponentReaches(state, me, carrier.position)) return false;
    // (3) stupeň rizika 1
    const double risk = macroDirectRisk(state, blitz);
    if (risk < 0.0 || riskTier(risk) != 1) return false;
    const Player& target = state.getPlayer(blitz.targetId);
    if (target.state != PlayerState::STANDING || !target.isOnPitch()) return false;
    std::vector<Action> actions;
    getAvailableActions(state, actions);
    Action a{};
    if (!pickBlitzer(state, blitz, actions, a, /*count=*/false)) return false;
    // (2) cíl ležící = bez tackle zóny: jiný náš hráč, který ještě nehrál, stojí v zóně JEN tohoto cíle
    //     ⇒ po sražení odejde bez úhybu (zeď: ogr srazí jejího hráče a linemani projdou)
    for (const Player& p : state.players) {
        if (p.teamSide != me || p.id == a.playerId || p.state != PlayerState::STANDING || !p.isOnPitch()) continue;
        if (p.hasActed || p.hasMoved) continue;
        if (countTacklezones(state, p.position, me) > 0 && countTacklezones(state, p.position, me, target.id) == 0)
            return true;
    }
    return false;
}

static bool carrierBlitzer(const GameState& state, const Player*& carrier, Action& a) {
    if (!state.ball.isHeld || state.ball.carrierId <= 0) return false;
    carrier = &state.getPlayer(state.ball.carrierId);
    if (carrier->teamSide == state.activeTeam || !carrier->isOnPitch()) return false;
    std::vector<Action> actions;
    getAvailableActions(state, actions);
    const Macro cm{MacroType::BLITZ, -1, carrier->id, {-1, -1}};
    return pickBlitzer(state, cm, actions, a, /*count=*/false);
}

void carrierBlitzReserve(const GameState& state, std::vector<int>& out) {
    out.clear();
    const Player* c = nullptr;
    Action a;
    if (!carrierBlitzer(state, c, a)) return;
    std::vector<std::pair<int, int>> cand;   // (vzdálenost k nosiči, id)
    state.forEachOnPitch(state.activeTeam, [&](const Player& p) {
        if (p.id == a.playerId || p.hasActed || !p.canAct() || p.state != PlayerState::STANDING) return;
        cand.push_back({p.position.distanceTo(c->position), p.id});
    });
    std::sort(cand.begin(), cand.end());
    for (size_t i = 0; i < cand.size() && i < 3; ++i) out.push_back(cand[i].second);   // zvedač + 2 na zeď (A18)
}

bool carrierBlitzOdds(const GameState& state, double& fail, double& success) {
    const Player* c = nullptr;
    Action a;
    if (!carrierBlitzer(state, c, a)) return false;
    const BlitzOdds o = estimateBlitzOdds(state, state.getPlayer(a.playerId), *c, /*count=*/false);
    fail = o.fail; success = o.success;
    return true;
}

EdgeExposure edgeSurfExposure(const GameState& state, TeamSide side) {
    EdgeExposure e;
    state.forEachOnPitch(side, [&](const Player& p) {
        if (p.state != PlayerState::STANDING) return;
        const Position q = p.position;
        if (q.x > 0 && q.x < Position::PITCH_WIDTH - 1 && q.y > 0 && q.y < Position::PITCH_HEIGHT - 1) return;
        const bool carrier = state.ball.isHeld && state.ball.carrierId == p.id;
        ++e.onEdge;
        if (carrier) e.carrierOnEdge = true;
        bool hit = false;
        state.forEachOnPitch(opponent(side), [&](const Player& o) {
            Position from;
            if (!hit && o.state == PlayerState::STANDING && blitzSurfLanding(state, o, p, from)) hit = true;
        });
        if (hit) {
            ++e.exposed;
            if (carrier) e.carrierExposed = true;
            if (p.hasMoved) ++e.exposedMoved;
            else if (p.hasActed) ++e.exposedActedStill;
            else if (countTacklezones(state, q, side) > 0) ++e.exposedIdleMarked;
            else ++e.exposedIdleFree;
        }
    });
    return e;
}

double blitzKnockOddsForTest(const GameState& state, const Player& blitzer, const Player& target) {
    return estimateBlitzOdds(state, blitzer, target, /*count=*/false).success;
}

double macroDirectRisk(const GameState& state, const Macro& m) {
    switch (m.type) {
        case MacroType::BLITZ: {
            std::vector<Action> actions;
            getAvailableActions(state, actions);
            Action a{};
            if (m.targetId <= 0 || !pickBlitzer(state, m, actions, a, /*count=*/false)) return -1.0;
            return estimateBlitzOdds(state, state.getPlayer(a.playerId), state.getPlayer(m.targetId),
                                     /*count=*/false).fail;
        }
        case MacroType::BLOCK: {
            if (m.playerId <= 0 || m.targetId <= 0) return -1.0;
            const Player& att = state.getPlayer(m.playerId);
            const Player& def = state.getPlayer(m.targetId);
            // SSOT 5.11.2026: rozhodnutí obránce o Wrestle jako resolver (OPRAVENO — dřív zastaralá podmínka, viz estimateBlitzOdds).
            const bool defWrestle = defenderWouldWrestle(att, def, /*isBlitz=*/false);
            const double blockFail = estimateBlockFailChance(getBlockDiceCount(state, att, def, false, false),
                                                             att.hasSkill(SkillName::Block), defWrestle);
            // P304 bod 2: z lehu napřed Jump Up (AG +2); neúspěch akci jen promarní, turnover to není (ř. 8203-8204)
            //   ⇒ k turnoveru dojde jen po úspěšném hodu. Promarněnou akci oceňuje hledání hodem kostek při rozbalení.
            if (att.state == PlayerState::PRONE) return (7.0 - jumpUpBlockTarget(att)) / 6.0 * blockFail;
            return blockFail;
        }
        case MacroType::REPOSITION: {
            if (m.playerId <= 0) return -1.0;
            const Player& p = state.getPlayer(m.playerId);
            if (m.targetPos == p.position) return 0.0;
            const RepositionWalk walk = repositionWalk(state, m, /*count=*/false);
            return pathFailProb(state, p, m.targetPos, walk.maxSteps, walk.avoid);
        }
        case MacroType::PICKUP: {
            if (m.playerId <= 0) return -1.0;
            const Player& p = state.getPlayer(m.playerId);
            if (m.targetPos == p.position) return 0.0;
            return pathFailProb(state, p, m.targetPos, pickupWalk(state, p).maxSteps, Position{-1, -1});
        }
        default:
            return -1.0;
    }
}

} // namespace bb
