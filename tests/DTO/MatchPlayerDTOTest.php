<?php

declare(strict_types=1);

namespace App\Tests\DTO;

use App\DTO\MatchPlayerDTO;
use App\Enum\PlayerState;
use App\Enum\SkillName;
use App\Enum\TeamSide;
use App\ValueObject\PlayerStats;
use App\ValueObject\Position;
use PHPUnit\Framework\TestCase;

final class MatchPlayerDTOTest extends TestCase
{
    private function createPlayer(): MatchPlayerDTO
    {
        return MatchPlayerDTO::create(
            id: 1,
            playerId: 10,
            name: 'Test Player',
            number: 7,
            positionalName: 'Blitzer',
            stats: new PlayerStats(7, 3, 3, 8),
            skills: [SkillName::Block, SkillName::Dodge],
            teamSide: TeamSide::HOME,
            position: new Position(5, 5),
            cost: 50000,
        );
    }

    public function testCreateSetsDefaults(): void
    {
        $player = $this->createPlayer();

        self::assertSame(1, $player->getId());
        self::assertSame(10, $player->getPlayerId());
        self::assertSame('Test Player', $player->getName());
        self::assertSame(7, $player->getNumber());
        self::assertSame('Blitzer', $player->getPositionalName());
        self::assertSame(PlayerState::STANDING, $player->getState());
        self::assertFalse($player->hasMoved());
        self::assertFalse($player->hasActed());
        self::assertSame(7, $player->getMovementRemaining());
        self::assertTrue($player->canAct());
        self::assertTrue($player->canMove());
    }

    public function testHasSkill(): void
    {
        $player = $this->createPlayer();
        self::assertTrue($player->hasSkill(SkillName::Block));
        self::assertTrue($player->hasSkill(SkillName::Dodge));
        self::assertFalse($player->hasSkill(SkillName::SureHands));
    }

    public function testWitherMethods(): void
    {
        $player = $this->createPlayer();

        $moved = $player->withHasMoved(true);
        self::assertTrue($moved->hasMoved());
        self::assertFalse($player->hasMoved()); // original unchanged

        $fallen = $player->withState(PlayerState::PRONE);
        self::assertSame(PlayerState::PRONE, $fallen->getState());
        self::assertFalse($fallen->canAct());

        $repositioned = $player->withPosition(new Position(10, 10));
        self::assertSame(10, $repositioned->getPosition()?->getX());
    }

    public function testCanActWhenStandingAndNotActed(): void
    {
        $player = $this->createPlayer();
        self::assertTrue($player->canAct());

        $acted = $player->withHasActed(true);
        self::assertFalse($acted->canAct());

        $prone = $player->withState(PlayerState::PRONE);
        self::assertFalse($prone->canAct());
    }

    public function testSerializationRoundTrip(): void
    {
        $player = $this->createPlayer();
        $array = $player->toArray();
        $restored = MatchPlayerDTO::fromArray($array);

        self::assertSame($player->getId(), $restored->getId());
        self::assertSame($player->getName(), $restored->getName());
        self::assertSame($player->getNumber(), $restored->getNumber());
        self::assertSame($player->getState(), $restored->getState());
        self::assertSame($player->getTeamSide(), $restored->getTeamSide());
        self::assertCount(2, $restored->getSkills());
    }

    /** P351 (8.12.2026): withSkills postavil hráče znovu bez naučených skillů a bez nich ho pak viděl i kouč. */
    public function testWithSkillsKeepsLearnedSkillsAndValue(): void
    {
        $p = MatchPlayerDTO::create(
            id: 1,
            playerId: 1,
            name: 'P',
            number: 1,
            positionalName: 'Lineman',
            stats: new PlayerStats(6, 3, 3, 8),
            skills: [SkillName::Block],
            teamSide: TeamSide::HOME,
            position: new Position(5, 5),
            cost: 70000,
            learnedSkills: ['Block'],
        );
        $q = $p->withSkills([SkillName::Block, SkillName::KickOffReturn]);
        self::assertSame(['Block'], $q->getLearnedSkills());
        self::assertSame(70000, $q->getCost());
    }
}
