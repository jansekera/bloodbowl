<?php

declare(strict_types=1);

namespace App\Tests\DTO;

use App\ValueObject\Raw;
use App\DTO\GameState;
use App\DTO\PendingRerollDTO;
use App\DTO\ReplayContext;
use App\Enum\ActionType;
use App\DTO\TeamStateDTO;
use App\Enum\PlayerState;
use App\Enum\RollType;
use App\Enum\SkillName;
use App\Enum\TeamSide;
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

    /** Leader přehoz jde použít jen s Leaderem na hřišti (`rules_bb2016.txt` ř. 8264-8266) — klient to dostane hotové. */
    public function testKlientDostanePouzitelnostLeaderPrehozu(): void
    {
        $s = (new GameStateBuilder())->addPlayer(TeamSide::HOME, 12, 9, skills: [SkillName::Leader], id: 4)
            ->addPlayer(TeamSide::AWAY, 20, 5, id: 3)
            ->withHomeTeam(TeamStateDTO::create(1, 'D', 'Human', TeamSide::HOME, 1)->withLeaderRerolls(1))->build();
        $ko = $s->withPlayer($s->requirePlayer(4)->withState(PlayerState::KO)->withPosition(null));

        self::assertTrue(Raw::map($s->toClientArray(), 'homeTeam')['leaderRerollUsable']);
        self::assertFalse(Raw::map($s->toClientArray(), 'awayTeam')['leaderRerollUsable'], 'hosté Leadera nemají');
        self::assertFalse(Raw::map($ko->toClientArray(), 'homeTeam')['leaderRerollUsable'], 'Leader KO');
        self::assertArrayNotHasKey('leaderRerollUsable', Raw::map($s->toArray(), 'homeTeam'), 'uložený stav ho nemá');
    }
}
