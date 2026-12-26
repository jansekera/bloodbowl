<?php

declare(strict_types=1);

namespace App\Tests\Service;

use App\Container\Container;
use App\Container\ServiceProvider;
use App\Database;
use App\DTO\GameState;
use App\Enum\SkillName;
use App\Enum\TeamSide;
use App\Repository\CoachRepository;
use App\Repository\PlayerRepository;
use App\Repository\RaceRepository;
use App\Repository\SkillRepository;
use App\Service\MatchService;
use App\Service\TeamService;
use App\Tests\Support\DatabaseTransaction;
use PDO;
use PHPUnit\Framework\TestCase;

/**
 * Leader (`rules_bb2016.txt` ř. 8259-8262): „A team with one or more players with the Leader skill may take a single
 * Leader Re-roll counter and add it to their team re-rolls at the start of the game and at half time after any Master
 * Chef rolls.“ Do 25. 12. 2026 PHP engine přidával Leader přehoz jen o poločase — na začátku zápasu ne.
 */
final class LeaderNaZacatkuZapasuTest extends TestCase
{
    use DatabaseTransaction;

    private PDO $pdo;
    private MatchService $matches;
    private TeamService $teams;
    private int $coach;

    protected function setUp(): void
    {
        $this->pdo = Database::getConnection();
        $container = new Container();
        ServiceProvider::register($container);
        $this->matches = $container->get(MatchService::class);
        $this->teams = $container->get(TeamService::class);
        $this->coach = (new CoachRepository($this->pdo))
            ->save('LTest', 'leader@ltest.bb', password_hash('pw', PASSWORD_DEFAULT))->getId();
    }

    /** Tým 11 linemanů; prvních `$leaderu` z nich dostane Leader. */
    private function team(string $name, int $leaderu): int
    {
        $races = new RaceRepository($this->pdo);
        $human = array_values(array_filter($races->findAll(), fn($r) => $r->getName() === 'Human'))[0];
        $race = $races->findByIdWithPositionals($human->getId());
        self::assertNotNull($race);
        $lineman = array_values(array_filter($race->getPositionals(), fn($p) => $p->getName() === 'Lineman'))[0];
        $leader = (new SkillRepository($this->pdo))->findByName('Leader');
        self::assertNotNull($leader);

        $team = $this->teams->createTeam($this->coach, $human->getId(), 'LTest_' . $name);
        for ($i = 1; $i <= 11; $i++) {
            $hrac = $this->teams->hirePlayer($team->getId(), $lineman->getId(), "L$i");
            if ($i <= $leaderu) {
                (new PlayerRepository($this->pdo))->addSkill($hrac->getId(), $leader->getId());
            }
        }
        return $team->getId();
    }

    private static function leaderu(GameState $state, TeamSide $side): int
    {
        return count(array_filter(
            $state->getPlayers(),
            static fn($p) => $p->getTeamSide() === $side && $p->hasSkill(SkillName::Leader),
        ));
    }

    public function testTymSLeaderemMaNaZacatkuZapasuPrehozNavic(): void
    {
        $state = $this->matches->createMatch($this->team('A', 1), $this->team('B', 0), $this->coach);

        // pozitivní kontrola vstupu: Leader se do stavu zápasu skutečně dostal (jinak by test nic neměřil)
        self::assertSame(1, self::leaderu($state, TeamSide::HOME));
        self::assertSame(0, self::leaderu($state, TeamSide::AWAY));
        // oba týmy založené stejně ⇒ stejný počet koupených přehozů; domácí má navíc Leader přehoz (vedený zvlášť)
        self::assertSame($state->getAwayTeam()->getRerolls(), $state->getHomeTeam()->getRerolls());
        self::assertSame([1, 0], [$state->getHomeTeam()->getLeaderRerolls(), $state->getAwayTeam()->getLeaderRerolls()]);
        // Leader přehoz není „startovní úroveň“ (ř. 941-943) — o poločase se přehozy vrací na koupené a Leader přidá znovu 1
        self::assertSame($state->getAwayTeam()->getRerollsStart(), $state->getHomeTeam()->getRerollsStart());
    }

    public function testUdalostLeaderaZeZacatkuZapasuSeUlozi(): void
    {
        $sLeaderem = $this->matches->createMatch($this->team('A', 1), $this->team('B', 0), $this->coach);
        $bezLeadera = $this->matches->createMatch($this->team('C', 0), $this->team('D', 0), $this->coach);

        $typy = fn(GameState $s): array => array_column($this->matches->getAllEvents($s->getMatchId()), 'type');
        self::assertSame(['leader'], $typy($sLeaderem));
        self::assertSame([], $typy($bezLeadera));
    }

    public function testDvaLeaderiDavajiJenJedenPrehoz(): void
    {
        $state = $this->matches->createMatch($this->team('A', 0), $this->team('B', 2), $this->coach);

        self::assertSame(2, self::leaderu($state, TeamSide::AWAY));
        self::assertSame($state->getHomeTeam()->getRerolls(), $state->getAwayTeam()->getRerolls());
        self::assertSame([0, 1], [$state->getHomeTeam()->getLeaderRerolls(), $state->getAwayTeam()->getLeaderRerolls()]);
    }
}
