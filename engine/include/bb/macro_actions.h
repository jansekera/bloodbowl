#pragma once

#include <array>
#include "bb/game_state.h"
#include "bb/rules_engine.h"
#include "bb/dice.h"
#include "bb/action_features.h"
#include <vector>
#include <cstdint>

namespace bb {

// ⭐ W-CIL (02.09.): pocet vetvi, ktere vydavaji REPOSITION cil (index 0 = zadna).
#define BB_REP_BRANCHES 14
// Rozpad vydanych cilu po vetvich: 5 cisel na vetev
//   [0] celkem  [1] obsazeno nasim  [2] obsazeno souperem  [3] volne v souperove TZ  [4] vlastni pole
// [0] celkem [1] nase [2] souper [3] volne v souperove TZ [4] vlastni pole
// [5] nedosahne v TOMHLE kole [6] ani s GFI [7] NEDOSAHNE ANI DO KONCE PULE
void takeRepositionTargets(long* out8xN);

// ⭐⭐⭐ W-DOSAH INVARIANT (04.09.2026): kolikrat byla nabidka ZABLOKOVANA,
//   protoze cil nesel dosahnout ani do konce pule (BB_REP_BRANCHES cisel,
//   jedno na vetev). Po opravě by [7] v `takeRepositionTargets` (NIKDY) melo
//   souhlasit s timhle poctem -- obe se inkrementuji spolecne.
void takeRepositionBlocked(long* outN);

// ⭐ Q19: kolikrat se BLITZ_AND_SCORE nabidlo -- V HLEDANI, ne ve hre.
long takeBlitzAndScoreOffersInSearch();

// W-GFI: rozpad vzdani „dosel pohyb" podle toho, jak daleko jeste bylo k cili.
//   [0] 1 pole  [1] 2  [2] 3  [3] 4+  [4] uz na cili
void takeMoveWalkLimitDist(long* out5);
// ⭐⭐ Q19: SKUTECNE tahy (greedyExpandMacro na zvolene makro, mimo hledani).
//   [0] vsechna zvolena makra  [1] z toho BLITZ_AND_SCORE  [2] z toho skoncilo TOUCHDOWNEM
void takeBlitzAndScoreReal(long* out3);


// P149 (06.10.2026): strop na úhyb v makrech BLITZ, REPOSITION a PICKUP (4+ a horší se nehraje;
// výjimky: poslední aktivace tahu, míč v posledním kole; skórující makra strop nemají). Zapnuto; vypínat jen pro párové
// měření „před / po“. takeDodgeCapStops: [0] zastavená chůze, [1] vyřazený blitzující, [2] tah bez nabídky
// blitzu, protože všechny proveditelné cíle vyřadil strop (P157c) —
// počítá i uvnitř hledání, čte se jen jako „zasáhl strop vůbec?“.
// Kostky bloku z místa, kde útočník stojí: kladné = vybírá útočník, záporné = vybírá obránce.
int blockDiceCount(const GameState& state, const Player& attacker, const Player& defender);
// P243 (3.11.2026): kostky BLOKU tak, jak je ocení nabídka AI (MCTSConfig::dauntlessInOffer = true:
// s Dauntless vyrovnaná síla, jako by hod prošel); čítač nabídek Dauntless se netiká.
int blockDiceCountAsOffered(const GameState& state, const Player& attacker, const Player& defender);
// Rána (blok i blitz) jen na 2+ kostky, které volíme my, nebo na jednu kostku s Block (uživatel 27.10.2026:
// „block na 1 kostku bez block se nemá dít“; nabídka hledání to tak dělá od 11.08.) nebo s Wrestle
// (uživatel 27.10.: „stejně jako bereš 1 kostku s block, tak ber stejně s wrestle — není turnover na both
// down“; pravidla ř. 8670–8677: Both Down s Wrestle položí oba, turnover jen když útočník drží míč —
// proto Wrestle neplatí pro nosiče). `dice` jako blockDiceCount (záporné = volí obránce). Jedna kostka bez
// Block a Wrestle = turnover 1/3, s nimi 1/6.
bool hitAllowed(const GameState& state, const Player& attacker, int dice);
// P242b: sloupec pojistky v obraně — kam nejdál k naší zóně doběhne soupeř v příštím tahu (nejvýš zóna).
int safetyDepthX(const GameState& state, TeamSide mySide);
// P227: smí AI poslat `blitzer` blitzem na `target`? Ne, když obránce volí ze 3+ kostek, ze 2 jen na
// soupeřova nosiče (kostky z pole, odkud hra bude blokovat). Vypínač kP227BlitzDice. Definice a důvod v .cpp.
// `macroDodgeCap`: doběh se přehraje se stropem úhybu makro AI (`blitzDodgeCapValue`, jak ho nastaví rozbalení
// BLITZ / BLITZ_AND_SCORE); greedyPolicy hraje blitz bez stropu ⇒ false (nález 3 kontroly 19.12.2026).
bool blitzDiceAllowed(const GameState& state, const Player& blitzer, const Player& target, bool macroDodgeCap);
// P389 (uživatel 19.12.2026: kostky blitzu vždy z pole sousedícího s cílem, kam blitz dojde — plán i exekuce):
//   podepsané kostky z pole dopadu (`blitzLanding`, chůze hry se stropem úhybu); kBlitzUnreachable = nedojde.
constexpr int kBlitzUnreachable = -99;
//   `macroDodgeCap` = chůze se stropem úhybu (makro BLITZ); surová akce BLITZ jde bez něj.
//   `landingOut` (volitelně) dostane pole dopadu, ať ho volající nepřehrává znovu.
int blitzDiceFromLanding(const GameState& state, const Player& blitzer, const Player& target,
                         bool dauntlessInOffer = false, bool macroDodgeCap = true, Position* landingOut = nullptr);

// Kolik hráčů strany v tomto tahu ještě může začít aktivaci (kdo nehrál ani se nepohnul a smí hrát).
int activationsStillAvailable(const GameState& state, TeamSide side, int excludePlayerId = -1);
void setDodgeCapEnabled(bool on);
// P162: „faul až jako poslední akce tahu“. Vypínač jen pro měření před/po a pro testy, které
// zkoušejí aritmetiku priorů s faulem v široké nabídce; ve hře zapnuto.
void setFoulOnlyLastEnabled(bool on);

// P131 doktrína kraje (uživatel 03.10.2026: „nestoupat na kraj hřiště - a když mám frenzy tak ne ani o jedno vedle“):
//   je řada `y` do `rows` řad od postranní čáry? Jedno místo pro všechna pravidla kraje (review 8.12.2026, nález 7).
//   Nosič (a kdo míč dostane — připravený hráč P180) vždy 2 řady (P169 krok 7: rohy klece musí mít kam stát a z řady 2
//   ho ani Frenzy nevysurfuje); zaostalec 1 řadu, proti Frenzy 2 (P345, `laggardSquare`).
constexpr int kCarrierSidelineRows = 2;
inline bool withinSidelineRows(int y, int rows) { return y < rows || y > 14 - rows; }
// Kolik řad od kraje je zakázaných hráči strany `side`, který míč nenese: 1, proti soupeři s Frenzy na hřišti 2
//   (druhým blokem dotlačí i z řady 1/13). Zaostalec (P345), odskok P219b a pole mimo kontakt P211e.
int sidelineRowsAgainst(const GameState& state, TeamSide side);

// Vypínače jednotlivých úprav z 07.10.2026 večer (P169/P170) — JEN PRO MĚŘENÍ každé změny
// zvlášť (uživatel 08.10.: „zkontroluj měření přesně změny samostatně“). Ve hře vše zapnuto;
// bit v masce = úprava VYPNUTA.
enum CageFeature : unsigned {
    kFeatPathRisk       = 1,    // P170: cena rizika ve výběru cesty 24 (vypnuto = 4)
    kFeatPickupForCage  = 2,    // nosič po zvednutí jen kam dojdou rohy + zvednutí hledáním jako zvednutí řadiče
    kFeatCarrierByCtl   = 4,    // nosičem bez klece nehýbe hledání („ani tři rohy“ už neuvolňuje) + nosič ke kleci
    kFeatCornersPassive = 8,    // roh postavené klece neblitzuje / nefauluje / blokuje jen bezpečně
    kFeatTimeRun        = 16,   // výběh na konci poločasu volí řadič; jen když sólo TD stihne
    kFeatSideline       = 32,   // nosič ≥ 2 pole od postranní čáry + (P345, 7.12.2026) zaostalec ne na krajní řadu, proti Frenzy ani vedle — vlastní bit nemá (oba registry plné): vypnutí měří OBĚ pravidla naráz
    kFeatLateFill       = 64,   // dostavba rohů po zvednutí hledáním
    kFeatMarkers        = 128,  // soupeř na kterémkoli z 8 polí u nosiče; krok nekončí v zóně; kdo odtlačí pryč
    kFeatPhaseOneBlitz  = 256,  // P172: blitz na proboření obrany + stojící klec nepřeskakuje rány
    kFeatCleanCageSearch = 512, // P174: plánovač hledá pole pro klec po celém dosahu nosiče (vypne i 16384 a 65536, které jsou uvnitř)
    kFeatForceScore     = 32768, // P178: ohrožený nosič, který do zóny dojde, skóruje příkazem řadiče (ne volbou hledání)
    kFeatScreenSpread   = 65536, // P178: předvýběr bezpečného pole bere pole ze všech vzdáleností, ne jen 24 nejdál
    kFeatMarkerToward   = 131072, // P179: markující hráč si stoupá mezi soupeře a nosiče, ne na nejbližší pole u soupeře
    kFeatReadyMate      = 262144, // P180: po tahu klece se jeden volný hráč postaví tak, aby příští tah po předávce došel do zóny
    kFeatScoreViaMate   = 524288, // P180: hrozí-li ztráta míče a nosič sám nedosáhne, TD předávkou přikáže řadič; míč v bezpečí + čas ⇒ zdržuje se i předávka
    kFeatReleaseNeedsNoSlack = 1048576, // P187: nosič se nevypouští, dokud má tým časovou rezervu (rohy ho dojdou)
    kFeatSafeRetreat    = 2097152, // P187: když bezpečné pole vpřed není a nosič stojí v dosahu rány, klec se staví i stranou / vzadu
    kFeatRootVeto       = 4194304, // P181/7: makra, která řadič klece zakazuje, se z kořene hledání vyřadí PŘED výpočtem
    kFeatCornerNoDodge  = 8388608,  // P190: na roh jen hráč, který tam dojde úplně bez hodu (ani úhyb s Dodge)
    kFeatEscapeContact  = 16777216, // P190: nosič, který začíná tah v kontaktu a klec ho neochrání, smí z kontaktu úhybem tam, kde je bezpečněji
    kFeatKeepBuiltCage  = 33554432, // P190: hledání neodvede nosiče z dostavěné klece pro malý zisk; ne na krajní řádky; nosič v bezpečí nepřihrává
    kFeatCornerPathReach = 67108864, // P190: „roh tam dojde“ se počítá podle cesty bez hodu, ne jen podle vzdálenosti
    kFeatLastTurnBestTd = 134217728, // P180 (6): v posledním kole poločasu řadič přikáže TD s největší šancí (nosičem i přes hod / předávkou)
    kFeatReadyMany      = 268435456, // P180 (7): agilní (AG 4+) — víc připravených hráčů, od sebe aspoň 3 pole
    kFeatReadyMateGfi   = 536870912, // P180 (9): připravené pole s doběhem přes GFI, když jiné nejde
    kFeatSafetyHandOff  = 1073741824, // P213: nosič v ohrožení předá spoluhráči, který s míčem uteče mimo dosah
    kFeatReadySurround  = 2147483648u, // P216: připravené pole podle nejhorší odpovědi soupeře — obstoupí ho, kdo dojde (⚠️ poslední volný bit)
    kFeatStall          = 2048, // P175: zdržování TD, když je míč v bezpečí
    kFeatSlackSafety    = 16384, // P177: dokud má tým časovou rezervu, klec jde bezpečně, ne co nejdál
    kFeatFallValue      = 8192, // P176: cena pádu podle vzdálenosti soupeře od míče; GFI nosiče daleko od soupeře
    kFeatScoreEarly     = 4096, // P175: hrozí-li rána na nosiče, TD přes hod má přednost před klecí
};
void setCageFeaturesOff(unsigned mask);
unsigned cageFeaturesOff();
inline bool cageFeatureOn(CageFeature f) { return (cageFeaturesOff() & f) == 0; }
// Další vypínače JEN PRO MĚŘENÍ (CageFeature nemá volný bit). Bit = úprava VYPNUTA.
//   P213 po částech (uživatel 18.10.: „rozděl ty dvě měření zvlášť“): útěk před TD předávkou (`2bfe769a`;
//   vypnuto = staré pořadí) · útěk s GFI a úhybem (`b77b8c55`). P216: příprava i bez bezpečného pole.
//   P217 (uživatel 19.10.: „dokud je bezpečná klec — nic jiného“): zdržování bankuje k zóně (1) ·
//   nejvyšší šance na TD s nejhorší odpovědí soupeře (3). (P219 blitz agilního podle šance srazit × odskočit — odstraněn 20.10., P220.)
//   P220 (uživatel 20.10.): agilní hráč nekončí přesun v kontaktu, leda u nosiče soupeře / jako asistence bloku.
enum ExtraFeature : uint64_t {   // 5.11.2026: 64 bitů (32 už nestačilo)
    kP213EscapeFirst = 1, kP213EscapeRolls = 2, kP216ReadyAnyway = 4,
    kP217StallBanks = 8, kP217BestChance = 16, kP219bEscapeByRisk = 64,  // 32 = P219, ODSTRANĚNO 20.10. (bral dobré blitzy; P220)
    kP220AgileNoContact = 128,   // P220: agilní přesun nekončí v kontaktu (výjimky nosič / asistence / vlastní blok)
    // P225: AI obránce nepoužije Stand Firm při nachystané pasti na Frenzy.
    kP225FrenzyTrapStandFirm = 256,
    kP227BlitzDice = 512,  // P227: blitz, kde volí obránce — ze 3+ kostek nikdy, ze 2 jen na soupeřova nosiče
    kP228DirtyCorner = 1024,  // P228: špinavý roh klece — hrozba rány na nosiče počítá i bloky na rohy v zóně soupeře
    kP229WallBreak = 2048,    // P229: zeď před klecí — pomalejší (nebo silnější) tým ji prolomí, rychlejší obejde
    kP230WallShift = 4096,    // P230: pomalejší klec u zdi, rána nejde — klec se přestaví po řadách na volnější křídlo
    kP230Backup = 8192,       // P230: ze zaostalců zůstane vzadu záloha (1–2 hráči přes šířku hřiště) na blitz zloděje míče
    kP230ShiftCap = 16384,    // P230: do strany jen do hranice riskEdge, jinak stát (do ní) / o sloupec dozadu (do 0,15) / nejnižší hrozba, ne vyšší než stát
    kP232RiskyForward = 32768, // P232: bez bezpečného pole vpřed i s rizikem do riskEdge; vpřed, není-li horší než stát
    kP232KeepThreat = 65536,  // P232: přesun hráče mimo klec (připravený, zaostalec, záloha, Wild Animal) nezvedne hrozbu na nosiče
    kP233WallClear = 131072,  // P233: pomalejší klec bez povolené rány čistí zeď od kraje ranami na 2 kostky naše s asistenty
    kP240GuardTarget = 262144, // P240: blok/blitz na hráče s Guard má v MCTS přednost (prior aspoň 0,20 jako nosič, P10a)
    kP241DoubleGfi = 524288,   // P241: útěk s míčem (P213) přes 2× GFI jen z dosahu soupeřů, nebo když pád nedá soupeři míč
    kP242OwnOccupied = 1048576, // P242a: přesun na pole, kde stojí spoluhráč, se nenabízí
    kP242SafetyDepth = 2097152, // P242b: pojistka v obraně stojí tak hluboko, kam nejdál doběhne soupeř (ne v zóně)
    kP244BlitzFirst = 4194304,  // P244b: riskantní blitz (do 1/3) se neodkládá, když je míč v bezpečí a sražení cíle otevře cestu
    kP245Obstruct = 8388608,    // P245: zástěna a hlídka zóny stojí tam, kde soupeřovu nosiči nejvíc zavazí (šance na TD, doběh s rizikem do 1/3)
    kP245CarrierBlitzGate = 16777216 // P245: blitz na soupeřova nosiče v obraně jen se šancí srazit ≥ 1/2 (nebo když nosič jinak skóruje s > 1/2); lovec (AG ≥ 4 + Strip Ball + Wrestle) rychlejšího/agilnějšího týmu bránu nemá
    , kP248HunterGuard = 33554432   // P248: lovec chráněn — blok/blitz mimo nosiče jen s revanší ≤ 0,15, v obraně číhá za hradbou
    , kP249CarrierBlitzFirst = 67108864 // P249: B4 — v obraně, když k soupeřovu nosiči nikdo z našich nesousedí (blok zdarma), se blitz nabízí jen na nosiče; brána P245 tu neplatí
    , kP249bCarrierBlock = 134217728    // P249b: blok na soupeřova nosiče i na 1 kostku bez Block a na 2 proti (nikdy 3 proti)
    , kP249cCarrierReroll = 268435456   // P249c: blok/blitz na soupeřova nosiče — přehodit (Pro, pak týmový) každý výsledek, který ho nesrazí ani nevezme míč
    , kP249dCarrierPush = 536870912     // P249d: nosiče, kterého jsme nesrazili, odsunout k našemu hráči, který ještě může blokovat; následovat
    , kP249eCarrierBlitzLast = 1073741824 // P249e: blitz na soupeřova nosiče PO PŘÍPRAVĚ (bezpečné přesuny ostatních — vstát, blíž, asistence), PŘED ZÁLOHOU (zvedač + 2 na zeď)
    , kP249fCarrierNoDodgeCap = 2147483648u // P249f: blitz na soupeřova nosiče nemá strop úhybu (i riziko nad třetinu, jako člověk)
    , kP250PickerPathRisk = 1ull << 32 // P250: zvedač volného míče podle šance celé akce (cesta: úhyby a GFI × zvednutí), ne jen zvednutí
    , kP250Surround = 1ull << 33       // P250: obestoupit volný míč — přesuny bez hodu na pole vedle míče (převaha zón kolem něj)
    , kP250PushOntoBall = 1ull << 34   // P250: při převaze kolem volného míče odtlačit hráče (i našeho řetězem) na pole s míčem ⇒ odraz k našim
    , kP302SurroundWorst = 1ull << 36  // P302: obestoupit volný míč na pole s nejmenší šancí soupeře ho zvednout (`opponentPickupChance`), jen když ji sníží; vypnuto = nejbližší pole (P250b)
    , kP304bActivation = 1ull << 38    // P304 bod 5: měřidla příštího tahu soupeře (zvednutí P302, výhled nosiče P245) počítají hod velkého hráče, vstávání pod MA 3 a zakořenění; vypnuto = vyrazí vždy (dřív)
    , kP304ProneBlock = 1ull << 37     // P304 bod 2: makro BLOCK i ležícímu s Jump Up (hod AG +2, neúspěch není turnover); vypnuto = jen stojící (dřív)
    , kQ3AgileEscape = 1ull << 39      // Q3 (uživatel 25.11.2026: „odskočení je pro agilní tým, vstát a zavazet pro silnější“): agilní ležící vedle soupeře dostane „vstát a odskočit“ s oceněním nejhorší odpovědi a „vstát a zůstat“ ztratí, když je odskok levnější a stání nic nedrží; neagilní beze změny
    , kN1ClearPath = 1ull << 40        // N1 (uživatel 21.11.2026: „N1 ano“): klec nepostoupí bezpečně ⇒ napřed rána na soupeře 2–3 sloupce před nosičem, po jehož sražení plán postoupí; pak plán znovu (1× za tah)
    , kN2CageLaneBlitz = 1ull << 41    // N2 (uživatel 25.11.2026: „1 A - vyhodnocení blitzu pro klec má vždy přednost“): v útoku soupeř v pruhu postupu klece (1–3 sloupce před nosičem, řady ±2) = cíl blitzu před vším ostatním
    , kN5FreeBackCorner = 1ull << 43   // N5 (uživatel 26.11.2026: „N5 začni“; zadání „každý zadní roh zvlášť“): zadní roh, jehož odchod hrozbu na nosiče nezvýší, je volný hráč (rána, přesun, křídlo)
    , kN1OverRisk = 1ull << 44         // N1c (uživatel 26.11.2026: „N1 - ano“): N1 i když plánovač krok přijal s rizikem (P232), pokud po sražení vyjde bezpečně (≤ 0,15)
    , kN2bLaneBlitzPlay = 1ull << 45   // N2b (uživatel 26.11.2026: „1 má se zahrát když se vybere - nevybírat z jiných“): blitz do pruhu klece zahraje řadič sám, po postupu klece
    , kN6UnifiedHit = 1ull << 46       // N6 (uživatel 26.11.2026: „Jsem pro zjednodušení a sjednocení pravidel obecně“; „2 sjednotit na povolení jedné kostky s block nebo wrestle všude“; „roh blitzuje jen když je za něj náhrada a zároven nikdo jiný není volný a zároven je potřeba pro Blitz dopředu pro posun klece“): všechny rány řadiče klece (i zeď P233) = 2+ kostky naše, nebo 1 s Block / Wrestle; roh klece blitzuje jen v N1, se zálohou a když nikdo jiný ránu nemá
    , kN5bOutsideFirst = 1ull << 47    // N5b (oprava N5, 26.11.2026; pořadí uživatele 27.10.: napřed hráči mimo klec, pak zadní rohy): blitz P229 bere volný zadní roh až po hráčích mimo klec (hra g0001: bližší volný roh vyhrál a klec přišla o roh pro postup)
    , kN2bTwoDice = 1ull << 48         // N2b2 (uživatel 27.11.2026: „n2b vrat naše 2 kostky - oddělí se“): blitz do pruhu N2b jen na 2+ kostky naše (vypnuto = 1 kostka s Block/Wrestle jako N1)
    , kN4aCrowdThreat = 1ull << 49     // N4a (uživatel 27.11.2026: „B nepodceňovat riziko vysurfování, bránit se mu“): hrozba rány na nosiče (singleHitThreat) počítá i odtlačení do davu — u lajny bez volného pole odtlačení je míč ztracen (Pushed, Stumbles, Down, Both Down bez Block); Stand Firm bez účinku
    , kN4bEdgeCage = 1ull << 50        // N4b (uživatel 26.11.2026: „N4 v tísni proti orkům i možnost i stát na kraji jen se dvěma rohy - nejen na kraji celá klec“; 27.11.: „1 tíseň je, když nemáme kudy jinudy jít k TD a nemáme rezervu, 2 vše zobecnit - orkové jsou proti trpaslíkům i rychlejší i silnější, pro tuto nouzi neplatí 3 - když se soupeři povede, vysurfuje nás i bez frenzy, … 5 ne - klec vždy jen rohy a prázdno aby nešel chainpush“): v tísni (druhý průchod plánovače bez časové rezervy) smí nosič stát na kraji (y = 0 / 14) jen se dvěma vnitřními rohy a prázdnými boky i dírou; hrozbu nese N4a
    , kN7FollowUpThreat = 1ull << 51   // N7 (uživatel 29.11.2026: „oprav obě vady klece“; vada g0052): hrozba P228 počítá follow-up blokaře rohu — blokař vstoupí na pole rohu (vedle nosiče: asistuje, drží zónu) a uvolní své pole (cesta pro blitz bez úhybu); soupeř volí ⇒ horší z variant s follow-upem i bez
    , kN3bTimeBinds = 1ull << 52       // N3b (uživatel 29.11.2026: „1 ano“ — vada g0121): krok vpřed NAD hranicí (N3 krok 3 i „dosavadní plán“) jen když by stání v tomto tahu stálo TD (potřeba tahů tempem klece > zbývající − 1); jinak dostavba na místě
    , kN1dAssistFirst = 1ull << 53     // N1d (uživatel 29.11.2026: „AI má vždy preferovat přijde pomoc a pak blitz na 2 kostky - když je pomocník k ruce“; g0121): N1 uvolnění cesty — bez rány na 2 kostky napřed pomocník bez hodu vedle cíle, pak blitz na 2+ kostky; teprve potom 1 kostka (N1b)
    , kN7bAllBlockers = 1ull << 54     // N7b (review 29.11.2026 — oddělit od N7): v hrozbě P228 volí soupeř blokaře rohu ze VŠECH sousedů rohu (nejhorší přiřazení), ne hladově podle šance roh odstranit; s follow-upem (N7) rozhoduje, čí pole se uvolní (g0052)
    , kN9NoProneByCarrier = 1ull << 55 // N9a (uživatel 29.11.2026: „nestavět nosiče vedle něj - jen roh“): krok klece nesmí skončit s nosičem vedle LEŽÍCÍHO soupeře (vstane a bije bez úhybu); omráčený smí, stání na místě beze změny (nouze = N9b faul)
    , kN9bProneFoul = 1ull << 56       // N9b (uživatel 29.11.2026: „pokud by měl být ležící u nosiče - zkusit na konci tahu faul ale předtím okolo guardy“): na konci tahu řadiče leží-li neomráčený soupeř vedle nosiče, volní hráči s Guard napřed na pole kolem něj (asistence), pak faul volným hráčem, který není roh; ve fázi klece (po postupu, ne výběh) nejde nikdo potřebný na roh příštího tahu (uživatel 2.12.2026 „všichni potřební jdou na klec … ostatní úkoly po pohybu klece“; nextTurnCorners, bez vlastního bitu)
    , kN9cCornerProneGuards = 1ull << 57 // N9c (uživatel 29.11.2026: „připouštím riziko na roh ale nestavět nosiče vedle něj - jen roh“ + „předtím okolo guardy“): leží-li neomráčený soupeř vedle ROHU klece (ne vedle nosiče) a po vstání by k nosiči došel, volní hráči s Guard na pole kolem něj (zóna + obranná asistence, bez Guard by v jeho zóně neasistovali); bez faulu; přesuny hlídá P232; ve fázi klece nejde Guard potřebný na roh příštího tahu (jako N9b)
    , kN20EscapeIsPhase3 = 1ull << 58  // N20 (uživatel 30.11.2026: „útěk předávkou je u mne signalizace začátku fáze 3“; „útěk dopředu … hlavně pro případ, že nestíháme dojít s klecí“; „zkus c“): útěk předávkou (P213) jen když klec do konce poločasu nedojde, jen DOPŘEDU (příjemce blíž zóně než nosič), s rezervou 0,15 proti kleci, a přepne řadič do fáze 3 (RELEASE)
    , kN21aHitKeepsCorners = 1ull << 59 // N21a (uživatel 30.11.2026: „povolit ránu, co ubere roh — jen když brání ohrožení nosiče“): rána řadiče (N1, P229, P233) nesmí ubrat rohy, které kolem nosiče ještě v tomto tahu dojdou bez hodu (odtlačený soupeř vedle našeho hráče = roh jen přes úhyb), leda by po ní hrozba na nosiče klesla
    , kN22FourCornersFirst = 1ull << 60 // N22 (uživatel 30.11.2026: „4 rohy mají přednost, pokud jdou provést — budou se hodit, že jsou blízko“; „nosič i klec jdou okolo sebe právě proto, aby nešli každý jinam“): ve fázi 2 (na nosiče teď někdo dosáhne) krok klece jen se 4 rohy; nemá-li je delší, kratší; nemá-li je žádný a na místě 4 stojí, klec stojí — leda čekání stojí TD (canWait)
    , kN22bLowAgMark = 1ull << 61      // N22b (uživatel 30.11.2026: „pokud je klec bezpečná s 3 rohy a čtvrtý jde obsadit soupeře s malou AG, aby neblitzoval na klec — tak jsem pro“; práh „AG2 — to je pro něj už nouzová situace“): výjimka z N22 — krok se 3 rohy smí, je-li po něm hrozba ≤ 0,15 a každý soupeř, který na nosiče dosáhne, má AG ≤ 2 a volný hráč ho bez hodu označí
    , kN23HitBeforeDodges = 1ull << 62 // N23 (uživatel 1.12.2026: „1 ano“ k „hledání nesmí vést nosiče přes 2 a víc úhybů, dokud jde rána na toho, kdo ho drží v zóně“; ab14 g0009/g0000 — dva úhyby ⇒ turnover místo rány napřed): kořen hledání nehraje ADVANCE nosiče přes 2+ úhyby, dokud smí hrát BLOCK/BLITZ na soupeře vedle nosiče (platí i v 8. kole — ADVANCE do zóny nedojde)
    , kN24MarkOnAdvance = 1ull << 63   // N24 (uživatel 2.12.2026: „3 ano vždy“ k „označování nejnebezpečnějších soupeřů volnými hráči při každém postupu klece, i ve fázi 3“; „ostatními volnými našemi označit ty, co mají nejvyšší možnost sebrat nám míč“): při postupu klece PŘED zaostalci (po rozích, připraveném P180 a záloze P230) volní hráči (ne rohy, ne pole vedle nosiče) bez hodu označí soupeře, kteří na nosiče ránu dají, od nejnebezpečnějšího (opponentHitThreat — týž výpočet jako hrozba); ve výběhu (P179) jen totéž pořadí; vypnuto = pořadí podle vzdálenosti i u N22b. Rezerva rohů (uživatel 2.12.2026 „1 ano“, ab18): nemarkuje volný hráč, bez kterého by klec příští tah obsadila bez hodu méně rohů — stojící klec i klec o pole vpřed, každá zvlášť (nextTurnCorners = cornersWithinReach na začátku příštího tahu); vlastní bit nemá (registr plný), měří se s N24
    , kN1bWiderHit = 1ull << 42        // N1b (uživatel 25.11.2026): N1 smí ránu na 1 kostku s Block/Wrestle a blitz/1 kostku rohem klece jen se zálohou
    , kP253PassPricing = 1ull << 35    // P253: brána přihrávky cení s přehozy (Pass/Catch/týmový) a dává přednost nabídkám bez týmového přehozu; vypnuto = hod × chycení bez přehozů (dřív)
};
void setExtraFeaturesOff(uint64_t mask);
uint64_t extraFeaturesOff();
inline bool extraFeatureOn(ExtraFeature f) { return (extraFeaturesOff() & f) == 0; }

// Agilní hráč: AG4+, nebo AG3 s Dodge (P220). Jedno místo pro P220 (nekončit přesun v kontaktu) i Q3 (odskok po vstání).
inline bool isAgilePlayer(const Player& p) {
    return p.stats.agility >= 4 || (p.stats.agility == 3 && p.hasSkill(SkillName::Dodge));
}
void takeDodgeCapStops(long* out3);
// P157d měřidlo: úhyby na 4+ ve skutečném tahu podle makra (MACRO_COUNT×3: strop / posl. aktivace / 8. tah s míčem).
void setRealExpansionMacro(int type);
void takeDodge4Real(long* out);
void noteRealDodge4(const GameState& state, const Action& action);
void takeDodge4RealLog(std::vector<std::array<int, 9>>& out);
// P245: [0] přesunů obrany posouzeno, [1] cíl změněn kvůli nosiči, [2] blitz na nosiče nenabídnut (šance < 1/2), [3] nabídnut výjimkou (nosič jinak skóruje). Kumulativní, nuluje se čtením.
void takeP245Obstruct(long* out4);
// P248: [0] blok lovce nenabídnut, [1] lovec vynechán jako blitzující, [2] lovec stažen za hradbu. Kumulativní, nuluje se čtením.
void takeP248Hunter(long* out3);
// P389: rozbalení blitzu do pruhu klece ve SKUTEČNÉM tahu — [0] na 1 kostku napřed pomocník, [1] pomocník cestou padl,
//   [2] 2+ kostky z pole dopadu bez pomocníka. Kumulativní, nuluje se čtením. Snapshot/add obaluje skutečné rozbalení.
constexpr int kP389Counters = 4;   // pomocník napřed, pomocník padl, pruh na 2+ kostky, pojistka (výběry se rozešly)
void p389Snapshot(long* out);
void addP389Real(const long* before);
void takeP389LaneHelper(long* out);
// P249: [0] B4 platilo (nabídka jen na nosiče), [1] blitz na jiný cíl vynechán, [2] brána P245 přeskočena kvůli B4. Kumulativní, nuluje se čtením.
void takeP249CarrierBlitzFirst(long* out3);
// P250: [0] zvedač změněn kvůli riziku cesty, [1] nabídnut přesun k obestoupení míče, [2] hráč odtlačen na volný míč. Kumulativní, nuluje se čtením.
void noteP250(int i);
void takeP250(long* out3);
// P302: [0] obestoupení na jiné pole než nejbližší, [1] obestoupení nenabídnuto (šanci soupeře nesníží). Kumulativní, nuluje se čtením.
void takeP302(long* out2);
// P253: (nabídka přihrávky jen díky přehozům, nabídka vyřazena kvůli přednosti skillů); čte a nuluje
void takeP253(long* out2);
// P249b–f: [0] blok na nosiče nabídnut navíc (b), [1] přehoz kvůli nosiči (c), [2] nosič odsunut jinam než rovně (d),
//   [3] blitz na nosiče odložen za přesun hráče mimo zálohu (e), [4] strop úhybu u blitzu na nosiče nepoužit (f). Kumulativní, nuluje se čtením.
constexpr int kP249ExtraSlots = 5;
void noteP249Extra(int i);
void takeP249Extra(long* out5);
// P249e: záloha pro blitz na soupeřova nosiče — zvedač + 2 na zeď = tři nehraní stojící hráči nejblíž nosiči, mimo toho,
//   kdo by blitzoval (pickBlitzer). Prázdné, když soupeř míč nedrží nebo na nosiče nikdo nesmí.
void carrierBlitzReserve(const GameState& state, std::vector<int>& out);
// Měřidlo P249f: nejlepší blitz na soupeřova nosiče (tentýž výběr jako hra): riziko neúspěchu, šance srazit / vzít míč.
//   false, když na nosiče nikdo nesmí.
bool carrierBlitzOdds(const GameState& state, double& fail, double& success);
// P220: zastavení agilního před kontaktem. Total = každé rozbalení vč. simulací (nenuluje se);
// Real = jen skutečně hraný tah (macro_mcts.cpp), čte a nuluje.
// N1: [0] vyzkoušeno, [1] cíl nalezen, [2] blok, [3] blitz, [4] z ran [2]+[3] na 1 kostku (Block/Wrestle), [5] z ran rohem
// klece (se zálohou). Počítá i hledání (řadič klece běží i v simulacích). Nuluje se čtením.
void takeN1PathClear(long* out12);   // 27.11.: [domácí 6, hosté 6]
// N2: [0] nabídnutý blitz v útoku s míčem, [1] z nich cíl v pruhu klece, [2] z nich v pruhu nějaký kandidát byl.
//   Počítá i hledání, i s vypnutým N2 (pro srovnání ramen). Nuluje se čtením.
void takeN2LaneBlitz(long* out6);   // 27.11.: [domácí 3, hosté 3]
// N2b: [0] po postupu klece byl v pruhu soupeř a blitz volný, [1] našel se blitzující (se zapnutým N2b ho řadič zahraje);
//   proč ne: [2] zdržování TD, [3] blitz už použit, [4] pruh prázdný, [5] v pruhu soupeř, ale blitzující nikdo.
//   Počítá i s vypnutým N2b (základna pro srovnání ramen) a i v simulacích, kde běží řadič klece. Nuluje se čtením.
void takeN2bLaneBlitz(long* out12);   // 27.11.: [domácí 6, hosté 6]
// N2b je od 27.11.2026 vypnuté (A/B škodilo); zapíná se jen výslovně (testy, A/B)
void setN2bLaneBlitzEnabled(bool on);
bool n2bLaneBlitzEnabled();
// Masky po stranách pro A/B (27.11.2026): po setSideFeatures platí při rozhodování AI maska strany na tahu
//   (SideFeatureScope v MacroMCTSPolicy::operator(); i pro její simulace). Bez volání beze změny (jedna maska).
void setSideFeatures(uint64_t homeOff, uint64_t awayOff, bool n2bHome, bool n2bAway);
// úprava čtená při provedení akce (mimo rozhodování AI) — maska strany `side`, která volbu dělá
bool extraFeatureOnFor(TeamSide side, ExtraFeature f);
struct SideFeatureScope {
    explicit SideFeatureScope(TeamSide side);
    ~SideFeatureScope();
    SideFeatureScope(const SideFeatureScope&) = delete;
    SideFeatureScope& operator=(const SideFeatureScope&) = delete;
private:
    bool active_;
    uint64_t savedMask_;
    bool savedN2b_;
};
long p220StopsTotal();
void addP220RealStops(long n);
long takeP220RealStops();

enum class MacroType : uint8_t {
    SCORE = 0,
    ADVANCE,
    CAGE,
    BLITZ,
    BLOCK,
    PICKUP,
    PASS_ACTION,
    FOUL,
    REPOSITION,
    END_TURN,
    BLITZ_AND_SCORE,
    HAND_OFF_SCORE,
    PASS_SCORE,
    CHAIN_SCORE,
    // P268 (uživatel 9.11.2026: „bomba i hod spoluhráčem“) — dřív je hlavní AI neměla vůbec. Rysy: BOMB sdílí
    // pozici BLOCK, THROW_TEAM_MATE pozici PASS_ACTION (extractMacroFeatures) ⇒ šířka vektoru se nemění.
    BOMB,
    THROW_TEAM_MATE,
    MACRO_COUNT  // = 16
};

// Makro, kterým míč odejde od nosiče k jinému hráči (předání, přihrávka, hod nosiče spoluhráčem). Jedno místo pro
// brzdy klece (one_cage.cpp P175/P180) — nový typ, který míč posílá dál, se přidá jen sem (simplify 9.11.).
inline bool macroPassesBall(MacroType t) {
    return t == MacroType::HAND_OFF_SCORE || t == MacroType::PASS_SCORE || t == MacroType::CHAIN_SCORE ||
           t == MacroType::PASS_ACTION || t == MacroType::THROW_TEAM_MATE;
}

struct Macro {
    MacroType type = MacroType::END_TURN;
    int playerId = -1;      // primary player
    int targetId = -1;      // target (blitz/block/foul/pass/relay)
    Position targetPos{-1, -1}; // target position (reposition)
    int thirdId = -1;       // third player (CHAIN_SCORE scorer)
    // HAND_OFF_SCORE (P180): pole, na které jde nosič předat (vedle příjemce). {-1,-1} = zvolí rozbalení.
    // Pole zóny, kam příjemce doběhne, nese `targetPos`.
    Position viaPos{-1, -1};
    // REPOSITION only: extra GFI squares the walk may roll for (0-2).
    // Default 0 keeps REPOSITION dice-free; the cage-advance planner sets
    // it for the ball carrier in tempo emergencies (user doctrine 2026-08-04:
    // "the carrier MUST arrive even at GFI dice cost near the end").
    int gfiAllowance = 0;
    // 09.09.2026: true for EVERY REPOSITION macro cage_advance.cpp emits
    // (corners AND carrier) -- that planner already makes its OWN careful
    // GFI decision per macro (`sa.needsGfi`, tracked outside this struct in
    // its own `macroGfi[]`, deliberately capped at ONE corner --
    // `GfiAllowanceAtMostOneCornerRestOpen`). `gfiAllowance` alone can't
    // signal "cage decided zero" vs "nobody decided yet", because corner
    // macros that get NO allowance still default to gfiAllowance=0 same as
    // an ordinary free-movement macro. W-GFI (`expandReposition`) must
    // never layer its own grant on top of a cage-managed macro, or it
    // breaks that invariant (found via CageAdvance unit tests failing at
    // W-GFI's unconditional deploy).
    bool cageManaged = false;
    // P156 (15.10.2026): REPOSITION hráče s Wild Animal, který napřed OHLÁSÍ BLITZ bez cíle — hod na
    // Wild Animal pak má +2 (2+ místo 4+, ř. 8666-8669) za cenu týmového blitzu. Uživatel 06.10.:
    // „pomůže Rat Ogrovi se pohnout na 2+ za cenu blitzu“.
    bool declareBlitz = false;
};

// P219: šance, že hráč na `from` se zbylým pohybem `moveLeft` (+ GFI) skončí tah mimo tackle zóny soupeře
// (nejvýš dva úhyby, Dodge = přehoz prvního; Frenzy ⇒ 0).

struct MacroExpansionResult {
    std::vector<Action> actions;
    bool turnover = false;
};

// Generate all available macros for the current game state
// dauntlessInOffer: price a block at the strength Dauntless would equalise to.
// ⚠️ This parameter default is NOT production. Production is
// MCTSConfig::dauntlessInOffer, which has been TRUE since 17.08.2026, and every
// engine call site passes config_.dauntlessInOffer explicitly. The false here
// exists only so the unit tests that call this directly keep asserting the raw
// offer; a new direct caller that omits the argument gets the non-production
// filter, which is the same "prices a different action than the one played"
// trap the arm was written to fix. Pass it explicitly.
void getAvailableMacros(const GameState& state, std::vector<Macro>& out,
                        bool dauntlessInOffer = false);
// N23: má kořen hledání vyřadit ADVANCE nosiče? `playable` = co kořen smí hrát (nabídka po vetu řadiče klece).
// Pravda, když nosič stojí v zóně, mezi `playable` je BLOCK/BLITZ na soupeře vedle něj a chůze ADVANCE má 2+ úhyby.
bool n23DropsCarrierAdvance(const GameState& state, const std::vector<Macro>& playable);

// ⚠️ READ THE UNIT BEFORE QUOTING EITHER OF THESE (P25, 2026-08-17).
//
// getAvailableMacros runs at the MCTS root AND at every expansion, so these
// count EVALUATIONS INSIDE THE SEARCH -- roughly a hundred per decision. They
// are NOT a count of anything that happened on the pitch, and the difference is
// not a rounding error: takeDauntlessRollEvalsInSearch reported 349 per game
// while the corpus logged 1.88 Dauntless rolls actually played. A factor of 186.
//
// They answer exactly one question, and answer it well: DID THE ARM RUN AT ALL?
// Zero means the two arms executed the same code, which makes that matchup a
// true null. Any other reading needs the played count instead, which comes from
// the event log: SKILL_USED with roll == SkillName::Dauntless for the rolls,
// HAND_OFF events for the hand-offs.
//
// The old names (takeDauntlessOfferCount, takeHandOffOfferCount) said "count"
// and were duly read as "how often we did it". Hence the rename.

// Times the block offer priced a block at the strength Dauntless would equalise
// to, per SEARCH EVALUATION, since the last call -- and resets. Only ever
// non-zero where dauntlessInOffer is set, so it needs no per-side bookkeeping.
// P389 (19.12.2026): blitz pairs the blitzer cannot reach are no longer priced
// (blitzDiceFromLanding returns kBlitzUnreachable first), so the blitz part of
// this count fell; it is not comparable with numbers from before P389.
long takeDauntlessOfferEvalsInSearch();

// Times a HAND_OFF (a PASS_ACTION macro whose target is adjacent) was put on the
// menu, per SEARCH EVALUATION, since the last call -- and resets. P21: the
// corpus logs zero hand-offs PLAYED across 3000 games while this reports 10.4
// per game offered, which is what separates "the gate never offers" from "the
// search never picks". Played hand-offs: count HAND_OFF events.
long takeHandOffOfferEvalsInSearch();

// --- P35 arm (2026-08-19): price a BLITZ block from the square the blitzer
// LANDS on, not the one he starts from.
//
// getBlockDiceCount counts the DEFENDER's assists around the attacker's square.
// A blitz moves first and blocks second (action_resolver.cpp:86-118), so
// block_handler.cpp:491 counts them on arrival. The candidate ranking counted
// them at home -- a blitzer in the open shows zero and can pick up several by
// stepping next to the target. Measured on the corpus (2026-08-19, 27 928
// reconstructed blitzes): the dice bracket changes in 16.2 %, and in 9.7 % it
// flips from "we choose" to "the opponent chooses", most often +1 -> -2.
//
// Per side, default OFF. Turning it on for one side only is what makes a paired
// A/B legible.
// LEAP do makrove chuze (26.08.2026). Gate se ptá na stranu MOVERA, ne na
// activeTeam -- Leap mají v korpusu jen soupeřovi wardanceři, takže per-side
// zapnutí je jediný způsob, jak měřit "wood-elf s rukama vs. bez rukou".
void setLeapWalkArm(TeamSide side, bool on);
bool leapWalkArm(TeamSide side);

// Times the arm actually changed WHICH blitzer gets sent, per SEARCH EVALUATION
// (read the unit warning above -- this is not a count of blitzes played). Zero
// over a matchup means both arms took the same decision, i.e. a true null arm.
// Tiká, když findMoveToward VRÁTÍ LEAP jako vítěze -- ne když ho jen připustí
// mezi kandidáty. OFF rameno LEAP vrátit nemůže, takže každý tik je z definice
// změněná volba. Je to počet VYHODNOCENÍ V SEARCHI, ne skoků na hřišti.
long takeLeapWalkPicksInSearch();

// --- M1/N10 (2026-08-25): a Blitz is a MOVE with a block inside it ---
// ⭐ NASAZENO 07.09.2026, rameno odebrano. Noc 27.->28.08.: +0,0177 +- 0,0069
//   (>2,5 sigma, 6/6 predpovedi). Vsechny tri pulky jsou od ted PRODUKCE.
//
// BB2016 l. 347-350: "He may make one block during the move. The block may be
// made AT ANY POINT during the move." The engine ended the activation on every
// block, so hit-and-run was impossible and a carrier could never open his own
// lane. The user reported it on 22.07; M9 measured the ceiling on 24.08 --
// 4.09 blitzes a game end stuck in contact with MA left and somewhere to go,
// AV7 pieces 1.5x more often than AV9.
//
// ⚠️ THE ARM COVERED ALL THREE HALVES AT ONCE, deliberately. They are one rule:
//   (1) the activation stays open after the block   (block_handler)
//   (2) the blitzer is OFFERED a retreat            (getAvailableMacros)
//   (3) the follow-up becomes a choice, l. 608-611  (block_handler)
// Splitting them into separate switches would measure a mixture: (1) without
// (2) is permission with nowhere to go, and (1)+(2) without (3) is mostly eaten
// by the push dragging him in before he can withdraw.
// Diagnostika B2: kolikrát se v hledání ocenil blok proti obránci, který by
// Wrestle POUŽIL, a útočník má Block -- tedy případ, kde se cena od naivní
// liší (2/6 místo 1/6). Není to rameno, jen měřidlo; cena je od 30.08.
// v produkci vždy.
long takeWrestleDefenderPricedInSearch();

// Diagnostika M1/N10: kolikrat blitz nechal aktivaci otevrenou, odmitl
// follow-up nebo dostal nabidku ustupu. Neni to rameno, jen meridlo; chovani
// je od 07.09. v produkci vzdy (rameno padlo po noci 27.->28.08., +0,0177
// +- 0,0069). Per SEARCH EVALUATION, jako ostatni citace tady.
long takeBlitzContinuationEventsInSearch();
// Internal: bump the counter from block_handler, which owns two of the three
// halves. Not part of the harness API.
void noteBlitzContinuationEvent();

// ⭐⭐ KLEC/K5 (10.09.2026): ustup NOSICE po vlastnim blitzu. Nabidka je
//   OCENENA (Q3 mez `P_fail * zbyvajici < 1`, P_fail z `pathFailProb`), takze
//   se meri DVOJICI: ELIGIBLE je jmenovatel (nosic blitzoval, stoji
//   v kontaktu, ma pohyb), OFFERED z toho ty, ktere cenou presly.
//   ⛔ Rozdil ma DVE priciny naraz (nebylo kam / prilis drahe) -- z teto
//     dvojice se neodlisi, viz komentar u definice.
//   Per SEARCH EVALUATION, jako ostatni citace tady.
long takeCarrierRetreatEligibleInSearch();
long takeCarrierRetreatOfferedInSearch();

// --- B2 arm (2026-08-25): price a block against a defender who can WRESTLE ---
//
// blockDieBadFraction knew only the ATTACKER's Block and returned 1/6 with it.
// BB2016 l. 8670-8676: Wrestle places BOTH players prone "even if one or both
// have the Block skill", so against a Wrestle defender BOTH_DOWN is bad for us
// too and the truth is 2/6. On one die that is 16.7% against 33.3%; on two dice
// -- which is what Guard buys -- 2.8% against 11.1%, a FOURFOLD underestimate.
//
// M7 measured the ceiling on the 6 000 corpus games containing a skaven:
// 5.45 blocks a game land on a Wrestle defender, 15.1% come up Both Down, and
// every single one of those put our own body on the ground as well.
//
// Per side, default OFF.
// Times the arm actually changed the price -- defender has Wrestle AND the
// attacker has Block, the only case where the two answers differ.
// ⭐ 27.08.: kolikrát rameno ZMĚNILO VOLBU blitzujícího (ne kolikrát se lišila
// cena). Bez tohohle se „rameno jednalo" nedá odlišit od „rameno se dívalo" --
// táž oprava, jakou dostalo P35.

// --- P38 arm (2026-08-19): derive the carrier's destination square from the
// cage it would produce (user's rule, spec 15.0c).
//
// expandAdvance picks a y-offset by counting tackle zones on the route; the
// four squares that will BE the cage never enter the choice. Corpus measurement
// (19 964 turns): a reachable square giving a full clean cage -- four corners,
// all clean, no other neighbour of the carrier, four free bodies able to reach
// those corners -- exists in 95.6 % of turns, and in 25.7 % of those the carrier
// already stands on one. The rule is met in 2.7 %. Body budget blocks 3.7 %,
// the opponent 0.7 %; the rest is the choice of square.
//
// ⚠️ The arm only ranks squares within ONE square of the best available forward
// progress: K9a (schedule floor) is our strongest predictor at 20.7 sigma, so
// this changes WHICH square the carrier ends on, never how far it goes.
void setCageAwareAdvanceArm(TeamSide side, bool on);
bool cageAwareAdvanceArm(TeamSide side);

// Repicky KLECOVÉHO KRITÉRIA (30.08.2026): tiká, jen když kritérium ZMĚNILO
// volbu pole oproti výběru bez něj. ⛔ `takeCageAwareAdvancePicksInSearch`
// se na to použít NEDÁ -- tiká i placebu, takže v běhu „rameno proti placebu"
// by obě strany hlásily „rameno jednalo".
long takeCageCritRepicksInSearch();

// M12 krok 1 (30.08.2026): diagnostika ADVANCE, NEZÁVISLÁ na ramenech.
//   resigned         -- kolikrát záložní smyčka stáhla `steps` na 0
//   resignedButSideFree -- kolikrát z toho existovalo volné pole bez TZ
//                          s postupem >= 1 uvnitř rozpočtu, MIMO přímku
// Podíl druhého k prvnímu říká, jestli je 2D hledání VADA, nebo taktika.
// Q3 (30.08.2026): měřidlo ke vstávání, NEZÁVISLÉ na ramenech.
//   offered            -- kolikrát se ležícímu nabídlo vstát
//   offeredNextToEnemy -- kolikrát z toho stál vedle STOJÍCÍHO soupeře,
//                         tedy v té drahé větvi („dávám mu blok zadarmo")
long takeStandOfferedInSearch();
long takeStandOfferedNextToEnemyInSearch();
long takeStandOfferedNextToHitterInSearch();
// Testovací přístup k šanci blitzu srazit cíl nebo mu vzít míč (estimateBlitzOdds.success) — hlídá, že odhad čte
// stejná rozhodnutí o Wrestle jako resolver (SSOT 5.11.2026).
double blitzKnockOddsForTest(const GameState& state, const Player& blitzer, const Player& target);
// P389: nejhorší odpověď soupeře hráči `p`, kdyby stál na `q` (worstReplyCost).
double worstReplyCostForTest(const GameState& state, const Player& p, Position q);
// N2: soupeř `def` v pruhu postupu klece před nosičem `carrier` (inCageLane).
bool inCageLaneForTest(const Player& def, const Player& carrier);
// P389: stupeň přednosti pruhu klece dvojice (laneTierFor): 0 žádná, 1 na 2+ kostky, 2 na 1 kostku s pomocníkem.
int laneTierForTest(const GameState& state, const Player& blitzer, const Player& target);
// Kontrola P389 č. 4 (L3): týž stupeň, jak ho spočítá nabídka (Dauntless v nabídce zapnutý) — má se shodovat s potvrzením.
int offerLaneTierForTest(const GameState& state, const Player& blitzer, const Player& target);
// P381 měřidlo (obrana před surfem, uživatel 16.12.2026): stojící hráči strany `side` na krajní řadě / sloupci (`onEdge`)
// a z nich ti, které stojící soupeř dosáhne blitzem a rána z pole dopadu je pošle do davu (`exposed`; čte se jako výběr
// cíle blitzu — `blitzSurfLanding`). Volat na začátku tahu soupeře (jeho pohyb už obnoven).
// P381 rozpad (19.12.2026): v dosahu surfu podle toho, proč tam hráč na konci tahu stojí — sám došel (hasMoved),
//   jednal bez pohybu, nejednal v soupeřově zóně (utéct = úhyb), nejednal volný.
struct EdgeExposure {
    int onEdge = 0; int exposed = 0; bool carrierOnEdge = false; bool carrierExposed = false;
    int exposedMoved = 0; int exposedActedStill = 0; int exposedIdleMarked = 0; int exposedIdleFree = 0;
};
EdgeExposure edgeSurfExposure(const GameState& state, TeamSide side);
double blitzApproachRiskForTest(const GameState& state, const Player& mover,
                                const Player& target);
// Kde se makrova chuze vzdava: [nenasel, obchazka, smycka, stoji, limit].
void takeMoveWalkBailout(long* out5);
// Profil chuze: [dosla, soucet kroku pri smycce, smycek na kroku 0,
// soucet vzdalenosti pri smycce]. Bez `dosla` nema pocet vzdani jmenovatel.
void takeMoveWalkProfile(long* out4);
// M14b (2026-09-01, NASAZENO 2026-09-09): prepinac odstranen, BFS cesta
// (nextStepTowardAdjacent, pathfinder.cpp) je jedina cesta blitzujiciho.
// Motivace a cisla viz pathfinder.cpp a evidence/task_queue.md.
void noteProneActionTaken();
long takeProneActionPicksInSearch();
void setStandUpPricingArm(TeamSide side, bool on);
bool standUpPricingArm(TeamSide side);

// ⭐ Q3 rozdeleno (03.09.): Q3-N jen PRIDA utek, Q3-O teprve ODEBERE „zustat".
//   Q3-O bez Q3-N se nezapne. Stare `standUpPricingArm` = obe naraz.
void setStandUpEscapeArm(TeamSide side, bool on);
bool standUpEscapeArm(TeamSide side);
void setStandUpRemoveStayArm(TeamSide side, bool on);
bool standUpRemoveStayArm(TeamSide side);
long takeStandUpPricingRepicksInSearch();
long takeStandEscapeOfferedInSearch();

// ⭐ W-GFI cena sekvence GFI hodu (04.09.2026, definice v macro_actions.cpp).
// Pravdepodobnost, ze aktivace SKONCI turnoverem kvuli `gfiSquares` (0-2) GFI
// hodum za sebou; tymovy reroll kryje jen PRVNI neuspech, takze to NENI
// `1-(1-p)^n`. Vystavena ven 08.09.2026 pro `nextStepTowardAdjacent`
// (pathfinder.cpp), aby cesta a repozice ocenovaly GFI TYMZ vzorcem --
// dve kopie tehoz pravidla by se rozesly (viz `endBlockActivation`, M1/N10).
// Domena `gfiSquares` je [0,2]; volajici si vstup clampuje.
// Cíl jednoho hodu z `gfiTarget` (P339, 10.12.2026 -- dřív vlastní `blizzard ? 2/6 : 1/6`).
double gfiSequenceFailProb(int gfiSquares, bool rerollAvailable, Weather weather);
// P159 (17.10.2026): pravděpodobnost turnoveru akce spočítaná z hodů (úhyby + GFI + kostky bloku
// dohromady; zvednutí míče se nepočítá). −1 = akce, které se odklad netýká.
double macroDirectRisk(const GameState& state, const Macro& m);
// Stupeň rizika podle pravděpodobnosti selhání (uživatel 17.10.): 0 = do 1/6 (2+, kdykoli),
// 1 = do 1/3 (3+, na konci tahu), 2 = víc (jen když není méně riskantní možnost).
int riskTier(double pFail);
// ⭐ P244b (uživatel 3.11.2026: „AI může riskantní akci odkládat - ale … když je míč safe - začít kolo
//   blitzem Ogra aby se někudy dalo projít pak“; návrh odsouhlasen „ano“). Výjimka z odkladu P159:
//   blitz se hraje hned, když (1) náš nosič stojí mimo dosah všech soupeřů (anyOpponentReaches —
//   ani turnover hned teď by míč nevydal), (2) jiný náš hráč, který ještě nehrál, stojí v tackle zóně
//   JEN cíle — po sražení odejde bez úhybu, (3) riziko blitzu je stupně 1 (do 1/3). Čte se, nehledá.
bool blitzOpensPathWithBallSafe(const GameState& state, const Macro& blitz);

// ⭐ W-GFI (04.09., NASAZENO 09.09.2026, nepodmineny): volnemu hraci
//   mirici na REPOZICI (bezpecnost/screen/marker/roh, ne nosic) se GFI
//   povoli, jen kdyz P_fail(cela cesta) * zbyvajici aktivace < 1 -- misto
//   pausalniho zakazu. Prepinac odstranen, diagnostika zustava.
// [0] gap>0 nastal (prilezitost) [1] povoleno [2] zamitnuto jako prilis drahe
// -- [1]+[2] MUSI souhlasit s [0].
// [opportunity, granted, tooRisky, reached (z granted), turnover (z granted)]
void takeRepositionGfiStats(long* out5);
// ROZPAD ZBYTKU (09.09.2026, potvrzeno LIMIT=98,5 %) z takeRepositionGfiStats
// (granted - reached - turnover) podle g_mw* buketu. [limit, noStep, other]
void takeRepositionGfiZbytekBreakdown(long* out3);
// Rozpad prislusnosti turnoveru z granted-GFI pokusu: [dodge, gfi, jine].
void takeRepositionGfiTurnoverCause(long* out3);

// ⭐ Q3 (03.09.): co stoji vstavani, OBE vetve.
//   [0] utek zkusen [1] z toho TURNOVER [2] „vstat a zustat" zkuseno [3] z toho TURNOVER
//   [4] z toho DODGE [5] z toho GFI — rozpad UVNITR uteku
//   [6] utek NENABIDNUT, protoze P_fail*zbyvajici >= 1
//   [7] pojistku zabrala ZED
void takeQ3StandUpCost(long* out9);   // 9. slot: kolikrat rameno ODEBRALO "zustat" (Q3-O)
long takeStandEscapeImpossibleInSearch();
//   offeredNextToHitter -- z toho vedle souseda s Mighty Blow / Claw / Piling
//                          On, kde ta rána zdarma je navíc DRAHÁ

long takeAdvanceResignedInSearch();
// ⭐ KLEC/P9: která větev vybrala cíl nosiče (přímka / 2D záloha / rezignace).
//   Bez toho nejde vědět, kam patří klecové kritérium -- `armChoseSquare` je
//   za ramenem, které je default OFF. Součet = všechna volání expandAdvance.
long takeAdvanceTargetSourceLine();
long takeAdvanceTargetSourceSquare();
long takeAdvanceTargetSourceNone();
// K3: kolikrat sken PREBIL primku (stejny postup, ale cistsi rohy klece).
long takeAdvanceTargetCageOverrode();
long takeAdvanceResignedButSideFreeInSearch();

// --- P40 placebo arm (2026-08-20): the SAME square search as P38, minus the
// cage criterion.
//
// P38 bundles three changes at once and its +0.0827 cannot be attributed:
// (A) lateral freedom -- the baseline computes the target arithmetically and
// every candidate lies on one line forward; (B) the cage criterion; (C) it
// bypasses the fallback loop that otherwise pulls `steps` down to 0, i.e. the
// carrier does not move at all (that is literally P39).
//
// The placebo is identical to P38 in EVERYTHING -- same step budget, same
// `prog >= maxProgress - 1` band, same tackle-zone filter, same bypass of the
// fallback -- and differs ONLY by dropping cageScoreForSquare. So:
//   placebo ~ P38  => the finding is "the carrier could not step aside", not
//                     the cage, and P32/P9/P35 become one brief about WHERE;
//   placebo < P38  => the cage criterion earns part of the gain.
//
// Corpus evidence that motivated it (fable_p38_decomposition_20260820.md):
// over the 5 213 turns where the carrier neither moved nor acted, the placebo
// would find a square in 97.9 % of them and P38 in only 58.9 % -- the cage
// criterion BLOCKS the arm in two out of five idle turns.
//
// ⚠️ Both arms must never be on at once; setting one clears the other, so a
// caller cannot accidentally measure their sum.
void setPlaceboAdvanceArm(TeamSide side, bool on);
bool placeboAdvanceArm(TeamSide side);

// Times the arm actually moved the carrier's target square, per SEARCH
// EVALUATION. Zero over a matchup means both arms took the same decision.
long takeCageAwareAdvancePicksInSearch();

// P211 (15.10.2026): agilní hráč (Dodge / AG 4+) v kontaktu uteče až na konci tahu — makro přesunu
// pro prvního takového, nebo false. Volá MacroMCTSPolicy, když hledání chce tah ukončit.
bool endOfTurnEscape(const GameState& state, Macro& out);

// Expand a macro into a sequence of low-level actions via greedy heuristics.
// Modifies state in-place as actions are executed.
MacroExpansionResult greedyExpandMacro(GameState& state, const Macro& macro,
                                       DiceRollerBase& dice);

// Stall-aware step budget for a ball carrier's own movement (shared by the
// ADVANCE expansion and the PICKUP advance continuation). Exported so the
// staged pickup planner can project the carrier's post-pickup position for
// its cage-fill stage with the SAME arithmetic the executor will use.
int carrierStallAwareSteps(const GameState& state, const Player& carrier,
                           const TeamState& myTeam);

// Extract NUM_ACTION_FEATURES features for a macro (shared count with action_features.h for policy reuse)
void extractMacroFeatures(const GameState& state, const Macro& macro, float* out);

} // namespace bb
