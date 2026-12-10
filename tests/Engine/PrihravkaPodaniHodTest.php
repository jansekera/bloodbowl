<?php

declare(strict_types=1);

namespace App\Tests\Engine;

use App\DTO\GameState;
use App\DTO\MatchPlayerDTO;
use App\Engine\RulesEngine;
use App\Enum\ActionType;
use App\Enum\SkillName;
use App\Enum\TeamSide;
use PHPUnit\Framework\TestCase;

/**
 * P339 (mutační testy RulesEngine 10. 12. 2026): přihrávka, podání a hod spoluhráčem — kdo smí (nosič míče),
 * komu (sousední stojící spoluhráč; u hodu se Right Stuff, ř. 8608-8613) a že cíl hodu má obě souřadnice.
 * Nosič HOME 1 (5,7); spoluhráči 3 (6,7) stojí, 4 (5,8) stojí, 5 (4,7) leží, 6 (9,9) daleko.
 */
final class PrihravkaPodaniHodTest extends TestCase
{
    /**
     * @param list<SkillName> $vrhac
     * @param list<SkillName> $spoluhraci
     */
    private static function stav(array $vrhac = [], array $spoluhraci = []): GameState
    {
        return (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 7, skills: $vrhac, id: 1)
            ->addPlayer(TeamSide::HOME, 6, 7, skills: $spoluhraci, id: 3)
            ->addPlayer(TeamSide::HOME, 5, 8, skills: $spoluhraci, id: 4)
            ->addPronePlayer(TeamSide::HOME, 4, 7, skills: $spoluhraci, id: 5)
            ->addPlayer(TeamSide::HOME, 9, 9, skills: $spoluhraci, id: 6)
            ->addPlayer(TeamSide::AWAY, 20, 7, id: 2)
            ->withBallCarried(1)
            ->build();
    }

    /**
     * @param list<MatchPlayerDTO> $hraci
     * @return list<int>
     */
    private static function id(array $hraci): array
    {
        $id = array_map(static fn(MatchPlayerDTO $p): int => $p->getId(), $hraci);
        sort($id);

        return $id;
    }

    public function testPrihravkaJenNosicSCilem(): void
    {
        $pravidla = PravidlaHry::nove();
        $s = self::stav();

        self::assertSame([], $pravidla->validate($s, ActionType::PASS, ['playerId' => 1, 'targetX' => 8, 'targetY' => 7]));
        self::assertSame(['Target position (targetX, targetY) is required'], $pravidla->validate($s, ActionType::PASS, ['playerId' => 1, 'targetX' => 8]));
        self::assertSame(['Target position (targetX, targetY) is required'], $pravidla->validate($s, ActionType::PASS, ['playerId' => 1, 'targetY' => 7]));
        self::assertSame(['Player must be carrying the ball to pass'], $pravidla->validate($s, ActionType::PASS, ['playerId' => 3, 'targetX' => 8, 'targetY' => 7]));
    }

    public function testPodaniJenNosicSousedoviKteryStoji(): void
    {
        $pravidla = PravidlaHry::nove();
        $s = self::stav();

        self::assertSame([], $pravidla->validate($s, ActionType::HAND_OFF, ['playerId' => 1, 'targetId' => 3]));
        self::assertSame(['Player must be carrying the ball to hand-off'], $pravidla->validate($s, ActionType::HAND_OFF, ['playerId' => 3, 'targetId' => 4]));
        self::assertSame(['Target must be standing'], $pravidla->validate($s, ActionType::HAND_OFF, ['playerId' => 1, 'targetId' => 5]));
        self::assertSame(['Target must be adjacent for hand-off'], $pravidla->validate($s, ActionType::HAND_OFF, ['playerId' => 1, 'targetId' => 6]));
    }

    public function testCilePodaniVsichniSousedniStojici(): void
    {
        self::assertSame([3, 4], self::id((PravidlaHry::nove())->getHandOffTargets(self::stav(), self::stav()->requirePlayer(1))));
    }

    public function testHodSpoluhracemCilSObemaSouradnicemi(): void
    {
        $pravidla = PravidlaHry::nove();
        $s = self::stav([SkillName::ThrowTeamMate], [SkillName::RightStuff]);

        self::assertSame([], $pravidla->validate($s, ActionType::THROW_TEAM_MATE, ['playerId' => 1, 'targetId' => 3, 'targetX' => 9, 'targetY' => 7]));
        self::assertSame(['Target position (targetX, targetY) is required'], $pravidla->validate($s, ActionType::THROW_TEAM_MATE, ['playerId' => 1, 'targetId' => 3, 'targetX' => 9]));
        self::assertSame(['Target position (targetX, targetY) is required'], $pravidla->validate($s, ActionType::THROW_TEAM_MATE, ['playerId' => 1, 'targetId' => 3, 'targetY' => 7]));
        self::assertSame(['Target must be adjacent'], $pravidla->validate($s, ActionType::THROW_TEAM_MATE, ['playerId' => 1, 'targetId' => 6, 'targetX' => 9, 'targetY' => 7]));
    }

    /** Cíle hodu: sousední STOJÍCÍ spoluhráči s Right Stuff; vrhač se skillem, který smí jednat. */
    public function testCileHoduSpoluhracem(): void
    {
        $pravidla = PravidlaHry::nove();
        $s = self::stav([SkillName::ThrowTeamMate], [SkillName::RightStuff]);

        self::assertSame([3, 4], self::id($pravidla->getThrowTeamMateTargets($s, $s->requirePlayer(1))), 'ležící 5 a vzdálený 6 ne');
        $bezRightStuff = self::stav([SkillName::ThrowTeamMate]);
        self::assertSame([], $pravidla->getThrowTeamMateTargets($bezRightStuff, $bezRightStuff->requirePlayer(1)));
        $bezSkillu = self::stav([], [SkillName::RightStuff]);
        self::assertSame([], $pravidla->getThrowTeamMateTargets($bezSkillu, $bezSkillu->requirePlayer(1)));
        $jednal = $s->requirePlayer(1)->withHasActed(true)->withHasMoved(true);
        self::assertSame([], $pravidla->getThrowTeamMateTargets($s->withPlayer($jednal), $jednal));
    }
}
