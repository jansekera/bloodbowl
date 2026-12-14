<?php

declare(strict_types=1);

namespace App\Tests\Engine;

use App\Engine\ActionResolver;
use App\Engine\FixedDiceRoller;
use App\Enum\ActionType;
use App\Enum\PlayerState;
use App\Enum\SkillName;
use App\Enum\TeamSide;
use App\ValueObject\Position;
use PHPUnit\Framework\TestCase;

final class BallAndChainTest extends TestCase
{
    /**
     * B&C player moves randomly using D8 scatter for each MA point.
     * MA=3, rolls: D8=3(E), D8=3(E), D8=3(E) → moves 3 squares East.
     */
    public function testMovementUsesThrowInTemplate(): void
    {
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 7, movement: 3, id: 1, skills: [SkillName::BallAndChain])
            ->withBallOffPitch()
            ->build();

        // Sablona + D6 (r. 7829-7833): bez soupere vychozi natoceni +x, D6 3 = rovne
        $dice = new FixedDiceRoller([3, 3, 3]);
        $resolver = new ActionResolver($dice);
        $result = $resolver->resolve($state, ActionType::BALL_AND_CHAIN, ['playerId' => 1]);

        self::assertTrue($result->isSuccess());
        self::assertFalse($result->isTurnover());

        $newState = $result->getNewState();
        $pos = $newState->requirePlayer(1)->requirePosition();
        self::assertEquals(8, $pos->getX());
        self::assertEquals(7, $pos->getY());

        $types = array_map(fn($e) => $e->getType(), $result->getEvents());
        $moveCount = count(array_filter($types, fn($t) => $t === 'ball_and_chain_move'));
        self::assertEquals(3, $moveCount);
    }

    /**
     * Auto-block when B&C moves into occupied square.
     */
    /** Blokuje ze SVEHO pole a po odtlaceni povinne postoupi (r. 7840-7847). */
    public function testAutoBlockFromOwnSquareThenFollowUp(): void
    {
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 7, movement: 1, id: 1, skills: [SkillName::BallAndChain])
            ->addPlayer(TeamSide::AWAY, 6, 7, id: 2)
            ->withBallOffPitch()
            ->build();

        // D6 3 => rovne na (6,7); ST 3 proti 3 = 1 kostka: 6 = Defender Down; brneni 4+4
        $result = (new ActionResolver(new FixedDiceRoller([3, 6, 4, 4])))->resolve($state, ActionType::BALL_AND_CHAIN, ['playerId' => 1]);

        $types = array_map(fn($e) => $e->getType(), $result->getEvents());
        self::assertContains('ball_and_chain_block', $types);
        $bnc = $result->getNewState()->requirePlayer(1)->requirePosition();
        $obet = $result->getNewState()->requirePlayer(2)->requirePosition();
        self::assertSame([6, 7], [$bnc->getX(), $bnc->getY()], 'follow-up na uvolnene pole');
        // odtlacen od B&C na jedno z trojice poli za nim (volbu dela spolecne `resolvePushback`)
        self::assertSame(7, $obet->getX(), 'odtlacen od pole B&C, ne z tehoz pole');
        self::assertLessThanOrEqual(1, abs($obet->getY() - 7));
    }

    /** Silny B&C hazi kostky podle sily (r. 7840-7842): ST 7 proti 3 = 3 kostky, voli utocnik. */
    public function testBlockUsesStrengthDice(): void
    {
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 7, movement: 1, strength: 7, id: 1, skills: [SkillName::BallAndChain])
            ->addPlayer(TeamSide::AWAY, 6, 7, strength: 3, id: 2)
            ->withBallOffPitch()
            ->build();

        // D6 3; tri kostky 1, 1, 6 => B&C vybere Defender Down; brneni 4+4
        $result = (new ActionResolver(new FixedDiceRoller([3, 1, 1, 6, 4, 4])))->resolve($state, ActionType::BALL_AND_CHAIN, ['playerId' => 1]);

        self::assertSame(PlayerState::STANDING, $result->getNewState()->requirePlayer(1)->getState(), 's jednou kostkou (1) by lezel');
        self::assertSame(PlayerState::PRONE, $result->getNewState()->requirePlayer(2)->getState());
    }

    /** Lezici v ceste: odtlacit + brneni misto bloku (r. 7843-7845), pak follow-up. */
    public function testProneOccupantIsPushedAndArmourRolled(): void
    {
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 7, movement: 1, id: 1, skills: [SkillName::BallAndChain])
            ->addPronePlayer(TeamSide::AWAY, 6, 7, id: 2)
            ->addPlayer(TeamSide::AWAY, 9, 7, id: 3) // stojici souper v +x => natoceni +x
            ->withBallOffPitch()
            ->build();

        // D6 3 => rovne na (6,7) s lezicim; brneni 6+6 prolomeno; zraneni 3+3 => stunned
        $result = (new ActionResolver(new FixedDiceRoller([3, 6, 6, 3, 3])))->resolve($state, ActionType::BALL_AND_CHAIN, ['playerId' => 1]);

        $types = array_map(fn($e) => $e->getType(), $result->getEvents());
        self::assertNotContains('block', $types, 'na lezici se neblokuje');
        $obet = $result->getNewState()->requirePlayer(2);
        self::assertSame(PlayerState::STUNNED, $obet->getState());
        self::assertSame(7, $obet->requirePosition()->getX());
        self::assertLessThanOrEqual(1, abs($obet->requirePosition()->getY() - 7));
    }

    /**
     * B&C player moving off-pitch is KO'd.
     */
    /** Mimo hriste = dav jako po vytlaceni (r. 7835-7837): hod na zraneni, Stunned = KO (r. 7849-7850). */
    public function testOffPitchIsCrowdInjuryAndStunnedCountsAsKo(): void
    {
        // Roh (0,0): kazde natoceni ma aspon jedno pole mimo; vychozi +x, D6 1 = (1,-1) mimo
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 0, 0, movement: 3, id: 1, skills: [SkillName::BallAndChain])
            ->withBallOffPitch()
            ->build();

        // D6 1 => dav; zraneni 3+3 = 6 => Stunned => u B&C KO
        $result = (new ActionResolver(new FixedDiceRoller([1, 3, 3])))->resolve($state, ActionType::BALL_AND_CHAIN, ['playerId' => 1]);

        $types = array_map(fn($e) => $e->getType(), $result->getEvents());
        self::assertContains('crowd_surf', $types);
        self::assertContains('injury_roll', $types, 'dav hazi na zraneni, ne automaticke KO');
        $player = $result->getNewState()->requirePlayer(1);
        self::assertSame(PlayerState::KO, $player->getState());
        self::assertNull($player->getPosition());
        self::assertFalse($result->isTurnover(), 'zraneni davem neni turnover (r. 369-370)');
    }

    /**
     * Z davu (ř. 7815-7816) je hráč mimo hřiště, i když kouč-člověk odloží lékárníka: KO (4+4 = 8) se jinak nechává na
     * poli do rozhodnutí (P206 b). Lékárník se nabídne.
     */
    public function testDavKoSOdlozenymLekarnikemJeMimoHriste(): void
    {
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 0, 0, movement: 3, id: 1, skills: [SkillName::BallAndChain])
            ->withBallOffPitch()
            ->build();
        $r = new ActionResolver(new FixedDiceRoller([1, 4, 4]));
        $r->setHumanSides([TeamSide::HOME]);

        // kouč natočí šablonu k pravé koncové zóně (+x): D6 1 = (1,-1) mimo hřiště
        $q = $r->resolve($state, ActionType::BALL_AND_CHAIN, ['playerId' => 1])->getNewState();
        $po = $r->resolve($q, ActionType::RESOLVE_VOLBA, ['use' => true, 'playerId' => 1, 'dx' => 1, 'dy' => 0])->getNewState();

        self::assertSame(PlayerState::KO, $po->requirePlayer(1)->getState());
        self::assertNull($po->requirePlayer(1)->getPosition());
        self::assertNotNull($po->getPendingApothecary(), 'fixtura: lékárník odložen na kouče');
    }

    /** Natoceni k nejblizsimu stojicimu souperi (rozhodnuti uzivatele 25.09.). */
    public function testTemplateFacesNearestStandingOpponent(): void
    {
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 7, movement: 1, id: 1, skills: [SkillName::BallAndChain])
            ->addPlayer(TeamSide::AWAY, 5, 11, id: 2)
            ->withBallOffPitch()
            ->build();

        // D6 3 = rovne ve smeru natoceni; soupere je v +y => (5,8)
        $result = (new ActionResolver(new FixedDiceRoller([3])))->resolve($state, ActionType::BALL_AND_CHAIN, ['playerId' => 1]);

        $pos = $result->getNewState()->requirePlayer(1)->requirePosition();
        self::assertSame([5, 8], [$pos->getX(), $pos->getY()]);
    }

    /** ... a vyhnout se nasim stojicim (rozhodnuti uzivatele 25.09.). */
    public function testTemplateAvoidsOwnStandingPlayers(): void
    {
        // soupere v +x, ale primo pred nim nas hrac => rovne do +x by blokoval vlastniho
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 7, movement: 1, id: 1, skills: [SkillName::BallAndChain])
            ->addPlayer(TeamSide::HOME, 6, 7, id: 2)
            ->addPlayer(TeamSide::AWAY, 9, 7, id: 3)
            ->withBallOffPitch()
            ->build();

        $result = (new ActionResolver(new FixedDiceRoller([3])))->resolve($state, ActionType::BALL_AND_CHAIN, ['playerId' => 1]);

        $types = array_map(fn($e) => $e->getType(), $result->getEvents());
        self::assertNotContains('ball_and_chain_block', $types, 'nesmi narazit do vlastniho');
    }

    /** Sraženy pri bloku: rovnou zraneni BEZ brneni (r. 7848-7849) a turnover (r. 368). */
    public function testKnockedDownBallAndChainRollsInjuryWithoutArmourAndTurnsOver(): void
    {
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 7, movement: 1, id: 1, skills: [SkillName::BallAndChain])
            ->addPlayer(TeamSide::AWAY, 6, 7, id: 2)
            ->withBallOffPitch()
            ->build();

        // D6 3 => rovne do (6,7) na soupere; blok 1 = Attacker Down, týmový přehoz (P366b: běžný blok) zase 1; zraneni
        //   4+4 = 8 => KO
        $result = (new ActionResolver(new FixedDiceRoller([3, 1, 1, 4, 4])))->resolve($state, ActionType::BALL_AND_CHAIN, ['playerId' => 1]);

        $brneniBnc = array_filter(
            $result->getEvents(),
            fn($e) => $e->getType() === 'armour_roll' && ($e->getData()['playerId'] ?? null) === 1,
        );
        self::assertSame([], $brneniBnc, 'u B&C se na brneni nehazi');
        self::assertSame(PlayerState::KO, $result->getNewState()->requirePlayer(1)->getState());
        self::assertTrue($result->isTurnover());
    }

    /**
     * B&C players can ONLY use BALL_AND_CHAIN action.
     */
    public function testCannotTakeNormalActions(): void
    {
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 7, id: 1, skills: [SkillName::BallAndChain])
            ->addPlayer(TeamSide::AWAY, 6, 7, id: 2) // adjacent enemy
            ->withBallOffPitch()
            ->build();

        $rulesEngine = PravidlaHry::nove();
        $actions = $rulesEngine->getAvailableActions($state);

        $player1Actions = array_filter($actions, fn($a) => ($a['playerId'] ?? null) === 1);
        $types = array_map(fn($a) => $a['type'], $player1Actions);

        self::assertContains('ball_and_chain', $types);
        self::assertNotContains('move', $types);
        self::assertNotContains('block', $types);
    }

    /**
     * Ball bounces when B&C player enters ball square (cannot pick up).
     */
    public function testBallBouncesOnBallSquare(): void
    {
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 7, movement: 1, id: 1, skills: [SkillName::BallAndChain])
            ->withBallOnGround(6, 7) // ball on square B&C will move to
            ->build();

        // D8=3 (East) → moves to (6,7) where ball is
        // Ball bounce: D8=1 (North) → (6,6)
        $dice = new FixedDiceRoller([3, 1]);
        $resolver = new ActionResolver($dice);
        $result = $resolver->resolve($state, ActionType::BALL_AND_CHAIN, ['playerId' => 1]);

        $types = array_map(fn($e) => $e->getType(), $result->getEvents());
        self::assertContains('ball_bounce', $types);

        $newState = $result->getNewState();
        // Ball should not be carried by B&C player
        self::assertNotEquals(1, $newState->getBall()->getCarrierId());
    }

    /**
     * B&C player is marked as acted after movement.
     */
    public function testMarkedAsActedAfterMovement(): void
    {
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 7, movement: 1, id: 1, skills: [SkillName::BallAndChain])
            ->withBallOffPitch()
            ->build();

        $dice = new FixedDiceRoller([3]);
        $resolver = new ActionResolver($dice);
        $result = $resolver->resolve($state, ActionType::BALL_AND_CHAIN, ['playerId' => 1]);

        $player = $result->getNewState()->requirePlayer(1);
        self::assertTrue($player->hasActed());
        self::assertTrue($player->hasMoved());
    }
    /**
     * Volba strany kostky (rozhodnutí uživatele 25. 9.; ř. 633-634 volí silnější): proti VLASTNÍMU bere B&C, co nejméně
     * ublíží (Pushed před Defender Down); proti soupeři, když volí B&C, nejlepší pro něj; když volí silnější soupeř, nejhorší.
     *
     * @return array<string, array{list<\App\Enum\BlockDiceFace>, bool, bool, int}>
     */
    public static function volbaStrany(): array
    {
        $f = \App\Enum\BlockDiceFace::class;

        return [
            'vlastní: Pushed před Defender Down' => [[$f::DEFENDER_DOWN, $f::PUSHED], true, true, 1],
            'soupeř, volí B&C: Defender Down' => [[$f::ATTACKER_DOWN, $f::DEFENDER_DOWN], false, true, 1],
            'soupeř, volí soupeř: Attacker Down' => [[$f::DEFENDER_DOWN, $f::ATTACKER_DOWN], false, false, 1],
        ];
    }

    /** @param list<\App\Enum\BlockDiceFace> $kostky */
    #[\PHPUnit\Framework\Attributes\DataProvider('volbaStrany')]
    public function testVolbaStrany(array $kostky, bool $vlastni, bool $volibnc, int $index): void
    {
        // P366b (14. 12. 2026): blok B&C jde běžným vyhodnocením ⇒ volba strany je `BlockHandler::autoChooseBlockDie`
        //   (dřív vlastní `BallAndChainHandler::vyberStranu`); spoluhráč = nejmírnější kostka
        $s = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 7, id: 1, skills: [SkillName::BallAndChain])
            ->addPlayer(TeamSide::AWAY, 6, 7, id: 2)
            ->addPlayer(TeamSide::HOME, 5, 8, id: 3)
            ->withBallOffPitch()
            ->build();
        $blok = (new \ReflectionProperty(ActionResolver::class, 'blockHandler'))->getValue(new ActionResolver(new FixedDiceRoller([])));
        self::assertInstanceOf(\App\Engine\Action\BlockHandler::class, $blok);
        $volba = new \ReflectionMethod($blok, 'autoChooseBlockDie');

        self::assertSame($index, $volba->invoke($blok, $kostky, $volibnc, $s->requirePlayer(1), $s->requirePlayer($vlastni ? 3 : 2), false, $s));
    }

    /**
     * Defender Down vytlačí cíl do davu (ř. 651-654): dav ho zbije (hod na zranění), na hřišti už sražen není — žádný
     * hod na brnění. B&C na (5,1), soupeř na okraji (5,0): natočení k němu, D6 3 rovně; kostka 6; zranění 3+3 = rezervy.
     */
    public function testVytlacenyDoDavuUzNeniSrazen(): void
    {
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 1, movement: 1, id: 1, skills: [SkillName::BallAndChain])
            ->addPlayer(TeamSide::AWAY, 5, 0, id: 2)
            ->withBallOffPitch()
            ->build();

        $result = (new ActionResolver(new FixedDiceRoller([3, 6, 3, 3, 4, 4, 4, 4])))->resolve($state, ActionType::BALL_AND_CHAIN, ['playerId' => 1]);
        $types = array_map(fn($e) => $e->getType(), $result->getEvents());

        self::assertContains('crowd_surf', $types, 'fixtura: vytlačen do davu');
        self::assertNotContains('armour_roll', $types);
        self::assertNull($result->getNewState()->requirePlayer(2)->getPosition());
    }
    /**
     * Natočení šablony volí kouč (ř. 7810-7812 „place the throw-in template … facing up or down the pitch or towards either
     * sideline“; uživatel 12. 12. „1 ano“): čtyři směry, doporučení AI, „nepoužít“ nejde. Zvolený směr platí: B&C na
     * (5,7) natočený k horní postranní čáře, D6 3 = rovně ⇒ (5,6) (AI by šla k soupeři na +x).
     */
    public function testNatoceniVoliKouc(): void
    {
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 7, movement: 1, id: 1, skills: [SkillName::BallAndChain])
            ->addPlayer(TeamSide::AWAY, 9, 7, id: 2)
            ->withBallOffPitch()
            ->build();
        $r = new ActionResolver(new FixedDiceRoller([3]));
        $r->setHumanSides([TeamSide::HOME]);

        $q = $r->resolve($state, ActionType::BALL_AND_CHAIN, ['playerId' => 1])->getNewState();
        $otazka = $q->getPendingVolba();

        self::assertNotNull($otazka);
        self::assertSame('bnc_smer', $otazka->getDruh());
        self::assertCount(4, $otazka->getOptions());
        self::assertSame(['playerId' => 1, 'dx' => 1, 'dy' => 0], $otazka->getSuggested(), 'AI k soupeři');
        self::assertNotSame([], PravidlaHry::nove()->validate($q, ActionType::RESOLVE_VOLBA, ['use' => false]), 'natočit se musí');

        $po = $r->resolve($q, ActionType::RESOLVE_VOLBA, ['use' => true, 'playerId' => 1, 'dx' => 0, 'dy' => -1])->getNewState();
        self::assertEquals(new Position(5, 6), $po->requirePlayer(1)->requirePosition());
    }
}
