<?php

declare(strict_types=1);

namespace App\Tests\Engine;

use App\DTO\GameState;
use App\Engine\RulesEngine;
use App\Enum\ActionType;
use App\Enum\GamePhase;
use App\Enum\PlayerState;
use App\Enum\TeamSide;
use PHPUnit\Framework\TestCase;

/**
 * P339 (mutační testy RulesEngine 10. 12. 2026): konec rozestavení (`END_SETUP`) podle `rules_bb2016.txt` ř. 306-319:
 * 11 hráčů (nebo kolik jich tým v rezervách má), nejvýš 2 v každém křídle (y 0-3 a 11-14), aspoň 3 na čáře
 * (HOME x 12, AWAY x 13). Ř. 257-259: kdo 3 na čáru nedá, staví jich tam „as many … as possible“.
 */
final class KonecRozestaveniTest extends TestCase
{
    /**
     * Rozestavení strany: `$naCare` hráčů na čáře (y 5, 6, 7, …), zbytek o pole za ní (y 4…), `$krajNahore` /
     * `$krajDole` z nich do křídel (y 0, 1, 2 / 14, 13, 12).
     *
     * @return list<array{int, int}>
     */
    private static function pole(TeamSide $strana, int $hracu, int $naCare, int $krajNahore = 0, int $krajDole = 0): array
    {
        $cara = $strana === TeamSide::HOME ? 12 : 13;
        $za = $strana === TeamSide::HOME ? 10 : 15;
        $pole = [];
        for ($i = 0; $i < $krajNahore; $i++) {
            $pole[] = [$za - 1, $i];
        }
        for ($i = 0; $i < $krajDole; $i++) {
            $pole[] = [$za - 1, 14 - $i];
        }
        for ($i = 0; count($pole) < $hracu && $i < $naCare; $i++) {
            $pole[] = [$cara, 5 + $i];
        }
        for ($i = 0; count($pole) < $hracu; $i++) {
            $pole[] = [$za, 4 + $i];
        }

        return $pole;
    }

    /** @param list<array{int, int}> $pole */
    private static function stav(TeamSide $strana, array $pole, int $rezerv = 0): GameState
    {
        $b = (new GameStateBuilder())->withPhase(GamePhase::SETUP)->withActiveTeam($strana);
        foreach ($pole as [$x, $y]) {
            $b = $b->addPlayer($strana, $x, $y);
        }
        for ($i = 0; $i < $rezerv; $i++) {
            $b = $b->addOffPitchPlayer($strana);
        }

        return $b->build();
    }

    /** @return list<string> */
    private function konec(GameState $s): array
    {
        return (PravidlaHry::nove())->validate($s, ActionType::END_SETUP, []);
    }

    public function testPlatneRozestaveniObouStran(): void
    {
        self::assertSame([], $this->konec(self::stav(TeamSide::HOME, self::pole(TeamSide::HOME, 11, 3, 2, 2))));
        self::assertSame([], $this->konec(self::stav(TeamSide::AWAY, self::pole(TeamSide::AWAY, 11, 3, 2, 2))));
    }

    public function testMeneNezJedenactKdyzJsouVRezervach(): void
    {
        self::assertSame(
            ['Need at least 11 players on the pitch (have 10)'],
            $this->konec(self::stav(TeamSide::HOME, self::pole(TeamSide::HOME, 10, 3), rezerv: 1)),
        );
    }

    /** Hráč, který zkolaboval v horku (ř. 1477-1481), ani zraněný (KO) se do „kolik jich tým má“ nepočítá. */
    public function testZkolabovanyAKoSeNepocitaji(): void
    {
        $s = self::stav(TeamSide::HOME, self::pole(TeamSide::HOME, 9, 3), rezerv: 2);
        $rezervy = array_values(array_filter($s->getTeamPlayers(TeamSide::HOME), static fn($p): bool => $p->getPosition() === null));
        $s = $s->withPlayer($rezervy[0]->withOutNextSetup(true))->withPlayer($rezervy[1]->withState(PlayerState::KO));

        self::assertSame([], $this->konec($s));
    }

    /** Zkolabovaný hráč první v soupisce: počítání pokračuje dalšími (rezerva za ním se počítá). */
    public function testZkolabovanyPrvniNezastaviPocitaniDalsich(): void
    {
        $b = (new GameStateBuilder())->withPhase(GamePhase::SETUP)->withActiveTeam(TeamSide::HOME)
            ->addOffPitchPlayer(TeamSide::HOME, id: 1);
        foreach (self::pole(TeamSide::HOME, 10, 3) as $i => [$x, $y]) {
            $b = $b->addPlayer(TeamSide::HOME, $x, $y, id: 10 + $i);
        }
        $s = $b->addOffPitchPlayer(TeamSide::HOME, id: 30)->build();
        $s = $s->withPlayer($s->requirePlayer(1)->withOutNextSetup(true));

        self::assertSame(['Need at least 11 players on the pitch (have 10)'], $this->konec($s));
    }

    public function testViceNezJedenact(): void
    {
        self::assertSame(
            ['Cannot have more than 11 players on the pitch (have 12)'],
            $this->konec(self::stav(TeamSide::HOME, self::pole(TeamSide::HOME, 12, 3))),
        );
    }

    public function testNaCareAsponTri(): void
    {
        self::assertSame(
            ['Need at least 3 players on Line of Scrimmage (have 2)'],
            $this->konec(self::stav(TeamSide::HOME, self::pole(TeamSide::HOME, 11, 2))),
        );
        self::assertSame(
            ['Need at least 3 players on Line of Scrimmage (have 2)'],
            $this->konec(self::stav(TeamSide::AWAY, self::pole(TeamSide::AWAY, 11, 2))),
        );
    }

    /**
     * OPRAVA 10. 12. 2026 (ř. 257-259 „placing as many players on the line of scrimmage as possible“): tým se třemi
     * nebo méně hráči je musí postavit VŠECHNY na čáru (uživatel 10. 12. ověřil v textu pravidel) — a to stačí.
     */
    public function testMaloHracuNaCaruKolikJde(): void
    {
        self::assertSame([], $this->konec(self::stav(TeamSide::HOME, self::pole(TeamSide::HOME, 3, 3))));
        self::assertSame(
            ['Need at least 3 players on Line of Scrimmage (have 2)'],
            $this->konec(self::stav(TeamSide::HOME, self::pole(TeamSide::HOME, 3, 2))),
            'se třemi hráči stojí na čáře všichni tři',
        );
        self::assertSame([], $this->konec(self::stav(TeamSide::HOME, self::pole(TeamSide::HOME, 2, 2))));
        self::assertSame(
            ['Need at least 2 players on Line of Scrimmage (have 1)'],
            $this->konec(self::stav(TeamSide::HOME, self::pole(TeamSide::HOME, 2, 1))),
        );
    }

    public function testKridlaNejvysDva(): void
    {
        self::assertSame(
            ['Maximum 2 players in each wide zone (have 3 in top)'],
            $this->konec(self::stav(TeamSide::HOME, self::pole(TeamSide::HOME, 11, 3, 3, 0))),
        );
        self::assertSame(
            ['Maximum 2 players in each wide zone (have 3 in bottom)'],
            $this->konec(self::stav(TeamSide::HOME, self::pole(TeamSide::HOME, 11, 3, 0, 3))),
        );
    }

    /** Hranice křídel: y 3 a 11 jsou v křídle, y 4 a 10 ne. */
    public function testHraniceKridel(): void
    {
        $pole = self::pole(TeamSide::HOME, 11, 3);
        $s = self::stav(TeamSide::HOME, [...array_slice($pole, 0, 7), [9, 3], [9, 4], [9, 4 + 6], [9, 11]]);
        self::assertSame([], $this->konec($s), 'po jednom v křídle, y 4 a 10 mimo');

        $tri = self::stav(TeamSide::HOME, [...array_slice($pole, 0, 8), [8, 3], [9, 2], [9, 1]]);
        self::assertSame(['Maximum 2 players in each wide zone (have 3 in top)'], $this->konec($tri), 'y 3 je v křídle');

        $triDole = self::stav(TeamSide::HOME, [...array_slice($pole, 0, 8), [8, 11], [9, 12], [9, 13]]);
        self::assertSame(['Maximum 2 players in each wide zone (have 3 in bottom)'], $this->konec($triDole), 'y 11 je v křídle');
    }

    /** Víc chyb naráz: kouč vidí všechny. */
    public function testViceChybNaraz(): void
    {
        self::assertSame(
            ['Need at least 11 players on the pitch (have 10)', 'Need at least 3 players on Line of Scrimmage (have 2)'],
            $this->konec(self::stav(TeamSide::HOME, self::pole(TeamSide::HOME, 10, 2), rezerv: 1)),
        );
    }
}
