<?php

declare(strict_types=1);

namespace App\Tests\Engine;

use App\Engine\RulesEngine;
use App\Enum\SkillName;
use App\Enum\TeamSide;
use PHPUnit\Framework\Attributes\DataProvider;
use PHPUnit\Framework\TestCase;

/**
 * P339 (mutační testy RulesEngine 10. 12. 2026): nabídka cílů pohybu (`getValidMoveTargets`) — z ní volí AI a dialog
 * člověka ukazuje riziko. Šance cesty = šance vstát × šance každého úhybu × šance každého GFI (bez přehozů) a musí
 * sedět s kroky, které nabídka sama vypisuje; vstání na místě nemá úhyb ani GFI.
 */
final class CilePohybuSanceTest extends TestCase
{
    /** Úhyby: hráč (5,7) mezi soupeři ⇒ cesty přes víc zón; aspoň jedna se dvěma úhyby. */
    public function testSanceCestySediSKrokyNabidky(): void
    {
        $s = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 7, id: 1)
            ->addPlayer(TeamSide::AWAY, 6, 6, id: 2)
            ->addPlayer(TeamSide::AWAY, 6, 8, id: 3)
            ->addPlayer(TeamSide::AWAY, 8, 7, id: 4)
            ->withBallOffPitch()
            ->build();
        $cile = (PravidlaHry::nove())->getValidMoveTargets($s, 1);

        $dvaUhyby = 0;
        foreach ($cile as $c) {
            $sance = 1.0;
            foreach ($c['path'] as $krok) {
                if ($krok['dodge'] === true) {
                    $sance *= (7 - $krok['dodgeTarget']) / 6.0;
                }
                if ($krok['gfi'] === true) {
                    $sance *= 5 / 6;
                }
            }
            self::assertSame((int) round($sance * 100), $c['successChance'], "cíl ({$c['x']},{$c['y']})");
            self::assertSame(count(array_filter($c['path'], static fn(array $k): bool => $k['dodge'] === true)), $c['dodges']);
            self::assertSame(count(array_filter($c['path'], static fn(array $k): bool => $k['gfi'] === true)), $c['gfis']);
            $dvaUhyby += $c['dodges'] >= 2 ? 1 : 0;
        }
        self::assertGreaterThan(0, $dvaUhyby, 'fixtura: aspoň jedna cesta se dvěma úhyby');
        self::assertGreaterThan(0, count(array_filter($cile, static fn(array $c): bool => $c['gfis'] > 0)), 'fixtura: aspoň jedna cesta s GFI');
    }

    /** @return array<string, array{int, int}> pomocníci Timmm-ber → šance vstát v % (4+ / 3+ / 2+, ř. 8625-8636) */
    public static function pomocnici(): array
    {
        return ['bez pomoci 4+' => [0, 50], 'jeden 3+' => [1, 67], 'dva 2+' => [2, 83]];
    }

    /**
     * Vstání na místě ležícího s MA pod 3 (ř. 690-692: 4+), Timmm-ber +1 za stojícího spoluhráče vedle: nabídka má
     * cíl na jeho poli bez úhybu a GFI se šancí zaokrouhlenou na celé procento.
     */
    #[DataProvider('pomocnici')]
    public function testVstaniNaMisteSTimmmber(int $pomocniku, int $procent): void
    {
        $b = (new GameStateBuilder())
            ->addPronePlayer(TeamSide::HOME, 5, 7, movement: 2, skills: [SkillName::Timmmber], id: 1)
            ->addPlayer(TeamSide::AWAY, 12, 12, id: 9);
        foreach (array_slice([[4, 7], [5, 6]], 0, $pomocniku) as $i => [$x, $y]) {
            $b = $b->addPlayer(TeamSide::HOME, $x, $y, id: 2 + $i);
        }
        $cile = (PravidlaHry::nove())->getValidMoveTargets($b->withBallOffPitch()->build(), 1);
        $naMiste = array_values(array_filter($cile, static fn(array $c): bool => $c['x'] === 5 && $c['y'] === 7));

        self::assertCount(1, $naMiste);
        self::assertSame(['dodges' => 0, 'gfis' => 0, 'successChance' => $procent, 'path' => []], array_intersect_key($naMiste[0], array_flip(['dodges', 'gfis', 'successChance', 'path'])));
    }
}
