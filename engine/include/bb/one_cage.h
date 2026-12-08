#pragma once
#include <functional>
#include <optional>

#include "bb/cage_advance.h"
#include "bb/game_state.h"
#include "bb/macro_actions.h"
#include "bb/mcts.h"
#include <utility>
#include <vector>

namespace bb {

// ⭐ JEDNA KLEC (P126, uživatel 01.–02.10.2026). Nahrazuje dvě věci, které se
// obě jmenovaly klec: makro CAGE (jen postavilo rohy kolem nosiče, nikdy s nimi
// nepohnulo) a plánovač F1 (posouval klec, ale byl vypnutý). Postup podle
// uživatele, ve třech fázích jednoho držení míče:
//
//  1. ZVEDNUTÍ — nosič zvedne míč a jde co nejdál dopředu (přednost má on),
//     ostatní se postaví kolem něj do rohů. Že ostatní nestojí za ním, zajišťuje
//     už rozestavení při příjmu výkopu (nejhlubší pole = nejlepší držitel míče).
//  2. KLEC — v dalších kolech s klecí co nejdál dopředu (CageAdvancePlanner:
//     napřed rohy, nosič poslední, tempo podle nejpomalejšího rohu). Soupeře,
//     který stojí na poli rohu, napřed shodit blokem.
//  3. VÝBĚH — v kole PŘED tím, než by se ukázalo, že klec nedoběhne: nosič
//     vyrazí sám co nejdál a ostatní MARKUJÍ soupeře, kteří by k němu doběhli
//     (jen markovat, „na víc nejsou zdroje"). Pak už sám až do TD zóny.
//
// Zbytek týmu (kdo není roh ani marker) řídí MCTS, stejně jako každý tah, kde
// plán nic nenavrhne nebo se rozbije (hod, obrat, jiné rozestavení).

enum class CagePhase : uint8_t { NONE = 0, PICKUP = 1, CAGE = 2, RELEASE = 3 };

// Pole nejblíž soupeřově TD zóně, kam nosič dojde BEZ HODU (žádný dodge ani
// GFI v rozpočtu `budget`) a kde neskončí vedle stojícího soupeře („blok na
// nosiče se nesmí stávat vůbec", uživatel 20.08.). Mezi stejně vzdálenými
// vybírá to, na které dosáhne méně soupeřů, pak blíž středu hřiště. Když nic
// není lepší než stát, vrací nosičovo pole.
//
// `forCage` (P154, 07.10.2026 — po zvednutí míče): napřed pole, kolem kterého se ještě v tomto
// tahu postaví nejvíc rohů (volní spoluhráči, kteří ještě nehráli a na pole rohu dosáhnou),
// teprve mezi nimi to nejdál. Dosud nosič po zvednutí odběhl co nejdál a rohy za ním nedošly
// („nikdo v dosahu“: 14 chybějících rohů ve 30 tazích se zvednutím, trpaslíci TV1500).
Position farthestSafeForward(const GameState& state, const Player& carrier, int budget,
                             bool forCage = false);

// Kolik ze čtyř polí rohů kolem `sq` ještě v tomto tahu obsadí různí spoluhráči: stojí tam,
// nebo jsou volní (nehráli, nestojí v zóně soupeře) a na pole dosáhnou pohybem bez GFI.
int cornersWithinReach(const GameState& state, const Player& carrier, Position sq);
// Markovači (P179 výběh, N24 postup klece) — popis u definice v one_cage.cpp. Veřejné kvůli testu rezervy rohů (N24).
std::vector<Macro> markThreats(const GameState& board, const Player& carrier,
                               const std::function<bool(const Player&)>& mayMark, bool byDanger, bool cage,
                               const std::vector<Position>& blocked = {});
// P342 (N24 projekce = realizace): obsadí klec příští tah na desce `after` (po tahu, už nikdo nejde) víc rohů, když
//   markovač `markerId` bude místo svého pole stát na `laggardSq` (jako zaostalý)? Popis u definice v one_cage.cpp.
bool markerCostsCorners(const GameState& after, int carrierId, int markerId, Position laggardSq);
// P342 krok řadiče (planLaggards po P232): fronta `queue` od `from` na desce `state` (před tahem), `markers` = N24
//   markovači, `late` = přesuny až po frontě (roh přes GFI), `taken` = zabraná cílová pole. Stáhne nejvýš jednoho
//   markovače (od posledního) — vrátí jeho id, jinak -1. Popis u definice v one_cage.cpp.
int withdrawCostlyMarker(const GameState& state, std::vector<Macro>& queue, size_t from, const std::vector<int>& markers,
                         const std::vector<Macro>& late, const std::vector<Position>& taken);
// Rána řadiče u klece smí odtlačit jen od klece (P229/P233) a s N21a nesmí ubrat rohy, které v tomto tahu dojdou, leda
// brání ohrožení nosiče. Jediné místo, kudy jdou všechny rány řadiče (N1, P229, P233, N2b). `preventsThreat` = rána
// N1, která krok klece dělá bezpečným (ověřuje plánem po ráně) ⇒ N21a ji nekontroluje. Volat mimo CoachChoiceScope.
bool hitKeepsCage(const GameState& b, int carrierId, int attId, Position attPos, int defId, bool isBlitz,
                  bool preventsThreat = false);
// Totéž jako seznam (hráč, pole rohu).
std::vector<std::pair<int, Position>> cornersComing(const GameState& state, const Player& carrier, Position sq);

// ⭐ P173 → sjednoceno 08.10.2026 na blitzThreat (review P181 nález 4; uživatel: „pokud má klec dva
//   nebo tři rohy tak, ať soupeř nedosáhne na nosiče — tak je to také validní … tři rohy s volným
//   tím, odkud přijde blitz, jsou víc chyba než správně postavené dva“). Hrozba nejlepší rány na
//   nosiče, KDYBY skončil na `sq` a kolem něj se postavili ti spoluhráči, kteří tam v tomto tahu
//   ještě bez hodu dojdou (cornersComing). Nikdo ze soupeřů nedosáhne → 0. Jedno měřítko pro
//   výběr pole nosiče, pro „smí hledání pohnout nosičem“ i pro plánovač klece.
//   Dřív tu byla tabulka podle POČTU rohů (ballLossRisk) s jinou definicí dosahu.
double carrierThreatAt(const GameState& state, const Player& carrier, Position sq, double stopAbove = 2.0);

// ⭐ P180 (uživatel 08.10.2026: „rychlejší tým by měl být pouze ve stavech — klec v pořádku — a —
//   nosič doběhne, případně předá nebo hodí někomu nachystanému dát TD“). Šance TD předávkou
//   v tomto tahu: nosič dojde na volné pole vedle příjemce × příjemce chytí (předávka +1, −1 za
//   zónu, Catch = přehoz; pravidla ř. 1687–1692) × příjemce dojde do zóny (i přes GFI). Vrací
//   nejlepší součin a pole, podle kterých vyšel (`via` = kde nosič předává, `ez` = pole zóny).
double handOffTdChance(const GameState& state, const Player& carrier, const Player& receiver,
                       Position* via = nullptr, Position* ez = nullptr);

// P217 (3): hrozba rány na nosiče na `sq`, když kolem něj nikdo nepřijde (výběh — rohy za ním nedojdou).
double loneCarrierThreatAt(const GameState& state, const Player& carrier, Position sq);

// ⭐ P176 — HODNOTA RIZIKA (uživatel 08.10.2026: „když skaven upadne na GFI daleko ode všech
//   soupeřů a nezraní se — je to relativně bezpečnější“). Šance, že míč ležící na `ball` vezme
//   v příštím tahu soupeř, podle vzdálenosti nejbližšího stojícího soupeře. ZMĚŘENO (skaven
//   TV1500, 160 útočných poločasů, 61 případů míče na zemi po vlastním tahu): do 2 polí 23 ze 41
//   (56 %), 3–5 polí 5 ze 13 (38 %), 6 a víc 1 ze 7 (14 %).
double looseBallLossRisk(const GameState& state, TeamSide side, Position ball);

// ⭐ P176 / P178 — CO STOJÍ PÁD NOSIČE (uživatel 08.10.2026: „trpaslíci jsou pomalí a špatně zvedají
//   míč — u nich je cena za pád při GFI vysoká … pomalým týmům a týmům s malou agilitou zvedni cenu
//   GFI, ať to nedělají“). Tři složky, všechny z čísel na hřišti, ne z rasy:
//     · míč vezme soupeř (podle vzdálenosti, looseBallLossRisk),
//     · míč znovu nezvedneme (hod na zvednutí podle obratnosti nosiče, Sure Hands = přehoz) — půl váhy,
//     · ztracený tah: tým bez časové rezervy (teamHasTimeSlack) ho nemá ⇒ +0,5.
//   Trpasličí Runner daleko od soupeře, bez rezervy: 0,14 + 0,05 + 0,5 = 0,69; Gutter Runner
//   s rezervou: 0,14 + 0,07 = 0,21.
double carrierFallCost(const GameState& state, const Player& carrier, Position ball);
// P241: smí hráč `p` na `dest` přes 2× GFI? (méně GFI vždy). `withBall` = na `dest` bude stát s míčem.
bool doubleGfiAllowed(const GameState& state, const Player& p, Position dest, bool withBall);

// Kdy pustit nosiče samotného (fáze 3). Spočítá, jestli by klec doběhla:
// tento tah ujde `cageStep` (největší krok, pro který jdou obsadit rohy), další
// tahy `futurePace` (tentýž krok minus přirážka za soupeře v koridoru), a
// poslední tah nosič doběhne sám, až je do MA + 2. Když by to po tomto tahu už
// nevyšlo, je TEĎ to kolo před tím, než to zjistíme ⇒ pustit. Jen když nosič
// sám doběhnout stihne; jinak klec drží míč dál.
struct ReleaseDecision {
    bool release = false;
    bool cageMakesIt = false;
    bool soloMakesIt = false;
    int dist = 0;          // pole do soupeřovy TD zóny
    int turnsLeft = 0;     // včetně tohoto tahu
    int cageStep = 0;
    int futurePace = 0;
};
ReleaseDecision decideRelease(const GameState& state, const Player& carrier,
                              const CageAdvancePlanner& planner);

// ⭐ P230 pořadí u zdi (uživatel 27.10.2026: „jsem pro posun do boku s rizikem okolo 0,2 — posun kupředu je víc
//   než stát nebo dozadu“; bez bezpečného pole „vzít pole“ s nejnižším rizikem): do strany do hranice `edge` ⇒
//   stát, je-li na místě do `edge` ⇒ o sloupec dozadu do kSafeBlitzThreat ⇒ nejnižší hrozba ze strany a
//   dozadu, není-li vyšší než stát (P232) ⇒ stát. Prázdné = taková přestavba nejde. `edge` = riskEdge (P232, podle
//   času); `stay` = hrozba po dostavbě na místě (CageAdvancePlanner::stayThreat).
// P232: z přesunů fronty od `from` vyřadí ty, které by zvedly hrozbu rány na nosiče (a zálohu, jejíž cesta pak chce
//   hod); vyřazení hráči přibudou do `held`. Jedno místo pro připravené, zaostalce, zálohy i Wild Animal.
void dropThreatRaisingMoves(const GameState& state, std::vector<Macro>& queue, size_t from,
                            const std::vector<int>& backups, std::vector<int>& held);
enum class WallShiftChoice { SIDE, STAY, BACK };
WallShiftChoice wallShiftChoice(std::optional<double> side, double stay, std::optional<double> back, double edge);

class CageController {
public:
    const std::vector<int>& readyMates() const { return readyMates_; }   // P180: pro testy a výpis
    const std::vector<int>& backups() const { return backups_; }         // P230: pro testy
    CageController(const ValueFunction* vf, MCTSConfig config, uint32_t seed = 0);

    // Další makro klece pro tento stav, nebo false = rozhoduje MCTS.
    bool next(const GameState& state, Macro& out);

    // P154 (b): řadič v tomto tahu drží nosiče v kleci a makro `m` by ho z ní samotného odvedlo.
    bool forbidsCarrierMove(const GameState& state, const Macro& m) const;

    // P154: hledání chce ukončit tah a míč držíme ⇒ napřed dotáhnout klec (postup, nebo aspoň
    // rohy kolem nosiče). True = `out` je první makro; další vydá next(). Jednou za tah.
    bool beforeEndTurn(const GameState& state, Macro& out);

    // Makro z plánu se na skutečné desce neprovedlo ⇒ zbytek tahu patří search().
    void abandonTurn() { queue_.clear(); idx_ = 0; stage_ = Stage::DONE; }

    CagePhase phase() const { return phase_; }
    int plansAdopted() const { return adopted_; }

private:
    enum class Stage { START, AFTER_PICKUP, AFTER_BLOCKS, AFTER_ADVANCE, AFTER_RUN, WALL_CLEAR, DONE };

    CageAdvancePlanner planner_;
    MCTSConfig config_;

    // P229: zeď soupeřů před klecí. True = do fronty šel plán prolomení (asistenti na křídla,
    // bloky předních rohů dopředu, blitz z pole před nosičem); false = rozhoduje dosavadní řadič.
    bool planWallBreak(const GameState& state, const Player& carrier);
    // P230: pomalejší klec u zdi, na zeď nesmí bít nikdo ⇒ celá klec (4 rohy) ve stejném sloupci posunutá
    // po řadách; `bound` = přední rohy, které zeď drží (zůstávají). True = do fronty šel přesun.
    bool planWallShift(const GameState& state, const Player& carrier, const std::vector<int>& bound);
    // P233: jeden krok čištění zdi od kraje — rána (blok stojícího u krajního hráče, nebo blitz) na 2+ kostky, které
    // volíme my, s asistenty přidanými jen tolik, kolik je třeba; nikdo z nich vedle nosiče. True = do fronty šla rána.
    // Volá se znovu po každé ráně (Stage::WALL_CLEAR), dokud další taková rána jde.
    bool planWallClear(const GameState& state);
    // N1: krok klece vpřed nevyšel bezpečně ⇒ rána (blok na 2+ naše, jinak blitz) na soupeře 2–3 sloupce před nosičem,
    // po jehož sražení plán postoupí bezpečně. True = do fronty šla rána. Nejvýš 1× za tah (`pathCleared_`).
    // strict: kandidát jen s krokem do 0,15 (N1c — původní plán byl přijatý s rizikem P232)
    bool planPathClear(const GameState& state, const Player& carrier, bool strict = false);
    bool pathCleared_ = false;
    // N2b: po postupu klece (před zaostalci) blitz na soupeře v pruhu klece — zahraje řadič, ne hledání. True = blitz ve frontě.
    bool planLaneBlitz(const GameState& state);
    // N9b: na konci tahu řadiče ležící (ne omráčený) soupeř vedle nosiče ⇒ Guardy kolem něj, pak faul (fronta)
    void planProneFoul(const GameState& state, bool cagePhase);   // cagePhase: rohy příštího tahu mají přednost
    void planCornerProneGuards(const GameState& state, bool cagePhase);   // N9c
    GameState boardAfterQueue(const GameState& state, int carrierId, std::vector<int>& used) const;   // N9b/N9c
    bool freeForProne(const Player& p, const Player& carrier, const std::vector<int>& used) const;    // N9b/N9c
    bool laneBlitzDone_ = false;    // nejvýš 1× za tah
    bool wallClearing_ = false;   // planWallBreak předal tah čištění zdi (P233)
    double wallThreat_ = -1.0;    // P233: hrozba na nosiče na začátku čištění zdi (-1 = ještě nezměřena)
    std::vector<std::pair<int, int>> wallHits_;   // rány řadiče (zeď P229/P233, blitz do pruhu N2b) útočník→cíl: před ranou znovu hitKeepsCage
    // P230: přestavba klece platí jen celá — nedojde-li hráč na své pole, zbytek fronty se zahodí (review 27.10.)
    bool strictQueue_ = false;
    // P230: roh přes GFI se hraje až na konci tahu (po zaostalcích) — nepovedené GFI je turnover (review 27.10.)
    std::vector<Macro> deferredGfi_;

    // P217 (1): plán zdržovacího tahu — bankování k zóně, nebo dostavba na místě
    CageAdvancePlan stallPlan(const GameState& state, const Player& carrier);

    // stav jednoho tahu
    TeamSide team_ = TeamSide::HOME;
    int turn_ = -1;
    int half_ = -1;
    Stage stage_ = Stage::DONE;
    // P169 krok 9: míč na začátku tahu náš nebyl a zvedlo ho až hledání ⇒ rohy se dostaví hned potom
    bool ballOursAtTurnStart_ = false;
    bool lateFillDone_ = false;
    CagePhase phase_ = CagePhase::NONE;
    std::vector<Macro> queue_;
    size_t idx_ = 0;

    // fáze 3 platí do konce držení: jednou vypuštěný nosič se do klece nevrací
    int releasedCarrier_ = -1;
    int releasedHalf_ = -1;
    int releasedScore_ = -1;
    int pendingRelease_ = -1;   // N20: příjemce útěku předávkou — vypuštěn až s míčem v rukou (next())

    int adopted_ = 0;

    // planStart: tah je SCORE_BALL, ale nosič do zóny bez hodu nedojde ⇒ klec postupuje dál
    bool scoringRangeCage_ = false;
    bool stalling_ = false;      // P175: v tomto tahu se TD zdržuje (míč v bezpečí, není poslední kolo)
    bool mateStall_ = false;     // P180: míč v bezpečí a tým má čas ⇒ v tomto tahu se neskóruje ani předávkou
    // P180: hráči připravení pro předávku — hledání je v tomto tahu neodvádí. Víc než jeden jen agilní
    // (AG 4+, uživatel 16.10.2026, bod 7), od sebe aspoň 3 pole (jeden obránce nemarkuje dva).
    std::vector<int> readyMates_;
    // P230: záloha vzadu (1–2 hráči přes šířku hřiště) — hledání ji v tomto tahu nepošle dopředu.
    std::vector<int> backups_;
    std::vector<int> threatHeld_;   // P232: zůstali stát, protože by odchodem zvedli hrozbu na nosiče (jen tento tah)

    // beforeEndTurn: ve kterém tahu už se zkoušelo
    TeamSide endTurnTeam_ = TeamSide::HOME;
    int endTurnTurn_ = -1;
    int endTurnHalf_ = -1;

    void planStart(const GameState& state);
    void planAfterPickup(const GameState& state);
    void planAdvance(const GameState& state);
    CageAdvancePlan advancePlan(const GameState& state, bool evenInScoringRange, bool riskyForward = true);   // N22 jen pro plán, kterým klec jde
    void planLaggards(const GameState& state);
    void planMarkers(const GameState& state);
    bool released(const GameState& state, const Player& carrier) const;
    bool stillValid(const GameState& state, const Macro& m) const;
};

} // namespace bb
