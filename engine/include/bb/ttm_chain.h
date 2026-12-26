#pragma once

#include "bb/game_state.h"

namespace bb {

// ⭐ P418b1 (uživatel 24.12.2026: „3 pro celotah ano“ — plán řetězu E pro poslední tah; dříve: „Celotah s hozením pro
//   TD v jednom kole je koncept, který se musí nejdříve naplánovat a pak realizovat — AI ho sama nevymyslí“).
//   Řetěz E: sběrač zvedne míč (nebo ho už nese) → dojde vedle hráče s Right Stuff (RS) → předávka → hráč s Throw
//   Team-Mate (vrhač, stojí vedle RS) ho hodí → 3 rozptyly → přistání → hozený doběhne do TD zóny.
//   Tady jen ODHAD šance a výběr nejlepší kombinace (b1 — suchý běh, chování se nemění). Model a pravidla: návrh
//   P418b §1 (rules_bb2016.txt ř. 1676-1692 předávka, 8599-8622 TTM, 8417-8431 Right Stuff, 7782-7796 Always
//   Hungry, 8388-8405 Really Stupid; jeden týmový přehoz za tah, Loner 4+).
//   Každý krok nese (a, b): a = projde bez týmového přehozu (vlastní přehozy Sure Hands / Catch / Pass / Dodge /
//   Sure Feet už v ní), b = projde právě díky týmovému přehozu. Stav (n, u) = prošlo s přehozem volným / pryč;
//   krok: n' = n·a, u' = u·a + n·b. Rozptyl se větví výčtem všech posloupností kostek (8³, se Swoop 6³).
//   Větve bez letu (kontrola 25.12., N1): propadlá aktivace vrhače (Bone-head / Really Stupid / Wild Animal / Take
//   Root ⇒ akce propadne, RS stojí s míčem na svém poli a nejednal), fumble hodu a vykroucení u Always Hungry (⇒
//   přistání na poli původu, ttm_handler.cpp `landPos = origin`) — RS pak smí doběhnout z pole původu (dílčí
//   `kTcFromOrigin`).
//   Vědomá zjednodušení (návrh §1.4 a kontrola 25.12.):
//   - Pro se nepočítá (jako passCompletionChance); AI hody velkého hráče nepřehazuje ⇒ ani odhad;
//   - úhyby hráče s Dodge a GFI se Sure Feet nedostanou týmový přehoz (vlastní přehoz je jen jeden za tah);
//   - cesta odhadu = nejlevnější cesta (chůze hry jde touž, `nextStepToward`); cesta sběrače, která vede přes
//     soupeřovu TD zónu (TD už sběračem), se nepozná — řetěz je pak zbytečný, ne nadhodnocený;
//   - TD spoluhráče, který stojí v TD zóně a chytí míč odražený po neúspěšném hodu (pád RS při úhybu apod.), se
//     nepočítá (podhodnocení jen u vrhače / spoluhráče v zóně — MC 25.12.: −0,005 až −0,01);
//   - RS s vlastním hodem na aktivaci (Bone-head, Really Stupid, Wild Animal, Take Root, Bloodlust) se nebere vůbec
//     (kontrola 25.12., F1 — jeho hod před doběhem se nepočítá);
//   - sběrač jen stojící a bez hodu na aktivaci; vrhač jen ten, který už stojí vedle RS (v1); RS, který jednal,
//     jen dopadem přímo do zóny;
//   - přesně se přepočítají jen tři nejlepší kandidáti podle přibližného suffixu.
//   ⛔ CENA: `bestTtmChain` stojí stovky ms (výčet cílů × 8³ rozptylů × hledání doběhu; 25.12. ~350 ms na pozici se
//   4 dvojicemi). Volat JEN jednou za skutečný tah (řadič klece `planStart`, suchý běh), NIKDY uvnitř MCTS simulací
//   ani rolloutů. Hlídá to čítač `takeBestTtmChainCalls` (test P418b1DryRunCountsInTheLastTurnOnly: jeden tah
//   řadiče s MCTS = právě jedno volání).

// Dílčí kroky pro výpis a měřidla (a_i bez týmového přehozu; rozptyl = podíl dopadů na volné pole na hřišti,
// přistání a doběh vážené rozptylem). kTcFromOrigin (N1 kontroly 25.12.) = díl celkové šance p z větví, kdy hod
// neproběhne a hozený doběhne z pole původu (propadlá aktivace vrhače; fumble a vykroucení u Always Hungry ⇒
// přistání na poli původu, ttm_handler.cpp `landPos = origin`).
enum TtmChainPart : int {
    kTcPathToBall = 0, kTcPickup, kTcPathToVia, kTcCatch, kTcActivation, kTcHungry, kTcFumble, kTcScatter,
    kTcLanding, kTcRun, kTcFromOrigin, kTcParts
};

struct TtmChainPlan {
    int picker = -1;            // kdo zvedá / nese míč (== rs, když míč nese sám RS)
    int rs = -1;                // hozený (Right Stuff)
    int thrower = -1;           // vrhač (Throw Team-Mate)
    Position ball{-1, -1};      // pole míče na začátku (volný míč) nebo pole nosiče
    Position via{-1, -1};       // kam sběrač dojde před předávkou (vedle RS); u RS-nosiče pole vedle vrhače
    Position aim{-1, -1};       // cíl hodu
    bool rsActed = false;       // RS před hodem jednal (sám zvedal / šel) ⇒ po přistání nesmí táhnout, TD jen dopadem do zóny
    double p = 0.0;             // šance TD celého řetězu
    double part[kTcParts] = {};
    int pairs = 0;              // dvojic vrhač (smí hodit) + RS (stojí, smí jednat), bez ohledu na vzdálenost
};

// Nejlepší řetěz pro tým na tahu v aktuálním stavu (míč volný na hřišti, nebo ho drží náš hráč, který ještě nejednal).
// p = 0 ⇒ žádný (pairs říká, zda vůbec byla dvojice). Stav nemění, kostky nehází.
TtmChainPlan bestTtmChain(const GameState& state);

// Šance zadané kombinace (picker, rs, thrower, via, aim, rsActed; ball se doplní ze stavu) — vyplní p a part.
// Tytéž kroky jako `bestTtmChain` (ten jí přepočítá své nejlepší kandidáty).
double ttmChainChance(const GameState& state, TtmChainPlan& plan);

// Srovnání pro volný míč (měřidlo P418b1 [2]): nejlepší „zvednout a doběhnout sám“ týmž modelem (a, b).
double pickupAndRunChance(const GameState& state);

// Srovnání pro držený míč (kontrola 25.12., N1): nejlepší „nosič doběhne sám“ nebo „předávka a doběh příjemce“ týmž
// modelem (a, b) jako řetěz — dřív se bral `lastTurnBestTd` (nosič bez týmového přehozu, předávka s vlastním
// vzorcem), takže čítač [2] „řetěz lepší“ tikal i tam, kde nosič sám s přehozem měl víc.
double heldBallChance(const GameState& state);

// Měřidlo P418b (návrh §4): [0] poslední tah s dvojicí, [1] řetěz s p > 0, [2] řetěz lepší než dnešní možnosti,
//   [3–11] rezerva pro b2/b3 (provedení), [12] Σ p řetězů z [2] × 10⁶, [13–15] Σ dílčích šancí zvednutí / chycení /
//   přistání z [2] × 10⁶, [16] Σ p řetězů z [1] × 10⁶, [17] z [0] s volným míčem. Tiká jen řadič klece (skutečný tah).
constexpr int kP418bCounters = 18;
void noteP418bDryRun(const TtmChainPlan& plan, bool ballLoose, double alternative);
void takeP418b(long* out);

// Kolikrát se od posledního čtení volal `bestTtmChain` (thread_local; čte a nuluje) — hlídač ceny výše.
long takeBestTtmChainCalls();

} // namespace bb
