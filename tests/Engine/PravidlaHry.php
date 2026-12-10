<?php

declare(strict_types=1);

namespace App\Tests\Engine;

use App\Engine\Pathfinder;
use App\Engine\RulesEngine;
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
}
