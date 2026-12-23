#pragma once

#include "bb/game_state.h"
#include "bb/dice.h"
#include "bb/game_event.h"
#include "bb/action_result.h"
#include <optional>
#include <vector>

namespace bb {

struct BlockParams {
    int attackerId = -1;
    int targetId = -1;
    bool isBlitz = false;
    bool hornsBonus = false;  // +1 ST on blitz with Horns
    // P366b (14.12.2026, uživatel „b ano“): blok Ball & Chain „following normal blocking rules … friend or foe (and it
    // even ignores Foul Appearance!)“ (ř. 7819-7822) — týmž vyhodnocením jako každý blok. Liší se: Foul Appearance
    // neplatí; povinný follow-up (`wantsFollowUp`); cíl smí být spoluhráč (dovednosti „proti soupeři“ pak neplatí,
    // AI bere nejmírnější kostku bez přehozu, sražený spoluhráč = turnover ř. 366-367). Frenzy B&C nesmí (volající).
    bool ballAndChain = false;
};

ActionResult resolveBlock(GameState& state, const BlockParams& params,
                          DiceRollerBase& dice, std::vector<GameEvent>* events,
                          bool frenzySecondBlock = false,
                          bool noFollowUp = false,
                          // L6 (29.08.2026): "both skills cannot be used
                          // together" (r. 8304-8305). Multiple Block vypina
                          // Frenzy na CELOU svou akci -- nestaci spolehnout se
                          // na to, ze po odsunu nebudou sousedit: se Stand Firm
                          // nebo Fend obranci zustanou stat vedle sebe a povinny
                          // druhy blok by se hodil. Vlastni parametr, ne
                          // preteceni pres `noFollowUp` -- ten se nastavuje i
                          // pri zakoreneni (r. 469) a tam Frenzy vypinat nemame
                          // duvod.
                          bool frenzyDisabled = false);

// P303 (14.11.2026): Block Action z lehu jen s Jump Up a po hodu AG +2 (ř. 8199-8203; přehoz Pro / týmový přes
// attemptRoll); jinak blok z lehu nikdy (ř. 674-676), v blitzu taky ne. P304 (16.11.): jediné místo pro BLOCK
// i Multiple Block — dřív dvě kopie a Multiple Block nehlídal blitz. Volat až po všech ostatních kontrolách
// legálnosti: nelegální blok se odmítne dřív, než padne kostka.
// nullopt = stojí, nebo vstal zdarma a blokuje; jinak výsledek akce: fail = blok nejde (bez kostek), ok = hod
// nevyšel, akce propadla (hasActed), leží, není turnover.
std::optional<ActionResult> proneBlockGate(GameState& state, int playerId, DiceRollerBase& dice, std::vector<GameEvent>* events);

ActionResult resolveMultipleBlock(GameState& state, int attackerId,
                                  int target1Id, int target2Id,
                                  DiceRollerBase& dice, std::vector<GameEvent>* events);

// P72 (30.09.2026): odtlaceni mimo bezny blok (Ball & Chain). Stejne jako
// odsun v bloku: retez, Side Step, kdo drzi pole se nehne; kdo vyleti do davu,
// dostane crowd surf (nosic -> vhazovani). Vraci true = skoncil v davu.
// P222: `isBlock` = odtlaceni po bloku B&C -- pak plati jeho Grab jako v Block Action
// (r. 7829-7831); odtlaceni leziciho blok neni.
bool pushAwayFrom(GameState& state, Player& pusher, Player& pushed, bool isBlock,
                  DiceRollerBase& dice, std::vector<GameEvent>* events);

// P233: odtlačení rány nanečisto (stejný výběr pole, Side Step podle AI, řetěz včetně Stand Firm v řetězu, dav jako
// skutečná rána; neutrální kostky, bez follow-upu). Stand Firm / Take Root PŘÍMÉHO obránce se nemodeluje — přehrání
// odtlačí vždy (opatrné: může odmítnout neškodnou ránu, nikdy nepustí škodlivou). Útočník stojí na `attackerPos`.
// `surf` = obránce šel do davu. Volat mimo CoachChoiceScope (jinak by se ptalo kouče).
GameState previewPushBack(const GameState& state, int attackerId, int defenderId, Position attackerPos,
                          bool isBlitz, bool& surf);

// SSOT (5.11.2026): rozhodnutí AI o Wrestle při Both Down (ř. 8670-8678 „MAY USE“) a co stěna kostky udělá s obráncem
//   — jedno místo pro resolver, odhad šance blitzu (macro_actions) i přehoz na nosiče (P249c).
bool attackerWouldWrestle(const GameState& state, const Player& att, const Player& def);
bool defenderWouldWrestle(const Player& att, const Player& def, bool isBlitz);
// Skončí obránce po téhle stěně na zemi, nebo (je-li nosič) přijde o míč? Strip Ball jen na nosiče bez Sure Hands.
bool blockFaceDownsOrStrips(const GameState& state, BlockDiceFace face, const Player& att, const Player& def,
                            bool isBlitz);

// P309 (uživatel 20.11.2026): Juggernaut v blitzu „may choose to treat a 'Both Down' result as if a 'Pushed' result
//   has been rolled instead" (ř. 8191-8195). Volba AI na jednom místě: Both Down nechá, má-li útočník Block a obránce
//   ne (srazí jen obránce; Wrestle obránce Juggernaut ruší), jinak převede. Vrací stěnu, jak ji AI vyhodnotí.
// P323: `st` (volitelný) = stav hry pro surf a míč v rozhodnutí Juggernaut × Wrestle; bez něj jen srovnání MA.
BlockDiceFace aiJuggernautFace(BlockDiceFace face, const Player& att, const Player& def, bool isBlitz,
                               const GameState* st = nullptr);
// Čítač (mcts_cli, sonda četnosti): Both Down útočníka s Juggernautem v blitzu a z nich ponechané (nepřevedené).
struct JuggernautBothDowns { long total = 0; long kept = 0; };
JuggernautBothDowns takeJuggernautBothDowns();
// P310: čítač Piling On (mcts_cli, pozitivní kontrola): nabídnuto (smělo se) a použito na brnění / na zranění.
struct PilingOnCounts { long offered = 0; long armour = 0; long injury = 0; };
PilingOnCounts takePilingOnCounts();

// `isBlitz`: stěna se oceňuje tak, jak ji resolver vyhodnotí (P309: Both Down s Juggernautem podle aiJuggernautFace).
BlockDiceFace autoChooseBlockDie(const BlockDiceFace* faces, int count,
                                 bool attackerChooses,
                                 const Player& att, const Player& def, bool isBlitz,
                                 const GameState* st = nullptr);


// ⛔ TENHLE KOMENTÁŘ TVRDIL „kolikrát se OPRAVDU hodil Dauntless" A BYLA TO
//    NEPRAVDA (P25, 17.08.2026). Blok se resolvuje i uvnitř každé simulace
//    MCTS, takže se to zvyšuje i tam. Naměřeno: **349 na zápas** proti
//    **1,88 skutečně odehraným** hodům v korpusu — přeceněno **186×**.
//
// ⛔ A padá s tím i druhá věta: „rozdíl mezi nabídkou a odebráním říká, jestli
//    si search nabídnutý blok vzal." NEŘÍKÁ. Obě čísla jsou z vnitřku
//    prohledávání, takže se poměřují dvě veličiny téhož druhu; otázku
//    „nabídli jsme a vzal si to?" ani jedna nezodpoví.
//
// ⇒ Skutečně odehrané hody se čtou z logu událostí:
//    SKILL_USED s roll == SkillName::Dauntless, `success` = srovnal.
//    Na korpusu 14.08.: 1,88/hru, srovnáno v 73,8 %, aspoň jeden v 60,3 % her.
//
// K čemu tohle číslo JE: „spustilo se to rameno vůbec?" Nula = obě ramena
// běžela na stejném kódu ⇒ pravý null.
long takeDauntlessRollEvalsInSearch();

// ---------------------------------------------------------------------------
// P9 / P9c (2026-08-18, NASAZENO 08.09.2026): choose the push DESTINATION,
// do not just take the first one geometry offers.
//
// `choosePushSquare` used to score candidates as `count - i` -- "straight
// back first" -- so the destination square was never evaluated for anything
// except (a) empty vs occupied, (b) refusing to walk a carrier into his own
// end zone, and (c) the Side Step / Grab special cases. Measured on the
// 3000-game corpus (evidence/push_choice_ceiling_20260818.md): 21.9 pushes a
// game, 17.3 of them with a REAL choice (>=2 empty candidates), and in 1.04 a
// game we pushed the opponent CLOSER to our own ball carrier when a farther
// empty square existed -- 0.27 a game glued him directly adjacent. Another
// 0.24 a game left him adjacent to a corner of our own cage when another
// square would have cleared him. Pushing a man next to our carrier raises
// REACH0, which is the SECOND strongest predictor of a scoring drive in the
// 08-18 sigma table (-16.7 sigma, and it replicates on both corpus halves).
//
// Deployed unconditional 08.09.2026 as a documented bad-choice fix (dw-we
// chess delta measured as equivalence, +0.0017 +- 0.0060 -- deployed on the
// fix's own merits, not on a proven chess gain, same reasoning as the B2
// Wrestle-pricing fix). A hand-walked example with a real cage corner
// confirmed the rule matches what a human coach would actually pick.
// The per-side toggle is gone; the picks counters stay as production
// diagnostics (how often the rule changes the pick from straight-back).
//
// ⭐ Priorita otočena 08.09.2026 (uživatel, tentýž den jako nasazení): "pro
// nás je horší, když soupeř sousedí s nosičem -- proto nejdřív odsunout od
// nosiče, pak až je problém, že sousedí s rohem klece." `pushDestScore` teď
// dává vzdálenosti od nosiče váhu 10000/pole (kryje celý strop 0-4), rohu
// jen 100 jako tiebreak -- obráceně, než jak to bylo od 18.08.

// Times the rule actually picked a DIFFERENT square than "straight back
// first" would have, since the last call -- and resets. Diagnostic only now
// that the rule is unconditional (no longer an A/B signal).
long takePushGeometryEvalsInSearch();
long takePushGeometryDodgePicksInSearch();
long takePushGeometryFastMAPicksInSearch();


// Q3 krok B (31.08.2026): souperova odpoved na vstani vedle nej.
// hit  = na hrace, ktery v predchozim kole vstal vedle soupere, dopadl blok
// blitz= z toho placeno VZACNYM zdrojem (blitz 1/kolo), zbytek je blok ZDARMA
// kd   = z toho skoncilo srazenim
long takeHitOnStoodUpInSearch();
long takeHitOnStoodUpByBlitzInSearch();
long takeKnockedOnStoodUpInSearch();


// Bezici pocet hozenych ran. NEZAVISLY na `events` (ta jsou behem hledani
// vypnuta) -- rozdil dvou odectu rekne, jestli akce ranu hodila.
long blockThrowSeq();
// P37b: blitz deklarovan, ale na ranu uz nezbylo pole pohybu (r. 549-550).
// Tym prisel o svuj jediny blitz na kolo a rana nepadla.
long takeBlitzBlockUnpayableInSearch();
// P225: kolikrát AI obránce odmítl Stand Firm kvůli pasti na Frenzy (od posledního čtení;
// čte a nuluje). Tiká i v simulacích hledání -- čte se z her bez hledání (greedy).
long takeStandFirmDeclinedForFrenzy();
// P377: kolikrát AI obránce odmítl Dodge proti Defender Stumbles kvůli hrozbě davu (čte a nuluje).
long takeDodgeDeclinedForSurf();
// P379: [follow-up vynechán kvůli ráně do davu, blitz na pole rány do davu] (čte a nuluje).
void takeSurfSetups(long out[4]);   // P379 follow-up vynechán, blitz na pole rány do davu; P379b surfy bloku / blitzu
// P381 měřidlo: přímo blokovaní obránci strany `victim` v davu, kumulativně (tiká i v hledání MCTS ⇒ simulateGame bere
// rozdíl kolem executeAction skutečné hry).
long crowdSurfsTotalOf(TeamSide victim);
void noteSurfBlitzSquare();

// Ruční volba útočícího kouče pro živou partii s člověkem (02.10.2026):
// jednorázová, platí pro nejbližší odtlačení / follow-up. Volbu, kterou
// pravidla nedovolí, engine ignoruje a rozhodne sám.
void setManualPushChoice(Position p);
void setManualFollowUp(bool follow);
// Pole, ze kterého blitzující blokuje (musí sousedit s cílem a být volné).
void setManualBlitzSquare(Position p);
void setManualBlockFace(int face);      // index do BlockDiceFace; -1 = engine
void setManualNoTackle(bool noTackle);
void setManualSideStepSquare(Position p);   // P130: pole pro Side Step (volí kouč odtlačeného)
Position takeManualBlitzSquare();   // přečte a smaže
void clearManualBlockChoices();

// P146 (05.10.2026): AI plánuje tah nanečisto, zatímco kouč může mít volbu nachystanou pro svou
// příští akci. Plán ji nesmí spotřebovat ani smazat (živá partie by se rozešla s přehráním logu).
struct ManualBlockChoices {
    Position push{-1, -1};
    int followUp = -1;
    Position blitzSquare{-1, -1};
    int face = -1;
    bool noTackle = false;
    Position sideStep{-1, -1};
    // P417 (23.12.2026): i pole výkopu zadané koučem (`setManualKickTarget`) — výkop ho spotřebuje hned, a když se pak
    //   kouče na něco zeptá (USE_KICK, lékárník…), přehrání po odpovědi ho musí mít zpátky (živá hra `vykoppole`).
    Position kickTarget{-1, -1};
};
ManualBlockChoices saveManualBlockChoices();
void restoreManualBlockChoices(const ManualBlockChoices& c);

// Po dobu života: volby kouče odložené stranou (AI je nevidí), na konci vrácené — i při výjimce.
class ManualBlockChoicesSetAside {
    ManualBlockChoices saved_;
public:
    ManualBlockChoicesSetAside() : saved_(saveManualBlockChoices()) { clearManualBlockChoices(); }
    ~ManualBlockChoicesSetAside() { restoreManualBlockChoices(saved_); }
    ManualBlockChoicesSetAside(const ManualBlockChoicesSetAside&) = delete;
    ManualBlockChoicesSetAside& operator=(const ManualBlockChoicesSetAside&) = delete;
};

} // namespace bb