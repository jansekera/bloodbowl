<?php
declare(strict_types=1);

/**
 * HISTOGRAM TYPŮ UDÁLOSTÍ — A HLAVNĚ SEZNAM TĚCH, KTERÉ NENASTALY (11.09.2026)
 *
 * ⭐ PROČ VZNIKL: uživatel se zeptal, proč pořád nacházíme nesoulad s pravidly,
 *   když prohlídka „proti pravidlům" byla vedená jako první skupina úkolů.
 *   Odpověď je, že vady nenacházíme ČTENÍM, ale měřením a jeho vlastními
 *   větami. Chybí detektor CELÝCH CHYBĚJÍCÍCH TŘÍD.
 *
 * ⛔ DOKLAD, ŽE BY FUNGOVAL: `PHP27` (sražený hráč nedostal hod na brnění) by
 *   z tohohle výpisu vypadl sám — na cestě `move` by kategorie `armour_roll`
 *   NEBYLA VŮBEC, přestože `move -> player_fell` je 64,8 % všech turnoverů.
 *
 * ⛔ JMENOVATEL SE NESMÍ ZTRATIT: tiskne se počet her, kol, rozhodnutí
 *   i událostí, a u rozpadu podle akcí i ZBYTEK.
 *
 * Použití: php cli/diag_event_histogram_20260911.php [kouc] [her] [seed] [base|dev] [rasa_domaci] [rasa_hoste]
 */

require_once __DIR__ . '/../vendor/autoload.php';

use App\AI\{AICoachInterface, GreedyAICoach, LearningAICoach, RandomAICoach};
use App\Engine\{ActionResolver, FixedDiceRoller, RandomDiceRoller, RulesEngine};
use App\Enum\{ActionType, GameEventType, GamePhase, TeamSide};

require_once __DIR__ . '/dice_factory.php';
require_once __DIR__ . '/race_rosters.php';
require_once __DIR__ . '/developed_rosters.php';
require_once __DIR__ . '/simulate_start.php';   // P435: dohratAkciSimulace (po akci jako webová hra)

$coachName = (string) ($argv[1] ?? 'learning');
$games     = (int) ($argv[2] ?? 30);
$seed      = (int) ($argv[3] ?? 20260911);
// ⭐ 12.09.: ROSTERY JSOU TEĎ VOLBA. Základní (`base`) nemají naučené
//   dovednosti vůbec, takže se v nich `Kick` a spol. NEMOHOU objevit --
//   první běh histogramu je jel na nich a hlásil `kick_skill` jako nulu.
//   Rozvinuté (`dev`, TV~1500) mají Kick u 13 ras z 26.
$rosterMode = (string) ($argv[4] ?? 'dev');
// 18.09.: pevne rasy (napr. elfove proti elfum, kde se prihrava) -- bez nich los
$fixHome = $argv[5] ?? null;
$fixAway = $argv[6] ?? $fixHome;

$makeCoach = static function () use ($coachName): AICoachInterface {
    return match ($coachName) {
        'greedy'   => new GreedyAICoach(),
        'learning' => new LearningAICoach(__DIR__ . '/../weights.json', 0.0),
        'random'   => new RandomAICoach(),
        default    => throw new \InvalidArgumentException("neznamy kouc: {$coachName}"),
    };
};

// ─────────────────────────────────────────────────────────────────────────────
// POZITIVNÍ KONTROLA MĚŘIDLA — BĚŽÍ PŘED KORPUSEM
// ⭐ Prázdný koš má cenu jedině tehdy, když měřidlo umí ukázat plný.
// ─────────────────────────────────────────────────────────────────────────────
echo "POZITIVNÍ KONTROLA MĚŘIDLA (běží PŘED korpusem):\n";
$kontrola = static function (string $co, bool $ok, string $detail): void {
    printf("    [%s] %s: %s\n", $ok ? 'OK ' : 'CHYBA', $co, $detail);
    if (!$ok) { fwrite(STDERR, "MERIDLO JE VADNE, koncim\n"); exit(9); }
};

// (a) Neúspěšný dodge musí vyrobit `armour_roll` — to je přesně ta kategorie,
//     která do 11.09. chyběla. Když ji měřidlo nevidí ani tady, nevidí nic.
$s = (new \App\Tests\Engine\GameStateBuilder())
    ->addPlayer(TeamSide::HOME, 5, 7, movement: 6, id: 1)
    ->addPlayer(TeamSide::AWAY, 6, 7, id: 2)
    ->addPlayer(TeamSide::AWAY, 6, 8, id: 3)
    ->withBallOffPitch()->build();
$s = $s->withTeamState(TeamSide::HOME, $s->getTeamState(TeamSide::HOME)->withRerolls(0));
$r = (new ActionResolver(new FixedDiceRoller([1, 1, 1])))
        ->resolve($s, ActionType::MOVE, ['playerId' => 1, 'x' => 4, 'y' => 6]);
$typyKontrola = array_map(static fn($e) => $e->getType(), $r->getEvents());
$kontrola('umí najít armour_roll po pádu', in_array('armour_roll', $typyKontrola, true),
    implode(', ', $typyKontrola));

// (b) A musí umět říct i NENASTALO: nad týmž výsledkem tam `touchdown` být nesmí.
$kontrola('umí říct „nenastalo"', !in_array('touchdown', $typyKontrola, true),
    'touchdown v tomhle výsledku není');
echo "  ⇒ měřidlo umí najít jedničku i nulu.\n\n";

mt_srand($seed);
$races = array_keys(RACE_ROSTERS);

$celkem      = ['hry' => 0, 'kola' => 0, 'rozhodnuti' => 0, 'udalosti' => 0];
$podleTypu   = [];   // typ události -> kolikrát
$podleAkce   = [];   // akce -> typ události -> kolikrát
$vyjimky     = 0;
$vysledkyPrihravek = []; // 18.09.: pass podle vysledku -- pozitivni kontrola, ze nepresna cesta bezi

for ($g = 0; $g < $games; $g++) {
    $homeRace = $fixHome ?? $races[mt_rand(0, count($races) - 1)];
    $awayRace = $fixAway ?? $races[mt_rand(0, count($races) - 1)];

    $dice = bbDice($g);
    $rules = new RulesEngine(new \App\Engine\Pathfinder(new \App\Engine\TacklezoneCalculator()));
    $homeAi = $makeCoach();
    $awayAi = $makeCoach();

    $players = $rosterMode === 'base'
        ? getRaceRoster(TeamSide::HOME, $homeRace) + getRaceRoster(TeamSide::AWAY, $awayRace)
        : getDevelopedRaceRoster(TeamSide::HOME, $homeRace) + getDevelopedRaceRoster(TeamSide::AWAY, $awayRace);
    // P435b (30.12.2026): začátek zápasu jako cli/simulate.php — `pocatecniStavSimulace` (přehozy i kuchař podle soupisky,
    //   kuchař a Leader na začátku 1. poločasu). Dřív TeamStateDTO bez kuchaře a bez `zacatekPolocasu`.
    $udalostiZacatku = [];
    $state = pocatecniStavSimulace($players, $homeRace, $awayRace, $dice, $udalostiZacatku);
    $state = $homeAi->setupFormation($state, TeamSide::HOME);
    $state = $awayAi->setupFormation($state, TeamSide::AWAY);

    $resolver = new ActionResolver($dice);
    $state = $resolver->resolve($state, ActionType::END_SETUP, [])->getNewState();
    $gameFlow = $resolver->getGameFlowResolver();
    $celkem['hry']++;
    foreach ($udalostiZacatku as $ev) {   // kuchař / Leader na začátku zápasu do `game_flow` jako události poločasu níž
        $t = $ev->getType();
        $podleTypu[$t] = ($podleTypu[$t] ?? 0) + 1;
        $podleAkce['game_flow'][$t] = ($podleAkce['game_flow'][$t] ?? 0) + 1;
        $celkem['udalosti']++;
    }

    $total = 0; $turnActions = 0; $klic = null;
    while ($state->getPhase() !== GamePhase::GAME_OVER && $total < 2000) {
        if (!$state->getPhase()->isPlayable()) {
            if ($state->getPhase()->isSetup()) {
                $side = $state->getActiveTeam();
                $ai = $side === TeamSide::HOME ? $homeAi : $awayAi;
                if (count($state->getPlayersOnPitch($side)) < 11) {
                    $state = $ai->setupFormation($state, $side);
                }
                $setupRes = $resolver->resolve($state, ActionType::END_SETUP, []);
                $state = $setupRes->getNewState();
                foreach ($setupRes->getEvents() as $ev) {
                    $t = $ev->getType();
                    $podleTypu[$t] = ($podleTypu[$t] ?? 0) + 1;
                    $podleAkce['end_setup'][$t] = ($podleAkce['end_setup'][$t] ?? 0) + 1;
                    $celkem['udalosti']++;
                }
                $total++;
            } elseif ($state->getPhase() === GamePhase::HALF_TIME) {
                $ht = $gameFlow->resolveHalfTime($state);
                $state = $ht['state'];
                foreach ($ht['events'] ?? [] as $ev) {
                    $t = $ev->getType();
                    $podleTypu[$t] = ($podleTypu[$t] ?? 0) + 1;
                    $podleAkce['game_flow'][$t] = ($podleAkce['game_flow'][$t] ?? 0) + 1;
                    $celkem['udalosti']++;
                }
                $total++;
            } else {
                break;
            }
            continue;
        }

        $side = $state->getActiveTeam();
        $ai = $side === TeamSide::HOME ? $homeAi : $awayAi;

        $novyKlic = $state->getHalf() . '/' . $side->value . '/' .
            $state->getTeamState($side)->getTurnNumber();
        if ($klic !== null && $novyKlic !== $klic) { $celkem['kola']++; }
        $klic = $novyKlic;

        $decision = $ai->decideAction($state, $rules);
        $total++; $turnActions++; $celkem['rozhodnuti']++;

        if ($turnActions > 50) { $decision = ['action' => ActionType::END_TURN, 'params' => []]; $turnActions = 0; }

        $akceTyp = $decision['action'];
        try {
            $result = $resolver->resolve($state, $akceTyp, $decision['params']);
        } catch (\Exception $e) {
            $vyjimky++;
            $akceTyp = ActionType::END_TURN;
            $result = $resolver->resolve($state, $akceTyp, []);
        }

        // Spolecny zapis udalosti do obou kosu.
        $zapis = static function (array $events, string $akce) use (&$podleTypu, &$podleAkce, &$celkem): void {
            foreach ($events as $ev) {
                $t = $ev->getType();
                $podleTypu[$t] = ($podleTypu[$t] ?? 0) + 1;
                $podleAkce[$akce][$t] = ($podleAkce[$akce][$t] ?? 0) + 1;
                $celkem['udalosti']++;
            }
        };

        $akce = $decision['action']->value;
        foreach ($result->getEvents() as $ev) {
            $t = $ev->getType();
            $podleTypu[$t] = ($podleTypu[$t] ?? 0) + 1;
            $podleAkce[$akce][$t] = ($podleAkce[$akce][$t] ?? 0) + 1;
            $celkem['udalosti']++;
            if ($t === 'pass' || $t === 'hail_mary_pass') {
                $r = (string) ($ev->getData()['result'] ?? '?');
                $vysledkyPrihravek[$r] = ($vysledkyPrihravek[$r] ?? 0) + 1;
            }
        }

        // P435 (29.12.2026): po akci jako webová hra a cli/simulate.php — `ActionResolver::dohratAkci` (turnover, touchdown,
        //   ukazatele kol, příprava výkopu). Dřív resolvePostTouchdown($state) bez skórujícího týmu ⇒ ArgumentCountError po 1. TD.
        //   Události, které dohratAkci přidá za události akce: konec tahu po turnoveru jde do vlastního koše
        //   `konec_tahu_po_turnoveru` (dřív se nesbíral vůbec — stejná past jako 12.09. níž), touchdown a co po něm
        //   (ko_recovery, half_time, game_over) do `game_flow` jako dřív.
        $po = dohratAkciSimulace($resolver, $state, $akceTyp, $result, null, false);
        $state = $po['state'];
        $pridane = array_slice($po['events'], count($result->getEvents()));
        // Dělí se na první `touchdown`: ten vyrábí jen `GameFlowResolver::resolveTouchdown` a dohratAkci jeho události
        //   přidává až za konec tahu. Kdyby touchdown vznikal i jinde (např. v END_TURN), dělení přestane platit.
        $zacatekTd = count($pridane);
        foreach ($pridane as $i => $ev) {
            if ($ev->getType() === 'touchdown') { $zacatekTd = $i; break; }
        }
        $zapis(array_slice($pridane, 0, $zacatekTd), 'konec_tahu_po_turnoveru');
        $zapis(array_slice($pridane, $zacatekTd), 'game_flow');
        if ($po['turnover'] === true || $po['touchdown'] === true) {
            $turnActions = 0;
        }
        // ⛔⛔ OPRAVA 12.09.: prvni beh hlasil `touchdown`, `kickoff`, `half_time`
        //   i `game_over` jako NULOVE -- a byla to vada MERIDLA, ne enginu:
        //   udalosti z `GameFlowResolver` se vubec nesbiraly, protoze se sem
        //   nechodi pres `resolve()`. Presne ta past, o ktere plati pravidlo
        //   "nula se necte bez pozitivni kontroly". (Od P435 je sbírá `$zapis` výš.)
        if ($decision['action'] === ActionType::END_TURN) { $turnActions = 0; }
    }
}

// ─────────────────────────────────────────────────────────────────────────────
echo "KOUČ: {$coachName}   KORPUS: {$games} her, seed {$seed}, rostery: {$rosterMode}\n\n";
printf("JMENOVATELÉ: %d her · %d kol · %d rozhodnutí · %d událostí · %d výjimek\n\n",
    $celkem['hry'], $celkem['kola'], $celkem['rozhodnuti'], $celkem['udalosti'], $vyjimky);

arsort($podleTypu);
echo "TYPY UDÁLOSTÍ, KTERÉ NASTALY (" . count($podleTypu) . "):\n";
foreach ($podleTypu as $t => $n) {
    printf("    %-24s %8d   %6.2f na 1000 rozhodnutí\n",
        $t, $n, $celkem['rozhodnuti'] > 0 ? $n * 1000 / $celkem['rozhodnuti'] : 0);
}

// ⭐⭐⭐ TOHLE JE TEN VÝSTUP, KVŮLI KTERÉMU SKRIPT VZNIKL.
$vsechny = array_column(GameEventType::cases(), 'value');
$chybi = array_values(array_diff($vsechny, array_keys($podleTypu)));
sort($chybi);
echo "\n⛔ TYPY, KTERÉ NENASTALY ANI JEDNOU (" . count($chybi) . " z " . count($vsechny) . "):\n";
foreach ($chybi as $t) { echo "    {$t}\n"; }
echo "\n   ⚠️ Každý řádek je otázka, ne nález: buď to korpus nedosáhl (vzácná\n";
echo "      dovednost, žádný roster ji nemá), nebo tu cestu engine NEUMÍ.\n";
echo "      Rozhoduje se to čtením, ne odhadem.\n";

echo "\nROZPAD PODLE AKCE (co která akce vůbec vyrábí):\n";
ksort($podleAkce);
foreach ($podleAkce as $akce => $typy) {
    arsort($typy);
    $sum = array_sum($typy);
    printf("  %s  (%d událostí)\n", $akce, $sum);
    foreach ($typy as $t => $n) { printf("      %-24s %7d\n", $t, $n); }
}

echo "\nPRIHRAVKY PODLE VYSLEDKU (pass + hail_mary_pass): ";
ksort($vysledkyPrihravek);
foreach ($vysledkyPrihravek as $r => $n) { echo "{$r}={$n} "; }
echo "· celkem " . array_sum($vysledkyPrihravek) . "\n";
