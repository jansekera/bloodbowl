<?php

declare(strict_types=1);

namespace App\Tests\Engine;

use App\DTO\GameState;
use App\Engine\ActionResolver;
use App\Engine\FixedDiceRoller;
use App\Enum\ActionType;
use App\Enum\GamePhase;
use App\Enum\TeamSide;
use PHPUnit\Framework\Attributes\DataProvider;
use PHPUnit\Framework\TestCase;

/**
 * P354 (10. 12. 2026): `rules_bb2016.txt` ř. 1014-1015 „When play is restarted after a touchdown, the scoring team is
 * always the one to kick off“; ř. 314 „The kicking team always sets up first“. Dřív se kopající po touchdownu neměnil —
 * kopal pořád tým z hodu mincí a skórující dostal míč znovu.
 */
final class PoTouchdownuKopeSkorujiciTest extends TestCase
{
    /** Nosič skórující strany stojí v soupeřově koncové zóně; 11 hráčů na stranu (zbytek v rezervách). */
    private static function touchdown(TeamSide $skoruje, TeamSide $kopalPred): GameState
    {
        $b = (new GameStateBuilder())
            ->addPlayer($skoruje, $skoruje === TeamSide::HOME ? 25 : 0, 7, id: 1)
            ->addPlayer($skoruje->opponent(), 12, 7, id: 2);
        for ($i = 0; $i < 10; $i++) {
            $b = $b->addOffPitchPlayer(TeamSide::HOME)->addOffPitchPlayer(TeamSide::AWAY);
        }

        return $b->withBallCarried(1)->build()->withKickingTeam($kopalPred);
    }

    /** @return array<string, array{TeamSide, TeamSide}> skóruje, kopal před touchdownem */
    public static function strany(): array
    {
        return [
            'domácí skórují, kopali hosté' => [TeamSide::HOME, TeamSide::AWAY],
            'hosté skórují, kopali domácí' => [TeamSide::AWAY, TeamSide::HOME],
        ];
    }

    #[DataProvider('strany')]
    public function testSkorujiciKopeARozestavujePrvni(TeamSide $skoruje, TeamSide $kopalPred): void
    {
        $r = new ActionResolver(new FixedDiceRoller(array_fill(0, 200, 4)));
        $flow = $r->getGameFlowResolver();
        $s = self::touchdown($skoruje, $kopalPred);
        self::assertSame($skoruje, $flow->checkTouchdown($s), 'fixtura: touchdown');

        $s = $flow->resolvePostTouchdown($flow->resolveTouchdown($s, $skoruje)['state'], $skoruje)['state'];

        self::assertSame(GamePhase::SETUP, $s->getPhase());
        self::assertSame($skoruje, $s->getKickingTeam());
        self::assertSame($skoruje, $s->getActiveTeam(), 'kopající se rozestavuje první (ř. 314)');

        $s = $r->resolve($s, ActionType::AUTO_SETUP, [])->getNewState();
        $s = $r->resolve($s, ActionType::END_SETUP, [])->getNewState();
        self::assertSame(GamePhase::PLAY, $s->getPhase());
        self::assertSame($skoruje->opponent(), $s->getActiveTeam(), 'na tahu je přijímající = ten, kdo inkasoval');
    }
}
