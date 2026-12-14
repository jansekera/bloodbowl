<?php

declare(strict_types=1);

namespace App\Tests\Engine;

use App\DTO\ActionResult;
use App\DTO\GameEvent;
use App\DTO\GameState;
use App\Engine\ActionResolver;
use App\Engine\FixedDiceRoller;
use App\Enum\ActionType;
use App\Enum\SkillName;
use App\Enum\TeamSide;
use PHPUnit\Framework\TestCase;

/**
 * Dump-Off jako volba (P375, uživatel 14. 12. 2026 „bb nachystej všech 5 bodů … jako volitelné“; P311 20. 11.: „Dump-Off
 * se používá, když je na něj veden blitz a následný pass je méně rizikový“). Ř. 8093-8095: „This skill ALLOWS the player
 * to make a Quick Pass when an opponent declares that he will throw a block at him“. Dřív vždy na prvního v dosahu.
 * Útočník domácí na (5,5), nosič hostů s Dump-Off AG 3 na (6,5), spoluhráči AG 3 na (8,5) a (8,6).
 */
final class DumpOffKoucTest extends TestCase
{
    private static function stav(int $silaUtocnika = 3, bool $obranceBlock = false): GameState
    {
        return (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, strength: $silaUtocnika, id: 1)
            ->addPlayer(TeamSide::AWAY, 6, 5, agility: 3, skills: $obranceBlock ? [SkillName::DumpOff, SkillName::Block] : [SkillName::DumpOff], id: 2)
            ->addPlayer(TeamSide::AWAY, 8, 5, agility: 3, id: 3)
            ->addPlayer(TeamSide::AWAY, 8, 7, agility: 3, id: 4)
            ->withBallCarried(2)
            ->build();
    }

    /** @param list<TeamSide> $lide */
    private static function resolver(array $lide): ActionResolver
    {
        $r = new ActionResolver(new FixedDiceRoller([4, 4, 3, 3, 3, 3, 3, 3]));
        $r->setHumanSides($lide);

        return $r;
    }

    /** @param list<TeamSide> $lide */
    private static function blok(GameState $s, array $lide = []): ActionResult
    {
        return self::resolver($lide)->resolve($s, ActionType::BLOCK, ['playerId' => 1, 'targetId' => 2]);
    }

    /** @param list<GameEvent> $events */
    private static function hodil(array $events): bool
    {
        return in_array('dump_off', array_map(static fn(GameEvent $e): string => $e->getType(), $events), true);
    }

    /** Blok málo nebezpečný (stejná síla, obránce s Block: srazí jen Defender Down / Stumbles) ⇒ AI nehází. */
    public function testAiNehaziKdyzJeBlokMeneRiskantni(): void
    {
        $r = self::blok(self::stav(obranceBlock: true));

        self::assertFalse(self::hodil($r->getEvents()));
    }

    /** Silný útočník (3 kostky, volí on) ⇒ blok skoro jistě srazí ⇒ AI hodí. */
    public function testAiHodiKdyzJeBlokRiskantnejsi(): void
    {
        $r = self::blok(self::stav(silaUtocnika: 7));

        self::assertTrue(self::hodil($r->getEvents()));
        self::assertSame(3, $r->getNewState()->getBall()->getCarrierId(), 'přesná přihrávka 4, chytání 4');
    }

    /** Kouč nosiče volí komu (všichni v dosahu rychlé přihrávky), nebo nic. Přes uložený stav (web). */
    public function testKoucVoli(): void
    {
        $q = self::blok(self::stav(silaUtocnika: 7), [TeamSide::AWAY])->getNewState();
        $otazka = $q->getPendingVolba();
        self::assertNotNull($otazka);
        self::assertSame('dump_off', $otazka->getDruh());
        self::assertSame([['playerId' => 3], ['playerId' => 4]], $otazka->getOptions());
        self::assertTrue($otazka->smiOdmitnout());

        $ne = self::resolver([TeamSide::AWAY])->resolve(GameState::fromArray($q->toArray()), ActionType::RESOLVE_VOLBA, ['use' => false]);
        self::assertFalse(self::hodil($ne->getEvents()));

        $ctyrka = self::resolver([TeamSide::AWAY])->resolve($q, ActionType::RESOLVE_VOLBA, ['use' => true, 'playerId' => 4]);
        self::assertTrue(self::hodil($ctyrka->getEvents()));
        self::assertSame(4, $ctyrka->getNewState()->getBall()->getCarrierId());
    }
}
