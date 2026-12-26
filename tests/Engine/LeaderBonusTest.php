<?php

declare(strict_types=1);

namespace App\Tests\Engine;

use App\DTO\GameEvent;
use App\DTO\GameState;
use App\DTO\TeamStateDTO;
use App\Engine\FixedDiceRoller;
use App\Engine\GameFlowResolver;
use App\Enum\PlayerState;
use App\Enum\SkillName;
use App\Enum\TeamSide;
use PHPUnit\Framework\TestCase;

/**
 * Leader (`rules_bb2016.txt` ř. 8259-8262): „A team with one or more players with the Leader skill may take a single
 * Leader Re-roll counter and add it to their team re-rolls at the start of the game and at half time“ — jeden přehoz
 * na tým; o poločase se přehozy napřed vrací na výchozí úroveň (ř. 941-943), Leader se tedy nesčítá s tím z 1. poločasu.
 * Zraněný a vyloučený hráč s Leaderem se nepočítá (výklad enginu, pravidla to výslovně neříkají: za tým už nehraje).
 */
final class LeaderBonusTest extends TestCase
{
    private const array L = [SkillName::Leader];

    /**
     * @param list<list<SkillName>> $domaci
     * @param list<list<SkillName>> $hoste
     * @param array<int, PlayerState> $stavy id hráče ⇒ stav (domácí mají id od 1, hosté pokračují)
     */
    private static function stav(array $domaci, array $hoste, array $stavy = []): GameState
    {
        $b = new GameStateBuilder();
        $id = 1;
        foreach ($domaci as $i => $skills) {
            $b = $b->addPlayer(TeamSide::HOME, 3 + $i, 5, skills: $skills, id: $id++);
        }
        foreach ($hoste as $i => $skills) {
            $b = $b->addPlayer(TeamSide::AWAY, 15 + $i, 5, skills: $skills, id: $id++);
        }
        $state = $b->withHomeTeam(TeamStateDTO::create(1, 'H', 'Human', TeamSide::HOME, 3))
            ->withAwayTeam(TeamStateDTO::create(2, 'A', 'Human', TeamSide::AWAY, 3))
            ->withBallOffPitch()
            ->build();
        foreach ($stavy as $hrac => $stavHrace) {
            $state = $state->withPlayer($state->requirePlayer($hrac)->withState($stavHrace));
        }
        return $state;
    }

    /**
     * @param list<GameEvent> $events
     */
    private static function leader(GameState $state, array &$events = []): GameState
    {
        return (new GameFlowResolver(new FixedDiceRoller([])))->zacatekPolocasu($state, $events);   // bez kuchaře ⇒ jen Leader
    }

    /** @return array{int, int, int, int} běžné a Leader přehozy D, pak H */
    private static function prehozy(GameState $state): array
    {
        return [
            $state->getHomeTeam()->getRerolls(), $state->getHomeTeam()->getLeaderRerolls(),
            $state->getAwayTeam()->getRerolls(), $state->getAwayTeam()->getLeaderRerolls(),
        ];
    }

    public function testZranenyNeboVyloucenyJedinyLeaderPrehozNedava(): void
    {
        // OPRAVENO (LEADER-PHP2) — mrtvý Leader přehoz dával; mrtvý se na hřiště nevrátí a přehoz by nešel použít (ř. 8262-8266)
        foreach ([PlayerState::INJURED, PlayerState::DEAD, PlayerState::EJECTED] as $stavHrace) {
            $events = [];
            $state = self::leader(self::stav([self::L], [[]], [1 => $stavHrace]), $events);
            self::assertSame([3, 0, 3, 0], self::prehozy($state), $stavHrace->value);
            self::assertCount(0, $events, $stavHrace->value);
        }
    }

    public function testZranenyLeaderNevadiKdyzMaTymJinehoZdraveho(): void
    {
        $state = self::leader(self::stav([self::L, self::L], [[]], [1 => PlayerState::INJURED]));
        self::assertSame([3, 1, 3, 0], self::prehozy($state));
    }

    public function testKoLeaderPrehozDava(): void
    {
        $state = self::leader(self::stav([self::L], [[]], [1 => PlayerState::KO]));
        self::assertSame([3, 1, 3, 0], self::prehozy($state), 'použít půjde, až se vrátí na hřiště');
    }

    public function testObaTymySLeaderemMajiKazdyJedenNavic(): void
    {
        $events = [];
        $state = self::leader(self::stav([self::L], [self::L, self::L]), $events);
        self::assertSame([3, 1, 3, 1], self::prehozy($state));
        self::assertCount(2, $events);
    }

    public function testPolocasVraciVychoziPrehozyAPrida1LeaderNeSecteSe(): void
    {
        $state = self::leader(self::stav([self::L], [[]]));     // začátek zápasu: 3 + 1 Leader
        self::assertSame([3, 1, 3, 0], self::prehozy($state));
        $state = $state->withHomeTeam($state->getHomeTeam()->withRerolls(1)->withLeaderRerolls(0));   // v 1. poločase spotřebované

        $poPolocase = (new GameFlowResolver(new FixedDiceRoller(array_fill(0, 50, 3))))->resolveHalfTime($state)['state'];
        self::assertSame([3, 1, 3, 0], self::prehozy($poPolocase), 'výchozí 3 + 1 Leader');
        self::assertSame(3, $poPolocase->getHomeTeam()->getRerollsStart());
    }

    public function testNepouzityLeaderPrehozSeDoDruhehoPolocasuNeprenasi(): void
    {
        $state = self::leader(self::stav([self::L], [[]]));     // 3 + 1 Leader, nic nepoužito
        $poPolocase = (new GameFlowResolver(new FixedDiceRoller(array_fill(0, 50, 3))))->resolveHalfTime($state)['state'];
        self::assertSame([3, 1, 3, 0], self::prehozy($poPolocase), 'Leader 1, ne 2');
    }
}
