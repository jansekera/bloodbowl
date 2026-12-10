<?php

declare(strict_types=1);

namespace App\Tests\Engine;

use App\DTO\GameState;
use App\DTO\TeamStateDTO;
use App\Engine\ActionResolver;
use App\Engine\BallResolver;
use App\Engine\FixedDiceRoller;
use App\Engine\InjuryResolver;
use App\Engine\KickoffResolver;
use App\Engine\ScatterCalculator;
use App\Engine\TacklezoneCalculator;
use App\Enum\ActionType;
use App\Enum\GamePhase;
use App\Enum\TeamSide;
use App\ValueObject\Position;
use PHPUnit\Framework\Attributes\DataProvider;
use PHPUnit\Framework\TestCase;

/**
 * P353 (10. 12. 2026): ukazatel kol (`turnNumber`) = kola, která tým v poločase začal (ř. 406-409: posouvá se „at the
 * start of each and every one of his turns“). Poločas končí, „when both coaches have had eight turns each“ (ř. 1034).
 * Dřív začínaly oba týmy na 1 a kopající si přičetl už při svém prvním kole ⇒ odehrál jen 7 kol. Riot (ř. 1284-1296)
 * hýbe ukazateli OBOU týmů; dřív jen přijímajícího a bez D6. Vzor C++ (`game_simulator.cpp`, `kickoff_handler.cpp`).
 */
final class KolaPolocasuTest extends TestCase
{
    /** Příprava obou týmů (11 hráčů, automaticky), kopou hosté. */
    private static function priprava(): GameState
    {
        $b = (new GameStateBuilder())->withPhase(GamePhase::SETUP)->withActiveTeam(TeamSide::AWAY);
        for ($i = 0; $i < 11; $i++) {
            $b = $b->addOffPitchPlayer(TeamSide::HOME)->addOffPitchPlayer(TeamSide::AWAY);
        }

        return $b->build();
    }

    private static function resolver(): ActionResolver
    {
        return new ActionResolver(new FixedDiceRoller(array_fill(0, 400, 4)));
    }

    public function testPolocasMaOsmKolKazdyTym(): void
    {
        $r = self::resolver();
        $s = $r->resolve(self::priprava(), ActionType::AUTO_SETUP, [])->getNewState();
        $s = $r->resolve($s, ActionType::END_SETUP, [])->getNewState();
        self::assertSame(GamePhase::PLAY, $s->getPhase(), 'fixtura: výkop proběhl');
        self::assertSame([1, 0], [$s->getHomeTeam()->getTurnNumber(), $s->getAwayTeam()->getTurnNumber()], 'výkopem začalo 1. kolo přijímajících');

        $kola = ['home' => 0, 'away' => 0];
        for ($i = 0; $i < 30 && $s->getPhase() === GamePhase::PLAY; $i++) {
            $kola[$s->getActiveTeam()->value]++;
            $s = $r->resolve($s, ActionType::END_TURN, [])->getNewState();
        }

        self::assertSame(GamePhase::HALF_TIME, $s->getPhase());
        self::assertSame(['home' => 8, 'away' => 8], $kola);
    }

    /** Výkop začíná kolo přijímajících: ukazatel +1 a příznaky kola (blitz, přihrávka …) z kola před touchdownem pryč. */
    public function testVykopZacinaKoloPrijimajicich(): void
    {
        $s = self::priprava();
        $s = $s->withHomeTeam($s->getHomeTeam()->withTurnNumber(3)->withBlitzUsed()->withPassUsed());
        $r = self::resolver();
        $s = $r->resolve($s, ActionType::AUTO_SETUP, [])->getNewState();
        $s = $r->resolve($s, ActionType::END_SETUP, [])->getNewState();

        $domaci = $s->getHomeTeam();
        self::assertSame(4, $domaci->getTurnNumber());
        self::assertFalse($domaci->isBlitzUsedThisTurn());
        self::assertFalse($domaci->isPassUsedThisTurn());
    }

    public function testNovyPolocasZacinaNaNule(): void
    {
        $s = (new GameStateBuilder())->build();
        $s = $s->withHomeTeam($s->getHomeTeam()->withTurnNumber(8))->withAwayTeam($s->getAwayTeam()->withTurnNumber(8));

        $po = self::resolver()->getGameFlowResolver()->resolveHalfTime($s)['state'];

        self::assertSame([0, 0], [$po->getHomeTeam()->getTurnNumber(), $po->getAwayTeam()->getTurnNumber()]);
    }

    /**
     * Riot (ř. 1284-1296). Přijímající (HOME) má výkopem připsané kolo ⇒ ukazatel = začatá kola − 1.
     *
     * @return array<string, array{int, int, list<int>, int, int}> přijímající, kopající, kostky, přijímající po, kopající po
     */
    public static function riot(): array
    {
        return [
            'přijímající ještě nehrál ⇒ obě vpřed' => [1, 0, [1, 2], 2, 1],
            'přijímající na 7. kole ⇒ obě zpět' => [8, 7, [1, 2], 7, 6],
            'jinak D6 3 ⇒ obě vpřed' => [4, 3, [1, 2, 3], 5, 4],
            'jinak D6 4 ⇒ obě zpět' => [4, 3, [1, 2, 4], 3, 2],
        ];
    }

    /** @param list<int> $kostky */
    #[DataProvider('riot')]
    public function testRiotHybeObemaUkazateli(int $prijimajici, int $kopajici, array $kostky, int $prijimajiciPo, int $kopajiciPo): void
    {
        $s = (new GameStateBuilder())->build();
        $s = $s->withHomeTeam($s->getHomeTeam()->withTurnNumber($prijimajici))->withAwayTeam($s->getAwayTeam()->withTurnNumber($kopajici));
        $dice = new FixedDiceRoller($kostky);
        $scatter = new ScatterCalculator();
        $vykop = new KickoffResolver($dice, $scatter, new BallResolver($dice, new TacklezoneCalculator(), $scatter), new InjuryResolver(), new TacklezoneCalculator());

        $po = $vykop->resolveKickoffTable($s, TeamSide::HOME, new Position(6, 7))['state'];

        self::assertSame([$prijimajiciPo, $kopajiciPo], [$po->getHomeTeam()->getTurnNumber(), $po->getAwayTeam()->getTurnNumber()]);
    }

    /** Ukazatel nejde pod nulu: kopající, který ještě nehrál, při „zpět“ zůstane na 0. */
    public function testRiotKopajicihoPodNuluNestahne(): void
    {
        $s = (new GameStateBuilder())->build();
        $s = $s->withHomeTeam($s->getHomeTeam()->withTurnNumber(4))->withAwayTeam(TeamStateDTO::create(2, 'Away', 'Orc', TeamSide::AWAY, 3));
        $dice = new FixedDiceRoller([1, 2, 6]);
        $scatter = new ScatterCalculator();
        $vykop = new KickoffResolver($dice, $scatter, new BallResolver($dice, new TacklezoneCalculator(), $scatter), new InjuryResolver(), new TacklezoneCalculator());

        $po = $vykop->resolveKickoffTable($s, TeamSide::HOME, new Position(6, 7))['state'];

        self::assertSame([3, 0], [$po->getHomeTeam()->getTurnNumber(), $po->getAwayTeam()->getTurnNumber()]);
    }
}
