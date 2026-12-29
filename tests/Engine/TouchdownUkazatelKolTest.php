<?php

declare(strict_types=1);

namespace App\Tests\Engine;

use App\DTO\GameState;
use App\Engine\ActionResolver;
use App\Engine\FixedDiceRoller;
use App\Engine\GameFlowResolver;
use App\Enum\ActionType;
use App\Enum\GamePhase;
use App\Enum\TeamSide;
use PHPUnit\Framework\Attributes\DataProvider;
use PHPUnit\Framework\TestCase;

/**
 * P355 (10. 12. 2026): ukazatele kol při touchdownu mimo obvyklé „skóroval ve svém kole“ (převod C++). Ř. 997-1004
 * „Scoring in the opponent's turn … must move their Turn marker one space along the Turn track“; kolo, které nezačne,
 * se nepočítá (ř. 406-409: ukazatel se posouvá na začátku kola). Dřív PHP neposouval nic.
 */
final class TouchdownUkazatelKolTest extends TestCase
{
    private static function stav(int $domaci, int $hoste): GameState
    {
        $s = (new GameStateBuilder())->build();

        return $s->withHomeTeam($s->getHomeTeam()->withTurnNumber($domaci))->withAwayTeam($s->getAwayTeam()->withTurnNumber($hoste));
    }

    /** @return array<string, array{TeamSide, TeamSide, bool, bool, array{int, int}}> skóruje, na tahu, při výkopu, po turnoveru, ukazatele po */
    public static function pripady(): array
    {
        return [
            've svém kole: nic' => [TeamSide::HOME, TeamSide::HOME, false, false, [3, 2]],
            'v kole soupeře: skórující +1' => [TeamSide::AWAY, TeamSide::HOME, false, false, [3, 3]],
            've svém kole po turnoveru: soupeř −1' => [TeamSide::HOME, TeamSide::HOME, false, true, [3, 1]],
            'soupeř po turnoveru: nic (kolo mu připsal konec tahu)' => [TeamSide::AWAY, TeamSide::HOME, false, true, [3, 2]],
            'při výkopu: kopající +1, přijímající −1' => [TeamSide::AWAY, TeamSide::HOME, true, false, [2, 3]],
            'dopad po Blitz! turnoverem: kopající +1, přijímající −1' => [TeamSide::AWAY, TeamSide::AWAY, true, true, [2, 3]],
        ];
    }

    /** @param array{int, int} $po */
    #[DataProvider('pripady')]
    public function testUkazatelePriTouchdownu(TeamSide $skoruje, TeamSide $naTahu, bool $priVykopu, bool $poTurnoveru, array $po): void
    {
        $s = (new GameFlowResolver(new FixedDiceRoller([])))->ukazatelPriTouchdownu(self::stav(3, 2), $skoruje, $naTahu, $priVykopu, $poTurnoveru);

        self::assertSame($po, [$s->getHomeTeam()->getTurnNumber(), $s->getAwayTeam()->getTurnNumber()]);
    }

    /** Domácí na tahu (3. kolo) zatlačí nosiče hostů do domácí koncové zóny (x 0) ⇒ touchdown hostů v kole domácích. */
    public function testZatlaceniNosiceSouperDoZonyPosuneJehoUkazatel(): void
    {
        $s = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 2, 7, id: 1)
            ->addPlayer(TeamSide::AWAY, 1, 7, id: 2)
            ->addPlayer(TeamSide::HOME, 1, 6, id: 3)
            ->addPlayer(TeamSide::HOME, 1, 8, id: 4)
            ->withBallCarried(2)
            ->build();
        $s = $s->withHomeTeam($s->getHomeTeam()->withTurnNumber(3))->withAwayTeam($s->getAwayTeam()->withTurnNumber(2));
        $r = new ActionResolver(new FixedDiceRoller(array_fill(0, 40, 3)));   // Pushed; zbytek kostek pro další drive

        $po = $r->dohratAkci($s, ActionType::BLOCK, $r->resolve($s, ActionType::BLOCK, ['playerId' => 1, 'targetId' => 2, 'followUp' => false]));

        self::assertTrue($po['touchdown']);
        self::assertSame(TeamSide::AWAY, $po['skoruje']);
        self::assertSame(1, $po['state']->getAwayTeam()->getScore());
        self::assertSame([3, 3], [$po['state']->getHomeTeam()->getTurnNumber(), $po['state']->getAwayTeam()->getTurnNumber()]);
        self::assertSame(GamePhase::SETUP, $po['state']->getPhase());
    }

    /**
     * Domácí nosič (3. kolo) neuhne u koncové zóny a padne (turnover); míč odskočí spoluhráči v zóně, ten ho chytí ⇒
     * touchdown domácích. Konec tahu připsal hostům kolo, které nezačne (začnou až výkopem) ⇒ hosté zůstanou na 2.
     */
    public function testTouchdownPoTurnoveruNepriceteSouperoviKolo(): void
    {
        $s = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 23, 7, id: 1)
            ->addPlayer(TeamSide::HOME, 25, 7, id: 3)
            ->addPlayer(TeamSide::AWAY, 22, 6, id: 2)
            ->withBallCarried(1)
            ->withNoRerolls()
            ->build();
        $s = $s->withHomeTeam($s->getHomeTeam()->withTurnNumber(3))->withAwayTeam($s->getAwayTeam()->withTurnNumber(2));
        // úhyb 1 (pád) · brnění 1+1 · odraz D8 3 (východ) na (25,7) · chycení 6 · zbytek pro konec drivu
        $r = new ActionResolver(new FixedDiceRoller([1, 1, 1, 3, 6, ...array_fill(0, 40, 4)]));

        $tah = $r->resolve($s, ActionType::MOVE, ['playerId' => 1, 'x' => 24, 'y' => 7]);
        self::assertTrue($tah->isTurnover(), 'fixtura: pád = turnover');
        $po = $r->dohratAkci($s, ActionType::MOVE, $tah);

        self::assertTrue($po['touchdown']);
        self::assertSame(TeamSide::HOME, $po['skoruje']);
        self::assertSame(1, $po['state']->getHomeTeam()->getScore());
        self::assertSame([3, 2], [$po['state']->getHomeTeam()->getTurnNumber(), $po['state']->getAwayTeam()->getTurnNumber()]);
    }
}
