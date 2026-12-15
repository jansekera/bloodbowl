<?php

declare(strict_types=1);

namespace App\Tests\Engine;

use App\DTO\ActionResult;
use App\DTO\GameEvent;
use App\DTO\GameState;
use App\Engine\ActionResolver;
use App\Engine\FixedDiceRoller;
use App\Enum\ActionType;
use App\Enum\GamePhase;
use App\Enum\SkillName;
use App\Enum\TeamSide;
use PHPUnit\Framework\TestCase;

/**
 * Kick jako volba (uživatel 14. 12. 2026 „bb nachystej všech 5 bodů … jako volitelné“). Ř. 8211-8213: „you MAY choose
 * to halve the number of squares that the ball scatters on kick-off“. Dřív se půlilo vždy. Kopou hosté (kopáč s Kick na
 * (18,7) — mimo lajnu a křídla), přijímají domácí; D8 3, D6 6 ⇒ půlený rozptyl 3, celý 6.
 */
final class KickKoucTest extends TestCase
{
    private static function rozestaveno(): GameState
    {
        $b = (new GameStateBuilder())->withPhase(GamePhase::SETUP)->withActiveTeam(TeamSide::HOME);
        foreach ([[12, 4], [12, 5], [12, 9], [8, 2], [8, 12], [5, 9], [9, 7], [10, 3], [10, 11], [3, 7], [5, 5]] as [$x, $y]) {
            $b = $b->addPlayer(TeamSide::HOME, $x, $y);
        }
        foreach ([[13, 4], [13, 5], [13, 9], [16, 2], [16, 4], [16, 10], [16, 12], [19, 5], [19, 9], [22, 7]] as [$x, $y]) {
            $b = $b->addPlayer(TeamSide::AWAY, $x, $y);
        }
        $b = $b->addPlayer(TeamSide::AWAY, 18, 7, skills: [SkillName::Kick], id: 40);

        return $b->withBallOffPitch()->build()->withKickingTeam(TeamSide::AWAY);
    }

    /** @param list<TeamSide> $lide */
    private static function resolver(array $lide): ActionResolver
    {
        $r = new ActionResolver(new FixedDiceRoller([3, 6, ...array_fill(0, 40, 4)]));
        $r->setHumanSides($lide);

        return $r;
    }

    /** @param list<GameEvent> $events */
    private static function kickSkill(array $events): bool
    {
        return in_array('kick_skill', array_map(static fn(GameEvent $e): string => $e->getType(), $events), true);
    }

    private static function vykop(ActionResult $r): string
    {
        foreach ($r->getEvents() as $e) {
            if ($e->getType() === 'kickoff') {
                return (string) json_encode($e->getData());
            }
        }

        return '';
    }

    public function testAiPuli(): void
    {
        self::assertTrue(self::kickSkill(self::resolver([])->resolve(self::rozestaveno(), ActionType::END_SETUP, [])->getEvents()));
    }

    /** Kouč kopajících volí po hodu, zná obě místa dopadu; „celý rozptyl“ ⇒ bez Kick, míč jinde. */
    public function testKoucVoli(): void
    {
        // P376: kouč kopajících napřed volí pole výkopu — tady pole enginu (doporučení)
        $t = self::resolver([TeamSide::AWAY])->resolve(self::rozestaveno(), ActionType::END_SETUP, [])->getNewState();
        $cil = $t->getPendingVolba();
        self::assertSame('kick_target', $cil?->getDruh());
        $q = self::resolver([TeamSide::AWAY])->resolve($t, ActionType::RESOLVE_VOLBA, ['use' => true] + ($cil->getSuggested() ?? []))->getNewState();
        $otazka = $q->getPendingVolba();
        self::assertNotNull($otazka);
        self::assertSame('kick', $otazka->getDruh());
        self::assertFalse($otazka->smiOdmitnout());
        [$pul, $cely] = $otazka->getOptions();
        self::assertSame([1, 0], [$pul['pul'], $cely['pul']]);
        self::assertNotSame([$pul['x'], $pul['y']], [$cely['x'], $cely['y']], 'dvě různá místa dopadu');

        $bez = self::resolver([TeamSide::AWAY])->resolve(GameState::fromArray($q->toArray()), ActionType::RESOLVE_VOLBA, ['use' => true] + $cely);
        self::assertFalse(self::kickSkill($bez->getEvents()));
        $s = self::resolver([TeamSide::AWAY])->resolve($q, ActionType::RESOLVE_VOLBA, ['use' => true] + $pul);
        self::assertTrue(self::kickSkill($s->getEvents()));
        self::assertNotSame(self::vykop($bez), self::vykop($s));
    }
}
