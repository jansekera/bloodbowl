<?php

declare(strict_types=1);

namespace App\Tests\Engine;

use App\DTO\GameState;
use App\Engine\ActionResolver;
use App\Engine\FixedDiceRoller;
use App\Engine\RulesEngine;
use App\Enum\ActionType;
use App\Enum\TeamSide;
use App\Exception\ValidationException;
use PHPUnit\Framework\TestCase;

/**
 * P339 (mutační testy 10. 12. 2026): volba kostky bloku od kouče-člověka (`CHOOSE_BLOCK_DIE`) přijme jen platný vstup.
 *
 * `rules_bb2016.txt` ř. 633-634: "The coach of the stronger player picks which block dice is used" — vybírá se
 * jedna z hozených kostek ⇒ index 0 … počet−1. Chybějící index není „první kostka“ (dřív výchozí −1 → chyba až
 * náhodou), řetězec `"false"` u follow-upu není ano (dřív `(bool)` ⇒ true; ř. 608-611 volba kouče).
 * Útočník ST 4 proti ST 3 ⇒ 2 kostky, vybírá útočník (člověk).
 */
final class VolbaKostkyVstupTest extends TestCase
{
    private function cekaVolba(): GameState
    {
        $s = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, strength: 4, id: 1)
            ->addPlayer(TeamSide::AWAY, 6, 5, id: 2)
            ->withBallOffPitch()
            ->build();
        $r = $this->clovek([3, 4])->resolve($s, ActionType::BLOCK, ['playerId' => 1, 'targetId' => 2]);
        self::assertNotNull($r->getNewState()->getPendingBlock(), 'fixtura: čeká volba kostky');
        self::assertCount(2, $r->getNewState()->getPendingBlock()->getFaces());

        return $r->getNewState();
    }

    /** @param list<int> $kostky */
    private function clovek(array $kostky): ActionResolver
    {
        $r = new ActionResolver(new FixedDiceRoller($kostky));
        $r->setInteractiveBlocks(true);
        $r->setHumanSides([TeamSide::HOME]);

        return $r;
    }

    public function testIndexZaPosledniKostkouSeOdmitne(): void
    {
        $s = $this->cekaVolba();
        self::assertSame(['Invalid face index'], (new RulesEngine())->validate($s, ActionType::CHOOSE_BLOCK_DIE, ['faceIndex' => 2]));

        $this->expectException(\InvalidArgumentException::class);
        $this->expectExceptionMessage('Invalid face index');
        $this->clovek([1, 1])->resolve($s, ActionType::CHOOSE_BLOCK_DIE, ['faceIndex' => 2]);
    }

    public function testZapornyIndexSeOdmitne(): void
    {
        $s = $this->cekaVolba();

        $this->expectException(\InvalidArgumentException::class);
        $this->expectExceptionMessage('Invalid face index');
        $this->clovek([1, 1])->resolve($s, ActionType::CHOOSE_BLOCK_DIE, ['faceIndex' => -1]);
    }

    public function testPosledniKostkaPlati(): void
    {
        $r = $this->clovek([1, 1, 1, 1])->resolve($this->cekaVolba(), ActionType::CHOOSE_BLOCK_DIE, ['faceIndex' => 1]);

        self::assertNull($r->getNewState()->getPendingBlock(), 'index počet−1 je platný');
    }

    public function testChybejiciIndexNeniPrvniKostka(): void
    {
        $s = $this->cekaVolba();
        self::assertSame(['faceIndex is required'], (new RulesEngine())->validate($s, ActionType::CHOOSE_BLOCK_DIE, []));

        $this->expectException(ValidationException::class);
        $this->clovek([1, 1])->resolve($s, ActionType::CHOOSE_BLOCK_DIE, []);
    }

    public function testFollowUpMusiBytBoolean(): void
    {
        $s = $this->cekaVolba();

        self::assertSame(
            ['followUp must be a boolean'],
            (new RulesEngine())->validate($s, ActionType::CHOOSE_BLOCK_DIE, ['faceIndex' => 0, 'followUp' => 'false']),
        );
        self::assertSame([], (new RulesEngine())->validate($s, ActionType::CHOOSE_BLOCK_DIE, ['faceIndex' => 0, 'followUp' => false]));
    }
}
