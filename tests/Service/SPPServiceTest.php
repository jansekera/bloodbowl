<?php

declare(strict_types=1);

namespace App\Tests\Service;

use App\DTO\GameEvent;
use App\DTO\MatchStatsDTO;
use App\Service\SPPService;
use PHPUnit\Framework\TestCase;

final class SPPServiceTest extends TestCase
{
    private SPPService $spp;

    protected function setUp(): void
    {
        $this->spp = new SPPService();
    }

    // --- MatchStatsDTO tests ---

    public function testMatchStatsDTODefaultsToZero(): void
    {
        $stats = new MatchStatsDTO(1);
        self::assertEquals(1, $stats->getPlayerId());
        self::assertEquals(0, $stats->getTouchdowns());
        self::assertEquals(0, $stats->getCompletions());
        self::assertEquals(0, $stats->getInterceptions());
        self::assertEquals(0, $stats->getCasualties());
        self::assertFalse($stats->isMvp());
        self::assertEquals(0, $stats->getSpp());
    }

    public function testTouchdownWorth3Spp(): void
    {
        $stats = (new MatchStatsDTO(1))->withTouchdown();
        self::assertEquals(1, $stats->getTouchdowns());
        self::assertEquals(3, $stats->getSpp());
    }

    public function testCompletionWorth1Spp(): void
    {
        $stats = (new MatchStatsDTO(1))->withCompletion();
        self::assertEquals(1, $stats->getCompletions());
        self::assertEquals(1, $stats->getSpp());
    }

    public function testInterceptionWorth2Spp(): void
    {
        $stats = (new MatchStatsDTO(1))->withInterception();
        self::assertEquals(1, $stats->getInterceptions());
        self::assertEquals(2, $stats->getSpp());
    }

    public function testCasualtyWorth2Spp(): void
    {
        $stats = (new MatchStatsDTO(1))->withCasualty();
        self::assertEquals(1, $stats->getCasualties());
        self::assertEquals(2, $stats->getSpp());
    }

    public function testMvpWorth5Spp(): void
    {
        $stats = (new MatchStatsDTO(1))->withMvp();
        self::assertTrue($stats->isMvp());
        self::assertEquals(5, $stats->getSpp());
    }

    public function testCombinedSpp(): void
    {
        $stats = (new MatchStatsDTO(1))
            ->withTouchdown()      // 3
            ->withTouchdown()      // 3
            ->withCompletion()     // 1
            ->withInterception()   // 2
            ->withCasualty()       // 2
            ->withMvp();           // 5
        // 3+3+1+2+2+5 = 16
        self::assertEquals(16, $stats->getSpp());
        self::assertEquals(2, $stats->getTouchdowns());
    }

    public function testMatchStatsDTOToArray(): void
    {
        $stats = (new MatchStatsDTO(42))
            ->withTouchdown()
            ->withMvp();

        $arr = $stats->toArray();
        self::assertEquals(42, $arr['playerId']);
        self::assertEquals(1, $arr['touchdowns']);
        self::assertEquals(0, $arr['completions']);
        self::assertTrue($arr['mvp']);
        self::assertEquals(8, $arr['spp']); // 3 + 5
    }

    public function testMatchStatsDTOImmutable(): void
    {
        $original = new MatchStatsDTO(1);
        $withTd = $original->withTouchdown();

        self::assertEquals(0, $original->getTouchdowns());
        self::assertEquals(1, $withTd->getTouchdowns());
        self::assertNotSame($original, $withTd);
    }

    // --- Level calculation tests ---

    public function testLevel1AtZeroSpp(): void
    {
        self::assertEquals(1, $this->spp->getLevel(0));
        self::assertEquals(1, $this->spp->getLevel(5));
    }

    public function testLevel2At6Spp(): void
    {
        self::assertEquals(2, $this->spp->getLevel(6));
        self::assertEquals(2, $this->spp->getLevel(15));
    }

    public function testLevel3At16Spp(): void
    {
        self::assertEquals(3, $this->spp->getLevel(16));
        self::assertEquals(3, $this->spp->getLevel(30));
    }

    public function testLevel4At31Spp(): void
    {
        self::assertEquals(4, $this->spp->getLevel(31));
    }

    public function testLevel5At51Spp(): void
    {
        self::assertEquals(5, $this->spp->getLevel(51));
    }

    public function testLevel6At76Spp(): void
    {
        self::assertEquals(6, $this->spp->getLevel(76));
    }

    public function testLevel7At176Spp(): void
    {
        self::assertEquals(7, $this->spp->getLevel(176));
    }

    public function testGetSppForNextLevel(): void
    {
        self::assertEquals(6, $this->spp->getSppForNextLevel(0));
        self::assertEquals(6, $this->spp->getSppForNextLevel(5));
        self::assertEquals(16, $this->spp->getSppForNextLevel(6));
        self::assertEquals(16, $this->spp->getSppForNextLevel(10));
        self::assertEquals(31, $this->spp->getSppForNextLevel(16));
        self::assertNull($this->spp->getSppForNextLevel(176)); // max level
    }

    public function testHasLeveledUp(): void
    {
        self::assertTrue($this->spp->hasLeveledUp(5, 6));   // 1→2
        self::assertTrue($this->spp->hasLeveledUp(0, 16));   // 1→3
        self::assertFalse($this->spp->hasLeveledUp(6, 10));  // 2→2
        self::assertFalse($this->spp->hasLeveledUp(0, 0));   // 1→1
    }

    // --- Event collection tests ---

    public function testCollectStatsTouchdown(): void
    {
        $events = [
            GameEvent::touchdown(10, 'Home'),
        ];

        $stats = $this->spp->collectStats($events);
        self::assertArrayHasKey(10, $stats);
        self::assertEquals(1, $stats[10]->getTouchdowns());
        self::assertEquals(3, $stats[10]->getSpp());
    }

    public function testCollectStatsCompletion(): void
    {
        $events = [
            GameEvent::passAttempt(10, '5,7', '5,4', 'short', 3, 4, 'accurate'),
        ];

        $stats = $this->spp->collectStats($events);
        self::assertArrayHasKey(10, $stats);
        self::assertEquals(1, $stats[10]->getCompletions());
    }

    public function testCollectStatsFumbleNotCounted(): void
    {
        $events = [
            GameEvent::passAttempt(10, '5,7', '5,4', 'short', 3, 1, 'fumble'),
        ];

        $stats = $this->spp->collectStats($events);
        self::assertEmpty($stats);
    }

    public function testCollectStatsInterception(): void
    {
        $events = [
            GameEvent::interception(20, 4, 5, true),
        ];

        $stats = $this->spp->collectStats($events);
        self::assertArrayHasKey(20, $stats);
        self::assertEquals(1, $stats[20]->getInterceptions());
        self::assertEquals(2, $stats[20]->getSpp());
    }

    public function testCollectStatsFailedInterceptionNotCounted(): void
    {
        $events = [
            GameEvent::interception(20, 4, 2, false),
        ];

        $stats = $this->spp->collectStats($events);
        self::assertEmpty($stats);
    }

    public function testCollectStatsMultipleEvents(): void
    {
        $events = [
            GameEvent::passAttempt(10, '5,7', '5,4', 'short', 3, 4, 'accurate'),
            GameEvent::touchdown(10, 'Home'),
            GameEvent::interception(20, 4, 5, true),
            GameEvent::touchdown(10, 'Home'),
        ];

        $stats = $this->spp->collectStats($events);
        self::assertEquals(2, $stats[10]->getTouchdowns());
        self::assertEquals(1, $stats[10]->getCompletions());
        self::assertEquals(7, $stats[10]->getSpp()); // 3+3+1
        self::assertEquals(2, $stats[20]->getSpp()); // 2
    }

    // --- MVP tests ---

    public function testAwardMvp(): void
    {
        $stats = [];
        $playerIds = [1, 2, 3, 4, 5];

        $stats = $this->spp->awardMvp($playerIds, $stats, 0);
        self::assertTrue($stats[1]->isMvp());
        self::assertEquals(5, $stats[1]->getSpp());
    }

    public function testAwardMvpToExistingStats(): void
    {
        $stats = [
            10 => (new MatchStatsDTO(10))->withTouchdown(),
        ];
        $playerIds = [10, 20, 30];

        $stats = $this->spp->awardMvp($playerIds, $stats, 0);
        self::assertTrue($stats[10]->isMvp());
        self::assertEquals(8, $stats[10]->getSpp()); // 3 + 5
    }

    public function testAwardMvpEmptyPlayerList(): void
    {
        $stats = $this->spp->awardMvp([], [], 0);
        self::assertEmpty($stats);
    }

    public function testAwardMvpRandomDistribution(): void
    {
        $playerIds = [10, 20, 30];

        // Index 0 → player 10
        $stats0 = $this->spp->awardMvp($playerIds, [], 0);
        self::assertTrue($stats0[10]->isMvp());

        // Index 1 → player 20
        $stats1 = $this->spp->awardMvp($playerIds, [], 1);
        self::assertTrue($stats1[20]->isMvp());

        // Index 2 → player 30
        $stats2 = $this->spp->awardMvp($playerIds, [], 2);
        self::assertTrue($stats2[30]->isMvp());

        // Index 5 → wraps to player 30 (5 % 3 = 2)
        $stats5 = $this->spp->awardMvp($playerIds, [], 5);
        self::assertTrue($stats5[30]->isMvp());
    }
}
