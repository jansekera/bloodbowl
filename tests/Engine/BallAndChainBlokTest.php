<?php

declare(strict_types=1);

namespace App\Tests\Engine;

use App\DTO\ActionResult;
use App\DTO\GameEvent;
use App\DTO\GameState;
use App\Engine\ActionResolver;
use App\Engine\FixedDiceRoller;
use App\Enum\ActionType;
use App\Enum\PlayerState;
use App\Enum\SkillName;
use App\Enum\TeamSide;
use App\ValueObject\Position;
use PHPUnit\Framework\TestCase;

/**
 * P366b (uživatel 14. 12. 2026 „b ano“): blok Ball & Chain „following normal blocking rules against whoever is in that
 * square, friend or foe (and it even ignores Foul Appearance!)“ (ř. 7819-7822) jde týmž vyhodnocením jako každý blok
 * (`BlockHandler::blokBnc`). Dřív zjednodušená kopie: bez Wrestle, přehozu kostek bloku, Fend, Piling On.
 * B&C domácí (5,7) MA 1, ST 3 vs soupeř ST 3 na (6,7) ⇒ 1 kostka; šablona 3 = rovně. Spoluhráč (1,1) čeká ⇒ bez GFI.
 * C++: `BallAndChainBlock.*` v test_ball_and_chain_handler.cpp.
 */
final class BallAndChainBlokTest extends TestCase
{
    /** @param list<SkillName> $souper */
    private static function stav(array $souper = [], int $prehozy = 0): GameState
    {
        $s = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 7, movement: 1, skills: [SkillName::BallAndChain, SkillName::NoHands], id: 1)
            ->addPlayer(TeamSide::AWAY, 6, 7, skills: $souper, id: 2)
            ->addPlayer(TeamSide::HOME, 1, 1, id: 3)
            ->withBallOffPitch()
            ->build();

        return $s->withHomeTeam($s->getHomeTeam()->withRerolls($prehozy));
    }

    /** @param list<int> $kostky */
    private static function hrat(GameState $s, array $kostky): ActionResult
    {
        return (new ActionResolver(new FixedDiceRoller($kostky)))->resolve($s, ActionType::BALL_AND_CHAIN, ['playerId' => 1]);
    }

    private static function pole(ActionResult $r, int $id): ?Position
    {
        return $r->getNewState()->requirePlayer($id)->getPosition();
    }

    /** Fend (ř. 8113-8118 „may not follow-up blocks made against this player“) — dřív B&C následoval vždy. */
    public function testFendZastaviPovinnyFollowUp(): void
    {
        $r = self::hrat(self::stav([SkillName::Fend]), [3, 3]);

        self::assertSame(7, self::pole($r, 2)?->getX(), 'odtlačen');
        self::assertEquals(new Position(5, 7), self::pole($r, 1), 'Fend: bez follow-upu');
    }

    /** Bez Fend povinný follow-up (ř. 7824-7825) zůstává. */
    public function testFollowUpJePovinny(): void
    {
        self::assertEquals(new Position(6, 7), self::pole(self::hrat(self::stav(), [3, 3]), 1));
    }

    /** Týmový přehoz kostek bloku (ř. 926-933): Attacker Down ⇒ AI přehodí ⇒ Pushed. Dřív B&C bez přehozu padl. */
    public function testTymovyPrehozKostekBloku(): void
    {
        $r = self::hrat(self::stav(prehozy: 1), [3, 1, 3, 3, 3, 3]);

        self::assertFalse($r->isTurnover());
        self::assertSame(0, $r->getNewState()->getHomeTeam()->getRerolls());
        self::assertSame(PlayerState::STANDING, $r->getNewState()->requirePlayer(1)->getState());
    }

    /**
     * Wrestle obránce na Both Down (ř. 8671-8676): oba leží bez brnění; B&C „Placed Prone … roll immediately for
     * injury“ (ř. 7826-7828), Stunned = KO; položení není turnover (ř. 368-372). Dřív Wrestle nebyl.
     */
    public function testWrestleObranceNaBothDown(): void
    {
        $r = self::hrat(self::stav([SkillName::Wrestle]), [3, 2, 3, 3, 3, 3]);

        self::assertSame(PlayerState::PRONE, $r->getNewState()->requirePlayer(2)->getState());
        self::assertSame(PlayerState::KO, $r->getNewState()->requirePlayer(1)->getState());
        self::assertFalse($r->isTurnover());
        self::assertContains('wrestle', array_map(static fn(GameEvent $e): string => $e->getType(), $r->getEvents()));
    }

    /** Foul Appearance blok B&C nezastaví (ř. 7821-7822) — žádný hod na odpor. */
    public function testFoulAppearanceNeplati(): void
    {
        $r = self::hrat(self::stav([SkillName::FoulAppearance]), [3, 3]);

        self::assertSame(7, self::pole($r, 2)?->getX());
        self::assertEquals(new Position(6, 7), self::pole($r, 1));
    }

    /**
     * Mighty Blow jen proti soupeři (ř. 8293-8295): sražený spoluhráč bez +1, ale turnover (ř. 366-367). Spoluhráči na
     * všech čtyřech stranách (natočení se vlastním vyhýbá), 2 kostky (asistence) 6 + 6 = jen Defender Down, brnění
     * 4+4 = 8 proti AV 8 drží — s Mighty Blow by prorazilo (9) a následovalo zranění.
     */
    public function testSpoluhracBezMightyBlowATurnover(): void
    {
        $b = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 7, movement: 1, skills: [SkillName::BallAndChain, SkillName::NoHands, SkillName::MightyBlow], id: 1);
        foreach ([[6, 7, 2], [4, 7, 3], [5, 6, 4], [5, 8, 5]] as [$x, $y, $id]) {
            $b = $b->addPlayer(TeamSide::HOME, $x, $y, armour: 8, id: $id);
        }
        $s = $b->withBallOffPitch()->build();
        $r = self::hrat($s->withHomeTeam($s->getHomeTeam()->withRerolls(0)), [3, 6, 6, 4, 4, 3, 3]);

        self::assertTrue($r->isTurnover());
        $lezi = array_filter([2, 3, 4, 5], static fn(int $id): bool => $r->getNewState()->requirePlayer($id)->getState() !== PlayerState::STANDING);
        self::assertCount(1, $lezi, 'jeden spoluhráč sražen');
        self::assertSame(PlayerState::PRONE, $r->getNewState()->requirePlayer(array_values($lezi)[0])->getState(), 'brnění drží (bez Mighty Blow)');
    }
}
