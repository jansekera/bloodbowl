<?php

declare(strict_types=1);

/**
 * DIAG P81 / P444 (31.12.2026): kolikrát se po ráně v blitzu nabídlo dojít zbytkem pohybu a kolikrát to AI vzala.
 *   `rules_bb2016.txt` r. 551-552: „The player may carry on moving after the effects of the block have been worked
 *   out if he has any squares of movement left.“ Zápas běží jako `cli/simulate.php` (táž smyčka, `bbDice`,
 *   `pocatecniStavSimulace`, `dohratAkciSimulace`) a se stejným BB_DICE_SEED a `mt_srand` dává stejné zápasy, stejný
 *   JSON a navíc jen řádek DIAG na stderr. `mt_srand` je potřeba, protože kouč random bere `shuffle` / `array_rand`,
 *   learning při ε > 0 `mt_rand` / `array_rand` a náhodné rasy `array_rand` — to BB_DICE_SEED neřídí; skript
 *   `mt_srand` sám nevolá; zvenku např. `-d auto_prepend_file=` se `mt_srand((int) getenv('BB_DICE_SEED'))`.
 *   P444: dřív vlastní stará kopie simulace s `getBlitzContinuationPlayerId()`, které od P296 (krokový pohyb)
 *   neexistuje ⇒ pád v 1. hře. Dnešní obdoba: `GameState::openMovePlayerId()` — otevřený pohyb aktivního hráče;
 *   po ráně v blitzu je to útočník (stojí, jednal, pohyb neukončil).
 *   Řádek DIAG: `blitz s cilem` = rozhodnutí BLITZ s cílem (rána nemusí padnout — pád na úhybu / GFI cestou, cíl
 *   z dosahu); `ran v blitzu` = blitzy, v nichž útočník opravdu dal ránu (událost `block` s jeho `attackerId`, i
 *   když padne až v pozdějším rozhodnutí, např. po volbě kostky — v zápasech AI×AI neověřeno, AI pending volby
 *   nevyvolává); nabídka a vzato jen po skutečné ráně; `vyjimek` = výjimky (`\Exception`, ne `\Error`) z `resolve`,
 *   které simulace (jako `simulate.php`) změnila v END_TURN.
 *   Řádky navíc proti `cli/simulate.php` jsou označené `DIAG P444` — `DiagBlitzContinuationSouladTest` je odfiltruje
 *   a zbytek (od `require_once` dál) musí být shodný se `simulate.php` (P444: ruční kopie simulace zastarala);
 *   týž test staticky (tokeny PHP) odmítá vyjmenované formy zásahu označeného kódu do simulace: neúplný příkaz,
 *   zápis mimo čítač, volání mimo čtecí seznam, `if` / `foreach` bez `{`, neuzavřený komentář, `echo` / `print` /
 *   `fwrite` mimo STDERR aj. (seznam v testu). Označený kód nedávat do `try` simulace: výjimka by se tam tiše změnila
 *   v END_TURN. Chyby za běhu ani jiné formy nepozná — úplnou jistotu dává jen párový běh se `simulate.php`
 *   (stejný BB_DICE_SEED + `mt_srand` ⇒ shodný JSON i stderr bez řádku DIAG a času v GAME_DONE), ruční při změně
 *   skriptu.
 *
 * Usage: php cli/diag_blitz_continuation_20260930.php [--home-ai=greedy] [--away-ai=random] [--matches=1] [--verbose]
 *        [--weights=<soubor.json>] [--epsilon=0.0] [--log=<dir>]
 *        [--home-race=Human] [--away-race=Human] [--away-weights=<--weights>] [--away-epsilon=<--epsilon>]
 *        [--tv=1000]
 *   Kouč: greedy | random | learning. --weights / --epsilon (a away-) používá jen learning (zápis voleb se
 *   kontroluje u každého kouče); bez --weights má nulové váhy. Rasa `random` = v každé hře náhodná
 *   z `RACE_ROSTERS` (bez béček z `TV1500_ROSTERS`).
 */

require_once __DIR__ . '/../vendor/autoload.php';

use App\AI\AICoachInterface;
use App\AI\GameLogger;
use App\AI\GreedyAICoach;
use App\AI\LearningAICoach;
use App\AI\RandomAICoach;
use App\DTO\MatchPlayerDTO;
use App\Engine\ActionResolver;
use App\Engine\RulesEngine;
use App\Enum\ActionType;
use App\Enum\GamePhase;
use App\Enum\PlayerState;
use App\Enum\SkillName;
use App\Enum\TeamSide;
use App\ValueObject\PlayerStats;
use App\ValueObject\Position;
use App\ValueObject\Raw;   // DIAG P444

// Parse arguments
// P441 (29.12.2026): textové volby přes `volbaSimulace` (simulate_start.php) — zopakovaná volba (getopt ⇒ pole) skončí
//   hned se jménem volby, ne TypeErrorem hluboko v simulaci. Chybějící hodnotu (`--log --verbose`) getopt vezme z dalšího
//   argumentu nebo volbu vynechá — to se tu nepozná. P443 (30.12.2026): všechny volby čte `volbySimulace`
//   (číselné přes `celeCisloSimulace` / `desetinneCisloSimulace` — zopakování i nečíselný text skončí chybou, dřív tiše
//   1 / 1.0 / 0). Rozbalení níž (který klíč do které proměnné) testy nekryjí — jen párový běh.
require_once __DIR__ . '/simulate_start.php';
$options = getopt('', ['home-ai:', 'away-ai:', 'matches:', 'verbose', 'weights:', 'epsilon:', 'log:', 'home-race:', 'away-race:', 'away-weights:', 'away-epsilon:', 'tv:']);
if ($options === false) {
    $options = [];
}
[
    'homeAi' => $homeAiType, 'awayAi' => $awayAiType, 'matches' => $numMatches, 'verbose' => $verbose,
    'weights' => $weightsFile, 'epsilon' => $epsilon, 'log' => $logDir, 'homeRace' => $homeRace, 'awayRace' => $awayRace,
    'awayWeights' => $awayWeightsFile, 'awayEpsilon' => $awayEpsilon, 'tv' => $tv,
] = volbySimulace($options);

function createAI(string $type, ?string $weightsFile, float $epsilon): AICoachInterface
{
    return match ($type) {
        'greedy' => new GreedyAICoach(),
        'random' => new RandomAICoach(),
        'learning' => new LearningAICoach($weightsFile, $epsilon),
        default => throw new \InvalidArgumentException("Unknown AI type: {$type}"),
    };
}

require_once __DIR__ . '/race_rosters.php';
require_once __DIR__ . '/developed_rosters.php';
require_once __DIR__ . '/dice_factory.php';   // P294 krok 0: BB_DICE_SEED ⇒ opakovatelné zápasy (refaktor = stejné zápasy)

// DIAG P444 začátek
/** Čítače za všechny zápasy běhu (blitzy s cílem, rány v blitzu, nabídnuté / vzaté dojití, výjimky z `resolve`). */
final class DiagP444
{
    public static int $blitzySCilem = 0;
    public static int $rany = 0;
    public static int $nabidnuto = 0;
    public static int $vzato = 0;
    public static int $vyjimky = 0;
}
// DIAG P444 konec

// Available race names for random selection
$availableRaces = array_keys(RACE_ROSTERS);

/**
 * @return array{homeScore: int, awayScore: int, totalActions: int, phase: string, half: int}
 */
function simulateMatch(AICoachInterface $homeAi, AICoachInterface $awayAi, bool $verbose, ?GameLogger $logger, string $homeRace = 'Human', string $awayRace = 'Human', int $tv = 1000, int $gameIndex = 0): array
{
    $dice = bbDice($gameIndex);
    $rules = new RulesEngine(new \App\Engine\Pathfinder(new \App\Engine\TacklezoneCalculator()));

    // Build initial state
    if ($tv >= 1500) {
        $homePlayers = getDevelopedRaceRoster(TeamSide::HOME, $homeRace);
        $awayPlayers = getDevelopedRaceRoster(TeamSide::AWAY, $awayRace);
    } else {
        $homePlayers = getRaceRoster(TeamSide::HOME, $homeRace);
        $awayPlayers = getRaceRoster(TeamSide::AWAY, $awayRace);
    }
    $players = $homePlayers + $awayPlayers;

    // Začátek 1. poločasu (`pocatecniStavSimulace` ⇒ `zacatekPolocasu`): Halfling Master Chef (ř. 2883-2891) a po něm
    //   Leader (ř. 8259-8262). Kuchaře mají jen Human B a Halfling B (P423, --tv 1500); bez kuchaře se nehází nic.
    //   Události kuchaře a Leadera jdou do logu (--log) a výpisu (--verbose) přes `vypisUdalostiPolocasu`; bez kuchaře a
    //   Leadera žádné nejsou.
    $udalostiZacatku = [];
    $state = pocatecniStavSimulace($players, $homeRace, $awayRace, $dice, $udalostiZacatku);
    vypisUdalostiPolocasu($udalostiZacatku, $logger, $verbose);

    // Setup phase: auto-setup both teams
    $state = $homeAi->setupFormation($state, TeamSide::HOME);
    $state = $awayAi->setupFormation($state, TeamSide::AWAY);

    // Kickoff — i výkop dohrát (touchdown kopajících po Blitz!, P355) jako webová hra (`GameOrchestrator`)
    $resolver = new ActionResolver($dice);
    $state = dohratAkciSimulace($resolver, $state, ActionType::END_SETUP, $resolver->resolve($state, ActionType::END_SETUP, []), $logger, $verbose)['state'];

    $totalActions = 0;
    $maxTotalActions = 2000;
    $turnActions = 0;
    $maxTurnActions = 50;

    $blitzer = null;   // DIAG P444
    $poRaneBlitzu = null;   // DIAG P444
    while ($state->getPhase() !== GamePhase::GAME_OVER && $totalActions < $maxTotalActions) {
        if ($state->getPhase()->isPlayable() === false) {
            if ($state->getPhase()->isSetup() === true) {
                $side = $state->getActiveTeam();
                $ai = $side === TeamSide::HOME ? $homeAi : $awayAi;
                $onPitch = $state->getPlayersOnPitch($side);
                if (count($onPitch) < 11) {
                    $state = $ai->setupFormation($state, $side);
                }
                $state = dohratAkciSimulace($resolver, $state, ActionType::END_SETUP, $resolver->resolve($state, ActionType::END_SETUP, []), $logger, $verbose)['state'];
                $totalActions++;
            } elseif ($state->getPhase() === GamePhase::HALF_TIME) {
                // Resolve half-time (KO recovery, reset for 2nd half)
                $htResult = $resolver->getGameFlowResolver()->resolveHalfTime($state);
                $state = $htResult['state'];
                vypisUdalostiPolocasu($htResult['events'], $logger, $verbose);
                $totalActions++;
                if ($verbose === true) {
                    fwrite(STDERR, "Half-time resolved, entering 2nd half setup.\n");
                }
            } else {
                if ($verbose === true) {
                    fwrite(STDERR, "Stuck in phase: {$state->getPhase()->value}\n");
                }
                break;
            }
            continue;
        }

        $activeTeam = $state->getActiveTeam();
        $ai = $activeTeam === TeamSide::HOME ? $homeAi : $awayAi;

        // Log state before AI decision
        if ($logger !== null) {
            $logger->logState($state, $activeTeam);
        }

        $decision = $ai->decideAction($state, $rules);
        $totalActions++;
        $turnActions++;

        if ($verbose && $totalActions % 50 === 0) {
            fwrite(STDERR, "  Actions: {$totalActions}, Half: {$state->getHalf()}, Turn H:{$state->getHomeTeam()->getTurnNumber()} A:{$state->getAwayTeam()->getTurnNumber()}, Active: {$activeTeam->value}, Action: {$decision['action']->value}\n");
        }

        // Force END_TURN if too many actions in one turn (safety valve)
        if ($turnActions > $maxTurnActions) {
            $decision = ['action' => ActionType::END_TURN, 'params' => []];
            $turnActions = 0;
        }

        // DIAG P444 začátek
        // P81: nabízí se útočníkovi po ráně v blitzu dojít (otevřený pohyb téhož hráče) a vzala to AI? `$blitzer` =
        //   hráč s blitzem s cílem v tomto kole, `$poRaneBlitzu` = týž hráč, jakmile padla jeho rána (událost `block`);
        //   oba se smažou s koncem kola (níž po `dohratAkciSimulace`). Počítá se každé rozhodnutí, dokud je pohyb
        //   otevřený (dílčí krok kouče = další nabídka).
        $otevreny = $state->openMovePlayerId();
        if ($otevreny !== null && $otevreny === $poRaneBlitzu) {
            DiagP444::$nabidnuto++;
            if ($decision['action'] === ActionType::MOVE && Raw::nullableInt($decision['params'], 'playerId') === $otevreny) {
                DiagP444::$vzato++;
            }
        }
        if ($decision['action'] === ActionType::BLITZ && isset($decision['params']['targetId'])) {
            DiagP444::$blitzySCilem++;
            $blitzer = Raw::nullableInt($decision['params'], 'playerId');
        }
        // DIAG P444 konec

        $akce = $decision['action'];
        try {
            $result = $resolver->resolve($state, $akce, $decision['params']);
        } catch (\Exception $e) {
            DiagP444::$vyjimky++;   // DIAG P444
            if ($verbose === true) {
                fwrite(STDERR, "Error: {$e->getMessage()} - forcing END_TURN\n");
            }
            $akce = ActionType::END_TURN;
            $result = $resolver->resolve($state, $akce, []);
        }

        $prevActiveTeam = $activeTeam;
        // P440 (29.12.2026): turnover, touchdown, ukazatele kol a další drive přes `ActionResolver::dohratAkci` — jedno
        //   místo s webovou hrou (`AITurnService`, `GameOrchestrator`). Dřív vlastní kopie bez `ukazatelPriTouchdownu`
        //   (TD v kole soupeře, po turnoveru i po dopadu výkopu po Blitz!, ř. 997-1004) a bez turnoveru po Pass Block
        //   (ř. 8357-8360).
        $po = dohratAkciSimulace($resolver, $state, $akce, $result, $logger, $verbose);
        $state = $po['state'];
        // DIAG P444 začátek
        // Konec kola = turnover, touchdown, END_TURN nebo změna týmu na tahu. Změna týmu ani číslo kola samy nestačí
        //   (kontrola P444): tým, který končí 1. poločas, může začínat i 2., a bonusové kolo Blitz! po TD má totéž číslo
        //   kola (`resetForBonusTurn` ukazatel neposune) — stav z minulého kola by pak ránu téhož hráče nezapočetl.
        foreach ($result->getEvents() as $udalost) {
            if ($blitzer !== null && $udalost->getType() === 'block' && Raw::nullableInt($udalost->getData(), 'attackerId') === $blitzer) {
                if ($poRaneBlitzu !== $blitzer) {
                    DiagP444::$rany++;   // jednou za blitz (Frenzy = druhá rána téhož blitzu)
                }
                $poRaneBlitzu = $blitzer;
            }
        }
        if ($po['turnover'] === true || $po['touchdown'] === true || $akce === ActionType::END_TURN || $state->getActiveTeam() !== $prevActiveTeam) {
            $blitzer = null;
            $poRaneBlitzu = null;
        }
        // DIAG P444 konec

        if ($po['turnover'] === true || $po['touchdown'] === true || $decision['action'] === ActionType::END_TURN) {
            $turnActions = 0;
        }

        // Reset turn actions when active team changes
        if ($state->getActiveTeam() !== $prevActiveTeam) {
            $turnActions = 0;
        }
    }

    // Log final result
    if ($logger !== null) {
        $logger->logResult($state);
        $logger->close();
    }

    return [
        'homeScore' => $state->getHomeTeam()->getScore(),
        'awayScore' => $state->getAwayTeam()->getScore(),
        'totalActions' => $totalActions,
        'phase' => $state->getPhase()->value,
        'half' => $state->getHalf(),
    ];
}

// --- Main ---

$homeAi = createAI($homeAiType, $weightsFile, $epsilon);
$awayAi = createAI($awayAiType, $awayWeightsFile, $awayEpsilon);

$results = [];
$homeWins = 0;
$awayWins = 0;
$draws = 0;

// Prepare log directory
if ($logDir !== null && is_dir($logDir) === false) {
    mkdir($logDir, 0777, true);
}

for ($i = 0; $i < $numMatches; $i++) {
    // Resolve "random" race per game
    $matchHomeRace = $homeRace === 'random' ? $availableRaces[array_rand($availableRaces)] : $homeRace;
    $matchAwayRace = $awayRace === 'random' ? $availableRaces[array_rand($availableRaces)] : $awayRace;

    if ($verbose === true) {
        fwrite(STDERR, "Match " . ($i + 1) . "/{$numMatches} ({$matchHomeRace} vs {$matchAwayRace})...\n");
    }

    $logger = null;
    if ($logDir !== null) {
        $gameNum = str_pad((string) ($i + 1), 3, '0', STR_PAD_LEFT);
        $logger = new GameLogger("{$logDir}/game_{$gameNum}.jsonl");
    }

    $gameStart = microtime(true);
    $result = simulateMatch($homeAi, $awayAi, $verbose, $logger, $matchHomeRace, $matchAwayRace, $tv, $i);
    $results[] = $result;

    if ($result['homeScore'] > $result['awayScore']) {
        $homeWins++;
    } elseif ($result['awayScore'] > $result['homeScore']) {
        $awayWins++;
    } else {
        $draws++;
    }

    // Progress to stderr
    $elapsed = round(microtime(true) - $gameStart, 1);
    $score = "{$result['homeScore']}-{$result['awayScore']}";
    fwrite(STDERR, "GAME_DONE|" . ($i + 1) . "|{$numMatches}|{$elapsed}|{$score}\n");
}

$output = [
    'homeAi' => $homeAiType,
    'awayAi' => $awayAiType,
    'homeRace' => $homeRace,
    'awayRace' => $awayRace,
    'matches' => $numMatches,
    'homeWins' => $homeWins,
    'awayWins' => $awayWins,
    'draws' => $draws,
    'results' => $results,
];

echo json_encode($output, JSON_PRETTY_PRINT) . "\n";
// DIAG P444 začátek
fwrite(STDERR, sprintf(
    "DIAG blitz s cilem %d | ran v blitzu %d | pokracovani nabidnuto %d | vzato %d | vyjimek %d\n",
    DiagP444::$blitzySCilem,
    DiagP444::$rany,
    DiagP444::$nabidnuto,
    DiagP444::$vzato,
    DiagP444::$vyjimky,
));
// DIAG P444 konec
