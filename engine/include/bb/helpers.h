#pragma once

#include "bb/coach_choice.h"
#include "bb/game_state.h"
#include "bb/dice.h"
#include "bb/game_event.h"
#include "bb/action_result.h"
#include <vector>
#include <algorithm>

namespace bb {

// P249 (SSOT, 5.11.2026): zablokuje tenhle hráč v tomto tahu soupeře vedle sebe zdarma (bez blitzu)? Stojí, ještě
//   nehrál a má zóny; ležící jen s Jump Up (ř. 8200-8204: „may also declare a Block Action while Prone“).
//   Jediné místo — čte ho B4 (nabídka blitzu, macro_actions) i odsun nosiče P249d (block_handler).
inline bool blocksThisTurnForFree(const Player& p) {
    if (p.hasActed || p.lostTacklezones) return false;
    return p.state == PlayerState::STANDING || (p.state == PlayerState::PRONE && p.hasSkill(SkillName::JumpUp));
}

// P77 (SSOT 1.12.2026 — dřív 5 kopií v move_handler, pathfinder ×3, macro_actions ×2): Break Tackle „may only be used
//   once per turn“ — platí na úhyb, jen dokud nebyl použit a Síla opravdu nahradí Obratnost (ST > AG); ten úhyb ho spotřebuje.
inline bool breakTackleApplies(const Player& p) {
    return p.hasSkill(SkillName::BreakTackle) && !p.breakTackleUsedThisTurn && p.stats.strength > p.stats.agility;
}
inline void spendBreakTackleOnDodge(Player& p) {
    if (breakTackleApplies(p)) p.breakTackleUsedThisTurn = true;
}

inline void emitEvent(std::vector<GameEvent>* events, GameEvent evt) {
    if (events) events->push_back(evt);
}

struct BlockDiceInfo {
    int count = 1;
    bool attackerChooses = true;
};

// Tacklezone counting (excludeId: player to skip in TZ check)
int countTacklezones(const GameState& state, Position pos, TeamSide friendlySide,
                     int excludeId = -1);
int countDisturbingPresence(const GameState& state, Position pos, TeamSide friendlySide);

// Next step of a blitz-style approach walk toward targetPos: among free
// on-pitch squares adjacent to `from`, distance stays primary and enemy
// tackle zones break ties (scoreMoveAction's 20/12 weights). The mover's
// own current square counts as free (it vacates it). Returns {-1,-1} when
// no candidate exists. Shared by the BLITZ executor (action_resolver) and
// the blitzer-selection risk estimate (macro_actions) so the estimate
// prices exactly the walk that will happen (items 7+14).
Position pickApproachStep(const GameState& state, const Player& mover,
                          Position from, Position targetPos);

// Cíl hodu na AG: 7 − AG − modifikátor hodu (+ pomáhá), ořez 2..6 (ř. 445-449). Jediné místo pravidla.
int agilityRollTarget(int agility, int modifier);
// Cíl hodu GFI: 2+, za sněhové bouře 3+ (ř. 1701-1703, 1489-1491). PHP `GfiRoll::cil`.
int gfiTarget(Weather weather);

// Agility roll targets (clamped to 2-6)
// `withDivingTackle` = −2 za skokana (ř. 8076-8078): ocenění AI ano (skok použitý, jen když obrátí úspěch, dává tutéž
// šanci jako −2 vždy); hod úhybu se porovná napřed s cílem bez skoku (`DodgeChoices`).
// `withBreakTackle` false = kouč Break Tackle na tenhle úhyb nepoužil (14.12.2026, `dodgeRoll` v move_handler.cpp).
int calculateDodgeTarget(const GameState& state, const Player& player,
                         Position dest, Position source, bool withDivingTackle = true, bool withBreakTackle = true);

// Diving Tackle po hodu úhybu (OPRAVENO 14. 12. 2026, review 12. 12. L8; ř. 8072-8085: „MAY use this skill AFTER an
// opposing player attempts to dodge“, „may be used on a re-rolled dodge if not declared for use on the first Dodge
// roll“; dřív −2 vždy a skokan si nelehl). `tacklers` = soupeři, kteří smí skočit (zóna na opouštěném poli);
// `attemptRoll` po každém hodu úhybu: projde-li bez skoku a se skokem (`withDt`) ne, skočí první kandidát (AI) nebo
// koho kouč potvrdí (USE_DIVING_TACKLE) ⇒ `tacklerId`, cíl dál `withDt` (i přehoz). Lehnutí řeší volající.
// Break Tackle po hodu (uživatel 15.12.2026: „break tackle can be used after dodge roll for seeing if it actually
// helps“; ř. 7987-7991 čas volby neurčují, BB2020 ho dává po hodu): smí-li (`btUsable`) a hod by s ST místo AG prošel
// a bez něj ne, AI ho použije, kouč dostane otázku USE_BREAK_TACKLE ⇒ `btUsed` (spotřebován, platí i pro přehoz).
// Pořadí po hodu: Break Tackle → Diving Tackle soupeře → znovu Break Tackle (skok ho mohl teprve zachránit).
struct DodgeChoices {
    int base;          // cíl bez skoku a bez Break Tackle
    int withDt;        // se skokem
    std::vector<int> tacklers;
    int tacklerId = -1;
    bool btUsable = false;
    int btBase = 0, btWithDt = 0;   // cíle s Break Tackle
    bool btUsed = false;
};
// P378: kolikrát se v hodech úhybu Break Tackle opravdu použil (od posledního čtení; čte a nuluje).
long takeBreakTackleUsed();
// Cíl, který po dosavadních volbách platí.
inline int dodgeTargetNow(const DodgeChoices& d) {
    return d.btUsed ? (d.tacklerId >= 0 ? d.btWithDt : d.btBase) : (d.tacklerId >= 0 ? d.withDt : d.base);
}
std::vector<int> divingTacklers(const GameState& state, const Player& dodger, Position source);
// Rusi nektery ze souperu, kteri drzi tacklezonu nad polem `from`, dovednosti
// Tackle reroll z dovednosti Dodge?
// Tackle, BB2016 r. 8566-8571: "Opposing players who are standing in any of this
// player's tackle zones are NOT ALLOWED TO USE THEIR DODGE SKILL if they attempt
// to dodge out of any of the player's tackle zones." Rusi se tim REROLL, ne
// modifikator -- Dodge zadny nema (viz komentar v `calculateDodgeTarget`).
// ⭐ Existuje jako JEDNA definice zamerne: tentyz vyraz mel `move_handler.cpp`
// rozepsany inline a ocenovaci vrstva ho nemela vubec. Tataz trida rozdvojeni,
// ktera dnes (09.09.) stala opravu L2 (commit 131a1779).
bool tackleNegatesDodgeReroll(const GameState& state, const Player& mover,
                              Position from);
// Leap, l. 8276-8277: holy Agility hod, ZADNE modifikatory krome Very Long
// Legs -- zadne tackle zony, zadne +1 za dodge. Sdileny mezi resolverem
// (move_handler) a ocenenim (macro_actions), aby cena nemohla utect od
// pravidla; tataz unifikace, jakou po item7 dostal pickApproachStep.
// M4/N15 (29.08.2026): kolik poli navic smi hrac ujit pres Go For It.
// r. 8487-8490 (Sprint): "may attempt to move up to THREE extra squares rather
// than the normal two when Going For It." r. 8577-8578 (Take Root): zakorenény
// "may not Go For It".
// ⭐ Existuje jako JEDNA definice zamerne: tentyz vyraz byl rozepsany na
// ctrnacti mistech v `macro_actions.cpp` bez Sprintu i bez zakoreneni, kdezto
// `rules_engine.cpp`, `pathfinder.cpp` a `move_handler.cpp` ho mely spravne --
// tj. presne ten druh rozdvojeni, ktere u `endBlockActivation` (M1/N10, 25.08.)
// zpusobilo, ze oprava sedela jen v jedne z obou kopii.
int maxGfiSquares(const Player& player);

// Kolik pohybu hraci zbyde POTE, co vstane -- pro stojiciho je to jeho pohyb.
// BB2016 r. 690-695: vstani stoji TRI pole; pod 3 MA je to hod na 4+ a po nem
// "he may not move further squares unless he Goes For It" (=> nula).
// r. 8196-8198: Jump Up vstava ZDARMA, pokud nedeklaroval Block Action.
// Jedno misto pro pravidlo -- pouziva ho nabidka akci i vyber zvedace mice.
int movementAfterStandUp(const Player& player);

int calculateLeapTarget(const Player& player);
int calculatePickupTarget(const GameState& state, const Player& player);
// Same roll, priced as if `player` stood on `at` -- macro generation needs
// the target BEFORE the picker walks to the ball (tackle zones are counted
// on the ball's square, not on the picker's current one).
int calculatePickupTargetAt(const GameState& state, const Player& player,
                            Position at);
// P305 (16.11.2026): šance, že hod na zvednutí na `at` vyjde, se Sure Hands jako vlastním přehozem (týmový přehoz
// se nepočítá — sdílený zdroj tahu). Jediný vzorec pro P250 zvedače, řadič klece (planStart) i měřidlo P302.
double pickupRollChance(const GameState& state, const Player& player, Position at);
// Really Stupid: stojí vedle hráče spoluhráč, který sám Really Stupid není? (+2 k hodu, ř. 8393-8396). Hod (big_guy_handler)
// i odhad AI (P304 bod 5) jedním místem.
bool reallyStupidHasHelper(const GameState& state, const Player& player);
// P394 — Tentacles (ř. 8586-8595): z chapadláků vedle `from` (soupeř, stojí, má zóny) smí chytat jen jeden, volí kouč
// soupeře; AI bere nejsilnějšího (při shodě ST prvního v pořadí `getAdjacent` — PHP prvního v pořadí hráčů na hřišti;
// hod ani odhad se tím neliší, jen id chapadláka v události). Hod (move_handler `checkTentacles`)
// i odhad (pathfinder `tentaclesEscape`) jedním místem; PHP `MoveHandler::chapadlak` totéž. nullptr = nikdo.
const Player* strongestTentaclesGrabber(const GameState& state, const Player& mover, Position from);
// P321 — cíl hodu na vstání (ř. 690-692: 4+). Timmm-ber! (ř. 8625-8636): +1 za každého sousedního spoluhráče, který
// stojí a není v soupeřově tackle zóně; „a 1 is always a failure“ ⇒ cíl nejníž 2. Hod (move_handler) i odhad AI
// (pathfinder nextTurnMoveChance) jedním místem.
int standUpTarget(const GameState& state, const Player& player);
// Šablona vhazování natočená `dir` (jednotkový směr podél hřiště nebo k lajně), D6: 1-2 vlevo od směru, 3-4 rovně,
// 5-6 vpravo; posun o jedno pole. Ball & Chain (ř. 7829-7833) a Swoop (ř. 8549-8558). Vzor PHP templateOffset.
Position throwInTemplateStep(Position from, Position dir, int d6);
int calculateCatchTarget(const GameState& state, const Player& catcher, int modifier = 0,
                         bool accuratePass = false);

// Block helpers
// tzExcludeId: CRP "except the player being blocked" — exclude from TZ check
int countAssists(const GameState& state, Position targetPos, TeamSide assistingSide,
                 int excludeId1 = -1, int excludeId2 = -1, int tzExcludeId = -1,
                 // BB2016 l. 8160: Guard "may not be used to assist a FOUL",
                 // and l. 1849-1851 lists no exception for it: "No player from
                 // either side may assist a foul if they are in the tackle zone
                 // of an opposing player." resolveFoul passes false. Default
                 // true keeps every block caller unchanged.
                 bool guardApplies = true);
BlockDiceInfo getBlockDiceInfo(int attST, int defST);
int getPushbackSquares(Position attackerPos, Position defenderPos, Position out[3]);
// Pošle rána z `from` hráče na `victim` do davu? Ř. 639, 650-651: odtlačený jde do davu jen tehdy, když některé ze tří
// polí odtlačení je mimo hřiště a žádné na hřišti není volné (`pushOne`). `occ` = obsazení polí v okamžiku rány.
// P377 (Dodge proti davu) a P379 (AI chystá surf). Neřeší Stand Firm / Side Step / kořen cíle — to volající.
bool blockPushesIntoCrowd(const GameState& occ, Position from, Position victim);
// P379b: zastaví obránce ránu do davu sám? Take Root vždy (ř. 8578-8579), stojící Stand Firm (ř. 8508-8511; v blitzu
// útočníka s Juggernautem ne, ř. 8191-8195), stojící Side Step (pole si vybere sám). Odhad „může“, ne volba kouče.
// Jediné místo pro P377 (dodgeKeepsSurfRisk), P379 (surfFollowHold, surfBlitzSquare) a P379b (estimateBlitzOdds).
bool surfStoppedByDefender(const Player& att, const Player& def, bool isBlitz);
Position scatterDirection(int d8);

// Pole volného míče, ke kterému má AI táhnout: míč ležící na hřišti, nebo — v bonusovém kole Blitz!
// (ř. 1334-1341) — místo dopadu výkopu, které oba trenéři znají, protože rozptyl je před tabulkou
// (ř. 1242-1248). Dopad mimo hřiště / do kopající poloviny (touchback) ani držený míč pole nemá
// ⇒ {-1,-1}. ⛔ Míč ve vzduchu nikdo nezvedne: na pole dopadu se smí postavit (při dopadu chytá).
Position looseBallSquare(const GameState& state);

// Recenze P239 (2.11.2026, LOW-2): JEDINÉ místo podmínky „hráč smí na svůj hod použít týmový přehoz“
// (bez ohledu na zásobu — tu hlídá `canUseTeamReroll`): jen hráč týmu na tahu a nikdy během
// výkopu (P64; BB2016 ř. 929-933 "during their own turn", ř. 1261-1263). Dřív tři kopie (attemptRoll,
// velcí hráči, volba Diving Catch).
bool teamRerollAllowed(const GameState& state, const Player& player);

// Reroll chain: skill → Pro → team reroll (with Loner gate)
// skillReroll = SKILL_COUNT means no skill reroll available
// P130: zeptá se kouče na přehoz (nechat / tým / Pro) a vyřídí jeho cenu --
// spotřebu týmového rerollu, Loner 4+, hod na Pro i jeho případný přehoz.
// Vrací true, když se má hod PŘEHODIT (přehoz hází volající). Když není co
// nabídnout, neptá se a vrací false. `viaPro` = přehoz jde na účet Pro.
// P201 (11), 14.10.2026: týmový reroll, který bere ENGINE (AI, strana bez kouče). Jedno místo
// pro odečet i zápis: dřív se v živé partii počítadlo snížilo bez události. REROLL druh 4 se
// emituje jen v živé partii (coachModeOn), proudy událostí měření se nemění.
void spendTeamRerollByEngine(GameState& state, TeamSide side, int playerId, std::vector<GameEvent>* events);
// Leader (ř. 8264-8266): „the Leader re-roll may only be used so long as at least one player with the Leader skill is
//   on the pitch - even if they are Prone or Stunned!“ ⇒ KO, zraněný, vyloučený ani hráč v záloze nestačí.
bool leaderOnPitch(const GameState& state, TeamSide side);
// Týmové přehozy, které tým TEĎ smí použít: běžné + Leader přehoz, je-li Leader na hřišti (bez ohledu na „1 za kolo“).
int usableTeamRerolls(const GameState& state, TeamSide side);
// JEDINÉ místo dostupnosti týmového přehozu: zásoba (`usableTeamRerolls`) a nejvýš jeden za kolo (ř. 925-927; Leader
//   přehoz „exactly the same … with all the same restrictions“, ř. 8263-8264). Dřív `TeamState::canUseReroll`.
bool canUseTeamReroll(const GameState& state, TeamSide side);
// Spotřeba týmového přehozu (kouč i engine): napřed Leader přehoz, smí-li se použít (je přísnější — běžný zůstane
//   použitelný vždy), jinak běžný; značí „přehoz v tomto kole použit“.
void consumeTeamReroll(GameState& state, TeamSide side);
// Loner 4+ po spotřebovaném týmovém přehozu; neúspěch v živé partii = REROLL druh 3 (P244).
bool lonerAllowsTeamReroll(const Player& player, DiceRollerBase& dice, std::vector<GameEvent>* events);

// P256 (review dávky 7.11.2026): součet modifikátorů K HODU na přihrávku (kladný = pomáhá) na JEDNOM místě — pro
// přihrávku, bombu (ř. 7952-7958: „rules for throwing the ball“), hod spoluhráčem (ř. 8605-8607 „exactly the same“,
// −1 přičte volající) i bránu AI. `band` = pásmo pravítka PŘED Strong Arm (Strong Arm ho posune o jedno, ř. 8522-8524).
// Accurate +1 (ř. 7780-7781), tackle zóny −1 (ne s Nerves of Steel), Disturbing Presence −1, Very Sunny −1.
// Cíl hodu = clamp(7 − AG − mods, 2, 6); fumble = hod 1 nebo hod + mods ≤ 1 (ř. 1742-1744). PHP: getPassRollModifier.
int throwRollMods(const GameState& state, const Player& thrower, PassRange band);
inline bool isThrowFumble(int roll, int mods) { return roll == 1 || roll + mods <= 1; }

// P255 + P257 (review dávky 7.11.2026): legalita hodu míče (i bomby) na JEDNOM místě. Na pravítku = běžná
// přihrávka, pokud pásmo projde počasím; mimo pravítko jen Hail Mary (ř. 8164-8171), a ne ve vánici. Jako PHP
// PassResolver (HMP jen mimo dosah, výjimka u nelegálního cíle). `band` platí jen pro běžnou přihrávku.
struct PassLegality { bool legal; bool hailMary; PassRange band; };
PassLegality passTargetLegal(const GameState& state, const Player& thrower, Position target);

// P266 (uživatel 9.11.2026: „hail mary když je oponent daleko“): Hail Mary přihrávka se AI nabídne, jen když
// do kHailMaryClearRadius polí od cíle nestojí soupeř — míč se 3× rozptýlí (ř. 8167-8168), takže dopadne nejvýš
// 3 pole od cíle, a stojící soupeř tam by ho sebral. Ležící/omráčený míč nesebere.
constexpr int kHailMaryClearRadius = 3;
// P268: hod spoluhráčem jen rychlá/krátká (ř. 8608-8609 „Long Pass or Long Bomb … not possible“; vánice dovolí obě). Jedno místo pro nabídku
// (rules_engine, makro) i resolver (ttm_handler); `band` se vyplní, když je cíl na pravítku.
bool ttmTargetLegal(const Player& thrower, Position target, PassRange* band = nullptr);

// Stojí (standingOnly) / je na hřišti hráč strany `side` nejvýš `r` polí od `c`? Review 9.11. (L10): dřív 4 kopie.
bool sideHasPlayerWithin(const GameState& state, TeamSide side, Position c, int r, bool standingOnly);
// P264: bombu smí chytit / zachytit jako míč stojící hráč se zónou a s rukama (ř. 7959-7961).
bool canCatchBomb(const Player& p);
// P268/P264: cena výbuchu bomby na poli `c` z pohledu strany `side` — cílové pole srazí vždy, sousední na 4+
// (ř. 7968-7972): stojící soupeř +1 (ležící 0,3, jen zranění), náš −2 (turnover) × šance zásahu. `hitsUs` = v dosahu
// výbuchu stojí/leží náš. Review 9.11. (M2): soupeř v cílovém poli, který bombu chytit může, jen × šance, že
// přesnou bombu nechytí (pak ji hodí dál, P264).
double bombSquareValue(const GameState& state, Position c, TeamSide side, bool& hitsUs);
// Kam hodit bombu — jedno místo pro nabídku AI (makro BOMB) i povinný hod chycené bomby (P264, ř. 7961-7963).
//   mustThrow = false (AI): nejlepší pole na pravítku s cenou ≥ 1 bez našeho v dosahu výbuchu; když žádné, Hail Mary
//     (P263) se stejnou podmínkou a bez našeho do 4 polí od cíle (3 rozptyly + výbuch). Nic ⇒ pos {-1,-1}.
//   mustThrow = true: hodit se musí ⇒ nejvyšší cena ze všech legálních polí, při shodě nejdál od našich
//     (review L6: dřív při samých záporných cenách „vybuchne v ruce“, což pravidla nemají).
//   P418i-1 (24.12.2026): AI mezi kandidáty (cena ≥ 1, náš mimo výbuch) volí nejvyšší očekávanou hodnotu hodu `ev`
//     (estimateBombThrow: fumble po přehozu, 3× rozptyl, chycení / zachycení) a hází jen při ev > 0. `value` = cena cíle.
struct BombChoice { Position pos{-1, -1}; double value = 0.0; bool hailMary = false; double ev = 0.0; };
//   Cena zásahu = hodnota hráče / 50 tis. (P351): soupeř +, náš −2×; „≥ 1“ = aspoň lineman sražený jistě.
BombChoice chooseBombTarget(const GameState& state, const Player& thrower, bool mustThrow);
// P418i-1: odhad hodu bombou na `target` (jednotky bombSquareValue). Složky ev* se sčítají do `ev`; pTurnover = šance,
// že padne hráč týmu házeče (fumble vždy). Nelegální cíl ⇒ samé nuly. PHP BombTarget::odhad.
struct BombThrowEstimate {
    double ev = 0.0, pTurnover = 0.0;
    double pAccurate = 0.0, pInaccurate = 0.0, pFumble = 0.0, pIntercept = 0.0;
    double evAccurate = 0.0, evScatter = 0.0, evFumble = 0.0, evIntercept = 0.0;
};
BombThrowEstimate estimateBombThrow(const GameState& state, const Player& thrower, Position target);
// P418i-1 čítač volání AI větve chooseBombTarget: [volání, dřívější pravidlo by hodilo, nové hodí, zamítnuto, z toho
// hlavně fumble, rozptyl, zachycení, hodí jinam]; čte a nuluje.
void takeBombEvCounters(long out[8]);
// P272: nabídka cílů pro kouče-člověka u povinného hodu chycené bomby — legální pole seřazená jako chooseBombTarget
// (mustThrow): cena sestupně, při shodě nejdál od našich, pak x, y vzestupně; nejvýš `maxN` (odpověď kouče ≤ 30).
// První pole = to, které by zvolil engine.
std::vector<Position> bombRethrowCandidates(const GameState& state, const Player& holder, int maxN = 29);
// P264: zachytit bombu (volba kouče, ř. 7959-7961) zkusí jen hráč, jehož týmu výbuch v cíli hrozí — jinak by jen
// přebíral riziko. Engine rozhoduje za oba kouče (P272); tady je jediné místo té volby.
bool shouldInterceptBomb(const GameState& state, TeamSide interceptorSide, Position target);
// Smí `thrower` (s Throw Team-Mate) hodit spoluhráče `mate`? Stojící spoluhráč s Right Stuff hned vedle (ř. 8599-8605).
// Jedno místo pro nabídku akce (rules_engine) i makro (offerBombAndTtmMacros).
bool canBeThrownBy(const Player& thrower, const Player& mate);
// Nabídka HMP přihrávky pro AI (rules_engine i makro): spoluhráč vpřed (HOME útočí na x = 25) a cíl volný.
bool hailMaryPassWorthOffering(const GameState& state, const Player& thrower, const Player& target);

// P253 (uživatel 6.11.2026: „při klasické přihrávce ano — ať se zvýší pravděpodobnost úspěchu — ale preferovat
// má skill Pass a Catch, co mají reroll bez týmového“). Šance, že přihrávka dojde (přesný hod × chycení), když engine
// přehazuje jako pass_handler (P247): Pass přehodí hod zdarma, jinak týmový přehoz (jeden za tah, Loner 4+);
// Catch přehodí chycení zdarma, jinak týmový přehoz, pokud nepadl na hod. `pThrow < 0` = předání (jen chycení).
// `withTeam` = se všemi přehozy, `skillOnly` = jen se skilly (Pass, Catch) — podle něj se dává přednost hráčům,
// kteří týmový přehoz nespotřebují. Pro se nepočítá (KISS) — ZNÁMÉ NADHODNOCENÍ u hráče s nepoužitým Pro: engine
// místo týmového přehozu hodí Pro (4+, po neúspěchu týmový přehoz jen na hod Pro), takže skutečná šance je nižší,
// ale týmový přehoz častěji zbude na chycení. Pro je v soupiskách vzácné.
struct PassChance { double withTeam; double skillOnly; };
PassChance passCompletionChance(double pThrow, double qCatch, bool passSkill, bool catchSkill,
                                bool teamReroll, bool throwerLoner, bool catcherLoner);

// Animosity (ř. 7796-7811, uživatel 25.12.2026 „přidej animosity všude“): hází `giver` D6, když na konci Pass / Hand-off
// Action dává míč spoluhráči `receiver`? Ano, když má Animosity a příjemce je jiné rasy — ne hvězda (FAQ ř. 9285-9290
// „never hate Star Players“). Dump-Off (Quick Pass mimo Pass Action), bomba a hod spoluhráčem se neptají. PHP
// `Animosity::hazi`.
bool animosityRollNeeded(const Player& giver, const Player& receiver);
// Odhad AI: šance, že Animosity míč pustí (5/6 s hodem, jinak přesně 1.0 — soupisky bez Animosity beze změny). Na 1 míč
// zůstane házeči bez turnoveru (přesměrování AI nevolí), takže je to šance na předání, ne riziko ztráty.
double animosityGiveChance(const Player& giver, const Player& receiver);

// Přehoz neúspěšného hodu míče/bomby: Pass -> kouč (živá partie, `coachQuestion`) | Pro -> týmový přehoz (viz
// helpers.cpp). `roll` se přepíše novým hodem; `teamAllowedForEngine=false` zakáže týmový přehoz enginu (i po
// neúspěšném Pro), kouč smí vždy.
void rerollThrow(GameState& state, Player& thrower, DiceRollerBase& dice, CoachQuestion coachQuestion,
                 std::vector<GameEvent>* events, int& roll, int target, int fumbleMods,
                 bool teamAllowedForEngine);

// P287 (10.11.2026): rozhodčí vylučuje hráče — za faul (ř. 1878-1884) nebo tajnou zbraň na konci drive.
// Úplatek (ř. 2871-2879): D6 2-6 = výrok neplatí (u faulu i bez turnoveru), 1 = úplatek propadl.
// Argue the call (ř. 1091-1102): D6 6 = hráč jen do rezerv (u faulu turnover zůstává), 1 = trenér vyhozen.
// Pořadí (pravidla dovolují obojí): faul napřed úplatek (ruší i turnover), tajná zbraň napřed protest
// (úspěch = do rezerv a úplatek zůstane). Engine volí sám za oba týmy; dialog pro kouče je P289.
enum class RefCall : uint8_t { FOUL, SECRET_WEAPON };
enum class RefOutcome : uint8_t { CANCELLED, RESERVES, SENT_OFF };
RefOutcome refereeSendOff(GameState& state, int playerId, RefCall call, DiceRollerBase& dice,
                          std::vector<GameEvent>* events);

bool coachAskReroll(GameState& state, Player& player, DiceRollerBase& dice,
                    CoachQuestion question, int otherId, int shown, int target,
                    bool teamAllowed, std::vector<GameEvent>* events, bool& viaPro);

// `rolled` (P145, 13.10.2026): kostka, která nakonec PLATÍ (po případném přehozu;
// když Pro nebo Loner neprojde, platí původní hod). Volající ji dává do `die1`
// události hodu -- do té doby nesla událost jen cílové číslo a výpis partie psal
// „potřeba 3+“ bez toho, co padlo.
bool attemptRoll(GameState& state, int playerId, DiceRollerBase& dice,
                 int target, SkillName skillReroll,
                 bool skillNegatedByOpponent, bool canUseTeamReroll,
                 std::vector<GameEvent>* events, int* rolled = nullptr, DodgeChoices* dt = nullptr);

// P208 (10), 14.10.2026: attemptRoll + událost hodu na jednom místě (`roll` = cíl, `success`,
// `die1` = kostka, která platí -- P145). Dřív stejné tři řádky na sedmi místech a každé si
// muselo pamatovat předat `rolled`, jinak výpis tiskl hod bez kostky.
bool attemptRollLogged(GameState& state, int playerId, DiceRollerBase& dice, int target,
                       SkillName skillReroll, bool skillNegatedByOpponent, bool canUseTeamReroll,
                       std::vector<GameEvent>* events, GameEvent::Type type, Position from, Position to,
                       DodgeChoices* dt = nullptr);

} // namespace bb
