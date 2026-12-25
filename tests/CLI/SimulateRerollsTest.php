<?php

declare(strict_types=1);

namespace App\Tests\CLI;

use PHPUnit\Framework\TestCase;

/**
 * P421d (25.12.2026): `cli/simulate.php` musí týmům dát přehozy ze soupisky (getDevelopedTeamRerolls), ne napevno 3 —
 * C++ roster.cpp: Human B 0, Halfling B 4. Test pouští skutečný skript (ať je začátek simulace kdekoli) s logem a čte
 * první zaznamenaný stav: rysy 10/11 = vlastní/soupeřovy přehozy ÷ 4 (FeatureExtractor). První rozhodnutí má přijímající
 * domácí tým, přehozy do té doby nikdo nepoužil. Pak se proces ukončí — celou hru netřeba dohrát.
 */
final class SimulateRerollsTest extends TestCase
{
    public function testSimulateGivesBTeamsTheirRosterRerolls(): void
    {
        $logDir = sys_get_temp_dir() . '/bb_p421d_' . getmypid() . '_' . bin2hex(random_bytes(4));
        $logFile = $logDir . '/game_001.jsonl';
        $cmd = [
            PHP_BINARY, __DIR__ . '/../../cli/simulate.php', '--home-ai=random', '--away-ai=random',
            '--home-race=Human B', '--away-race=Halfling B', '--tv=1500', '--matches=1', '--log=' . $logDir,
        ];
        $env = getenv();
        // Pevné kostky: semínko 1 má výkop bez Cheering Fans / Brilliant Coaching (+1 přehoz, KickoffResolver). Semínka 3, 5
        //   a 20261225 ho mají ⇒ domácí 1 přehoz. Spadne-li test na „0.25“, posunuly se kostky výkopu — vybrat jiné semínko.
        $env['BB_DICE_SEED'] = '1';
        $proc = proc_open($cmd, [1 => ['file', '/dev/null', 'w'], 2 => ['pipe', 'w']], $pipes, null, $env);
        self::assertIsResource($proc);
        $first = null;
        $stderr = '';
        try {
            stream_set_blocking($pipes[2], false);
            $deadline = microtime(true) + 120.0;
            while ($first === null && microtime(true) < $deadline) {
                $stderr .= (string) stream_get_contents($pipes[2]);
                if (is_file($logFile) === true) {
                    foreach ((array) file($logFile, FILE_IGNORE_NEW_LINES) as $line) {
                        $rec = json_decode((string) $line, true);
                        if (is_array($rec) === true && ($rec['type'] ?? null) === 'state') {
                            $first = $rec;
                            break;
                        }
                    }
                }
                if ($first === null && proc_get_status($proc)['running'] === false) {
                    break;
                }
                usleep(100_000);
            }
        } finally {
            proc_terminate($proc);
            $stderr .= (string) stream_get_contents($pipes[2]);
            fclose($pipes[2]);
            proc_close($proc);
            // dočasná složka testu v sys_get_temp_dir — simulate.php ji zakládá hned na startu, i když log nezapíše
            foreach ((array) glob($logDir . '/*') as $soubor) {
                unlink((string) $soubor);
            }
            if (is_dir($logDir) === true) {
                rmdir($logDir);
            }
        }

        self::assertIsArray($first, "simulate.php nezapsal žádný stav. stderr: {$stderr}");
        self::assertSame('home', $first['perspective']);
        self::assertSame(1, $first['half']);
        $features = $first['features'];
        self::assertIsArray($features);
        self::assertEqualsWithDelta(0.0, $features[10], 1e-9, 'Human B (domácí): 0 přehozů');
        self::assertEqualsWithDelta(1.0, $features[11], 1e-9, 'Halfling B (hosté): 4 přehozy');
    }
}
