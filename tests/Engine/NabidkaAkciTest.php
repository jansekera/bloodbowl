<?php

declare(strict_types=1);

namespace App\Tests\Engine;

use App\DTO\GameState;
use App\Engine\RulesEngine;
use App\Enum\GamePhase;
use App\Enum\SkillName;
use App\Enum\TeamSide;
use PHPUnit\Framework\TestCase;

/**
 * P339 (mutační testy RulesEngine 10. 12. 2026): nabídka akcí (`getAvailableActions`) — z ní volí AI kouči a web
 * kreslí tlačítka. Každá akce jde ke správnému hráči (`playerId`), týmové akce jednou za kolo (ř. 414-427), Ball &
 * Chain jen svou akci (ř. 7809-7810), bomba bez pohybu předem (ř. 7953-7954).
 * Hráči HOME mají nižší id než ti, kdo jsou za nimi v seznamu — hráč, u kterého smyčka končí (`continue`), nesmí
 * vzít nabídku dalším.
 */
final class NabidkaAkciTest extends TestCase
{
    /** @return list<string> „typ:hráč“ (nebo jen „typ“) */
    private function nabidka(GameState $s): array
    {
        return array_map(
            static fn(array $a): string => isset($a['playerId']) ? "{$a['type']}:{$a['playerId']}" : $a['type'],
            (PravidlaHry::nove())->getAvailableActions($s),
        );
    }

    public function testOhlasenyBlitzujiciJenPohybABlitzAOstatniDalHraji(): void
    {
        $s = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, id: 1)
            ->addPlayer(TeamSide::HOME, 5, 10, id: 3)
            ->addPlayer(TeamSide::AWAY, 6, 5, id: 2)
            ->withBallOffPitch()
            ->build()
            ->withDeclaredBlitzer(1);
        $n = $this->nabidka($s);

        self::assertContains('move:1', $n);
        self::assertContains('blitz:1', $n);
        self::assertNotContains('block:1', $n, 'ohlášený blitzující neblokuje akcí Block');
        self::assertContains('move:3', $n, 'další hráč dál nabídku má');
    }

    public function testOhlasenyBlitzujiciPoPohybuUzPohybNema(): void
    {
        $s = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, id: 1)
            ->addPlayer(TeamSide::AWAY, 6, 5, id: 2)
            ->withBallOffPitch()
            ->build();
        $s = $s->withPlayer($s->requirePlayer(1)->withHasMoved(true))->withDeclaredBlitzer(1);

        self::assertNotContains('move:1', $this->nabidka($s));
    }

    public function testBallAndChainJenSvouAkciAOstatniDalHraji(): void
    {
        $s = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, skills: [SkillName::BallAndChain], id: 1)
            ->addPlayer(TeamSide::HOME, 5, 10, id: 3)
            ->addPlayer(TeamSide::AWAY, 6, 5, id: 2)
            ->withBallOffPitch()
            ->build();
        $n = $this->nabidka($s);

        self::assertContains('ball_and_chain:1', $n);
        self::assertSame([], array_values(array_filter($n, static fn(string $a): bool => str_ends_with($a, ':1') && in_array($a, ['ball_and_chain:1', 'stand_pat:1'], true) === false)));
        self::assertContains('move:3', $n, 'další hráč dál nabídku má');
    }

    public function testMultipleBlockKHraciSeSkillemADvemaSouperi(): void
    {
        $s = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, skills: [SkillName::MultipleBlock], id: 1)
            ->addPlayer(TeamSide::AWAY, 6, 5, id: 2)
            ->addPlayer(TeamSide::AWAY, 6, 6, id: 4)
            ->withBallOffPitch()
            ->build();

        self::assertContains('multiple_block:1', $this->nabidka($s));
    }

    public function testHypnotickyPohledJenSeSkillem(): void
    {
        $s = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, id: 1)
            ->addPlayer(TeamSide::HOME, 5, 9, skills: [SkillName::HypnoticGaze], id: 3)
            ->addPlayer(TeamSide::AWAY, 6, 5, id: 2)
            ->addPlayer(TeamSide::AWAY, 6, 9, id: 4)
            ->withBallOffPitch()
            ->build();
        $n = $this->nabidka($s);

        self::assertContains('hypnotic_gaze:3', $n);
        self::assertNotContains('hypnotic_gaze:1', $n);
    }

    public function testPrihravkaAPodaniJenNosiciNasStrany(): void
    {
        $s = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, id: 1)
            ->addPlayer(TeamSide::HOME, 5, 6, id: 3)
            ->addPlayer(TeamSide::AWAY, 9, 9, id: 2)
            ->withBallCarried(1)
            ->build();
        $n = $this->nabidka($s);
        self::assertContains('pass:1', $n);
        self::assertContains('hand_off:1', $n);

        $souper = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, id: 1)
            ->addPlayer(TeamSide::AWAY, 9, 9, id: 2)
            ->addPlayer(TeamSide::AWAY, 9, 10, id: 4)
            ->withBallCarried(2)
            ->build();
        $n = $this->nabidka($souper);
        self::assertNotContains('pass:2', $n, 'nosič soupeře není na tahu');
        self::assertNotContains('hand_off:2', $n);

        $odehral = $s->withPlayer($s->requirePlayer(1)->withHasActed(true)->withHasMoved(true));
        $n = $this->nabidka($odehral);
        self::assertNotContains('pass:1', $n, 'nosič už jednal');
        self::assertNotContains('hand_off:1', $n);

        $prihrano = $s->withTeamState(TeamSide::HOME, $s->getTeamState(TeamSide::HOME)->withPassUsed());
        self::assertNotContains('pass:1', $this->nabidka($prihrano), 'přihrávka jednou za kolo');
    }

    public function testBombaJenBombardieroviBezPohybu(): void
    {
        $s = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, id: 1)
            ->addPlayer(TeamSide::HOME, 5, 8, skills: [SkillName::Bombardier], id: 3)
            ->addPlayer(TeamSide::AWAY, 9, 9, id: 2)
            ->withBallOffPitch()
            ->build();
        $n = $this->nabidka($s);
        self::assertContains('bomb_throw:3', $n);
        self::assertNotContains('bomb_throw:1', $n);

        $pohnul = $s->withPlayer($s->requirePlayer(3)->withMovedThisTurn(true));
        self::assertNotContains('bomb_throw:3', $this->nabidka($pohnul), 'ř. 7953-7954: před hodem se nesmí hnout');
    }

    public function testHodSpoluhracemJenSeSkillemAZbylaPrihravka(): void
    {
        $s = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, skills: [SkillName::ThrowTeamMate], id: 1)
            ->addPlayer(TeamSide::HOME, 5, 6, skills: [SkillName::RightStuff], id: 3)
            ->addPlayer(TeamSide::HOME, 7, 9, id: 5)
            ->addPlayer(TeamSide::HOME, 7, 10, skills: [SkillName::RightStuff], id: 6)
            ->addPlayer(TeamSide::AWAY, 12, 12, id: 2)
            ->withBallOffPitch()
            ->build();
        $n = $this->nabidka($s);
        self::assertContains('throw_team_mate:1', $n);
        self::assertNotContains('throw_team_mate:5', $n, 'bez skillu Throw Team-Mate');

        $jednal = $s->withPlayer($s->requirePlayer(1)->withHasActed(true)->withHasMoved(true));
        self::assertNotContains('throw_team_mate:1', $this->nabidka($jednal));

        $prihrano = $s->withTeamState(TeamSide::HOME, $s->getTeamState(TeamSide::HOME)->withPassUsed());
        self::assertNotContains('throw_team_mate:1', $this->nabidka($prihrano), 'hod spoluhráčem je přihrávka týmu');
    }

    public function testFaulNeNabizetTomuKdoUzJednal(): void
    {
        $s = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, id: 1)
            ->addPronePlayer(TeamSide::AWAY, 6, 5, id: 2)
            ->withBallOffPitch()
            ->build();
        self::assertContains('foul:1', $this->nabidka($s));

        $jednal = $s->withPlayer($s->requirePlayer(1)->withHasActed(true)->withHasMoved(true));
        self::assertNotContains('foul:1', $this->nabidka($jednal));
    }

    public function testPripravaNabidneKazdehoHraceAutomatAKonec(): void
    {
        $s = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, id: 1)
            ->addPlayer(TeamSide::HOME, 5, 6, id: 3)
            ->withPhase(GamePhase::SETUP)
            ->build();

        self::assertSame(['setup_player:1', 'setup_player:3', 'auto_setup', 'end_setup'], $this->nabidka($s));
    }

    public function testCilePohybuNeznamyNeboNehybnyHracNic(): void
    {
        $s = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, id: 1)
            ->withBallOffPitch()
            ->build();
        $pravidla = PravidlaHry::nove();

        self::assertSame([], $pravidla->getValidMoveTargets($s, 99));
        self::assertNotSame([], $pravidla->getValidMoveTargets($s, 1), 'fixtura: hráč se hnout může');
        self::assertSame([], $pravidla->getValidMoveTargets($s->withPlayer($s->requirePlayer(1)->withHasMoved(true)), 1));
    }
}
