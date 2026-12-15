<?php

declare(strict_types=1);

namespace App\Tests\Engine;

use App\DTO\GameState;
use App\Engine\ActionResolver;
use App\Engine\FixedDiceRoller;
use App\Enum\ActionType;
use App\Enum\TeamSide;
use App\ValueObject\Position;
use PHPUnit\Framework\TestCase;

/**
 * P379 (uživatel 15. 12. 2026: „crowd push … proveď“; parita s C++ `surfFollowHold` / `surfBlitzSquare`). AI útočník chystá
 * odtlačení do davu. Ř. 639, 650-651: do davu jde odtlačený jen tehdy, když některé pole odtlačení je mimo hřiště a žádné
 * na hřišti není volné — od lajny tedy hlavně rána z pole přímo zevnitř.
 */
final class PripravaDavuTest extends TestCase
{
    /**
     * Domácí ork 1 (12,2) bije hosta 2 (12,1) — kostka 3 = Pushed. Pole (11,0) a (13,0) drží domácí, kteří už hráli ⇒ host
     * dopadne na (12,0). Ork 3 na (15,4) ještě nehrál a blitz je volný ⇒ z uvolněného (12,1) ho rána pošle do davu.
     */
    private static function odtlaceniKLajne(bool $blitzPryc = false): GameState
    {
        $s = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 12, 2, id: 1)
            ->addPlayer(TeamSide::AWAY, 12, 1, id: 2)
            ->addPlayer(TeamSide::HOME, 15, 4, id: 3)
            ->addPlayer(TeamSide::HOME, 11, 0, id: 4)
            ->addPlayer(TeamSide::HOME, 13, 0, id: 5)
            ->withBallOffPitch()
            ->build();
        foreach ([4, 5] as $id) {
            $s = $s->withPlayer($s->requirePlayer($id)->withHasActed(true));
        }

        return $blitzPryc ? $s->withTeamState(TeamSide::HOME, $s->getTeamState(TeamSide::HOME)->withBlitzUsed()) : $s;
    }

    public function testOdLajnyNenasleduje(): void
    {
        $po = (new ActionResolver(new FixedDiceRoller([3, 1, 1])))
            ->resolve(self::odtlaceniKLajne(), ActionType::BLOCK, ['playerId' => 1, 'targetId' => 2])->getNewState();

        self::assertEquals(new Position(12, 0), $po->requirePlayer(2)->requirePosition());
        self::assertEquals(new Position(12, 2), $po->requirePlayer(1)->requirePosition(), 'pole zevnitř zůstalo volné');
    }

    /** Blitz už pryč ⇒ na uvolněné pole nikdo nedojde ⇒ follow-up jako dřív. */
    public function testBezBlitzuNasleduje(): void
    {
        $po = (new ActionResolver(new FixedDiceRoller([3, 1, 1])))
            ->resolve(self::odtlaceniKLajne(blitzPryc: true), ActionType::BLOCK, ['playerId' => 1, 'targetId' => 2])->getNewState();

        self::assertEquals(new Position(12, 1), $po->requirePlayer(1)->requirePosition());
    }

    /**
     * Host 2 stojí na lajně (12,0); blitzující ork 1 z (15,3) dojde bez hodu na (13,1), (13,0) i (12,1). Jen rána z (12,1)
     * (přímo zevnitř) pošle do davu — z (13,1) a (13,0) se host posune na volné (11,0). Dřív bonus podle směru přímého
     * odtlačení vybral (13,1). Kostka 3 = Pushed, zranění 1+1.
     */
    public function testBlitzJdeNaPoleRanyDoDavu(): void
    {
        $s = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 15, 3, id: 1)
            ->addPlayer(TeamSide::AWAY, 12, 0, id: 2)
            ->withBallOffPitch()
            ->build();
        $po = (new ActionResolver(new FixedDiceRoller([3, 1, 1, 1, 1])))
            ->resolve($s, ActionType::BLITZ, ['playerId' => 1, 'targetId' => 2])->getNewState();

        self::assertNull($po->requirePlayer(2)->getPosition(), 'host v davu (z (13,1) by šel na (11,0))');
    }
}
