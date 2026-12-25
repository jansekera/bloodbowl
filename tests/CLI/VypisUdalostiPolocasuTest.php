<?php

declare(strict_types=1);

namespace App\Tests\CLI;

use App\AI\GameLogger;
use App\DTO\GameEvent;
use PHPUnit\Framework\TestCase;

require_once __DIR__ . '/../../cli/simulate_start.php';

/**
 * `cli/simulate.php` — události začátku poločasu (Halfling Master Chef ř. 2883-2891, Leader ř. 8259-8262) jdou do logu
 * (`--log`, řádek `type=event`) a s `--verbose` do výpisu; jiné události ne.
 */
final class VypisUdalostiPolocasuTest extends TestCase
{
    private string $log;

    protected function setUp(): void
    {
        $this->log = (string) tempnam(sys_get_temp_dir(), 'bb_vypis_');
    }

    protected function tearDown(): void
    {
        if (is_file($this->log) === true) {
            unlink($this->log);
        }
    }

    /** @return list<GameEvent> */
    private static function udalosti(): array
    {
        return [
            GameEvent::halfTime(1),
            GameEvent::masterChef('Hosté', [4, 1, 6], 2, 2),
            GameEvent::leaderBonus('Domácí'),
        ];
    }

    /** @return list<array<string, mixed>> */
    private function radkyLogu(): array
    {
        $radky = [];
        $soubor = file($this->log, FILE_IGNORE_NEW_LINES | FILE_SKIP_EMPTY_LINES);
        self::assertIsArray($soubor);
        foreach ($soubor as $radek) {
            $zaznam = json_decode($radek, true);
            self::assertIsArray($zaznam);
            /** @var array<string, mixed> $zaznam */
            $radky[] = $zaznam;
        }
        return $radky;
    }

    public function testKucharALeaderJdouDoLoguIVypisuJineNe(): void
    {
        $logger = new GameLogger($this->log);
        $vystup = fopen('php://memory', 'w+');
        self::assertIsResource($vystup);

        vypisUdalostiPolocasu(self::udalosti(), $logger, true, $vystup);
        $logger->close();
        rewind($vystup);

        self::assertSame(
            "Master Chef Hosté: 4·1·6 ⇒ +2, soupeři −2\nLeader bonus! Domácí gets +1 reroll\n",
            stream_get_contents($vystup),
        );
        $radky = $this->radkyLogu();
        self::assertSame(['event', 'event'], array_column($radky, 'type'));
        self::assertSame(['master_chef', 'leader'], array_column($radky, 'event'));
    }

    public function testBezVerboseJenLog(): void
    {
        $logger = new GameLogger($this->log);
        $vystup = fopen('php://memory', 'w+');
        self::assertIsResource($vystup);

        vypisUdalostiPolocasu(self::udalosti(), $logger, false, $vystup);
        $logger->close();
        rewind($vystup);

        self::assertSame('', stream_get_contents($vystup));
        self::assertSame(['master_chef', 'leader'], array_column($this->radkyLogu(), 'event'));
    }
}
