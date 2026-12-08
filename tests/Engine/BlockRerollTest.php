<?php

declare(strict_types=1);

namespace App\Tests\Engine;

use App\DTO\PendingBlockDTO;
use App\Engine\ActionResolver;
use App\Engine\DiceRollerInterface;
use App\Engine\FixedDiceRoller;
use App\Enum\ActionType;
use App\Enum\BlockDiceFace;
use App\Enum\PlayerState;
use App\Enum\SkillName;
use App\Enum\TeamSide;
use PHPUnit\Framework\TestCase;

final class BlockRerollTest extends TestCase
{
    // ========== Pending Block Creation ==========

    public function testBlockCreatessPendingBlockInInteractiveMode(): void
    {
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, strength: 3, id: 1)
            ->addPlayer(TeamSide::AWAY, 6, 5, strength: 3, id: 2)
            ->build();

        // Roll 6 = DEFENDER_DOWN
        $dice = new FixedDiceRoller([6]);
        $resolver = new ActionResolver($dice);
        $resolver->setInteractiveBlocks(true);

        $result = $resolver->resolve($state, ActionType::BLOCK, ['playerId' => 1, 'targetId' => 2]);

        self::assertNotNull($result->getNewState()->getPendingBlock());
        $pending = $result->getNewState()->getPendingBlock();
        self::assertSame(1, $pending->getAttackerId());
        self::assertSame(2, $pending->getDefenderId());
        self::assertCount(1, $pending->getFaces());
        self::assertSame(BlockDiceFace::DEFENDER_DOWN, $pending->getFaces()[0]);
        self::assertTrue($pending->isAttackerChooses());
    }

    public function testChooseBlockDieAppliesResult(): void
    {
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, strength: 3, id: 1)
            ->addPlayer(TeamSide::AWAY, 6, 5, strength: 3, id: 2)
            ->build();

        // Roll 6 = DD, then armor rolls for defender
        $dice = new FixedDiceRoller([6, 3, 3]); // DD + armor 6 vs 8 (holds)
        $resolver = new ActionResolver($dice);
        $resolver->setInteractiveBlocks(true);

        $result = $resolver->resolve($state, ActionType::BLOCK, ['playerId' => 1, 'targetId' => 2]);
        self::assertNotNull($result->getNewState()->getPendingBlock());

        // Choose the die
        $choiceResult = $resolver->resolve($result->getNewState(), ActionType::CHOOSE_BLOCK_DIE, ['faceIndex' => 0]);

        self::assertNull($choiceResult->getNewState()->getPendingBlock());
        $defender = $choiceResult->getNewState()->requirePlayer(2);
        self::assertSame(PlayerState::PRONE, $defender->getState());
    }

    public function testAttackerDownOnChoiceCausesTurnover(): void
    {
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, strength: 3, id: 1)
            ->addPlayer(TeamSide::AWAY, 6, 5, strength: 3, id: 2)
            ->build();

        // Roll 1 = AD, armor rolls
        $dice = new FixedDiceRoller([1, 4, 4]); // AD + armor 8 vs 8 (not broken)
        $resolver = new ActionResolver($dice);
        $resolver->setInteractiveBlocks(true);

        $result = $resolver->resolve($state, ActionType::BLOCK, ['playerId' => 1, 'targetId' => 2]);
        $pending = $result->getNewState()->requirePendingBlock();
        self::assertSame(BlockDiceFace::ATTACKER_DOWN, $pending->getFaces()[0]);

        $choiceResult = $resolver->resolve($result->getNewState(), ActionType::CHOOSE_BLOCK_DIE, ['faceIndex' => 0]);
        self::assertTrue($choiceResult->isTurnover());
    }

    // ========== Team Reroll ==========

    public function testTeamRerollRerollsAllDice(): void
    {
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, strength: 3, id: 1)
            ->addPlayer(TeamSide::AWAY, 6, 5, strength: 3, id: 2)
            ->build();

        // Roll 1 = AD, then reroll → 6 = DD, then armor
        $dice = new FixedDiceRoller([1, 6, 3, 3]);
        $resolver = new ActionResolver($dice);
        $resolver->setInteractiveBlocks(true);

        $result = $resolver->resolve($state, ActionType::BLOCK, ['playerId' => 1, 'targetId' => 2]);
        self::assertSame(BlockDiceFace::ATTACKER_DOWN, $result->getNewState()->requirePendingBlock()->getFaces()[0]);
        self::assertTrue($result->getNewState()->requirePendingBlock()->isTeamRerollAvailable());

        // Use team reroll
        $rerollResult = $resolver->resolve($result->getNewState(), ActionType::REROLL_BLOCK, ['type' => 'team']);
        $pending = $rerollResult->getNewState()->getPendingBlock();
        self::assertNotNull($pending);
        self::assertSame(BlockDiceFace::DEFENDER_DOWN, $pending->getFaces()[0]);
        self::assertFalse($pending->isTeamRerollAvailable());

        // Check reroll was consumed
        $homeTeam = $rerollResult->getNewState()->getHomeTeam();
        self::assertTrue($homeTeam->isRerollUsedThisTurn());
        self::assertSame(2, $homeTeam->getRerolls());
    }

    // ========== Pro Reroll on Block ==========

    public function testProRerollOnBlock(): void
    {
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, strength: 3, skills: [SkillName::Pro], id: 1)
            ->addPlayer(TeamSide::AWAY, 6, 5, strength: 3, id: 2)
            ->build();

        // Roll 1 = AD, Pro 4+, reroll worst → 3 = Pushed
        $dice = new FixedDiceRoller([1, 4, 3]);
        $resolver = new ActionResolver($dice);
        $resolver->setInteractiveBlocks(true);

        $result = $resolver->resolve($state, ActionType::BLOCK, ['playerId' => 1, 'targetId' => 2]);
        self::assertTrue($result->getNewState()->requirePendingBlock()->isProAvailable());

        $rerollResult = $resolver->resolve($result->getNewState(), ActionType::REROLL_BLOCK, ['type' => 'pro']);
        $pending = $rerollResult->getNewState()->getPendingBlock();
        self::assertNotNull($pending);
        self::assertSame(BlockDiceFace::PUSHED, $pending->getFaces()[0]);
        self::assertFalse($pending->isProAvailable());

        $types = array_map(fn($e) => $e->getType(), $rerollResult->getEvents());
        self::assertContains('pro', $types);
    }

    public function testProFailOnBlock(): void
    {
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, strength: 3, skills: [SkillName::Pro], id: 1)
            ->addPlayer(TeamSide::AWAY, 6, 5, strength: 3, id: 2)
            ->build();

        // Roll 1 = AD, Pro 3 (fail) → keeps AD
        $dice = new FixedDiceRoller([1, 3]);
        $resolver = new ActionResolver($dice);
        $resolver->setInteractiveBlocks(true);

        $result = $resolver->resolve($state, ActionType::BLOCK, ['playerId' => 1, 'targetId' => 2]);

        $rerollResult = $resolver->resolve($result->getNewState(), ActionType::REROLL_BLOCK, ['type' => 'pro']);
        $pending = $rerollResult->getNewState()->getPendingBlock();
        self::assertNotNull($pending);
        self::assertSame(BlockDiceFace::ATTACKER_DOWN, $pending->getFaces()[0]); // unchanged
        self::assertFalse($pending->isProAvailable()); // Pro consumed
    }

    // ========== Frenzy + Pending Block ==========

    public function testFrenzyCreatesSecondPendingBlock(): void
    {
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, strength: 4, skills: [SkillName::Frenzy], id: 1)
            ->addPlayer(TeamSide::AWAY, 6, 5, strength: 3, id: 2)
            ->build();

        // 2-die block: roll 3(Push), 6(DD) → choose DD (push only), armor, follow-up
        // Then frenzy: roll 3(Push), 5(DS) → pending block for frenzy
        $dice = new FixedDiceRoller([3, 6, 3, 5]);
        $resolver = new ActionResolver($dice);
        $resolver->setInteractiveBlocks(true);

        $result = $resolver->resolve($state, ActionType::BLOCK, ['playerId' => 1, 'targetId' => 2]);
        $pending = $result->getNewState()->getPendingBlock();
        self::assertNotNull($pending);
        self::assertFalse($pending->isFrenzy());

        // Choose Push (index 0, face = PUSHED) to keep both standing
        $choiceResult = $resolver->resolve($result->getNewState(), ActionType::CHOOSE_BLOCK_DIE, ['faceIndex' => 0]);

        // After push + follow-up, frenzy should create a second pending block
        $pending2 = $choiceResult->getNewState()->getPendingBlock();
        self::assertNotNull($pending2);
        self::assertTrue($pending2->isFrenzy());
    }

    // ========== Validation ==========

    public function testCannotDoOtherActionsWhilePendingBlock(): void
    {
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, strength: 3, id: 1)
            ->addPlayer(TeamSide::HOME, 3, 3, id: 3)
            ->addPlayer(TeamSide::AWAY, 6, 5, strength: 3, id: 2)
            ->build();

        $dice = new FixedDiceRoller([6]);
        $resolver = new ActionResolver($dice);
        $resolver->setInteractiveBlocks(true);

        $result = $resolver->resolve($state, ActionType::BLOCK, ['playerId' => 1, 'targetId' => 2]);
        $stateWithPending = $result->getNewState();

        // Try to move another player — should be blocked by validation
        $rulesEngine = new \App\Engine\RulesEngine();
        $errors = $rulesEngine->validate($stateWithPending, ActionType::MOVE, ['playerId' => 3, 'x' => 3, 'y' => 4]);
        self::assertContains('Must resolve pending block first', $errors);
    }

    public function testGetAvailableActionsWithPendingBlock(): void
    {
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, strength: 3, id: 1)
            ->addPlayer(TeamSide::AWAY, 6, 5, strength: 3, id: 2)
            ->build();

        $dice = new FixedDiceRoller([1]); // AD = bad result
        $resolver = new ActionResolver($dice);
        $resolver->setInteractiveBlocks(true);

        $result = $resolver->resolve($state, ActionType::BLOCK, ['playerId' => 1, 'targetId' => 2]);
        $stateWithPending = $result->getNewState();

        $rulesEngine = new \App\Engine\RulesEngine();
        $actions = $rulesEngine->getAvailableActions($stateWithPending);
        $actionTypes = array_map(fn($a) => $a['type'], $actions);

        self::assertContains('choose_block_die', $actionTypes);
        self::assertContains('reroll_block', $actionTypes);
        self::assertNotContains('move', $actionTypes);
        self::assertNotContains('block', $actionTypes);
    }

    // ========== PendingBlockDTO Serialization ==========

    public function testPendingBlockSerialization(): void
    {
        $pending = new PendingBlockDTO(
            attackerId: 1,
            defenderId: 2,
            faces: [BlockDiceFace::BOTH_DOWN, BlockDiceFace::PUSHED],
            attackerChooses: true,
            isBlitz: false,
            isFrenzy: false,
            proAvailable: false,
            teamRerollAvailable: true,
        );

        $arr = $pending->toArray();
        $restored = PendingBlockDTO::fromArray($arr);

        self::assertSame(1, $restored->getAttackerId());
        self::assertSame(2, $restored->getDefenderId());
        self::assertCount(2, $restored->getFaces());
        self::assertSame(BlockDiceFace::BOTH_DOWN, $restored->getFaces()[0]);
        self::assertSame(BlockDiceFace::PUSHED, $restored->getFaces()[1]);
        self::assertTrue($restored->isAttackerChooses());
        self::assertFalse($restored->isProAvailable());
        self::assertTrue($restored->isTeamRerollAvailable());
    }

    public function testGameStatePendingBlockSerialization(): void
    {
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, id: 1)
            ->addPlayer(TeamSide::AWAY, 6, 5, id: 2)
            ->build();

        $pending = new PendingBlockDTO(
            attackerId: 1,
            defenderId: 2,
            faces: [BlockDiceFace::DEFENDER_DOWN],
            attackerChooses: true,
            isBlitz: false,
            isFrenzy: false,
            proAvailable: false,
            teamRerollAvailable: false,
        );

        $stateWithPending = $state->withPendingBlock($pending);
        $arr = $stateWithPending->toArray();
        $restored = \App\DTO\GameState::fromArray($arr);

        self::assertNotNull($restored->getPendingBlock());
        self::assertSame(1, $restored->requirePendingBlock()->getAttackerId());
        self::assertSame(BlockDiceFace::DEFENDER_DOWN, $restored->requirePendingBlock()->getFaces()[0]);
    }

    // ========== Loner + Team Reroll ==========

    public function testTeamRerollWithLonerCheck(): void
    {
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, strength: 3, skills: [SkillName::Loner], id: 1)
            ->addPlayer(TeamSide::AWAY, 6, 5, strength: 3, id: 2)
            ->build();

        // Roll 1 = AD, Loner 4+ (pass), reroll → 6 = DD, armor
        $dice = new FixedDiceRoller([1, 4, 6, 3, 3]);
        $resolver = new ActionResolver($dice);
        $resolver->setInteractiveBlocks(true);

        $result = $resolver->resolve($state, ActionType::BLOCK, ['playerId' => 1, 'targetId' => 2]);

        $rerollResult = $resolver->resolve($result->getNewState(), ActionType::REROLL_BLOCK, ['type' => 'team']);
        $pending = $rerollResult->getNewState()->getPendingBlock();
        self::assertNotNull($pending);
        self::assertSame(BlockDiceFace::DEFENDER_DOWN, $pending->getFaces()[0]);

        $types = array_map(fn($e) => $e->getType(), $rerollResult->getEvents());
        self::assertContains('loner', $types);
    }

    public function testTeamRerollBlockedByLoner(): void
    {
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, strength: 3, skills: [SkillName::Loner], id: 1)
            ->addPlayer(TeamSide::AWAY, 6, 5, strength: 3, id: 2)
            ->build();

        // Roll 1 = AD, Loner 3 (fail) → dice unchanged
        $dice = new FixedDiceRoller([1, 3]);
        $resolver = new ActionResolver($dice);
        $resolver->setInteractiveBlocks(true);

        $result = $resolver->resolve($state, ActionType::BLOCK, ['playerId' => 1, 'targetId' => 2]);

        $rerollResult = $resolver->resolve($result->getNewState(), ActionType::REROLL_BLOCK, ['type' => 'team']);
        $pending = $rerollResult->getNewState()->getPendingBlock();
        self::assertNotNull($pending);
        self::assertSame(BlockDiceFace::ATTACKER_DOWN, $pending->getFaces()[0]); // unchanged

        // Reroll consumed even though Loner blocked it
        self::assertTrue($rerollResult->getNewState()->getHomeTeam()->isRerollUsedThisTurn());
    }
}
