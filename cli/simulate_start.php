<?php

declare(strict_types=1);

use App\AI\GameLogger;
use App\DTO\GameEvent;
use App\DTO\GameState;
use App\DTO\MatchPlayerDTO;
use App\DTO\TeamStateDTO;
use App\Engine\DiceRollerInterface;
use App\Engine\GameFlowResolver;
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
 * a s `--verbose` do výpisu. Jiné události (např. `half_time`) se nevypisují. Volá se na začátku zápasu i o poločase.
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
 * Po touchdownu v simulaci (`cli/simulate.php`): `resolvePostTouchdown` a jeho události začátku poločasu do logu a výpisu.
 * P434 (29.12.2026): když touchdown ukončí 1. poločas, `resolvePostTouchdown` ⇒ `resolveHalfTime` ⇒ `zacatekPolocasu`
 * hodí kuchaře (ř. 2883-2891) a Leadera (ř. 8259-8262) 2. poločasu — dřív simulace jejich události zahodila.
 *
 * @param resource $vystup
 */
function poTouchdownuSimulace(GameFlowResolver $gameFlow, GameState $state, TeamSide $skoruje, ?GameLogger $logger, bool $verbose, $vystup = STDERR): GameState
{
    $vysledek = $gameFlow->resolvePostTouchdown($state, $skoruje);
    vypisUdalostiPolocasu($vysledek['events'], $logger, $verbose, $vystup);

    return $vysledek['state'];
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
