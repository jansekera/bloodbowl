<?php

declare(strict_types=1);

namespace App\Tests\Engine;

use App\DTO\ActionResult;
use App\DTO\GameState;
use App\Engine\ActionResolver;
use App\Engine\FixedDiceRoller;
use App\Engine\Pathfinder;
use App\Engine\RulesEngine;
use App\Enum\ActionType;
use App\Enum\GamePhase;
use App\Enum\TeamSide;
use App\ValueObject\Raw;
use PHPUnit\Framework\TestCase;

/**
 * P376 (uživatel 15. 12. 2026 „2 ano“): pole výkopu volí kouč kopajících. Ř. 261-264: „the coach of the kicking team
 * places the ball in any square in the opponent's half of the pitch, including the opponent's End Zone if he likes“.
 * Dřív pole volil engine i za kouče-člověka. Kopou hosté (bez Kick), přijímají domácí (půlka x 0..12).
 */
final class KickTargetKoucTest extends TestCase
{
    private static function rozestaveno(): GameState
    {
        $b = (new GameStateBuilder())->withPhase(GamePhase::SETUP)->withActiveTeam(TeamSide::HOME);
        foreach ([[12, 4], [12, 5], [12, 9], [8, 2], [8, 12], [5, 9], [9, 7], [10, 3], [10, 11], [3, 7], [5, 5]] as [$x, $y]) {
            $b = $b->addPlayer(TeamSide::HOME, $x, $y);
        }
        foreach ([[13, 4], [13, 5], [13, 9], [16, 2], [16, 4], [16, 10], [16, 12], [19, 5], [19, 9], [22, 7], [18, 7]] as [$x, $y]) {
            $b = $b->addPlayer(TeamSide::AWAY, $x, $y);
        }

        return $b->withBallOffPitch()->build()->withKickingTeam(TeamSide::AWAY);
    }

    /** @param list<TeamSide> $lide */
    private static function resolver(array $lide): ActionResolver
    {
        $r = new ActionResolver(new FixedDiceRoller([1, 1, ...array_fill(0, 40, 4)]));   // D8 1 (sever), D6 1
        $r->setHumanSides($lide);

        return $r;
    }

    private static function miril(ActionResult $r): string
    {
        foreach ($r->getEvents() as $e) {
            if ($e->getType() === 'kickoff') {
                return Raw::stringOr($e->getData(), 'kickTo', '');
            }
        }

        return '';
    }

    public function testAiVoliSamaBezOtazky(): void
    {
        $r = self::resolver([])->resolve(self::rozestaveno(), ActionType::END_SETUP, []);

        self::assertNull($r->getNewState()->getPendingVolba());
        self::assertNotSame('', self::miril($r));
    }

    /** Kouč kopajících: všechna pole půlky přijímajících (i koncová zóna), doporučení = pole enginu; odmítnout nejde. */
    public function testKoucVoliPole(): void
    {
        $ai = self::miril(self::resolver([])->resolve(self::rozestaveno(), ActionType::END_SETUP, []));
        $q = self::resolver([TeamSide::AWAY])->resolve(self::rozestaveno(), ActionType::END_SETUP, [])->getNewState();
        $otazka = $q->getPendingVolba();
        self::assertNotNull($otazka);
        self::assertSame('kick_target', $otazka->getDruh());
        self::assertFalse($otazka->smiOdmitnout());
        self::assertCount(13 * 15, $otazka->getOptions());
        self::assertContains(['x' => 0, 'y' => 0], $otazka->getOptions(), 'i koncová zóna přijímajících');
        self::assertNotContains(['x' => 13, 'y' => 7], $otazka->getOptions(), 'jen půlka soupeře');
        $s = $otazka->getSuggested();
        self::assertNotNull($s);
        self::assertSame($ai, '(' . $s['x'] . ',' . $s['y'] . ')');

        $r = self::resolver([TeamSide::AWAY])->resolve(GameState::fromArray($q->toArray()), ActionType::RESOLVE_VOLBA, ['use' => true, 'x' => 4, 'y' => 3]);
        self::assertSame('(4,3)', self::miril($r));
    }

    public function testPoleMimoPulkuNeprojde(): void
    {
        $q = self::resolver([TeamSide::AWAY])->resolve(self::rozestaveno(), ActionType::END_SETUP, [])->getNewState();

        self::assertNotSame([], (new RulesEngine(new Pathfinder()))->validate($q, ActionType::RESOLVE_VOLBA, ['use' => true, 'x' => 20, 'y' => 7]));
    }
}
