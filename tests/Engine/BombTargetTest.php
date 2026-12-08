<?php

declare(strict_types=1);

namespace App\Tests\Engine;

use App\DTO\GameState;
use App\Engine\BombTarget;
use App\Engine\ThrowTarget;
use App\Enum\PlayerState;
use App\Enum\SkillName;
use App\Enum\TeamSide;
use App\ValueObject\Position;
use PHPUnit\Framework\TestCase;

/**
 * Bomba (`rules_bb2016.txt` ř. 7959-7972): chytá se jako míč, cílové pole srazí vždy, sousední na 4+. Cena výbuchu pro
 * AI (BombTarget::cena) a volba cíle. P339 (8.12.2026): testy na přeživší mutanty Infection.
 */
final class BombTargetTest extends TestCase
{
    private const float EPS = 1e-9;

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
}
