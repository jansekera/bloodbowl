<?php

declare(strict_types=1);

namespace App\Tests\Engine;

use App\DTO\GameEvent;
use App\DTO\GameState;
use App\Engine\ActionResolver;
use App\Engine\FixedDiceRoller;
use App\Enum\ActionType;
use App\Enum\GamePhase;
use App\Enum\SkillName;
use App\Enum\TeamSide;
use App\ValueObject\Position;
use PHPUnit\Framework\TestCase;

/**
 * Kick-Off Return jako otázka kouči přijímajících (uživatel 12. 12. 2026 „2 ano“; C++ P200 z 14. 10.). Ř. 8249-8256
 * „A player on the receiving team … MAY use this skill“ — kouč volí kdo a kam (nebo nepoužít); AI volbu doporučí.
 * Přijímají domácí (člověk), kopou hosté; cíl výkopu (6,7), D8 3 a D6 1 ⇒ dopad (7,7). Hráč s Kick-Off Return na (4,3).
 */
final class KickOffReturnKoucTest extends TestCase
{
    /** @param bool $divingCatch domácí s Diving Catch na (8,8) vedle místa dopadu (místo hráče na (8,10)) */
    private static function rozestaveno(bool $divingCatch = false): GameState
    {
        $b = (new GameStateBuilder())->withPhase(GamePhase::SETUP)->withActiveTeam(TeamSide::HOME);
        foreach ([[12, 6], [12, 7], [12, 8], [8, 2], [8, 4], [8, 12], [5, 5], [5, 9], [3, 7]] as [$x, $y]) {
            $b = $b->addPlayer(TeamSide::HOME, $x, $y);
        }
        $b = $divingCatch ? $b->addPlayer(TeamSide::HOME, 8, 8, skills: [SkillName::DivingCatch], id: 51) : $b->addPlayer(TeamSide::HOME, 8, 10);
        $b = $b->addPlayer(TeamSide::HOME, 4, 3, skills: [SkillName::KickOffReturn], id: 50);
        foreach ([[13, 6], [13, 7], [13, 8], [16, 2], [16, 4], [16, 10], [16, 12], [19, 5], [19, 9], [22, 7], [18, 7]] as [$x, $y]) {
            $b = $b->addPlayer(TeamSide::AWAY, $x, $y);
        }

        return $b->withBallOffPitch()->build()->withKickingTeam(TeamSide::AWAY);
    }

    /** @param list<int> $kostky */
    private static function resolver(array $kostky): ActionResolver
    {
        $r = new ActionResolver(new FixedDiceRoller($kostky));
        $r->setHumanSides([TeamSide::HOME]);

        return $r;
    }

    private static function otazka(): GameState
    {
        return self::resolver([3, 1])->resolve(self::rozestaveno(), ActionType::END_SETUP, [])->getNewState();
    }

    /**
     * @param list<GameEvent> $events
     * @return list<string>
     */
    private static function typy(array $events): array
    {
        return array_map(static fn(GameEvent $e): string => $e->getType(), $events);
    }

    public function testKoucDostaneNabidkuAZatimSeNicNehne(): void
    {
        $q = self::otazka();
        $otazka = $q->getPendingKickOffReturn();

        self::assertNotNull($otazka);
        self::assertSame([50], array_values(array_unique(array_column($otazka->getOptions(), 'playerId'))), 'jen hráč s Kick-Off Return');
        self::assertContains(['playerId' => 50, 'x' => 5, 'y' => 4], $otazka->getOptions());
        self::assertNotContains(['playerId' => 50, 'x' => 8, 'y' => 7], $otazka->getOptions(), 'nejvýš 3 pole');
        self::assertSame(50, $otazka->getSuggested()['playerId'] ?? null, 'AI doporučí');
        self::assertEquals(new Position(4, 3), $q->requirePlayer(50)->requirePosition());
        self::assertSame([['type' => 'resolve_kick_off_return']], PravidlaHry::nove()->getAvailableActions($q));
        self::assertNotSame([], PravidlaHry::nove()->validate($q, ActionType::RESOLVE_KICK_OFF_RETURN, ['use' => true, 'playerId' => 50, 'x' => 9, 'y' => 9]), 'jen nabídnuté');
        self::assertSame([], PravidlaHry::nove()->validate($q, ActionType::RESOLVE_KICK_OFF_RETURN, ['use' => true, 'playerId' => 50, 'x' => 5, 'y' => 4]));
        self::assertNotSame([], PravidlaHry::nove()->validate($q, ActionType::END_TURN, []), 'nejdřív odpověď');
    }

    /** Kouč zvolí jiné pole než AI: hráč tam jde a výkop pokračuje (tabulka 1+3, odraz D8 3); i přes uložený stav (web). */
    public function testAnoNaZvolenePole(): void
    {
        $po = self::resolver([1, 3, 3, ...array_fill(0, 20, 4)])
            ->resolve(GameState::fromArray(self::otazka()->toArray()), ActionType::RESOLVE_KICK_OFF_RETURN, ['use' => true, 'playerId' => 50, 'x' => 5, 'y' => 4]);
        $s = $po->getNewState();

        self::assertNull($s->getPendingKickOffReturn());
        self::assertEquals(new Position(5, 4), $s->requirePlayer(50)->requirePosition());
        self::assertSame(GamePhase::PLAY, $s->getPhase());
        self::assertContains('kick_off_return', self::typy($po->getEvents()));
    }

    /** „Ne“: nikdo se nepohne, výkop pokračuje. */
    public function testNeNikdoSeNepohne(): void
    {
        $po = self::resolver([1, 3, 3, ...array_fill(0, 20, 4)])
            ->resolve(self::otazka(), ActionType::RESOLVE_KICK_OFF_RETURN, ['use' => false]);

        self::assertEquals(new Position(4, 3), $po->getNewState()->requirePlayer(50)->requirePosition());
        self::assertNotContains('kick_off_return', self::typy($po->getEvents()));
        self::assertSame(GamePhase::PLAY, $po->getNewState()->getPhase());
    }

    /** Stav s otázkou se uloží a načte (web ukládá stav mezi požadavky). */
    public function testOtazkaPreziveUlozeni(): void
    {
        $q = self::otazka();

        self::assertEquals($q->getPendingKickOffReturn()?->toArray(), GameState::fromArray($q->toArray())->getPendingKickOffReturn()?->toArray());
    }

    /** AI přijímajících se neptá: rozhodne sama (pozitivní kontrola k otázce). */
    public function testAiSeNepta(): void
    {
        $r = new ActionResolver(new FixedDiceRoller([3, 1, 1, 3, 3, ...array_fill(0, 20, 4)]));
        $s = $r->resolve(self::rozestaveno(), ActionType::END_SETUP, [])->getNewState();

        self::assertNull($s->getPendingKickOffReturn());
        self::assertNotEquals(new Position(4, 3), $s->requirePlayer(50)->requirePosition());
    }
    /**
     * Dvě otázky v jednom výkopu: po Kick-Off Return se kouč ptá na Diving Catch. Odpověď na Kick-Off Return se uloží se
     * stavem a přehrání ji použije — kouče se znovu neptá a hráč skončí na zvoleném poli.
     */
    public function testOdpovedPreziveDalsiOtazku(): void
    {
        $q = self::resolver([3, 1])->resolve(self::rozestaveno(true), ActionType::END_SETUP, [])->getNewState();
        $dc = self::resolver([1, 3, 3, ...array_fill(0, 20, 4)])
            ->resolve(GameState::fromArray($q->toArray()), ActionType::RESOLVE_KICK_OFF_RETURN, ['use' => true, 'playerId' => 50, 'x' => 5, 'y' => 4])
            ->getNewState();
        self::assertNotNull($dc->getPendingDivingCatch(), 'fixtura: druhá otázka');

        $po = self::resolver(array_fill(0, 20, 4))->resolve(GameState::fromArray($dc->toArray()), ActionType::RESOLVE_DIVING_CATCH, ['use' => false])->getNewState();

        self::assertNull($po->getPendingKickOffReturn());
        self::assertEquals(new Position(5, 4), $po->requirePlayer(50)->requirePosition());
    }

    /** Čekající otázka zastaví tah AI i další akce (jako ostatní otázky s přehráním). */
    public function testCekajiciOtazkaZastaviHru(): void
    {
        self::assertTrue(self::otazka()->hasPendingReplayQuestion());
    }
}
