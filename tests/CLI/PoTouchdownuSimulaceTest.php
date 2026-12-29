<?php

declare(strict_types=1);

namespace App\Tests\CLI;

use App\AI\GameLogger;
use App\DTO\GameState;
use App\DTO\TeamStateDTO;
use App\Engine\FixedDiceRoller;
use App\Engine\GameFlowResolver;
use App\Enum\GamePhase;
use App\Enum\SkillName;
use App\Enum\TeamSide;
use App\Tests\Engine\GameStateBuilder;
use PHPUnit\Framework\TestCase;

require_once __DIR__ . '/../../cli/simulate_start.php';

/**
 * P434 — `cli/simulate.php` po touchdownu (`poTouchdownuSimulace`). Touchdown v posledním tahu 1. poločasu ⇒
 * `resolvePostTouchdown` ⇒ `resolveHalfTime`: kuchař (ř. 2883-2891) a Leader (ř. 8259-8262) 2. poločasu hází a jejich
 * události musí do logu (`--log`) i výpisu (`--verbose`). Do 29. 12. 2026 je simulace zahodila.
 */
final class PoTouchdownuSimulaceTest extends TestCase
{
    private string $log;

    protected function setUp(): void
    {
        $this->log = (string) tempnam(sys_get_temp_dir(), 'bb_potd_');
    }

    protected function tearDown(): void
    {
        if (is_file($this->log) === true) {
            unlink($this->log);
        }
    }

    /** Konec drive po touchdownu; `$tah` = číslo tahu obou týmů (8 = poslední tah poločasu). */
    private static function stav(int $tah, int $polocas = 1): GameState
    {
        $s = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, skills: [SkillName::Leader], id: 1)
            ->addPlayer(TeamSide::AWAY, 15, 5, id: 2)
            ->withHomeTeam(TeamStateDTO::create(1, 'Domácí', 'Human', TeamSide::HOME, 3, masterChef: true)->withTurnNumber($tah))
            ->withAwayTeam(TeamStateDTO::create(2, 'Hosté', 'Orc', TeamSide::AWAY, 3)->withTurnNumber($tah))
            ->withBallOffPitch()
            ->build();
        return $polocas === 1 ? $s : $s->withHalf($polocas);
    }

    /**
     * @param list<int> $kostky
     * @return array{GameState, string, list<string>, FixedDiceRoller}
     */
    private function spust(GameState $stav, array $kostky, bool $verbose): array
    {
        $dice = new FixedDiceRoller($kostky);
        $logger = new GameLogger($this->log);
        $vystup = fopen('php://memory', 'w+');
        self::assertIsResource($vystup);

        $novy = poTouchdownuSimulace(new GameFlowResolver($dice), $stav, TeamSide::HOME, $logger, $verbose, $vystup);
        $logger->close();
        rewind($vystup);

        $udalosti = [];
        $radky = file($this->log, FILE_IGNORE_NEW_LINES | FILE_SKIP_EMPTY_LINES);
        self::assertIsArray($radky);
        foreach ($radky as $radek) {
            $zaznam = json_decode($radek, true);
            self::assertIsArray($zaznam);
            if (($zaznam['type'] ?? null) === 'event' && is_string($zaznam['event'] ?? null)) {
                $udalosti[] = $zaznam['event'];
            }
        }
        return [$novy, (string) stream_get_contents($vystup), $udalosti, $dice];
    }

    public function testTouchdownVPoslednimTahuPolocasuVypiseKuchareILeadera(): void
    {
        // kuchař domácích 3D6 = 4, 1, 6 ⇒ +2, hosté −2; Leader domácích +1
        [$s, $vypis, $udalosti, $dice] = $this->spust(self::stav(8), [4, 1, 6], true);

        self::assertSame(2, $s->getHalf());
        self::assertSame([5, 1], [$s->getHomeTeam()->getRerolls(), $s->getAwayTeam()->getRerolls()]);
        self::assertSame(1, $s->getHomeTeam()->getLeaderRerolls());
        self::assertFalse($dice->hasRemainingRolls());
        self::assertSame(['master_chef', 'leader'], $udalosti);
        self::assertSame("Master Chef Domácí: 4·1·6 ⇒ +2, soupeři −2\nLeader bonus! Domácí gets +1 reroll\n", $vypis);
    }

    public function testBezVerboseJenLog(): void
    {
        [, $vypis, $udalosti] = $this->spust(self::stav(8), [4, 1, 6], false);

        self::assertSame('', $vypis);
        self::assertSame(['master_chef', 'leader'], $udalosti);
    }

    public function testTouchdownUprostredPolocasuNicNevypise(): void
    {
        // nový drive v témže poločase: kuchař ani Leader nehází (ř. 2883 „start of each half“)
        [$s, $vypis, $udalosti, $dice] = $this->spust(self::stav(5), [], true);

        self::assertSame(1, $s->getHalf());
        self::assertSame(GamePhase::SETUP, $s->getPhase());
        self::assertSame(0, $dice->getRollCount());
        self::assertSame('', $vypis);
        self::assertSame([], $udalosti);
    }

    public function testTouchdownNaKonciZapasuNicNevypise(): void
    {
        [$s, $vypis, $udalosti, $dice] = $this->spust(self::stav(8, 2), [], true);

        self::assertSame(GamePhase::GAME_OVER, $s->getPhase());
        self::assertSame(0, $dice->getRollCount());
        self::assertSame('', $vypis);
        self::assertSame([], $udalosti);
    }
}
