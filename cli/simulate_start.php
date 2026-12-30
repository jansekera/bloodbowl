<?php

declare(strict_types=1);

use App\AI\GameLogger;
use App\DTO\ActionResult;
use App\DTO\GameEvent;
use App\DTO\GameState;
use App\DTO\MatchPlayerDTO;
use App\DTO\TeamStateDTO;
use App\Engine\ActionResolver;
use App\Engine\DiceRollerInterface;
use App\Engine\GameFlowResolver;
use App\Enum\ActionType;
use App\Enum\TeamSide;

require_once __DIR__ . '/developed_rosters.php';   // P421d: getDevelopedTeamRerolls; P423: getDevelopedTeamMasterChef

/**
 * Stav simulovaného zápasu před prvním rozestavením (`cli/simulate.php`). Samostatně, aby šel otestovat
 * (`tests/CLI/PocatecniStavSimulaceTest.php`) — simulate.php se při načtení rovnou spouští.
 * Začátek 1. poločasu přes `GameFlowResolver::zacatekPolocasu`: Halfling Master Chef (ř. 2883-2891) a po něm Leader
 * (`rules_bb2016.txt` ř. 8259-8262 „at the start of the game“ — OPRAVENO 25. 12. 2026, dřív jen o poločase).
 *
 * @param array<int, MatchPlayerDTO> $players
 * @param list<GameEvent> $events
 */
function pocatecniStavSimulace(array $players, string $homeRace, string $awayRace, DiceRollerInterface $dice, array &$events): GameState
{
    $state = GameState::create(
        matchId: 1,
        // P421d: přehozy béček podle C++ soupisky (Human B 0, Halfling B 4); ostatní rasy 3 jako dřív
        //   P423 (27.12.2026): kuchař béčkům Human B a Halfling B jako C++ soupiska
        homeTeam: TeamStateDTO::create(1, "Home ({$homeRace})", $homeRace, TeamSide::HOME, getDevelopedTeamRerolls($homeRace), masterChef: getDevelopedTeamMasterChef($homeRace)),
        awayTeam: TeamStateDTO::create(2, "Away ({$awayRace})", $awayRace, TeamSide::AWAY, getDevelopedTeamRerolls($awayRace), masterChef: getDevelopedTeamMasterChef($awayRace)),
        players: $players,
        receivingTeam: TeamSide::HOME,
    );

    return (new GameFlowResolver($dice))->zacatekPolocasu($state, $events);
}

/**
 * Události začátku poločasu (kuchař `master_chef`, Leader `leader`) ze simulace do logu (`--log`, řádek `type=event`)
 * a s `--verbose` do výpisu. Jiné události (např. `half_time`) se nevypisují. Volá se na začátku zápasu, o poločase
 * a po každé akci a výkopu (`dohratAkciSimulace` — touchdown v posledním tahu 1. poločasu, P434).
 *
 * @param list<GameEvent> $udalosti
 * @param resource $vystup
 */
function vypisUdalostiPolocasu(array $udalosti, ?GameLogger $logger, bool $verbose, $vystup = STDERR): void
{
    foreach ($udalosti as $udalost) {
        if (in_array($udalost->getType(), ['master_chef', 'leader'], true) === false) {
            continue;
        }
        $logger?->logEvent($udalost);
        if ($verbose === true) {
            fwrite($vystup, $udalost->getDescription() . "\n");
        }
    }
}

/**
 * Dohrání akce v simulaci (`cli/simulate.php`) přes `ActionResolver::dohratAkci` — turnover, touchdown, ukazatele kol
 * (`ukazatelPriTouchdownu`, ř. 997-1004) a další drive stejně jako webová hra (`AITurnService`, `GameOrchestrator`).
 * P440 (29.12.2026): dřív měla simulace vlastní kopii bez ukazatelů kol (TD v kole soupeře, po turnoveru i TD po dopadu
 * výkopu po Blitz! — ten simulace skórovala, ukazatele ale neposunula) a bez turnoveru po Pass Block (ř. 8357-8360;
 * Pass Block v soupiskách simulace zatím nemá nikdo). Události kuchaře a Leadera 2. poločasu (touchdown v posledním
 * tahu 1. poločasu, P434) jdou do logu a výpisu; `--verbose` vypíše i touchdown se skóre.
 *
 * @param resource $vystup
 * @return array{state: GameState, events: list<GameEvent>, turnover: bool, touchdown: bool, skoruje: ?TeamSide}
 */
function dohratAkciSimulace(ActionResolver $resolver, GameState $pred, ActionType $akce, ActionResult $vysledek, ?GameLogger $logger, bool $verbose, $vystup = STDERR): array
{
    $po = $resolver->dohratAkci($pred, $akce, $vysledek);
    vypisUdalostiPolocasu($po['events'], $logger, $verbose, $vystup);
    if ($po['skoruje'] !== null && $verbose === true) {
        fwrite($vystup, "TOUCHDOWN by {$po['skoruje']->value}! Score: {$po['state']->getHomeTeam()->getScore()} - {$po['state']->getAwayTeam()->getScore()}\n");
    }

    return $po;
}

/**
 * Textová volba simulace z `getopt` (`cli/simulate.php`), nebo `null`, když zadaná není. P441 (29.12.2026): `getopt`
 * u zopakované volby vrací pole — dřív šlo dál a simulace spadla až hluboko (TypeError v `createAI` / `is_dir`), teď
 * hned se jménem volby. `false` dává getopt jen u přepínačů bez hodnoty (`verbose`); tady jen pro úplnost typu.
 *
 * @param array<string, mixed> $volby
 */
function volbaSimulace(array $volby, string $klic): ?string
{
    if (array_key_exists($klic, $volby) === false) {
        return null;
    }
    $hodnota = $volby[$klic];
    if (is_string($hodnota) === false) {
        throw new \InvalidArgumentException("Volba --{$klic} má být zadaná jednou a s hodnotou (--{$klic}=…).");
    }

    return $hodnota;
}

/**
 * Celočíselná volba simulace (`--matches`, `--tv`), nebo `$vychozi`, když zadaná není. P443 (30.12.2026): dřív
 * `(int) $options[...]` — zopakovaná volba (pole) dala tiše 1 (`--matches=3 --matches=5` odehrálo 1 zápas) a text 0
 * (`--tv=abc`). Teď zopakování (přes `volbaSimulace`) i hodnota, která není celé číslo, skončí chybou se jménem volby.
 *
 * @param array<string, mixed> $volby
 */
function celeCisloSimulace(array $volby, string $klic, int $vychozi): int
{
    $text = volbaSimulace($volby, $klic);
    if ($text === null) {
        return $vychozi;
    }
    $cislo = filter_var($text, FILTER_VALIDATE_INT);
    if ($cislo === false) {
        throw new \InvalidArgumentException("Volba --{$klic} má být celé číslo (např. 3; bez úvodní nuly, desetinné tečky a exponentu), zadáno „{$text}“.");
    }

    return $cislo;
}

/**
 * Desetinná volba simulace (`--epsilon`, `--away-epsilon`), nebo `$vychozi`, když zadaná není. P443 (30.12.2026): dřív
 * `(float) $options[...]` — zopakovaná volba dala tiše 1.0 (kouč `learning` hrál úplně náhodně) a text 0.0.
 *
 * @param array<string, mixed> $volby
 */
function desetinneCisloSimulace(array $volby, string $klic, float $vychozi): float
{
    $text = volbaSimulace($volby, $klic);
    if ($text === null) {
        return $vychozi;
    }
    $cislo = filter_var($text, FILTER_VALIDATE_FLOAT);
    if ($cislo === false) {
        throw new \InvalidArgumentException("Volba --{$klic} má být číslo, zadáno „{$text}“.");
    }

    return $cislo;
}

/**
 * Všechny volby `cli/simulate.php` z `getopt` s výchozími hodnotami (P443, 30.12.2026 — samostatně, ať jdou otestovat
 * i výchozí hodnoty: `--away-epsilon` bez zadání převezme `--epsilon`, `--away-weights` převezme `--weights`).
 *
 * @param array<string, mixed> $volby
 * @return array{homeAi: string, awayAi: string, matches: int, verbose: bool, weights: ?string, epsilon: float, log: ?string, homeRace: string, awayRace: string, awayWeights: ?string, awayEpsilon: float, tv: int}
 */
function volbySimulace(array $volby): array
{
    $weights = volbaSimulace($volby, 'weights');
    $epsilon = desetinneCisloSimulace($volby, 'epsilon', 0.0);

    return [
        'homeAi' => volbaSimulace($volby, 'home-ai') ?? 'greedy',
        'awayAi' => volbaSimulace($volby, 'away-ai') ?? 'random',
        'matches' => celeCisloSimulace($volby, 'matches', 1),
        'verbose' => array_key_exists('verbose', $volby),
        'weights' => $weights,
        'epsilon' => $epsilon,
        'log' => volbaSimulace($volby, 'log'),
        'homeRace' => volbaSimulace($volby, 'home-race') ?? 'Human',
        'awayRace' => volbaSimulace($volby, 'away-race') ?? 'Human',
        'awayWeights' => volbaSimulace($volby, 'away-weights') ?? $weights,
        'awayEpsilon' => desetinneCisloSimulace($volby, 'away-epsilon', $epsilon),
        'tv' => celeCisloSimulace($volby, 'tv', 1000),
    ];
}
