<?php

declare(strict_types=1);

namespace App\Tests\Engine;

use App\DTO\GameState;
use App\Engine\ActionResolver;
use App\Engine\FixedDiceRoller;
use App\Enum\ActionType;
use App\Enum\TeamSide;
use PHPUnit\Framework\TestCase;

/**
 * P339 (mutační testy 9. 12. 2026): blok, kde útočník nebo cíl není na hřišti, se odmítne jako neplatný požadavek.
 *
 * `rules_bb2016.txt` ř. 539-540: "a player may throw a block at an opposing player who is in an adjacent square" —
 * hráč mimo hřiště na žádném poli nestojí. `InvalidArgumentException` znamená chybu požadavku (API ji vrací
 * jako 4xx, `MatchApiController`), ne pád enginu. Mutant `||` → `&&` v `overitSousedstvi` by jeden chybějící
 * pozici pustil dál a spadl na `null` jinou výjimkou.
 */
final class BlokMimoHristeTest extends TestCase
{
    private function blok(GameState $s): void
    {
        (new ActionResolver(new FixedDiceRoller([3, 3])))->resolve($s, ActionType::BLOCK, ['playerId' => 1, 'targetId' => 2]);
    }

    public function testCilMimoHristeSeOdmitne(): void
    {
        $s = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, id: 1)
            ->addOffPitchPlayer(TeamSide::AWAY, id: 2)
            ->withBallOffPitch()
            ->build();

        $this->expectException(\InvalidArgumentException::class);
        $this->expectExceptionMessage('Players must be on pitch');
        $this->blok($s);
    }

    public function testUtocnikMimoHristeSeOdmitne(): void
    {
        $s = (new GameStateBuilder())
            ->addOffPitchPlayer(TeamSide::HOME, id: 1)
            ->addPlayer(TeamSide::AWAY, 6, 5, id: 2)
            ->withBallOffPitch()
            ->build();

        $this->expectException(\InvalidArgumentException::class);
        $this->expectExceptionMessage('Players must be on pitch');
        $this->blok($s);
    }
}
