<?php

declare(strict_types=1);

namespace App\Tests\Engine;

use App\DTO\GameEvent;
use App\DTO\GameState;
use App\Engine\BallResolver;
use App\Engine\FixedDiceRoller;
use App\Engine\PassResolver;
use App\Engine\ScatterCalculator;
use App\Engine\TacklezoneCalculator;
use App\Enum\SkillName;
use App\Enum\TeamSide;
use App\ValueObject\Position;
use PHPUnit\Framework\TestCase;

/**
 * P362 (12. 12. 2026): Dump-Off (ř. 8093-8103) je rychlá přihrávka („make a Quick Pass“) a „the normal throwing rules
 * apply, except that neither team's turn ends“ ⇒ smí se zachytit (ř. 1761-1785), ale turnover nebývá. Dřív PHP
 * zachycení nezkoušelo a házelo na jakoukoli vzdálenost. Nosič domácích s Dump-Off na (5,5), AG 3.
 */
final class DumpOffPravidlaTest extends TestCase
{
    /**
     * @param list<int> $kostky
     * @return array{state: GameState, events: list<GameEvent>}
     */
    private static function dumpOff(GameState $s, Position $kam, array $kostky): array
    {
        $dice = new FixedDiceRoller($kostky);
        $tz = new TacklezoneCalculator();
        $r = PravidlaHry::prihravky($dice);

        return $r->resolveDumpOff($s, $s->requirePlayer(1), $kam, 11);
    }

    /**
     * @param list<GameEvent> $events
     * @return list<string>
     */
    private static function typy(array $events): array
    {
        return array_map(static fn(GameEvent $e): string => $e->getType(), $events);
    }

    private static function stav(int $cilX): GameState
    {
        return (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, agility: 3, skills: [SkillName::DumpOff], id: 1)
            ->addPlayer(TeamSide::HOME, $cilX, 5, agility: 3, id: 2)
            ->addPlayer(TeamSide::AWAY, 7, 5, agility: 3, id: 10)   // mezi nimi na pravítku
            ->addPlayer(TeamSide::AWAY, 4, 5, id: 11)                 // blokující
            ->withBallCarried(1)
            ->withActiveTeam(TeamSide::AWAY)
            ->build();
    }

    /** Zachycení se zkouší a povede (AG 3 −2 ⇒ 6+, hod 6): míč u hráče hostů, bez turnoveru a bez hodu na přesnost. */
    public function testZachyceniSePovede(): void
    {
        $r = self::dumpOff(self::stav(8), new Position(8, 5), [6]);

        self::assertSame(10, $r['state']->getBall()->getCarrierId());
        self::assertContains('interception', self::typy($r['events']));
        self::assertNotContains('turnover', self::typy($r['events']));
        self::assertNotContains('pass', self::typy($r['events']));
    }

    /** Nepovedené zachycení (hod 1): přihrávka pokračuje — přesná (4) a chycená (4). */
    public function testNepovedeneZachyceniPrihravkaPokracuje(): void
    {
        $r = self::dumpOff(self::stav(8), new Position(8, 5), [1, 4, 4]);

        self::assertContains('interception', self::typy($r['events']));
        self::assertSame(2, $r['state']->getBall()->getCarrierId());
    }

    /** Jen rychlá přihrávka: na 4+ pole (krátká) se Dump-Off nehází — míč zůstane nosiči, žádný hod. */
    public function testJenRychlaPrihravka(): void
    {
        $r = self::dumpOff(self::stav(10), new Position(10, 5), [6, 6, 6]);

        self::assertSame(1, $r['state']->getBall()->getCarrierId());
        self::assertSame(['dump_off'], self::typy($r['events']));
    }

    /**
     * Audit parity 19. 12. 2026 (nález 2): „the normal throwing rules apply“ (ř. 8097-8098) ⇒ nepřesný Dump-Off smí
     * přehodit skill Pass (ř. 8335-8337), jinak Pro (ř. 8378); týmový přehoz ne — házející tým není na tahu (ř. 929-933).
     * Dřív PHP hodilo jen jednou. Hod 2 nepřesný (AG 3, rychlá +1 ⇒ 3+), přehoz 4 přesný, chycení 4.
     */
    public function testPassPrehodiNepresnyDumpOff(): void
    {
        $s = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, agility: 3, skills: [SkillName::DumpOff, SkillName::Pass], id: 1)
            ->addPlayer(TeamSide::HOME, 7, 5, agility: 3, id: 2)
            ->addPlayer(TeamSide::AWAY, 4, 5, id: 11)
            ->withBallCarried(1)
            ->withActiveTeam(TeamSide::AWAY)
            ->build();
        $r = self::dumpOff($s, new Position(7, 5), [2, 4, 4, 4, 4, 4, 4, 4]);

        self::assertContains('reroll', self::typy($r['events']));
        self::assertSame(2, $r['state']->getBall()->getCarrierId());
    }
}
