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
 * Sražený obránce: zranění a Regenerace jednou (`rules_bb2016.txt` ř. 8406-8411: „roll a D6 for Regeneration after
 * the roll on the Casualty table … Regeneration rolls may not be re-rolled“), Mighty Blow útočníka +1 ke zranění
 * (ř. 8291-8293 „Knocked Down by this player during a block“). P339 (10. 12. 2026) — protějšek
 * `UtocnikSrazenNaBlokuTest`; blok dřív volal zranění bez Regenerace a Regeneraci zvlášť.
 * Útočník HOME (5,5), obránce AWAY (6,5) AV8, soupeř bez lékárníka; kostka bloku 6 = Defender Down.
 */
final class ObranceSrazenNaBlokuTest extends TestCase
{
    /**
     * @param list<SkillName> $utocnik
     * @param list<SkillName> $obrance
     * @param list<int> $kostky
     */
    private function blok(array $utocnik, array $obrance, array $kostky): ActionResult
    {
        $s = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, skills: $utocnik, id: 1)
            ->addPlayer(TeamSide::AWAY, 6, 5, armour: 8, skills: $obrance, id: 2)
            ->withBallOffPitch()
            ->build();
        $s = $s->withTeamState(TeamSide::AWAY, $s->getTeamState(TeamSide::AWAY)->withApothecaryUsed());

        return (new ActionResolver(new FixedDiceRoller($kostky)))
            ->resolve($s, ActionType::BLOCK, ['playerId' => 1, 'targetId' => 2, 'followUp' => false]);
    }

    public function testRegeneraceObranceJednou(): void
    {
        // Defender Down · brnění 5+4 = 9 > AV8 · zranění 6+6 = vyřazen · Casualty D6 4, D8 1 · Regenerace 1 neuspěje;
        //   6 navíc by uspěla, kdyby se házelo znovu
        $r = $this->blok([], [SkillName::Regeneration], [6, 5, 4, 6, 6, 4, 1, 1, 6]);

        $regenerace = array_filter($r->getEvents(), static fn($e): bool => $e->getType() === 'regeneration');
        self::assertCount(1, $regenerace);
        self::assertSame(PlayerState::INJURED, $r->getNewState()->requirePlayer(2)->getState());
    }

    public function testMightyBlowPridaKeZraneni(): void
    {
        // brnění 5+4 = 9 > AV8 · zranění 4+3 = 7 omráčen, s Mighty Blow 8 = KO (ř. 8291-8293; brnění už prolomené)
        $s = $this->blok([SkillName::MightyBlow], [], [6, 5, 4, 4, 3])->getNewState();
        $bez = $this->blok([], [], [6, 5, 4, 4, 3])->getNewState();

        self::assertSame(PlayerState::KO, $s->requirePlayer(2)->getState());
        self::assertSame(PlayerState::STUNNED, $bez->requirePlayer(2)->getState(), 'fixtura: bez Mighty Blow omráčen');
    }
}
