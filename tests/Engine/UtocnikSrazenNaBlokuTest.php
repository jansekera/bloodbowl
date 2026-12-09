<?php

declare(strict_types=1);

namespace App\Tests\Engine;

use App\DTO\ActionResult;
use App\Engine\ActionResolver;
use App\Engine\FixedDiceRoller;
use App\Enum\ActionType;
use App\Enum\PlayerState;
use App\Enum\SkillName;
use App\Enum\TeamSide;
use PHPUnit\Framework\TestCase;

/**
 * Útočník sražený vlastním blokem (Attacker Down, ř. 511-512; turnover ř. 603-607): brnění bez modifikátorů (+3 jen o nositele pily,
 * ř. 8011-8013), po zranění Regenerace jednou (ř. 8406-8411: „Regeneration rolls may not be re-rolled“). P339.
 * Útočník HOME (5,5) AV8 bez přehozů a lékárníka, obránce AWAY (6,5); kostka bloku 1 = Attacker Down.
 */
final class UtocnikSrazenNaBlokuTest extends TestCase
{
    /**
     * @param list<SkillName> $skills
     * @param list<int> $kostky
     */
    private function blok(array $skills, array $kostky): ActionResult
    {
        $s = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, armour: 8, skills: $skills, id: 1)
            ->addPlayer(TeamSide::AWAY, 6, 5, id: 2)
            ->withBallOffPitch()
            ->build();
        $s = $s->withTeamState(TeamSide::HOME, $s->getTeamState(TeamSide::HOME)->withRerolls(0)->withApothecaryUsed());

        return (new ActionResolver(new FixedDiceRoller($kostky)))->resolve($s, ActionType::BLOCK, ['playerId' => 1, 'targetId' => 2]);
    }

    /** Brnění 5+4 = 9 > AV8 prolomí; zranění 1+1 = omráčen. */
    public function testBrneniUtocnikaJeBezModifikatoru(): void
    {
        $r = $this->blok([], [1, 5, 4, 1, 1]);

        self::assertTrue($r->isTurnover());
        self::assertSame(PlayerState::STUNNED, $r->getNewState()->requirePlayer(1)->getState());
    }

    /** Brnění 5+4 prolomí, zranění 6+6 = zranění, D68 4|1 = Miss Next Game, Regenerace 1 neuspěje — hází se jednou. */
    public function testRegeneraceUtocnikaJednou(): void
    {
        $r = $this->blok([SkillName::Regeneration], [1, 5, 4, 6, 6, 4, 1, 1, 6]);

        $regenerace = array_filter($r->getEvents(), static fn($e): bool => $e->getType() === 'regeneration');
        self::assertCount(1, $regenerace);
        self::assertSame(PlayerState::INJURED, $r->getNewState()->requirePlayer(1)->getState());
    }
}
