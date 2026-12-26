<?php

declare(strict_types=1);

namespace App\Tests\Service;

use App\Container\Container;
use App\Container\ServiceProvider;
use App\Database;
use App\DTO\BallState;
use App\DTO\MatchPlayerDTO;
use App\Engine\DiceRollerInterface;
use App\Engine\FixedDiceRoller;
use App\Enum\ActionType;
use App\Enum\GamePhase;
use App\Enum\PlayerState;
use App\Enum\TeamSide;
use App\Repository\CoachRepository;
use App\Repository\MatchRepository;
use App\Repository\RaceRepository;
use App\Service\MatchService;
use App\Service\TeamService;
use App\Tests\Support\DatabaseTransaction;
use App\ValueObject\Position;
use PDO;
use PHPUnit\Framework\TestCase;

/**
 * Animosity (ř. 7796-7811) přes webovou cestu: `MatchService::createMatch` musí hráčům nastavit rasu pozice
 * (`Catalog::rasaHrace`) — dřív ji web nenastavoval vůbec, takže se Animosity nikdy nehodila a hráči podsvětí
 * vypadali jako „táž rasa“. Nezávislá kontrola 25. 12. 2026 (mutace P9: řádek s rasou odstraněn).
 */
final class MatchServiceAnimosityTest extends TestCase
{
    use DatabaseTransaction;

    private PDO $pdo;
    private MatchService $matches;
    private TeamService $teams;
    /** Pevné kostky zápasu: do `createMatch` se hází náhodně, pak je test nastaví. */
    private ?FixedDiceRoller $pevne = null;

    protected function setUp(): void
    {
        $this->pdo = Database::getConnection();
        $container = new Container();
        ServiceProvider::register($container);
        $pevne = fn(): ?FixedDiceRoller => $this->pevne;
        $kostky = new class ($pevne) implements DiceRollerInterface {
            /** @param \Closure(): ?FixedDiceRoller $pevne */
            public function __construct(private readonly \Closure $pevne) {}

            public function rollD6(): int
            {
                return ($this->pevne)()?->rollD6() ?? random_int(1, 6);
            }

            public function roll2D6(): int
            {
                return ($this->pevne)()?->roll2D6() ?? random_int(2, 12);
            }

            public function rollD8(): int
            {
                return ($this->pevne)()?->rollD8() ?? random_int(1, 8);
            }
        };
        $container->set(DiceRollerInterface::class, static fn() => $kostky);
        $this->matches = $container->get(MatchService::class);
        $this->teams = $container->get(TeamService::class);
    }

    /** @param array<string, int> $plan pozice => počet */
    private function team(int $coachId, string $rasa, string $name, array $plan): int
    {
        $races = new RaceRepository($this->pdo);
        $race = array_values(array_filter($races->findAll(), static fn($r) => $r->getName() === $rasa))[0];
        $detail = $races->findByIdWithPositionals($race->getId());
        self::assertNotNull($detail);
        $team = $this->teams->createTeam($coachId, $race->getId(), 'AnimTest_' . $name);
        $n = 0;
        foreach ($plan as $pozice => $pocet) {
            $positional = array_values(array_filter($detail->getPositionals(), static fn($p) => $p->getName() === $pozice))[0];
            for ($i = 0; $i < $pocet; $i++) {
                $this->teams->hirePlayer($team->getId(), $positional->getId(), 'P' . (++$n));
            }
        }

        return $team->getId();
    }

    /** Rasa pozice dojde do stavu zápasu a kouč smí po hodu 1 přesměrovat předávku na souseda téže rasy. */
    public function testRaceReachesMatchStateAndCoachChoiceWorks(): void
    {
        $coach = (new CoachRepository($this->pdo))->save('AnimCoach', 'a@animtest.bb', password_hash('pw', PASSWORD_DEFAULT))->getId();
        $home = $this->team($coach, 'Underworld', 'H', ['Skaven Lineman' => 2, 'Underworld Goblin' => 9]);
        $away = $this->team($coach, 'Chaos Pact', 'A', ['Marauder' => 11]);
        $state = $this->matches->createMatch($home, $away, $coach);

        $skaveni = [];
        $goblini = [];
        foreach ($state->getPlayers() as $p) {
            if ($p->getTeamSide() === TeamSide::AWAY) {
                self::assertSame('Human', $p->getRaceName());
            } elseif ($p->getPositionalName() === 'Skaven Lineman') {
                $skaveni[] = $p;
            } else {
                $goblini[] = $p;
            }
        }
        self::assertSame('Skaven', $skaveni[0]->getRaceName());
        self::assertSame('Goblin', $goblini[0]->getRaceName());

        // postavit na hřiště: Skaven 0 s míčem (5,7), Goblin (6,7), Skaven 1 (5,8)
        $s = $state->withPhase(GamePhase::PLAY)->withActiveTeam(TeamSide::HOME);
        $s = $s->withPlayer($skaveni[0]->withPosition(new Position(5, 7))->withState(PlayerState::STANDING));
        $s = $s->withPlayer($goblini[0]->withPosition(new Position(6, 7))->withState(PlayerState::STANDING));
        $s = $s->withPlayer($skaveni[1]->withPosition(new Position(5, 8))->withState(PlayerState::STANDING));
        $s = $s->withBall(BallState::carried(new Position(5, 7), $skaveni[0]->getId()));
        (new MatchRepository($this->pdo))->updateGameState($state->getMatchId(), (string) json_encode($s->toArray()));

        $this->pevne = new FixedDiceRoller([1, ...array_fill(0, 20, 5)]);   // Animosity 1, pak chycení
        $r = $this->matches->submitAction($state->getMatchId(), ActionType::HAND_OFF, ['playerId' => $skaveni[0]->getId(), 'targetId' => $goblini[0]->getId()], $coach);
        $otazka = $r->getNewState()->getPendingVolba();
        self::assertNotNull($otazka);
        self::assertSame('animosity', $otazka->getDruh());
        self::assertSame([['playerId' => $skaveni[1]->getId()]], $otazka->getOptions());

        $r2 = $this->matches->submitAction($state->getMatchId(), ActionType::RESOLVE_VOLBA, ['use' => true, 'playerId' => $skaveni[1]->getId()], $coach);
        self::assertSame($skaveni[1]->getId(), $r2->getNewState()->getBall()->getCarrierId());
        self::assertNull($r2->getNewState()->getPendingVolba());
    }
}
