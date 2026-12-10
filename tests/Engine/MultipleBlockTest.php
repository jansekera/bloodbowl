<?php

declare(strict_types=1);

namespace App\Tests\Engine;

use App\Engine\ActionResolver;
use App\Engine\FixedDiceRoller;
use App\Engine\RulesEngine;
use App\Enum\ActionType;
use App\Enum\PlayerState;
use App\Enum\SkillName;
use App\Enum\TeamSide;
use PHPUnit\Framework\TestCase;

final class MultipleBlockTest extends TestCase
{
    /**
     * ST7 attacker blocks 2 ST3 defenders with Multiple Block.
     * Block 1: attStr=7 vs defStr=3+1(assist)+2(MB)=6 → 2 dice attacker. POW → push+knockdown.
     * Block 2: attStr=7 vs defStr=3+0+2=5 → 2 dice attacker. POW → push+knockdown.
     */
    public function testMultipleBlockBothDefendersDown(): void
    {
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, strength: 7, skills: [SkillName::MultipleBlock, SkillName::Block], id: 1)
            ->addPlayer(TeamSide::AWAY, 6, 5, strength: 3, armour: 7, id: 2)
            ->addPlayer(TeamSide::AWAY, 5, 6, strength: 3, armour: 7, id: 3)
            ->withBallOffPitch()
            ->build();

        // Block 1: 2 dice attacker, [6, 6] → POW. Armor: [3, 3] = 6 ≤ AV7 → holds, PRONE.
        // Block 2: 2 dice attacker (no assist after defender1 pushed), [6, 6] → POW. Armor: [3, 3] → holds, PRONE.
        $dice = new FixedDiceRoller([
            6, 6,  // block 1: 2 dice, both POW → attacker picks POW
            3, 3,  // defender 2 armor: 6 ≤ 7 holds
            6, 6,  // block 2: 2 dice, both POW
            3, 3,  // defender 3 armor: 6 ≤ 7 holds
        ]);
        $resolver = new ActionResolver($dice);
        $result = $resolver->resolve($state, ActionType::MULTIPLE_BLOCK, [
            'playerId' => 1,
            'targetId' => 2,
            'targetId2' => 3,
        ]);

        self::assertFalse($result->isTurnover());
        $types = array_map(fn($e) => $e->getType(), $result->getEvents());
        self::assertContains('multiple_block', $types);

        // Both defenders should be prone
        $newState = $result->getNewState();
        self::assertSame(PlayerState::PRONE, $newState->requirePlayer(2)->getState());
        self::assertSame(PlayerState::PRONE, $newState->requirePlayer(3)->getState());

        // Attacker should be standing and have acted
        $attacker = $newState->requirePlayer(1);
        self::assertSame(PlayerState::STANDING, $attacker->getState());
        self::assertTrue($attacker->hasActed());
    }

    /**
     * Verify dice calculation: ST4 attacker vs ST3 defender.
     * Normal block: ST4 vs ST3 = 2 dice attacker chooses.
     * Multiple Block: ST4 vs ST3+1(assist)+2(MB)=ST6 → 2 dice DEFENDER chooses.
     * Defender picks Attacker Down → turnover, no second block.
     */
    public function testMultipleBlockDefenderSTBonus(): void
    {
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, strength: 4, skills: [SkillName::MultipleBlock, SkillName::Block], id: 1)
            ->addPlayer(TeamSide::AWAY, 6, 5, strength: 3, armour: 9, id: 2)
            ->addPlayer(TeamSide::AWAY, 5, 6, strength: 3, armour: 9, id: 3)
            ->withBallOffPitch()
            ->build();

        // Block 1: attStr=4 vs defStr=6 → 2 dice defender chooses
        // Dice: [6, 1] → POW and Attacker Down → defender picks Attacker Down
        // Attacker armor: [3, 3] = 6 ≤ AV8 → holds, PRONE
        $dice = new FixedDiceRoller([
            6, 1,  // 2 block dice
            3, 3,  // attacker armor
        ]);
        $resolver = new ActionResolver($dice);
        $result = $resolver->resolve($state, ActionType::MULTIPLE_BLOCK, [
            'playerId' => 1,
            'targetId' => 2,
            'targetId2' => 3,
        ]);

        self::assertTrue($result->isTurnover());

        // Verify block event shows 2 dice and defender choosing
        $blockEvents = array_values(array_filter(
            $result->getEvents(),
            fn($e) => $e->getType() === 'block',
        ));
        self::assertCount(1, $blockEvents); // Only 1 block (no second)
        self::assertSame(2, $blockEvents[0]->getData()['diceCount']);
        self::assertFalse($blockEvents[0]->getData()['attackerChooses']);
    }

    /**
     * Verify attacker stays in original position after blocks (no follow-up).
     * Block 1: 1 die (6 vs 6) → PUSHED. Block 2: 2 dice attacker (6 vs 5) → PUSHED.
     */
    public function testMultipleBlockNoFollowUp(): void
    {
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, strength: 6, skills: [SkillName::MultipleBlock, SkillName::Block], id: 1)
            ->addPlayer(TeamSide::AWAY, 6, 5, strength: 3, armour: 9, id: 2)
            ->addPlayer(TeamSide::AWAY, 5, 6, strength: 3, armour: 9, id: 3)
            ->withBallOffPitch()
            ->build();

        // Block 1: attStr=6 vs defStr=3+1+2=6 → 1 die. Roll=3 → PUSHED.
        // Block 2: attStr=6 vs defStr=3+0+2=5 → 2 dice attacker. Roll=[3, 4] → both PUSHED.
        $dice = new FixedDiceRoller([
            3,     // block 1: PUSHED
            3, 4,  // block 2: PUSHED, PUSHED
        ]);
        $resolver = new ActionResolver($dice);
        $result = $resolver->resolve($state, ActionType::MULTIPLE_BLOCK, [
            'playerId' => 1,
            'targetId' => 2,
            'targetId2' => 3,
        ]);

        self::assertFalse($result->isTurnover());

        // Attacker should NOT have moved (no follow-up)
        $attacker = $result->getNewState()->requirePlayer(1);
        self::assertSame(5, $attacker->requirePosition()->getX());
        self::assertSame(5, $attacker->requirePosition()->getY());

        // No follow-up events
        $followUpEvents = array_filter(
            $result->getEvents(),
            fn($e) => $e->getType() === 'follow_up',
        );
        self::assertEmpty($followUpEvents);

        // 2 push events (one per defender)
        $pushEvents = array_filter(
            $result->getEvents(),
            fn($e) => $e->getType() === 'push',
        );
        self::assertCount(2, $pushEvents);
    }

    /**
     * Attacker goes down on first block (Both Down, no Block skill) → turnover, no second block.
     * attStr=5 vs defStr=3+1+2=6 → 2 dice defender. Defender picks Both Down.
     */
    public function testMultipleBlockFirstBlockKnocksAttacker(): void
    {
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, strength: 5, skills: [SkillName::MultipleBlock], id: 1) // No Block skill
            ->addPlayer(TeamSide::AWAY, 6, 5, strength: 3, armour: 9, id: 2)
            ->addPlayer(TeamSide::AWAY, 5, 6, strength: 3, armour: 9, id: 3)
            ->withBallOffPitch()
            ->build();

        // Block 1: 2 dice defender chooses. [2, 3] → Both Down + PUSHED → defender picks Both Down
        // Both Down: attacker no Block → down. Defender no Block → also down.
        // Defender 2 armor: [3, 3] = 6 ≤ 9 → holds
        // Attacker armor: [3, 3] = 6 ≤ 8 → holds
        $dice = new FixedDiceRoller([
            2, 3,  // 2 block dice: Both Down, PUSHED
            3, 3,  // defender 2 armor
            3, 3,  // attacker armor
        ]);
        $resolver = new ActionResolver($dice);
        $result = $resolver->resolve($state, ActionType::MULTIPLE_BLOCK, [
            'playerId' => 1,
            'targetId' => 2,
            'targetId2' => 3,
        ]);

        self::assertTrue($result->isTurnover());

        // Only 1 block event (no second block attempted)
        $blockEvents = array_filter(
            $result->getEvents(),
            fn($e) => $e->getType() === 'block',
        );
        self::assertCount(1, $blockEvents);

        // Attacker should be prone
        self::assertSame(PlayerState::PRONE, $result->getNewState()->requirePlayer(1)->getState());
    }

    /**
     * Validation fails if player doesn't have MultipleBlock skill.
     */
    public function testMultipleBlockRequiresSkill(): void
    {
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, strength: 5, id: 1)
            ->addPlayer(TeamSide::AWAY, 6, 5, strength: 3, id: 2)
            ->addPlayer(TeamSide::AWAY, 5, 6, strength: 3, id: 3)
            ->withBallOffPitch()
            ->build();

        $rules = PravidlaHry::nove();
        $errors = $rules->validate($state, ActionType::MULTIPLE_BLOCK, [
            'playerId' => 1,
            'targetId' => 2,
            'targetId2' => 3,
        ]);

        self::assertNotEmpty($errors);
        self::assertContains('Player must have Multiple Block skill', $errors);
    }

    /**
     * Validation fails without targetId2 or with same target twice.
     */
    public function testMultipleBlockRequiresTwoTargets(): void
    {
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, strength: 5, skills: [SkillName::MultipleBlock], id: 1)
            ->addPlayer(TeamSide::AWAY, 6, 5, strength: 3, id: 2)
            ->addPlayer(TeamSide::AWAY, 5, 6, strength: 3, id: 3)
            ->withBallOffPitch()
            ->build();

        $rules = PravidlaHry::nove();

        // Missing targetId2
        $errors = $rules->validate($state, ActionType::MULTIPLE_BLOCK, [
            'playerId' => 1,
            'targetId' => 2,
        ]);
        self::assertNotEmpty($errors);
        self::assertContains('targetId2 is required', $errors);

        // Same target twice
        $errors2 = $rules->validate($state, ActionType::MULTIPLE_BLOCK, [
            'playerId' => 1,
            'targetId' => 2,
            'targetId2' => 2,
        ]);
        self::assertNotEmpty($errors2);
        self::assertContains('Cannot block the same player twice', $errors2);
    }

    /**
     * Player with both Frenzy and MultipleBlock: no Frenzy second block occurs.
     * Using StandFirm on defender1 so they stay adjacent — Frenzy would normally trigger.
     */
    public function testMultipleBlockMutuallyExclusiveWithFrenzy(): void
    {
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, strength: 6, skills: [SkillName::MultipleBlock, SkillName::Frenzy, SkillName::Block], id: 1)
            ->addPlayer(TeamSide::AWAY, 6, 5, strength: 3, armour: 9, skills: [SkillName::StandFirm], id: 2)
            ->addPlayer(TeamSide::AWAY, 5, 6, strength: 3, armour: 9, id: 3)
            ->withBallOffPitch()
            ->build();

        // Block 1: 1 die (6 vs 6). Roll=3 → PUSHED. StandFirm → not pushed. No knockdown.
        // Block 2: 2 dice attacker (6 vs 5). Roll=[3, 4] → PUSHED. Defender2 pushed.
        $dice = new FixedDiceRoller([
            3,     // block 1: PUSHED (stand firm prevents push)
            3, 4,  // block 2: PUSHED, PUSHED
        ]);
        $resolver = new ActionResolver($dice);
        $result = $resolver->resolve($state, ActionType::MULTIPLE_BLOCK, [
            'playerId' => 1,
            'targetId' => 2,
            'targetId2' => 3,
        ]);

        self::assertFalse($result->isTurnover());

        // Should be exactly 2 block events (no frenzy blocks)
        $blockEvents = array_filter(
            $result->getEvents(),
            fn($e) => $e->getType() === 'block',
        );
        self::assertCount(2, $blockEvents);

        // No frenzy events
        $frenzyEvents = array_filter(
            $result->getEvents(),
            fn($e) => $e->getType() === 'frenzy',
        );
        self::assertEmpty($frenzyEvents);
    }

    /**
     * getAvailableActions() shows MULTIPLE_BLOCK only when player has skill and 2+ adjacent enemies.
     */
    public function testMultipleBlockAvailableInActions(): void
    {
        // 2 adjacent enemies → should show MULTIPLE_BLOCK
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, strength: 4, skills: [SkillName::MultipleBlock], id: 1)
            ->addPlayer(TeamSide::AWAY, 6, 5, strength: 3, id: 2)
            ->addPlayer(TeamSide::AWAY, 5, 6, strength: 3, id: 3)
            ->withBallOffPitch()
            ->build();

        $rules = PravidlaHry::nove();
        $actions = $rules->getAvailableActions($state);
        $actionTypes = array_map(fn($a) => $a['type'], $actions);

        self::assertContains(ActionType::MULTIPLE_BLOCK->value, $actionTypes);
        self::assertContains(ActionType::BLOCK->value, $actionTypes);

        // Only 1 adjacent enemy → no MULTIPLE_BLOCK
        $state2 = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, strength: 4, skills: [SkillName::MultipleBlock], id: 1)
            ->addPlayer(TeamSide::AWAY, 6, 5, strength: 3, id: 2)
            ->withBallOffPitch()
            ->build();

        $actions2 = $rules->getAvailableActions($state2);
        $actionTypes2 = array_map(fn($a) => $a['type'], $actions2);

        self::assertNotContains(ActionType::MULTIPLE_BLOCK->value, $actionTypes2);
        self::assertContains(ActionType::BLOCK->value, $actionTypes2);

        // No MultipleBlock skill → no MULTIPLE_BLOCK action even with 2 enemies
        $state3 = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, strength: 4, id: 1)
            ->addPlayer(TeamSide::AWAY, 6, 5, strength: 3, id: 2)
            ->addPlayer(TeamSide::AWAY, 5, 6, strength: 3, id: 3)
            ->withBallOffPitch()
            ->build();

        $actions3 = $rules->getAvailableActions($state3);
        $actionTypes3 = array_map(fn($a) => $a['type'], $actions3);

        self::assertNotContains(ActionType::MULTIPLE_BLOCK->value, $actionTypes3);
    }

    /**
     * Target must be adjacent — non-adjacent target fails validation.
     */
    public function testMultipleBlockTargetMustBeAdjacent(): void
    {
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, strength: 5, skills: [SkillName::MultipleBlock], id: 1)
            ->addPlayer(TeamSide::AWAY, 6, 5, strength: 3, id: 2) // adjacent
            ->addPlayer(TeamSide::AWAY, 8, 5, strength: 3, id: 3) // NOT adjacent
            ->withBallOffPitch()
            ->build();

        $rules = PravidlaHry::nove();
        $errors = $rules->validate($state, ActionType::MULTIPLE_BLOCK, [
            'playerId' => 1,
            'targetId' => 2,
            'targetId2' => 3,
        ]);

        self::assertNotEmpty($errors);
        self::assertContains('Target must be adjacent to block', $errors);
    }

    /**
     * Dump-Off platí i před blokem Multiple Block (ř. 8093-8103 „when an opponent declares that he will throw a block
     * at him“). Nosič (6,5) hodí rychlou přihrávku prvnímu spoluhráči v dosahu — tady druhému blokovanému (5,6);
     * volbu cíle řeší P311. Přesnost 6, chycení 6; oba bloky jako v `testMultipleBlockBothDefendersDown`; odraz 1.
     */
    public function testMultipleBlockDumpOffBeforeTheBlock(): void
    {
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, strength: 7, skills: [SkillName::MultipleBlock, SkillName::Block], id: 1)
            ->addPlayer(TeamSide::AWAY, 6, 5, strength: 3, armour: 7, skills: [SkillName::DumpOff], id: 2)
            ->addPlayer(TeamSide::AWAY, 5, 6, strength: 3, armour: 7, id: 3)
            ->addPlayer(TeamSide::AWAY, 8, 5, id: 4)
            ->withBallCarried(2)
            ->build();

        $result = (new ActionResolver(new FixedDiceRoller([6, 6, 6, 6, 3, 3, 6, 6, 3, 3, 1, 1, 1])))->resolve($state, ActionType::MULTIPLE_BLOCK, [
            'playerId' => 1,
            'targetId' => 2,
            'targetId2' => 3,
        ]);

        $types = array_map(fn($e) => $e->getType(), $result->getEvents());
        $dumpOff = array_search('dump_off', $types, true);
        self::assertIsInt($dumpOff);
        self::assertLessThan(array_search('block', $types, true), $dumpOff, 'Dump-Off před prvním blokem');
        self::assertSame(PlayerState::PRONE, $result->getNewState()->requirePlayer(2)->getState());
        self::assertSame(PlayerState::PRONE, $result->getNewState()->requirePlayer(3)->getState());
    }

    /**
     * Stab v Multiple Block: „Make an unmodified Armour roll … If the score is less than or equal to the victim's
     * Armour value then the attack has no effect“ (ř. 8491-8503), a bodnutí útočníka neshodí — druhý cíl přijde na
     * řadu. Hranice brnění: cíl 2 AV8 hod 4+4 = 8 drží, cíl 3 AV7 hod 4+4 = 8 prolomí; zranění 1+1 = omráčen.
     */
    public function testStabVMultipleBlockHaziBrneniBezModifikatoruNaObaCile(): void
    {
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, skills: [SkillName::MultipleBlock, SkillName::Stab], id: 1)
            ->addPlayer(TeamSide::AWAY, 6, 5, armour: 8, id: 2)
            ->addPlayer(TeamSide::AWAY, 5, 6, armour: 7, id: 3)
            ->withBallOffPitch()
            ->build();

        $result = (new ActionResolver(new FixedDiceRoller([4, 4, 4, 4, 1, 1])))->resolve($state, ActionType::MULTIPLE_BLOCK, [
            'playerId' => 1, 'targetId' => 2, 'targetId2' => 3,
        ]);

        self::assertFalse($result->isTurnover());
        self::assertSame(PlayerState::STANDING, $result->getNewState()->requirePlayer(2)->getState(), '8 ≤ AV8 drží');
        self::assertSame(PlayerState::STUNNED, $result->getNewState()->requirePlayer(3)->getState(), '8 > AV7 prolomeno');
    }

    /**
     * Pro „Once per turn“ (ř. 8378-8386) i v Multiple Block. Blok 1: 7 proti 3+1+2 = 6 ⇒ 2 kostky volí útočník;
     * [1,1] = Attacker Down ⇒ Pro 4 uspěje, nový hod [6,6] POW, brnění 3+3 drží. Blok 2: [1,1] a Pro už použitý ⇒
     * útočník padá (brnění 3+3), turnover.
     */
    public function testProVMultipleBlockJenJednouZaKolo(): void
    {
        $result = (new ActionResolver(new FixedDiceRoller([1, 1, 4, 6, 6, 3, 3, 1, 1, 3, 3])))->resolve($this->sPro(false), ActionType::MULTIPLE_BLOCK, [
            'playerId' => 1, 'targetId' => 2, 'targetId2' => 3,
        ]);

        self::assertSame(PlayerState::PRONE, $result->getNewState()->requirePlayer(2)->getState(), 'Pro přehodil první blok');
        self::assertCount(1, $this->proUdalosti($result->getEvents()));
        self::assertTrue($result->isTurnover());
    }

    /**
     * Pro je volba (ř. 8382 „is allowed to re-roll“): AI přehazuje jen špatnou kostku (lebka, Both Down bez Blocku —
     * parita s C++ `shouldRerollBlock`), dobrou si nechá. Blok 1: [3,3] Pushed ⇒ bez přehozu; blok 2: [3,3] Pushed.
     */
    public function testProVMultipleBlockDobrouKostkuNeprehazuje(): void
    {
        $result = (new ActionResolver(new FixedDiceRoller([3, 3, 3, 3])))->resolve($this->sPro(false), ActionType::MULTIPLE_BLOCK, [
            'playerId' => 1, 'targetId' => 2, 'targetId2' => 3,
        ]);

        self::assertSame([], $this->proUdalosti($result->getEvents()));
        self::assertFalse($result->getNewState()->requirePlayer(1)->isProUsedThisTurn(), 'Pro zůstal na později');
    }

    /** Pro použitý dřív v tomto kole už v Multiple Block nepřehazuje (ř. 8381 „Once per turn“). */
    public function testProPouzityVTomtoKoleVMultipleBlockNeprehazuje(): void
    {
        $result = (new ActionResolver(new FixedDiceRoller([1, 1, 3, 3, 3, 3])))->resolve($this->sPro(true), ActionType::MULTIPLE_BLOCK, [
            'playerId' => 1, 'targetId' => 2, 'targetId2' => 3,
        ]);

        self::assertSame([], $this->proUdalosti($result->getEvents()));
        self::assertTrue($result->isTurnover());
    }

    /**
     * Juggernaut platí jen v Blitz Action (ř. 8190-8195); Multiple Block je Block Action. Útočník bez Blocku volí
     * z [Both Down, Pushed]: Both Down by ho položil (turnover), takže Pushed — a Stand Firm obránce (AI) platí,
     * obránce drží pole. Blok 2: [3,3] Pushed.
     */
    public function testJuggernautVMultipleBlockNeniBlitz(): void
    {
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, strength: 7, skills: [SkillName::MultipleBlock, SkillName::Juggernaut], id: 1)
            ->addPlayer(TeamSide::AWAY, 6, 5, skills: [SkillName::StandFirm], id: 2)
            ->addPlayer(TeamSide::AWAY, 5, 6, id: 3)
            ->withBallOffPitch()
            ->build();

        $result = (new ActionResolver(new FixedDiceRoller([2, 3, 3, 3, 3, 3])))->resolve($state, ActionType::MULTIPLE_BLOCK, [
            'playerId' => 1, 'targetId' => 2, 'targetId2' => 3,
        ]);

        self::assertFalse($result->isTurnover(), 'Both Down mimo blitz není Pushed');
        $obrance = $result->getNewState()->requirePlayer(2)->requirePosition();
        self::assertSame([6, 5], [$obrance->getX(), $obrance->getY()], 'Stand Firm proti Juggernautu mimo blitz platí');
    }

    /**
     * Juggernaut platí jen v blitzu (ř. 8190-8195) — v Multiple Block je Both Down útočníka bez Blocku špatná kostka,
     * Pro ji přehodí (ř. 8378-8386) a po přehozu AI volí Pushed. Blok 1: 7 proti 3+1+2 ⇒ 2 kostky útočníka [2,2] Both
     * Down; Pro 4 uspěje; nové [2,3] ⇒ Pushed. Blok 2: [3,3] Pushed.
     */
    public function testJuggernautVMultipleBlockProPrehodiBothDown(): void
    {
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, strength: 7, skills: [SkillName::MultipleBlock, SkillName::Juggernaut, SkillName::Pro], id: 1)
            ->addPlayer(TeamSide::AWAY, 6, 5, strength: 3, armour: 7, id: 2)
            ->addPlayer(TeamSide::AWAY, 5, 6, strength: 3, armour: 7, id: 3)
            ->withBallOffPitch()
            ->build();

        $result = (new ActionResolver(new FixedDiceRoller([2, 2, 4, 2, 3, 3, 3, 1, 1])))->resolve($state, ActionType::MULTIPLE_BLOCK, [
            'playerId' => 1, 'targetId' => 2, 'targetId2' => 3,
        ]);

        self::assertFalse($result->isTurnover(), 'Both Down mimo blitz útočníka položí — Pro ho měl přehodit');
        $pro = $this->proUdalosti($result->getEvents());
        self::assertCount(1, $pro);
        self::assertTrue($pro[0]->getData()['proSuccess'] ?? null, 'Pro 4 uspěl');
    }

    private function sPro(bool $pouzity): \App\DTO\GameState
    {
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, strength: 7, skills: [SkillName::MultipleBlock, SkillName::Pro], id: 1)
            ->addPlayer(TeamSide::AWAY, 6, 5, strength: 3, armour: 7, id: 2)
            ->addPlayer(TeamSide::AWAY, 5, 6, strength: 3, armour: 7, id: 3)
            ->withBallOffPitch()
            ->build();

        return $state->withPlayer($state->requirePlayer(1)->withProUsedThisTurn($pouzity));
    }

    /**
     * @param list<\App\DTO\GameEvent> $udalosti
     * @return list<\App\DTO\GameEvent>
     */
    private function proUdalosti(array $udalosti): array
    {
        return array_values(array_filter($udalosti, static fn(\App\DTO\GameEvent $e): bool => $e->getType() === 'pro'));
    }

    /** Handler sám odmítne nesousední PRVNÍ cíl (RulesEngine to hlídá dřív; tady obrana handleru). */
    public function testMultipleBlockHandlerRejectsANonAdjacentFirstTarget(): void
    {
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, strength: 5, skills: [SkillName::MultipleBlock], id: 1)
            ->addPlayer(TeamSide::AWAY, 8, 5, id: 2)
            ->addPlayer(TeamSide::AWAY, 6, 5, id: 3)
            ->withBallOffPitch()
            ->build();

        $this->expectException(\InvalidArgumentException::class);
        (new ActionResolver(new FixedDiceRoller([6, 6, 6, 6])))->resolve($state, ActionType::MULTIPLE_BLOCK, [
            'playerId' => 1,
            'targetId' => 2,
            'targetId2' => 3,
        ]);
    }
}
