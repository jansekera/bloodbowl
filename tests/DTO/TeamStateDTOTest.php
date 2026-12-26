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
        self::assertSame(0, $team->getLeaderRerolls());
    }

    public function testWithRerollUsed(): void
    {
        $team = TeamStateDTO::create(1, 'Test', 'Human', TeamSide::HOME, 3);
        $used = $team->withRerollUsed(false);

        self::assertSame(2, $used->getRerolls());
        self::assertTrue($used->isRerollUsedThisTurn());
    }

    /** Leader (ř. 8259-8268): Leader přehoz se vede zvlášť a spotřebuje se první, smí-li se použít. */
    public function testWithRerollUsedBereLeaderPrehozPrvniJenKdyzJdePouzit(): void
    {
        $team = TeamStateDTO::create(1, 'Test', 'Human', TeamSide::HOME, 3)->withLeaderRerolls(1);

        $sLeaderem = $team->withRerollUsed(true);
        self::assertSame([3, 0], [$sLeaderem->getRerolls(), $sLeaderem->getLeaderRerolls()]);
        $bezLeadera = $team->withRerollUsed(false);
        self::assertSame([2, 1], [$bezLeadera->getRerolls(), $bezLeadera->getLeaderRerolls()]);
        $leaderUzNeni = $team->withLeaderRerolls(0)->withRerollUsed(true);
        self::assertSame([2, 0], [$leaderUzNeni->getRerolls(), $leaderUzNeni->getLeaderRerolls()]);
    }

    public function testLeaderPrehozPrezijeJsonAStaraHraBezKliceMaNulu(): void
    {
        $team = TeamStateDTO::create(1, 'Test', 'Human', TeamSide::HOME, 3)->withLeaderRerolls(1);
        $json = json_decode((string) json_encode($team->toArray()), true);
        self::assertIsArray($json);
        /** @var array<string, mixed> $json */
        self::assertSame(1, TeamStateDTO::fromArray($json)->getLeaderRerolls());
        self::assertSame($team->toArray(), TeamStateDTO::fromArray($json)->toArray());

        unset($json['leaderRerolls']);
        self::assertSame(0, TeamStateDTO::fromArray($json)->getLeaderRerolls());
    }

    public function testResetForNewTurn(): void
    {
        $team = TeamStateDTO::create(1, 'Test', 'Human', TeamSide::HOME, 3);
        $used = $team->withRerollUsed(false)->withBlitzUsed()->withPassUsed();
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
