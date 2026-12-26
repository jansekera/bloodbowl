#pragma once

#include <vector>

#include "bb/game_state.h"
#include "bb/position.h"

namespace bb {

// (struct MoveTarget odstranen 02.09. spolu s `getValidMoveTargets` -- byl jeho jediny uzivatel)

// Can the player reach any square adjacent to target?
// If yes, returns true and sets outAdjacent to the best adjacent square.
// reserveMove: movement points to hold back from the budget (a blitz must
// keep 1 for the block itself -- CRP: the block costs 1 MP/GFI).
// Prvni krok po NEJKRATSI ceste na pole sousedici s `target`, s rezervou
// jednoho pole na blok. Tacklezony rozhoduji mezi stejne dlouhymi cestami.
// false = nikam nevede (pak se blitz nema o co pokouset).
long takeBlitzPathPicksInSearch();
// Signál tiebreaku „odsuň ho od nosiče" (B-ROUND/1). `Flips` tiká JEN když
// tiebreak volbu skutečně změnil; `Eligible` je jmenovatel, bez kterého se
// nula nedá odlišit od rozbitého čítače. Viz pathfinder.cpp r. 54-70.
long takeBlitzPushTieEligibleInSearch();
long takeBlitzPushTieFlipsInSearch();
int optimalPathStepsToAdjacent(const GameState& state, const Player& player,
                               Position target);
// `dodgeCap` > 0 (P157a): krok s úhybem na `dodgeCap`+ je zakázaný (strop P149), 0 = bez stropu.
bool nextStepTowardAdjacent(const GameState& state, const Player& player,
                            Position target, Position& outStep, int dodgeCap = 0);
// P149: vede doběh blitzu k cíli přes úhyb na `cap`+ a horší? Přehrává smyčku hry (po každém
// kroku nové hledání, Break Tackle jen na první úhyb), čítače chůze nemění.
// `reachesOut` = false, když hráč k cíli nedojde (pak vrací false).
// P157a: strop úhybu doběhu blitzu, který právě provádí AI (makro BLITZ ho nastaví na dobu jedné akce,
// `action_resolver` ho předá hledání cesty). 0 = bez stropu (člověk, ostatní volající).
void setBlitzDodgeCap(int cap);
int blitzDodgeCap();
bool blitzApproachHitsDodgeCap(const GameState& state, const Player& player, Position target,
                               int cap, bool* reachesOut = nullptr);

// Zobecneni M14b pro OBECNY pohyb (09.09.2026): prvni krok po nejlevnejsi
// (riziko-vazene) ceste co NEJBLIZ `target` -- presne na nej, pokud je to
// v rozpoctu dosazitelne a volne, jinak na nejblizsi dosazitelne pole
// (stejny duch jako stara hladova chuze "priblizit se, i kdyz presny cil
// neni k mani", ale bez jejiho bloudeni -- BFS vybere jednu globalne
// nejlepsi bunku najednou, misto aby ji hladovy vyber hadal krok po kroku
// a osciloval). `budget` je EXPLICITNI, ne odvozeny z hrace -- volajici
// (napr. W-GFI rameno) muze chtit mensi rozpocet, nez je hracovo absolutni
// `maxGfiSquares`. `blockedSquare` se nikdy neprochazi, ani jako mezikrok
// (typicky volny mic -- `avoid` u `movePlayerToward`); {-1,-1} = zadne
// omezeni. False = zadne dosazitelne pole nezlepsi vzdalenost k cili (uz
// na miste, nebo skutecne zaseknuto).
// `dodgeCap` jako u `nextStepTowardAdjacent`; `endOutsideZones` (P157b): nedosažitelný cíl ⇒ nejbližší
// pole MIMO zóny soupeře.
bool nextStepToward(const GameState& state, const Player& player,
                    Position target, int budget, Position blockedSquare,
                    Position& outStep, int dodgeCap = 0, bool endOutsideZones = false);

// 09.09.2026 (W-GFI gap oprava): delka NEJLEVNEJSI (riziko-vazene, stejny
// tiebreak jako `nextStepToward`) cesty PRESNE na `target` v ramci
// `budget` kroku. -1 = nedosazitelne. MERITKO (napr. "kolik GFI poli
// skutecne chybi"), ne krok k chuzi -- na to je `nextStepToward`.
int pathStepsToward(const GameState& state, const Player& player,
                    Position target, int budget, Position blockedSquare);

// 09.09.2026: CELKOVA pravdepodobnost neuspechu (turnover) nejlevnejsi
// cesty na `target` -- kombinuje VSECHNY tacklezone-dodge kroky na ceste
// A GFI kroky (ne jen GFI). -1.0 = nedosazitelne v rozpoctu. Pouziva se
// tam, kde se rozhoduje "je ta cesta dost bezpecna" (W-GFI) -- cisty GFI
// risk podcenoval cesty, ktere vedou pres tacklezonu.
double pathFailProb(const GameState& state, const Player& player,
                    Position target, int budget, Position blockedSquare);

// P418b1 (24.12.2026, řetěz E v posledním tahu): nejlevnější cesta jako `pathFailProb`, ale s hody jednotlivě —
//   `success` = 1 − pathFailProb (−1 = nedosažitelné), `steps` = délka cesty, `teamRerollable` = úspěch každého hodu,
//   na který může padnout týmový přehoz (úhyb bez Dodge, GFI bez Sure Feet). Šance „projde díky jednomu týmovému
//   přehozu“ = success × L × Σ(1 − s_k) (L = 0,5 u Loner). `endzoneRolls`: nejlepší pole TD zóny (jedno hledání,
//   plný `budget` od hráče, jak stojí), pole do `square`.
struct PathRolls { double success = -1.0; int steps = -1; std::vector<double> teamRerollable; };
PathRolls pathRolls(const GameState& state, const Player& player, Position target, int budget,
                    Position blockedSquare);
PathRolls endzoneRolls(const GameState& state, const Player& player, int budget, Position* square = nullptr);

// ⭐ P349 (8.12.2026): šance, že hráč NEDOJDE na `target`, ČTENÁ místo hledané — pro nejhorší odpověď SOUPEŘE
//   (doktrína „nejhorší případ se čte“). Jen nevyhnutelné hody: GFI podle vzdálenosti, úhyb ze startu v zóně, úhyb
//   do cíle, když jsou v zóně všechna pole před ním. Objížďky a úhyby po cestě se nepočítají ⇒ ≤ `pathFailProb`.
//   −1 = dál než `budget` (Čebyšev) nebo neprojde. Pro vlastní tahy, které se opravdu chodí, dál `pathFailProb`.
double readArrivalFail(const GameState& state, const Player& player, Position target, int budget);

// P349 hlídač „počítá místo čtení“: kolik hledání cesty proběhlo pro hráče strany, která není na tahu (ve fázi PLAY).
//   Test `OffTurnSearch.*` chce nulu; výjimka jen pojmenovaná (`OffTurnSearchAllowed`, důvod v textu) a zapsaná v knize.
long offTurnSearchCount();
void resetOffTurnSearchCount();
struct OffTurnSearchAllowed {
    explicit OffTurnSearchAllowed(const char* why);
    ~OffTurnSearchAllowed();
    OffTurnSearchAllowed(const OffTurnSearchAllowed&) = delete;
    OffTurnSearchAllowed& operator=(const OffTurnSearchAllowed&) = delete;
};


// ⭐ P245 (uživatel 4.11.2026: „poslat obranu tak, aby zavazela nosiči co nejvíce“ + „nosič — zvlášť agilní
//   nebo zoufalý v posledním kole — může udělat dodge … ať mu nenecháme cestu s ne příliš riskantním dodge“).
//   Výhled nosiče na JEHO PŘÍŠTÍ tah (plný pohyb + GFI, úhyby i Dodge jako `pathFailProb` — tatáž cena,
//   jakou útok počítá vlastnímu nosiči): `tdChance` = nejlepší šance doběhnout do zóny (jakékoli riziko,
//   „zoufalý“ nosič), `bestDistance` = nejmenší vzdálenost od zóny (sloupce), kam dojde s neúspěchem
//   nejvýš `maxFail` (útok P213 bere útěk do 1/3). Stojí-li nosič, kde je, `bestDistance` je jeho dnešní.
//   Neúspěch zahrnuje i hod velkého hráče na začátku akce (P304 bod 5).
struct CarrierOutlook { double tdChance = 0.0; int bestDistance = 26; };
// `route` (volitelně): pole té nejlepší cesty — k TD, jinak k nejbližšímu doběhu.
CarrierOutlook carrierNextTurnOutlook(const GameState& state, const Player& carrier, double maxFail,
                                      std::vector<Position>* route = nullptr);
// ⭐ P302 (uživatel 11.11.2026: „postupné změny a každou změřit — … spočítat zvednutí míče soupeřem“): měřidlo A18.
//   Nejlepší šance strany `side` zvednout VOLNÝ míč v jejím PŘÍŠTÍM tahu: přes její hráče (stojící i ležící, ne No Hands,
//   ne Ball & Chain) max P(doběh bez pádu — od P349 ČTENÝ `readArrivalFail`, nehledá se) × P(zvednutí na poli
//   míče, Sure Hands = osobní přehoz) × P(hráč vůbec vykročí: Bone Head, Really Stupid, Wild Animal, Take Root, zakořeněný,
//   vstávání pod MA 3 na 4+ — P304 bod 5). Týmový přehoz se nepočítá (sdílený, jako P250a). Míč není volný ⇒ −1.
double opponentPickupChance(const GameState& state, TeamSide side);
// P349: šance soupeřova nosiče skórovat v jeho příštím tahu, ČTENÁ (`readArrivalFail` na každé pole koncové zóny × hod
//   velkého hráče) — ≥ `carrierNextTurnOutlook().tdChance`. Pro bránu P245 bod 3 („stejně by skóroval“).
double readCarrierTdChance(const GameState& state, const Player& carrier);
// P245: volná pole, kam hráč v tomto tahu dojde bez hodu (bez úhybu i GFI).
void diceFreeReach(const GameState& state, const Player& player, std::vector<Position>& out);

// P154: pole, na které blitzující při doběhu k cíli dojde, a počet kroků; false = nedojde,
// nebo by cestou uhýbal (pak `landing` a `steps` nedefinované). Přehrává smyčku hry, čítače chůze nemění.
bool blitzLandingDiceFree(const GameState& state, const Player& player, Position target,
                          Position& landing, int& steps);
// P227: pole, ze kterého blitzující po doběhu hry k cíli blokuje (přehrává smyčku hry, úhyby nevadí);
// false = nedojde (pak `landing` nedefinované). Sousedí-li už, vrací jeho pole.
bool blitzLandingSquare(const GameState& state, const Player& player, Position target, Position& landing,
                        int dodgeCap = 0);
// P394: šance, že `mover` z `from` unikne chapadlům (nejsilnější chapadlák, 2D6 + ST − ST ≥ 6); 1,0 = žádný.
double tentaclesEscape(const GameState& state, const Player& mover, Position from);
// P389 (kontrola 2, nález 1): šance, že doběh blitzu SELŽE (úhyby s Dodge a Break Tackle, Tentacles soupeře + GFI, i GFI
// za samotný blok),
// po TÉŽE chůzi jako hra a `blitzLandingSquare` (přehrání smyčky, týž strop úhybu). −1 = nedojde. Týmový přehoz se
// nepočítá. Stojí-li už vedle cíle, zbývá jen případné GFI za blok.
double blitzApproachWalkFail(const GameState& state, const Player& player, Position target, int dodgeCap = 0);

// P395a (uživatel 22.12.2026: „přidej ať se počítá se Sure Feet, pokud to hráč má“): odhad GFI cesty (`gfiSuccess`) počítá
//   s jedním přehozem Sure Feet na celou řadu GFI (ř. 8541: jednou za kolo), dokud ho hráč v kole nepoužil.
// Měřidlo: [0] volání `gfiSuccess` s GFI > 0, [1] z nich se živým Sure Feet (odhad se změnil) — obojí jen se zapnutým
//   ramenem, takže druhé (srovnávací) vyhodnocení v `p395aDecide` se nepočítá; [2..] rozhodnutí, která se Sure Feetem
//   převrátila, po místech: [2] přednost pruhu klece (laneTierFor), [3] blok ze dvora — spoluhráč dojde (≤ 1/3; tiká za
//   každého spoluhráče, ne za výsledek), [4] REPOSITION dostane GFI, [5] odskok z kontaktu (P219b; za každé zkoušené
//   pole), [6] nosič jde přes GFI na pole, které bez Sure Feet neprošlo (brána „jen GFI, ne úhyb“ + cena pádu ≤ 5 %,
//   one_cage; jednou za vrácenou volbu), [7] přesun klece
//   přes jedno GFI dovolen hráči se Sure Feet (one_cage `reachCost`; do P395a mu vycházel vždy −1 — počítá se každé
//   dovolení, ne srovnání ramen). `All` tiká všude (i v hledání), skutečný tah = rozdíl kolem rozbalení v macro_mcts.cpp (jako P389).
constexpr int kP395aCounters = 8;
bool setP395aSureFeet(bool on);   // přepínač ramene (testy, párové A/B); vrací předchozí
bool p395aSureFeetOn();
// Šance pádu cesty jen z `gfi` polí navíc v pěkném počasí, se Sure Feet hráče, je-li živý a rameno zapnuté (P395a) —
//   pro brány „jen GFI, ne úhyb“ (one_cage). Počasí vědomě pěkné jako dřív (vánice je P415).
double p395aGfiOnlyFail(const Player& p, int gfi);
void p395aTick(int i);
void p395aSnapshot(long* out);
void addP395aReal(const long* before);
void takeP395a(long* out);
// Rozhodnutí `decide()` se Sure Feet i bez; liší-li se, tikne místo `site`. Bez Sure Feet u hráče jen jedno vyhodnocení.
template <class F>
auto p395aDecide(int site, const Player& p, F decide) {
    if (!p.hasSkill(SkillName::SureFeet)) return decide();
    const bool prev = setP395aSureFeet(false);
    const auto old = decide();
    setP395aSureFeet(prev);
    const auto now = decide();
    if (prev && !(old == now)) p395aTick(site);
    return now;
}

// P379 (uživatel 15.12.2026): pole vedle cíle blitzu, odkud rána pošle cíl do davu (`blockPushesIntoCrowd`), když na
// něj blitzující dojde s rizikem nejvýš takovým jako na pole, kam by šel jinak (`pathFailProb`). Cíl, který ránu do
// davu sám zastaví (kořen, Stand Firm bez Juggernautu, Side Step), ne. false = žádné. Chůze hry (action_resolver)
// i přehrání doběhu (`blitzLandingSquare`) — jedno místo.
bool surfBlitzSquare(const GameState& state, const Player& blitzer, Position target, int dodgeCap, Position& out);

bool canReachAdjacentTo(const GameState& state, const Player& player,
                        Position target, Position& outAdjacent,
                        int reserveMove = 0);

} // namespace bb
