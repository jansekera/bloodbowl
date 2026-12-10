<?php

declare(strict_types=1);

namespace App\Tests\Engine;

use App\DTO\GameState;
use App\DTO\PendingBombRethrowDTO;
use App\DTO\PendingDivingCatchDTO;
use App\DTO\PendingGrabDTO;
use App\DTO\PendingJuggernautDTO;
use App\DTO\PendingPilingOnDTO;
use App\DTO\PendingRefereeDTO;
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
        $pravidla = PravidlaHry::nove();

        self::assertSame(["Must answer the {$otazka} first"], $pravidla->validate($s, ActionType::END_TURN, []));
        self::assertSame([], $pravidla->validate($s, $odpoved, ['use' => true]));
        self::assertSame([], $pravidla->validate($s, $odpoved, ['use' => false]));
        self::assertSame(['use must be a boolean'], $pravidla->validate($s, $odpoved, []));
        self::assertSame(['use must be a boolean'], $pravidla->validate($s, $odpoved, ['use' => 'true']));
    }

    #[DataProvider('otazkyAnoNe')]
    public function testBezOtazkyOdpovedNeniNaCo(GameState $s, ActionType $odpoved, string $otazka): void
    {
        self::assertSame(["No pending {$otazka}"], (PravidlaHry::nove())->validate(self::stav(), $odpoved, ['use' => true]));
    }

    private static function sideStep(): GameState
    {
        $pole = [new Position(7, 4), new Position(7, 6)];

        return self::stav()->withPendingSideStep(new PendingSideStepDTO(2, $pole, $pole[0], self::prehrani()));
    }

    public function testSideStepJenNabidnutePole(): void
    {
        $pravidla = PravidlaHry::nove();
        $s = self::sideStep();

        self::assertSame(['Must answer the Side Step question first'], $pravidla->validate($s, ActionType::END_TURN, []));
        self::assertSame(['use must be a boolean'], $pravidla->validate($s, ActionType::RESOLVE_SIDE_STEP, []));
        self::assertSame([], $pravidla->validate($s, ActionType::RESOLVE_SIDE_STEP, ['use' => false]));
        self::assertSame([], $pravidla->validate($s, ActionType::RESOLVE_SIDE_STEP, ['use' => true, 'x' => 7, 'y' => 6]));
        // x z jednoho nabídnutého pole, y z druhého ⇒ pole nabídnuté nebylo
        self::assertSame(['Side Step square not offered'], $pravidla->validate($s, ActionType::RESOLVE_SIDE_STEP, ['use' => true, 'x' => 7, 'y' => 5]));
        self::assertSame(['Side Step square not offered'], $pravidla->validate($s, ActionType::RESOLVE_SIDE_STEP, ['use' => true]));
    }

    /** Chycená bomba (P272): napřed kam ji hodit, obě souřadnice celá čísla, cíl jen z nabídnutých. */
    public function testBombaNapredKamJiHodit(): void
    {
        $pravidla = PravidlaHry::nove();
        $s = self::stav()->withPendingBombRethrow(new PendingBombRethrowDTO(1, [['x' => 8, 'y' => 5, 'range' => 'quick']], null, self::prehrani()));

        self::assertSame(['Must choose where to throw the caught bomb first'], $pravidla->validate($s, ActionType::END_TURN, []));
        self::assertSame(['targetX and targetY must be integers'], $pravidla->validate($s, ActionType::RESOLVE_BOMB_RETHROW, ['targetX' => 8]));
        self::assertSame(['Bomb cannot be thrown to that square'], $pravidla->validate($s, ActionType::RESOLVE_BOMB_RETHROW, ['targetX' => 8, 'targetY' => 6]));
        self::assertSame([], $pravidla->validate($s, ActionType::RESOLVE_BOMB_RETHROW, ['targetX' => 8, 'targetY' => 5]));
    }

    /**
     * Rozhodčí (P291): napřed odpověď; `bribe` i `argue` booleany; „Argue the call“ (ř. 1091-1100) jen
     * s trenérem na lavičce, podplatit jen s úplatkem — „ne“ je ale vždy platné.
     */
    public function testRozhodciNapredOdpovedAJenCoTymMa(): void
    {
        $pravidla = PravidlaHry::nove();
        $s = self::stav()->withPendingReferee(new PendingRefereeDTO(1, true, false, false));

        self::assertSame(['Must answer the referee first'], $pravidla->validate($s, ActionType::END_TURN, []));
        self::assertSame(['bribe and argue must be booleans'], $pravidla->validate($s, ActionType::RESOLVE_REFEREE, ['bribe' => false]));
        self::assertSame(['No bribe available'], $pravidla->validate($s, ActionType::RESOLVE_REFEREE, ['bribe' => true, 'argue' => false]));
        self::assertSame(['Head coach was sent off and cannot argue'], $pravidla->validate($s, ActionType::RESOLVE_REFEREE, ['bribe' => false, 'argue' => true]));
        self::assertSame([], $pravidla->validate($s, ActionType::RESOLVE_REFEREE, ['bribe' => false, 'argue' => false]));
    }

    /** Otázka na Grab (P224) přeruší blok před odtlačením — do odpovědi nejde nic jiného. */
    public function testGrabNapredOdpoved(): void
    {
        $s = self::stav()->withPendingGrab(new PendingGrabDTO('block', 1, 2, [new Position(7, 4)]));

        self::assertSame(['Must answer the Grab question first'], (PravidlaHry::nove())->validate($s, ActionType::END_TURN, []));
    }

    public function testSideStepBezOtazkyOdpovedNeniNaCo(): void
    {
        self::assertSame(['No pending Side Step question'], (PravidlaHry::nove())->validate(self::stav(), ActionType::RESOLVE_SIDE_STEP, ['use' => false]));
    }
}
