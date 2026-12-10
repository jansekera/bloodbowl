<?php

declare(strict_types=1);

namespace App\Tests\Engine;

use App\DTO\GameState;
use App\DTO\PendingDivingCatchDTO;
use App\DTO\PendingJuggernautDTO;
use App\DTO\PendingPilingOnDTO;
use App\DTO\PendingSideStepDTO;
use App\DTO\PendingWrestleDTO;
use App\DTO\ReplayContext;
use App\Engine\RulesEngine;
use App\Enum\ActionType;
use App\Enum\TeamSide;
use App\ValueObject\Position;
use PHPUnit\Framework\Attributes\DataProvider;
use PHPUnit\Framework\TestCase;

/**
 * P339 (mutační testy RulesEngine 10. 12. 2026): otázky kouči uprostřed akce mají přednost před vším — dokud čekají,
 * smí přijít jen odpověď, a ta jen v platném tvaru; bez otázky odpověď není na co. Jeden test pro všechny otázky
 * ano/ne (Diving Catch, Juggernaut, Wrestle, Piling On) a pro Side Step (pole jen z nabídnutých).
 */
final class OtazkyKoucValidaceTest extends TestCase
{
    private static function stav(): GameState
    {
        return (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, id: 1)
            ->addPlayer(TeamSide::AWAY, 6, 5, id: 2)
            ->withBallOffPitch()
            ->build();
    }

    private static function prehrani(): ReplayContext
    {
        return new ReplayContext(ActionType::MOVE, ['playerId' => 1]);
    }

    /** @return array<string, array{GameState, ActionType, string}> */
    public static function otazkyAnoNe(): array
    {
        $s = self::stav();

        return [
            'Diving Catch' => [$s->withPendingDivingCatch(new PendingDivingCatchDTO(1, new Position(5, 6), self::prehrani())), ActionType::RESOLVE_DIVING_CATCH, 'Diving Catch question'],
            'Juggernaut' => [$s->withPendingJuggernaut(new PendingJuggernautDTO(1, 2, self::prehrani())), ActionType::RESOLVE_JUGGERNAUT, 'Juggernaut question'],
            'Wrestle' => [$s->withPendingWrestle(new PendingWrestleDTO(1, 2, self::prehrani())), ActionType::RESOLVE_WRESTLE, 'Wrestle question'],
            'Piling On' => [$s->withPendingPilingOn(new PendingPilingOnDTO(1, 2, true, self::prehrani())), ActionType::RESOLVE_PILING_ON, 'Piling On question'],
        ];
    }

    #[DataProvider('otazkyAnoNe')]
    public function testCekajiciOtazkaPustiJenOdpovedSBooleanem(GameState $s, ActionType $odpoved, string $otazka): void
    {
        $pravidla = new RulesEngine();

        self::assertSame(["Must answer the {$otazka} first"], $pravidla->validate($s, ActionType::END_TURN, []));
        self::assertSame([], $pravidla->validate($s, $odpoved, ['use' => true]));
        self::assertSame([], $pravidla->validate($s, $odpoved, ['use' => false]));
        self::assertSame(['use must be a boolean'], $pravidla->validate($s, $odpoved, []));
        self::assertSame(['use must be a boolean'], $pravidla->validate($s, $odpoved, ['use' => 'true']));
    }

    #[DataProvider('otazkyAnoNe')]
    public function testBezOtazkyOdpovedNeniNaCo(GameState $s, ActionType $odpoved, string $otazka): void
    {
        self::assertSame(["No pending {$otazka}"], (new RulesEngine())->validate(self::stav(), $odpoved, ['use' => true]));
    }

    private static function sideStep(): GameState
    {
        $pole = [new Position(7, 4), new Position(7, 6)];

        return self::stav()->withPendingSideStep(new PendingSideStepDTO(2, $pole, $pole[0], self::prehrani()));
    }

    public function testSideStepJenNabidnutePole(): void
    {
        $pravidla = new RulesEngine();
        $s = self::sideStep();

        self::assertSame(['Must answer the Side Step question first'], $pravidla->validate($s, ActionType::END_TURN, []));
        self::assertSame(['use must be a boolean'], $pravidla->validate($s, ActionType::RESOLVE_SIDE_STEP, []));
        self::assertSame([], $pravidla->validate($s, ActionType::RESOLVE_SIDE_STEP, ['use' => false]));
        self::assertSame([], $pravidla->validate($s, ActionType::RESOLVE_SIDE_STEP, ['use' => true, 'x' => 7, 'y' => 6]));
        // x z jednoho nabídnutého pole, y z druhého ⇒ pole nabídnuté nebylo
        self::assertSame(['Side Step square not offered'], $pravidla->validate($s, ActionType::RESOLVE_SIDE_STEP, ['use' => true, 'x' => 7, 'y' => 5]));
        self::assertSame(['Side Step square not offered'], $pravidla->validate($s, ActionType::RESOLVE_SIDE_STEP, ['use' => true]));
    }

    public function testSideStepBezOtazkyOdpovedNeniNaCo(): void
    {
        self::assertSame(['No pending Side Step question'], (new RulesEngine())->validate(self::stav(), ActionType::RESOLVE_SIDE_STEP, ['use' => false]));
    }
}
