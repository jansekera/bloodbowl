<?php

declare(strict_types=1);

namespace App\Tests\Engine;

use App\Engine\BallResolver;
use App\Engine\InjuryResolver;
use App\Engine\KickoffResolver;
use App\Engine\SeededDiceRoller;
use App\Engine\ScatterCalculator;
use App\Engine\TacklezoneCalculator;
use App\Enum\SkillName;
use App\Enum\TeamSide;
use PHPUnit\Framework\TestCase;

/**
 * ⭐⭐ PHP31: VYBER POLE, KAM SE KOPE.
 *
 * ⛔ Do 14.09.2026 se kopalo na JEDNO natvrdo zadane pole. Tenhle test je
 *   zaroven POZITIVNI KONTROLA k tvrzeni "vyber neco dela": kdyby
 *   `chooseKickTarget()` vracelo porad totez, spadne.
 */
final class KickTargetChoiceTest extends TestCase
{
    private function resolver(): KickoffResolver
    {
        $tz = new TacklezoneCalculator();
        $dice = new SeededDiceRoller(20261001);

        return new KickoffResolver($dice, new ScatterCalculator(), new BallResolver($dice, $tz, new ScatterCalculator()), new InjuryResolver(), new TacklezoneCalculator());
    }

    /**
     * @param list<int> $ma  pohyb hracu prijimajiciho tymu
     */
    private function stav(bool $kopajiciMaKick, array $ma, TeamSide $prijima): \App\DTO\GameState
    {
        $b = (new GameStateBuilder())->withActiveTeam($prijima);
        $kopajici = $prijima->opponent();

        // Kopajici tym: jeden hrac, volitelne s Kick. Musi stat MIMO siroky
        // pas (y 4..10) a MIMO lajnu (x 12 pro HOME, 13 pro AWAY).
        $b->addPlayer(
            $kopajici,
            $kopajici === TeamSide::HOME ? 10 : 15,
            7,
            skills: $kopajiciMaKick ? [SkillName::Kick] : [],
            id: 1,
        );

        $i = 100;
        foreach ($ma as $m) {
            $b->addPlayer($prijima, $prijima === TeamSide::HOME ? 4 : 21, 7, movement: $m, id: $i++);
        }

        return $b->build()->withKickingTeam($kopajici);
    }

    public function testBezKickJeJedinaBezpecnaVolbaAProtoSeNemeni(): void
    {
        // Rozptyl az 6 poli => v pulce sirokе 13 poli zbyva JEDINE pole,
        // ze ktereho mic nemuze odskakat ani z hriste, ani za pulici caru.
        $r = $this->resolver();

        $pomaly = $r->chooseKickTarget($this->stav(false, [4, 4, 4], TeamSide::HOME), TeamSide::HOME);
        $rychly = $r->chooseKickTarget($this->stav(false, [8, 8, 8], TeamSide::HOME), TeamSide::HOME);

        self::assertSame(6, $pomaly->getX(), 'bez Kick existuje jen x=6');
        self::assertSame(6, $rychly->getX(), 'bez Kick se rychlosti nic nemeni -- neni z ceho vybirat');
        self::assertSame(7, $pomaly->getY());
    }

    public function testSKickemSeProtiPomalemuKopeHloubejiNezProtiRychlemu(): void
    {
        $r = $this->resolver();

        // HOME prijima => jeho pulka je x 0..12, jeho koncova zona je x=0.
        // "Hluboko" je tedy MALE x, "kratko" (k lajne) velke x.
        $protiPomalemu = $r->chooseKickTarget($this->stav(true, [4, 4, 4], TeamSide::HOME), TeamSide::HOME);
        $protiRychlemu = $r->chooseKickTarget($this->stav(true, [8, 8, 8], TeamSide::HOME), TeamSide::HOME);

        self::assertSame(5, $protiPomalemu->getX(), 'proti pomalemu se kope hluboko (P407c: 5 od zadní lajny)');
        self::assertSame(7, $protiRychlemu->getX(), 'proti rychlemu kratko k lajne (P407c: 5 od poloviny, jako C++)');
        self::assertNotSame(
            $protiPomalemu->getX(),
            $protiRychlemu->getX(),
            'POZITIVNI KONTROLA: kdyby vyber nic nedelal, byla by tahle dve cisla stejna',
        );
    }

    public function testTotezZeStranyAWAYJenZrcadlove(): void
    {
        $r = $this->resolver();

        // AWAY prijima => pulka x 13..25, koncova zona x=25 => hluboko je VELKE x.
        $protiPomalemu = $r->chooseKickTarget($this->stav(true, [4, 4, 4], TeamSide::AWAY), TeamSide::AWAY);
        $protiRychlemu = $r->chooseKickTarget($this->stav(true, [8, 8, 8], TeamSide::AWAY), TeamSide::AWAY);

        self::assertSame(20, $protiPomalemu->getX(), 'proti pomalemu hluboko = k jejich koncove zone (P407c)');
        self::assertSame(18, $protiRychlemu->getX(), 'proti rychlemu kratko k lajne (P407c)');
    }

    public function testZadnyCilNedovoliTouchbackPriNejhorsimRozptyluPoryvuAOdrazu(): void
    {
        // ⛔ Tvrda podminka z pravidel (r. 280-282): mic nesmi odskakat
        //   z hriste ani do pulky kopajiciho tymu.
        $r = $this->resolver();

        foreach ([[false, 6], [true, 5]] as [$maKick, $rozptyl]) {   // P407c: s Kick 3 rozptyl + 1 poryv + 1 odraz
            foreach ([TeamSide::HOME, TeamSide::AWAY] as $prijima) {
                foreach ([[4, 4, 4], [8, 8, 8]] as $ma) {
                    $cil = $r->chooseKickTarget($this->stav($maKick, $ma, $prijima), $prijima);
                    [$lo, $hi] = $prijima === TeamSide::HOME ? [0, 12] : [13, 25];

                    self::assertGreaterThanOrEqual($lo + $rozptyl, $cil->getX());
                    self::assertLessThanOrEqual($hi - $rozptyl, $cil->getX());
                    self::assertGreaterThanOrEqual($rozptyl, $cil->getY());
                    self::assertLessThanOrEqual(14 - $rozptyl, $cil->getY());
                }
            }
        }
    }
}
