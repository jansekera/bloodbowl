<?php

declare(strict_types=1);

namespace App\Tests\CLI;

use App\Engine\FixedDiceRoller;
use App\Enum\SkillName;
use App\Enum\TeamSide;
use PHPUnit\Framework\TestCase;

require_once __DIR__ . '/../../cli/race_rosters.php';
require_once __DIR__ . '/../../cli/simulate_start.php';

/**
 * `cli/simulate.php` — začátek simulovaného zápasu. Leader (`rules_bb2016.txt` ř. 8259-8262) dává přehoz už „at the
 * start of the game“; do 25. 12. 2026 ho simulace dostávala jen o poločase.
 */
final class PocatecniStavSimulaceTest extends TestCase
{
    public function testTymSLeaderemZacinaSPrehozemNavic(): void
    {
        $domaci = getRaceRoster(TeamSide::HOME, 'Human');
        $prvni = array_key_first($domaci) ?? throw new \LogicException('prázdná soupiska');
        $domaci[$prvni] = $domaci[$prvni]->withSkills([...$domaci[$prvni]->getSkills(), SkillName::Leader]);
        $events = [];

        $state = pocatecniStavSimulace($domaci + getRaceRoster(TeamSide::AWAY, 'Orc'), 'Human', 'Orc', new FixedDiceRoller([]), $events);

        self::assertSame([3, 1], [$state->getHomeTeam()->getRerolls(), $state->getHomeTeam()->getLeaderRerolls()]);
        self::assertSame([3, 0], [$state->getAwayTeam()->getRerolls(), $state->getAwayTeam()->getLeaderRerolls()]);
        self::assertSame(3, $state->getHomeTeam()->getRerollsStart());
        self::assertSame(['leader'], array_map(static fn($e) => $e->getType(), $events));
    }

    /**
     * `cli/simulate.php` se při načtení spouští, test ho proto čte jako kód (bez komentářů): začátek zápasu jde jen přes
     * `pocatecniStavSimulace` — vlastní `GameState::create` nebo přímé volání kuchaře/Leadera by testy výše obešlo.
     */
    public function testSimulaceZacinaZapasJenPresPocatecniStav(): void
    {
        $kod = '';
        foreach (\PhpToken::tokenize((string) file_get_contents(__DIR__ . '/../../cli/simulate.php')) as $token) {
            if ($token->is([T_COMMENT, T_DOC_COMMENT, T_WHITESPACE]) === false) {
                $kod .= $token->text;
            }
        }

        self::assertSame(1, substr_count($kod, 'pocatecniStavSimulace('));
        self::assertSame(0, substr_count($kod, 'GameState::create('));
        self::assertSame(0, substr_count($kod, '->zacatekPolocasu('));
        // události kuchaře a Leadera se vypisují na začátku zápasu i o poločase (`VypisUdalostiPolocasuTest`)
        self::assertSame(2, substr_count($kod, 'vypisUdalostiPolocasu('));
        self::assertSame(1, substr_count($kod, 'vypisUdalostiPolocasu($udalostiZacatku,$logger,$verbose);'));
        self::assertSame(1, substr_count($kod, "vypisUdalostiPolocasu(\$htResult['events'],\$logger,\$verbose);"));
        // P440: akce i výkop se dohrávají jen přes `dohratAkciSimulace` (`DohratAkciSimulaceTest`) ⇒ `dohratAkci`, ne
        //   vlastní kopií touchdownu a turnoveru
        self::assertSame(3, substr_count($kod, 'dohratAkciSimulace($resolver,$state,'));
        foreach (['->resolvePostTouchdown(', '->resolveTouchdown(', '->checkTouchdown(', '->isTurnover()'] as $kopie) {
            self::assertSame(0, substr_count($kod, $kopie), $kopie);
        }
    }

    public function testBezLeaderaSeNicNemeni(): void
    {
        $events = [];
        $state = pocatecniStavSimulace(
            getRaceRoster(TeamSide::HOME, 'Human') + getRaceRoster(TeamSide::AWAY, 'Orc'),
            'Human',
            'Orc',
            new FixedDiceRoller([]),
            $events,
        );

        self::assertSame([3, 3], [$state->getHomeTeam()->getRerolls(), $state->getAwayTeam()->getRerolls()]);
        self::assertSame([], $events);
    }

    /**
     * P423 (uživatel 27.12.2026: „ano kuchaře doplň“): Halfling B a Human B mají v simulaci (--tv 1500) kuchaře jako C++
     * soupiska — hobiti 4 přehozy, kostky 5, 5, 2 ⇒ +2 (6), orkové 3 − 2 = 1; lidé B 0 přehozů, 6, 6, 6 ⇒ 3. Pozitivní
     * kontrola: orkové a základní hobiti kuchaře nemají.
     */
    public function testP423BeckaMajiKuchareKteryHazi(): void
    {
        $events = [];
        $state = pocatecniStavSimulace(
            getDevelopedRaceRoster(TeamSide::HOME, 'Halfling B') + getDevelopedRaceRoster(TeamSide::AWAY, 'Orc'),
            'Halfling B',
            'Orc',
            new FixedDiceRoller([5, 5, 2]),
            $events,
        );
        self::assertTrue($state->getHomeTeam()->hasMasterChef());
        self::assertFalse($state->getAwayTeam()->hasMasterChef());
        self::assertSame([6, 1], [$state->getHomeTeam()->getRerolls(), $state->getAwayTeam()->getRerolls()]);
        self::assertSame(['master_chef'], array_map(static fn($e) => $e->getType(), $events));

        $events = [];
        $state = pocatecniStavSimulace(
            getDevelopedRaceRoster(TeamSide::HOME, 'Orc') + getDevelopedRaceRoster(TeamSide::AWAY, 'Human B'),
            'Orc',
            'Human B',
            new FixedDiceRoller([6, 6, 6]),
            $events,
        );
        self::assertSame([false, true], [$state->getHomeTeam()->hasMasterChef(), $state->getAwayTeam()->hasMasterChef()]);
        self::assertSame([0, 3], [$state->getHomeTeam()->getRerolls(), $state->getAwayTeam()->getRerolls()]);

        self::assertFalse(getDevelopedTeamMasterChef('Halfling'));
        self::assertFalse(getDevelopedTeamMasterChef('Human'));
        self::assertFalse(getDevelopedTeamMasterChef('Orc B'));
    }
}
