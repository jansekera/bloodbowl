<?php

declare(strict_types=1);

namespace App\Tests\Engine;

use App\DTO\GameState;
use App\Engine\RulesEngine;
use App\Enum\ActionType;
use App\Enum\GamePhase;
use App\Enum\TeamSide;
use PHPUnit\Framework\TestCase;

/**
 * P339 (mutační testy RulesEngine 10. 12. 2026): validace pohybu a rozestavení hráče — každá chyba zvlášť, s přesnou
 * zprávou (web ji ukazuje kouči), a hranice polovin hřiště při přípravě (ř. 308-312: tým se staví na své polovině;
 * pole 26 × 15, HOME x 0-12, AWAY x 13-25).
 */
final class ValidacePohybuAPripravyTest extends TestCase
{
    private static function hra(): GameState
    {
        return (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 7, id: 1)
            ->addPronePlayer(TeamSide::HOME, 3, 3, id: 3)
            ->addPlayer(TeamSide::AWAY, 15, 7, id: 2)
            ->withBallOffPitch()
            ->build();
    }

    /**
     * @param array<string, mixed> $params
     * @return list<string>
     */
    private function pohyb(GameState $s, array $params): array
    {
        return (PravidlaHry::nove())->validate($s, ActionType::MOVE, $params);
    }

    public function testPohybChybyPoJedne(): void
    {
        $s = self::hra();

        self::assertSame(['playerId is required'], $this->pohyb($s, ['x' => 6, 'y' => 7]));
        self::assertSame(['Player 99 not found'], $this->pohyb($s, ['playerId' => 99, 'x' => 6, 'y' => 7]));
        self::assertSame(['Can only move players from the active team'], $this->pohyb($s, ['playerId' => 2, 'x' => 16, 'y' => 7]));
        self::assertSame(['Target position (x, y) is required'], $this->pohyb($s, ['playerId' => 1, 'x' => 6]));
        self::assertSame(['Target position (x, y) is required'], $this->pohyb($s, ['playerId' => 1, 'y' => 7]));
        self::assertSame(['Target position is off the pitch'], $this->pohyb($s, ['playerId' => 1, 'x' => -1, 'y' => 7]));
        self::assertSame([], $this->pohyb($s, ['playerId' => 1, 'x' => 6, 'y' => 7]));

        $pohnul = $s->withPlayer($s->requirePlayer(1)->withHasMoved(true));
        self::assertSame(['Player cannot move (already moved or not standing)'], $this->pohyb($pohnul, ['playerId' => 1, 'x' => 6, 'y' => 7]));
    }

    /** Ležící smí „jít“ na své pole = vstát na místě (ř. 670-672); stojící na své pole cestu nemá. */
    public function testVstaniNaMisteJenLezici(): void
    {
        $s = self::hra();

        self::assertSame([], $this->pohyb($s, ['playerId' => 3, 'x' => 3, 'y' => 3]));
        self::assertSame(['No valid path to target position'], $this->pohyb($s, ['playerId' => 1, 'x' => 5, 'y' => 7]));
        self::assertSame(['No valid path to target position'], $this->pohyb($s, ['playerId' => 1, 'x' => 20, 'y' => 7]), 'mimo dosah MA 6 + 2 GFI');
    }

    private static function priprava(TeamSide $kdo): GameState
    {
        return (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 7, id: 1)
            ->addPlayer(TeamSide::HOME, 6, 7, id: 3)
            ->addPlayer(TeamSide::AWAY, 15, 7, id: 2)
            ->addPlayer(TeamSide::AWAY, 16, 7, id: 4)
            ->withPhase(GamePhase::SETUP)
            ->withActiveTeam($kdo)
            ->build();
    }

    /**
     * @param array<string, mixed> $params
     * @return list<string>
     */
    private function rozestav(GameState $s, array $params): array
    {
        return (PravidlaHry::nove())->validate($s, ActionType::SETUP_PLAYER, $params);
    }

    public function testRozestaveniChybyPoJedne(): void
    {
        $s = self::priprava(TeamSide::HOME);

        self::assertSame(['playerId is required'], $this->rozestav($s, ['x' => 5, 'y' => 5]));
        self::assertSame(['Player 99 not found'], $this->rozestav($s, ['playerId' => 99, 'x' => 5, 'y' => 5]));
        self::assertSame(['Can only set up players from the active team'], $this->rozestav($s, ['playerId' => 2, 'x' => 15, 'y' => 5]));
        self::assertSame(['Position (x, y) is required'], $this->rozestav($s, ['playerId' => 1, 'x' => 5]));
        self::assertSame(['Position is off the pitch'], $this->rozestav($s, ['playerId' => 1, 'x' => 5, 'y' => 15]));
    }

    public function testHranicePolovinHriste(): void
    {
        $domaci = self::priprava(TeamSide::HOME);
        self::assertSame([], $this->rozestav($domaci, ['playerId' => 1, 'x' => 12, 'y' => 5]));
        self::assertSame(['Home team must set up on left half (x <= 12)'], $this->rozestav($domaci, ['playerId' => 1, 'x' => 13, 'y' => 5]));

        $hoste = self::priprava(TeamSide::AWAY);
        self::assertSame([], $this->rozestav($hoste, ['playerId' => 2, 'x' => 13, 'y' => 5]));
        self::assertSame(['Away team must set up on right half (x >= 13)'], $this->rozestav($hoste, ['playerId' => 2, 'x' => 12, 'y' => 5]));
    }

    public function testObsazenePoleAleSvePolePlati(): void
    {
        $s = self::priprava(TeamSide::HOME);

        self::assertSame(['Position already occupied by another player'], $this->rozestav($s, ['playerId' => 1, 'x' => 6, 'y' => 7]));
        self::assertSame([], $this->rozestav($s, ['playerId' => 1, 'x' => 5, 'y' => 7]), 'přestavění na vlastní pole');
    }

    /** Víc chyb naráz: kouč vidí všechny (špatná polovina i obsazené pole). */
    public function testViceChybNarazVsechny(): void
    {
        $s = self::priprava(TeamSide::HOME);

        self::assertSame(
            ['Home team must set up on left half (x <= 12)', 'Position already occupied by another player'],
            $this->rozestav($s, ['playerId' => 1, 'x' => 15, 'y' => 7]),
        );
    }
}
