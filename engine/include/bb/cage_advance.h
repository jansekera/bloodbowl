#pragma once

#include "bb/game_state.h"
#include "bb/macro_actions.h"
#include "bb/macro_mcts.h"
#include "bb/mcts.h"
#include "bb/dice.h"
#include <vector>
#include <cstdint>

namespace bb {

// F1 (2026-08-03): CAGE_ADVANCE -- move the cage AS A UNIT, 1-2 squares
// forward per turn. Root cause it closes: expandCage only ever BUILDS the
// 4-diagonal cage around the carrier's current square and never moves it;
// the only way forward was a solo carrier ADVANCE that abandons the cage
// (evidence/fable_dwarf_playstyle_gap_20260803.md section 2.1, situations
// g0018 "perfect 4/4 cage frozen for 3 turns" and g0003/g0023 "carrier
// leaves the cage on solo runs"). Doctrine: team1_brief_per_player.md,
// "Cage advance (pomaly tym)": hold cage -> clear blockers -> shift cage
// 1-2 squares -> repeat, 8 turns to a TD.
//
// Implemented as a config-gated whole-turn staged plan (MCTSConfig::
// cageAdvance, DEFAULT OFF -- pattern of item13's stagedPickupPlanner):
// the plan supplies existing REPOSITION macros directly to MacroMCTSPolicy,
// BYPASSING search()'s prior system entirely. This is deliberate prior-floor
// hygiene: no new macro family means no new floored prior mass and no
// re-run of item7's "family mass" rebalancing lesson (macro_mcts.cpp,
// expand()). Deviation handling reuses stagedMacroStillValid + the existing
// search() fallback, exactly like item13.
//
// Binding design constraints (user, 2026-08-03):
//  1. TEMPO IS COMPUTED, NOT A CONSTANT.
//     requiredPace = carrier distance to the TD zone / usable turns, where
//     usable turns = min(turns left in half, 8) - RESERVE_TURNS (mandatory
//     >= 1 turn of slack). The turns-left arithmetic is the SAME
//     turnsLeft = 9 - turnNumber schedule simulate()'s idealDist =
//     turnsLeft*MA pacing already encodes (macro_mcts.cpp, scoringBonus) --
//     no second pacing mechanism, this is that schedule read per-turn.
//     achievablePace = the largest per-turn step the ROLES can sustain
//     (carrier movement; corner reformation -- a corner travels up to
//     step+2 squares when rotating, verified by the actual assignment below)
//     MINUS opponent resistance (standing opponents in the advance corridor;
//     a screen in the path costs an extra arc/block, so 1-2 opponents
//     subtract one square of pace, 3+ subtract two).
//     If requiredPace > achievablePace the planner returns
//     TEMPO_INSUFFICIENT: NO blind push -- the caller falls back to
//     search() (which can blitz, pass, or solo-run as today).
//  2. CORNER SELECTION: Guard/StandFirm preference SUBORDINATE to tempo and
//     activation reliability. Sort key per slot: arrives without GFI first,
//     then shortest distance, then Guard, then StandFirm. Hard exclusions
//     are GENERIC OVER SKILLS, never race/position names
//     (eligibleCornerPlayer): activation nega-traits (BoneHead,
//     ReallyStupid, WildAnimal, TakeRoot), SecretWeapon (ejected after the
//     drive -- Deathroller-type; its NoHands is irrelevant for corner duty
//     but SecretWeapon alone disqualifies), BallAndChain (cannot position).
//     In TV1200 this excludes the human Ogre (BoneHead) and the wood-elf
//     Treeman (TakeRoot) despite the Treeman's Guard+StandFirm.
//     GFI feasibility: every corner must arrive WITHOUT GFI; at most ONE
//     corner may be assigned at distance movement+1. Because REPOSITION
//     never GFIs unless the planner hands it a gfiAllowance (expandReposition
//     otherwise caps at movementRemaining; the allowance is set only for the
//     carrier's tempo-emergency leg, 3e04189), that one "1-GFI corner"
//     is executed as a dice-free walk that stops ONE square short and
//     closes next turn -- the allowance is an assignment-VALUE rule, not a
//     real GFI gamble. Anything needing more counts as an open corner
//     (lower assignment value; too many open corners = no plan).
//  3. ROLE-AWARE SHARED BUDGET: build() takes reservedPlayerIds -- players
//     needed elsewhere (future: blitzer, foul assists) are never drafted to
//     corners. Collision with the item13 staged PICKUP plan is structural:
//     the two planners fire on mutually exclusive goals (PICKUP_BALL needs
//     a loose ball, ADVANCE_BALL needs a held one) and MacroMCTSPolicy
//     builds at most one staged plan per team-turn. The parameter is the
//     forward-compatible API for finer-grained reservations; today the
//     policy passes an empty list.
//
// Safety: every emitted macro is MC-probed on the evolving projection with
// the same SAFE_PTO=0.02 / PROBE_K=48 thresholds item10's Q-guard and
// item13's safe stage validated -- a cage whose corners are already marked
// (moving them would mean dodges) yields DICEY and the turn falls back to
// search(), which can blitz the markers off first.

enum class CageAdvanceVerdict : uint8_t {
    NOT_APPLICABLE = 0,   // trigger not met (goal, corners, carrier state)
    TEMPO_INSUFFICIENT,   // computed pace cannot meet the schedule -> fallback
    DICEY,                // a required move failed the dice-free probe -> fallback
    PLAN_READY,
    FILL_ONLY,            // the advance is off, but the cage still re-forms
                          // around the carrier where he stands (2026-08-11)
};

struct CageAdvancePlan {
    CageAdvanceVerdict verdict = CageAdvanceVerdict::NOT_APPLICABLE;
    bool valid = false;          // verdict == PLAN_READY

    int step = 0;                // squares the cage advances this turn; the
                                 // ceiling is computed from real role MA
                                 // (carrier movement + CARRIER_GFI_MAX),
                                 // NOT the old hard 1..2 cap (3e04189)
    double requiredPace = 0.0;   // dist / usable turns (reserve deducted)
    int rawAchievableStep = 0;   // role-limited step before resistance
    double achievablePace = 0.0; // rawAchievableStep - resistance penalty
    int resistance = 0;          // standing opponents in the advance corridor

    int builtCorners = 0;        // diagonal corners standing at plan time
    int filledCorners = 0;       // slots filled after the advance (movers+stays)
    int openCorners = 0;
    int gfiCorners = 0;          // slots on the 1-GFI allowance (0 or 1)
    int carrierGfi = 0;          // real GFI rolls the carrier leg takes (0-2)

    double planValue = 0.0;      // leaf eval of the projected end state (diag)
    double blitzThreat = 0.0;    // P174: nejlepší soupeřův blitz/blok na nosiče po tomto plánu (0–1)
    bool blitzThreatKnown = false;   // blitzThreat se pro tento plán opravdu spočetl (jinak 0,0 jen výchozí hodnota)
    bool n22Stand = false;       // N22: klec stojí se 4 rohy místo kroku s méně rohy (plán neplatný ⇒ build() dostaví)
    bool n22bStep = false;       // N22b: krok se 3 rohy místo stání N22 — 4. hráč označí soupeře s AG ≤ 2
    bool riskAccepted = false;   // P232: krok vpřed nad 0,15 přijatý vědomě (do hranice / není horší než stát) —
                                 //   řadič ho nepřebije útěkem nosiče stranou (one_cage.cpp planSafe)

    // P154/K2 (06.10.2026): > 0, když delší krok nevyšel bez hodu a plán je pro kratší —
    // nese krok, který se zkoušel jako první. 0 = plán je pro první zkoušený krok.
    int shortenedFromStep = 0;

    // DIAG (2026-08-06 tempo doctrine): true when the plan was produced by
    // the experimental grind branch (config.cageGrind, default off) -- the
    // schedule was NOT met and the cage pushed at max dice-free step anyway.
    bool grindMode = false;

    // Base order: front-slot movers, back-slot movers, carrier LAST (the
    // screen forms before the carrier commits). The dependency sort may
    // reorder this -- a mover standing on someone else's target square goes
    // first so it vacates in time (vacate-first, user doctrine 2026-08-04).
    // All macros are REPOSITION.
    std::vector<Macro> macros;

    // --- DICEY diagnostics (2026-08-04 corner-release groundwork probe).
    // Populated only when verdict == DICEY: which planned leg failed the
    // dice-free probe and the full ordered leg list, so external tooling can
    // reconstruct the exact situation. No behavior change.
    int diceyLegIdx = -1;            // index into diagMacros
    double diceyPto = 0.0;           // probed pTO of the failing leg
    double diceyCeil = 0.0;          // ceiling it was held against
    double diceyMeanActs = 0.0;
    bool diceyExecFail = false;      // failed projection-execution, not probe
    std::vector<Macro> diagMacros;           // ordered legs as planned
    std::vector<uint8_t> diagMacroCornerGfi; // 1 = the 1-GFI corner allowance
};

// Standing opponents in the advance corridor ahead of the carrier -- i.e.
// "how hard is the path forward". Each body there costs an extra block or an
// arc around it, which is pace: three squares across open grass and three
// squares through a wall are not the same demand.
//
// ⛔ WHY THIS IS A FREE FUNCTION (2026-08-18, K9b).
//   Until today this was computed ONLY inside CageAdvancePlanner::plan(), so
//   it existed only when the cage gate ran. The gate is OFF in production
//   (`plan: NOT_CONSULTED` in 100% of turns on the 3000-game corpus), so
//   `resistance` was always 0 and check K9b -- which needs it -- could never
//   run. K9b was parked as "BLOCKED on T3.1"; T3.1 was REJECTED on 2026-08-18
//   (the gate hurts, -0.0248 +- 0.0068), which turned a temporary blocker into
//   a permanent one. Hoisting the computation out makes resistance available
//   in EVERY turn regardless of the planner -- and the phase rewrite of K9
//   (T0.1) needs it, because otherwise the cage-phase floor would have to be
//   a hardcoded constant, which the user forbade on the same day.
int corridorResistance(const GameState& state, const Player& carrier,
                       TeamSide mySide);

// ⛔ CO corridorResistance NEVIDÍ (2026-08-21). Je to POČET těl v koridoru,
// takže váží skavena ST 2 stejně jako orka ST 4 s Guardem. Změřeno na 300
// hrách: napříč čtyřmi soupeři dává 1,78 / 1,93 / 1,89 / 1,89 -- prakticky
// totéž -- zatímco trpaslíkovo skórování se mezi krajními soupeři liší 4,3x
// a je MONOTÓNNÍ v jejich průměrném ST i AV. Doktrína přitom zní "trpaslík
// zeď PROLOMÍ, elf ji OBĚHNE", a prolomení je funkce SÍLY zdi, ne počtu těl.
// Součet ST týchž těl je proto samostatná veličina, ne varianta téže.
int corridorStrength(const GameState& state, const Player& carrier,
                     TeamSide mySide);

// Tempo jako VLASTNOST DESKY, ne plánovače.
//
// ⛔ PROČ ZNOVU A VEDLE `TurnPlanRecord` (2026-08-21). Táž lekce jako K9b
// o odporu koridoru: `plan.requiredPace`/`achievablePace` se počítají jen
// uvnitř CageAdvancePlanner::plan(), a ten je v produkci vypnutý --
// `verdict = NOT_CONSULTED` a `adopted = false` ve 100 % kol (9 574 z 9 574
// na korpusu 21.08., a stejně tak na korpusu 19.08. PŘED opravou vstávání).
// Všechna pole plánu kromě `written`, `turns_left` a `dist_to_endzone` jsou
// proto v korpusu NULA -- a nula se pak čte jako fakt.
// ⇒ Bez tohohle se "jsme pomalí" nedá odlišit od "jsme pomalí schválně"
//   ani od "nikam nejdeme".
//
// ⚠️ `achievable` je tu SCHVÁLNĚ BEZ KLECE. Plánovačova verze je největší
// krok, pro který je proveditelné rozestavení rohů; tahle je prostý dosah
// nosiče mínus přirážka za odpor. Jsou to dvě různé veličiny a nesmí se
// srovnávat napřímo.
struct TempoSnapshot {
    float required = -1.0f;      // vzdálenost k jejich EZ / použitelná kola
    float achievable = -1.0f;    // dosah nosiče (vč. GFI) - přirážka za odpor
    int8_t distToEndzone = -1;
    int8_t turnsLeft = -1;
};
TempoSnapshot tempoSnapshot(const GameState& state, const Player& carrier,
                            TeamSide mySide);

// KVALITA KRYTÍ NOSIČE jako vlastnost DESKY (T5.34, 2026-08-27).
//
// ⛔ PROČ POTŘETÍ TÝŽ TVAR. Nejdřív `corridorResistance` (K9b, 18.08.), pak
// tempo (21.08.), teď rohy klece: `TurnPlanRecord` pole `filledCorners`,
// `openCorners` a `exposure` MÁ, ale plní je jen `CageAdvancePlanner::plan()`,
// a ten je v produkci vypnutý -- `verdict = NOT_CONSULTED` ve 100 % kol.
// ⇒ V korpusu je `plan.filled_corners` TRVALE 0. To je HORŠÍ než nelogovat:
//   kdo přečte 0, přečte „klec nemá rohy", ačkoli to znamená „nikdo to
//   nepočítal". Nula vydávaná za měření.
// ⇒ Uživatel 26.08.: „jak často necháme nosiče stát, bych vyhodnocoval až po
//   posunu v tom, jak dobře jej kryjeme klecí -- a toto i musíme umět správně
//   zalogovat a vyhodnotit." Bez tohohle se `M11` číst nedá.
//
// ⚠️ MĚŘIDLO NESMÍ VISET NA TOM, JESTLI SE ROZHODUJE. Vzor je T5.31 (skok
//   dostal vlastní event, protože se schovával za `DODGE`).
//
// DEFINICE, které to používá -- jsou to VOLBY, ne pravidla, a proto tady stojí:
//   * ROH = NÁŠ STOJÍCÍ hráč na diagonále nosiče. Ležící tělo roh nedrží.
//   * ROH JE OZNAČENÝ, když sám stojí v soupeřově TZ. Doktrína (uživatel
//     4.08., bbtactics „Cage Basics"): žádný z pětice nemá skončit v TZ --
//     označený roh soupeř vyblokuje a klec se otevře. ⇒ „čisté rohy" =
//     `corners - cornersMarked`.
//   * ORTOGONÁLY MAJÍ BÝT PRÁZDNÉ (pravidlo z 11.08., „nehromadit klec"):
//     tělo navíc je munice pro chain push NA NAŠEHO NOSIČE. Počítá se
//     KDOKOLI, a zvlášť KOLIK Z TOHO JSME MY -- 26.08. vyšlo 149 ze 149 naši.
//   * POLE PŘÍMO VPŘED je ortogonála ve směru postupu. Rohem klece NENÍ,
//     a přesto v něm 26.08. stál náš hráč ve 172 ze 172 zavřených cest (M11).
//     Proto se vede zvlášť.
// -1 v každém poli = N/A (nedržíme míč v našem kole), ne nula.
struct CageSnapshot {
    int8_t corners = -1;        // naši STOJÍCÍ na 4 diagonálách
    int8_t cornersMarked = -1;  // z nich ty, které samy stojí v soupeřově TZ
    int8_t orthoOccupied = -1;  // 4 ortogonály obsazené KÝMKOLI
    int8_t orthoOurs = -1;      // z toho naši
    int8_t aheadOccupied = -1;  // 0/1 pole PŘÍMO VPŘED obsazené kýmkoli
    int8_t aheadOurs = -1;      // 0/1 a je to náš hráč
    int8_t carrierTz = -1;      // soupeřovy TZ na nosiči samotném
};
CageSnapshot cageSnapshot(const GameState& state, const Player& carrier,
                          TeamSide mySide);

// ⭐⭐ P174 — „SOUPEŘ DOSÁHNE / NEDOSÁHNE NA NOSIČE“ (uživatel 08.10.2026: „pokud má klec dva nebo
//   tři rohy tak, ať soupeř nedosáhne na nosiče — tak je to také validní — ale nutné je rozlišit
//   soupeř dosáhne / nedosáhne na nosiče — když postavíme klec se třemi rohy a necháme volný ten
//   ve směru, odkud přijde blitz, tak je to víc chyba než správně postavené dva rohy“).
//   Vrací pravděpodobnost, že soupeř v příštím tahu nosiče srazí NEJLEPŠÍ ranou, kterou má:
//   pro každého soupeře, který může hrát, každé volné pole vedle nosiče, kam dojde (pohyb + 2 GFI,
//   jedno pole stojí rána), pravděpodobnost, že tam dojde (úhyby z našich zón, GFI), krát šance
//   na sražení podle kostek z toho pole (asistence obou stran): 3 kostky 0,70 · 2 kostky 0,55 ·
//   1 kostka 0,33 · 2 kostky, vybírá nosič 0,11 · 3 kostky, vybírá nosič 0,04. Nikdo nedojde → 0.
//   Počet rohů v tom není: dva rohy ve směru blitzu vyjdou líp než tři rohy s dírou k soupeři.
// P177: má tým časovou rezervu? Kolik tahů na TD potřebuje (zbytek cesty po tempu klece = polovina
// pomalejšího z pohybu nosiče a typického spoluhráče, + poslední tah na doběh) proti tahům, které
// zbývají, s jedním tahem v záloze. Z pohybu, ne z rasy. `needOut` / `paceOut` jen pro výpis.
bool teamHasTimeSlack(const GameState& state, const Player& carrier, int* needOut = nullptr, int* paceOut = nullptr);
// zbývající tahy týmu v poločase včetně tohoto (9 − číslo tahu, 0–8) — jediná definice
int turnsLeftInclOf(const GameState& state, TeamSide side);

//   `stopAbove`: jakmile hrozba překročí tuto mez, výpočet končí (pro předvýběr polí, kde stačí
//   vědět „je nad mezí“) — plná hodnota se pak nevrací.
double blitzThreat(const GameState& state, const Player& carrier, double stopAbove = 2.0);
// N24: rána na nosiče jedním soupeřem `oppId` (šance, že ho příští tah srazí; týž výpočet jako blitzThreat bez P228)
double opponentHitThreat(const GameState& state, const Player& carrier, int oppId);
// N24: soupeře seřadit od nejnebezpečnějšího (opponentHitThreat), při shodě bližší k nosiči (pak číslo); N24 vypnuto =
//   vzdálenost. `dropHarmless`: soupeř, který ránu na nosiče dát nemůže (nebezpečnost 0), se ze seznamu vyřadí.
void sortByCarrierDanger(const GameState& state, const Player& carrier, std::vector<int>& oppIds, bool dropHarmless = false);

// ⭐ JEDNO MĚŘÍTKO BEZPEČÍ NOSIČE (sjednoceno 08.10.2026, review P181 nález 4): všude se rozhoduje
//   podle blitzThreat. Meze na jednom místě:
// Nejvýš rána „dvě kostky, vybírá nosič“ (11 %) ⇒ nosič je V BEZPEČÍ. Platí i pro zdržování TD
// (uživatel 08.10.2026: „pokud je klec čistá — nedostaneme se pod 11 % pravděpodobnost ztráty — já
// bych to ignoroval a postavil laťku výše — jinak budou elfové vždy skórovat a nikdy zdržovat“).
// Dřív mělo zdržování vlastní, přísnější mez 0,05 — čistá klec na dosah soupeře by se pak
// nikdy nezdržovala.
constexpr double kSafeBlitzThreat = 0.15;
constexpr double kN20EscapeMargin = 0.15;   // N20: o kolik musí útěk předávkou přežít líp než klec (varianta c, 30.11.2026)
// ⭐ HRANICE RIZIKA S MÍČEM PODLE ČASU (P232, uživatel 28.10.2026: „2 ano — podle času“; dřív P230 pevně 0,20 —
//   „číslo hrany nemusí být přesně 0,2“). Tým s časovou rezervou (teamHasTimeSlack) jde jen do bezpečí
//   (kSafeBlitzThreat), tým bez rezervy přijme hrozbu rány na nosiče až kRiskEdgeNoSlack — bez kroku TD nepadne.
//   Čísla zpřesní kalibrace evidence/p230_20261027 (skutečná ztráta míče podle hrozby).
constexpr double kRiskEdgeNoSlack = 0.30;
double riskEdge(const GameState& state, const Player& carrier);
// N3 (uživatel 23.11.2026): kolik polí chybí do zóny, když klec půjde tempem teamHasTimeSlack po zbylé tahy (bez
//   posledního na doběh nosiče MA + 2). 0 = stihne se. Hranice kroku klece vpřed (P232) roste o kForwardEdgePerSquare
//   za každé chybějící pole od kRiskEdgeNoSlack do kForwardEdgeMax — „odstupňovat podle chybějících polí“.
int missingSquares(const GameState& state, const Player& carrier);
constexpr double kForwardEdgePerSquare = 0.10;
constexpr double kForwardEdgeMax = 0.70;
double forwardRiskEdge(const GameState& state, const Player& carrier);
// N3 (uživatel 23.11.2026): stihne se v poločase ještě TD? Optimisticky — klec tempem pohybu rohů (ne poloviny) po
//   zbylé tahy, poslední tah doběh nosiče MA + 2. S celými 8 koly vždy ano. Jen když ne, platí ochrana P178/P187.
bool tdStillReachable(const GameState& state, const Player& carrier);
// Kolik polí pohybu má soupeř na cestu k ráně na nosiče (pohyb + 2 GFI − 1 pole za ránu; ležící
// vstává za 3 pole, s pohybem pod 3 bez Jump Up se nepočítá) — nebo −1, když hrát nemůže.
int blitzReachOf(const Player& opp);
// Dosáhne některý soupeř na pole vedle `sq`? Stejná definice dosahu jako v blitzThreat (dřív byly
// dvě: „MA + 2, ležící se nepočítá“ a tahle).
bool anyOpponentReaches(const GameState& state, TeamSide mySide, Position sq);

class CageAdvancePlanner {
public:
    // Step ceiling is COMPUTED from real role MA (user constraint 2026-08-03,
    // re-affirmed 2026-08-04: "a dwarf with 8 turns MUST be able to arrive" --
    // the old hard MAX_STEP=2 made the schedule unsatisfiable from own half
    // and the plan never fired). The carrier may add up to CARRIER_GFI_MAX
    // real GFI rolls in a tempo emergency; corner sustainability emerges from
    // tryAssign's per-slot reach checks.
    static constexpr int CARRIER_GFI_MAX = 2;     // BB rules: 2 GFI/turn
    static constexpr int RESERVE_TURNS = 1;       // mandatory schedule slack
    static constexpr int MAX_HALF_TURNS = 8;      // team-turns per half cap
    static constexpr int TRIGGER_MIN_CORNERS = 2; // diagonal corners built
    static constexpr int CORRIDOR_DEPTH = 4;      // step+2 horizon ahead
    static constexpr int CORRIDOR_HALF_WIDTH = 2;
    // Same probe regime item10/item13 validated (macro_mcts.cpp /
    // turn_planner.h): a macro is safe only if its MC-probed expansion is
    // dice-free in practice and not a no-op.
    static constexpr double SAFE_PTO = 0.02;
    // Roh s dovedností Dodge: jeden úhyb na 2+ s přehozem (2,8 %); sonda má 48 vzorků,
    // 0,05 = nejvýš dva neúspěchy ze 48 (P154, 07.10.2026).
    static constexpr double SAFE_PTO_DODGE_SKILL = 0.05;
    // Relaxed probe ceilings for the carrier's GFI leg ONLY (tempo emergency,
    // user doctrine 2026-08-04: the carrier must arrive even at dice cost).
    // 1 GFI fails 1/6 ~= 0.167, 2 GFI ~= 0.31; the PROBE_K=48 MC estimate
    // has sd ~= 0.054, so each ceiling sits ~1.5 sd above its true rate --
    // tight enough to still reject plans with EXTRA danger on the walk
    // (tackle-zone dodges on top of the GFI), loose enough not to veto the
    // sanctioned GFI risk itself on sampling noise.
    static constexpr double SAFE_PTO_GFI1 = 0.25;
    static constexpr double SAFE_PTO_GFI2 = 0.40;
    static constexpr int PROBE_K = 48;

    CageAdvancePlanner(const ValueFunction* vf, MCTSConfig config,
                       uint32_t seed = 0);

    // Build a cage-advance plan. valid=false unless the goal is ADVANCE_BALL,
    // at least TRIGGER_MIN_CORNERS slots are FILLED AFTER the advance (movers
    // + stay-puts), and tempo + probes clear (see verdict for why not). No
    // minimum is placed on corners already standing at plan time: the plan
    // builds a cage from scratch on the carrier's destination square (user
    // standard "always build the right cage", a5634c7).
    // `riskyForwardAllowed` = false: bez P232 — pro dotazy „jak bezpečně může být nosič po našem tahu“ (porovnání
    //   klece s předávkou / útěkem / TD v řadiči), kde se má počítat nejbezpečnější možnost, ne krok vpřed s rizikem.
    CageAdvancePlan build(const GameState& state,
                          const std::vector<int>& reservedPlayerIds = {},
                          bool evenInScoringRange = false, bool riskyForwardAllowed = true);

    // Generic skill-based corner eligibility (constraint 2). Public for
    // tests and future planners.
    static bool eligibleCornerPlayer(const Player& p);

    // The planner proper. build() is a thin wrapper that also records what
    // was decided (bb/turn_plan_record.h).
    CageAdvancePlan buildImpl(const GameState& state,
                              const std::vector<int>& reservedPlayerIds,
                              bool evenInScoringRange = false);

    // Mandated minimum when the advance will not run (user, 2026-08-05):
    // fill the incomplete cage with everything that can reach, carrier
    // stays put. Hierarchy: advance -> fill -> never a solo run.
    CageAdvancePlan buildFillOnly(const GameState& state,
                                  const std::vector<int>& reservedPlayerIds);

    // P232: bez bezpečného kroku vpřed krok vpřed i s rizikem (do riskEdge, nebo není-li horší než stát).
    //   `fillOut` = dostavba na místě, pokud se kvůli hrozbě stání počítala (build() ji použije znovu).
    CageAdvancePlan riskyForward(const GameState& state, CageAdvancePlan plan,
                                 const std::vector<int>& reservedPlayerIds, bool evenInScoringRange,
                                 CageAdvancePlan* fillOut = nullptr);
    // Hrozba rány na nosiče, když klec stojí a dostaví se na místě (P232 i P230 „stát“ — jedna definice).
    double stayThreat(const GameState& state, const std::vector<int>& reservedPlayerIds, CageAdvancePlan* fillOut = nullptr);

    // Corner-slot assignment around the carrier's position after a `step`
    // squares forward move. Public since 2026-08-07: the item13 staged
    // pickup planner reuses it for its cage-fill stage (corners around the
    // projected post-pickup carrier) instead of growing a second slot
    // assigner. Semantics unchanged.
    struct SlotAssignment {
        Position slot{-1, -1};
        int playerId = -1;   // -1 = open
        bool stayPut = false;
        bool needsGfi = false;  // 1-GFI allowance slot (walks, stops 1 short)
    };
    struct AssignmentResult {
        bool feasible = false;
        int filled = 0, open = 0, gfi = 0;
        int dirty = 0;       // obsazené rohy, jejichž pole leží v zóně soupeře („špinavý roh“)
        Position newCarrierPos{-1, -1};
        std::vector<SlotAssignment> slots;  // front pair first, then back pair
    };
    // `dy` (P154, 07.10.2026): nosič smí krok zakončit o řádek vedle (−1 / +1) — viz buildImpl.
    // `target` (P174, 08.10.2026): klec kolem LIBOVOLNÉHO pole v dosahu nosiče (`step` je pak
    // vzdálenost k němu) — plánovač už nehledá jen po přímce.
    // `diceFreeReach = false`: rohy se přidělují jen podle vzdálenosti (odhad tempa klece pro
    // rozhodnutí o vypuštění nosiče — jeden tah s vázanými hráči nemá zkreslit celý zbytek cesty).
    AssignmentResult tryAssign(const GameState& state, const Player& carrier,
                               int step,
                               const std::vector<int>& reservedPlayerIds,
                               int dy = 0, bool diceFreeReach = true,
                               const Position* target = nullptr) const;

    // N22 (4 rohy na místě před krokem se 3) platí jen pro plán, kterým klec opravdu jde — ne pro hodnocení ran
    //   „posune se po ráně klec?“ (uvolnění, proražení cesty): ty potíže se řeší napřed (uživatel 30.11.2026).
    void setFourCornersFirst(bool on) { fourCornersFirst_ = on; }

private:
    bool n22On() const;
    // N22 platí (jedna podmínka pro všechna tři místa, review 30.11.): zapnuto pro plán, kterým klec jde; fáze 2 (na nosiče
    //   teď někdo dosáhne); čekání TD nestojí (teamHasTimeSlack: potřeba ≤ zbývá − 1); na místě dojdou 4 rohy bez GFI
    //   a dostavba na místě je bezpečná (hrozba ≤ kSafeBlitzThreat — se špinavými rohy stání nepomůže). Spočte se jednou
    //   za build() (n22Cache_).
    bool n22Applies(const GameState& state, const Player& carrier, const std::vector<int>& reservedPlayerIds);
    int n22Cache_ = -1;
    // N22b (uživatel 30.11.2026: „klec bezpečná s 3 rohy a čtvrtý jde obsadit soupeře s malou AG“; práh AG ≤ 2): výjimka
    //   ze stání N22 pro krok `step` se 3 rohy — bez GFI (rohy i nosič), hrozba po kroku ≤ kSafeBlitzThreat, aspoň jeden
    //   soupeř na nosiče na novém poli dosáhne a VŠICHNI takoví mají AG ≤ 2 (i ti už označení). Kdo z nich po kroku není
    //   v zóně našeho hráče, toho označí volný hráč (ne nosič, roh ani rezervovaný; dojde bez hodu) — `marks` = tyto tahy,
    //   volající je přidá do plánu (řadič při postupu klece planMarkers nevolá). Bez soupeře v dosahu výjimka neplatí.
    bool n22bMarkers(const GameState& state, const Player& carrier, const CageAdvancePlan& step,
                     const std::vector<int>& reservedPlayerIds, std::vector<Macro>& marks) const;
    MCTSConfig config_;
    MacroMCTSSearch evaler_;  // leaf eval only (evaluateLeaf)
    bool fourCornersFirst_ = false;
    double riskyLimit_ = 0.0;  // P232: > 0 = druhý průchod buildImpl, jen pole vpřed do této hrozby
    DiceRoller dice_;

    struct ProbeStats {
        double pto = 0.0;
        double meanActions = 0.0;
    };
    ProbeStats probeMacro(const GameState& state, const Macro& m);
};

} // namespace bb
