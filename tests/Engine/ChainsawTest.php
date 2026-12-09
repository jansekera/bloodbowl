<?php

declare(strict_types=1);

namespace App\Tests\Engine;

use App\Engine\ActionResolver;
use App\Engine\FixedDiceRoller;
use App\Enum\ActionType;
use App\Enum\PlayerState;
use App\Enum\SkillName;
use App\Enum\TeamSide;
use PHPUnit\Framework\TestCase;

final class ChainsawTest extends TestCase
{
    public function testChainsawArmorBrokenCausesInjury(): void
    {
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, skills: [SkillName::Chainsaw], id: 1)
            ->addPlayer(TeamSide::AWAY, 6, 5, armour: 7, id: 2)
            ->withBallOffPitch()
            ->build();

        // Chainsaw D6 = 2 → attacks defender
        // Armor roll 2D6: 5+4 = 9 > AV7 → broken
        // Injury roll 2D6: 3+3 = 6 → stunned (≤7)
        $dice = new FixedDiceRoller([2, 5, 4, 3, 3]);
        $resolver = new ActionResolver($dice);
        $result = $resolver->resolve($state, ActionType::BLOCK, ['playerId' => 1, 'targetId' => 2]);

        self::assertFalse($result->isTurnover());
        $types = array_map(fn($e) => $e->getType(), $result->getEvents());
        self::assertContains('chainsaw', $types);
        self::assertContains('armour_roll', $types);
        self::assertContains('injury_roll', $types);
        self::assertNotContains('block', $types);

        $defender = $result->getNewState()->requirePlayer(2);
        self::assertSame(PlayerState::STUNNED, $defender->getState());
    }

    public function testChainsawArmorHoldsNoEffect(): void
    {
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, skills: [SkillName::Chainsaw], id: 1)
            ->addPlayer(TeamSide::AWAY, 6, 5, armour: 9, id: 2)
            ->withBallOffPitch()
            ->build();

        // Chainsaw D6 = 3 → attacks defender
        // Armor roll 2D6: 3+3 = 6 ≤ AV9 → holds
        $dice = new FixedDiceRoller([3, 3, 3]);
        $resolver = new ActionResolver($dice);
        $result = $resolver->resolve($state, ActionType::BLOCK, ['playerId' => 1, 'targetId' => 2]);

        self::assertFalse($result->isTurnover());
        $types = array_map(fn($e) => $e->getType(), $result->getEvents());
        self::assertContains('chainsaw', $types);
        self::assertContains('armour_roll', $types);
        self::assertNotContains('injury_roll', $types);

        $defender = $result->getNewState()->requirePlayer(2);
        self::assertSame(PlayerState::STANDING, $defender->getState());
    }

    public function testChainsawHitNeverCausesTurnover(): void
    {
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, skills: [SkillName::Chainsaw], id: 1)
            ->addPlayer(TeamSide::AWAY, 6, 5, armour: 7, id: 2)
            ->withBallOffPitch()
            ->build();

        // Chainsaw D6 = 4, armor 6+6=12 > 7 broken, injury 4+5=9 → KO
        $dice = new FixedDiceRoller([4, 6, 6, 4, 5]);
        $resolver = new ActionResolver($dice);
        $result = $resolver->resolve($state, ActionType::BLOCK, ['playerId' => 1, 'targetId' => 2]);
        self::assertFalse($result->isTurnover());
    }

    public function testChainsawNoPushback(): void
    {
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, skills: [SkillName::Chainsaw], id: 1)
            ->addPlayer(TeamSide::AWAY, 6, 5, armour: 9, id: 2)
            ->withBallOffPitch()
            ->build();

        // Chainsaw D6 = 5, armor holds (3+3=6 ≤ AV9)
        $dice = new FixedDiceRoller([5, 3, 3]);
        $resolver = new ActionResolver($dice);
        $result = $resolver->resolve($state, ActionType::BLOCK, ['playerId' => 1, 'targetId' => 2]);

        $types = array_map(fn($e) => $e->getType(), $result->getEvents());
        self::assertNotContains('push', $types);
        self::assertNotContains('follow_up', $types);

        // Defender still at original position
        $defender = $result->getNewState()->requirePlayer(2);
        self::assertNotNull($defender->getPosition());
        self::assertEquals(6, $defender->requirePosition()->getX());
        self::assertEquals(5, $defender->requirePosition()->getY());
    }

    public function testChainsawKickbackOnRoll1(): void
    {
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, skills: [SkillName::Chainsaw], id: 1)
            ->addPlayer(TeamSide::AWAY, 6, 5, armour: 7, id: 2)
            ->withBallOffPitch()
            ->build();

        // Chainsaw D6 = 1 → kickback!
        // Armor roll on attacker: 5+4 = 9 > AV8 → broken
        // Injury: 3+3 = 6 → stunned
        $dice = new FixedDiceRoller([1, 5, 4, 3, 3]);
        $resolver = new ActionResolver($dice);
        $result = $resolver->resolve($state, ActionType::BLOCK, ['playerId' => 1, 'targetId' => 2]);

        // Srazeny nositel pily = turnover (`rules_bb2016.txt` r. 366-368).
        self::assertTrue($result->isTurnover());
        $types = array_map(fn($e) => $e->getType(), $result->getEvents());
        self::assertContains('chainsaw', $types);
        self::assertContains('chainsaw_kickback', $types);

        // Attacker is injured
        $attacker = $result->getNewState()->requirePlayer(1);
        self::assertSame(PlayerState::STUNNED, $attacker->getState());

        // Defender untouched
        $defender = $result->getNewState()->requirePlayer(2);
        self::assertSame(PlayerState::STANDING, $defender->getState());
    }

    public function testChainsawKickbackArmorHolds(): void
    {
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, skills: [SkillName::Chainsaw], armour: 9, id: 1)
            ->addPlayer(TeamSide::AWAY, 6, 5, armour: 7, id: 2)
            ->withBallOffPitch()
            ->build();

        // Chainsaw D6 = 1 → kickback!
        // Armor roll on attacker: 2+3 = 5 ≤ AV9 → holds
        $dice = new FixedDiceRoller([1, 2, 3]);
        $resolver = new ActionResolver($dice);
        $result = $resolver->resolve($state, ActionType::BLOCK, ['playerId' => 1, 'targetId' => 2]);

        self::assertFalse($result->isTurnover());
        $attacker = $result->getNewState()->requirePlayer(1);
        self::assertSame(PlayerState::STANDING, $attacker->getState());
    }

    /** Zpětný ráz, který brnění nosiče neprorazí, „has no effect“ (ř. 8005-8006) — nosič míč drží dál. */
    public function testChainsawKickbackArmorHoldsCarrierKeepsTheBall(): void
    {
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, skills: [SkillName::Chainsaw], armour: 9, id: 1)
            ->addPlayer(TeamSide::AWAY, 6, 5, armour: 7, id: 2)
            ->withBallCarried(1)
            ->build();

        // pila 1 = zpětný ráz; brnění 2+3 +3 = 8 ≤ AV9 drží
        $result = (new ActionResolver(new FixedDiceRoller([1, 2, 3])))->resolve($state, ActionType::BLOCK, ['playerId' => 1, 'targetId' => 2]);

        self::assertFalse($result->isTurnover());
        self::assertSame(1, $result->getNewState()->getBall()->getCarrierId());
    }

    public function testChainsawDropsBallOnDefenderKnockdown(): void
    {
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, skills: [SkillName::Chainsaw], id: 1)
            ->addPlayer(TeamSide::AWAY, 6, 5, armour: 7, id: 2)
            ->withBallCarried(2)
            ->build();

        // Chainsaw D6 = 2, armor 5+4=9 > AV7 broken, injury 4+5=9 → KO (off pitch)
        // Ball drops at defender pos, bounces: D8=3
        $dice = new FixedDiceRoller([2, 5, 4, 4, 5, 3]);
        $resolver = new ActionResolver($dice);
        $result = $resolver->resolve($state, ActionType::BLOCK, ['playerId' => 1, 'targetId' => 2]);

        self::assertFalse($result->isTurnover());
        $newState = $result->getNewState();
        self::assertSame(PlayerState::KO, $newState->requirePlayer(2)->getState());
        self::assertFalse($newState->getBall()->isHeld());
    }

    public function testChainsawAttackerMarkedAsActed(): void
    {
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, skills: [SkillName::Chainsaw], id: 1)
            ->addPlayer(TeamSide::AWAY, 6, 5, armour: 9, id: 2)
            ->withBallOffPitch()
            ->build();

        // Chainsaw D6 = 3, armor holds
        $dice = new FixedDiceRoller([3, 3, 3]);
        $resolver = new ActionResolver($dice);
        $result = $resolver->resolve($state, ActionType::BLOCK, ['playerId' => 1, 'targetId' => 2]);

        $attacker = $result->getNewState()->requirePlayer(1);
        self::assertTrue($attacker->hasActed());
        self::assertTrue($attacker->hasMoved());
    }

    /** +3 k brneni: 3+4 = 7 by AV9 neprorazilo, 7+3 = 10 ano (`rules_bb2016.txt` r. 8002-8003). */
    public function testChainsawAddsThreeToVictimArmour(): void
    {
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, skills: [SkillName::Chainsaw], id: 1)
            ->addPlayer(TeamSide::AWAY, 6, 5, armour: 9, id: 2)
            ->withBallOffPitch()
            ->build();

        $dice = new FixedDiceRoller([5, 3, 4, 3, 3]);
        $result = (new ActionResolver($dice))->resolve($state, ActionType::BLOCK, ['playerId' => 1, 'targetId' => 2]);

        self::assertNotSame(PlayerState::STANDING, $result->getNewState()->requirePlayer(2)->getState());
        self::assertFalse($result->isTurnover());
    }

    /** Zpetny raz: 3+3 = 6 by AV8 neprorazilo, 6+3 = 9 ano => nositel lezi => turnover. */
    public function testChainsawKickbackAddsThreeToWielderArmourAndTurnsOver(): void
    {
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, skills: [SkillName::Chainsaw], armour: 8, id: 1)
            ->addPlayer(TeamSide::AWAY, 6, 5, armour: 9, id: 2)
            ->withBallOffPitch()
            ->build();

        $dice = new FixedDiceRoller([1, 3, 3, 3, 3]);
        $result = (new ActionResolver($dice))->resolve($state, ActionType::BLOCK, ['playerId' => 1, 'targetId' => 2]);

        self::assertNotSame(PlayerState::STANDING, $result->getNewState()->requirePlayer(1)->getState());
        self::assertTrue($result->isTurnover());
    }

    /** Kdo se srazi o nositele pily, ma +3: Attacker Down, 3+3 = 6 by AV8 neprorazilo, 9 ano (r. 8011-8013). */
    public function testAttackerFallingOnChainsawHolderArmourPlusThree(): void
    {
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, strength: 3, armour: 8, id: 1)
            ->addPlayer(TeamSide::AWAY, 6, 5, strength: 3, skills: [SkillName::Chainsaw], id: 2)
            ->withBallOffPitch()
            ->withNoRerolls()->build();

        // 1 = ATTACKER_DOWN; brneni utocnika 3+3 (+3) = 9 > 8; zraneni 3+3 = 6 => stunned
        $dice = new FixedDiceRoller([1, 3, 3, 3, 3]);
        $result = (new ActionResolver($dice))->resolve($state, ActionType::BLOCK, ['playerId' => 1, 'targetId' => 2]);

        self::assertTrue($result->isTurnover());
        self::assertSame(PlayerState::STUNNED, $result->getNewState()->requirePlayer(1)->getState());
    }

    /** Pila do nositele pily: +3, ne +6 -- obet je srazena az PO hodu (r. 8002-8003, 8009-8011). */
    public function testChainsawHitOnChainsawHolderIsPlusThreeNotSix(): void
    {
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, skills: [SkillName::Chainsaw], id: 1)
            ->addPlayer(TeamSide::AWAY, 6, 5, skills: [SkillName::Chainsaw], armour: 9, id: 2)
            ->withBallOffPitch()
            ->build();

        // 5 = zasah; brneni 2+4 = 6, +3 = 9 <= AV9 drzi (s +6 by bylo 12 = prolomeno)
        $dice = new FixedDiceRoller([5, 2, 4]);
        $result = (new ActionResolver($dice))->resolve($state, ActionType::BLOCK, ['playerId' => 1, 'targetId' => 2]);

        self::assertSame(PlayerState::STANDING, $result->getNewState()->requirePlayer(2)->getState());
    }

    /** Stab v Multiple Block hazi "unmodified" -- bez +3 za pilu obeti, stejne jako Stab v bloku. */
    public function testStabInMultipleBlockIgnoresVictimChainsaw(): void
    {
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, skills: [SkillName::MultipleBlock, SkillName::Stab], id: 1)
            ->addPlayer(TeamSide::AWAY, 6, 5, skills: [SkillName::Chainsaw], armour: 8, id: 2)
            ->addPlayer(TeamSide::AWAY, 5, 6, armour: 8, id: 3)
            ->withBallOffPitch()
            ->build();

        // brneni cile 2: 3+3 = 6 <= 8 drzi (s +3 by bylo 9 = prolomeno); cil 3: 3+3 drzi
        $dice = new FixedDiceRoller([3, 3, 3, 3]);
        $result = (new ActionResolver($dice))->resolve($state, ActionType::MULTIPLE_BLOCK, [
            'playerId' => 1, 'targetId' => 2, 'targetId2' => 3,
        ]);

        self::assertSame(PlayerState::STANDING, $result->getNewState()->requirePlayer(2)->getState());
    }

    private function faulPilou(int $armourAttacker = 8): \App\DTO\GameState
    {
        $s = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, skills: [SkillName::Chainsaw], armour: $armourAttacker, id: 1)
            ->addPlayer(TeamSide::AWAY, 6, 5, armour: 8, id: 2)
            ->withBallOffPitch()
            ->build();

        return $s->withPlayer($s->requirePlayer(2)->withState(PlayerState::PRONE));
    }

    /** Faul pilou: +3 k brneni (r. 8006-8007). Pila 5 = bez razu; 2+4 = 6, +3 = 9 > AV8; zraneni 2+4 = stunned. */
    public function testChainsawFoulAddsThreeToArmour(): void
    {
        $dice = new FixedDiceRoller([5, 2, 4, 2, 4]);
        $result = (new ActionResolver($dice))->resolve($this->faulPilou(), ActionType::FOUL, ['playerId' => 1, 'targetId' => 2]);

        self::assertSame(PlayerState::STUNNED, $result->getNewState()->requirePlayer(2)->getState());
        self::assertFalse($result->isTurnover());
    }

    /** Faul pilou: na 1 zpetny raz (r. 8007-8008) -- obet netknuta, nositel 3+3 (+3) = 9 > AV8 => lezi => turnover. */
    public function testChainsawFoulKickbackHitsWielderInstead(): void
    {
        $dice = new FixedDiceRoller([1, 3, 3, 2, 4]);
        $result = (new ActionResolver($dice))->resolve($this->faulPilou(), ActionType::FOUL, ['playerId' => 1, 'targetId' => 2]);

        self::assertSame(PlayerState::PRONE, $result->getNewState()->requirePlayer(2)->getState(), 'obet se faulu nedockala');
        self::assertFalse($result->getNewState()->requirePlayer(1)->getState()->canAct());
        self::assertTrue($result->isTurnover());
    }

    /** Zpetny raz, ktery brneni neprorazi: 2+3 (+3) = 8 = AV8 drzi => bez ucinku, bez turnoveru, bez vylouceni. */
    public function testChainsawFoulKickbackArmourHolds(): void
    {
        $dice = new FixedDiceRoller([1, 2, 3]);
        $result = (new ActionResolver($dice))->resolve($this->faulPilou(), ActionType::FOUL, ['playerId' => 1, 'targetId' => 2]);

        self::assertSame(PlayerState::STANDING, $result->getNewState()->requirePlayer(1)->getState());
        self::assertSame(PlayerState::PRONE, $result->getNewState()->requirePlayer(2)->getState());
        self::assertFalse($result->isTurnover());
    }

    /** Pila nejde s Multiple Block (r. 8014-8015): nenabizi se a validace ji odmitne. */
    public function testChainsawCannotUseMultipleBlock(): void
    {
        $s = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, skills: [SkillName::Chainsaw, SkillName::MultipleBlock], id: 1)
            ->addPlayer(TeamSide::AWAY, 6, 5, id: 2)
            ->addPlayer(TeamSide::AWAY, 5, 6, id: 3)
            ->withBallOffPitch()
            ->build();
        $rules = new \App\Engine\RulesEngine();

        $mb = array_filter($rules->getAvailableActions($s), fn(array $a) => $a['type'] === ActionType::MULTIPLE_BLOCK->value);
        self::assertSame([], $mb);
        self::assertNotSame([], $rules->validate($s, ActionType::MULTIPLE_BLOCK, ['playerId' => 1, 'targetId' => 2, 'targetId2' => 3]));
    }

    /** Pozitivni kontrola: tentyz hrac BEZ pily Multiple Block nabidnuty ma. */
    public function testMultipleBlockOfferedWithoutChainsaw(): void
    {
        $s = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, skills: [SkillName::MultipleBlock], id: 1)
            ->addPlayer(TeamSide::AWAY, 6, 5, id: 2)
            ->addPlayer(TeamSide::AWAY, 5, 6, id: 3)
            ->withBallOffPitch()
            ->build();

        $mb = array_filter((new \App\Engine\RulesEngine())->getAvailableActions($s), fn(array $a) => $a['type'] === ActionType::MULTIPLE_BLOCK->value);
        self::assertNotSame([], $mb);
    }

    /** Pila s Frenzy: jediny utok (r. 8014-8015). Dalsi kostka by FixedDiceRoller vycerpala. */
    public function testChainsawWithFrenzyAttacksOnce(): void
    {
        $s = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, skills: [SkillName::Chainsaw, SkillName::Frenzy], id: 1)
            ->addPlayer(TeamSide::AWAY, 6, 5, armour: 8, id: 2)
            ->withBallOffPitch()
            ->build();

        // 5 = zasah; 2+2 = 4, +3 = 7 <= 8 drzi
        $result = (new ActionResolver(new FixedDiceRoller([5, 2, 2])))->resolve($s, ActionType::BLOCK, ['playerId' => 1, 'targetId' => 2]);

        $pily = array_filter($result->getEvents(), fn($e) => $e->getType() === 'chainsaw');
        self::assertCount(1, $pily);
    }

    /**
     * Review 3.12.2026 (parita, rozhodnuto uživatelem): Claw jen „when an opponent is Knocked Down by this player
     * DURING A BLOCK“ (`rules_bb2016.txt` ř. 8018-8022). Pila útočí „instead of making a block“ (ř. 7997-7999) a obránce
     * padá až PO proraženém brnění (ř. 8002-8004) ⇒ Claw se nepoužije. Hod 3+2 = 5, +3 pila = 8 proti AV10: s Claw
     * by prorazilo (8+), bez něj drží. Dřív PHP Claw uplatnilo (C++ správně).
     */
    public function testClawDoesNotApplyToChainsaw(): void
    {
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, skills: [SkillName::Chainsaw, SkillName::Claw], id: 1)
            ->addPlayer(TeamSide::AWAY, 6, 5, armour: 10, id: 2)
            ->withBallOffPitch()
            ->build();

        $result = (new ActionResolver(new FixedDiceRoller([2, 3, 2])))
            ->resolve($state, ActionType::BLOCK, ['playerId' => 1, 'targetId' => 2]);

        $types = array_map(fn($e) => $e->getType(), $result->getEvents());
        self::assertContains('chainsaw', $types);
        self::assertNotContains('injury_roll', $types);
        self::assertSame(PlayerState::STANDING, $result->getNewState()->requirePlayer(2)->getState());
    }

    /**
     * Týž nález pro Stab: „stabbing attack instead of throwing a block … Make an unmodified Armour roll (except for
     * Stakes)“ (ř. 8494-8496) ⇒ Claw ne. Hod 4+4 = 8 proti AV10: s Claw by prorazilo, bez něj drží.
     */
    public function testClawDoesNotApplyToStab(): void
    {
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, skills: [SkillName::Stab, SkillName::Claw], id: 1)
            ->addPlayer(TeamSide::AWAY, 6, 5, armour: 10, id: 2)
            ->withBallOffPitch()
            ->build();

        $result = (new ActionResolver(new FixedDiceRoller([4, 4])))
            ->resolve($state, ActionType::BLOCK, ['playerId' => 1, 'targetId' => 2]);

        $types = array_map(fn($e) => $e->getType(), $result->getEvents());
        self::assertContains('stab', $types);
        self::assertNotContains('injury_roll', $types);
        self::assertSame(PlayerState::STANDING, $result->getNewState()->requirePlayer(2)->getState());
    }

    /** Týž nález ve třetí kopii Stab (Multiple Block, BlockHandler): Claw ne. Oba cíle AV10, hody 4+4 = 8 drží. */
    public function testClawDoesNotApplyToStabInMultipleBlock(): void
    {
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, skills: [SkillName::MultipleBlock, SkillName::Stab, SkillName::Claw], id: 1)
            ->addPlayer(TeamSide::AWAY, 6, 5, armour: 10, id: 2)
            ->addPlayer(TeamSide::AWAY, 5, 6, armour: 10, id: 3)
            ->withBallOffPitch()
            ->build();

        $result = (new ActionResolver(new FixedDiceRoller([4, 4, 4, 4])))->resolve($state, ActionType::MULTIPLE_BLOCK, [
            'playerId' => 1, 'targetId' => 2, 'targetId2' => 3,
        ]);

        $types = array_map(fn($e) => $e->getType(), $result->getEvents());
        self::assertNotContains('injury_roll', $types);
        self::assertSame(PlayerState::STANDING, $result->getNewState()->requirePlayer(2)->getState());
        self::assertSame(PlayerState::STANDING, $result->getNewState()->requirePlayer(3)->getState());
    }

    /**
     * Review 3.12.2026 (sjednocení „zásahu místo bloku“): Stab v Multiple Block, který nosiče pošle ze hřiště (KO),
     * pustí míč na jeho původním poli a míč odskočí (ř. 1701-1706). Hlídka sjednocené cesty (prošla i před
     * sjednocením — `handleBallOnPlayerDown` hráče mimo hřiště zvládá; ověřeno záměnou souboru 3.12.).
     * Hody: brnění cíle 2: 6+6 = 12 > AV8; zranění 5+4 = 9 ⇒ KO; odskok D8; brnění cíle 3: 1+1 drží.
     */
    public function testStabInMultipleBlockKnockingOutTheCarrierDropsTheBall(): void
    {
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, skills: [SkillName::MultipleBlock, SkillName::Stab], id: 1)
            ->addPlayer(TeamSide::AWAY, 6, 5, armour: 8, id: 2)
            ->addPlayer(TeamSide::AWAY, 5, 6, armour: 8, id: 3)
            ->withBallCarried(2)
            ->build();

        $result = (new ActionResolver(new FixedDiceRoller([6, 6, 5, 4, 2, 1, 1, 1, 1])))->resolve($state, ActionType::MULTIPLE_BLOCK, [
            'playerId' => 1, 'targetId' => 2, 'targetId2' => 3,
        ]);

        $s = $result->getNewState();
        self::assertNull($s->requirePlayer(2)->getPosition(), 'fixtura: cíl 2 měl jít ze hřiště');
        self::assertNotSame(2, $s->getBall()->getCarrierId(), 'míč zůstal hráči mimo hřiště');
        $pos = $s->getBall()->getPosition();
        self::assertNotNull($pos);
        self::assertSame(1, max(abs($pos->getX() - 6), abs($pos->getY() - 5)), 'míč neodskočil z pole nosiče');
    }
}
