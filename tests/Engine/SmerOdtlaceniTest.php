<?php

declare(strict_types=1);

namespace App\Tests\Engine;

use App\Engine\ActionResolver;
use App\Engine\FixedDiceRoller;
use App\Enum\ActionType;
use App\Enum\TeamSide;
use PHPUnit\Framework\Attributes\DataProvider;
use PHPUnit\Framework\TestCase;

/**
 * P339 (mutační testy 10. 12. 2026): pole odtlačení ve všech směrech (`rules_bb2016.txt` ř. 636-639: „moved one square
 * away from the player making the block, as shown in the diagrams … into an empty square if possible“).
 * Dosavadní testy odtlačovaly skoro jen vpravo (útočník vlevo) — svislé a levé směry žádný nehlídal.
 * Dvě ze tří polí diagramu obsazená soupeřovými hráči ⇒ jediné volné pole určí, kam obránce jde. Pushed (3).
 */
final class SmerOdtlaceniTest extends TestCase
{
    /**
     * @return array<string, array{array{int, int}, array{int, int}, list<array{int, int}>, array{int, int}}>
     *   útočník, obránce, obsazená pole, kam obránce musí jít
     */
    public static function smery(): array
    {
        return [
            'dolů, volné vlevo' => [[6, 5], [6, 6], [[6, 7], [7, 7]], [5, 7]],
            'dolů, volné vpravo' => [[6, 5], [6, 6], [[5, 7], [6, 7]], [7, 7]],
            'nahoru, volné vlevo' => [[6, 7], [6, 6], [[6, 5], [7, 5]], [5, 5]],
            'doleva, volné rovně' => [[7, 6], [6, 6], [[5, 5], [5, 7]], [5, 6]],
            'doleva, volné nahoře' => [[7, 6], [6, 6], [[5, 6], [5, 7]], [5, 5]],
            'šikmo vlevo dolů, volné dolů' => [[7, 5], [6, 6], [[5, 7], [5, 6]], [6, 7]],
        ];
    }

    /**
     * @param array{int, int} $utocnik
     * @param array{int, int} $obrance
     * @param list<array{int, int}> $obsazena
     * @param array{int, int} $cil
     */
    #[DataProvider('smery')]
    public function testObranceJdeNaJedineVolnePoleDiagramu(array $utocnik, array $obrance, array $obsazena, array $cil): void
    {
        $b = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, $utocnik[0], $utocnik[1], id: 1)
            ->addPlayer(TeamSide::AWAY, $obrance[0], $obrance[1], id: 2);
        $id = 10;
        foreach ($obsazena as [$x, $y]) {
            $b = $b->addPlayer(TeamSide::AWAY, $x, $y, id: $id++);
        }
        $s = $b->withBallOffPitch()->build();

        $r = (new ActionResolver(new FixedDiceRoller(array_fill(0, 6, 3))))
            ->resolve($s, ActionType::BLOCK, ['playerId' => 1, 'targetId' => 2, 'followUp' => false]);
        $p = $r->getNewState()->requirePlayer(2)->requirePosition();

        self::assertSame($cil, [$p->getX(), $p->getY()]);
    }

    /**
     * Mezi volnými poli se stejným počtem zón jde obránce blíž k postranní čáře (`nejhorsiPrvni`) — i k dolní (y 14).
     * Útočník (5,12) → obránce (6,12): pole (7,11), (7,12), (7,13); nejblíž dolní čáře (7,13).
     */
    public function testBlizKDolniPostranniCare(): void
    {
        $s = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 12, id: 1)
            ->addPlayer(TeamSide::AWAY, 6, 12, id: 2)
            ->withBallOffPitch()
            ->build();

        $r = (new ActionResolver(new FixedDiceRoller(array_fill(0, 6, 3))))
            ->resolve($s, ActionType::BLOCK, ['playerId' => 1, 'targetId' => 2, 'followUp' => false]);
        $p = $r->getNewState()->requirePlayer(2)->requirePosition();

        self::assertSame([7, 13], [$p->getX(), $p->getY()]);
    }
}
