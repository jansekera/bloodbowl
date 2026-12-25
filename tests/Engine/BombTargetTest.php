<?php

declare(strict_types=1);

namespace App\Tests\Engine;

use App\DTO\GameState;
use App\Engine\BombTarget;
use App\Engine\ThrowTarget;
use App\Enum\GamePhase;
use App\Enum\PlayerState;
use App\Enum\SkillName;
use App\Enum\TeamSide;
use App\Enum\Weather;
use App\ValueObject\Position;
use PHPUnit\Framework\TestCase;

/**
 * Bomba (`rules_bb2016.txt` ř. 7959-7972): chytá se jako míč, cílové pole srazí vždy, sousední na 4+. Cena výbuchu pro
 * AI (BombTarget::cena) a volba cíle. P339 (8.12.2026): testy na přeživší mutanty Infection.
 */
final class BombTargetTest extends TestCase
{
    private const float EPS = 1e-9;
    // P418i-1 parita: odhad C++ (BombTtmMacros.P418iEstimateEqualsThePhpNumbers) na týchž stavech
    /** C++ P418iEstimateEqualsThePhpNumbers: [ev, pTurnover] stavů p418iParita 0-6 (parita odhadu na 1e-9) */
    private const array CPP_PARITA = [
        [0.27487881978352874, 0.18534395429823133],
        [-2.3659396789792786, 0.56095073052737943],
        [0.54550782501487571, 0.21496674997021478],
        [0.16015755169273704, 0.1782071888778487],
        [0.1322066267199441, 0.25345037369926393],
        [-0.23163863100973198, 0.33703452888834595],
        [0.26399739583333343, 0.16666666666666666],
        [0.28004483999444918, 0.18215223523531521],
    ];

    /**
     * @param list<array{0: TeamSide, 1: int, 2: int, 3?: list<SkillName>, 4?: PlayerState, 5?: int}> $hraci [strana, x, y, skilly, stav, AG]
     */
    private static function stav(array $hraci): GameState
    {
        $b = (new GameStateBuilder())->withActiveTeam(TeamSide::HOME);
        $id = 1;
        foreach ($hraci as $h) {
            $b->addPlayer($h[0], $h[1], $h[2], agility: $h[5] ?? 3, skills: $h[3] ?? [], id: $id++);
        }
        $s = $b->withBallOffPitch()->build();
        $id = 1;
        foreach ($hraci as $h) {
            if (isset($h[4]) === true) {
                $s = $s->withPlayer($s->requirePlayer($id)->withState($h[4]));
            }
            $id++;
        }

        return $s;
    }

    private static function cena(GameState $s, int $x, int $y): float
    {
        return BombTarget::cena($s, new Position($x, $y), TeamSide::HOME)[0];
    }

    public function testTheTargetSquareCountsFullyAndAdjacentSquaresHalf(): void
    {
        // soupeř bez rukou (bombu nechytí) v cíli = 1, soupeř vedle = 0,5 (srazí jen na 4+)
        $s = self::stav([[TeamSide::AWAY, 5, 5, [SkillName::NoHands]], [TeamSide::AWAY, 6, 6, [SkillName::NoHands]]]);
        self::assertEqualsWithDelta(1.5, self::cena($s, 5, 5), self::EPS);
        self::assertEqualsWithDelta(0.5, self::cena($s, 6, 7), self::EPS, 'jen soupeř (6,6) sousedí — (5,5) je o dvě pole dál');
    }

    public function testAPlayerTwoSquaresAwayIsOutsideTheBlast(): void
    {
        $s = self::stav([
            [TeamSide::AWAY, 3, 5, [SkillName::NoHands]], [TeamSide::AWAY, 7, 5, [SkillName::NoHands]],
            [TeamSide::AWAY, 5, 3, [SkillName::NoHands]], [TeamSide::AWAY, 5, 7, [SkillName::NoHands]],
        ]);
        self::assertEqualsWithDelta(0.0, self::cena($s, 5, 5), self::EPS, 'výbuch zasáhne jen 3×3');
        foreach ([[4, 4], [4, 6], [6, 4], [6, 6]] as [$x, $y]) {
            $r = self::stav([[TeamSide::AWAY, $x, $y, [SkillName::NoHands]]]);
            self::assertEqualsWithDelta(0.5, self::cena($r, 5, 5), self::EPS, "pozitivní kontrola: roh ({$x},{$y}) v dosahu");
        }
    }

    public function testOwnPlayersCostAndAreReported(): void
    {
        $stred = self::stav([[TeamSide::HOME, 5, 5]]);
        self::assertSame([-2.0, true], BombTarget::cena($stred, new Position(5, 5), TeamSide::HOME), 'vlastní v cíli: turnover');
        $vedle = self::stav([[TeamSide::HOME, 6, 5]]);
        self::assertSame([-1.0, true], BombTarget::cena($vedle, new Position(5, 5), TeamSide::HOME));
        $nikdo = self::stav([[TeamSide::AWAY, 9, 9]]);
        self::assertSame([0.0, false], BombTarget::cena($nikdo, new Position(5, 5), TeamSide::HOME));
    }

    public function testAProneOpponentIsWorthLess(): void
    {
        // ležící: srážení už nic nebere, jen zranění — váha 0,3
        $s = self::stav([[TeamSide::AWAY, 6, 5, [], PlayerState::PRONE]]);
        self::assertEqualsWithDelta(0.15, self::cena($s, 5, 5), self::EPS);
    }

    public function testAnOpponentInTheTargetSquareCountsOnlyIfHeFailsToCatchIt(): void
    {
        // AG 3, přesná bomba: chytání 7 − 3 − 1 = 3+ ⇒ nechytí 2/6; s Catch přehazuje ⇒ (2/6)²
        $s = self::stav([[TeamSide::AWAY, 5, 5]]);
        self::assertEqualsWithDelta(2.0 / 6.0, self::cena($s, 5, 5), self::EPS);
        $c = self::stav([[TeamSide::AWAY, 5, 5, [SkillName::Catch]]]);
        self::assertEqualsWithDelta((2.0 / 6.0) ** 2, self::cena($c, 5, 5), self::EPS);
        $vedle = self::stav([[TeamSide::AWAY, 6, 5]]);
        self::assertEqualsWithDelta(0.5, self::cena($vedle, 5, 5), self::EPS, 'chytat smí jen v cílovém poli');
    }

    public function testTheBlastIsClippedAtThePitchEdge(): void
    {
        $roh = self::stav([[TeamSide::AWAY, 1, 1, [SkillName::NoHands]]]);
        self::assertEqualsWithDelta(0.5, self::cena($roh, 0, 0), self::EPS);
        $druhy = self::stav([[TeamSide::AWAY, 24, 13, [SkillName::NoHands]]]);
        self::assertEqualsWithDelta(0.5, self::cena($druhy, 25, 14), self::EPS);
    }

    public function testOnlyATeamThreatenedByTheBlastTriesToIntercept(): void
    {
        $cil = new Position(5, 5);
        self::assertTrue(BombTarget::zachytit(self::stav([[TeamSide::HOME, 6, 6]]), TeamSide::HOME, $cil), 'náš v dosahu výbuchu');
        self::assertFalse(BombTarget::zachytit(self::stav([[TeamSide::HOME, 7, 5]]), TeamSide::HOME, $cil), 'o dvě pole dál nic nehrozí');
        self::assertTrue(BombTarget::zachytit(self::stav([[TeamSide::HOME, 6, 5, [], PlayerState::PRONE]]), TeamSide::HOME, $cil), 'hrozí i ležícímu');
        self::assertFalse(BombTarget::zachytit(self::stav([[TeamSide::AWAY, 6, 6]]), TeamSide::HOME, $cil), 'soupeř nás netrápí');
    }

    public function testCatchingNeedsAStandingPlayerWithATackleZoneAndHands(): void
    {
        $s = self::stav([[TeamSide::AWAY, 5, 5], [TeamSide::AWAY, 7, 7, [SkillName::NoHands]], [TeamSide::AWAY, 9, 9, [], PlayerState::PRONE]]);
        self::assertTrue(BombTarget::mozeChytit($s->requirePlayer(1)));
        self::assertFalse(BombTarget::mozeChytit($s->requirePlayer(2)), 'No Hands');
        self::assertFalse(BombTarget::mozeChytit($s->requirePlayer(3)), 'ležící');
        self::assertFalse(BombTarget::mozeChytit($s->requirePlayer(1)->withLostTacklezones(true)), 'bez zóny (Bone Head…)');
    }

    public function testTheAiPicksASquareThatHitsBothOpponentsButNotItsOwnPlayer(): void
    {
        // házeč (5,7); soupeři (9,6) a (9,8); náš (11,7) — cíl (9,7) nebo (8,7) zasáhne oba soupeře, našeho ne
        $s = self::stav([[TeamSide::HOME, 5, 7], [TeamSide::AWAY, 9, 6, [SkillName::NoHands]], [TeamSide::AWAY, 9, 8, [SkillName::NoHands]], [TeamSide::HOME, 11, 7]]);
        $v = BombTarget::vyber($s, $s->requirePlayer(1), false);
        self::assertNotNull($v);
        self::assertEqualsWithDelta(1.0, $v['cena'], self::EPS, 'oba soupeři vedle cíle (0,5 + 0,5)');
        self::assertTrue($v['pos']->equals(new Position(9, 7)) || $v['pos']->equals(new Position(8, 7)), 'cíl mezi soupeři');
        self::assertFalse($v['hailMary']);
        foreach ([[9, 6], [9, 8]] as [$x, $y]) {
            self::assertLessThanOrEqual(1, $v['pos']->distanceTo(new Position($x, $y)));
        }
        self::assertGreaterThan(1, $v['pos']->distanceTo(new Position(11, 7)), 'našeho nezasáhne');
    }

    public function testWithoutAWorthwhileTargetTheAiDoesNotThrow(): void
    {
        $s = self::stav([[TeamSide::HOME, 5, 7], [TeamSide::AWAY, 9, 7, [], PlayerState::PRONE]]);
        self::assertNull(BombTarget::vyber($s, $s->requirePlayer(1), false), 'ležící soupeř vedle cíle (0,15–0,3) nestojí za bombu');
    }

    public function testACaughtBombMustBeThrownAndGoesFarthestFromOwnPlayers(): void
    {
        // jen naši hráči: každé pole bez našich má cenu 0 ⇒ při shodě nejdál od našich
        $s = self::stav([[TeamSide::HOME, 5, 7], [TeamSide::HOME, 1, 1]]);
        $v = BombTarget::vyber($s, $s->requirePlayer(1), true);
        self::assertNotNull($v);
        self::assertEqualsWithDelta(0.0, $v['cena'], self::EPS);
        // nejdál = největší vzdálenost k nejbližšímu našemu mezi poli, kam se smí hodit
        $nasi = [new Position(5, 7), new Position(1, 1)];
        $k = static fn(Position $c): int => min($c->distanceTo($nasi[0]), $c->distanceTo($nasi[1]));
        $max = 0;
        for ($x = 0; $x < Position::PITCH_WIDTH; $x++) {
            for ($y = 0; $y < Position::PITCH_HEIGHT; $y++) {
                $c = new Position($x, $y);
                if ($c->equals($nasi[0]) === false && ThrowTarget::posud($s, $s->requirePlayer(1), $nasi[0], $c)['chyba'] === null) {
                    $max = max($max, $k($c));
                }
            }
        }
        self::assertGreaterThan(3, $max, 'pozitivní kontrola: hod má kam utéct');
        self::assertSame($max, $k($v['pos']), 'při shodě ceny nejdál od našich');
    }

    public function testP418iSharedCacheKeepsInterceptionPerThrower(): void
    {
        // P418i-1e (kontrola 5, mutace P23): mezipaměť zachycení podle [házeč, cíl] — dva naši házejí na (10,7) se
        // sdílenou $m: zachycující (8,7) stojí jen v cestě hodu z (5,7), ne z (10,3) ⇒ druhý odhad jako čerstvý
        $s = self::stav([[TeamSide::HOME, 5, 7, [SkillName::Bombardier]], [TeamSide::HOME, 10, 3, [SkillName::Bombardier]],
            [TeamSide::AWAY, 8, 7], [TeamSide::AWAY, 10, 8, [SkillName::NoHands]]]);
        $cil = new Position(10, 7);
        $m = null;
        $prvni = BombTarget::odhad($s, $s->requirePlayer(1), $cil, $m);
        $cerstvy = BombTarget::odhad($s, $s->requirePlayer(2), $cil);
        self::assertGreaterThan(0.0, $prvni['pZachyceni'], 'pozitivní kontrola: z (5,7) zachycuje (8,7)');
        self::assertSame(0.0, $cerstvy['pZachyceni'], 'pozitivní kontrola: z (10,3) nikdo v cestě');
        self::assertSame($cerstvy, BombTarget::odhad($s, $s->requirePlayer(2), $cil, $m));
    }

    public function testP418iSharedCacheKeepsInterceptionPerTarget(): void
    {
        // P418i-1f (kontrola 5b, mutace P27-P29 klíče `zach`): po hodu z (5,7) na (10,7) se zachycením (8,7) se sdílenou
        // $m cíle lišící se jen v y (10,12), jen v x (3,7) a hod druhého házeče (id 2) na (10,6), jehož aditivní klíč
        // id + 15x + y by kolidoval s prvním hodem — každý odhad jako čerstvý (bez zachycení)
        $s = self::stav([[TeamSide::HOME, 5, 7, [SkillName::Bombardier]], [TeamSide::HOME, 10, 3, [SkillName::Bombardier]],
            [TeamSide::AWAY, 8, 7], [TeamSide::AWAY, 10, 8, [SkillName::NoHands]]]);
        $m = null;
        self::assertGreaterThan(0.0, BombTarget::odhad($s, $s->requirePlayer(1), new Position(10, 7), $m)['pZachyceni'], 'pozitivní kontrola');
        foreach ([[1, 10, 12], [1, 3, 7], [2, 10, 6]] as [$id, $x, $y]) {
            $cerstvy = BombTarget::odhad($s, $s->requirePlayer($id), new Position($x, $y));
            self::assertSame(0.0, $cerstvy['pZachyceni'], "pozitivní kontrola $id → ($x,$y): nikdo v cestě");
            self::assertSame($cerstvy, BombTarget::odhad($s, $s->requirePlayer($id), new Position($x, $y), $m), "$id → ($x,$y)");
        }
    }

    public function testP418iSharedCacheKeepsInterceptionWhenAxesSwap(): void
    {
        // P418i-1g (kontrola 5c, mutace P33 — záměna os v klíči `zach`): z (10,7) na (18,7) se zachycením (14,7), pak se
        // sdílenou $m na (3,8) bez nikoho v cestě; 15y + x je u obou 123 (15x + y 277 a 53) ⇒ druhý odhad jako čerstvý
        $s = self::stav([[TeamSide::HOME, 10, 7, [SkillName::Bombardier]], [TeamSide::AWAY, 14, 7],
            [TeamSide::AWAY, 18, 8, [SkillName::NoHands]]]);
        $m = null;
        self::assertGreaterThan(0.0, BombTarget::odhad($s, $s->requirePlayer(1), new Position(18, 7), $m)['pZachyceni'], 'pozitivní kontrola');
        $cerstvy = BombTarget::odhad($s, $s->requirePlayer(1), new Position(3, 8));
        self::assertSame(0.0, $cerstvy['pZachyceni'], 'pozitivní kontrola: na (3,8) nikdo v cestě');
        self::assertSame($cerstvy, BombTarget::odhad($s, $s->requirePlayer(1), new Position(3, 8), $m));
    }

    public function testP418iCaughtBombDistanceCountsBothAxes(): void
    {
        // P418i-1d (mutace PD9): dvě pole s cenou 1, k (10,7) má náš na (12,7) 2 pole, k (10,11) 4 (jen po ose y) ⇒ (10,11)
        $s = self::stav([[TeamSide::HOME, 5, 7], [TeamSide::AWAY, 10, 7, [SkillName::NoHands]],
            [TeamSide::AWAY, 10, 11, [SkillName::NoHands]], [TeamSide::HOME, 12, 7]]);
        self::assertEqualsWithDelta(self::cena($s, 10, 7), self::cena($s, 10, 11), self::EPS, 'shoda ceny');
        $v = BombTarget::vyber($s, $s->requirePlayer(1), true);
        self::assertNotNull($v);
        self::assertTrue($v['pos']->equals(new Position(10, 11)), (string) $v['pos']);
    }

    public function testP418iCatchChanceIsPerPlayer(): void
    {
        // P418i-1d (mutace PD7): vyber si pamatuje šanci nechycení podle hráče — dva soupeři s jinou AG
        $s = self::stav([[TeamSide::HOME, 5, 7], [TeamSide::AWAY, 8, 3, [], PlayerState::STANDING, 4], [TeamSide::AWAY, 8, 11, [], PlayerState::STANDING, 1]]);
        self::assertGreaterThan(0.5, self::cena($s, 8, 11), 'pozitivní kontrola: neobratný v cíli > soused');
        $v = BombTarget::vyber($s, $s->requirePlayer(1), true);
        self::assertNotNull($v);
        self::assertTrue($v['pos']->equals(new Position(8, 11)), (string) $v['pos']);
        self::assertSame(self::cena($s, 8, 11), $v['cena']);
    }

    public function testACaughtBombPrefersTheHigherValueOverDistance(): void
    {
        // soupeř bez rukou hned vedle našich (cena 1 v cíli, vlastní 0) vs. prázdná pole daleko (0)
        $s = self::stav([[TeamSide::HOME, 5, 7], [TeamSide::AWAY, 8, 7, [SkillName::NoHands]]]);
        $v = BombTarget::vyber($s, $s->requirePlayer(1), true);
        self::assertNotNull($v);
        self::assertTrue($v['pos']->equals(new Position(8, 7)));
        self::assertEqualsWithDelta(1.0, $v['cena'], self::EPS);
    }

    public function testDivingCatchMakesAnAccurateBombEasierToCatch(): void
    {
        // r. 8063-8065: +1 k chytání přesné přihrávky na hráčovo pole ⇒ AG 3: 7 − 3 − 1 − 1 = 2+ ⇒ nechytí 1/6
        $s = self::stav([[TeamSide::AWAY, 5, 5, [SkillName::DivingCatch]]]);
        self::assertEqualsWithDelta(1.0 / 6.0, self::cena($s, 5, 5), self::EPS);
    }

    public function testOwnPlayerDoesNotHideTheRestOfHisColumn(): void
    {
        // náš (4,4) a soupeř (4,5) ve stejném sloupci výbuchu: −1 + 0,5
        $s = self::stav([[TeamSide::HOME, 4, 4], [TeamSide::AWAY, 4, 5, [SkillName::NoHands]]]);
        self::assertSame([-0.5, true], BombTarget::cena($s, new Position(5, 5), TeamSide::HOME));
    }

    public function testPlayersOffThePitchAreIgnored(): void
    {
        $s = self::stav([[TeamSide::HOME, 5, 7], [TeamSide::AWAY, 9, 7, [SkillName::NoHands]], [TeamSide::AWAY, 9, 8, [SkillName::NoHands]], [TeamSide::AWAY, 3, 3]]);
        $s = $s->withPlayer($s->requirePlayer(4)->withPosition(null)->withState(PlayerState::OFF_PITCH));
        $v = BombTarget::vyber($s, $s->requirePlayer(1), false);
        self::assertNotNull($v);
        self::assertGreaterThanOrEqual(1.0, $v['cena']);
    }

    /**
     * Házeč s Hail Mary Pass na (3,7); shluk soupeřů bez rukou (22,7) a (22,8) je mimo pravítko (r. 8164-8168: Hail
     * Mary jen přes skill, rozptyl 3×). Pole s cenou ≥ 1: (21,7), (21,8), (23,7), (23,8).
     *
     * @param list<array{0: TeamSide, 1: int, 2: int, 3?: list<SkillName>, 4?: PlayerState, 5?: int}> $navic
     */
    private static function hailMary(array $navic): GameState
    {
        return self::stav([
            [TeamSide::HOME, 3, 7, [SkillName::HailMaryPass]],
            [TeamSide::AWAY, 22, 7, [SkillName::NoHands]], [TeamSide::AWAY, 22, 8, [SkillName::NoHands]],
            ...$navic,
        ]);
    }

    public function testTheRulerGoesBeforeHailMaryEvenForALowerValue(): void
    {
        // pravítko: dva soupeři vedle (8,7) = 1,0; Hail Mary na (22,7) by dal 2,0 (bez rukou v cíli + dva vedle), ale rozptyl 3× ⇒ až potom
        $s = self::hailMary([[TeamSide::AWAY, 22, 6, [SkillName::NoHands]], [TeamSide::AWAY, 8, 6, [SkillName::NoHands]], [TeamSide::AWAY, 8, 8, [SkillName::NoHands]]]);
        $v = BombTarget::vyber($s, $s->requirePlayer(1), false);
        self::assertNotNull($v);
        self::assertFalse($v['hailMary']);
        self::assertEqualsWithDelta(1.0, $v['cena'], self::EPS);
        $bez = self::hailMary([[TeamSide::AWAY, 22, 6, [SkillName::NoHands]]]);
        $hm = BombTarget::vyber($bez, $bez->requirePlayer(1), false);
        self::assertNotNull($hm, 'pozitivní kontrola: bez cíle na pravítku hodí Hail Mary');
        self::assertTrue($hm['hailMary']);
        self::assertEqualsWithDelta(2.0, $hm['cena'], self::EPS);
    }

    public function testHailMaryKeepsFourSquaresFromOwnPlayers(): void
    {
        // náš (22,11): od (21,7) a (23,7) přesně 4 pole, od (21,8) a (23,8) 3 ⇒ všechna pole s cenou ≥ 1 zakázaná
        $s = self::hailMary([[TeamSide::HOME, 22, 11]]);
        self::assertNull(BombTarget::vyber($s, $s->requirePlayer(1), false));
        // náš (22,12): od (21,7) a (23,7) přesně 5 polí ⇒ ta smí, (21,8) a (23,8) ve 4 ne
        $dal = self::hailMary([[TeamSide::HOME, 22, 12]]);
        $v = BombTarget::vyber($dal, $dal->requirePlayer(1), false);
        self::assertNotNull($v, 'pozitivní kontrola: o 5 polí dál smí');
        self::assertSame(7, $v['pos']->getY());
    }

    public function testHailMaryAlsoKeepsAwayFromAProneTeamMate(): void
    {
        // rozptyl může bombu dohodit i na ležícího — výbuch ho zraní (r. 7972: i ležící)
        $s = self::hailMary([[TeamSide::HOME, 22, 10, [], PlayerState::PRONE]]);
        self::assertNull(BombTarget::vyber($s, $s->requirePlayer(1), false));
    }

    /**
     * P351 (uživatel 8.12.: „cena pole se měří podle ceny hráče“, „cenu dej i našim - zasáhnout našeho cenného je
     * horší“): zásah váží hodnota hráče, lineman 50 tis. = 1. Parita s C++ BombTtmMacros.P351*.
     */
    public function testTheBombGoesForTheMoreValuablePlayer(): void
    {
        $s = (new GameStateBuilder())->withActiveTeam(TeamSide::HOME)
            ->addPlayer(TeamSide::HOME, 5, 7, skills: [SkillName::Bombardier], id: 1)
            ->addPlayer(TeamSide::AWAY, 8, 3, skills: [SkillName::NoHands], id: 12, cost: 50000)
            ->addPlayer(TeamSide::AWAY, 8, 11, movement: 5, strength: 5, agility: 2, armour: 9, skills: [SkillName::NoHands], id: 13, cost: 140000)
            ->withBallOffPitch()->build();
        self::assertEqualsWithDelta(1.0, self::cena($s, 8, 3), self::EPS);
        self::assertEqualsWithDelta(2.8, self::cena($s, 8, 11), self::EPS);
        self::assertEqualsWithDelta(1.4, self::cena($s, 9, 11), self::EPS, 'sousední na 4+ ⇒ polovina');
        $v = BombTarget::vyber($s, $s->requirePlayer(1), false);
        self::assertNotNull($v);
        self::assertTrue($v['pos']->equals(new Position(8, 11)));
    }

    public function testHittingOurValuablePlayerCostsMore(): void
    {
        $s = (new GameStateBuilder())->withActiveTeam(TeamSide::HOME)
            ->addPlayer(TeamSide::HOME, 12, 7, id: 2, cost: 50000)
            ->addPlayer(TeamSide::HOME, 12, 11, id: 3, cost: 140000)
            ->withBallOffPitch()->build();
        self::assertSame([-1.0, true], BombTarget::cena($s, new Position(13, 7), TeamSide::HOME));
        self::assertSame([-2.8, true], BombTarget::cena($s, new Position(13, 11), TeamSide::HOME));
    }

    /**
     * P418i-1 (uživatel 24.12.2026 „2 ano“): cíl bomby podle očekávané hodnoty hodu (fumble r. 1739-1747, Stunty −1
     * r. 8533, výbuch fumblu v poli házeče r. 7967-7968, cílové pole vždy a sousední na 4+ r. 7968-7972). Parita s C++
     * BombTtmMacros.P418i* (tytéž stavy a čísla). Házeč (5,7) se Stunty, soupeři bez rukou (8,6) a (8,8) ⇒ cíl (8,7).
     */
    private static function p418i(bool $dav, int $prehozy = 0): GameState
    {
        $b = (new GameStateBuilder())->withActiveTeam(TeamSide::HOME)->withNoRerolls()
            ->addPlayer(TeamSide::HOME, 5, 7, skills: [SkillName::Bombardier, SkillName::Stunty], id: 1)
            ->addPlayer(TeamSide::AWAY, 8, 6, skills: [SkillName::NoHands], id: 12)
            ->addPlayer(TeamSide::AWAY, 8, 8, skills: [SkillName::NoHands], id: 13);
        if ($dav === true) {   // čtyři naši kolem bombaře, dva soupeři v kontaktu ⇒ rychlá +1, Stunty −1, zóny −2 ⇒ 6+
            $b->addPlayer(TeamSide::HOME, 4, 7, id: 2)->addPlayer(TeamSide::HOME, 6, 7, id: 3)
                ->addPlayer(TeamSide::HOME, 5, 6, id: 4)->addPlayer(TeamSide::HOME, 5, 8, id: 5)
                ->addPlayer(TeamSide::AWAY, 4, 6, skills: [SkillName::NoHands], id: 14)
                ->addPlayer(TeamSide::AWAY, 4, 8, skills: [SkillName::NoHands], id: 15);
        }
        $s = $b->withBallOffPitch()->build();

        return $s->withTeamState(TeamSide::HOME, $s->getTeamState(TeamSide::HOME)->withRerolls($prehozy));
    }

    public function testP418iLonelyBomberThrowsAtFourPlus(): void
    {
        $s = self::p418i(false);
        $e = BombTarget::odhad($s, $s->requirePlayer(1), new Position(8, 7));
        self::assertEqualsWithDelta(1.0 / 6.0, $e['pFumble'], self::EPS, '4+: fumble jen kostka 1');
        self::assertEqualsWithDelta(3.0 / 6.0, $e['pPresny'], self::EPS);
        self::assertEqualsWithDelta(2.0 / 6.0, $e['pNepresny'], self::EPS);
        self::assertEqualsWithDelta(-2.0 / 6.0, $e['evFumble'], self::EPS, 'výbuch v poli házeče: náš lineman −2');
        self::assertEqualsWithDelta(0.0, $e['pZachyceni'], self::EPS);
        self::assertGreaterThan(0.0, $e['ev']);
        $v = BombTarget::vyber($s, $s->requirePlayer(1), false);
        self::assertNotNull($v, 'osamělý bombař s 4+ hází');
        self::assertGreaterThan(0.0, $v['ev']);
    }

    public function testP418iRerollLowersTheFumble(): void
    {
        $s = self::p418i(false, 1);
        self::assertEqualsWithDelta(1.0 / 36.0, BombTarget::odhad($s, $s->requirePlayer(1), new Position(8, 7))['pFumble'], self::EPS);
        $loner = $s->withPlayer($s->requirePlayer(1)->withSkills([SkillName::Bombardier, SkillName::Stunty, SkillName::Loner]));
        self::assertEqualsWithDelta(1.0 / 6.0, BombTarget::odhad($loner, $loner->requirePlayer(1), new Position(8, 7))['pFumble'], self::EPS, 'Loner bez týmového');
        $pro = self::p418i(false);
        $pro = $pro->withPlayer($pro->requirePlayer(1)->withSkills([SkillName::Bombardier, SkillName::Stunty, SkillName::Pro]));
        self::assertEqualsWithDelta(1.0 / 6.0 * (0.5 + 0.5 / 6.0), BombTarget::odhad($pro, $pro->requirePlayer(1), new Position(8, 7))['pFumble'], self::EPS);
    }

    public function testP418iBomberAmongOwnPlayersAtSixPlusDoesNotThrow(): void
    {
        $s = self::p418i(true);
        self::assertSame([1.0, false], BombTarget::cena($s, new Position(8, 7), TeamSide::HOME), 'cíl bez našich — dřívější pravidlo by hodilo');
        $e = BombTarget::odhad($s, $s->requirePlayer(1), new Position(8, 7));
        self::assertEqualsWithDelta(3.0 / 6.0, $e['pFumble'], self::EPS, 'kostka 1-3: 3 − 2 ≤ 1');
        self::assertLessThan(-2.0, $e['evFumble']);
        self::assertLessThan(0.0, $e['ev']);
        self::assertNull(BombTarget::vyber($s, $s->requirePlayer(1), false), 'ztrátový hod se nenabídne');
        self::assertNotNull(BombTarget::vyber($s, $s->requirePlayer(1), true), 'povinný hod chycené bomby zůstává');
    }

    /**
     * Stavy parity s C++ (test_bomb_ttm_macros.cpp p418iParityState, tytéž stavy): 0 osamělý 4+, 1 dav 6+, 2 chytač
     * soupeře v cíli (řetěz), 3 zachycení obratným s Catch v lijáku (házeč s Pass), 4 naši v dosahu rozptylu (chytí
     * a hodí dál), 5 Safe Throw proti zachycení, 6 Pro + týmový přehoz, 7 chytač soupeře s Catch v cíli, ležící soupeř
     * u cíle, náš v rozptylu s týmovým přehozem.
     *
     * @return array{0: GameState, 1: Position}
     */
    private static function p418iParita(int $k): array
    {
        if ($k <= 1) {
            return [self::p418i($k === 1), new Position(8, 7)];
        }
        $b = (new GameStateBuilder())->withActiveTeam(TeamSide::HOME)->withNoRerolls()->withBallOnGround(2, 2)
            ->addPlayer(TeamSide::AWAY, 11, 6, skills: [SkillName::NoHands], id: 12)
            ->addPlayer(TeamSide::AWAY, 11, 8, skills: [SkillName::NoHands], id: 13);
        $prehozy = 0;
        if ($k === 2) {
            $b->addPlayer(TeamSide::HOME, 5, 7, skills: [SkillName::Bombardier], id: 1)
                ->addPlayer(TeamSide::AWAY, 11, 7, agility: 2, id: 14, cost: 60000);
        } elseif ($k === 3 || $k === 5) {
            $b->withWeather(Weather::POURING_RAIN)
                ->addPlayer(TeamSide::HOME, 4, 7, skills: [SkillName::Bombardier, $k === 3 ? SkillName::Pass : SkillName::SafeThrow], id: 1)
                ->addPlayer(TeamSide::AWAY, 7, 7, agility: 4, skills: [SkillName::Catch], id: 15);
        } elseif ($k === 4) {
            $b->addPlayer(TeamSide::HOME, 5, 7, skills: [SkillName::Bombardier], id: 1)
                ->addPlayer(TeamSide::HOME, 13, 7, id: 2)->addPlayer(TeamSide::HOME, 11, 9, id: 3);
        } elseif ($k === 6) {
            $b->addPlayer(TeamSide::HOME, 5, 7, skills: [SkillName::Bombardier, SkillName::Stunty, SkillName::Pro], id: 1);
            $prehozy = 1;
        } else {
            $b->addPlayer(TeamSide::HOME, 5, 7, skills: [SkillName::Bombardier], id: 1)
                ->addPlayer(TeamSide::AWAY, 11, 7, skills: [SkillName::Catch], id: 14)->addPlayer(TeamSide::HOME, 13, 7, id: 2);
            $prehozy = 1;
        }
        $s = $b->build();
        if ($k === 7) {
            $s = $s->withPlayer($s->requirePlayer(13)->withState(PlayerState::PRONE));
        }

        return [$s->withTeamState(TeamSide::HOME, $s->getTeamState(TeamSide::HOME)->withRerolls($prehozy)), new Position(11, 7)];
    }

    public function testP418iEstimateEqualsTheCppNumbers(): void
    {
        // tatáž čísla jako C++ na týchž stavech (chytač v cíli, zachycení s Catch, Safe Throw, naši v rozptylu, Pro + týmový)
        foreach (self::CPP_PARITA as $k => [$ev, $to]) {
            [$s, $cil] = self::p418iParita($k);
            $e = BombTarget::odhad($s, $s->requirePlayer(1), $cil);
            self::assertEqualsWithDelta($ev, $e['ev'], 1e-9, "stav {$k} ev");
            self::assertEqualsWithDelta($to, $e['pTurnover'], 1e-9, "stav {$k} turnover");
        }
        [$s] = self::p418iParita(0);
        self::assertSame(0.0, BombTarget::odhad($s, $s->requirePlayer(1), new Position(5, 7))['ev'], 'vlastní pole není cíl');
        foreach ([[5, -1], [26, 7], [-1, 7]] as [$x, $y]) {   // mimo hřiště samé nuly (jako C++)
            $z = BombTarget::odhad($s, $s->requirePlayer(1), new Position($x, $y));
            self::assertSame(0.0, $z['ev']);
            self::assertSame(0.0, $z['pTurnover']);
        }
        // P418i-1c N5: házeč mimo hřiště samé nuly (jako C++), dřív výjimka requirePosition
        self::assertGreaterThan(0.0, BombTarget::odhad($s, $s->requirePlayer(1), new Position(8, 7))['pFumble'], 'pozitivní kontrola');
        foreach ([null, new Position(0, 0)] as $pole) {   // bez pole i záloha s polem (0,0) jako v C++
            $mimo = $s->withPlayer($s->requirePlayer(1)->withPosition($pole)->withState(PlayerState::OFF_PITCH));
            $z = BombTarget::odhad($mimo, $mimo->requirePlayer(1), new Position(3, 3));
            self::assertSame(0.0, $z['ev']);
            self::assertSame(0.0, $z['pTurnover']);
            self::assertSame(0.0, $z['pFumble']);
        }
    }

    public function testP418iInterceptionIsModelledWithCatchAndSafeThrow(): void
    {
        // zachycení (r. 1761-1771): AG4 ⇒ 5+, liják −1 ⇒ 6+, Catch přehodí ⇒ 1 − (5/6)²; Safe Throw házeče AG3
        // ho zruší na 4+ ⇒ × ½ (ne proti Very Long Legs)
        [$s, $cil] = self::p418iParita(3);
        $e = BombTarget::odhad($s, $s->requirePlayer(1), $cil);
        self::assertEqualsWithDelta(1.0 - (5 / 6) ** 2, $e['pZachyceni'], 1e-12);
        self::assertNotSame(0.0, $e['evZachyceni']);
        [$t, $cil] = self::p418iParita(5);
        self::assertEqualsWithDelta((1.0 - (5 / 6) ** 2) * 0.5, BombTarget::odhad($t, $t->requirePlayer(1), $cil)['pZachyceni'], 1e-12);
    }

    public function testP418iPassAndProWithTeamRerollTheFumble(): void
    {
        // Pro + týmový přehoz hodu Pro ⇒ ½ + ½·½; Pass má přednost (zdarma)
        [$s] = self::p418iParita(6);
        self::assertEqualsWithDelta(1 / 6 * (1 - 0.75 + 0.75 / 6), BombTarget::odhad($s, $s->requirePlayer(1), new Position(8, 7))['pFumble'], 1e-12);
        $p = $s->requirePlayer(1);
        $s = $s->withPlayer($p->withSkills([...$p->getSkills(), SkillName::Pass]));
        self::assertEqualsWithDelta(1 / 36, BombTarget::odhad($s, $s->requirePlayer(1), new Position(8, 7))['pFumble'], 1e-12);
    }

    public function testP418iScatterEnumeratesThreeD8AndIgnoresOffPitch(): void
    {
        // rozptyl 3× D8 od cíle u kraje, dopad mimo hřiště bez účinku (r. 7964-7968); výčet 512 kombinací proti `cena`
        $s = (new GameStateBuilder())->withActiveTeam(TeamSide::HOME)->withNoRerolls()->withBallOnGround(20, 10)
            ->addPlayer(TeamSide::HOME, 3, 3, skills: [SkillName::Bombardier], id: 1)
            ->addPlayer(TeamSide::AWAY, 7, 0, skills: [SkillName::NoHands], id: 12)
            ->addPlayer(TeamSide::AWAY, 9, 0, skills: [SkillName::NoHands], id: 13)
            ->addPlayer(TeamSide::AWAY, 8, 2, skills: [SkillName::NoHands], id: 14, cost: 90000)->build();
        $e = BombTarget::odhad($s, $s->requirePlayer(1), new Position(8, 0));
        $smer = [[0, -1], [1, -1], [1, 0], [1, 1], [0, 1], [-1, 1], [-1, 0], [-1, -1]];
        $suma = 0.0;
        $mimo = 0;
        foreach ($smer as [$x1, $y1]) {
            foreach ($smer as [$x2, $y2]) {
                foreach ($smer as [$x3, $y3]) {
                    $q = new Position(8 + $x1 + $x2 + $x3, $y1 + $y2 + $y3);
                    if ($q->isOnPitch() === false) {
                        $mimo++;
                        continue;
                    }
                    $suma += BombTarget::cena($s, $q, TeamSide::HOME)[0] / 512;
                }
            }
        }
        self::assertGreaterThan(100, $mimo, 'pozitivní kontrola: velká část rozptylů mimo hřiště');
        self::assertEqualsWithDelta($e['pNepresny'] * $suma, $e['evRozptyl'], 1e-12);
    }

    public function testP418iHailMaryOnlyWithoutARulerCandidate(): void
    {
        // jako C++: pravítkový kandidát se zápornou EV, Hail Mary s kladnou ⇒ nehází se (P263, beze změny P418i-1)
        $b = (new GameStateBuilder())->withActiveTeam(TeamSide::HOME)->withNoRerolls()->withBallOnGround(2, 2)
            ->addPlayer(TeamSide::HOME, 5, 7, skills: [SkillName::Bombardier, SkillName::HailMaryPass], id: 1)
            ->addPlayer(TeamSide::AWAY, 6, 6, skills: [SkillName::NoHands], id: 12)
            ->addPlayer(TeamSide::AWAY, 6, 7, skills: [SkillName::NoHands], id: 13)
            ->addPlayer(TeamSide::AWAY, 6, 8, skills: [SkillName::NoHands], id: 14)
            ->addPlayer(TeamSide::HOME, 4, 6, id: 2)->addPlayer(TeamSide::HOME, 4, 8, id: 3);
        $id = 15;
        for ($x = 21; $x <= 23; $x++) {
            for ($y = 6; $y <= 8; $y++) {
                if (($x !== 22 || $y !== 7) && $id <= 22) {
                    $b->addPlayer(TeamSide::AWAY, $x, $y, skills: [SkillName::NoHands], id: $id++);
                }
            }
        }
        $s = $b->build();
        $h = $s->requirePlayer(1);
        self::assertLessThan(0.0, BombTarget::odhad($s, $h, new Position(7, 7))['ev']);
        self::assertGreaterThan(0.0, BombTarget::odhad($s, $h, new Position(22, 7))['ev'], 'pozitivní kontrola: Hail Mary by se vyplatila');
        self::assertNull(BombTarget::vyber($s, $h, false), 'pravítkový kandidát Hail Mary nepustí');
    }

    public function testP418iThrowModifiersArePerBand(): void
    {
        // jako C++: první kandidát (7,7) rychlý hod, vybraný u shluku na x = 12 delší ⇒ mezipaměť modifikátorů je po pásmech
        $b = (new GameStateBuilder())->withActiveTeam(TeamSide::HOME)->withNoRerolls()->withBallOnGround(20, 12)
            ->addPlayer(TeamSide::HOME, 5, 7, skills: [SkillName::Bombardier], id: 1)
            ->addPlayer(TeamSide::AWAY, 7, 7, skills: [SkillName::NoHands], id: 12);
        for ($y = 5; $y <= 9; $y++) {
            $b->addPlayer(TeamSide::AWAY, 12, $y, skills: [SkillName::NoHands], id: 8 + $y);
        }
        $s = $b->build();
        $v = BombTarget::vyber($s, $s->requirePlayer(1), false);
        self::assertNotNull($v);
        self::assertGreaterThanOrEqual(11, $v['pos']->getX(), 'vybrán vzdálený shluk');
        self::assertNotSame(ThrowTarget::posud($s, $s->requirePlayer(1), new Position(5, 7), new Position(7, 7))['range'], ThrowTarget::posud($s, $s->requirePlayer(1), new Position(5, 7), $v['pos'])['range']);
        self::assertEqualsWithDelta(BombTarget::odhad($s, $s->requirePlayer(1), $v['pos'])['ev'], $v['ev'], 1e-12);
    }

    public function testP418iEqualEvTakesTheFirstSquare(): void
    {
        // zrcadlové dvojice soupeřů kolem y = 7 ⇒ shodná EV, vyhraje první pole v pořadí (jako C++)
        $s = (new GameStateBuilder())->withActiveTeam(TeamSide::HOME)->withNoRerolls()->withBallOnGround(20, 10)
            ->addPlayer(TeamSide::HOME, 5, 7, skills: [SkillName::Bombardier], id: 1)
            ->addPlayer(TeamSide::AWAY, 8, 4, skills: [SkillName::NoHands], id: 12)
            ->addPlayer(TeamSide::AWAY, 8, 5, skills: [SkillName::NoHands], id: 13)
            ->addPlayer(TeamSide::AWAY, 8, 9, skills: [SkillName::NoHands], id: 14)
            ->addPlayer(TeamSide::AWAY, 8, 10, skills: [SkillName::NoHands], id: 15)->build();
        $v = BombTarget::vyber($s, $s->requirePlayer(1), false);
        self::assertNotNull($v);
        $zrcadlo = new Position($v['pos']->getX(), 14 - $v['pos']->getY());
        self::assertEqualsWithDelta($v['ev'], BombTarget::odhad($s, $s->requirePlayer(1), $zrcadlo)['ev'], 1e-9, 'zrcadlo má stejnou EV');
        self::assertLessThan(7, $v['pos']->getY(), 'ze dvou stejných první v pořadí x, y');
    }

    public function testP418iSafeThrowDoesNotWorkAgainstVeryLongLegs(): void
    {
        // C++ P418iSafeThrowDoesNotWorkAgainstVeryLongLegs: Safe Throw zachycení nezruší proti Very Long Legs
        [$pass, $cil] = self::p418iParita(3);
        [$safe] = self::p418iParita(5);
        $vll = static fn(GameState $s): GameState => $s->withPlayer($s->requirePlayer(15)->withSkills([SkillName::Catch, SkillName::VeryLongLegs]));
        $pass = $vll($pass);
        $safe = $vll($safe);
        self::assertSame(
            BombTarget::odhad($pass, $pass->requirePlayer(1), $cil)['pZachyceni'],
            BombTarget::odhad($safe, $safe->requirePlayer(1), $cil)['pZachyceni'],
        );
    }

    public function testP418iDivingCatchHelpsTheAccurateCatch(): void
    {
        // C++ P418iDivingCatchHelpsTheAccurateCatch: Diving Catch chytače v cíli mění odhad (+1 u přesné)
        [$s, $cil] = self::p418iParita(2);
        $ev = BombTarget::odhad($s, $s->requirePlayer(1), $cil)['ev'];
        $s = $s->withPlayer($s->requirePlayer(14)->withSkills([SkillName::DivingCatch]));
        self::assertGreaterThan(1e-3, abs(BombTarget::odhad($s, $s->requirePlayer(1), $cil)['ev'] - $ev));
    }

    public function testP418iLonerHalvesTheTeamRerollOfTheCatch(): void
    {
        // C++ P418iLonerHalvesTheTeamRerollOfTheCatch: náš chytač s Lonerem bere týmový přehoz chycení jen na 4+
        // (chytač s Pass hod dál přehodí zdarma, Loner tak mění jen chycení)
        $s = (new GameStateBuilder())->withActiveTeam(TeamSide::HOME)->withNoRerolls()->withBallOnGround(2, 2)
            ->addPlayer(TeamSide::HOME, 5, 7, skills: [SkillName::Bombardier, SkillName::Pass, SkillName::NoHands], id: 1)
            ->addPlayer(TeamSide::HOME, 11, 7, agility: 2, skills: [SkillName::Pass], id: 2)
            ->addPlayer(TeamSide::AWAY, 11, 6, skills: [SkillName::NoHands], id: 12)->build();
        $s = $s->withTeamState(TeamSide::HOME, $s->getTeamState(TeamSide::HOME)->withRerolls(1));
        $ev = BombTarget::odhad($s, $s->requirePlayer(1), new Position(11, 7))['ev'];
        $s = $s->withPlayer($s->requirePlayer(2)->withSkills([SkillName::Pass, SkillName::Loner]));
        self::assertGreaterThan(1e-3, abs(BombTarget::odhad($s, $s->requirePlayer(1), new Position(11, 7))['ev'] - $ev));
    }

    public function testP418iProAndLonerCatcherHalvesTheTeamReroll(): void
    {
        // C++ P418iProAndLonerCatcherHalvesTheTeamReroll (kontrola 4, mutace P6): náš chytač s Pro a Lonerem — po
        // neúspěšném Pro bere týmový přehoz jen na 4+ (½·½·½); chytač má Pass, Loner tak mění jen chycení
        $s = (new GameStateBuilder())->withActiveTeam(TeamSide::HOME)->withNoRerolls()->withBallOnGround(2, 2)
            ->addPlayer(TeamSide::HOME, 5, 7, skills: [SkillName::Bombardier, SkillName::Pass, SkillName::NoHands], id: 1)
            ->addPlayer(TeamSide::HOME, 11, 7, agility: 2, skills: [SkillName::Pass, SkillName::Pro], id: 2)
            ->addPlayer(TeamSide::AWAY, 11, 6, skills: [SkillName::NoHands], id: 12)->build();
        $s = $s->withTeamState(TeamSide::HOME, $s->getTeamState(TeamSide::HOME)->withRerolls(1));
        $ev = BombTarget::odhad($s, $s->requirePlayer(1), new Position(11, 7))['ev'];
        $s = $s->withPlayer($s->requirePlayer(2)->withSkills([SkillName::Pass, SkillName::Pro, SkillName::Loner]));
        self::assertGreaterThan(1e-3, abs(BombTarget::odhad($s, $s->requirePlayer(1), new Position(11, 7))['ev'] - $ev));
    }

    public function testP418iProUsedThisTurnIsNotCounted(): void
    {
        // C++ P418iProUsedThisTurnIsNotCounted: Pro už použité v tahu ⇒ odhad jako bez Pro
        [$s, $cil] = self::p418iParita(6);
        $bezPro = $s->withPlayer($s->requirePlayer(1)->withSkills([SkillName::Bombardier, SkillName::Stunty]));
        $bez = BombTarget::odhad($bezPro, $bezPro->requirePlayer(1), $cil)['ev'];
        self::assertGreaterThan(1e-3, abs(BombTarget::odhad($s, $s->requirePlayer(1), $cil)['ev'] - $bez), 'pozitivní kontrola: Pro mění');
        $s = $s->withPlayer($s->requirePlayer(1)->withProUsedThisTurn(true));
        self::assertEqualsWithDelta($bez, BombTarget::odhad($s, $s->requirePlayer(1), $cil)['ev'], 1e-12);
    }

    public function testP418iOpponentNeverUsesATeamReroll(): void
    {
        // C++ P418iOpponentNeverUsesATeamReroll: týmový přehoz jen tým na tahu, ať má soupeř přehozů kolik chce
        $s = (new GameStateBuilder())->withActiveTeam(TeamSide::HOME)->withNoRerolls()->withBallOnGround(2, 2)
            ->addPlayer(TeamSide::HOME, 5, 7, skills: [SkillName::Bombardier, SkillName::Pass, SkillName::NoHands], id: 1)
            ->addPlayer(TeamSide::AWAY, 11, 7, agility: 2, id: 14, cost: 60000)
            ->addPlayer(TeamSide::AWAY, 11, 6, skills: [SkillName::NoHands], id: 12)
            ->addPlayer(TeamSide::AWAY, 11, 8, skills: [SkillName::NoHands], id: 13)->build();
        $ev = BombTarget::odhad($s, $s->requirePlayer(1), new Position(11, 7))['ev'];
        $s = $s->withTeamState(TeamSide::HOME, $s->getTeamState(TeamSide::HOME)->withRerolls(1))
            ->withTeamState(TeamSide::AWAY, $s->getTeamState(TeamSide::AWAY)->withRerolls(3));
        self::assertSame($ev, BombTarget::odhad($s, $s->requirePlayer(1), new Position(11, 7))['ev']);
    }

    public function testP418iAiCandidateNeverHasOurPlayerInTheBlast(): void
    {
        // C++ P418iAiCandidateNeverHasOurPlayerInTheBlast: (11,7) má nejvyšší EV, ale náš v dosahu výbuchu ho vyřadí
        $b = (new GameStateBuilder())->withActiveTeam(TeamSide::HOME)->withNoRerolls()->withBallOnGround(2, 2)
            ->addPlayer(TeamSide::HOME, 5, 7, skills: [SkillName::Bombardier], id: 1)
            ->addPlayer(TeamSide::HOME, 12, 8, skills: [SkillName::NoHands], id: 2, cost: 20000);
        foreach ([12, 13, 14] as $id) {
            $b->addPlayer(TeamSide::AWAY, 11, $id - 6, skills: [SkillName::NoHands], id: $id, cost: 150000);
        }
        $s = $b->build();
        $v = BombTarget::vyber($s, $s->requirePlayer(1), false);
        self::assertNotNull($v);
        self::assertGreaterThan(1, $v['pos']->distanceTo(new Position(12, 8)));
        self::assertGreaterThan($v['ev'] + 0.05, BombTarget::odhad($s, $s->requirePlayer(1), new Position(11, 7))['ev'], 'pozitivní kontrola');
    }

    public function testP418iNoTeamRerollDuringTheKickoff(): void
    {
        // C++ P418iNoTeamRerollDuringTheKickoff: během výkopu týmový přehoz nesmí nikdo (C++ kickoffInProgress)
        [$s, $cil] = self::p418iParita(0);
        $bez = BombTarget::odhad($s, $s->requirePlayer(1), $cil)['ev'];
        $s = $s->withTeamState(TeamSide::HOME, $s->getTeamState(TeamSide::HOME)->withRerolls(1));
        self::assertGreaterThan(1e-3, abs(BombTarget::odhad($s, $s->requirePlayer(1), $cil)['ev'] - $bez), 'pozitivní kontrola: přehoz mění');
        $s = $s->withPhase(GamePhase::KICKOFF);
        self::assertEqualsWithDelta($bez, BombTarget::odhad($s, $s->requirePlayer(1), $cil)['ev'], 1e-12);
    }

    public function testP418iTeamRerollIsSpentOnceInTheChain(): void
    {
        // C++ P418iTeamRerollIsSpentOnceInTheChain (týž stav, tam proti resolveru MC; stav b/29 kontroly 2): týmový
        // přehoz je jeden za tah, v řetězu ho spotřebuje první, kdo ho vezme
        $h = TeamSide::HOME;
        $a = TeamSide::AWAY;
        $s = (new GameStateBuilder())->withActiveTeam($h)->withNoRerolls()->withBallOnGround(2, 2)->withWeather(Weather::SWELTERING_HEAT)
            ->addPlayer($h, 1, 6, 7, 4, 3, 9, [SkillName::Bombardier, SkillName::NervesOfSteel], 6, cost: 70000)
            ->addPlayer($a, 11, 4, 7, 4, 4, 9, [SkillName::NervesOfSteel], 21, cost: 50000)
            ->addPlayer($a, 10, 3, 7, 2, 5, 8, [SkillName::ExtraArms, SkillName::VeryLongLegs, SkillName::DisturbingPresence], 20, cost: 60000)
            ->addPlayer($h, 10, 6, 7, 3, 4, 7, [], 3, cost: 140000)
            ->addPlayer($h, 13, 1, 6, 3, 1, 9, [SkillName::Pro, SkillName::Loner], 2, cost: 60000)
            ->addPlayer($h, 16, 7, 6, 3, 4, 8, [SkillName::DivingCatch, SkillName::ExtraArms], 8, cost: 140000)
            ->addPlayer($h, 8, 5, 7, 2, 2, 9, [SkillName::ExtraArms], 5, cost: 110000)
            ->addPlayer($h, 15, 1, 6, 3, 3, 7, [], 1, cost: 90000)
            ->addPlayer($h, 14, 13, 6, 3, 5, 7, [SkillName::NoHands], 11, cost: 50000)
            ->addPlayer($h, 19, 4, 6, 2, 1, 8, [], 10, cost: 60000)
            ->addPlayer($a, 0, 5, 7, 4, 1, 9, [SkillName::Loner, SkillName::NervesOfSteel], 16, cost: 140000)
            ->addPlayer($a, 15, 10, 5, 3, 3, 8, [SkillName::VeryLongLegs, SkillName::Loner], 22, cost: 40000)
            ->addPlayer($a, 2, 3, 7, 3, 3, 9, [], 18, cost: 60000)
            ->addPlayer($a, 4, 7, 6, 3, 3, 9, [SkillName::ExtraArms, SkillName::Loner, SkillName::DisturbingPresence], 17, cost: 90000)->build();
        foreach ([20 => PlayerState::STUNNED, 16 => PlayerState::STUNNED, 18 => PlayerState::STUNNED, 1 => PlayerState::PRONE, 22 => PlayerState::PRONE] as $id => $stav) {
            $s = $s->withPlayer($s->requirePlayer($id)->withState($stav));
        }
        $s = $s->withPlayer($s->requirePlayer(17)->withLostTacklezones(true));
        $s = $s->withTeamState($h, $s->getTeamState($h)->withRerolls(1));
        $e = BombTarget::odhad($s, $s->requirePlayer(6), new Position(10, 6));
        self::assertEqualsWithDelta(-1.7168896475547262, $e['ev'], 1e-9);
        self::assertEqualsWithDelta(0.5067721702949638, $e['pTurnover'], 1e-9);
    }

    public function testP418iChainEndsAtTheResolverHopCap(): void
    {
        // C++ P418iChainEndsAtTheResolverHopCap (týž stav, tam proti resolveru MC; stav 500 kontroly 3): ping-pong
        // chytačů s Catch dosáhne stropu BombThrowHandler::MAX_PRESKOKU, pak bomba vybuchne v ruce držitele
        $h = TeamSide::HOME;
        $a = TeamSide::AWAY;
        $s = (new GameStateBuilder())->withActiveTeam($h)->withNoRerolls()->withBallOnGround(2, 2)->withWeather(Weather::VERY_SUNNY)
            ->addPlayer($h, 20, 5, 6, 3, 2, 8, [SkillName::Bombardier, SkillName::SafeThrow], 3, cost: 50000)
            ->addPlayer($a, 9, 6, 6, 3, 3, 8, [SkillName::NoHands], 17, cost: 130000)
            ->addPlayer($a, 11, 5, 6, 2, 2, 8, [SkillName::Catch, SkillName::Loner], 19, cost: 130000)
            ->addPlayer($a, 11, 8, 6, 3, 2, 8, [SkillName::Pro, SkillName::Loner, SkillName::NoHands], 16, cost: 100000)
            ->addPlayer($a, 10, 7, 6, 3, 3, 8, [SkillName::Catch, SkillName::DivingCatch, SkillName::Loner], 14, cost: 50000)
            ->addPlayer($a, 8, 5, 6, 2, 3, 8, [SkillName::Loner], 21, cost: 50000)
            ->addPlayer($a, 17, 5, 6, 2, 4, 8, [SkillName::VeryLongLegs, SkillName::Catch, SkillName::ExtraArms], 18, cost: 40000)
            ->addPlayer($a, 15, 7, 6, 3, 2, 8, [SkillName::VeryLongLegs], 12, cost: 40000)
            ->addPlayer($a, 15, 5, 6, 2, 2, 8, [SkillName::Catch, SkillName::ExtraArms], 22, cost: 130000)
            ->addPlayer($h, 19, 6, 6, 2, 4, 8, [SkillName::Pro], 1, cost: 80000)
            ->addPlayer($h, 19, 10, 6, 4, 3, 8, [], 10, cost: 60000)
            ->addPlayer($h, 1, 12, 6, 3, 3, 8, [], 8, cost: 40000)
            ->addPlayer($h, 14, 2, 6, 3, 5, 8, [], 7, cost: 50000)->build();
        foreach ([17, 19, 16, 7] as $id) {
            $s = $s->withPlayer($s->requirePlayer($id)->withState(PlayerState::PRONE));
        }
        $s = $s->withTeamState($h, $s->getTeamState($h)->withRerolls(1))->withTeamState($a, $s->getTeamState($a)->withRerolls(1));
        $e = BombTarget::odhad($s, $s->requirePlayer(3), new Position(15, 4));
        self::assertEqualsWithDelta(-0.68266446573610962, $e['ev'], 1e-9);
        self::assertEqualsWithDelta(0.3512013219787557, $e['pTurnover'], 1e-9);
    }
}
