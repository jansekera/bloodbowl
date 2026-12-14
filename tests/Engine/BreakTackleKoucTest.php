<?php

declare(strict_types=1);

namespace App\Tests\Engine;

use App\DTO\ActionResult;
use App\DTO\GameState;
use App\Engine\ActionResolver;
use App\Engine\FixedDiceRoller;
use App\Enum\ActionType;
use App\Enum\SkillName;
use App\Enum\TeamSide;
use App\ValueObject\Position;
use PHPUnit\Framework\TestCase;

/**
 * Break Tackle jako volba (uživatel 14. 12. 2026 „bb nachystej všech 5 bodů … jako volitelné“). Ř. 7987-7991: „The
 * player MAY use his Strength instead of his Agility when making a Dodge roll … only be used once per turn“. Dřív na
 * první úhyb, kde ST > AG, vždy. Domácí ST 4, AG 2 na (5,5) uhýbá na (4,5): s Obratností 4+, se Silou 2+; hod 2.
 */
final class BreakTackleKoucTest extends TestCase
{
    private static function stav(): GameState
    {
        $s = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, strength: 4, agility: 2, skills: [SkillName::BreakTackle], id: 1)
            ->addPlayer(TeamSide::AWAY, 6, 5, id: 2)
            ->withBallOffPitch()
            ->build();

        return $s->withHomeTeam($s->getHomeTeam()->withRerolls(0));   // bez otázky na týmový přehoz
    }

    /** @param list<TeamSide> $lide */
    private static function resolver(array $lide): ActionResolver
    {
        $r = new ActionResolver(new FixedDiceRoller([2, 1, 1, 1, 1]));
        $r->setHumanSides($lide);

        return $r;
    }

    /** @param list<TeamSide> $lide */
    private static function krok(GameState $s, array $lide = []): ActionResult
    {
        return self::resolver($lide)->resolve($s, ActionType::MOVE, ['playerId' => 1, 'x' => 4, 'y' => 5]);
    }

    public function testAiPouzije(): void
    {
        $r = self::krok(self::stav());

        self::assertFalse($r->isTurnover());
        self::assertTrue($r->getNewState()->requirePlayer(1)->isBreakTackleUsedThisTurn());
    }

    /** Kouč dostane otázku před hodem; „šetřit“ ⇒ hod proti Obratnosti (2 < 4 ⇒ pád), Break Tackle zůstane. */
    public function testKoucSmiSetrit(): void
    {
        $q = self::krok(self::stav(), [TeamSide::HOME])->getNewState();
        $otazka = $q->getPendingVolba();
        self::assertNotNull($otazka);
        self::assertSame('break_tackle', $otazka->getDruh());
        self::assertSame(['playerId' => 1], $otazka->getSuggested());
        self::assertEquals(new Position(5, 5), $q->requirePlayer(1)->requirePosition(), 'do odpovědi se nehází');

        $ne = self::resolver([TeamSide::HOME])->resolve(GameState::fromArray($q->toArray()), ActionType::RESOLVE_VOLBA, ['use' => false]);
        self::assertTrue($ne->isTurnover());
        self::assertFalse($ne->getNewState()->requirePlayer(1)->isBreakTackleUsedThisTurn());

        $ano = self::resolver([TeamSide::HOME])->resolve($q, ActionType::RESOLVE_VOLBA, ['use' => true, 'playerId' => 1]);
        self::assertFalse($ano->isTurnover());
        self::assertEquals(new Position(4, 5), $ano->getNewState()->requirePlayer(1)->requirePosition());
    }

    /** Použitý v tomhle kole ⇒ kouče se neptá (jednou za kolo). */
    public function testPouzityUzSeNepta(): void
    {
        $s = self::stav();
        $s = $s->withPlayer($s->requirePlayer(1)->withBreakTackleUsedThisTurn(true));

        self::assertNull(self::krok($s, [TeamSide::HOME])->getNewState()->getPendingVolba());
    }
}
