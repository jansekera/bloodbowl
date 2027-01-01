<?php

declare(strict_types=1);

namespace App\Tests\Engine;

use App\DTO\ActionResult;
use App\DTO\GameEvent;
use App\DTO\GameState;
use App\Engine\ActionResolver;
use App\Engine\BallResolver;
use App\Engine\FixedDiceRoller;
use App\Engine\PassResolver;
use App\Engine\ScatterCalculator;
use App\Engine\TacklezoneCalculator;
use App\Enum\ActionType;
use App\Enum\SkillName;
use App\Enum\TeamSide;
use App\ValueObject\Position;
use PHPUnit\Framework\Attributes\DataProvider;
use PHPUnit\Framework\TestCase;

/**
 * P339 (mutační testy PassResolver P1, 12. 12. 2026): průběh přihrávky — konec akce házeče, přehoz na hranici cíle,
 * záznamy (Safe Throw, Hail Mary), pás pravítka u zachycení a výběr zachycujícího. Házeč AG 3 na (5,5).
 */
final class PrihravkaPrubehTest extends TestCase
{
    /** @param list<int> $kostky */
    private static function prihraj(GameState $s, int $x, int $y, array $kostky): ActionResult
    {
        return (new ActionResolver(new FixedDiceRoller($kostky)))->resolve($s, ActionType::PASS, ['playerId' => 1, 'targetX' => $x, 'targetY' => $y]);
    }

    /** @return list<GameEvent> */
    private static function udalosti(ActionResult $r, string $typ): array
    {
        return array_values(array_filter($r->getEvents(), static fn(GameEvent $e): bool => $e->getType() === $typ));
    }

    /** Přihrávkou akce házeče končí (ř. 744-747: „after he has completed the move he may throw“) — ani se dál nepohne. */
    public function testPoPrihravceHazecSkoncilAkciIPohyb(): void
    {
        $s = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, agility: 3, id: 1)
            ->addPlayer(TeamSide::HOME, 7, 5, agility: 3, id: 2)
            ->withBallCarried(1)
            ->build();

        $h = self::prihraj($s, 7, 5, [4, 4])->getNewState()->requirePlayer(1);

        self::assertTrue($h->hasActed());
        self::assertTrue($h->hasMoved());
    }

    /**
     * Animosity (ř. 7796-7808): na 1 hráč míč jiné rase nedá a „no more movement is allowed for the current player, so
     * the current Action ends“ — míč zůstane u něj, akce i pohyb skončily, turnover to není.
     */
    public function testAnimozitaNaJednickuMicZustaneAAkceKonci(): void
    {
        $s = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, agility: 3, skills: [SkillName::Animosity], raceName: 'Goblin', id: 1)
            ->addPlayer(TeamSide::HOME, 7, 5, agility: 3, raceName: 'Orc', id: 2)
            ->withBallCarried(1)
            ->withNoRerolls()   // P427a: s týmovým přehozem by AI 1 přehodila (AnimosityTest R1–R5)
            ->build();

        $r = self::prihraj($s, 7, 5, [1]);
        $h = $r->getNewState()->requirePlayer(1);

        self::assertFalse($r->isTurnover());
        self::assertSame(1, $r->getNewState()->getBall()->getCarrierId());
        self::assertTrue($h->hasActed());
        self::assertTrue($h->hasMoved());
    }

    /**
     * Přehoz (Pass, ř. 8335-8337) hodí přesně cíl (3+ u rychlé přihrávky AG 3) ⇒ přesná: míč na cílové pole bez
     * rozptylu a záznam druhého hodu „accurate“.
     */
    public function testPrehozNaHraniciCileJePresny(): void
    {
        $s = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, agility: 3, skills: [SkillName::Pass], id: 1)
            ->addPlayer(TeamSide::HOME, 7, 5, agility: 3, id: 2)
            ->withBallCarried(1)
            ->build();

        $r = self::prihraj($s, 7, 5, [2, 3, 4]);   // 2 nepřesná · přehoz 3 · chycení 4
        $hody = self::udalosti($r, 'pass');

        self::assertCount(2, $hody);
        self::assertSame(['roll' => 3, 'result' => 'accurate'], array_intersect_key($hody[1]->getData(), ['roll' => 0, 'result' => 0]));
        self::assertSame(2, $r->getNewState()->getBall()->getCarrierId());
    }

    /** Safe Throw (ř. 8440-8443): fumble po modifikátorech (bomba −2, hod 2) hráč podrží — záznam „saved“. */
    public function testSafeThrowZaznamPodrzel(): void
    {
        $s = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 2, 7, agility: 3, skills: [SkillName::SafeThrow], id: 1)
            ->addPlayer(TeamSide::HOME, 14, 7, agility: 3, id: 2)
            ->withBallCarried(1)
            ->build();

        $r = self::prihraj($s, 14, 7, [2]);
        $st = self::udalosti($r, 'safe_throw');

        self::assertFalse($r->isTurnover());
        self::assertCount(1, $st);
        self::assertTrue($st[0]->getData()['saved']);
    }

    /** Hail Mary (ř. 8162-8171): „on a roll of 1 … fumbles … on a roll of 2-6 the player may make the pass“ ⇒ záznam 2+. */
    public function testHailMaryZaznamPotrebujeDvojku(): void
    {
        $s = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 3, 7, skills: [SkillName::HailMaryPass], id: 1)
            ->addPlayer(TeamSide::HOME, 23, 7, id: 2)
            ->withBallCarried(1)
            ->build();

        foreach ([[1, 'fumble'], [2, 'inaccurate']] as [$hod, $vysledek]) {
            $r = self::prihraj($s, 23, 7, [$hod, 3, 3, 3, 3, 3, 3, 3]);
            $d = self::udalosti($r, 'pass')[0]->getData();
            self::assertSame(['range' => 'hail_mary', 'target' => 2, 'result' => $vysledek], array_intersect_key($d, ['range' => 0, 'target' => 0, 'result' => 0]), "hod {$hod}");
        }
    }

    // --- zachycení: pás pravítka (ř. 1761-1771) a kdo zkusí ---

    private function resolver(): PassResolver
    {
        $dice = new FixedDiceRoller([]);
        $tz = new TacklezoneCalculator();

        return PravidlaHry::prihravky($dice);
    }

    /**
     * Pravítko (5,5)→(10,8) má šířku jednoho pole: střed (8,8) je od čáry ~1,03 pole ⇒ zachycuje; (9,6) ~1,2 pole ⇒
     * ne. Hranice jako C++ distSqToSegment4 (čtverec vzdálenosti ×4, dělení dolů, ≤ 4).
     *
     * @return array<string, array{int, int, bool}>
     */
    public static function pasPravitka(): array
    {
        return ['(8,8) v pásu' => [8, 8, true], '(9,6) mimo pás' => [9, 6, false]];
    }

    #[DataProvider('pasPravitka')]
    public function testPasPravitka(int $x, int $y, bool $zachycuje): void
    {
        $s = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, id: 1)
            ->addPlayer(TeamSide::HOME, 10, 8, id: 2)
            ->addPlayer(TeamSide::AWAY, $x, $y, id: 10)
            ->withBallCarried(1)
            ->build();

        $z = $this->resolver()->najdiZachycujiciho($s, $s->requirePlayer(1), new Position(5, 5), new Position(10, 8));

        self::assertSame($zachycuje ? 10 : null, $z?->getId());
    }

    /**
     * Zkusí jen jeden — s nejlepší šancí, při shodě s Catch, pak nižší id (uživatel 15. 9., parita s C++). Hráči
     * [x, y, AG, Catch, id] na pravítku (5,5)→(11,5).
     *
     * @return array<string, array{list<array{int, int, int, bool, int}>, int}>
     */
    public static function kdoZachycuje(): array
    {
        return [
            'shoda šance: Catch před nižším id' => [[[8, 4, 3, false, 13], [8, 6, 3, true, 14]], 14],
            'lepší šance před Catch' => [[[8, 4, 3, true, 13], [8, 6, 4, false, 14]], 14],
            'shoda i Catch: nižší id' => [[[8, 4, 3, true, 14], [8, 6, 3, true, 13]], 13],
        ];
    }

    /** @param list<array{int, int, int, bool, int}> $hraci */
    #[DataProvider('kdoZachycuje')]
    public function testKdoZachycuje(array $hraci, int $kdo): void
    {
        $b = (new GameStateBuilder())->addPlayer(TeamSide::HOME, 5, 5, id: 1)->addPlayer(TeamSide::HOME, 11, 5, id: 2)->withBallCarried(1);
        foreach ($hraci as [$x, $y, $ag, $catch, $id]) {
            $b = $b->addPlayer(TeamSide::AWAY, $x, $y, agility: $ag, skills: $catch ? [SkillName::Catch] : [], id: $id);
        }
        $s = $b->build();

        self::assertSame($kdo, $this->resolver()->najdiZachycujiciho($s, $s->requirePlayer(1), new Position(5, 5), new Position(11, 5))?->getId());
    }
    /**
     * Zachycovat smí jen stojící hráč s rukama mimo cílové pole (ř. 1761-1771): ležící (8,5) na pravítku nezachytává;
     * soupeř stojící NA cílovém poli (11,5) nezachytává — není blíž k házeči než délka přihrávky, míč na něj dopadá. Pozitivní kontrola: stojící (8,5) ano.
     */
    public function testLeziciANaCiliNezachycuji(): void
    {
        $lezi = (new GameStateBuilder())->addPlayer(TeamSide::HOME, 5, 5, id: 1)
            ->addPronePlayer(TeamSide::AWAY, 8, 5, id: 10)->addPlayer(TeamSide::AWAY, 11, 5, id: 11)->withBallCarried(1)->build();
        $stoji = (new GameStateBuilder())->addPlayer(TeamSide::HOME, 5, 5, id: 1)
            ->addPlayer(TeamSide::AWAY, 8, 5, id: 10)->addPlayer(TeamSide::AWAY, 11, 5, id: 11)->withBallCarried(1)->build();

        self::assertNull($this->resolver()->najdiZachycujiciho($lezi, $lezi->requirePlayer(1), new Position(5, 5), new Position(11, 5)));
        self::assertSame(10, $this->resolver()->najdiZachycujiciho($stoji, $stoji->requirePlayer(1), new Position(5, 5), new Position(11, 5))?->getId());
    }

    /** Povedené zachycení je turnover (ř. 1781-1785) — i v záznamu partie. */
    public function testZachyceniJeTurnoverIVZaznamu(): void
    {
        $s = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, agility: 3, id: 1)
            ->addPlayer(TeamSide::HOME, 11, 5, agility: 3, id: 2)
            ->addPlayer(TeamSide::AWAY, 8, 5, agility: 3, id: 10)
            ->withBallCarried(1)
            ->build();

        $r = self::prihraj($s, 11, 5, [6]);

        self::assertTrue($r->isTurnover());
        self::assertCount(1, self::udalosti($r, 'turnover'));
        self::assertSame(10, $r->getNewState()->getBall()->getCarrierId());
    }
}
