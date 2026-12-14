<?php

declare(strict_types=1);

namespace App\Tests\Engine;

use App\DTO\GameState;
use App\Engine\ActionResolver;
use App\Engine\FixedDiceRoller;
use App\Enum\ActionType;
use App\Enum\GamePhase;
use App\Enum\TeamSide;
use PHPUnit\Framework\TestCase;

/**
 * Touchback jako otázka kouči přijímajících (review 12. 12. 2026 M3, uživatel 14. 12. „1 ano“). Ř. 280-282: „the receiving
 * coach is awarded a 'touchback' and must give the ball to any player in his team“ — dřív volila AI i za člověka.
 * Přijímají domácí (člověk), kopou hosté (AI). Výkop: cíl (6,7), D8 3 a D6 6 ⇒ dopad (12,7) prázdné, tabulka 1+3,
 * odraz D8 3 ⇒ (13,7) v polovině kopajících ⇒ touchback.
 */
final class TouchbackKoucTest extends TestCase
{
    private const array KOSTKY = [3, 6, 1, 3, 3];

    private static function rozestaveno(): GameState
    {
        $b = (new GameStateBuilder())->withPhase(GamePhase::SETUP)->withActiveTeam(TeamSide::HOME);
        foreach ([[12, 4], [12, 5], [12, 9], [8, 2], [8, 12], [5, 9], [9, 7], [10, 3], [10, 11]] as [$x, $y]) {
            $b = $b->addPlayer(TeamSide::HOME, $x, $y);
        }
        $b = $b->addPlayer(TeamSide::HOME, 3, 7, id: 60)->addPlayer(TeamSide::HOME, 5, 5, id: 61);
        foreach ([[13, 4], [13, 5], [13, 9], [16, 2], [16, 4], [16, 10], [16, 12], [19, 5], [19, 9], [22, 7], [18, 7]] as [$x, $y]) {
            $b = $b->addPlayer(TeamSide::AWAY, $x, $y);
        }

        return $b->withBallOffPitch()->build()->withKickingTeam(TeamSide::AWAY);
    }

    /** @param list<TeamSide> $lide */
    private static function resolver(array $lide): ActionResolver
    {
        $r = new ActionResolver(new FixedDiceRoller([...self::KOSTKY, ...array_fill(0, 40, 4)]));
        $r->setHumanSides($lide);

        return $r;
    }

    private static function otazka(): GameState
    {
        return self::resolver([TeamSide::HOME])->resolve(self::rozestaveno(), ActionType::END_SETUP, [])->getNewState();
    }

    public function testKoucDostaneNabidkuVsechStojicich(): void
    {
        $q = self::otazka();
        $otazka = $q->getPendingVolba();

        self::assertNotNull($otazka, 'fixtura: touchback');
        self::assertSame('touchback', $otazka->getDruh());
        self::assertCount(11, $otazka->getOptions(), 'každý stojící hráč přijímajících');
        self::assertContains(['playerId' => 61], $otazka->getOptions());
        self::assertSame(['playerId' => 60], $otazka->getSuggested(), 'AI: nejhlubší');
        self::assertFalse($otazka->smiOdmitnout(), 'míč dát musí');
        self::assertNull($q->getBall()->getCarrierId());
        self::assertNotSame([], PravidlaHry::nove()->validate($q, ActionType::RESOLVE_VOLBA, ['use' => false]), 'nedat nejde');
        self::assertNotSame([], PravidlaHry::nove()->validate($q, ActionType::RESOLVE_VOLBA, ['use' => true, 'playerId' => 999]));
    }

    /** Kouč dá míč jinému hráči, než by zvolila AI — i přes uložený stav (web). */
    public function testMicDostaneZvolenyHrac(): void
    {
        $po = self::resolver([TeamSide::HOME])
            ->resolve(GameState::fromArray(self::otazka()->toArray()), ActionType::RESOLVE_VOLBA, ['use' => true, 'playerId' => 61])
            ->getNewState();

        self::assertNull($po->getPendingVolba());
        self::assertSame(61, $po->getBall()->getCarrierId());
        self::assertSame(GamePhase::PLAY, $po->getPhase());
    }

    /** AI přijímajících se neptá (pozitivní kontrola k otázce): míč nejhlubšímu. */
    public function testAiSeNepta(): void
    {
        $s = self::resolver([])->resolve(self::rozestaveno(), ActionType::END_SETUP, [])->getNewState();

        self::assertNull($s->getPendingVolba());
        self::assertSame(60, $s->getBall()->getCarrierId());
    }
}
