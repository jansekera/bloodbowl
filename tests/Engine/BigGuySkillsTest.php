<?php

declare(strict_types=1);

namespace App\Tests\Engine;

use App\Engine\ActionResolver;
use App\Engine\BallResolver;
use App\Engine\FixedDiceRoller;
use App\Engine\InjuryResolver;
use App\Engine\Pathfinder;
use App\Engine\ScatterCalculator;
use App\Engine\TacklezoneCalculator;
use App\Enum\ActionType;
use App\Enum\PlayerState;
use App\Enum\SkillName;
use App\Enum\TeamSide;
use PHPUnit\Framework\TestCase;

final class BigGuySkillsTest extends TestCase
{
    // === Bone-head ===

    public function testBoneHeadFailLosesAction(): void
    {
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 7, id: 1, skills: [SkillName::BoneHead])
            ->addPlayer(TeamSide::AWAY, 20, 7, id: 2)
            ->build();

        // Bone-head roll: 1 (fail)
        $dice = new FixedDiceRoller([1]);
        $resolver = new ActionResolver($dice);

        $result = $resolver->resolve($state, ActionType::MOVE, [
            'playerId' => 1, 'x' => 6, 'y' => 7,
        ]);

        self::assertTrue($result->isSuccess()); // not a turnover, just lost action
        $player = $result->getNewState()->requirePlayer(1);
        self::assertTrue($player->hasMoved());
        self::assertTrue($player->hasActed());
        self::assertTrue($player->hasLostTacklezones());

        $types = array_map(fn($e) => $e->getType(), $result->getEvents());
        self::assertContains('bone_head', $types);
    }

    public function testBoneHeadPassActionProceeds(): void
    {
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 7, movement: 6, id: 1, skills: [SkillName::BoneHead])
            ->addPlayer(TeamSide::AWAY, 20, 7, id: 2)
            ->build();

        // Bone-head roll: 2 (pass), then no more rolls needed for simple move
        $dice = new FixedDiceRoller([2]);
        $resolver = new ActionResolver($dice);

        $result = $resolver->resolve($state, ActionType::MOVE, [
            'playerId' => 1, 'x' => 6, 'y' => 7,
        ]);

        self::assertTrue($result->isSuccess());
        $player = $result->getNewState()->requirePlayer(1);
        self::assertEquals(6, $player->requirePosition()->getX());
        self::assertFalse($player->hasLostTacklezones());
    }

    // ⛔ PREPSANO 11.09.2026 (PHP15b). Puvodne se jmenoval
    //    `testBoneHeadLostTzResetOnNewTurn` a tvrdil, ze nove kolo ztratu
    //    tacklezon SMAZE -- zakotvoval tim vadu.
    //    `rules_bb2016.txt` r. 7985-7986: „The player loses his tackle zones
    //    ... **until he manages to roll a 2 or better at the start of
    //    a future Action or the drive ends**." Nove kolo v tom seznamu NENI.
    public function testBoneHeadLostTzSurvivesTheTurnBoundary(): void
    {
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 7, id: 1, skills: [SkillName::BoneHead])
            ->addPlayer(TeamSide::AWAY, 20, 7, id: 2)
            ->build();

        // Bone-head fail
        $dice = new FixedDiceRoller([1]);
        $resolver = new ActionResolver($dice);

        $result = $resolver->resolve($state, ActionType::MOVE, [
            'playerId' => 1, 'x' => 6, 'y' => 7,
        ]);

        $newState = $result->getNewState();
        self::assertTrue($newState->requirePlayer(1)->hasLostTacklezones());

        // Nove kolo stav NERUSI -- drzi se pres `bigGuyStupefied`.
        $resetState = $newState->resetPlayersForNewTurn(TeamSide::HOME);
        self::assertTrue(
            $resetState->requirePlayer(1)->hasLostTacklezones(),
            'otupení ma prezit hranici kola (r. 7985-7986)',
        );
        self::assertTrue($resetState->requirePlayer(1)->isBigGuyStupefied());
    }

    public function testBoneHeadLostTzEndsOnASuccessfulRoll(): void
    {
        // ⭐ Druha pulka paru: co stav UKONCUJE, je uspesny hod 2+.
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 7, id: 1, skills: [SkillName::BoneHead])
            ->addPlayer(TeamSide::AWAY, 20, 7, id: 2)
            ->build();
        $state = $state->withPlayer(
            $state->requirePlayer(1)->withBigGuyStupefied(true)->withLostTacklezones(true),
        );

        $resolver = new ActionResolver(new FixedDiceRoller([2]));
        $result = $resolver->resolve($state, ActionType::MOVE, [
            'playerId' => 1, 'x' => 6, 'y' => 7,
        ]);

        $after = $result->getNewState()->requirePlayer(1);
        self::assertFalse(
            $after->isBigGuyStupefied(),
            'dvojka stav UKONCUJE (r. 7985-7986)',
        );
        self::assertFalse($after->hasLostTacklezones());
    }

    public function testBoneHeadLostTzDoesNotExertTacklezone(): void
    {
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 7, id: 1, skills: [SkillName::BoneHead])
            ->addPlayer(TeamSide::AWAY, 6, 7, id: 2) // adjacent enemy
            ->build();

        // Manually set lostTacklezones
        $player = $state->requirePlayer(1)->withLostTacklezones(true);
        $state = $state->withPlayer($player);

        $tzCalc = new TacklezoneCalculator();
        $tz = $tzCalc->countTacklezones($state, $state->requirePlayer(2)->requirePosition(), TeamSide::AWAY);
        self::assertEquals(0, $tz); // Bone-headed player doesn't exert TZ
    }

    // === Really Stupid ===

    public function testReallyStupidFailNoAlly(): void
    {
        // No adjacent teammate: needs 4+
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 7, id: 1, skills: [SkillName::ReallyStupid])
            ->addPlayer(TeamSide::AWAY, 20, 7, id: 2)
            ->build();

        // Roll 3 (< 4, fail)
        $dice = new FixedDiceRoller([3]);
        $resolver = new ActionResolver($dice);

        $result = $resolver->resolve($state, ActionType::MOVE, [
            'playerId' => 1, 'x' => 6, 'y' => 7,
        ]);

        self::assertTrue($result->isSuccess());
        $player = $result->getNewState()->requirePlayer(1);
        self::assertTrue($player->hasActed());
        self::assertTrue($player->hasLostTacklezones());
    }

    public function testReallyStupidPassNoAlly(): void
    {
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 7, movement: 6, id: 1, skills: [SkillName::ReallyStupid])
            ->addPlayer(TeamSide::AWAY, 20, 7, id: 2)
            ->build();

        // Roll 4 (>= 4, pass)
        $dice = new FixedDiceRoller([4]);
        $resolver = new ActionResolver($dice);

        $result = $resolver->resolve($state, ActionType::MOVE, [
            'playerId' => 1, 'x' => 6, 'y' => 7,
        ]);

        self::assertTrue($result->isSuccess());
        $player = $result->getNewState()->requirePlayer(1);
        self::assertEquals(6, $player->requirePosition()->getX());
    }

    public function testReallyStupidFailWithAlly(): void
    {
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 7, id: 1, skills: [SkillName::ReallyStupid])
            ->addPlayer(TeamSide::HOME, 5, 6, id: 3) // adjacent ally
            ->addPlayer(TeamSide::AWAY, 20, 7, id: 2)
            ->build();

        // Roll 1 (< 2, fail even with ally)
        $dice = new FixedDiceRoller([1]);
        $resolver = new ActionResolver($dice);

        $result = $resolver->resolve($state, ActionType::MOVE, [
            'playerId' => 1, 'x' => 6, 'y' => 7,
        ]);

        self::assertTrue($result->isSuccess());
        $player = $result->getNewState()->requirePlayer(1);
        self::assertTrue($player->hasActed());
    }

    public function testReallyStupidPassWithAlly(): void
    {
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 7, movement: 6, id: 1, skills: [SkillName::ReallyStupid])
            ->addPlayer(TeamSide::HOME, 5, 6, id: 3) // adjacent ally
            ->addPlayer(TeamSide::AWAY, 20, 7, id: 2)
            ->build();

        // Roll 2 (>= 2, pass with ally)
        $dice = new FixedDiceRoller([2]);
        $resolver = new ActionResolver($dice);

        $result = $resolver->resolve($state, ActionType::MOVE, [
            'playerId' => 1, 'x' => 6, 'y' => 7,
        ]);

        self::assertTrue($result->isSuccess());
        self::assertEquals(6, $result->getNewState()->requirePlayer(1)->requirePosition()->getX());
    }

    // === Wild Animal ===

    public function testWildAnimalFailOnMove(): void
    {
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 7, id: 1, skills: [SkillName::WildAnimal])
            ->addPlayer(TeamSide::AWAY, 20, 7, id: 2)
            ->build();

        // Roll 2 (<= 2, fail)
        $dice = new FixedDiceRoller([2]);
        $resolver = new ActionResolver($dice);

        $result = $resolver->resolve($state, ActionType::MOVE, [
            'playerId' => 1, 'x' => 6, 'y' => 7,
        ]);

        self::assertTrue($result->isSuccess());
        $player = $result->getNewState()->requirePlayer(1);
        self::assertTrue($player->hasActed());
        self::assertFalse($player->hasLostTacklezones()); // Wild Animal keeps TZ
    }

    // ⛔ PREPSANO 11.09.2026. Puvodne tenhle test tvrdil, ze TROJKA PROJDE
    //    -- zakotvoval tim vadu. `rules_bb2016.txt` r. 8668: „On a roll of
    //    **1-3**, the Wild Animal does not move". Bez bonusu je tedy prah 4+.
    public function testWildAnimalThreeFailsOnMove(): void
    {
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 7, movement: 6, id: 1, skills: [SkillName::WildAnimal])
            ->addPlayer(TeamSide::AWAY, 20, 7, id: 2)
            ->build();

        // SEBEKONTROLA FIXTURY: bez Block/Blitz bonusu je prah 4+, takze 3 PADA.
        $dice = new FixedDiceRoller([3]);
        $resolver = new ActionResolver($dice);

        $result = $resolver->resolve($state, ActionType::MOVE, [
            'playerId' => 1, 'x' => 6, 'y' => 7,
        ]);

        self::assertTrue($result->isSuccess());
        $player = $result->getNewState()->requirePlayer(1);
        self::assertTrue($player->hasActed(), 'trojka ma akci spalit (r. 8668)');
        self::assertEquals(5, $player->requirePosition()->getX(), 'a hrac se nesmi hnout');
        self::assertFalse($player->hasLostTacklezones()); // Wild Animal keeps TZ
    }

    public function testWildAnimalFourPassesOnMove(): void
    {
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 7, movement: 6, id: 1, skills: [SkillName::WildAnimal])
            ->addPlayer(TeamSide::AWAY, 20, 7, id: 2)
            ->build();

        // Ctyrka je prvni hodnota, ktera bez bonusu prochazi.
        $dice = new FixedDiceRoller([4]);
        $resolver = new ActionResolver($dice);

        $result = $resolver->resolve($state, ActionType::MOVE, [
            'playerId' => 1, 'x' => 6, 'y' => 7,
        ]);

        self::assertTrue($result->isSuccess());
        self::assertEquals(6, $result->getNewState()->requirePlayer(1)->requirePosition()->getX());
    }

    // ⛔ PREPSANO 11.09.2026. Puvodne se jmenoval `...AutoPassBlock` a tvrdil,
    //    ze se u bloku NEHAZI VUBEC (`assertNotContains('wild_animal')`).
    //    Pravidla (r. 8666-8669) davaji BONUS +2, ne imunitu: hazi se vzdy,
    //    s bonusem prochazi prirozena 2+. Tataz oprava jako v C++ enginu
    //    07.08.2026 (`engine/src/big_guy_handler.cpp:87-93`).
    public function testWildAnimalTwoPassesOnBlockWithTheBonus(): void
    {
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 7, strength: 5, id: 1, skills: [SkillName::WildAnimal])
            ->addPlayer(TeamSide::AWAY, 6, 7, strength: 3, id: 2)
            ->build();

        // hod 2 = prirozena dvojka: s +2 je to 4, tedy PROJDE (prah 2+).
        // Pak 2-dice block (ST 5 vs 3): die1=6, die2=6 (Def Down), armor 3+3=6 < 8
        $dice = new FixedDiceRoller([2, 6, 6, 3, 3]);
        $resolver = new ActionResolver($dice);

        $result = $resolver->resolve($state, ActionType::BLOCK, [
            'playerId' => 1, 'targetId' => 2,
        ]);

        self::assertTrue($result->isSuccess());
        $types = array_map(fn($e) => $e->getType(), $result->getEvents());
        self::assertContains('block', $types, 'dvojka s bonusem projit MA');
    }

    // ⭐ DRUHA PULKA PARU -- bez ni by test nahore prosel i pri auto-passu.
    //    Prirozena 1 pada i s bonusem (1+2=3, a 1-3 je pad).
    public function testWildAnimalOneStillFailsOnBlockDespiteTheBonus(): void
    {
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 7, strength: 5, id: 1, skills: [SkillName::WildAnimal])
            ->addPlayer(TeamSide::AWAY, 6, 7, strength: 3, id: 2)
            ->build();

        $dice = new FixedDiceRoller([1, 6, 6, 3, 3]);
        $resolver = new ActionResolver($dice);

        $result = $resolver->resolve($state, ActionType::BLOCK, [
            'playerId' => 1, 'targetId' => 2,
        ]);

        self::assertTrue($result->isSuccess());
        $types = array_map(fn($e) => $e->getType(), $result->getEvents());
        self::assertContains('wild_animal', $types, 'jednicka se ma ozvat');
        self::assertNotContains('block', $types, 'a blok se konat NESMI');
        self::assertTrue($result->getNewState()->requirePlayer(1)->hasActed());
    }

    public function testWildAnimalTwoPassesOnBlitzWithTheBonus(): void
    {
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 7, strength: 5, id: 1, skills: [SkillName::WildAnimal])
            ->addPlayer(TeamSide::AWAY, 6, 7, strength: 3, id: 2)
            ->build();

        $dice = new FixedDiceRoller([2, 6, 6, 3, 3]);
        $resolver = new ActionResolver($dice);

        $result = $resolver->resolve($state, ActionType::BLITZ, [
            'playerId' => 1, 'targetId' => 2,
        ]);

        self::assertTrue($result->isSuccess());
        $types = array_map(fn($e) => $e->getType(), $result->getEvents());
        self::assertNotContains('wild_animal', $types, 'dvojka s bonusem projit MA');
    }

    public function testWildAnimalOneStillFailsOnBlitzDespiteTheBonus(): void
    {
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 7, strength: 5, id: 1, skills: [SkillName::WildAnimal])
            ->addPlayer(TeamSide::AWAY, 6, 7, strength: 3, id: 2)
            ->build();

        $dice = new FixedDiceRoller([1, 6, 6, 3, 3]);
        $resolver = new ActionResolver($dice);

        $result = $resolver->resolve($state, ActionType::BLITZ, [
            'playerId' => 1, 'targetId' => 2,
        ]);

        self::assertTrue($result->isSuccess());
        $types = array_map(fn($e) => $e->getType(), $result->getEvents());
        self::assertContains('wild_animal', $types, 'jednicka se ma ozvat i u blitzu');
    }

    // === Loner ===

    public function testLonerBlocksTeamRerollDodge(): void
    {
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 7, movement: 6, agility: 3, id: 1, skills: [SkillName::Loner])
            ->addPlayer(TeamSide::AWAY, 5, 6, id: 2)
            ->build();

        // Dodge: roll 1 (fail), Loner check: 2 (< 4, reroll blocked), falls
        $dice = new FixedDiceRoller([1, 2, 1, 1 /* PHP27: hod na brneni po padu (2 = nikdy neprorazi) */]);
        $resolver = new ActionResolver($dice);

        $result = $resolver->resolve($state, ActionType::MOVE, [
            'playerId' => 1, 'x' => 5, 'y' => 8,
        ]);

        self::assertTrue($result->isTurnover());
        $types = array_map(fn($e) => $e->getType(), $result->getEvents());
        self::assertContains('loner', $types);
    }

    public function testLonerAllowsTeamReroll(): void
    {
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 7, movement: 6, agility: 3, id: 1, skills: [SkillName::Loner])
            ->addPlayer(TeamSide::AWAY, 5, 6, id: 2)
            ->build();

        // Dodge: roll 1 (fail), Loner: 4 (pass), team reroll: 6 (success)
        $dice = new FixedDiceRoller([1, 4, 6]);
        $resolver = new ActionResolver($dice);

        $result = $resolver->resolve($state, ActionType::MOVE, [
            'playerId' => 1, 'x' => 5, 'y' => 8,
        ]);

        self::assertTrue($result->isSuccess());
    }

    public function testLonerDoesNotAffectSkillRerolls(): void
    {
        // Player with Loner + Dodge: Dodge skill reroll should work without Loner check
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 7, movement: 6, agility: 3, id: 1, skills: [SkillName::Loner, SkillName::Dodge])
            ->addPlayer(TeamSide::AWAY, 5, 6, id: 2)
            ->build();

        // Dodge: roll 1 (fail), Dodge skill reroll: 6 (success) — no Loner check
        $dice = new FixedDiceRoller([1, 6]);
        $resolver = new ActionResolver($dice);

        $result = $resolver->resolve($state, ActionType::MOVE, [
            'playerId' => 1, 'x' => 5, 'y' => 8,
        ]);

        self::assertTrue($result->isSuccess());
        $types = array_map(fn($e) => $e->getType(), $result->getEvents());
        self::assertNotContains('loner', $types);
    }

    public function testLonerBlocksTeamRerollGfi(): void
    {
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 7, movement: 6, id: 1, skills: [SkillName::Loner])
            ->addPlayer(TeamSide::AWAY, 20, 7, id: 2)
            ->build();

        // Move to (12,7) = 7 squares, 1 GFI
        // GFI: roll 1 (fail), Loner: 3 (fail), falls
        $dice = new FixedDiceRoller([1, 3, 1, 1 /* PHP27: hod na brneni po padu (2 = nikdy neprorazi) */]);
        $resolver = new ActionResolver($dice);

        $result = $resolver->resolve($state, ActionType::MOVE, [
            'playerId' => 1, 'x' => 12, 'y' => 7,
        ]);

        self::assertTrue($result->isTurnover());
    }

    public function testLonerBlocksTeamRerollPickup(): void
    {
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 7, movement: 6, agility: 3, id: 1, skills: [SkillName::Loner])
            ->addPlayer(TeamSide::AWAY, 20, 7, id: 2)
            ->withBallOnGround(6, 7)
            ->build();

        // Move to ball, pickup: roll 1 (fail), Loner: 2 (fail), bounce d8=1
        $dice = new FixedDiceRoller([1, 2, 1]);
        $resolver = new ActionResolver($dice);

        $result = $resolver->resolve($state, ActionType::MOVE, [
            'playerId' => 1, 'x' => 6, 'y' => 7,
        ]);

        self::assertTrue($result->isTurnover());
    }

    // === Regeneration ===

    public function testRegenerationSuccess(): void
    {
        $player = \App\DTO\MatchPlayerDTO::create(
            id: 1,
            playerId: 1,
            name: 'Troll',
            number: 1,
            positionalName: 'Troll',
            stats: new \App\ValueObject\PlayerStats(4, 5, 1, 9),
            skills: [SkillName::Regeneration],
            teamSide: TeamSide::HOME,
            position: new \App\ValueObject\Position(5, 7),
            cost: 50000,
        )->withState(PlayerState::PRONE);

        $injuryResolver = new InjuryResolver();
        // Armor: 6+5=11 > 9 (broken)
        // Injury: 6+5=11 (casualty)
        // Regen: 4 (>= 4, success)
        $dice = new FixedDiceRoller([6, 5, 6, 5, 1, 1, 4]);
        $result = $injuryResolver->resolve($player, $dice);

        self::assertEquals(PlayerState::OFF_PITCH, $result['player']->getState());
        $types = array_map(fn($e) => $e->getType(), $result['events']);
        self::assertContains('regeneration', $types);
    }

    public function testRegenerationFailure(): void
    {
        $player = \App\DTO\MatchPlayerDTO::create(
            id: 1,
            playerId: 1,
            name: 'Troll',
            number: 1,
            positionalName: 'Troll',
            stats: new \App\ValueObject\PlayerStats(4, 5, 1, 9),
            skills: [SkillName::Regeneration],
            teamSide: TeamSide::HOME,
            position: new \App\ValueObject\Position(5, 7),
            cost: 50000,
        )->withState(PlayerState::PRONE);

        $injuryResolver = new InjuryResolver();
        // Armor: 6+5=11 > 9 (broken)
        // Injury: 6+5=11 (casualty)
        // Regen: 3 (< 4, fail)
        $dice = new FixedDiceRoller([6, 5, 6, 5, 1, 1, 3]);
        $result = $injuryResolver->resolve($player, $dice);

        self::assertEquals(PlayerState::INJURED, $result['player']->getState());
    }

    public function testRegenerationNotOnStunned(): void
    {
        $player = \App\DTO\MatchPlayerDTO::create(
            id: 1,
            playerId: 1,
            name: 'Troll',
            number: 1,
            positionalName: 'Troll',
            stats: new \App\ValueObject\PlayerStats(4, 5, 1, 9),
            skills: [SkillName::Regeneration],
            teamSide: TeamSide::HOME,
            position: new \App\ValueObject\Position(5, 7),
            cost: 50000,
        )->withState(PlayerState::PRONE);

        $injuryResolver = new InjuryResolver();
        // Armor: 6+4=10 > 9 (broken)
        // Injury: 3+3=6 (stunned, <= 7)
        // No regen roll
        $dice = new FixedDiceRoller([6, 4, 3, 3]);
        $result = $injuryResolver->resolve($player, $dice);

        self::assertEquals(PlayerState::STUNNED, $result['player']->getState());
    }

    public function testRegenerationNotOnKO(): void
    {
        $player = \App\DTO\MatchPlayerDTO::create(
            id: 1,
            playerId: 1,
            name: 'Troll',
            number: 1,
            positionalName: 'Troll',
            stats: new \App\ValueObject\PlayerStats(4, 5, 1, 9),
            skills: [SkillName::Regeneration],
            teamSide: TeamSide::HOME,
            position: new \App\ValueObject\Position(5, 7),
            cost: 50000,
        )->withState(PlayerState::PRONE);

        $injuryResolver = new InjuryResolver();
        // Armor: 6+4=10 > 9 (broken)
        // Injury: 5+4=9 (KO, 8-9)
        // No regen roll
        $dice = new FixedDiceRoller([6, 4, 5, 4]);
        $result = $injuryResolver->resolve($player, $dice);

        self::assertEquals(PlayerState::KO, $result['player']->getState());
    }
}
