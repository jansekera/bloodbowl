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
 * SURE HANDS RUŠÍ STRIP BALL (audit parity 08.10.2026, nález 10).
 *
 * `rules_bb2016.txt` ř. 8544-8546 (Sure Hands): "In addition, the Strip Ball skill **will
 * not work against a player with this skill**." Totéž ř. 973-976.
 * Strip Ball ř. 8518-8521: "applying a 'Pushed' or 'Defender Stumbles' result will cause
 * the opposing player to drop the ball in the square that they are pushed to, even if the
 * opposing player is not Knocked Down."
 *
 * Stará mechanika: Sure Hands se v bloku nekontrolovalo -- nosič o míč přišel pouhým
 * odtlačením.
 *
 * Kostky: 3 = Pushed (1 kostka). Další kostka (D8 = 1) je odskok vyraženého míče; hodí ji
 * jen větev, kde Strip Ball platí.
 */
final class StripBallSureHandsTest extends TestCase
{
    /**
     * @param list<SkillName> $nosic
     * @param list<int> $kostky
     * @param list<SkillName> $utocnik navíc ke Strip Ball
     */
    private function blok(array $nosic, array $kostky = [3, 1], array $utocnik = []): ActionResult
    {
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 7, skills: [SkillName::StripBall, ...$utocnik], id: 1)
            ->addPlayer(TeamSide::AWAY, 6, 7, skills: $nosic, id: 2)
            ->withBallCarried(2)
            ->withNoRerolls()->build();

        return (new ActionResolver(new FixedDiceRoller($kostky)))
            ->resolve($state, ActionType::BLOCK, ['playerId' => 1, 'targetId' => 2]);
    }

    /** @return list<string> */
    private function typy(ActionResult $r): array
    {
        return array_map(fn($e) => $e->getType(), $r->getEvents());
    }

    public function testOdtlacenyNosicSeSureHandsMicDrzi(): void
    {
        $r = $this->blok([SkillName::SureHands]);
        $po = $r->getNewState();

        self::assertContains('push', $this->typy($r), 'fixtura: nosič byl odtlačen');
        self::assertNotContains('strip_ball', $this->typy($r), 'ř. 8545-8546');
        self::assertSame(2, $po->getBall()->getCarrierId(), 'ř. 8545-8546: Strip Ball proti Sure Hands neplatí');
        self::assertTrue($po->getBall()->getPosition()?->equals($po->requirePlayer(2)->requirePosition()), 'míč jde s nosičem');
        self::assertSame(PlayerState::STANDING, $po->requirePlayer(2)->getState());
    }

    /**
     * P339: odtlačený nosič pustí míč JEDNOU, na poli, kam byl odtlačen (ř. 8518-8521) — větev pro obránce, který
     * zůstal stát na svém poli (Stand Firm, zakořenění), se k odtlačenému nepřidá. Kostky navíc chytí případný druhý
     * odraz asercí. (Mutanty té větve zabíjí test Both Down níž: po odtlačení už míč obránce nemá.)
     */
    public function testOdtlacenyNosicPustiMicJednou(): void
    {
        $r = $this->blok([], [3, 1, 1, 1]);

        self::assertCount(1, array_filter($this->typy($r), static fn(string $t): bool => $t === 'strip_ball'));
    }

    /**
     * P339 (mutanti `&&` → `||` v podmínce „obránce zůstal na poli“): Strip Ball platí jen na Pushed / Defender
     * Stumbles (ř. 8518-8519) — ne na Both Down, kde oba s Blockem stojí.
     */
    public function testBothDownSBlockemMicNevyrazi(): void
    {
        $r = $this->blok([SkillName::Block], [2, 1, 1], [SkillName::Block]);
        $po = $r->getNewState();

        self::assertSame(PlayerState::STANDING, $po->requirePlayer(2)->getState(), 'fixtura: oba s Blockem stojí');
        self::assertNotContains('strip_ball', $this->typy($r));
        self::assertSame(2, $po->getBall()->getCarrierId());
    }

    public function testKontrolaBezSureHandsStripBallMicVyrazi(): void
    {
        $r = $this->blok([]);

        self::assertContains('strip_ball', $this->typy($r), 'ř. 8518-8521');
        self::assertNotSame(2, $r->getNewState()->getBall()->getCarrierId());
    }
}
