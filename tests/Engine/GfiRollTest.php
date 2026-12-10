<?php

declare(strict_types=1);

namespace App\Tests\Engine;

use App\DTO\GameEvent;
use App\DTO\GameState;
use App\Engine\Coach;
use App\Engine\FixedDiceRoller;
use App\Engine\GfiRoll;
use App\Enum\RollType;
use App\Enum\SkillName;
use App\Enum\TeamSide;
use App\Enum\Weather;
use App\ValueObject\Position;
use PHPUnit\Framework\Attributes\DataProvider;
use PHPUnit\Framework\TestCase;

/**
 * P339 (10. 12. 2026): hod „going for it“ na jednom místě (`GfiRoll`) — krok pohybu, skok i rána v blitzu.
 *
 * - `rules_bb2016.txt` ř. 1701-1703: "On a roll of 1 the player trips up and is Knocked Down".
 * - ř. 1489-1491 (Blizzard): "any player attempting to move an extra square (GFI) will slip and be Knocked Down
 *   on a roll of 1-2".
 * - ř. 8540-8542 (Sure Feet): "may re-roll the D6 if he is Knocked Down when trying to Go For It. A player may only
 *   use the Sure Feet skill once per turn."
 * - ř. 925-927: "you may never re-roll a single dice roll more than once" ⇒ po Sure Feet už ne týmový přehoz.
 */
final class GfiRollTest extends TestCase
{
    /** @param list<SkillName> $skills */
    private function stav(array $skills = [], Weather $pocasi = Weather::NICE, bool $prehozy = false): GameState
    {
        $b = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, skills: $skills, id: 1)
            ->withBallOffPitch()
            ->withWeather($pocasi);
        if ($prehozy === false) {
            $b = $b->withNoRerolls();
        }

        return $b->build();
    }

    /**
     * @param list<int> $kostky
     * @param list<GameEvent> $events
     */
    private function hod(GameState &$s, array $kostky, array &$events = []): bool
    {
        $hrac = $s->requirePlayer(1);

        return GfiRoll::hodit(new FixedDiceRoller($kostky), new Coach(), $s, $hrac, RollType::GFI, new Position(5, 5), $events);
    }

    /** @return array<string, array{Weather, int, bool}> */
    public static function hranice(): array
    {
        return [
            'hezky 1 padá' => [Weather::NICE, 1, false],
            'hezky 2 projde' => [Weather::NICE, 2, true],
            'vánice 2 padá' => [Weather::BLIZZARD, 2, false],
            'vánice 3 projde' => [Weather::BLIZZARD, 3, true],
        ];
    }

    #[DataProvider('hranice')]
    public function testHranicePodlePocasi(Weather $pocasi, int $kostka, bool $ok): void
    {
        $s = $this->stav(pocasi: $pocasi);

        self::assertSame($ok, $this->hod($s, [$kostka]));
    }

    public function testSureFeetPrehodiNepovedenyHod(): void
    {
        $s = $this->stav([SkillName::SureFeet]);
        $events = [];

        self::assertTrue($this->hod($s, [1, 2], $events));
        self::assertContains('Reroll used: Sure Feet', array_map(static fn(GameEvent $e): string => $e->getDescription(), $events));
    }

    public function testSureFeetJenJednouZaKolo(): void
    {
        $s = $this->stav([SkillName::SureFeet]);

        self::assertTrue($this->hod($s, [1, 2]), 'první GFI: Sure Feet přehodí');
        self::assertTrue($s->requirePlayer(1)->isSureFeetUsedThisTurn(), 'použití se zapíše do stavu');
        self::assertFalse($this->hod($s, [1, 6]), 'druhé GFI v tomtéž kole: Sure Feet už ne');
    }

    public function testPoSureFeetUzTymovyPrehozNe(): void
    {
        $s = $this->stav([SkillName::SureFeet], prehozy: true);
        $pred = $s->getTeamState(TeamSide::HOME)->getRerolls();

        self::assertFalse($this->hod($s, [1, 1, 6]));
        self::assertSame($pred, $s->getTeamState(TeamSide::HOME)->getRerolls(), 'týmový přehoz zůstal');
    }

    public function testBezSureFeetPrehodiTymovyPrehoz(): void
    {
        $s = $this->stav(prehozy: true);
        $pred = $s->getTeamState(TeamSide::HOME)->getRerolls();

        self::assertTrue($this->hod($s, [1, 2]));
        self::assertSame($pred - 1, $s->getTeamState(TeamSide::HOME)->getRerolls());
    }
}
