<?php

declare(strict_types=1);

namespace App\Tests\Engine;

use App\DTO\GameState;
use App\DTO\PendingBlockDTO;
use App\DTO\PendingRerollDTO;
use App\DTO\ReplayContext;
use App\Engine\RulesEngine;
use App\Enum\ActionType;
use App\Enum\BlockDiceFace;
use App\Enum\GamePhase;
use App\Enum\RollType;
use App\Enum\SkillName;
use App\Enum\TeamSide;
use PHPUnit\Framework\TestCase;

/**
 * P339 (mutační testy RulesEngine 10. 12. 2026): `RulesEngine::validate` mimo otázky kouči — ohlášený blitz,
 * čekající blok a přehoz, příprava, a akce, které se dřív validovaly bez testu (Hypnotic Gaze, Ball & Chain).
 */
final class ValidaceAkciTest extends TestCase
{
    private const string JEN_BLITZ = 'A player who declared a Blitz may only move and make one block';

    private static function stav(): GameState
    {
        return (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, id: 1)
            ->addPlayer(TeamSide::HOME, 5, 9, id: 3)
            ->addPlayer(TeamSide::AWAY, 6, 5, id: 2)
            ->withBallOffPitch()
            ->build();
    }

    /** Ohlášený blitzující smí jen chodit a dát jednu ránu (ř. 346-349); ostatních se omezení netýká. */
    public function testOhlasenyBlitzujiciSmiJenPohybABlitz(): void
    {
        $pravidla = PravidlaHry::nove();
        $s = self::stav()->withDeclaredBlitzer(1);

        self::assertSame([self::JEN_BLITZ], $pravidla->validate($s, ActionType::FOUL, ['playerId' => 1, 'targetId' => 2]));
        self::assertSame([self::JEN_BLITZ], $pravidla->validate($s, ActionType::BLOCK, ['playerId' => 1, 'targetId' => 2]));
        self::assertNotContains(self::JEN_BLITZ, $pravidla->validate($s, ActionType::MOVE, ['playerId' => 1, 'x' => 4, 'y' => 5]));
        self::assertNotContains(self::JEN_BLITZ, $pravidla->validate($s, ActionType::BLITZ, ['playerId' => 1, 'targetId' => 2]));
        self::assertNotContains(self::JEN_BLITZ, $pravidla->validate($s, ActionType::FOUL, ['playerId' => 3, 'targetId' => 2]));
        self::assertNotContains(self::JEN_BLITZ, $pravidla->validate(self::stav(), ActionType::FOUL, ['playerId' => 1, 'targetId' => 2]));
        // akce bez hráče (konec tahu) omezení neřeší — ohlášení blitzu tah nezamyká
        self::assertSame([], $pravidla->validate($s, ActionType::END_TURN, []));
    }

    /** Ohlášení blitzu bez cíle (ř. 346-349): podruhé už ne — ohlášený má blitz rozjetý. */
    public function testBlitzBezCileJenJednou(): void
    {
        $pravidla = PravidlaHry::nove();

        self::assertSame([], $pravidla->validate(self::stav(), ActionType::BLITZ, ['playerId' => 1]));
        self::assertSame(['Blitz already declared'], $pravidla->validate(self::stav()->withDeclaredBlitzer(1), ActionType::BLITZ, ['playerId' => 1]));
    }

    /** Blokovat jde jen souseda (ř. 539-540). */
    public function testBlokJenSouseda(): void
    {
        $pravidla = PravidlaHry::nove();

        self::assertSame([], $pravidla->validate(self::stav(), ActionType::BLOCK, ['playerId' => 1, 'targetId' => 2]));
        self::assertSame(['Target must be adjacent to block'], $pravidla->validate(self::stav(), ActionType::BLOCK, ['playerId' => 3, 'targetId' => 2]));
    }

    public function testPrehozKostekBlokuJenNadCekajicimBlokem(): void
    {
        $pravidla = PravidlaHry::nove();
        $blok = self::stav()->withPendingBlock(new PendingBlockDTO(1, 2, [BlockDiceFace::PUSHED], true, false, false, false, true));

        self::assertSame([], $pravidla->validate($blok, ActionType::REROLL_BLOCK, []));
        self::assertSame(['No pending block to resolve'], $pravidla->validate(self::stav(), ActionType::REROLL_BLOCK, []));
        self::assertSame(['Must resolve pending block first'], $pravidla->validate($blok, ActionType::END_TURN, []));
    }

    public function testOdpovedNaPrehozJenNadCekajicimPrehozem(): void
    {
        $pravidla = PravidlaHry::nove();
        $prehoz = self::stav()->withPendingReroll(new PendingRerollDTO(RollType::DODGE, 1, 4, 2, false, true, 6, 6, new ReplayContext(ActionType::MOVE, ['playerId' => 1])));

        self::assertSame([], $pravidla->validate($prehoz, ActionType::RESOLVE_REROLL, ['useReroll' => true]));
        self::assertSame(['No pending reroll to resolve'], $pravidla->validate(self::stav(), ActionType::RESOLVE_REROLL, []));
        self::assertSame(['Must resolve pending reroll first'], $pravidla->validate($prehoz, ActionType::END_TURN, []));
    }

    public function testAutomatickaPripravaJenVPriprave(): void
    {
        $pravidla = PravidlaHry::nove();
        $priprava = (new GameStateBuilder())->withPhase(GamePhase::SETUP)->build();

        self::assertSame([], $pravidla->validate($priprava, ActionType::AUTO_SETUP, []));
        self::assertSame(['Can only set up players during setup phase'], $pravidla->validate(self::stav(), ActionType::AUTO_SETUP, []));
    }

    /** Hypnotic Gaze (ř. 8178-8190): každá chyba požadavku zvlášť. */
    public function testHypnotickyPohledChyby(): void
    {
        $pravidla = PravidlaHry::nove();
        $s = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, skills: [SkillName::HypnoticGaze], id: 1)
            ->addPlayer(TeamSide::AWAY, 6, 5, skills: [SkillName::HypnoticGaze], id: 2)
            ->withBallOffPitch()
            ->build();

        self::assertSame([], $pravidla->validate($s, ActionType::HYPNOTIC_GAZE, ['playerId' => 1, 'targetId' => 2]));
        self::assertSame(['playerId is required'], $pravidla->validate($s, ActionType::HYPNOTIC_GAZE, ['targetId' => 2]));
        self::assertSame(['targetId is required'], $pravidla->validate($s, ActionType::HYPNOTIC_GAZE, ['playerId' => 1]));
        self::assertSame(['Player 99 not found'], $pravidla->validate($s, ActionType::HYPNOTIC_GAZE, ['playerId' => 99, 'targetId' => 2]));
        self::assertSame(['Can only use Hypnotic Gaze with players from the active team'], $pravidla->validate($s, ActionType::HYPNOTIC_GAZE, ['playerId' => 2, 'targetId' => 1]));
        $jednal = $s->withPlayer($s->requirePlayer(1)->withHasActed(true)->withHasMoved(true));
        self::assertSame(['Player cannot act'], $pravidla->validate($jednal, ActionType::HYPNOTIC_GAZE, ['playerId' => 1, 'targetId' => 2]));
    }

    /** Ball & Chain (ř. 7809-7826): každá chyba požadavku zvlášť. */
    public function testBallAndChainChyby(): void
    {
        $pravidla = PravidlaHry::nove();
        $s = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, skills: [SkillName::BallAndChain], id: 1)
            ->addPlayer(TeamSide::AWAY, 9, 5, skills: [SkillName::BallAndChain], id: 2)
            ->withBallOffPitch()
            ->build();

        self::assertSame([], $pravidla->validate($s, ActionType::BALL_AND_CHAIN, ['playerId' => 1]));
        self::assertSame(['playerId is required'], $pravidla->validate($s, ActionType::BALL_AND_CHAIN, []));
        self::assertSame(['Player 99 not found'], $pravidla->validate($s, ActionType::BALL_AND_CHAIN, ['playerId' => 99]));
        self::assertSame(['Can only use Ball & Chain with players from the active team'], $pravidla->validate($s, ActionType::BALL_AND_CHAIN, ['playerId' => 2]));
        $jednal = $s->withPlayer($s->requirePlayer(1)->withHasActed(true)->withHasMoved(true));
        self::assertSame(['Player cannot act'], $pravidla->validate($jednal, ActionType::BALL_AND_CHAIN, ['playerId' => 1]));
    }

    /** Hypnotic Gaze a Ball & Chain se validují vlastní metodou — hráč bez skillu je odmítnut chybou, ne výjimkou. */
    public function testGazeABallAndChainBezSkilluOdmitnuty(): void
    {
        $pravidla = PravidlaHry::nove();

        self::assertNotSame([], $pravidla->validate(self::stav(), ActionType::HYPNOTIC_GAZE, ['playerId' => 1, 'targetId' => 2]));
        self::assertNotSame([], $pravidla->validate(self::stav(), ActionType::BALL_AND_CHAIN, ['playerId' => 1]));
    }
}
