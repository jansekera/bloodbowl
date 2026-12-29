<?php

declare(strict_types=1);

namespace App\Tests\CLI;

use App\AI\GameLogger;
use App\DTO\GameState;
use App\DTO\TeamStateDTO;
use App\Engine\ActionResolver;
use App\Engine\FixedDiceRoller;
use App\Enum\ActionType;
use App\Enum\GamePhase;
use App\Enum\SkillName;
use App\Enum\TeamSide;
use App\Tests\Engine\GameStateBuilder;
use PHPUnit\Framework\TestCase;

require_once __DIR__ . '/../../cli/simulate_start.php';

/**
 * `cli/simulate.php` dohrává akci přes `dohratAkciSimulace` ⇒ `ActionResolver::dohratAkci` (P440), jako webová hra.
 * P434 — touchdown v posledním tahu 1. poločasu ⇒ `resolvePostTouchdown` ⇒ `resolveHalfTime`: kuchař (ř. 2883-2891)
 * a Leader (ř. 8259-8262) 2. poločasu hází a jejich události musí do logu (`--log`) i výpisu (`--verbose`).
 * P440 — ukazatele kol při touchdownu v kole soupeře (ř. 997-1004); do 29. 12. 2026 je simulace neposouvala.
 */
final class DohratAkciSimulaceTest extends TestCase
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

    /**
     * Domácí (Leader, kuchař) na tahu; nosič domácích (id 1) na (23,7) dojde bez hodu do koncové zóny (25,7) ⇒
     * touchdown v jejich kole. `$tah` = číslo tahu obou týmů (8 = poslední tah poločasu).
     */
    private static function stav(int $tah, int $polocas = 1): GameState
    {
        $s = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 23, 7, skills: [SkillName::Leader], id: 1)
            ->addPlayer(TeamSide::AWAY, 15, 5, id: 2)
            ->withHomeTeam(TeamStateDTO::create(1, 'Domácí', 'Human', TeamSide::HOME, 3, masterChef: true)->withTurnNumber($tah))
            ->withAwayTeam(TeamStateDTO::create(2, 'Hosté', 'Orc', TeamSide::AWAY, 3)->withTurnNumber($tah))
            ->withBallCarried(1)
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

        $r = new ActionResolver($dice);
        $tah = $r->resolve($stav, ActionType::MOVE, ['playerId' => 1, 'x' => 25, 'y' => 7]);
        $po = dohratAkciSimulace($r, $stav, ActionType::MOVE, $tah, $logger, $verbose, $vystup);
        self::assertTrue($po['touchdown']);
        $novy = $po['state'];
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
        self::assertSame("Master Chef Domácí: 4·1·6 ⇒ +2, soupeři −2\nLeader bonus! Domácí gets +1 reroll\nTOUCHDOWN by home! Score: 1 - 0\n", $vypis);
    }

    public function testBezVerboseJenLog(): void
    {
        [, $vypis, $udalosti] = $this->spust(self::stav(8), [4, 1, 6], false);

        self::assertSame('', $vypis);
        self::assertSame(['master_chef', 'leader'], $udalosti);
    }

    public function testTouchdownUprostredPolocasuVypiseJenTouchdown(): void
    {
        // nový drive v témže poločase: kuchař ani Leader nehází (ř. 2883 „start of each half“)
        [$s, $vypis, $udalosti, $dice] = $this->spust(self::stav(5), [], true);

        self::assertSame(1, $s->getHalf());
        self::assertSame(GamePhase::SETUP, $s->getPhase());
        self::assertSame(0, $dice->getRollCount());
        self::assertSame("TOUCHDOWN by home! Score: 1 - 0\n", $vypis);
        self::assertSame([], $udalosti);
    }

    public function testTouchdownNaKonciZapasuVypiseJenTouchdown(): void
    {
        [$s, $vypis, $udalosti, $dice] = $this->spust(self::stav(8, 2), [], true);

        self::assertSame(GamePhase::GAME_OVER, $s->getPhase());
        self::assertSame(0, $dice->getRollCount());
        self::assertSame("TOUCHDOWN by home! Score: 1 - 0\n", $vypis);
        self::assertSame([], $udalosti);
    }

    /** Akce bez touchdownu: nikdo neskóruje a `--verbose` nic nevypíše (žádný falešný řádek TOUCHDOWN po každé akci). */
    public function testAkceBezTouchdownuNicNevypise(): void
    {
        $s = self::stav(5);
        $r = new ActionResolver(new FixedDiceRoller([]));
        $vystup = fopen('php://memory', 'w+');
        self::assertIsResource($vystup);

        $tah = $r->resolve($s, ActionType::MOVE, ['playerId' => 1, 'x' => 24, 'y' => 7]);
        $po = dohratAkciSimulace($r, $s, ActionType::MOVE, $tah, null, true, $vystup);
        rewind($vystup);

        self::assertFalse($po['touchdown']);
        self::assertNull($po['skoruje']);
        self::assertSame(1, $po['state']->getHalf());
        self::assertSame('', stream_get_contents($vystup));
    }

    /**
     * P440: domácí na tahu (3. kolo) zatlačí nosiče hostů do domácí koncové zóny ⇒ touchdown hostů v kole domácích.
     * Ř. 997-1004 „Scoring in the opponent's turn … must move their Turn marker one space“ ⇒ hosté 2 → 3; dřív simulace
     * ukazatel neposunula (hosté zůstali na 2). `--verbose` vypíše touchdown hostů.
     */
    public function testTouchdownVKoleSouperePosuneJehoUkazatel(): void
    {
        $s = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 2, 7, id: 1)
            ->addPlayer(TeamSide::AWAY, 1, 7, id: 2)
            ->addPlayer(TeamSide::HOME, 1, 6, id: 3)
            ->addPlayer(TeamSide::HOME, 1, 8, id: 4)
            ->withBallCarried(2)
            ->build();
        $s = $s->withHomeTeam($s->getHomeTeam()->withTurnNumber(3))->withAwayTeam($s->getAwayTeam()->withTurnNumber(2));
        $r = new ActionResolver(new FixedDiceRoller(array_fill(0, 40, 3)));   // Pushed; zbytek kostek pro další drive
        $vystup = fopen('php://memory', 'w+');
        self::assertIsResource($vystup);

        $blok = $r->resolve($s, ActionType::BLOCK, ['playerId' => 1, 'targetId' => 2, 'followUp' => false]);
        $po = dohratAkciSimulace($r, $s, ActionType::BLOCK, $blok, null, true, $vystup);
        rewind($vystup);

        self::assertTrue($po['touchdown']);
        self::assertFalse($po['turnover']);
        self::assertSame([3, 3], [$po['state']->getHomeTeam()->getTurnNumber(), $po['state']->getAwayTeam()->getTurnNumber()]);
        self::assertSame(GamePhase::SETUP, $po['state']->getPhase());
        self::assertSame("TOUCHDOWN by away! Score: 0 - 1\n", stream_get_contents($vystup));
    }
}
