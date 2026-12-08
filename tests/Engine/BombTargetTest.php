<?php

declare(strict_types=1);

namespace App\Tests\Engine;

use App\DTO\GameState;
use App\Engine\BombTarget;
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
        $s = self::stav([[TeamSide::HOME, 5, 7], [TeamSide::HOME, 6, 7]]);
        $v = BombTarget::vyber($s, $s->requirePlayer(1), true);
        self::assertNotNull($v);
        self::assertEqualsWithDelta(0.0, $v['cena'], self::EPS);
        self::assertGreaterThan(1, $v['pos']->distanceTo(new Position(6, 7)));
        self::assertGreaterThan(1, $v['pos']->distanceTo(new Position(5, 7)));
    }
}
