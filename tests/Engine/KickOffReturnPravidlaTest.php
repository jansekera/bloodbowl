<?php

declare(strict_types=1);

namespace App\Tests\Engine;

use App\DTO\GameEvent;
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
use PHPUnit\Framework\TestCase;

/**
 * P359 (12. 12. 2026, převod C++ P122 z 1. 10.): Kick-Off Return podle `rules_bb2016.txt` ř. 8249-8256 — „A player on the
 * receiving team that is not on the Line of Scrimmage or in an opposing tackle zone … move up to 3 squares after the
 * ball has been scattered but before rolling on the Kick-Off table … may not be used for a touchback kick-off“.
 * Přijímají domácí; výkop: D8 3 = východ, D6 1 z (10,7) ⇒ dopad (11,7); tabulka 1+3 = Perfect Defence; odraz D8.
 */
final class KickOffReturnPravidlaTest extends TestCase
{
    /**
     * @param list<int> $kostky
     * @return array{state: GameState, events: list<GameEvent>}
     */
    private function vykop(GameState $s, Position $cil, array $kostky): array
    {
        $dice = new FixedDiceRoller($kostky);
        $scatter = new ScatterCalculator();
        $tz = new TacklezoneCalculator();

        return (new KickoffResolver($dice, $scatter, new BallResolver($dice, $tz, $scatter), new InjuryResolver(), $tz))->resolveKickoff($s, $cil);
    }

    /**
     * @param list<GameEvent> $events
     * @return list<string>
     */
    private static function typy(array $events): array
    {
        return array_map(static fn(GameEvent $e): string => $e->getType(), $events);
    }

    public function testPohybPredTabulkouVykopu(): void
    {
        $s = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 7, 7, skills: [SkillName::KickOffReturn], id: 1)
            ->addPlayer(TeamSide::AWAY, 20, 7, id: 2)
            ->build();

        $typy = self::typy($this->vykop($s, new Position(10, 7), [3, 1, 1, 3, 3, 3])['events']);

        self::assertContains('kick_off_return', $typy);
        self::assertLessThan(array_search('kickoff_table', $typy, true), array_search('kick_off_return', $typy, true), 'před hodem na tabulku');
    }

    /** Hráč na lajně (x 12) ani v soupeřově tackle zóně se nepohne; pohne se jiný (vzdálenější) s Kick-Off Return. */
    public function testNeZLajnyANeZeZonySoupere(): void
    {
        $s = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 12, 5, skills: [SkillName::KickOffReturn], id: 1)   // na lajně, mimo zóny, k míči nejblíž
            ->addPlayer(TeamSide::HOME, 9, 9, skills: [SkillName::KickOffReturn], id: 2)
            ->addPlayer(TeamSide::AWAY, 13, 9, id: 3)
            ->addPlayer(TeamSide::AWAY, 10, 10, id: 4)
            ->addPlayer(TeamSide::HOME, 5, 3, skills: [SkillName::KickOffReturn], id: 5)
            ->build();

        $po = $this->vykop($s, new Position(10, 7), [3, 1, 1, 3, 3, 3])['state'];

        self::assertEquals(new Position(12, 5), $po->requirePlayer(1)->requirePosition(), 'na lajně');
        self::assertEquals(new Position(9, 9), $po->requirePlayer(2)->requirePosition(), 'v zóně hráče 4');
        self::assertNotEquals(new Position(5, 3), $po->requirePlayer(5)->requirePosition(), 'způsobilý se pohnul');
    }

    /** Touchback (míč dopadne do kopající poloviny): Kick-Off Return se nepoužije. */
    public function testNePriTouchbacku(): void
    {
        $s = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 9, 7, skills: [SkillName::KickOffReturn], id: 1)
            ->addPlayer(TeamSide::AWAY, 20, 7, id: 2)
            ->build();

        // D8 3, D6 5 z (10,7) ⇒ (15,7) v kopající polovině ⇒ touchback
        $r = $this->vykop($s, new Position(10, 7), [3, 5, 1, 3]);

        self::assertNotContains('kick_off_return', self::typy($r['events']));
        self::assertContains('touchback', self::typy($r['events']));
    }

    /** Jen jeden hráč za výkop, i když jich Kick-Off Return má víc. */
    public function testJenJedenHrac(): void
    {
        $s = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 6, 4, skills: [SkillName::KickOffReturn], id: 1)
            ->addPlayer(TeamSide::HOME, 6, 10, skills: [SkillName::KickOffReturn], id: 2)
            ->addPlayer(TeamSide::AWAY, 20, 7, id: 3)
            ->build();

        $typy = self::typy($this->vykop($s, new Position(10, 7), [3, 1, 1, 3, 3, 3])['events']);

        self::assertCount(1, array_filter($typy, static fn(string $t): bool => $t === 'kick_off_return'));
    }
    /**
     * Volba pole (AI, jako C++): blíž míči má přednost před „mimo zónu“ — (12,7) u míče v zóně hráče hostů na (13,7)
     * před (11,7) o pole dál bez zóny, i když (11,7) najde prohledávání dřív (o krok méně).
     */
    public function testBlizMiciPredMimoZonu(): void
    {
        $s = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 9, 7, skills: [SkillName::KickOffReturn], id: 1)
            ->addPlayer(TeamSide::AWAY, 13, 7, id: 2)
            ->build();

        // cíl (10,7), D8 3 = východ, D6 2 ⇒ dopad (12,7) · tabulka 1+3 · odraz D8 3
        $po = $this->vykop($s, new Position(10, 7), [3, 2, 1, 3, 3, 3, 3])['state'];

        self::assertEquals(new Position(12, 7), $po->requirePlayer(1)->requirePosition());
    }

    /** Žádné pole lepší než to, kde stojí (stejně daleko, mimo zóny) ⇒ hráč zůstane (C++ „jen když je lepší než stát“). */
    public function testStejneDobrePoleNeniDuvodKPohybu(): void
    {
        $s = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 9, 7, skills: [SkillName::KickOffReturn], id: 1)
            ->addPronePlayer(TeamSide::HOME, 10, 7, id: 3)   // pole dopadu obsazené ⇒ nic blíž než 1
            ->addPlayer(TeamSide::AWAY, 20, 7, id: 2)
            ->build();

        $r = $this->vykop($s, new Position(8, 7), [3, 2, 1, 3, 3, 3, 3, 3]);

        self::assertEquals(new Position(9, 7), $r['state']->requirePlayer(1)->requirePosition());
        self::assertNotContains('kick_off_return', self::typy($r['events']));
    }

    /**
     * Jen volná pole ve vlastní polovině (ř. 8255-8256 „does not allow the player to cross into the opponent's half“):
     * pole u míče (12,6) obsazují ležící spoluhráči, volné pole o 1 od míče je jen za půlicí čarou (13,5) ⇒ hráč zůstane
     * na své straně, nejblíž 2 pole od míče.
     */
    public function testJenVolnaPoleVeVlastniPolovine(): void
    {
        $b = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 11, 4, skills: [SkillName::KickOffReturn], id: 1)
            ->addPlayer(TeamSide::AWAY, 20, 7, id: 2);
        foreach ([[12, 6], [12, 5], [12, 7], [11, 5], [11, 6], [11, 7]] as $i => [$x, $y]) {
            $b = $b->addPronePlayer(TeamSide::HOME, $x, $y, id: 10 + $i);
        }

        // cíl (10,6), D8 3, D6 2 ⇒ dopad (12,6) na ležícího · tabulka 1+3 · odraz
        $po = $this->vykop($b->build(), new Position(10, 6), [3, 2, 1, 3, 3, 3, 3, 3])['state'];
        $kde = $po->requirePlayer(1)->requirePosition();

        self::assertLessThanOrEqual(12, $kde->getX(), 'nepřešel do soupeřovy poloviny');
        self::assertSame(2, $kde->distanceTo(new Position(12, 6)));
    }
    /**
     * Do zóny soupeře vstoupit smí, dál z ní ne (jako C++ `kickoffReturnSquares`): ležící spoluhráči zavřou cestu kolem,
     * jediná cesta k míči (11,7) vede zónou hráče hostů na (13,9) — hráč skončí v zóně na (12,9), dál nejde.
     */
    public function testZeZonySoupereDalNejde(): void
    {
        $b = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 11, 10, skills: [SkillName::KickOffReturn], id: 1)
            ->addPlayer(TeamSide::AWAY, 13, 9, id: 2);
        foreach ([[11, 9], [10, 9], [10, 10], [10, 11]] as $i => [$x, $y]) {
            $b = $b->addPronePlayer(TeamSide::HOME, $x, $y, id: 10 + $i);
        }

        // cíl (10,7), D8 3, D6 1 ⇒ dopad (11,7) · tabulka 1+3 · odraz
        $po = $this->vykop($b->build(), new Position(10, 7), [3, 1, 1, 3, 3, 3, 3, 3])['state'];

        self::assertEquals(new Position(12, 9), $po->requirePlayer(1)->requirePosition());
    }
}
