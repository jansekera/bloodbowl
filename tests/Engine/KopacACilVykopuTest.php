<?php

declare(strict_types=1);

namespace App\Tests\Engine;

use App\DTO\GameState;
use App\Engine\BallResolver;
use App\Engine\FixedDiceRoller;
use App\Engine\InjuryResolver;
use App\Engine\KickoffResolver;
use App\Engine\ScatterCalculator;
use App\Engine\TacklezoneCalculator;
use App\Enum\SkillName;
use App\Enum\TeamSide;
use App\ValueObject\Position;
use PHPUnit\Framework\Attributes\DataProvider;
use PHPUnit\Framework\TestCase;

/**
 * P339 (mutační testy KickoffResolver K4, 12. 12. 2026): kdo smí použít Kick (ř. 8205-8210 „set up on the pitch …
 * may not be set up in either wide zone or on the line of scrimmage“) a co to dělá s cílem výkopu — se způsobilým
 * kopáčem rozptyl nejvýš 3 ⇒ cíl x 5 (hluboko) nebo 7 (krátko; P407c: okraj 5 = rozptyl + poryv + odraz, dřív 3 / 9), bez něj jediné bezpečné pole x 6 (ř. 8211-8213).
 * Kopají hosté (lajna x 13), přijímají domácí.
 */
final class KopacACilVykopuTest extends TestCase
{
    private function cil(GameState $s): Position
    {
        $dice = new FixedDiceRoller([]);
        $scatter = new ScatterCalculator();
        $tz = new TacklezoneCalculator();

        return (new KickoffResolver($dice, $scatter, new BallResolver($dice, $tz, $scatter), new InjuryResolver(), $tz))->chooseKickTarget($s, TeamSide::HOME);
    }

    /**
     * Kopáči hostů s Kick [x, y, stojí] v pořadí soupisky ⇒ x cíle proti pomalým domácím (MA 4: hluboko = x 5 od P407c, dřív 3).
     *
     * @return array<string, array{list<array{int, int, bool}>, int}>
     */
    public static function kopaci(): array
    {
        return [
            'mimo křídla a lajnu' => [[[16, 7, true]], 5],
            'křídlo (y 3) nesmí' => [[[16, 3, true]], 6],
            'křídlo (y 11) nesmí' => [[[16, 11, true]], 6],
            'kraj středu y 4 smí' => [[[16, 4, true]], 5],
            'lajna x 13 nesmí' => [[[13, 7, true]], 6],
            'hned za lajnou x 14 smí' => [[[14, 7, true]], 5],
            'ležící nesmí' => [[[16, 7, false]], 6],
            'první nesmí (křídlo), druhý smí' => [[[16, 2, true], [16, 7, true]], 5],
            'první nesmí (lajna), druhý smí' => [[[13, 7, true], [16, 7, true]], 5],
            'první nesmí (leží), druhý smí' => [[[16, 6, false], [16, 7, true]], 5],
        ];
    }

    /** @param list<array{int, int, bool}> $kopaci */
    #[DataProvider('kopaci')]
    public function testKdoSmiPouzitKick(array $kopaci, int $x): void
    {
        $b = (new GameStateBuilder())->addPlayer(TeamSide::HOME, 4, 7, movement: 4, id: 1);
        foreach ($kopaci as $i => [$kx, $ky, $stoji]) {
            $b = $stoji
                ? $b->addPlayer(TeamSide::AWAY, $kx, $ky, skills: [SkillName::Kick], id: 10 + $i)
                : $b->addPronePlayer(TeamSide::AWAY, $kx, $ky, skills: [SkillName::Kick], id: 10 + $i);
        }

        self::assertEquals(new Position($x, 7), $this->cil($b->build()->withKickingTeam(TeamSide::AWAY)));
    }

    /** Práh rychlého týmu (průměr MA ≥ 6,0 ⇒ krátko k lajně, x 7 od P407c): přesně 6,0 už je rychlý, 5,5 ještě ne. */
    public function testPrahRychlehoTymu(): void
    {
        $b = (new GameStateBuilder())->addPlayer(TeamSide::AWAY, 16, 7, skills: [SkillName::Kick], id: 10);
        $sest = (clone $b)->addPlayer(TeamSide::HOME, 4, 7, movement: 5, id: 1)->addPlayer(TeamSide::HOME, 4, 9, movement: 7, id: 2);
        $petapul = $b->addPlayer(TeamSide::HOME, 4, 7, movement: 5, id: 1)->addPlayer(TeamSide::HOME, 4, 9, movement: 6, id: 2);

        self::assertSame(7, $this->cil($sest->build()->withKickingTeam(TeamSide::AWAY))->getX(), 'MA 6,0 ⇒ rychlý');
        self::assertSame(5, $this->cil($petapul->build()->withKickingTeam(TeamSide::AWAY))->getX(), 'MA 5,5 ⇒ pomalý');
    }
}
