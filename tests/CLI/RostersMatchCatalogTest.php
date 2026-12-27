<?php

declare(strict_types=1);

namespace App\Tests\CLI;

use App\Enum\TeamSide;
use App\Roster\Catalog;
use PHPUnit\Framework\Attributes\DataProvider;
use PHPUnit\Framework\TestCase;

require_once __DIR__ . '/../../cli/tv1500_rosters.php';

/**
 * CLI soupisky PHP (zápasy AI) proti katalogu pozic a proti C++. P351 (8.12.2026): soupiska Underworldu měla
 * „Trolla“, kterého pravidla neznají (ř. 9143: Warpstone Troll), a 4 Skaven Linemany při limitu 0-2 (ř. 9140).
 */
final class RostersMatchCatalogTest extends TestCase
{
    /** @return iterable<string, array{string, list<array{0: string, 1: int, 2: array{int, int, int, int}, 3: list<\App\Enum\SkillName>, 4?: string}>}> */
    public static function soupisky(): iterable
    {
        foreach (RACE_ROSTERS as $rasa => $radky) {
            yield "základní {$rasa}" => [$rasa, $radky];
        }
        foreach (TV1500_ROSTERS as $rasa => $radky) {
            yield "TV1500 {$rasa}" => [tv1500BaseRace($rasa), $radky];   // P421: Orc B = pozice a limity rasy Orc
        }
    }

    /**
     * @param list<array{0: string, 1: int, 2: array{int, int, int, int}, 3: list<\App\Enum\SkillName>, 4?: string}> $radky
     */
    #[DataProvider('soupisky')]
    public function testElevenPlayersOfExistingPositionsWithinTheirLimits(string $rasa, array $radky): void
    {
        $max = [];
        foreach (Catalog::POSITIONALS as $p) {
            if ($p[0] === $rasa) {
                $max[$p[1]] = $p[2];
            }
        }
        self::assertNotSame([], $max, "rasa {$rasa} v katalogu");
        $pocty = [];
        foreach ($radky as $r) {
            if (isset(Catalog::STAR_PLAYERS[$r[0]]) === true) {
                continue;
            }
            self::assertArrayHasKey($r[0], $max, "{$rasa}: pozice {$r[0]}");
            $pocty[$r[0]] = ($pocty[$r[0]] ?? 0) + $r[1];
        }
        foreach ($pocty as $pozice => $n) {
            self::assertLessThanOrEqual($max[$pozice], $n, "{$rasa}: {$pozice} 0-{$max[$pozice]}");
        }
        self::assertSame(11, array_sum(array_column($radky, 1)), "{$rasa}: jedenáctka");
    }

    /**
     * Hodnota JEDENÁCTKY TV1500 v PHP = táž jako v C++ (engine/src/roster.cpp). ⛔ P401 (22.12.2026): TV podle pravidel
     * (ř. 2288-2294) zahrnuje i lavičku — C++ `RosterCost.PlayersInTheMatchCarry…` ji od P401 počítá (2 náhradníci z řádku 0),
     * PHP lavičku nemá (P402) ⇒ tady jen 11 na hřišti + přehozy + lékárník + úplatky.
     */
    public function testTv1500TeamValuesEqualTheCppRosters(): void
    {
        // P397: + chaos; P400: + Sure Feet (dwarf, elf, ork, člověk, chaos); P400b: orc +40, human +40, goblin +60
        // P407d (23.12.2026): goblini Goblin +SS+SF+Kick (110) v jedenáctce místo Doom Divera (60) ⇒ +50
        // P407e (23.12.2026): + Kick jednomu hráči (+20) — v P407b do PHP nedotaženo a tady nepřepočítáno (hodnoty natvrdo).
        //   Hodnoty = C++ RosterCost (TV1500 vč. lavičky) − lavička 2× řádek 0 (goblini: Doom Diver 60 + goblin 80; P433
        //   27.12.2026: Wood Elf, Orc, Orc B, Human, Chaos — první náhradník je řádek `bench`, PHP hodnoty se nemění).
        $cpp = ['Dwarf' => 1580, 'Wood Elf' => 1550, 'Skaven' => 1560, 'Orc' => 1590, 'Human' => 1550, 'Goblin' => 1580, 'Chaos' => 1560,
            'Orc B' => 1590,   // P421: zkušební orkové B, TV stejná jako orkové
            // P423 (27.12.2026): + kuchař (ř. 2883-2885: hobiti 100, ostatní 300), C++ masterChefCost
            'Human B' => 1560,   // P421c: jedenáctka 1210 + lékárník 50 + kuchař 300, 0 přehozů (C++ 1700 vč. lavičky 2× Lineman +Block 140)
            'Halfling B' => 1640,   // P421b: jedenáctka 1250 + 4 přehozy 240 + lékárník 50 + kuchař 100 (C++ 1700 vč. lavičky 2× Halfling 60)
            // P421i (kouč 27.12.2026): jedenáctka + 3 přehozy po 70 + lékárník; C++ 1700 / 1710 vč. lavičky (2× řádek 0)
            'Underworld' => 1540,   // jedenáctka 1440 − lavička 2× Underworld Goblin +Foul Appearance+Side Step 160 = 1280
            'Chaos Pact' => 1570];   // jedenáctka 1450 − lavička 2× Marauder +Block 140 = 1310
        $php = [];
        foreach (array_keys($cpp) as $rasa) {
            $hraci = array_sum(array_map(static fn($p) => $p->getCost(), getTv1500RaceRoster(TeamSide::HOME, $rasa)));
            $tym = getTv1500TeamExtras($rasa);
            $reroll = null;
            $lekarnik = false;
            foreach (Catalog::RACES as [$r, $cena, $ma]) {
                if ($r === tv1500BaseRace($rasa)) {   // P421: zkušební varianta = ceník základní rasy
                    [$reroll, $lekarnik] = [$cena, $ma];
                }
            }
            self::assertNotNull($reroll);
            $kuchar = getTv1500MasterChef($rasa) === true ? (tv1500BaseRace($rasa) === 'Halfling' ? 100000 : 300000) : 0;   // P423
            $php[$rasa] = intdiv($hraci + $tym['rerolls'] * $reroll + ($lekarnik ? 50000 : 0) + $tym['bribes'] * 50000 + $kuchar, 1000);
        }
        self::assertSame($cpp, $php);
    }
}
