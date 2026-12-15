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
 * Volí se PO hodu, jen když hod obrátí (uživatel 15. 12. 2026: „it also can be used after dodge roll is done“).
 */
final class BreakTackleKoucTest extends TestCase
{
    private static function stav(int $prehozy = 0, bool $dodge = false): GameState
    {
        $s = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, strength: 4, agility: 2, skills: $dodge ? [SkillName::BreakTackle, SkillName::Dodge] : [SkillName::BreakTackle], id: 1)
            ->addPlayer(TeamSide::AWAY, 6, 5, id: 2)
            ->withBallOffPitch()
            ->build();

        return $s->withHomeTeam($s->getHomeTeam()->withRerolls($prehozy));   // 0 = bez otázky na týmový přehoz
    }

    /** @param list<TeamSide> $lide */
    private static function resolver(array $lide, int $hod = 2, int $druhy = 1): ActionResolver
    {
        $r = new ActionResolver(new FixedDiceRoller([$hod, $druhy, 1, 1, 1]));
        $r->setHumanSides($lide);

        return $r;
    }

    /** @param list<TeamSide> $lide */
    private static function krok(GameState $s, array $lide = [], int $hod = 2, int $druhy = 1): ActionResult
    {
        return self::resolver($lide, $hod, $druhy)->resolve($s, ActionType::MOVE, ['playerId' => 1, 'x' => 4, 'y' => 5]);
    }

    public function testAiPouzije(): void
    {
        $r = self::krok(self::stav());

        self::assertFalse($r->isTurnover());
        self::assertTrue($r->getNewState()->requirePlayer(1)->isBreakTackleUsedThisTurn());
    }

    /** Kouč dostane otázku po hodu (hod 2: bez Break Tackle neprojde, s ním ano); „šetřit“ ⇒ hod proti Obratnosti (2 < 4 ⇒ pád), Break Tackle zůstane. */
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

    /** Hod 5 projde i s Obratností ⇒ kouče se neptá a Break Tackle zůstane na další úhyb. */
    public function testHodProjdeBezNejNepta(): void
    {
        $r = self::krok(self::stav(), [TeamSide::HOME], hod: 5);

        self::assertNull($r->getNewState()->getPendingVolba());
        self::assertFalse($r->isTurnover());
        self::assertFalse($r->getNewState()->requirePlayer(1)->isBreakTackleUsedThisTurn());
    }

    /** Hod 1 neprojde ani se Silou, přehoz Dodge 3 se Silou ano ⇒ AI ho použije na přehozený hod. */
    public function testPoPrehozuDodge(): void
    {
        $r = self::krok(self::stav(dodge: true), hod: 1, druhy: 3);

        self::assertFalse($r->isTurnover());
        self::assertTrue($r->getNewState()->requirePlayer(1)->isBreakTackleUsedThisTurn());
    }

    /** Kouč Break Tackle odmítne ⇒ další otázka je týmový přehoz, ne znovu Break Tackle na týž hod. */
    public function testOdmitnutyBreakTackleSeNeptaZnovu(): void
    {
        $q = self::krok(self::stav(prehozy: 1), [TeamSide::HOME])->getNewState();
        self::assertSame('break_tackle', $q->getPendingVolba()?->getDruh());
        $dal = self::resolver([TeamSide::HOME])->resolve($q, ActionType::RESOLVE_VOLBA, ['use' => false])->getNewState();
        self::assertNotSame('break_tackle', $dal->getPendingVolba()?->getDruh());
    }
}
