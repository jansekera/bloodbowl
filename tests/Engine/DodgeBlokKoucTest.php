<?php

declare(strict_types=1);

namespace App\Tests\Engine;

use App\DTO\ActionResult;
use App\DTO\GameState;
use App\Engine\ActionResolver;
use App\Engine\FixedDiceRoller;
use App\Enum\ActionType;
use App\Enum\PlayerState;
use App\Enum\SkillName;
use App\Enum\TeamSide;
use PHPUnit\Framework\TestCase;

/**
 * Dodge proti Defender Stumbles jako volba obránce (uživatel 14. 12. 2026 „bb nachystej všech 5 bodů … jako
 * volitelné“; parita s C++ `CoachQuestion::USE_DODGE`). Ř. 8090-8092: „the Dodge skill, IF USED, affects the results
 * rolled on the Block dice“. Dřív se použil vždy. Útočník AI (domácí, ST 3) blokuje obránce s Dodge (hosté); kostka
 * 5 = Defender Stumbles; brnění 1+1 drží.
 */
final class DodgeBlokKoucTest extends TestCase
{
    private static function stav(bool $tackle = false): GameState
    {
        return (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 7, skills: $tackle ? [SkillName::Tackle] : [], id: 1)
            ->addPlayer(TeamSide::AWAY, 6, 7, skills: [SkillName::Dodge], id: 2)
            ->withBallOffPitch()
            ->build();
    }

    /** @param list<TeamSide> $lide */
    private static function resolver(array $lide): ActionResolver
    {
        $r = new ActionResolver(new FixedDiceRoller([5, 1, 1, 1, 1]));
        $r->setHumanSides($lide);

        return $r;
    }

    /** @param list<TeamSide> $lide */
    private static function blok(GameState $s, array $lide = []): ActionResult
    {
        return self::resolver($lide)->resolve($s, ActionType::BLOCK, ['playerId' => 1, 'targetId' => 2]);
    }

    public function testAiDodgePouzije(): void
    {
        self::assertSame(PlayerState::STANDING, self::blok(self::stav())->getNewState()->requirePlayer(2)->getState());
    }

    /** Kouč obránce dostane otázku; „ne“ ⇒ sražen, „ano“ ⇒ jen odtlačen. Přes uložený stav (web). */
    public function testKoucVoli(): void
    {
        $q = self::blok(self::stav(), [TeamSide::AWAY])->getNewState();
        $otazka = $q->getPendingVolba();
        self::assertNotNull($otazka);
        self::assertSame('dodge_blok', $otazka->getDruh());
        self::assertSame(['playerId' => 2], $otazka->getSuggested());

        $ne = self::resolver([TeamSide::AWAY])->resolve(GameState::fromArray($q->toArray()), ActionType::RESOLVE_VOLBA, ['use' => false]);
        self::assertSame(PlayerState::PRONE, $ne->getNewState()->requirePlayer(2)->getState());

        $ano = self::resolver([TeamSide::AWAY])->resolve($q, ActionType::RESOLVE_VOLBA, ['use' => true, 'playerId' => 2]);
        self::assertSame(PlayerState::STANDING, $ano->getNewState()->requirePlayer(2)->getState());
    }

    /** Tackle útočníka Dodge ruší (ř. 8566-8571) ⇒ kouče se neptá, obránce sražen. */
    public function testProtiTackleSeNepta(): void
    {
        $s = self::blok(self::stav(tackle: true), [TeamSide::AWAY])->getNewState();

        self::assertNull($s->getPendingVolba());
        self::assertSame(PlayerState::PRONE, $s->requirePlayer(2)->getState());
    }
}
