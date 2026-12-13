<?php

declare(strict_types=1);

namespace App\Tests\Engine;

use App\Engine\Action\MoveHandler;
use App\Engine\BallResolver;
use App\Engine\DiceRollerInterface;
use App\Engine\InjuryResolver;
use App\Engine\PassResolver;
use App\Engine\Pathfinder;
use App\Engine\RulesEngine;
use App\Engine\ScatterCalculator;
use App\Engine\TacklezoneCalculator;

/**
 * `RulesEngine` pro testy (P339, 10. 12. 2026). Engine si závislosti už sám nevytváří — uživatel: „ať je nutí vždy
 * předat“ (dřív `$tzCalc ?? new …`, mutanti s prohozeným pořadím byli ekvivalentní). Jediné místo, kde testy
 * skládají výchozí závislosti; v aplikaci je předává kontejner (`ServiceProvider`).
 */
final class PravidlaHry
{
    public static function nove(): RulesEngine
    {
        return new RulesEngine(new Pathfinder(new TacklezoneCalculator()));
    }

    /** `PassResolver` pro testy (review 12. 12. 2026, L6: `MoveHandler` je povinný); `$ball` = vlastní BallResolver testu. */
    public static function prihravky(DiceRollerInterface $dice, ?BallResolver $ball = null): PassResolver
    {
        $tz = new TacklezoneCalculator();
        $ball ??= new BallResolver($dice, $tz, new ScatterCalculator());

        return new PassResolver($dice, $tz, new ScatterCalculator(), $ball, new MoveHandler($dice, $tz, new Pathfinder($tz), $ball, new InjuryResolver()));
    }
}
