<?php

declare(strict_types=1);

namespace App\Tests\AI;

use App\AI\GreedyAICoach;
use App\AI\LearningAICoach;
use App\DTO\GameState;
use App\Enum\ActionType;
use App\Enum\SkillName;
use App\Enum\TeamSide;
use App\Tests\Engine\GameStateBuilder;
use App\Tests\Engine\PravidlaHry;
use App\ValueObject\Raw;
use PHPUnit\Framework\TestCase;

/**
 * P379b (uživatel 16. 12. 2026: „sražení nosiče > surf nosiče > surf jiného hráče > vše ostatní“; parita s C++
 * `PripravaDavu.OfferPutsTheCarrierFirstThenTheSurf`). Cíl blitzu: soupeř, kterého rána z pole, kam blitz dojde, pošle do
 * davu (ř. 639, 650-651), má přednost před ostatními cíli kromě nosiče míče.
 *
 * Domácí 1 z (15,3) dojde bez hodu na (12,1); odtud rána pošle hosta 12 z lajny (12,0) do davu (všechna tři pole
 * odtlačení mimo hřiště). Host 15 (ST 2 = 2 kostky) na (17,2) do davu nejde. Míč drží host 13.
 */
final class SurfBlitzCileTest extends TestCase
{
    /** @param list<SkillName> $skillyCile */
    private static function stav(bool $nosicNaDosah = false, array $skillyCile = []): GameState
    {
        return (new GameStateBuilder())->withActiveTeam(TeamSide::HOME)
            ->addPlayer(TeamSide::HOME, 15, 3, id: 1)
            ->addPlayer(TeamSide::AWAY, 12, 0, skills: $skillyCile, id: 12)
            ->addPlayer(TeamSide::AWAY, 17, 2, strength: 2, id: 15)
            ->addPlayer(TeamSide::AWAY, $nosicNaDosah ? 16 : 3, $nosicNaDosah ? 7 : 10, id: 13)
            ->withBallCarried(13)->build();
    }

    /**
     * Nabídka blitzu u obou koučů (vstupní bod pro hráče a typ akce, jako `BlitzDiceThresholdTest::cilBlitzu`).
     *
     * @return array<string, ?int>
     */
    private function cilBlitzu(GameState $state): array
    {
        $rules = PravidlaHry::nove();
        $learning = new \ReflectionMethod(LearningAICoach::class, 'buildScoredAction');
        $greedy = new \ReflectionMethod(GreedyAICoach::class, 'scoreAction');
        $l = $learning->invoke(new LearningAICoach(null, 0.0), $state, $rules, ActionType::BLITZ, 1, TeamSide::HOME, 0.0);
        $g = $greedy->invoke(new GreedyAICoach(), $state, $rules, ActionType::BLITZ, 1, TeamSide::HOME);

        $cil = static fn(mixed $r): ?int => $r === null ? null : Raw::nullableInt(Raw::map(Raw::toMap($r, 'akce'), 'params'), 'targetId');

        return ['Learning' => $cil($l), 'Greedy' => $cil($g)];
    }

    public function testSurfJinehoPredDvemaKostkami(): void
    {
        foreach ($this->cilBlitzu(self::stav()) as $kouc => $cil) {
            self::assertSame(12, $cil, "{$kouc}: surf hosta 12 před 2 kostkami na hosta 15");
        }
    }

    /** Stand Firm: do davu ho rána nepošle ⇒ zpátky ke kostkám (pozitivní kontrola, že rozhoduje surf, ne kraj). */
    public function testStandFirmSurfNeni(): void
    {
        foreach ($this->cilBlitzu(self::stav(skillyCile: [SkillName::StandFirm])) as $kouc => $cil) {
            self::assertSame(15, $cil, "{$kouc}: Stand Firm, 2 kostky na hosta 15");
        }
    }

    /** Nosič na dosah (1 kostka, (16,7)) má přednost i před surfem jiného hráče. */
    public function testNosicPredSurfem(): void
    {
        foreach ($this->cilBlitzu(self::stav(nosicNaDosah: true)) as $kouc => $cil) {
            self::assertSame(13, $cil, "{$kouc}: nosič před surfem");
        }
    }
}
