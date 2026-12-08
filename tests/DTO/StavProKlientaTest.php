<?php

declare(strict_types=1);

namespace App\Tests\DTO;

use App\ValueObject\Raw;
use App\DTO\GameState;
use App\DTO\PendingRerollDTO;
use App\DTO\ReplayContext;
use App\Enum\ActionType;
use App\Enum\RollType;
use App\Tests\Engine\GameStateBuilder;
use PHPUnit\Framework\TestCase;

/**
 * P306 E1 (18.11.2026): klient nedostane přehrání čekající otázky (stav před akcí, padlé hody, odpovědi) — potřebuje ho
 * jen server; uložený stav ho drží dál, jinak by odpověď nešla přehrát.
 */
final class StavProKlientaTest extends TestCase
{
    private static function sOtazkou(): GameState
    {
        $s = (new GameStateBuilder())->build();

        return $s->withPendingReroll(new PendingRerollDTO(RollType::DODGE, 1, 4, 2, false, true, 6, 6, new ReplayContext(ActionType::MOVE, ['playerId' => 1], [2], base: $s)));
    }

    public function testKlientPrehraniNedostane(): void
    {
        $klient = self::sOtazkou()->toClientArray();

        self::assertIsArray($klient['pendingReroll']);
        self::assertArrayNotHasKey('replay', $klient['pendingReroll']);
        self::assertSame('dodge', $klient['pendingReroll']['rollType'], 'otázku samotnou klient dostane');
        self::assertSame('move', $klient['pendingReroll']['category'], 'i s popisem pro dialog');
    }

    public function testUlozenyStavPrehraniDrziAOtazkaJdePrehrat(): void
    {
        $ulozeny = GameState::fromArray(Raw::toMap(json_decode((string) json_encode(self::sOtazkou()->toArray()), true), 'stav z JSONu'));

        self::assertSame([2], $ulozeny->getPendingReroll()?->getReplay()->dice);
        self::assertArrayNotHasKey('label', Raw::map(self::sOtazkou()->toArray(), 'pendingReroll'), 'texty pro dialog se neukládají');
    }
}
