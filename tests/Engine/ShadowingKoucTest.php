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
 * Shadowing jako volba (uživatel 14. 12. 2026 „bb nachystej všech 5 bodů … jako volitelné“). Ř. 8455-8469: „The player
 * MAY use this skill“, „the player with Shadowing MAY move into the square vacated“, „only one of the opposing players
 * may attempt to shadow him“. Dřív zkoušel první nalezený a vždy vstoupil.
 * Domácí AG 3 MA 6 na (5,5) uhýbá na (4,5) (hod 4 projde); hosté se Shadowing MA 6 na (6,5); stín 1+1 + 6 − 6 = 2 ≤ 7.
 */
final class ShadowingKoucTest extends TestCase
{
    private static function stav(bool $dva = false): GameState
    {
        $b = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, agility: 3, id: 1)
            ->addPlayer(TeamSide::AWAY, 6, 5, skills: [SkillName::Shadowing], id: 2);
        if ($dva === true) {
            $b = $b->addPlayer(TeamSide::AWAY, 6, 6, movement: 7, skills: [SkillName::Shadowing], id: 3);
        }

        return $b->withBallOffPitch()->build();
    }

    /** @param list<TeamSide> $lide */
    private static function resolver(array $lide): ActionResolver
    {
        $r = new ActionResolver(new FixedDiceRoller([4, 1, 1, 4, 1, 1]));
        $r->setHumanSides($lide);

        return $r;
    }

    /** @param list<TeamSide> $lide */
    private static function krok(GameState $s, array $lide = []): ActionResult
    {
        return self::resolver($lide)->resolve($s, ActionType::MOVE, ['playerId' => 1, 'x' => 4, 'y' => 5]);
    }

    public function testAiVstoupi(): void
    {
        self::assertEquals(new Position(5, 5), self::krok(self::stav())->getNewState()->requirePlayer(2)->requirePosition());
    }

    /** Kouč stínujícího dostane po úspěšném hodu otázku; „ne“ ⇒ zůstane stát. Přes uložený stav (web). */
    public function testKoucSmiZustat(): void
    {
        $q = self::krok(self::stav(), [TeamSide::AWAY])->getNewState();
        $otazka = $q->getPendingVolba();
        self::assertNotNull($otazka);
        self::assertSame('shadowing', $otazka->getDruh());
        self::assertSame(['playerId' => 2], $otazka->getSuggested());

        $ne = self::resolver([TeamSide::AWAY])->resolve(GameState::fromArray($q->toArray()), ActionType::RESOLVE_VOLBA, ['use' => false]);
        self::assertEquals(new Position(6, 5), $ne->getNewState()->requirePlayer(2)->requirePosition());
        self::assertEquals(new Position(4, 5), $ne->getNewState()->requirePlayer(1)->requirePosition());

        $ano = self::resolver([TeamSide::AWAY])->resolve($q, ActionType::RESOLVE_VOLBA, ['use' => true, 'playerId' => 2]);
        self::assertEquals(new Position(5, 5), $ano->getNewState()->requirePlayer(2)->requirePosition());
    }

    /** Hod 8+ ⇒ stín neuspěl, kouče se na vstup neptá. */
    public function testNeuspesnyHodBezOtazky(): void
    {
        $r = new ActionResolver(new FixedDiceRoller([4, 6, 6]));
        $r->setHumanSides([TeamSide::AWAY]);
        $s = $r->resolve(self::stav(), ActionType::MOVE, ['playerId' => 1, 'x' => 4, 'y' => 5])->getNewState();

        self::assertNull($s->getPendingVolba());
        self::assertEquals(new Position(6, 5), $s->requirePlayer(2)->requirePosition());
    }

    /** Dva stínující: zkusí jen jeden (ř. 8468-8469) — AI ten s vyšším MA (lepší šance), kouč volí sám. */
    public function testZeDvouZkusiJeden(): void
    {
        $ai = self::krok(self::stav(dva: true))->getNewState();
        self::assertEquals(new Position(5, 5), $ai->requirePlayer(3)->requirePosition(), 'AI: MA 7');
        self::assertEquals(new Position(6, 5), $ai->requirePlayer(2)->requirePosition());

        $q = self::krok(self::stav(dva: true), [TeamSide::AWAY])->getNewState()->getPendingVolba();
        self::assertNotNull($q);
        self::assertSame('shadowing_kdo', $q->getDruh());
        self::assertSame([['playerId' => 3], ['playerId' => 2]], $q->getOptions());
    }
}
