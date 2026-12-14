<?php

declare(strict_types=1);

namespace App\Tests\Engine;

use App\DTO\ActionResult;
use App\DTO\GameEvent;
use App\DTO\GameState;
use App\Engine\ActionResolver;
use App\Engine\FixedDiceRoller;
use App\Enum\ActionType;
use App\Enum\PlayerState;
use App\Enum\SkillName;
use App\Enum\TeamSide;
use App\ValueObject\Position;
use PHPUnit\Framework\TestCase;

/**
 * Diving Tackle podle ř. 8072-8085 (review 12. 12. 2026 L8 = N3; uživatel 14. 12. „3 přidej dotaz taky“):
 * - „The player MAY use this skill AFTER an opposing player attempts to dodge“ — volba po hodu: AI jen když −2 obrátí
 *   úspěch v neúspěch, kouče-člověka se zeptá;
 * - „Placed Prone in the square VACATED by the dodging player“ — v obou výsledcích úhybu, bez zbroje;
 * - „may be used on a re-rolled dodge if not declared for use on the first Dodge roll“.
 * Domácí AG 3 na (5,5) uhýbá na (4,5) bez zón: cíl 3+ (7−3−1), s Diving Tackle 5+. Hosté s Diving Tackle na (6,5).
 */
final class DivingTacklePravidlaTest extends TestCase
{
    /** @param list<SkillName> $skillyUhybajiciho */
    private static function stav(array $skillyUhybajiciho = [], ?int $micNese = null): GameState
    {
        $b = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, agility: 3, skills: $skillyUhybajiciho, id: 1)
            ->addPlayer(TeamSide::AWAY, 6, 5, skills: [SkillName::DivingTackle], id: 2);

        return ($micNese === null ? $b->withBallOffPitch() : $b->withBallCarried($micNese))->build();
    }

    /**
     * @param list<int> $kostky
     * @param list<TeamSide> $lide
     */
    private static function krok(GameState $s, array $kostky, array $lide = []): ActionResult
    {
        $r = new ActionResolver(new FixedDiceRoller([...$kostky, ...array_fill(0, 6, 1)]));   // zbytek: zbroj 1+1 drží
        $r->setHumanSides($lide);

        return $r->resolve($s, ActionType::MOVE, ['playerId' => 1, 'x' => 4, 'y' => 5]);
    }

    /**
     * @param list<GameEvent> $events
     * @return list<string>
     */
    private static function typy(array $events): array
    {
        return array_map(static fn(GameEvent $e): string => $e->getType(), $events);
    }

    /** Hod 4: bez skoku projde, se skokem ne ⇒ AI skočí; úhybající padá na (4,5), skokan leží na (5,5). */
    public function testAiSkociKdyzObratiUspech(): void
    {
        $r = self::krok(self::stav(), [4, 1, 1]);
        $s = $r->getNewState();

        self::assertTrue($r->isTurnover());
        self::assertEquals(new Position(4, 5), $s->requirePlayer(1)->requirePosition());
        self::assertEquals(new Position(5, 5), $s->requirePlayer(2)->requirePosition(), 'opuštěné pole');
        self::assertSame(PlayerState::PRONE, $s->requirePlayer(2)->getState());
        self::assertContains('diving_tackle', self::typy($r->getEvents()));
    }

    /** Hod 5 projde i se skokem ⇒ AI neskočí (dřív si skokan lehl po každém úspěšném úhybu). */
    public function testAiNeskaceKdyzUhybStejneProjde(): void
    {
        $r = self::krok(self::stav(), [5]);
        $s = $r->getNewState();

        self::assertFalse($r->isTurnover());
        self::assertEquals(new Position(6, 5), $s->requirePlayer(2)->requirePosition());
        self::assertSame(PlayerState::STANDING, $s->requirePlayer(2)->getState());
        self::assertNotContains('diving_tackle', self::typy($r->getEvents()));
    }

    /** Hod 2 selže i bez skoku ⇒ AI neskočí (dřív −2 platilo vždy, bez lehnutí). */
    public function testAiNeskaceKdyzUhybStejneSelze(): void
    {
        $r = self::krok(self::stav(), [2, 1, 1]);

        self::assertTrue($r->isTurnover());
        self::assertSame(PlayerState::STANDING, $r->getNewState()->requirePlayer(2)->getState());
        self::assertEquals(new Position(6, 5), $r->getNewState()->requirePlayer(2)->requirePosition());
    }

    /**
     * Skok vyhlášený na první hod platí i na přehoz (Dodge): 4 ⇒ skok, přehoz 4 < 5 ⇒ pád. Bez skoku na první hod by
     * přehoz 4 prošel.
     */
    public function testSkokPlatiIProPrehoz(): void
    {
        $r = self::krok(self::stav([SkillName::Dodge]), [4, 4, 1, 1]);

        self::assertTrue($r->isTurnover());
        self::assertEquals(new Position(5, 5), $r->getNewState()->requirePlayer(2)->requirePosition());
    }

    /** Skok vyhlášený na první hod, přehoz 5 projde: úhyb se povedl, skokan přesto leží v opuštěném poli. */
    public function testPoUspesnemPrehozuSkokanLeziVOpustenemPoli(): void
    {
        $r = self::krok(self::stav([SkillName::Dodge]), [4, 5]);
        $s = $r->getNewState();

        self::assertFalse($r->isTurnover());
        self::assertEquals(new Position(4, 5), $s->requirePlayer(1)->requirePosition());
        self::assertEquals(new Position(5, 5), $s->requirePlayer(2)->requirePosition());
        self::assertSame(PlayerState::PRONE, $s->requirePlayer(2)->getState());
    }

    /** První hod 2 selže sám, skok nevyhlášen; přehoz 4 by prošel ⇒ skok až na přehoz (ř. 8082-8083). */
    public function testSkokAzNaPrehoz(): void
    {
        $r = self::krok(self::stav([SkillName::Dodge]), [2, 4, 1, 1]);

        self::assertTrue($r->isTurnover());
        self::assertEquals(new Position(5, 5), $r->getNewState()->requirePlayer(2)->requirePosition());
    }

    /** Skokan s míčem si lehne ⇒ míč se odrazí z opuštěného pole (D8 1 = sever ⇒ (5,4)). */
    public function testSkokanSMicemHoPusti(): void
    {
        $r = self::krok(self::stav(micNese: 2), [4, 1, 1, 1]);
        $s = $r->getNewState();

        self::assertNull($s->getBall()->getCarrierId());
        self::assertContains('ball_bounce', self::typy($r->getEvents()));
        self::assertEquals(new Position(5, 4), $s->getBall()->getPosition());
    }

    /** Kouč-člověk (hosté) dostane otázku jen v hodu, který skok obrátí; „ne“ ⇒ úhyb projde, nikdo si nelehne. */
    public function testKoucDostaneOtazku(): void
    {
        $q = self::krok(self::stav(), [4, 1, 1], [TeamSide::AWAY])->getNewState();
        $otazka = $q->getPendingVolba();

        self::assertNotNull($otazka);
        self::assertSame('diving_tackle', $otazka->getDruh());
        self::assertSame([['playerId' => 2]], $otazka->getOptions());
        self::assertSame(['playerId' => 2], $otazka->getSuggested());
        self::assertTrue($otazka->smiOdmitnout());

        $r = new ActionResolver(new FixedDiceRoller([4, 1, 1]));
        $r->setHumanSides([TeamSide::AWAY]);
        $ne = $r->resolve(GameState::fromArray($q->toArray()), ActionType::RESOLVE_VOLBA, ['use' => false]);
        self::assertFalse($ne->isTurnover());
        self::assertSame(PlayerState::STANDING, $ne->getNewState()->requirePlayer(2)->getState());

        $ano = $r->resolve(GameState::fromArray($q->toArray()), ActionType::RESOLVE_VOLBA, ['use' => true, 'playerId' => 2]);
        self::assertTrue($ano->isTurnover());
        self::assertEquals(new Position(5, 5), $ano->getNewState()->requirePlayer(2)->requirePosition());
    }

    /** Hod, který skok neobrátí ⇒ kouče se neptá. */
    public function testKoucSeNeptaZbytecne(): void
    {
        self::assertNull(self::krok(self::stav(), [5], [TeamSide::AWAY])->getNewState()->getPendingVolba());
    }

    /** Ze dvou skokanů smí jen jeden (ř. 8079-8081): kouč volí kterého. */
    public function testZeDvouSkokanuJedenNaVyber(): void
    {
        $s = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, agility: 3, id: 1)
            ->addPlayer(TeamSide::AWAY, 6, 5, skills: [SkillName::DivingTackle], id: 2)
            ->addPlayer(TeamSide::AWAY, 6, 6, skills: [SkillName::DivingTackle], id: 3)
            ->withBallOffPitch()
            ->build();
        $otazka = self::krok($s, [4], [TeamSide::AWAY])->getNewState()->getPendingVolba();   // (4,5) bez zón: 3+, se skokem 5+

        self::assertNotNull($otazka);
        self::assertEqualsCanonicalizing([['playerId' => 2], ['playerId' => 3]], $otazka->getOptions());
    }

    /** Shadowing nenásleduje do pole, kam si lehl skokan (dřív by se tam postavil na ležícího). */
    public function testStinNejdeNaPoleSkokana(): void
    {
        $s = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, agility: 3, skills: [SkillName::Dodge], id: 1)
            ->addPlayer(TeamSide::AWAY, 6, 5, skills: [SkillName::DivingTackle], id: 2)
            ->addPlayer(TeamSide::AWAY, 6, 4, skills: [SkillName::Shadowing], id: 3)
            ->withBallOffPitch()
            ->build();
        $r = self::krok($s, [4, 6, 1, 1]);   // 4 ⇒ skok; přehoz 6 projde; stín 1+1 by následoval

        self::assertEquals(new Position(5, 5), $r->getNewState()->requirePlayer(2)->requirePosition());
        self::assertEquals(new Position(6, 4), $r->getNewState()->requirePlayer(3)->requirePosition());
    }
}
