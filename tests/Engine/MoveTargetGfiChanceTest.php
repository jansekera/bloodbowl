<?php

declare(strict_types=1);

namespace App\Tests\Engine;

use App\Engine\RulesEngine;
use App\Enum\TeamSide;
use App\Enum\Weather;
use PHPUnit\Framework\Attributes\DataProvider;
use PHPUnit\Framework\TestCase;

/**
 * P339 (10. 12. 2026): šance cesty v nabídce pohybu (`successChance`, čtou ji AI kouči i dialog člověka) počítá
 * GFI podle počasí. Dřív natvrdo 5/6 i za sněhové bouře.
 *
 * `rules_bb2016.txt` ř. 1701-1703 (GFI padá na 1) a ř. 1489-1491 (Blizzard: "Knocked Down on a roll of 1-2").
 * Hráč s MA 1 na (5,7), cíl (7,7) = 1 pole pohybu + 1 GFI, bez úhybů (nikdo v okolí).
 */
final class MoveTargetGfiChanceTest extends TestCase
{
    /** @return array<string, array{Weather, int}> */
    public static function pocasi(): array
    {
        return [
            'hezky 5/6' => [Weather::NICE, 83],
            'vánice 4/6' => [Weather::BLIZZARD, 67],
        ];
    }

    #[DataProvider('pocasi')]
    public function testSanceCestySJednimGfiPodlePocasi(Weather $pocasi, int $procent): void
    {
        $s = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 7, movement: 1, id: 1)
            ->withBallOffPitch()
            ->withWeather($pocasi)
            ->build();

        $cile = [];
        foreach ((new RulesEngine())->getValidMoveTargets($s, 1) as $t) {
            $cile[$t['x'] . ',' . $t['y']] = $t;
        }

        self::assertArrayHasKey('7,7', $cile, 'fixtura: cíl na 1 GFI je v nabídce');
        self::assertSame(1, $cile['7,7']['gfis']);
        self::assertSame($procent, $cile['7,7']['successChance']);
    }
}
