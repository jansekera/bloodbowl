<?php

declare(strict_types=1);

namespace App\Tests\Engine;

use App\DTO\GameEvent;
use App\DTO\GameState;
use App\DTO\TeamStateDTO;
use App\Engine\FixedDiceRoller;
use App\Engine\GameFlowResolver;
use App\Enum\SkillName;
use App\Enum\TeamSide;
use PHPUnit\Framework\TestCase;

/**
 * Halfling Master Chef (`rules_bb2016.txt` ř. 2883-2891): 3D6 na začátku každého poločasu, každá 4+ ⇒ +1 týmový přehoz
 * a soupeř −1 (jen pokud má co ztratit). Oba kuchaři (rozhodnutí uživatele 25. 12. 2026): `nový = start + vlastní −
 * min(soupeřovy, start)`, kostky hází napřed vykopávající tým poločasu. Leader až po kuchaři (ř. 8259-8262).
 *
 * D = domácí (HOME), H = hosté (AWAY). `GameStateBuilder`: 1. poločas vykopávají hosté (úvodní výkop AWAY),
 * 2. poločas tedy domácí (ř. 1015-1017). Tytéž vektory kostek jako C++ krok 1 (`engine/tests/test_game_simulator.cpp`).
 */
final class MasterChefTest extends TestCase
{
    private function stav(int $rrD, bool $kucharD, int $rrH, bool $kucharH, ?SkillName $dovednostD = null): GameState
    {
        return (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, skills: $dovednostD === null ? [] : [$dovednostD], id: 1)
            ->addPlayer(TeamSide::AWAY, 15, 5, id: 2)
            ->withHomeTeam(TeamStateDTO::create(1, 'Domácí', 'Human', TeamSide::HOME, $rrD, masterChef: $kucharD))
            ->withAwayTeam(TeamStateDTO::create(2, 'Hosté', 'Halfling', TeamSide::AWAY, $rrH, masterChef: $kucharH))
            ->withBallOffPitch()
            ->build();
    }

    /**
     * 1. poločas: `zacatekPolocasu` přímo.
     * @param list<int> $kostky
     * @return array{GameState, list<GameEvent>, FixedDiceRoller}
     */
    private function prvniPolocas(GameState $stav, array $kostky): array
    {
        $dice = new FixedDiceRoller($kostky);
        $udalosti = [];
        $novy = (new GameFlowResolver($dice))->zacatekPolocasu($stav, $udalosti);
        return [$novy, $udalosti, $dice];
    }

    /**
     * 2. poločas: celé `resolveHalfTime` (návrat přehozů → kuchař → Leader).
     * @param list<int> $kostky
     * @return array{GameState, list<GameEvent>, FixedDiceRoller}
     */
    private function druhyPolocas(GameState $stav, array $kostky): array
    {
        $dice = new FixedDiceRoller($kostky);
        $vysledek = (new GameFlowResolver($dice))->resolveHalfTime($stav);
        $kuchar = array_values(array_filter($vysledek['events'], static fn(GameEvent $e): bool => $e->getType() === 'master_chef'));
        return [$vysledek['state'], $kuchar, $dice];
    }

    /** @return array{int, int} přehozy D, H */
    private static function rr(GameState $s): array
    {
        return [$s->getHomeTeam()->getRerolls(), $s->getAwayTeam()->getRerolls()];
    }

    // 1
    public function testKucharZiskaASouperiBere(): void
    {
        [$s, $u, $dice] = $this->prvniPolocas($this->stav(3, true, 3, false), [4, 1, 6]);
        self::assertSame([5, 1], self::rr($s));
        self::assertCount(1, $u);
        self::assertSame('master_chef', $u[0]->getType());
        self::assertSame(['teamName' => 'Domácí', 'dice' => [4, 1, 6], 'gained' => 2, 'removed' => 2], $u[0]->getData());
        self::assertFalse($dice->hasRemainingRolls());
    }

    // 2
    public function testSouperBezPrehozuNejdePodNulu(): void
    {
        [$s, $u, $dice] = $this->prvniPolocas($this->stav(3, true, 0, false), [6, 6, 6]);
        self::assertSame([6, 0], self::rr($s));
        self::assertSame(0, $u[0]->getData()['removed']);
        self::assertFalse($dice->hasRemainingRolls());
    }

    // 3
    public function testSouperMaJenCast(): void
    {
        [$s, $u, $dice] = $this->prvniPolocas($this->stav(3, true, 1, false), [5, 5, 2]);
        self::assertSame([5, 0], self::rr($s));
        self::assertSame(1, $u[0]->getData()['removed']);
        self::assertFalse($dice->hasRemainingRolls());
    }

    // 3b — hranice „4 or more“ (ř. 2887): trojka není úspěch, čtyřka je
    public function testHraniceTriACtyri(): void
    {
        [$s, $u] = $this->prvniPolocas($this->stav(3, true, 3, false), [3, 3, 3]);
        self::assertSame([3, 3], self::rr($s));
        self::assertSame(0, $u[0]->getData()['gained']);

        [$s, $u, $dice] = $this->prvniPolocas($this->stav(3, true, 3, false), [3, 4, 3]);
        self::assertSame([4, 2], self::rr($s));
        self::assertSame(1, $u[0]->getData()['gained']);
        self::assertFalse($dice->hasRemainingRolls());
    }

    // 4 — oba kuchaři, 1. poločas: vykopávající hosté hází první (H {1,1,4}, pak D {4,4,4})
    public function testObaKuchariPrvniPolocasHazeVykopavajici(): void
    {
        [$s, $u, $dice] = $this->prvniPolocas($this->stav(0, true, 1, true), [1, 1, 4, 4, 4, 4]);
        self::assertSame([3, 1], self::rr($s));   // D 0+3−min(1,0)=3, H 1+1−min(3,1)=1
        self::assertSame(['Hosté', 'Domácí'], [$u[0]->getData()['teamName'], $u[1]->getData()['teamName']]);
        self::assertSame([1, 1, 4], $u[0]->getData()['dice']);
        self::assertFalse($dice->hasRemainingRolls());
    }

    // 4b — oba kuchaři, 2. poločas: vykopávají domácí, hází první (D {4,4,4}, pak H {1,1,4})
    public function testObaKuchariDruhyPolocasHazeVykopavajici(): void
    {
        [$s, $u, $dice] = $this->druhyPolocas($this->stav(0, true, 1, true), [4, 4, 4, 1, 1, 4]);
        self::assertSame([3, 1], self::rr($s));
        self::assertSame(['Domácí', 'Hosté'], [$u[0]->getData()['teamName'], $u[1]->getData()['teamName']]);
        self::assertSame([4, 4, 4], $u[0]->getData()['dice']);
        self::assertFalse($dice->hasRemainingRolls());
    }

    // 5 — 2. poločas: zisky z 1. poločasu propadly, odebrané se vrátily, nový hod nic
    public function testDruhyPolocasVraciNaStartANicNehodi(): void
    {
        $po1 = $this->stav(3, true, 3, false);
        $po1 = $po1->withHomeTeam($po1->getHomeTeam()->withRerolls(2))->withAwayTeam($po1->getAwayTeam()->withRerolls(1));
        [$s, , $dice] = $this->druhyPolocas($po1, [1, 1, 1]);
        self::assertSame([3, 3], self::rr($s));
        self::assertFalse($dice->hasRemainingRolls());
    }

    // 5b — kuchař hází až po návratu přehozů (hod před návratem by zisk i ztrátu smazal)
    public function testDruhyPolocasKucharPoNavratu(): void
    {
        $po1 = $this->stav(3, true, 3, false);
        $po1 = $po1->withHomeTeam($po1->getHomeTeam()->withRerolls(2))->withAwayTeam($po1->getAwayTeam()->withRerolls(1));
        [$s, , $dice] = $this->druhyPolocas($po1, [1, 1, 4]);
        self::assertSame([4, 2], self::rr($s));
        self::assertFalse($dice->hasRemainingRolls());
    }

    // 6 — po touchdownu (nový drive) kuchař nehází
    public function testPoTouchdownuKucharNehazi(): void
    {
        $stav = $this->stav(3, true, 3, true);
        $vysledek = (new GameFlowResolver(new FixedDiceRoller([])))->resolvePostTouchdown($stav, TeamSide::HOME);
        self::assertSame([3, 3], self::rr($vysledek['state']));
        self::assertSame([], array_filter($vysledek['events'], static fn(GameEvent $e): bool => $e->getType() === 'master_chef'));
    }

    // 7 — bez kuchaře se nehází nic (proud kostek her bez kuchaře beze změny)
    public function testBezKuchareZadneKostky(): void
    {
        [$s, $u, $dice] = $this->prvniPolocas($this->stav(3, false, 2, false), []);
        self::assertSame([3, 2], self::rr($s));
        self::assertSame([], $u);
        self::assertSame(0, $dice->getRollCount());

        [$s2, $u2, $dice2] = $this->druhyPolocas($this->stav(3, false, 2, false), []);
        self::assertSame([3, 2], self::rr($s2));
        self::assertSame([], $u2);
        self::assertSame(0, $dice2->getRollCount());
    }

    // 8 — PHP nemá cestu bez kostek (C++ `dice == nullptr`): kuchař bez kostek nesmí tiše nehodit
    public function testKucharBezKostekSpadne(): void
    {
        $this->expectException(\RuntimeException::class);
        $this->prvniPolocas($this->stav(3, true, 3, false), []);
    }

    // 10 — Leader až po kuchaři (ř. 8259-8262): D 1 RR + Leader, H kuchař {6,6,6}
    public function testLeaderAzPoKuchari(): void
    {
        [$s, , $dice] = $this->druhyPolocas($this->stav(1, false, 3, true, SkillName::Leader), [6, 6, 6]);
        self::assertSame([0, 6], self::rr($s));   // D: 1 − min(3,1) = 0; Leader přehoz zvlášť, kuchař ho nevezme
        self::assertSame(1, $s->getHomeTeam()->getLeaderRerolls());
        self::assertFalse($dice->hasRemainingRolls());
    }

    // 10b — totéž na začátku zápasu (ř. 8259-8262 „at the start of the game and at half time after any Master Chef
    //   rolls“): D 1 RR + Leader, H kuchař {6,6,6} ⇒ D 0 běžných + 1 Leader (Leader zvlášť, kuchař ho nebere)
    public function testLeaderAzPoKuchariNaZacatkuZapasu(): void
    {
        [$s, , $dice] = $this->prvniPolocas($this->stav(1, false, 3, true, SkillName::Leader), [6, 6, 6]);
        self::assertSame([0, 6], self::rr($s));
        self::assertSame(1, $s->getHomeTeam()->getLeaderRerolls());
        self::assertFalse($dice->hasRemainingRolls());
    }

    // 11 — JSON round-trip; uložená hra bez klíče = bez kuchaře
    public function testJsonRoundTrip(): void
    {
        $tym = TeamStateDTO::create(1, 'Domácí', 'Halfling', TeamSide::HOME, 4, masterChef: true);
        $json = json_decode((string) json_encode($tym->toArray()), true);
        self::assertIsArray($json);
        /** @var array<string, mixed> $json */
        self::assertTrue(TeamStateDTO::fromArray($json)->hasMasterChef());
        self::assertSame($tym->toArray(), TeamStateDTO::fromArray($json)->toArray());

        unset($json['masterChef']);
        self::assertFalse(TeamStateDTO::fromArray($json)->hasMasterChef());
        self::assertFalse(TeamStateDTO::create(2, 'Hosté', 'Orc', TeamSide::AWAY, 3)->hasMasterChef());
    }

    // odd. 7, vektor 1: A (D) 1 RR / 2 úspěchy × B (H) 2 RR / 3 úspěchy ⇒ A 2, B 3
    public function testVektorUzivatele1(): void
    {
        [$s, , $dice] = $this->prvniPolocas($this->stav(1, true, 2, true), [4, 5, 6, 4, 4, 1]);
        self::assertSame([2, 3], self::rr($s));
        self::assertFalse($dice->hasRemainingRolls());
    }

    // odd. 7, vektor 2: A (D) 2 RR / 2 úspěchy × B (H) 2 RR / 1 úspěch ⇒ A 3, B 1
    public function testVektorUzivatele2(): void
    {
        [$s, , $dice] = $this->prvniPolocas($this->stav(2, true, 2, true), [6, 1, 1, 5, 6, 2]);
        self::assertSame([3, 1], self::rr($s));
        self::assertFalse($dice->hasRemainingRolls());
    }
}
