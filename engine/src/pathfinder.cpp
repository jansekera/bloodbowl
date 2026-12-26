#include "bb/pathfinder.h"
#include "bb/helpers.h"
#include "bb/macro_actions.h"   // gfiSequenceFailProb -- JEDNA definice ceny GFI
#include <cstring>
#include <cmath>
#include <algorithm>

namespace bb {

// BFS node for pathfinding
struct PathNode {
    int8_t x, y;
    int8_t cost;      // movement spent so far
    bool dodged;      // needed a dodge at some point
};

static constexpr int GRID_W = Position::PITCH_WIDTH;
static constexpr int GRID_H = Position::PITCH_HEIGHT;
static constexpr int GRID_SIZE = GRID_W * GRID_H;

// M6/B3(a)-follow-up (10.09.2026): Dijkstra ma DVE VRSTVY na pole --
// vrstva 0 = "reroll z dovednosti Dodge je jeste netknuty", vrstva 1 =
// "reroll uz je utraceny". Uzel = (pole, vrstva). Duvod a limity viz velky
// komentar u `riskWeightedDijkstra`.
static constexpr int kNodeCount = 2 * GRID_SIZE;

static inline int gridIdx(int x, int y) { return y * GRID_W + x; }
// P346 (8.12.2026): obsazenost polí jednou na hledání. Hledání se ptala `getPlayerAtPosition` (průchod všemi hráči) u každého
//   souseda každého uzlu; stav je po dobu hledání neměnný ⇒ tytéž odpovědi. `occupied[gridIdx]` = na poli stojí/leží hráč.
static inline void markOccupied(const GameState& state, bool* occupied) {
    for (int i = 0; i < GRID_SIZE; ++i) occupied[i] = false;
    for (const Player& q : state.players)
        if (q.isOnPitch() && q.position.isOnPitch()) occupied[gridIdx(q.position.x, q.position.y)] = true;
}

// ============================================================================
// PRVNI KROK PO NEJKRATSI CESTE  (M14, 01.09.2026)
//
// ⛔ PROC VZNIKL: `pickApproachStep` (helpers.cpp) vybira krok POUZE ze
//   sousednich poli, skore `vzdalenost*100 + tacklezony`. Nema znalost cesty
//   a nema PAMET. Kdyz je pole smerem k cili obsazene, uhne stranou; z toho
//   pole je pak nejlepsi zase to puvodni ⇒ CHUZE OSCILUJE A SPALI POHYB.
//   V makro vrstve je aspon pojistka proti smycce (`bestMove.target ==
//   lastPos`), v blitzove smycce (`action_resolver.cpp`) NENI ZADNA -- jen
//   kontrola "vubec se nehnul". Blitz pak padne na "nedosel", ackoli cesta
//   existovala; jen vedla stranou.
//
// ⭐ Pathfinder tu cestu UZ UMI SPOCITAT -- `canReachAdjacentTo` dela tyz BFS
//   a svuj vysledek ZAHAZUJE ("deliberately ignored", komentar tamtez).
//   Tady se misto zahozeni vrati PRVNI KROK po nejkratsi ceste.
//
// Tacklezony se NEZTRACEJI: rozhoduji mezi CESTAMI STEJNE DELKY (a mezi
// stejne dobrymi prvnimi kroky). Tim zustava zachovane to, o co puvodnimu
// pickeru slo -- blitzujici nechce doskocit tam, kde obrance dostane
// asistenci -- ale zmizi bloudeni.
// ============================================================================
// Signal ramene: kolikrat se chuze po ceste rozhodla JINAK nez hladovy vyber.
// ⛔ Tika jen pri ZMENENE VOLBE, ne pri kazdem volani -- poucení z P38/M13.
thread_local long g_blitzPathPicks = 0;
long takeBlitzPathPicksInSearch() { long v=g_blitzPathPicks; g_blitzPathPicks=0; return v; }

// ============================================================================
// ⭐⭐ SIGNÁL TIEBREAKU „ODSUŇ HO OD NOSIČE" (B-ROUND/1, 10.09.2026)
//
// ⛔ PROČ NESTAČÍ `g_blitzPathPicks`: ten tiká na „rozhodl jsem se jinak než
//   hladový výběr", což u těchhle picků platilo UŽ PŘEDTÍM ⇒ o tiebreaku
//   neříká nic. Čítač, který tiká i tam, kde se volba nezměnila, hlásí
//   „rameno jednalo" o rameni, které se jen dívalo (poučení z B2 a P35,
//   `macro_actions.cpp:664-670`).
// ⇒ FLIPS tiká VÝHRADNĚ tehdy, když se vítěz LIŠÍ od toho, koho by vybralo
//   pravidlo bez tiebreaku (tj. první striktní minimum ceny).
//
// ⭐ A `ELIGIBLE` je JMENOVATEL, bez kterého se nula nedá přečíst
//   ([[feedback_zero_needs_a_positive_control]]): kdyby FLIPS byly 0, teprve
//   ELIGIBLE odliší „shody cen skoro nejsou" od „máme rozbitý čítač".
thread_local long g_blitzPushTieEligible = 0;   // byl nosič A našlo se pole
thread_local long g_blitzPushTieFlips = 0;      // ...a tiebreak volbu ZMĚNIL
long takeBlitzPushTieEligibleInSearch() { long v=g_blitzPushTieEligible; g_blitzPushTieEligible=0; return v; }
long takeBlitzPushTieFlipsInSearch()    { long v=g_blitzPushTieFlips;    g_blitzPushTieFlips=0;    return v; }

// Delka NEJKRATSI cesty na pole sousedici s cilem (s rezervou na blok).
// -1 = nikam nevede. Pouziva se jen jako MERITKO pro hladovou chuzi.
int optimalPathStepsToAdjacent(const GameState& state, const Player& player,
                               Position target);

static constexpr int kInfCost = 1 << 28;

namespace {
// ============================================================================
// SDILENE BFS JADRO (M14b, 01.-09.09.2026) -- riziko-vazena Dijkstra z
// player.position. Cena kroku = 1 pole + P(neuspech)*kRiskMultiplier za
// tacklezonu/GFI (odvozeni a cisla viz puvodni komentar u
// nextStepTowardAdjacent nize -- historie a zmereni se NEKOPIRUJE dvakrat).
// Sdileno mezi `nextStepTowardAdjacent` (cil = pole vedle `target`, blokovan
// je `target` samotny -- tam stoji souper, kterym se neprochazi) a
// `nextStepToward` (cil = `target` samotny, blokovane pole je volitelne
// `blockedSquare`, napr. volny mic). ⛔ DVE KOPIE TEHOZ CENOVEHO VZORCE SE
// UZ JEDNOU ROZESLY (`endBlockActivation`, M1/N10, 25.08.) -- nekopirovat
// znovu, jen volat.
// `preferStraight`: pri PRESNE stejne cene upredonstni rovny krok pred
// diagonalnim (Manhattan tiebreak, `scoreMoveAction` mel tohle uz drive --
// `AdvanceWalksStraightAtEqualChebyshev`). Prida jen +1 jednotku klice na
// diagonalni krok -- zanedbatelne proti kScale=100 i proti nejmensimu
// realnemu riziku, takze to NIKDY nepretlaci skutecny rozdil v riziku/delce,
// jen rozhodne mezi jinak identickymi cestami. Default false, aby se
// nezmenilo uz zmerene a nasazene chovani `nextStepTowardAdjacent` (M14b).
//
// ============================================================================
// ⭐⭐⭐ REROLL Z DOVEDNOSTI DODGE VE VYBERU CESTY (M6/B3(a)-follow-up,
//   10.09.2026). Do dneska tady kazdy dodge stal holou `(cil-1)/6` a o
//   dovednosti se nevedelo -- elf s Dodge si vybiral cestu PRESNE JAKO
//   trpaslik bez ni, ackoli ma tyz krok znatelne levnejsi (r. 8078-8090:
//   jeden reroll selhaneho dodge NA HRACE A TAH; soused s Tackle ho na TOM
//   poli rusi, r. 8566-8571).
//
// ⭐ RESENI: ZDVOJENY STAV NA UZEL. Uzel neni pole, ale (pole, vrstva):
//     vrstva 0 = reroll jeste netknuty,  vrstva 1 = reroll uz utraceny.
//   Prvni PRIPUSTNY dodge na ceste se oceni `p*p` (selze jen kdyz selze
//   dvakrat) a cestu prevede do vrstvy 1; kazdy dalsi dodge uz stoji hole
//   `p`. Dodge, ktery reroll pouzit NESMI (Tackle u opousteneho pole),
//   stoji `p` a ve vrstve 0 ZUSTAVA -- dovednost se neutratila.
//   ⭐ Obe vrstvy jsou samostatne relaxovatelne (cesta pres Tackle-pole
//     dorazi jinam s netknutym rerollem nez cesta, ktera uz ho spalila), a
//     odpoved pro pole je LEVNEJSI z jeho dvou vrstev -- `bestLayerIdx`.
//
// ⛔⛔ A TED TO, CO SE NESMI ZAMLCET: TOHLE JE APROXIMACE, NE EXAKTNI CENA.
//   Exaktni tady byt NEMUZE: po pripustnem dodge je reroll zivy s pst. `q`
//   a utraceny s pst. `p*q`, takze nasledník je ROZDELENI PRES STAVY, ne
//   stav. Dijkstra ale potrebuje na uzel JEDEN skalar -- rozdeleni se do nej
//   nevejde a zadne zdvojeni to nespravi.
//   ⇒ Chyba ma ZNAMY SMER: pravidlo "prvni pripustny dodge za p², dal hole
//     p" PODCENUJE reroll na cestach se DVEMA A VICE dodgi, protoze dodge,
//     ktery vyjde uz prirozene, dovednost NESPOTREBUJE a reroll ma zustat k
//     dispozici i pro ten dalsi. ⇒ riziko se PREPLACI, cesta se jevi
//     nebezpecnejsi, nez je. Pro VYBER cesty je to bezpecny smer
//     (konzervativni), pro cislo, ktere se vydava jako pravdepodobnost, by
//     to bezpecne NEBYLO.
//   ⭐⭐ EXAKTNI OSETRENI ZIJE JINDE a jsou to DVE RUZNE VECI, ktere se
//     NESMI ZAMENOVAT: `pathFailProb` (nize v tomhle souboru) a
//     `estimateApproachFailChance` (macro_actions.cpp) chodi po UZ ZVOLENE,
//     plne zname ceste, takze si mohou dovolit dvoustavovy dopredny pruchod
//     R/S (R = vsechny dodge vysly prirozene, reroll netknuty; S = vysly,
//     ale reroll je pryc) a vraci PRESNOU pst. Tady se nepocita
//     pravdepodobnost, ale CENA VYBERU -- jina uloha, jine reseni.
//     ⛔ Zamena tehle dvojice uz tenhle projekt jednou stala korekci
//       (`cf8634e8`, 09.09.: "reroll se utrati az za SELHANY hod"). Kdo sem
//       priste sahne, at nekopiruje p² do `pathFailProb` ani R/S sem.
//
// ⚠️ Hrac BEZ dovednosti Dodge do vrstvy 1 NIKDY nevstoupi (prechod je za
//   `hasDodge`), takze cely beh je BIT ZA BITEM tentyz jednovrstvovy
//   Dijkstra jako pred touhle zmenou -- stejne poradi vybirani minima,
//   stejne klice, stejne `parent[]`. To je nosne: `nextStepTowardAdjacent`
//   je NASAZENA A UZ ZMERENA cesta M14b (viz cisla nize) a trpaslici se
//   nesmi pohnout ani o jednotku klice. Hlida to vlastni test.
// ⛔ GFI se NEDOTYKA -- `rerollAvailable=false` zustava. TYMOVY reroll je
//   sdileny zdroj napric celym tahem, jina a nedoresena uloha; zaparkovana
//   schvalne v `evidence/celotah_situace.md`, oddil `A7`. Neprepinat.
// ============================================================================
// ⭐⭐ P170 (uživatel 07.10.2026: „elfové by měli umět dodge na volné pole — což je 2 plus —
//   zkontroluj, že umějí volit cestu tak, aby uskočili do volného pole, i když cesta není tím
//   přímo vpřed — a toto by měli umět všichni“). NEUMĚLI: cena cesty byla „1 pole + P(pád) × 4
//   pole“, tedy jedno pole pohybu stálo stejně jako 25 % rizika turnoveru. Hráč AG 4 vedle
//   soupeře šel k cíli o 4 pole přímo přes jeho zónu (úhyb 3+ a pak 2+, pád 44 %), ačkoli ústup
//   do volného pole a oblouk o dvě pole delší stojí jediný úhyb na 2+ (17 %) — test
//   `RiskWeightedPath.DodgesIntoAFreeSquareAndGoesAroundEvenWhenThatIsNotStraightAhead`.
//   Pole pohybu, které hráč má, nestojí nic; hod ano. ⇒ DVĚ CENY:
//     kRiskSafeFirst  = 24 polí za jistý pád (1 pole ≈ 4 % rizika): úhyb 2+ = 4 pole oklikou,
//                       3+ = 8 polí; úhyb 2+ s přehozem z dovednosti Dodge (2,8 %) = 0,7 pole,
//                       takže hráč s Dodge uhýbá dál skoro zadarmo.
//     kRiskShortFirst = 4 (dosavadní): záloha. Hledání má rozpočet kroků a uzel si pamatuje jen
//                       nejlevnější cestu — s drahým rizikem může bezpečná oklika rozpočet
//                       vyčerpat a cíl se jeví nedosažitelný, i když kratší cesta přes hod vede.
//   Volající proto hledá napřed „bezpečně“ a teprve když tak k cíli nedojde, zopakuje hledání
//   se starou cenou (`searchRoutes` níže) — dosah hráče se tím nezmenšuje.
thread_local long g_offTurnSearches = 0;   // thread_local jako ostatní čítače souboru (review P349 L3)
thread_local int g_offTurnAllowed = 0;
// Hledání pro hráče strany, která není na tahu, se počítá (hlídač P349); všechna hledání souboru volají tohle.
inline void countOffTurn(const GameState& state, const Player& player) {
    if (state.phase == GamePhase::PLAY && player.teamSide != state.activeTeam && g_offTurnAllowed == 0) ++g_offTurnSearches;
}
static constexpr double kRiskSafeFirst = 24.0;
static constexpr double kRiskShortFirst = 4.0;
void riskWeightedDijkstra(const GameState& state, const Player& player,
                          int budget, Position blockedSquare,
                          int* key, int8_t* steps, int16_t* parent,
                          bool preferStraight = false, double kRiskMultiplier = kRiskSafeFirst,
                          int dodgeCap = 0) {
    constexpr int kScale = 100;     // 1 pole = 100 jednotek klice
    const int freeSteps = movementAfterStandUp(player);   // bez GFI
    const bool rerollAvailable = false;   // viz odduvodneni u puvodni funkce
    const bool hasDodge = player.hasSkill(SkillName::Dodge);
    // P94 (25.11.2026, nalezeno testem P157: hráč s Break Tackle si naplánoval dva úhyby po 2+, po prvním BT
    //   došel a strop ho zastavil v zóně): u hráče s Break Tackle znamená vrstva 1 „po prvním úhybu“ — Síla
    //   platí jen na první úhyb (move_handler.cpp, P77). S Dodge zároveň (v soupiskách nikdo) je ve vrstvě 1
    //   i přehoz Dodge brán jako utracený, i když ho Tackle na prvním úhybu zrušil — opatrně, přesnou cenu
    //   zvolené cesty počítá `chainFailProb`.
    const bool btLayer = breakTackleApplies(player);
    Player spentBt = player;
    spentBt.breakTackleUsedThisTurn = true;
    bool done[kNodeCount];
    for (int i = 0; i < kNodeCount; ++i) {
        key[i] = kInfCost; parent[i] = -1; done[i] = false; steps[i] = 127;
    }

    // OPRAVENO 8. 12. 2026 (review R11, nález 5) — hráč mimo hřiště (KO, dav; MCTS replay ho tak potká) startoval
    //   z gridIdx(-1,-1) = -27: zápis key[-27]/steps[-27] mimo pole na zásobníku a sousedé (0,0)… vypadali dosažitelní.
    //   Pojistka byla jen u jednoho volajícího (greedyExpandMacro); tady kryje všechna hledání (searchRoutes a spol.).
    if (!player.position.isOnPitch()) return;   // nic dosažitelné (key = kInfCost)
    // P349 hlídač (uživatel 8.12.: „kontrola zpomalení — co bude hlídat přímo situace, kdy se počítá místo čtení“): hledání cesty
    //   pro hráče strany, která NENÍ na tahu, oceňuje soupeřovu odpověď — ta se má číst. Čítá se, test chce nulu.
    countOffTurn(state, player);
    const int startIdx = gridIdx(player.position.x, player.position.y);
    key[startIdx] = 0;      // start je ve vrstve 0: reroll netknuty
    steps[startIdx] = 0;
    bool occupied[GRID_SIZE];
    markOccupied(state, occupied);

    for (;;) {
        int cur = -1, best = kInfCost;
        for (int i = 0; i < kNodeCount; ++i)
            if (!done[i] && key[i] < best) { best = key[i]; cur = i; }
        if (cur < 0) break;
        done[cur] = true;
        const int curSq = cur % GRID_SIZE;
        const int curLayer = cur / GRID_SIZE;
        Position curPos{static_cast<int8_t>(curSq % GRID_W),
                        static_cast<int8_t>(curSq / GRID_W)};
        if (steps[cur] >= budget) continue;
        const bool leavesZone = countTacklezones(state, curPos, player.teamSide) > 0;   // P346: jednou na uzel, ne na souseda
        // Přehoz Dodge smí jen ve vrstvě 0 a jen když ho soused s Tackle u OPOUŠTĚNÉHO pole neruší — závisí jen na curPos
        //   (P346 review: dřív u každého souseda).
        const bool dodgeRerollLive = leavesZone && hasDodge && curLayer == 0 &&
                                     !tackleNegatesDodgeReroll(state, player, curPos);

        for (auto& np : curPos.getAdjacent()) {
            if (!np.isOnPitch()) continue;
            if (np == blockedSquare) continue;    // blokovane pole se neprochazi
            if (occupied[gridIdx(np.x, np.y)]) continue;
            const int nSq = gridIdx(np.x, np.y);
            const int nStep = steps[cur] + 1;
            int risk = 0;
            int nLayer = curLayer;
            // ⛔⛔⛔ OPRAVA 10.09.2026: DODGE SE HAZI PRI VYSTUPU, NE PRI VSTUPU.
            //   Do dneska tu stalo `countTacklezones(state, np, ...)`, tedy
            //   brana na CILOVEM poli. Pravidla (rules_bb2016.txt r. 480-486)
            //   rikaji opak, a doslova:
            //     „In order to LEAVE a square that is in one or more opposing
            //      tackle zones, a player must dodge out of the square... you
            //      must ALWAYS make a Dodge roll when you leave a tackle zone;
            //      EVEN IF there aren't any tackle zones on the square you are
            //      moving to."
            //   ⇒ Brana je pole, ktere se OPOUSTI (`curPos`). Obtiznost se
            //     naopak bere z CILE (r. 503-505: „Per opposing tackle zone on
            //     the square that the player is dodging to +1") -- a to
            //     `calculateDodgeTarget(dest=np, source=curPos)` uz delalo
            //     spravne, takze se nemeni.
            // ⭐ NALEZENO pres K5: `pathFailProb` vracela pro ustup z kontaktu
            //   PRESNE 0,0000 pro AG 1..4, pritom resolver hazi 5+ az 2+ --
            //   protoze ustupove pole je z definice mimo vsechny tacklezony,
            //   takze „vstupni" brana na nem neuctovala NIC.
            //   ⇒ Model pod-ocenoval UTEKY a pre-ocenoval PRIBLIZENI.
            // ⚠️ Meni to nasazenou cestu M14b, ale je to PRAVIDLOVA oprava
            //   (FRONTA A: „vady prubezne, bez ohledu na deltu"), ne taktika.
            //   `estimateApproachFailChance` uz to melo spravne (`cur`).
            if (leavesZone) {
                // `calculateDodgeTarget` uz vraci cil clampnuty do [2,6],
                // takze P_fail sama od sebe padne do [1/6, 5/6].
                const int dodgeTarget = calculateDodgeTarget(state, (btLayer && curLayer == 1) ? spentBt : player,
                                                             /*dest=*/np, /*source=*/curPos);
                if (btLayer) nLayer = 1;              // první úhyb Break Tackle spotřebuje
                // P157a (uživatel 25.11.2026: „1 ano“): strop úhybu (P149) je ZAKÁZANÁ HRANA, ne až zákaz
                //   hotové cesty — dřív se vybrala cesta přes úhyb 4+ (cena jen ~2 pole) a chůze ji pak
                //   odmítla, i když bezpečná obchůzka o 3+ pole existovala.
                if (dodgeCap > 0 && dodgeTarget >= dodgeCap) continue;
                const double pFail = (dodgeTarget - 1) / 6.0;
                // Reroll se smi vzit jen ve vrstve 0 a jen kdyz ho soused
                // s Tackle u OPOUSTENEHO pole nerusi (`curPos`, ne `np` --
                // dodge se hazi pri VYSTUPU z tacklezony, r. 8566-8571).
                double priced = pFail;
                if (dodgeRerollLive) {
                    priced = pFail * pFail;
                    nLayer = 1;                 // pravo se tu povazuje za utracene
                }
                risk += static_cast<int>(std::lround(priced * kRiskMultiplier * kScale));
            }
            // GFI marginalne: kolik pole navic PRIDA k riziku uz naplanovane
            // sekvence. Strop je hracuv skutecny `maxGfiSquares` (2, se
            // Sprintem 3).
            const int gfiCap = maxGfiSquares(player);
            const int gfiBefore = std::clamp(steps[cur] - freeSteps, 0, gfiCap);
            const int gfiAfter  = std::clamp(nStep      - freeSteps, 0, gfiCap);
            if (gfiAfter > gfiBefore) {
                const double dFail =
                    gfiSequenceFailProb(gfiAfter,  rerollAvailable, state.weather) -
                    gfiSequenceFailProb(gfiBefore, rerollAvailable, state.weather);
                risk += static_cast<int>(std::lround(dFail * kRiskMultiplier * kScale));
            }
            const int nIdx = nLayer * GRID_SIZE + nSq;
            if (done[nIdx]) continue;
            const int diagBias = (preferStraight && np.x != curPos.x && np.y != curPos.y) ? 1 : 0;
            const int nk = key[cur] + kScale + risk + diagBias;
            if (nk < key[nIdx]) {
                key[nIdx] = nk;
                steps[nIdx] = static_cast<int8_t>(nStep);
                parent[nIdx] = static_cast<int16_t>(cur);
            }
        }
    }
}

// Levnejsi z obou vrstev pole `sq` -- vraci INDEX UZLU (tedy uz s vrstvou,
// aby na nem slo backtrackovat `parent[]`), nebo -1 kdyz je pole
// nedosazitelne v obou. Pri PRESNE stejne cene vyhrava vrstva 0; hrac bez
// dovednosti ma vrstvu 1 celou na `kInfCost`, takze mu to vzdy vrati presne
// to, co vracel jednovrstvovy kod.
// ============================================================================
// ⭐ ODSUN OD NOSICE JE SOUCAST VYBERU POLE DOSEDNUTI (B-ROUND / pripad 1,
//   10.09.2026). Uzivatel: "predřaď ten blitz s vyberem odkud, at jej odsuneš
//   od nosiče."
//   Zaver 25.08. ke stejne polozce: "vyber blitzu neni jen »kdo × koho«, ale
//   »z KTEREHO POLE« -- smer odsunu je soucast rozhodnuti."
//
// Mechanismus: pole dosednuti `L` urcuje utocnou linii `L->T` a odstrceni jde
// po ni dozadu, takze `L` FIXUJE MNOZINU kandidatu na odsun (rovne vzad + dva
// sousedi, `getPushbackSquares`). `pushDestScore` (P9c, block_handler.cpp,
// nasazeno 08.09.) uz mezi TEMI kandidaty vybira nejlepsi, jeho PRIMARNI
// kriterium je vzdalenost cile odsunu od NASEHO nosice se stropem 4. Tady se
// tedy `L` oceni tim, co z nej P9c NEJLEPE dokaze vytezit -- stejne kriterium,
// jen o vrstvu vys.
// ⚠️ Hypoteza (moje, ne merena): druhotne z toho tez padne telo blitzujiciho na
//   uhloprícku klece (`evidence/cage_built_20260910.md`: 0 rohu ve 33,1 % kol,
//   pritom vlastni telo sousedi s nosicem v 79,2 % -- tela jsou, jen ne na
//   uhloprickach). Nemereno, netvrdit jako nalez.
//
// ⛔⛔ TOHLE JE TIEBREAK, NE NOVA OPTIMALIZACE. `nextStepTowardAdjacent` je
//   nasazena a UZ ZMERENA cesta M14b; cena cesty zustava STRIKTNE primarni a
//   preference rozhoduje VYHRADNE pri PRESNE stejnem `key`. Bez vlastniho
//   nosice na hristi je funkce nula ⇒ chovani BIT ZA BITEM tehoz. Hlidaji to
//   dva plosne zamky v `test_pathfinder.cpp` (bez mice / mic u soupere).
static const Player* ourCarrierForPush(const GameState& state, const Player& mover) {
    if (!state.ball.isHeld || state.ball.carrierId <= 0) return nullptr;
    const Player& c = state.getPlayer(state.ball.carrierId);
    if (c.teamSide != mover.teamSide || !c.isOnPitch()) return nullptr;
    if (c.id == mover.id) return nullptr;   // nosic blitzujici sam sebe neodsouva
    return &c;
}

// Nejlepsi dosazitelna vzdalenost odsunu od nosice, kdyz se utoci z `from` na
// `target`. Strop 4 je STEJNY jako v `pushDestScore` -- za nim je odsunuty hrac
// od mice tak ci tak mimo dosah a dalsi tlaceni nekupuje nic.
static int pushAwayScore(Position from, Position target, Position carrierPos) {
    Position cand[3];
    const int n = getPushbackSquares(from, target, cand);
    int best = 0;
    for (int i = 0; i < n; ++i) {
        const int d = std::min(std::max(std::abs(cand[i].x - carrierPos.x),
                                        std::abs(cand[i].y - carrierPos.y)), 4);
        if (d > best) best = d;
    }
    return best;
}

inline int bestLayerIdx(const int* key, int sq) {
    const int a = key[sq], b = key[GRID_SIZE + sq];
    if (a >= kInfCost && b >= kInfCost) return -1;
    return (b < a) ? (GRID_SIZE + sq) : sq;
}

// P170: hledání cest „bezpečně napřed“. `reached(key, steps)` říká, jestli hledání dosáhlo
// toho, co volající potřebuje; když ne, hledá se znovu se starou cenou rizika (kratší cesta
// přes hod). Jedno místo pro všechny volající, aby chůze i její ocenění četly tutéž cestu.
template <typename Reached>
void searchRoutes(const GameState& state, const Player& player, int budget, Position blockedSquare,
                  int* key, int8_t* steps, int16_t* parent, bool preferStraight, Reached reached,
                  int dodgeCap = 0) {
    riskWeightedDijkstra(state, player, budget, blockedSquare, key, steps, parent, preferStraight,
                         (cageFeatureOn(kFeatPathRisk) ? kRiskSafeFirst : kRiskShortFirst), dodgeCap);
    if (reached(key, steps)) return;
    riskWeightedDijkstra(state, player, budget, blockedSquare, key, steps, parent, preferStraight,
                         kRiskShortFirst, dodgeCap);
}

// Nejmenší vzdálenost k `target`, na kterou hledání došlo (pro chůzi „co nejblíž“).
int closestReached(const int* key, Position target, int startIdx) {
    int best = 1000;
    for (int i = 0; i < kNodeCount; ++i) {
        const int sq = i % GRID_SIZE;
        if (key[i] >= kInfCost || sq == startIdx) continue;
        const Position p2{static_cast<int8_t>(sq % GRID_W), static_cast<int8_t>(sq / GRID_W)};
        best = std::min(best, static_cast<int>(p2.distanceTo(target)));
    }
    return best;
}
} // namespace

// Cílový uzel doběhu blitzu: nejlevnější dosažitelné pole VEDLE cíle (při shodě to, odkud
// odtlačení míří od našeho nosiče). Jedno místo pro chůzi (`nextStepTowardAdjacent`) i pro
// kontrolu cesty (`worstDodgeOnBlitzApproach`, P149) — aby obě četly TUTÉŽ cestu.
// `costOnlyIdx` = uzel podle samotné ceny (pro čítač, kolikrát shodu rozhodl nosič).
static int pickAdjacentGoalNode(const GameState& state, const Player& player, Position target,
                                int budget, const int* key, const int8_t* steps,
                                const Player*& carrierOut, int& costOnlyIdx) {
    const int startIdx = gridIdx(player.position.x, player.position.y);
    const Player* carrier = ourCarrierForPush(state, player);
    carrierOut = carrier;
    int bestIdx = -1, bestKey = kInfCost, bestTie = -1;
    costOnlyIdx = -1;
    for (int i = 0; i < kNodeCount; ++i) {
        const int sq = i % GRID_SIZE;
        if (key[i] >= kInfCost || sq == startIdx) continue;
        if (steps[i] > budget - 1) continue;
        Position p2{static_cast<int8_t>(sq % GRID_W), static_cast<int8_t>(sq / GRID_W)};
        if (p2.distanceTo(target) != 1) continue;
        const int tie = carrier ? pushAwayScore(p2, target, carrier->position) : 0;
        if (key[i] < bestKey || (key[i] == bestKey && tie > bestTie)) {
            bestKey = key[i]; bestIdx = i; bestTie = tie;
        }
        if (costOnlyIdx < 0 || key[i] < key[costOnlyIdx]) costOnlyIdx = i;
    }
    return bestIdx;
}

// `countDiag` = false: dotaz (P149), čítače chůze se nemění.
static bool nextStepTowardAdjacentImpl(const GameState& state, const Player& player,
                                       Position target, Position& outStep, bool countDiag,
                                       int dodgeCap = 0) {
    const int budget = movementAfterStandUp(player) + maxGfiSquares(player);
    if (budget <= 0) return false;

    // ⭐⭐ CENA KROKU = 1 POLE + K ZA TACKLEZONU (M14b, 01.09.2026).
    //   ZMERENO, ne odhadnuto: z vyhozenych blitzu je 2 953 z 3 420 (86 %)
    //   TURNOVER PRI DOBEHU -- blitzujici vlezl do tacklezony, hodil dodge
    //   nebo GFI a slozil se. Ne "nedosel", ale "po ceste zahodil kolo".
    //   ⛔ Puvodni `pickApproachStep` ma skore `vzdalenost*100 + TZ*12`, takze
    //     vzdalenost prevazi STOKRAT: chuze vleze do tacklezony, aby se
    //     priblizila o JEDNO pole, a vymeni jisty krok za ~1/3 sanci na
    //     ztratu kola.
    //   ⛔ A proto nepomohla ani prvni verze teto funkce (lexikograficka):
    //     minimalizovala TZ jen mezi STEJNE DLOUHYMI cestami, delsi ale
    //     bezpecnou cestu vzit neumela -- a presne o tu tady jde.
    //   ⇒ K = 2: krok do tacklezony stoji jako dve pole navic. Neni to ladici
    //     parametr, je to pomer rizika: dodge na 4+ pada ve tretine pripadu
    //     a stoji CELE KOLO, kdezto pole navic nestoji nic, dokud je rozpocet.
    //   ⚠️ DELKA se hlida ZVLAST (`steps <= budget`), takze zdrazeni nikdy
    //     nepovoli cestu, na kterou hrac nema pohyb -- a kdyz je tacklezona
    //     NEVYHNUTELNA, projde se, protoze levnejsi varianta neexistuje.
    // ⛔⛔ GFI NENI ZADARMO (nalez 01.09., druhe mereni). Prvni verze te ceny
    //   brala pole navic jako bezplatne -- jenze pole ZA HRANICI MA je Go For
    //   It a pada v sestine pripadu. Chuze proto uhnula tacklezone a misto
    //   dodge hodila GFI: turnovery pri dobehu 2 953 -> 3 107, tedy RIZIKO SE
    //   PRESUNULO, ne zmizelo. Cena kroku musi znat OBOJI.
    //   Pomer: dodge na 4+ pada ~1/3, GFI na 2+ pada 1/6 => tacklezona je
    //   zhruba dvakrat drazsi nez GFI. Odtud 2 a 1, ne z ladeni.
    //
    // ⛔⛔⛔ PAUSALNI CENA BYLA CHYBA -- ZMERENO (M14b, 08.09.2026).
    //   Parove A/B, 4 800 dvojic dw-dw (`ab_m14b_20260907/`):
    //   DELTA −0,0170 ± 0,0062 SE = −2,72 σ, 95% CI [−0,0292; −0,0048].
    //   Rameno tedy neni "bez ucinku", ono SKODI -- a mechanismus je znamy:
    //   `kTzCost` i `kGfiCost` byly PLOSNE, nezavisle na skutecnem riziku TOHO
    //   pole. Dodge na 3+ (pada 1/6) stal presne tolik co dodge na 6+ (pada
    //   5/6), takze chuze platila dve pole obchazky i za pole, ktere ji
    //   ohrozovalo sestinou. Obchazky byly prilis caste a prilis drahe.
    //
    //   ⭐ OPRAVA: cena rizika je PRAVDEPODOBNOSTNI, ne pausalni --
    //   cena = P(neuspech) * kRiskMultiplier v "polich". Vzorec (multiplikator
    //   4.0, reroll natvrdo false, GFI marginalne) ted zije ve sdilenem jadru
    //   `riskWeightedDijkstra` vyse -- historie kalibrace (6.0 -> 4.0, spatny
    //   vypocet 1/3 vs 1/2) zustava zapsana tam.
    //
    //   09.09.2026: zobecneno na OBECNY pohyb pres `nextStepToward` nize --
    //   W-GFI sonda ukazala, ze `movePlayerToward` (REPOSITION/SCORE/
    //   HAND_OFF_SCORE) mel tutez tridu vady (hladovy vyber bez pameti cesty).
    // ⭐ Pole jsou DVOUVRSTVOVA (reroll netknuty / utraceny) -- viz komentar
    //   u `riskWeightedDijkstra`. Index je UZEL, ne pole; pole = `i % GRID_SIZE`.
    int key[kNodeCount];            // cena (pole + riziko)
    int8_t steps[kNodeCount];       // ciste pole -- na tohle se vaze rozpocet
    int16_t parent[kNodeCount];
    searchRoutes(state, player, budget, /*blockedSquare=*/target, key, steps, parent,
                 /*preferStraight=*/false, [&](const int* k, const int8_t* st) {
                     for (int i = 0; i < kNodeCount; ++i) {       // došlo na pole vedle cíle?
                         const int sq = i % GRID_SIZE;
                         if (k[i] >= kInfCost || st[i] > budget - 1) continue;
                         const Position p2{static_cast<int8_t>(sq % GRID_W), static_cast<int8_t>(sq / GRID_W)};
                         if (p2 != player.position && p2.distanceTo(target) == 1) return true;
                     }
                     return false;
                 }, dodgeCap);
    const int startIdx = gridIdx(player.position.x, player.position.y);

    // Cilove pole: sousedi s `target` a v rozpoctu zbyva pole na BLOK
    // (r. 549-550, "the block costs one square of movement"). Obe vrstvy
    // soutezi ve TOMTEZ cyklu, takze "levnejsi z vrstev" vyjde samo -- a
    // zaroven se rozpocet hlida na KAZDE vrstve zvlast.
    // ⭐ Pri PRESNE stejne cene rozhoduje SMER ODSUNU -- viz `pushAwayScore`
    //   vyse. `carrier == nullptr` (nemame mic, nosic je mimo hriste, nebo je
    //   to blitzujici sam) ⇒ vsechna `tie` jsou 0, prvni nalezene minimum tedy
    //   vyhrava presne jako pred touhle zmenou.
    const Player* carrier = nullptr;
    int costOnlyIdx = -1;
    const int bestIdx = pickAdjacentGoalNode(state, player, target, budget, key, steps, carrier, costOnlyIdx);
    if (bestIdx < 0) return false;
    if (carrier && countDiag) {
        ++g_blitzPushTieEligible;
        if (bestIdx != costOnlyIdx) ++g_blitzPushTieFlips;
    }

    int idx = bestIdx;
    while (parent[idx] != -1 && parent[idx] != startIdx) idx = parent[idx];
    if (parent[idx] != startIdx) return false;
    outStep = Position{static_cast<int8_t>((idx % GRID_SIZE) % GRID_W),
                       static_cast<int8_t>((idx % GRID_SIZE) / GRID_W)};
    if (countDiag) {
        const Position greedy = pickApproachStep(state, player, player.position, target);
        if (greedy != outStep) ++g_blitzPathPicks;
    }
    return true;
}

bool nextStepTowardAdjacent(const GameState& state, const Player& player,
                            Position target, Position& outStep, int dodgeCap) {
    return nextStepTowardAdjacentImpl(state, player, target, outStep, /*countDiag=*/true, dodgeCap);
}

// ⭐ JEDNO MÍSTO přehrání doběhu blitzu (review P227 23.10.2026, H1): dřív tři kopie téže smyčky
//   a jen jedna z nich spotřebovávala Break Tackle — `blitzLandingSquare` tak po prvním úhybu hledala
//   další krok, jako by Break Tackle pořád měl, a mohla předpovědět jiné pole dopadu než hra.
// Přehrává SMYČKU HRY, ne jedno hledání: blitz v action_resolver.cpp po KAŽDÉM kroku hledá znovu
// (`nextStepTowardAdjacent`). Jedno hledání s celým řetězem se s chůzí rozcházelo (review 06.10.,
// fuzz 30 000 pozic: 337 úniků) — Break Tackle platí jen na první úhyb (move_handler.cpp, P77),
// vrstva rerollu dovednosti Dodge se po kroku počítá od začátku a shody cen se po kroku rozhodnou
// jinak. Proto kopie stavu, krok bez kostek, znovu hledat.
// `onStep(sim, walker, next, dodge)` se volá před každým krokem; vrátí-li false, přehrání končí (Stopped).
enum class ApproachEnd { Reached, NoPath, Stopped };
template <class OnStep>
static ApproachEnd replayBlitzApproach(const GameState& state, const Player& player, Position target,
                                       Position& landing, int& steps, OnStep onStep, int dodgeCap = 0,
                                       bool surfSquare = true) {
    steps = 0;
    landing = player.position;
    // OPRAVENO 20.12.2026 (kontrola P389 č. 3, LOW): i hráč už vedle cíle musí mít rozpočet na blok (pole pohybu nebo
    //   GFI, jako konec funkce) — zakořeněný (MA 0, bez GFI) hlásil „dojde“, hra mu blitz nenabídne a blok nehodí.
    if (player.position.distanceTo(target) <= 1)
        return movementAfterStandUp(player) + maxGfiSquares(player) >= 1 ? ApproachEnd::Reached : ApproachEnd::NoPath;
    GameState sim = state.clone();
    Player& w = sim.getPlayer(player.id);
    if (w.state == PlayerState::PRONE) {     // vstání: rozpočet má jedno místo (ř. 690-695)
        w.movementRemaining = static_cast<int8_t>(movementAfterStandUp(player));
        w.state = PlayerState::STANDING;
    }
    auto step = [&](Position next) {
        const bool dodge = countTacklezones(sim, w.position, w.teamSide) > 0;
        if (!onStep(sim, w, next, dodge)) return false;
        // Spotřeba Break Tackle přesně jako move_handler.cpp (P77): první úhyb, kde Síla nahradí Obratnost.
        if (dodge) spendBreakTackleOnDodge(w);
        w.position = next;
        --w.movementRemaining;               // jako move_handler.cpp: při GFI do záporu (dřív se zastavilo na 0)
        ++steps;
        landing = w.position;
        return true;
    };
    // P379: napřed na pole rány do davu (jako chůze hry v action_resolver.cpp), pak běžný doběh.
    Position surf;
    if (surfSquare && surfBlitzSquare(sim, w, target, dodgeCap, surf)) {
        for (int guard = 0; guard < 24 && w.position != surf; ++guard) {
            Position next;
            if (!nextStepToward(sim, w, surf, w.movementRemaining + maxGfiSquares(w), Position{-1, -1}, next)) break;
            if (!step(next)) return ApproachEnd::Stopped;
        }
    }
    for (int guard = 0; guard < 24 && w.position.distanceTo(target) > 1; ++guard) {
        Position next;
        if (!nextStepTowardAdjacentImpl(sim, w, target, next, /*countDiag=*/false, dodgeCap)) return ApproachEnd::NoPath;
        if (!step(next)) return ApproachEnd::Stopped;
    }
    // OPRAVENO 19.12.2026 (nezávislá kontrola A4+P380, nález 1): „dojde“ hlásilo i doběh s vyčerpaným pohybem i GFI —
    //   blok v blitzu stojí jedno pole (ř. 550; block_handler „No movement and no GFI left: no block is thrown“), hra
    //   tam blok nehodí. Teď Reached jen s rozpočtem aspoň na jeden krok (pohyb + zbylé GFI).
    if (w.position.distanceTo(target) != 1) return ApproachEnd::NoPath;
    return w.movementRemaining + maxGfiSquares(w) >= 1 ? ApproachEnd::Reached : ApproachEnd::NoPath;
}

thread_local int g_blitzDodgeCap = 0;
void setBlitzDodgeCap(int cap) { g_blitzDodgeCap = cap; }
int blitzDodgeCap() { return g_blitzDodgeCap; }

// P149 (06.10.2026): vede doběh blitzu k cíli přes úhyb na `cap`+ a horší?
// Čítače chůze se tu nepočítají — je to dotaz, ne tah. Nedojde-li hráč, vrací false
// (takový blitz hra neprovede; vyřazuje ho volající).
bool blitzApproachHitsDodgeCap(const GameState& state, const Player& player, Position target,
                               int cap, bool* reachesOut) {
    Position landing;
    int steps = 0;
    const ApproachEnd end = replayBlitzApproach(state, player, target, landing, steps,
        [&](const GameState& sim, const Player& w, Position next, bool dodge) {
            return !(dodge && calculateDodgeTarget(sim, w, next, w.position) >= cap);
        }, /*dodgeCap=*/cap);   // P157a: doběh hledá s týmž stropem jako hra (`setBlitzDodgeCap`)
    if (reachesOut) *reachesOut = end != ApproachEnd::NoPath;
    return end == ApproachEnd::Stopped;
}


// Viz pathfinder.h -- 09.09.2026, zobecneni M14b pro OBECNY pohyb
// (`movePlayerToward`, macro_actions.cpp). `budget` je EXPLICITNI parametr
// (ne odvozeny z hrace), protoze volajici (napr. W-GFI rameno) muze chtit
// mensi rozpocet, nez je hracovo absolutni `maxGfiSquares`.
//
// ⭐ NEJDE JEN O "presny cil, jinak selhat" -- nekterym volajicim (REPOSITION
//   na geometricky, dosud neopravovany cil, viz W-CIL v task_queue.md) se
//   dnes vydavaji cile, ktere mohou byt obsazene. Stara hladova chuze na to
//   reagovala priblizenim NA DORAZ (dokud neco nezastavilo pokrok), pak
//   selhala (smycka/limit). Aby BFS nahradila i tohle chovani a nejen
//   presny-cil pripad, hleda GLOBALNE nejblizsi dosazitelne pole -- misto
//   hadani krok po kroku, ktere osciluje.
bool nextStepToward(const GameState& state, const Player& player,
                    Position target, int budget, Position blockedSquare,
                    Position& outStep, int dodgeCap, bool endOutsideZones) {
    if (budget <= 0) return false;
    if (target == player.position) return false;   // volajici uz je na cili

    int key[kNodeCount];
    int8_t steps[kNodeCount];
    int16_t parent[kNodeCount];
    const int startIdx = gridIdx(player.position.x, player.position.y);
    // P170: bezpečně napřed; kratší cesta přes hod jen tehdy, když dovede BLÍŽ k cíli.
    riskWeightedDijkstra(state, player, budget, blockedSquare, key, steps, parent,
                        /*preferStraight=*/true, (cageFeatureOn(kFeatPathRisk) ? kRiskSafeFirst : kRiskShortFirst),
                        dodgeCap);
    if (bestLayerIdx(key, gridIdx(target.x, target.y)) < 0) {
        int key2[kNodeCount];
        int8_t steps2[kNodeCount];
        int16_t parent2[kNodeCount];
        riskWeightedDijkstra(state, player, budget, blockedSquare, key2, steps2, parent2,
                            /*preferStraight=*/true, kRiskShortFirst, dodgeCap);
        if (closestReached(key2, target, startIdx) < closestReached(key, target, startIdx)) {
            std::copy(key2, key2 + kNodeCount, key);
            std::copy(steps2, steps2 + kNodeCount, steps);
            std::copy(parent2, parent2 + kNodeCount, parent);
        }
    }

    const int curDist = player.position.distanceTo(target);
    // P157b: hráč, který do zóny vešel během tohoto přesunu (`hasMoved`), smí k nejbližšímu poli mimo zóny i „zpět“ —
    //   jinak žádné pole mimo zóny není blíž než on a zůstane v zóně stát (test P157Walk…: 13 případů). Kdo v zóně
    //   stál už na začátku, ne: nabídka (`walkCanStart`) by mu dala přesun k cíli, při kterém od cíle odejde
    //   (test PickerRankedByComputedChanceNotAgilityProxy).
    const bool leaveZone = endOutsideZones && player.hasMoved &&
                           countTacklezones(state, player.position, player.teamSide) > 0;
    int bestDist = leaveZone ? 1000 : curDist, bestKeyAmongTies = kInfCost, goalIdx = -1;
    for (int i = 0; i < kNodeCount; ++i) {
        const int sq = i % GRID_SIZE;
        if (key[i] >= kInfCost || sq == startIdx) continue;
        Position p2{static_cast<int8_t>(sq % GRID_W), static_cast<int8_t>(sq / GRID_W)};
        const int d = p2.distanceTo(target);
        // P157b (uživatel 25.11.: „2 ano“): když cíl nejde, chůze nekončí v zóně soupeře (zůstala by
        //   označená, na ránu) — „co nejblíž“ jen mezi poli mimo zóny.
        if (endOutsideZones && p2 != target && countTacklezones(state, p2, player.teamSide) > 0) continue;
        if (d < bestDist || (d == bestDist && key[i] < bestKeyAmongTies)) {
            bestDist = d; bestKeyAmongTies = key[i]; goalIdx = i;
        }
    }
    // OPRAVENO 3. 11. 2026 (P242) -- dřív stačilo pole ve STEJNÉ vzdálenosti jako teď (`bestDist` začíná
    //   na `curDist` a remíza se brala): u nedosažitelného cíle (partie 2: cíl obsadil spoluhráč, hráč stál
    //   vedle) šel hráč do strany, zpět, do strany… až do konce pohybu. Prohledávání vidělo všechna pole
    //   v rozpočtu; když žádné není blíž, krok nic nepřinese ⇒ zůstat stát.
    if (goalIdx < 0 || (!leaveZone && bestDist >= curDist)) return false;   // nic nezlepsi vzdalenost -- opravdu zaseknuto

    int idx = goalIdx;
    while (parent[idx] != -1 && parent[idx] != startIdx) idx = parent[idx];
    if (parent[idx] != startIdx) return false;
    outStep = Position{static_cast<int8_t>((idx % GRID_SIZE) % GRID_W),
                       static_cast<int8_t>((idx % GRID_SIZE) / GRID_W)};
    return true;
}

// 09.09.2026 (W-GFI gap oprava): delka NEJLEVNEJSI (riziko-vazene) cesty
// PRESNE na `target`, v ramci `budget` kroku -- -1 = nedosazitelne. Na
// rozdil od `nextStepToward` (ktery vraci jen dalsi krok) tohle vraci
// CELKOVY POCET KROKU, protoze volajici (W-GFI: kolik GFI poli chybi) ho
// potrebuje jako MERITKO, ne k chuzi. `preferStraight=true` shoduje se
// s tim, jakou cestu `nextStepToward` skutecne pouzije -- jinak by se
// merilo neco jineho, nez co pak walker udela.
int pathStepsToward(const GameState& state, const Player& player,
                    Position target, int budget, Position blockedSquare) {
    if (budget <= 0) return -1;
    if (target == player.position) return 0;

    int key[kNodeCount];
    int8_t steps[kNodeCount];
    int16_t parent[kNodeCount];
    searchRoutes(state, player, budget, blockedSquare, key, steps, parent, /*preferStraight=*/true,
                 [&](const int* k, const int8_t*) { return bestLayerIdx(k, gridIdx(target.x, target.y)) >= 0; });
    const int targetIdx = bestLayerIdx(key, gridIdx(target.x, target.y));
    if (targetIdx < 0) return -1;
    return steps[targetIdx];
}

// ⭐⭐⭐ 09.09.2026 (uzivatel: "riskantni dodge se ma taky vyhodnotit a
//   kdyztak neprovest"). CELKOVA pravdepodobnost neuspechu (turnover)
//   NEJLEVNEJSI cesty na `target` -- kombinuje VSECHNY tacklezone-dodge
//   kroky NA CESTE a GFI kroky, ne jen GFI. Zmereno (ab_wgfi sonda):
//   z granted-GFI turnoveru bylo DODGE 70,9 %, GFI jen 29,1 % -- W-GFI
//   rameno cenilo jen GFI a dodge riziko na sve vlastni ceste vubec
//   nevidelo. Nezavisle udalosti: P(fail) = 1 - prod(1-p_i) pres CELOU
//   cestu. -1.0 = nedosazitelne v rozpoctu.
// Pravděpodobnost neúspěchu už nalezené cesty do uzlu `targetIdx` (po `searchRoutes`). Jedno místo pro
// `pathFailProb` i výhled nosiče (P245), aby obě četly stejné riziko.
static double chainFailProb(const GameState& state, const Player& player, const int16_t* parent,
                            int targetIdx);

double pathFailProb(const GameState& state, const Player& player,
                    Position target, int budget, Position blockedSquare) {
    if (budget <= 0) return -1.0;
    if (target == player.position) return 0.0;

    int key[kNodeCount];
    int8_t steps[kNodeCount];
    int16_t parent[kNodeCount];
    searchRoutes(state, player, budget, blockedSquare, key, steps, parent, /*preferStraight=*/true,
                 [&](const int* k, const int8_t*) { return bestLayerIdx(k, gridIdx(target.x, target.y)) >= 0; });
    const int targetIdx = bestLayerIdx(key, gridIdx(target.x, target.y));
    if (targetIdx < 0) return -1.0;
    return chainFailProb(state, player, parent, targetIdx);
}

namespace {
// ⭐⭐⭐ M6/B3(a)-follow-up (10.09.2026): úhyby jedné cesty s přehozem z Dodge EXAKTNĚ (dvě stavové veličiny, jako
//   `estimateApproachFailChance`, macro_actions.cpp):
//     R = P(všechny dosavadní úhyby vyšly PŘIROZENĚ, přehoz netknutý)
//     S = P(všechny dosavadní úhyby vyšly, ale přehoz už je pryč)
//   Krok s přirozenou pst. selhání `p` (q = 1-p) a přípustností `e` (u opouštěného pole NENÍ soused s Tackle, ř. 8566-8571):
//     e:  S' = R*p*q + S*q ;  R' = R*q          !e: S' = S*q ;  R' = R*q
//   P(cesta prošla bez pádu na úhybu) = R + S. Hráč BEZ Dodge: jeden součin. Break Tackle (P77) platí jen na PRVNÍ úhyb.
// ⛔ NEZAMĚŇOVAT S APROXIMACÍ VE VÝBĚRU CESTY (`riskWeightedDijkstra`) — tohle je PRAVDĚPODOBNOST pro go/no-go.
// P349 (8.12.2026): jedno místo pro hledanou cestu (`chainFailProb`) i pro čtení (`readArrivalFail`).
struct DodgeRolls {
    const GameState& state;
    const Player& player;
    Player walker;
    const bool hasDodge;
    double plain = 1.0, live = 1.0, gone = 0.0;
    DodgeRolls(const GameState& s, const Player& p) : state(s), player(p), walker(p), hasDodge(p.hasSkill(SkillName::Dodge)) {}
    void leave(Position from, Position to) {
        const double pFail = (calculateDodgeTarget(state, walker, to, from) - 1) / 6.0;
        spendBreakTackleOnDodge(walker);
        const double q = 1.0 - pFail;
        if (!hasDodge) { plain *= q; return; }
        gone = tackleNegatesDodgeReroll(state, player, from) ? gone * q : live * pFail * q + gone * q;
        live *= q;                                                     // až PO S, které staré R potřebuje
    }
    double success() const { return hasDodge ? live + gone : plain; }
};

// GFI celé cesty: každé pole navíc je samostatný hod D6, na 1 pád (pravidla ř. 1701-1703) ⇒ úspěch (5/6)^n.
// OPRAVENO 8. 12. 2026 (P349) — `chainFailProb` násobil úspěch po krocích `1 − (F(k) − F(k−1))`, tedy přírůstkem
//   SELHÁNÍ, ne podmíněným úspěchem: u 2 GFI 71,8 % místo 69,4 %, chyba ve prospěch toho, kdo jde.
// P395a (22.12.2026): přehoz Sure Feet (ř. 8536-8541: jednou za kolo, vlastní přehoz hráče, ne týmový) — jeden přehoz na
//   celou řadu GFI (`gfiSequenceFailProb` s přehozem). Týmový přehoz dál ne (sdílený). Dřív vždy bez přehozu (repro gen5
//   800354: odhad 0,309, Monte Carlo se Sure Feet ~0,51).
static thread_local bool g_p395aSureFeet = true;
static thread_local long g_p395aAll[kP395aCounters] = {};
static thread_local long g_p395aReal[kP395aCounters] = {};
double gfiSuccess(const GameState& state, const Player& player, int steps) {
    const int gfi = std::clamp(steps - movementAfterStandUp(player), 0, maxGfiSquares(player));
    const bool sureFeet = player.hasSkill(SkillName::SureFeet) && !player.sureFeetRerollUsedThisTurn;
    if (gfi > 0 && g_p395aSureFeet) {
        ++g_p395aAll[0];
        if (sureFeet) ++g_p395aAll[1];
    }
    return 1.0 - gfiSequenceFailProb(gfi, /*rerollAvailable=*/sureFeet && g_p395aSureFeet, state.weather);
}

} // namespace

// Tentacles (ř. 8586-8595): při úhybu z pole vedle soupeře s Tentacles hází soupeř 2D6 + ST utíkajícího − ST chapadláka;
//   5 a méně ⇒ utíkající stojí a pohyb končí (blitz se nestane). Jako `checkTentacles` (move_handler.cpp): chytá jen
//   jeden, nejsilnější (`strongestTentaclesGrabber`, P394 — dřív první v pořadí `getAdjacent`), jeden hod na krok.
//   Vrací šanci, že hráč z `from` odejde.
double tentaclesEscape(const GameState& state, const Player& mover, Position from) {
    const Player* opp = strongestTentaclesGrabber(state, mover, from);
    if (!opp) return 1.0;
    const int need = 6 - mover.stats.strength + opp->stats.strength;   // 2D6 ≥ need ⇒ odejde
    int ways = 0;
    for (int a = 1; a <= 6; ++a)
        for (int b = 1; b <= 6; ++b) ways += (a + b >= need);
    return ways / 36.0;
}

double blitzApproachWalkFail(const GameState& state, const Player& player, Position target, int dodgeCap) {
    DodgeRolls dodges(state, player);
    double held = 1.0;   // OPRAVENO 20.12.2026 (kontrola P389 č. 4, L2): Tentacles drží — dřív se nepočítaly
    Position landing;
    int steps = 0;
    const ApproachEnd end = replayBlitzApproach(state, player, target, landing, steps,
        [&](const GameState& sim, const Player& w, Position next, bool dodge) {
            if (dodge) {
                dodges.leave(w.position, next);   // úhyb při výstupu z zóny (ř. 480-486), obtížnost z cíle
                held *= tentaclesEscape(sim, w, w.position);
            }
            return true;
        }, dodgeCap);
    if (end != ApproachEnd::Reached) return -1.0;
    // +1: blok v blitzu stojí pole pohybu, bez pohybu GFI s hodem (block_handler.cpp, ř. 550 pravidel).
    return 1.0 - held * dodges.success() * gfiSuccess(state, player, steps + 1);
}

static double chainFailProb(const GameState& state, const Player& player, const int16_t* parent,
                            int targetIdx) {
    const int startIdx = gridIdx(player.position.x, player.position.y);
    // Celá cesta od cíle zpět ke startu; `chain` nese INDEXY UZLŮ (pole + vrstva přehozu), pole je `% GRID_SIZE`.
    int chain[kNodeCount];
    int n = 0;
    for (int idx = targetIdx; idx != startIdx; idx = parent[idx]) {
        if (idx < 0 || n >= kNodeCount) return -1.0;  // nemělo by nastat při validním key[]
        chain[n++] = idx;
    }
    // Týmový přehoz se nepočítá (rerollAvailable natvrdo false, jako `riskWeightedDijkstra`): sdílený zdroj celého tahu,
    //   viz `evidence/celotah_situace.md` A7. Úhyb se hází při VÝSTUPU z tacklezóny (ř. 480-486), obtížnost z cíle.
    DodgeRolls dodges(state, player);
    Position cur = player.position;
    for (int i = n - 1; i >= 0; --i) {
        const int nSq = chain[i] % GRID_SIZE;
        const Position np{static_cast<int8_t>(nSq % GRID_W), static_cast<int8_t>(nSq / GRID_W)};
        if (countTacklezones(state, cur, player.teamSide) > 0) dodges.leave(cur, np);
        cur = np;
    }
    return 1.0 - dodges.success() * gfiSuccess(state, player, n);
}

// P418b1: hody nalezené cesty do uzlu `targetIdx` jednotlivě — týž průchod a tatáž čísla jako `chainFailProb`
//   (`success` = 1 − chainFailProb), jen bez čítačů P395a (měřidlo P418b nesmí měnit cizí čítače) a navíc seznam
//   úspěchů hodů, na které padne TÝMOVÝ přehoz (hod bez vlastního přehozu). Úhyby hráče s Dodge a GFI hráče se Sure
//   Feet v seznamu nejsou (vlastní přehoz; týmový jen po jeho spotřebě — vědomé podhodnocení, P418b návrh §1.4).
static PathRolls chainRolls(const GameState& state, const Player& player, const int16_t* parent, int targetIdx) {
    PathRolls out;
    const int startIdx = gridIdx(player.position.x, player.position.y);
    int chain[kNodeCount];
    int n = 0;
    for (int idx = targetIdx; idx != startIdx; idx = parent[idx]) {
        if (idx < 0 || n >= kNodeCount) return out;
        chain[n++] = idx;
    }
    DodgeRolls dodges(state, player);
    Position cur = player.position;
    for (int i = n - 1; i >= 0; --i) {
        const int nSq = chain[i] % GRID_SIZE;
        const Position np{static_cast<int8_t>(nSq % GRID_W), static_cast<int8_t>(nSq / GRID_W)};
        if (countTacklezones(state, cur, player.teamSide) > 0) {
            const double before = dodges.success();
            dodges.leave(cur, np);
            if (!dodges.hasDodge && before > 0.0) out.teamRerollable.push_back(dodges.success() / before);
        }
        cur = np;
    }
    const int gfi = std::clamp(n - movementAfterStandUp(player), 0, maxGfiSquares(player));
    const bool sureFeet = player.hasSkill(SkillName::SureFeet) && !player.sureFeetRerollUsedThisTurn &&
                          g_p395aSureFeet;
    if (!sureFeet)
        for (int g = 0; g < gfi; ++g)
            out.teamRerollable.push_back(1.0 - gfiSequenceFailProb(1, false, state.weather));
    out.success = dodges.success() * (1.0 - gfiSequenceFailProb(gfi, sureFeet, state.weather));
    out.steps = n;
    return out;
}

PathRolls pathRolls(const GameState& state, const Player& player, Position target, int budget,
                    Position blockedSquare) {
    PathRolls out;
    if (target == player.position) { out.success = 1.0; out.steps = 0; return out; }
    if (budget <= 0) return out;
    int key[kNodeCount];
    int8_t steps[kNodeCount];
    int16_t parent[kNodeCount];
    searchRoutes(state, player, budget, blockedSquare, key, steps, parent, /*preferStraight=*/true,
                 [&](const int* k, const int8_t*) { return bestLayerIdx(k, gridIdx(target.x, target.y)) >= 0; });
    const int targetIdx = bestLayerIdx(key, gridIdx(target.x, target.y));
    if (targetIdx < 0) return out;
    return chainRolls(state, player, parent, targetIdx);
}

PathRolls endzoneRolls(const GameState& state, const Player& player, int budget, Position* square) {
    PathRolls best;
    const int ezX = (player.teamSide == TeamSide::HOME) ? 25 : 0;
    if (player.position.x == ezX) { best.success = 1.0; best.steps = 0; if (square) *square = player.position; return best; }
    if (budget <= 0 || std::abs(player.position.x - ezX) > budget) return best;
    int key[kNodeCount];
    int8_t steps[kNodeCount];
    int16_t parent[kNodeCount];
    // týž spouštěč druhého hledání jako `carrierNextTurnOutlook` (některé pole zóny dosažitelné)
    searchRoutes(state, player, budget, Position{-1, -1}, key, steps, parent, /*preferStraight=*/true,
                 [&](const int* k, const int8_t*) {
                     for (int y = 0; y < GRID_H; ++y) if (bestLayerIdx(k, gridIdx(ezX, y)) >= 0) return true;
                     return false;
                 });
    bool occupied[GRID_SIZE];
    markOccupied(state, occupied);
    double bestB = -1.0;
    for (int y = 0; y < GRID_H; ++y) {
        if (occupied[gridIdx(ezX, y)]) continue;
        const int idx = bestLayerIdx(key, gridIdx(ezX, y));
        if (idx < 0) continue;
        const PathRolls r = chainRolls(state, player, parent, idx);
        if (r.success < 0.0) continue;
        double b = 0.0;   // pořadí shodných: víc ze sdíleného přehozu
        for (double s : r.teamRerollable) b += 1.0 - s;
        if (r.success > best.success + 1e-12 || (std::abs(r.success - best.success) <= 1e-12 && b > bestB)) {
            best = r;
            bestB = b;
            if (square) *square = Position{static_cast<int8_t>(ezX), static_cast<int8_t>(y)};
        }
    }
    return best;
}

// ⭐ P349 (uživatel 8.12.2026: „hledání cest jsem vždy chtěl nahradit nejnebezpečnějším číslem bez složitých výpočtů“ —
//   „1 ano“; doktrína 3.9. „nejhorší případ se čte, ne hledá“). Šance, že hráč NEDOJDE na `target`, ČTENÁ, ne hledaná:
//   jen hody, kterým se žádná cesta nevyhne —
//     GFI podle vzdálenosti (Čebyšev, bez objížděk);
//     úhyb ze startu, stojí-li v naší zóně (nejlehčí první krok, který ho k cíli nevzdálí za rozpočet);
//     úhyb do cíle, jsou-li VŠECHNA pole, odkud na cíl může vstoupit, v zóně (mezera v kleci; nejlehčí z nich).
//   Úhyby po cestě, těla v cestě a objížďky se nepočítají ⇒ číslo je VŽDY ≤ hledané selhání (nebezpečnější pro nás).
//   Co tím chybí (druhá řada těl, dlouhá objížďka), patří k měření, ne k odhadu. −1 = dál než rozpočet nebo neprojde.
double readArrivalFail(const GameState& state, const Player& player, Position target, int budget) {
    const Position start = player.position;
    if (!start.isOnPitch() || !target.isOnPitch()) return -1.0;
    const int d = start.distanceTo(target);
    if (d == 0) return 0.0;                                            // už tam stojí (i s nulovým rozpočtem)
    if (budget <= 0 || d > budget) return -1.0;
    const TeamSide side = player.teamSide;
    const bool startMarked = countTacklezones(state, start, side) > 0;
    // Z kandidátů na úhyb ten, po kterém hráč projde NEJSPÍŠ (ne nejnižší číslo: přehoz z Dodge může Tackle u jednoho
    //   pole zrušit a u jiného ne) — jinak by čtené číslo mohlo vyjít pod hledané.
    auto easiest = [](const DodgeRolls& before, Position from, Position to, double& bestPass, Position& bestFrom,
                      Position& bestTo) {
        DodgeRolls trial = before;
        trial.leave(from, to);
        if (trial.success() > bestPass) { bestPass = trial.success(); bestFrom = from; bestTo = to; }
    };
    double pass = -1.0;                                                // nejlepší šance projít přes obě možnosti
    // (1) první krok rovnou na cíl (sousedí): jediný hod je úhyb ze startu, stojí-li v zóně
    if (d == 1) {
        DodgeRolls r(state, player);
        if (startMarked) r.leave(start, target);
        pass = r.success() * gfiSuccess(state, player, 1);
    }
    // (2) přes jiná pole (aspoň max(d, 2) kroků): úhyb ze startu na nejlehčí první pole a úhyb do cíle, jsou-li VŠECHNA pole,
    //   odkud na cíl lze vstoupit, v zóně (mezera v kleci). Kroky mezi tím se nečtou (objížďka, úhyby po cestě).
    const int viaSteps = std::max(d, 2);
    if (viaSteps <= budget) {
        DodgeRolls r(state, player);
        bool ok = true;
        if (startMarked) {
            double p1 = -1.0;
            Position from{-1, -1}, to{-1, -1};
            for (const Position& n : start.getAdjacent())
                if (n.isOnPitch() && n != target && !state.getPlayerAtPosition(n) && 1 + n.distanceTo(target) <= budget)
                    easiest(r, start, n, p1, from, to);
            if (to.x < 0) ok = false; else r.leave(from, to);
        }
        bool anyFree = false, anyIn = false;
        double p2 = -1.0;
        Position from{-1, -1}, to{-1, -1};
        for (const Position& m : target.getAdjacent()) {
            if (!ok) break;
            if (!m.isOnPitch() || m == start || state.getPlayerAtPosition(m) || 1 + start.distanceTo(m) > budget) continue;
            anyIn = true;
            if (countTacklezones(state, m, side) == 0) { anyFree = true; break; }
            easiest(r, m, target, p2, from, to);
        }
        if (ok && anyIn) {
            if (!anyFree) r.leave(from, to);
            pass = std::max(pass, r.success() * gfiSuccess(state, player, viaSteps));
        }
    }
    return pass < 0.0 ? -1.0 : 1.0 - pass;
}

// P245: pole, kam hráč v tomto tahu dojde bez hodu (bez úhybu i bez GFI).
void diceFreeReach(const GameState& state, const Player& player, std::vector<Position>& out) {
    out.clear();
    const int budget = movementAfterStandUp(player);
    if (budget <= 0) return;
    int key[kNodeCount];
    int8_t steps[kNodeCount];
    int16_t parent[kNodeCount];
    searchRoutes(state, player, budget, Position{-1, -1}, key, steps, parent, /*preferStraight=*/true,
                 [](const int*, const int8_t*) { return true; });
    bool occupied[GRID_SIZE];
    markOccupied(state, occupied);
    for (int sq = 0; sq < GRID_SIZE; ++sq) {
        const int idx = bestLayerIdx(key, sq);
        if (idx < 0 || steps[idx] > budget) continue;
        const Position p2{static_cast<int8_t>(sq % GRID_W), static_cast<int8_t>(sq / GRID_W)};
        if (p2 == player.position || occupied[sq]) continue;
        if (chainFailProb(state, player, parent, idx) > 0.0) continue;
        out.push_back(p2);
    }
}

// Hráč na začátku svého příštího tahu: plný pohyb, Break Tackle znovu (P245, P302). P305: jedno místo pro obě měřidla.
// OPRAVENO 17.11.2026 (P304 bod 5) — zakořeněnému se tu vracel plný pohyb. Pravidla ř. 8574-8576: zakořeněný má MA 0
//   „for the rest of the drive“ (nebo do sražení).
static Player nextTurnSelf(const Player& p) {
    Player w = p;
    w.movementRemaining = static_cast<int8_t>(w.rooted && extraFeatureOn(kP304bActivation) ? 0 : w.stats.movement);
    w.breakTackleUsedThisTurn = false;
    w.sureFeetRerollUsedThisTurn = false;   // P395a: příští tah = Sure Feet znovu (ř. 8541 „once per turn“)
    return w;
}

// P304 bod 5 (uživatel 17.11.2026): šance, že hráč `w` (z `nextTurnSelf`) v příštím tahu vůbec vykročí — hody velkého
// hráče na začátku akce (ř. 8573 „immediately after declaring an Action“) a vstávání pod MA 3 na 4+ (ř. 690-695).
// Přehoz se nepočítá (týmový je sdílený, jako u zvednutí). Blood Lust akci nezastaví (kousnutí až po ní) — bez vlivu.
// Dřív se nepočítalo nic: ležící Treeman nebo Troll šel k míči jako lineman.
static double nextTurnMoveChance(const GameState& state, const Player& w) {
    if (!extraFeatureOn(kP304bActivation)) return 1.0;   // rameno měření
    double c = 1.0;
    if (w.hasSkill(SkillName::BoneHead)) c *= 5.0 / 6.0;                                            // ř. 7975-7986
    if (w.hasSkill(SkillName::ReallyStupid)) c *= reallyStupidHasHelper(state, w) ? 5.0 / 6.0 : 0.5;  // ř. 8388-8396
    if (w.hasSkill(SkillName::WildAnimal)) c *= 0.5;                                                // pohyb 4+, ř. 8662-8669
    if (w.hasSkill(SkillName::TakeRoot) && !w.rooted) c *= 5.0 / 6.0;                               // 1 ⇒ MA 0, ř. 8572-8576
    if (w.state == PlayerState::PRONE && !w.hasSkill(SkillName::JumpUp) && w.movementRemaining < 3)
        c *= (7.0 - standUpTarget(state, w)) / 6.0;   // P321: 4+ ⇒ 0,5; s Timmm-ber! víc

    return c;
}

// ⭐ P302 (uživatel 11.11.2026): šance soupeře zvednout volný míč v jeho příštím tahu — viz pathfinder.h.
double opponentPickupChance(const GameState& state, TeamSide side) {
    if (state.ball.isHeld || !state.ball.isOnPitch()) return -1.0;
    const Position ball = state.ball.position;
    double best = 0.0;
    state.forEachOnPitch(side, [&](const Player& p) {
        if (p.state != PlayerState::STANDING && p.state != PlayerState::PRONE) return;
        if (p.hasSkill(SkillName::NoHands) || p.hasSkill(SkillName::BallAndChain)) return;
        const Player w = nextTurnSelf(p);
        const int budget = movementAfterStandUp(w) + maxGfiSquares(w);
        const int dist = w.position.distanceTo(ball);
        if (dist > budget) return;
        const double pick = nextTurnMoveChance(state, w) * pickupRollChance(state, w, ball);
        if (pick <= best) return;                         // P305: (1 − pád) × zvednutí ≤ zvednutí — trasu nehledat
        // P349: soupeřova nejlepší odpověď se ČTE (readArrivalFail), nehledá — dřív pathFailProb
        const double fail = readArrivalFail(state, w, ball, budget);
        if (fail < 0.0) return;                           // nedosažitelné
        best = std::max(best, (1.0 - fail) * pick);
    });
    return best;
}

// ⭐ P245 (uživatel 4.11.2026): výhled soupeřova nosiče na jeho příští tah — viz pathfinder.h.
CarrierOutlook carrierNextTurnOutlook(const GameState& state, const Player& carrier, double maxFail,
                                      std::vector<Position>* route) {
    CarrierOutlook out;
    const Player w = nextTurnSelf(carrier);
    const int budget = movementAfterStandUp(w) + maxGfiSquares(w);
    if (budget <= 0 || !w.isOnPitch()) { out.bestDistance = 26; return out; }
    const int ezX = (w.teamSide == TeamSide::HOME) ? 25 : 0;
    int key[kNodeCount];
    int8_t steps[kNodeCount];
    int16_t parent[kNodeCount];
    const bool ezInBudget = std::abs(w.position.x - ezX) <= budget;   // jinak druhé hledání nic nenajde
    searchRoutes(state, w, budget, Position{-1, -1}, key, steps, parent, /*preferStraight=*/true,
                 [&](const int* k, const int8_t*) {
                     if (!ezInBudget) return true;
                     for (int y = 0; y < GRID_H; ++y) if (bestLayerIdx(k, gridIdx(ezX, y)) >= 0) return true;
                     return false;
                 });
    out.bestDistance = std::abs(w.position.x - ezX);
    const double act = nextTurnMoveChance(state, w);
    int tdIdx = -1, distIdx = -1;
    bool occupied[GRID_SIZE];
    markOccupied(state, occupied);
    for (int sq = 0; sq < GRID_SIZE; ++sq) {
        const int idx = bestLayerIdx(key, sq);
        if (idx < 0) continue;
        const int x = sq % GRID_W, y = sq / GRID_W;
        const Position p2{static_cast<int8_t>(x), static_cast<int8_t>(y)};
        if (p2 != w.position && occupied[sq]) continue;
        const int dist = std::abs(x - ezX);
        if (dist >= out.bestDistance && x != ezX) continue;   // nic nezlepší ⇒ cestu ani nepočítat
        // P304 bod 5 (týž princip jako `opponentPickupChance`): nosič s hodem velkého hráče nevyrazí vždy
        const double fail = (p2 == w.position) ? 0.0 : 1.0 - act * (1.0 - chainFailProb(state, w, parent, idx));
        if (x == ezX && 1.0 - fail > out.tdChance) { out.tdChance = 1.0 - fail; tdIdx = idx; }
        if (fail <= maxFail && dist < out.bestDistance) { out.bestDistance = dist; distIdx = idx; }
    }
    if (route) {   // pole nejlepší cesty (k TD, jinak k nejbližšímu doběhu) bez startu
        route->clear();
        const int startIdx = gridIdx(w.position.x, w.position.y);
        for (int idx = (tdIdx >= 0 ? tdIdx : distIdx); idx >= 0 && idx != startIdx; idx = parent[idx]) {
            const int sq = idx % GRID_SIZE;
            route->push_back(Position{static_cast<int8_t>(sq % GRID_W), static_cast<int8_t>(sq / GRID_W)});
            if (route->size() > static_cast<size_t>(kNodeCount)) break;
        }
    }
    return out;
}

// P154 (07.10.2026): kam blitzující při doběhu k cíli DOJDE a po kolika krocích — přehráním
// smyčky hry (jako blitzApproachHitsDodgeCap). Vrací false, když nedojde NEBO když by cestou
// musel uhýbat (řadič klece plánuje jen blitz bez hodu při doběhu).
bool blitzLandingDiceFree(const GameState& state, const Player& player, Position target,
                          Position& landing, int& steps) {
    return replayBlitzApproach(state, player, target, landing, steps,
               [](const GameState&, const Player&, Position, bool dodge) { return !dodge; })   // úhyb
           == ApproachEnd::Reached;
}

bool surfBlitzSquare(const GameState& state, const Player& blitzer, Position target, int dodgeCap, Position& out) {
    if (blitzer.position.distanceTo(target) <= 1) return false;
    const Player* t = state.getPlayerAtPosition(target);
    if (!t || t->teamSide == blitzer.teamSide || t->state != PlayerState::STANDING) return false;
    if (surfStoppedByDefender(blitzer, *t, /*isBlitz=*/true)) return false;
    const int budget = movementAfterStandUp(blitzer) + maxGfiSquares(blitzer);
    // Rychlá brána: bez pole mimo hřiště za cílem do davu nejde nikdy.
    if (target.x > 0 && target.x < Position::PITCH_WIDTH - 1 && target.y > 0 && target.y < Position::PITCH_HEIGHT - 1)
        return false;
    Position plain;
    int steps = 0;
    if (replayBlitzApproach(state, blitzer, target, plain, steps,
                            [](const GameState&, const Player&, Position, bool) { return true; }, dodgeCap,
                            /*surfSquare=*/false) != ApproachEnd::Reached)
        return false;
    GameState occ = state;
    occ.getPlayer(blitzer.id).position = plain;
    if (blockPushesIntoCrowd(occ, plain, target)) return false;   // běžné pole už do davu posílá
    const double plainFail = pathFailProb(state, blitzer, plain, budget, Position{-1, -1});
    if (plainFail < 0.0) return false;
    double best = 2.0;
    for (int dx = -1; dx <= 1; ++dx)
        for (int dy = -1; dy <= 1; ++dy) {
            const Position s{static_cast<int8_t>(target.x + dx), static_cast<int8_t>(target.y + dy)};
            if ((dx == 0 && dy == 0) || !s.isOnPitch() || state.getPlayerAtPosition(s)) continue;
            occ.getPlayer(blitzer.id).position = s;
            if (!blockPushesIntoCrowd(occ, s, target)) continue;
            const double f = pathFailProb(state, blitzer, s, budget, Position{-1, -1});
            if (f < 0.0 || f > plainFail + 1e-9 || f >= best) continue;
            best = f;
            out = s;
        }
    return best <= 1.0;
}

bool blitzLandingSquare(const GameState& state, const Player& player, Position target, Position& landing,
                        int dodgeCap) {
    int steps = 0;
    return replayBlitzApproach(state, player, target, landing, steps,
               [](const GameState&, const Player&, Position, bool) { return true; }, dodgeCap)
           == ApproachEnd::Reached;
}

bool canReachAdjacentTo(const GameState& state, const Player& player,
                        Position target, Position& outAdjacent,
                        int reserveMove) {
    if (!player.isOnPitch() || player.state == PlayerState::STUNNED) return false;

    // M13 krok B (31.08.2026): rozpocet po vstani ma JEDNO misto
    // (helpers.cpp, r. 690-695 + 8196-8198). Tady se drive odecitalo 3
    // natvrdo, coz je vadne POD 3 MA: pravidlo tam nedava zaporny rozpocet,
    // ale hod na 4+ a pak NULU ("he may not move further squares unless he
    // Goes For It"). Treemanovi (MA2) vychazelo maxMove -1 a blitz z lehu
    // se neanabidl ani pres GFI, ktere pravidlo vyslovne dovoluje.
    const int maxMove = movementAfterStandUp(player);

    // N11 (24.08.2026): Take Root, l. 8577-8579 -- zakorenený "may not Go For
    // It, be pushed back for any reason, or use any skill that would allow him
    // to move out of his current square". Zakaz zil jen v nabidce MOVE a v
    // blitz-bloku; pathfinder o nem nevedel, takze zakorenenemu Treemanovi se
    // nabidl BLITZ na nesousedni cil a smycka ho pres GFI opravdu posunula.
    int maxGfi = player.rooted ? 0 : (player.hasSkill(SkillName::Sprint) ? 3 : 2);
    int maxRange = maxMove + maxGfi - reserveMove;

    if (maxRange <= 0) return false;

    // Quick distance check
    int dist = player.position.distanceTo(target);
    if (dist > maxRange + 1) return false; // too far even in best case

    // BFS
    bool visited[GRID_SIZE];
    int8_t costAt[GRID_SIZE];
    std::memset(visited, 0, sizeof(visited));
    std::memset(costAt, 127, sizeof(costAt)); // max cost

    PathNode queue[GRID_SIZE];
    int qHead = 0, qTail = 0;

    // ⭐⭐ M13 krok B (31.08.2026): VSTANI SE UCTOVALO DVAKRAT.
    // `maxMove` uz vstani odecetl (vyse), a pak ho BFS ucetl jeste jednou jako
    // pocatecni cenu 3. Lezici MA6 tak mel maxRange 3+2-1=4 a zaroven start na
    // 3, takze mu na kroky zbyval JEDEN -- dosahl jen na souseda o dve pole.
    // Rozpocet je pritom jeden: pohyb po vstani + GFI, minus 1 na blok.
    const int startCost = 0;

    bool occupied[GRID_SIZE];
    markOccupied(state, occupied);
    countOffTurn(state, player);
    int startIdx = gridIdx(player.position.x, player.position.y);
    visited[startIdx] = true;
    costAt[startIdx] = startCost;
    queue[qTail++] = {player.position.x, player.position.y,
                      static_cast<int8_t>(startCost), false};

    Position bestAdj{-1, -1};
    int bestCost = 999;

    while (qHead < qTail) {
        PathNode cur = queue[qHead++];

        // Check if current position is adjacent to target
        Position curPos{cur.x, cur.y};
        if (curPos.distanceTo(target) == 1 && curPos != player.position) {
            if (cur.cost < bestCost) {
                bestCost = cur.cost;
                bestAdj = curPos;
            }
        }

        // Expand neighbors
        auto adj = curPos.getAdjacent();
        for (auto& np : adj) {
            if (!np.isOnPitch()) continue;

            int nIdx = gridIdx(np.x, np.y);
            if (visited[nIdx]) continue;

            // Can't move through occupied squares (except target itself for adjacent check)
            if (np != target && occupied[nIdx]) continue;
            if (np == target) continue; // don't enter the target's square

            int newCost = cur.cost + 1;
            if (newCost > maxRange) continue;

            visited[nIdx] = true;
            costAt[nIdx] = static_cast<int8_t>(newCost);
            queue[qTail++] = {np.x, np.y, static_cast<int8_t>(newCost), false};
        }
    }

    if (bestAdj.x >= 0) {
        outAdjacent = bestAdj;
        return true;
    }
    return false;
}

// ⛔⛔ `getValidMoveTargets` ODSTRANENA 02.09.2026 — MRTVY KOD, KTERY SE PRESTO
//   UDRZOVAL. V celem repu nemela JEDINEHO volajiciho (overeno grepem pres
//   *.cpp/*.h/*.py), a presto 24.08. dostala opravu N11 na `rooted`.
//
//   ⭐ DUVOD ODSTRANENI NENI UKLID, ALE DVE KOPIE TEHOZ PRAVIDLA:
//   pocitala nabidku pohybu (rozpocet, GFI, Sprint, rooted) podruhe vedle
//   `rules_engine.cpp`, a UZ SE ROZESLA -- zacinala na `canAct(state)`, tedy
//   jen STANDING, takze o M13 (lezici smi deklarovat akci, 31.08.) nevedela.
//   Kdyby ji nekdo zapojil, vratil by tim chovani pred M13.
//   „Dve kopie tehoz pravidla znamenaji, ze jedna zestarne" -- tenhle engine
//   to ma doloženo u `endBlockActivation` (25.08.) i u nabidky blitzu.
//
//   Historie je v gitu (naposledy `6e2f084c`), takze se nic neztratilo.
//   Kdyby se pathfinderova nabidka nekdy hodila, patri do `rules_engine`,
//   ne vedle nej.

int optimalPathStepsToAdjacent(const GameState& state, const Player& player,
                               Position target) {
    // Ciste BFS po POCTU POLI (bez vahy tacklezon) -- meritkem je DELKA,
    // ne bezpecnost. Kdyby se vazilo, porovnavalo by se s necim jinym, nez
    // hladova chuze vubec zkousi.
    const int budget = movementAfterStandUp(player) + maxGfiSquares(player);
    if (budget <= 0 || !player.position.isOnPitch()) return -1;   // mimo hřiště: dist[gridIdx(-1,-1)] mimo pole (8.12.)
    int8_t dist[GRID_SIZE];
    std::memset(dist, -1, sizeof(dist));
    PathNode q[GRID_SIZE]; int h = 0, t = 0;
    bool occupied[GRID_SIZE];
    markOccupied(state, occupied);
    countOffTurn(state, player);
    const int s0 = gridIdx(player.position.x, player.position.y);
    dist[s0] = 0;
    q[t++] = {player.position.x, player.position.y, 0, false};
    int best = -1;
    while (h < t) {
        PathNode cur = q[h++];
        Position cp{cur.x, cur.y};
        if (cp != player.position && cp.distanceTo(target) == 1 &&
            dist[gridIdx(cur.x, cur.y)] <= budget - 1) {
            best = dist[gridIdx(cur.x, cur.y)];
            break;                       // BFS => prvni nalezene je nejkratsi
        }
        if (dist[gridIdx(cur.x, cur.y)] >= budget) continue;
        for (auto& np : cp.getAdjacent()) {
            if (!np.isOnPitch() || np == target) continue;
            const int ni = gridIdx(np.x, np.y);
            if (occupied[ni]) continue;
            if (dist[ni] >= 0) continue;
            dist[ni] = static_cast<int8_t>(dist[gridIdx(cur.x, cur.y)] + 1);
            q[t++] = {np.x, np.y, dist[ni], false};
        }
    }
    return best;
}

// P349 (review M1): brána P245 bod 3 se ptala „skóroval by nosič stejně?“ hledáním jeho cesty — teď se čte.
double readCarrierTdChance(const GameState& state, const Player& carrier) {
    const Player w = nextTurnSelf(carrier);
    const int budget = movementAfterStandUp(w) + maxGfiSquares(w);
    if (!w.isOnPitch()) return 0.0;
    const int ezX = (w.teamSide == TeamSide::HOME) ? 25 : 0;
    if (w.position.x == ezX) return 1.0;
    const double act = nextTurnMoveChance(state, w);
    double best = 0.0;
    for (int y = 0; y < GRID_H; ++y) {
        const Position t{static_cast<int8_t>(ezX), static_cast<int8_t>(y)};
        if (state.getPlayerAtPosition(t)) continue;
        const double f = readArrivalFail(state, w, t, budget);
        if (f >= 0.0) best = std::max(best, act * (1.0 - f));
    }
    return best;
}

long offTurnSearchCount() { return g_offTurnSearches; }
void resetOffTurnSearchCount() { g_offTurnSearches = 0; }
OffTurnSearchAllowed::OffTurnSearchAllowed(const char*) { ++g_offTurnAllowed; }
OffTurnSearchAllowed::~OffTurnSearchAllowed() { --g_offTurnAllowed; }

bool setP395aSureFeet(bool on) { const bool prev = g_p395aSureFeet; g_p395aSureFeet = on; return prev; }
bool p395aSureFeetOn() { return g_p395aSureFeet; }
double p395aGfiOnlyFail(const Player& p, int gfi) {
    const bool sureFeet = g_p395aSureFeet && p.hasSkill(SkillName::SureFeet) && !p.sureFeetRerollUsedThisTurn;
    return gfiSequenceFailProb(gfi, sureFeet, Weather::NICE);
}
void p395aTick(int i) { ++g_p395aAll[i]; }
void p395aSnapshot(long* out) { for (int i = 0; i < kP395aCounters; ++i) out[i] = g_p395aAll[i]; }
void addP395aReal(const long* before) { for (int i = 0; i < kP395aCounters; ++i) g_p395aReal[i] += g_p395aAll[i] - before[i]; }
void takeP395a(long* out) { for (int i = 0; i < kP395aCounters; ++i) { out[i] = g_p395aReal[i]; g_p395aReal[i] = 0; } }

} // namespace bb

