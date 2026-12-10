<?php

declare(strict_types=1);

namespace App\Tests\DTO;

use App\DTO\TeamStateDTO;
use App\Enum\TeamSide;
use PHPUnit\Framework\TestCase;

final class TeamStateDTOTest extends TestCase
{
    public function testCreateSetsDefaults(): void
    {
        $team = TeamStateDTO::create(1, 'Test', 'Human', TeamSide::HOME, 3);

        self::assertSame(0, $team->getScore());
        self::assertSame(3, $team->getRerolls());
        self::assertFalse($team->isRerollUsedThisTurn());
        self::assertSame(0, $team->getTurnNumber(), 'P353: žádné kolo zatím nezačalo (ř. 406-409)');
        self::assertTrue($team->canUseReroll());
    }

    public function testWithRerollUsed(): void
    {
        $team = TeamStateDTO::create(1, 'Test', 'Human', TeamSide::HOME, 3);
        $used = $team->withRerollUsed();

        self::assertSame(2, $used->getRerolls());
        self::assertTrue($used->isRerollUsedThisTurn());
        self::assertFalse($used->canUseReroll());
    }

    public function testCannotUseRerollWithZeroRerolls(): void
    {
        $team = TeamStateDTO::create(1, 'Test', 'Human', TeamSide::HOME, 0);
        self::assertFalse($team->canUseReroll());
    }

    public function testResetForNewTurn(): void
    {
        $team = TeamStateDTO::create(1, 'Test', 'Human', TeamSide::HOME, 3);
        $used = $team->withRerollUsed()->withBlitzUsed()->withPassUsed();
        $reset = $used->resetForNewTurn();

        self::assertFalse($reset->isRerollUsedThisTurn());
        self::assertFalse($reset->isBlitzUsedThisTurn());
        self::assertFalse($reset->isPassUsedThisTurn());
        self::assertSame(1, $reset->getTurnNumber(), 'začátkem kola se ukazatel posune');
        self::assertSame(2, $reset->getRerolls()); // rerolls don't reset
    }

    public function testSerializationRoundTrip(): void
    {
        $team = TeamStateDTO::create(1, 'Test', 'Human', TeamSide::HOME, 3);
        $team = $team->withScore(2)->withBlitzUsed();
        $array = $team->toArray();
        $restored = TeamStateDTO::fromArray($array);

        self::assertSame($team->getTeamId(), $restored->getTeamId());
        self::assertSame($team->getScore(), $restored->getScore());
        self::assertSame($team->isBlitzUsedThisTurn(), $restored->isBlitzUsedThisTurn());
    }
}
