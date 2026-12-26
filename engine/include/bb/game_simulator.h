#pragma once

#include "bb/game_state.h"
#include "bb/turn_plan_record.h"
#include "bb/game_event.h"
#include "bb/roster.h"
#include "bb/dice.h"
#include "bb/rules_engine.h"
#include "bb/feature_extractor.h"
#include "bb/policies.h"
#include "bb/board_snapshot.h"
#include <functional>
#include <string>

namespace bb {

struct GameResult {
    int homeScore = 0;
    int awayScore = 0;
    int totalActions = 0;
};

// Leader (25.12.2026): out4 = HOME [poločasů s Leader přehozem, z nich přehoz využit], AWAY totéž. „Využit“ čítá jen
//   simulateGame (executeMeasured: úbytek `leaderRerolls`); poločasy čítá každé setupHalf. Čte a nuluje.
void takeLeaderRerolls(long* out4);
// P404 (22.12.2026): (rozestavení stran, z toho s náhradníkem na hřišti, náhradníků celkem); čte a nuluje.
void takeP404BenchSubs(long* out3);
// Halfling Master Chef (25.12.2026): out12 = po stranách HOME [0..3], AWAY [4..7]: poločasů s kuchařem, získaných
//   přehozů (4+), soupeři skutečně odebraných, propadlých odebrání (soupeř neměl); [8..11] = poločasů s 0/1/2/3
//   úspěchy (obě strany). Čte a nuluje.
void takeMasterChef(long* out12);
// P418a (24.12.2026): (rozestavení přijímajících s 1 zbývajícím tahem, s dvojicí TTM + Right Stuff, dvojice postavená, vrhač na lajně bez sousedního soupeře); čte a nuluje.
void takeP418a(long* out4);
// P418a: přijímající s 1 zbývajícím tahem (odehráno 7) postaví vrhače s Throw Team-Mate na lajnu bez sousedního soupeře
// a hráče s Right Stuff za něj (volá setupDrive po rozestavení obou stran; veřejné kvůli testům).
void placeTtmPairForLastTurn(GameState& state, TeamSide side);

// Set up 11 players per team in formation, initialize team state
// kickingTeam selects defensive formation for kicking side (default AWAY = HOME receives)
// dice is needed for the KO recovery roll at each kick-off (package G);
// pass nullptr in tests that do not care -- KO'd players then simply stay out.
void setupHalf(GameState& state, const TeamRoster& home, const TeamRoster& away,
               TeamSide kickingTeam = TeamSide::AWAY, DiceRollerBase* dice = nullptr,
               std::vector<GameEvent>* events = nullptr);   // P201 (13): KO_RECOVERY

// Same player/ball placement as setupHalf, for restarting play after a touchdown
// mid-half -- does NOT reset each team's turn clock or reroll pool (unlike
// setupHalf, which is reserved for true half boundaries: game start, half-time).
void setupDrive(GameState& state, const TeamRoster& home, const TeamRoster& away,
                TeamSide kickingTeam = TeamSide::AWAY, DiceRollerBase* dice = nullptr,
                std::vector<GameEvent>* events = nullptr);

// Pre-match coin toss -- BB2016 l. 304-307: "Flip the Blood Bowl coin or roll
// a D6 to see which coach will choose who will set up first. The team that sets
// up first is called the kicking team." Returns the team that kicks off to open
// the FIRST half; the second half reverses it (l. 1016-1017).
//
// ⚠️ Volba vitéze losu je DOKTRINA, ne pravidlo -- pravidla jen rikaji, ze
// vitéz volí. Merenim 24.08. (18 000 her) vyslo, ze prijmout DRUHOU pulku je
// vyhoda (+4,9σ human, +4,7σ orc), takze "volim kop" je racionalni volba pro
// rychle tymy; trpaslik je k tomu lhostejny (-0,4σ). Dokud to neni rozhodnuto,
// vitéz losu PRIJIMA (naivni volba) -- symetrii to nelamé, protoze vitéz losu
// je nahodny.
// V nasi terminologii: RECEIVE = volim UTOK (mam mic), KICK = volim OBRANU.
enum class TossElection { RECEIVE, KICK };

// Co vitéz losu volí. Rozhodnuto 24.08.2026 podle bbtactics.com/kicking-receiving
// a merení na krizovem korpusu, a je to RASOVE, ne globalne:
//   * KREHKE/RYCHLE soupisky (elf, skaven, jesterky, gobliní, pulcici) volí UTOK
//     -- prvni kolo zapasu, tri "bloky zdarma" na LOS, rychly TD (2-3 kola)
//     a souperi se upre posledni kolo zapasu;
//   * VSECHNY OSTATNI, a hlavne BASHOVE a vysokoAV (trpaslik, chaos dwarf, ork)
//     volí OBRANU -- brani s kompletnim soupisem, KO nadelane souperi maji jen
//     JEDNU sanci se vratit, a utoci se ve druhe pulce proti oslabenemu tymu
//     (2-1 grind). Nase mereni 24.08. ukazalo, ze druha pulka je vyhoda.
TossElection defaultTossElection(const TeamRoster& roster);

// Pre-match coin toss -- BB2016 l. 304-307: "Flip the Blood Bowl coin or roll
// a D6 to see which coach will choose who will set up first. The team that sets
// up first is called the kicking team." Returns the team that kicks off to open
// the FIRST half; the second half reverses it (l. 1016-1017).
TeamSide rollOpeningKickingTeam(DiceRollerBase& dice,
                                const TeamRoster& home, const TeamRoster& away);
// Testovaci varianta s vynucenou volbou.
TeamSide rollOpeningKickingTeam(DiceRollerBase& dice,
                                TossElection winnerElects = TossElection::RECEIVE);

// Pre-match weather roll (BB2016 l. 2551, 2571-2573); called once per match.
void rollMatchWeather(GameState& state, DiceRollerBase& dice);

// Action selector: given a game state, return an action to execute
using ActionSelector = std::function<Action(const GameState&)>;

// Run a complete game with action selectors for each team (výkop: resolveKickoff, jediná cesta)
// P381 měřidlo: po stranách [domácí 6, hosté 6] — tahy, hráči na kraji na konci tahu, z nich v dosahu blitzu do davu,
// nosič na kraji, nosič v dosahu, surfy dostané ve hře; rozpad v dosahu (19.12.): sám došel, jednal bez pohybu,
// nejednal v zóně, nejednal volný; v dosahu po turnoveru. Čte a nuluje. Jen simulateGame.
constexpr int kP381PerSide = 11;
void takeP381(long out[2 * kP381PerSide]);
GameResult simulateGame(const TeamRoster& home, const TeamRoster& away,
                        ActionSelector homePolicy, ActionSelector awayPolicy,
                        DiceRollerBase& dice);

// Logged game result with features for training
struct StateLog {
    float features[NUM_FEATURES];
    TeamSide perspective;
};

// Turn-level replay log
struct TurnLog {
    int half = 0;
    int turnNumber = 0;
    TeamSide activeTeam = TeamSide::HOME;
    int homeScore = 0;
    int awayScore = 0;

    // Board snapshot at start of turn
    std::vector<PlayerSnapshot> homePlayers;
    std::vector<PlayerSnapshot> awayPlayers;
    int8_t ballX = -1, ballY = -1;
    bool ballHeld = false;
    int ballCarrierId = -1;

    // Weather at the start of the turn (can change mid-game via the
    // kickoff table's Changing Weather result)
    Weather weather = Weather::NICE;
    // Bonusové kolo Blitz! (výkopová tabulka 10): míč je na začátku kola ve vzduchu, ne na hřišti.
    bool kickoffBallInAir = false;

    // Events that happened during this turn
    std::vector<GameEvent> events;

    // What the turn planner decided this turn (bb/turn_plan_record.h).
    // plan.written == false means no planner ran -- the turn was pure search().
    TurnPlanRecord plan;

    // Standing opponents in the corridor ahead of OUR carrier at the start of
    // this turn -- "how hard is the path forward".
    //
    // ⛔ SEPARATE FROM plan.resistance ON PURPOSE (2026-08-18, K9b). The same
    // number lives in TurnPlanRecord, but ONLY when the cage planner ran, and
    // the gate is OFF in production (NOT_CONSULTED in 100% of turns), so that
    // copy is always 0. Worse, the simulator re-assigns curLog.plan from the
    // thread-local record on every action until `written` flips, so anything
    // stamped there at snapshot time would be overwritten by zeros. This field
    // is a property of the BOARD, not of the planner, and is filled every turn.
    // -1 = not applicable (we do not hold the ball).
    int8_t corridorResistance = -1;

    // Sesterská veličina k corridorResistance (2026-08-21): SOUČET ST týchž
    // těl. Odpor jako počet nerozlišil čtyři soupeře (1,78/1,93/1,89/1,89),
    // přestože se v nich trpaslíkovo skórování liší 4,3x. -1 = N/A.
    int16_t corridorStrength = -1;

    // Tempo jako vlastnost desky (2026-08-21). `plan.*` je v produkci celé
    // nula (NOT_CONSULTED ve 100 % kol), takže dosud NEEXISTOVALO měření
    // toho, jestli vůbec stíháme dojít. -1 = N/A (nedržíme míč v našem kole).
    float requiredPace = -1.0f;
    float achievablePace = -1.0f;
    int8_t distToEndzone = -1;

    // KVALITA KRYTÍ NOSIČE (T5.34, 27.08.). Táž lekce jako u odporu koridoru
    // a tempa: `plan.filled_corners` je v korpusu TRVALE 0, protože plánovač
    // v produkci neběží (NOT_CONSULTED ve 100 % kol) -- a nula se pak čte
    // jako „klec nemá rohy" místo „nikdo to nepočítal". Definice rohu,
    // označení a ortogonál viz cage_advance.h. -1 = N/A (nedržíme míč
    // v našem kole), ne nula.
    int8_t cageCorners = -1;
    int8_t cageCornersMarked = -1;
    int8_t cageOrthoOccupied = -1;
    int8_t cageOrthoOurs = -1;
    int8_t cageAheadOccupied = -1;
    int8_t cageAheadOurs = -1;
    int8_t carrierTz = -1;
    // Fáze klece v tomto tahu (bity TurnPlanRecord::cagePhases; 0 = žádné rozhodnutí řadiče se nezapsalo — tah hraný
    // celý z dřívějšího plánu politiky, nebo řadič neběžel; bit NONE = řadič běžel, ale nic nenavrhl) a hrozba na nosiče na ZAČÁTKU tahu
    // (blitzThreat, −1 = nedržíme míč v našem kole) — fáze 1 „spěchá kupředu, dokud není hrozba blízko“ (uživatel 30.11.).
    uint8_t cagePhases = 0;
    float carrierThreat = -1.0f;
    // Hrozba na nosiče, když je na tahu SOUPEŘ držitele (= nebezpečí klece po tahu držitele), −1 = N/A.
    float carrierThreatOpp = -1.0f;
    std::vector<TurnPlanRecord::DecisionNote> decisions;   // rozhodnutí kořene politiky v tahu (TurnPlanRecord::decisions)

    // ⭐⭐⭐ KOLIK ZE SVÉHO KOLA JSME VŮBEC VYUŽILI (uživatel 27.08.).
    //
    // ⛔ PROČ TAKHLE A NE ČÍTAČEM MECHANISMU. Nabízelo se počítat jednu
    //   konkrétní cestu -- prázdná expanze makra se v macro_mcts.cpp:1180
    //   promění v END_TURN a zahodí zbytek kola CELÉHO týmu. Jenže takový
    //   čítač vidí JEN TU JEDNU cestu: kdyby kolo utínalo i něco jiného,
    //   vyšlo by malé číslo a četlo by se jako „problém to není". To je
    //   táž past jako nula, která znamená „nikdo to nepočítá".
    // ⇒ Uživatel to obrátil správně: měřit VÝSLEDEK, ne mechanismus --
    //   „kolik hráčů se aktivovalo, než kolo skončilo, a je jedno, jestli
    //   nám došly nápady nebo přišel END_TURN".
    //
    // ⭐ Je to zároveň chybějící JMENOVATEL k půlce nálezů z 27.08.: M11
    //   (volný nosič stojí), P39 (nosič nejednal vůbec) a „drive se zavřel
    //   nečinností" jsou tatáž otázka. V kole 6 hry g0010 udělal celý tým
    //   JEDEN blok -- odsud by to bylo vidět jako 1 z 11, ne až ručním
    //   dohledáváním.
    //
    // ⚠️ ČÍST S ROZVAHOU: aktivace není užitek (krok se počítá jako blitz),
    //   proto vedle stojí `movedCount`. A nízké číslo NEMUSÍ být vada --
    //   turnover kolo legitimně utne (viz `turnover` níže) a někdy je
    //   správné nechat tělo stát (fronta, položka C1). Diagnostika, ne verdikt.
    // -1 = nevyplněno.
    int8_t activatedCount = -1;   // našich hráčů, kteří v kole jednali
    int8_t eligibleAtStart = -1;  // našich, kteří NA ZAČÁTKU kola jednat mohli
    int8_t movedCount = -1;       // z aktivovaných ti, kdo opravdu změnili pole

    // Summary flags
    bool turnover = false;
    bool touchdown = false;
};

struct LoggedGameResult {
    GameResult result;
    std::vector<StateLog> states;
    std::vector<PolicyDecision> policyDecisions;  // MCTS visit distributions for policy training
    std::vector<TurnLog> turnLogs;  // Turn-by-turn replay data
};

LoggedGameResult simulateGameLogged(const TeamRoster& home, const TeamRoster& away,
                                    ActionSelector homePolicy, ActionSelector awayPolicy,
                                    DiceRollerBase& dice);

} // namespace bb
