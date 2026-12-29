<?php

declare(strict_types=1);

namespace App\Tests\CLI;

use PHPUnit\Framework\TestCase;

require_once __DIR__ . '/../../cli/simulate_start.php';

/**
 * `cli/simulate.php` — textové volby z `getopt` (P441). `getopt` u zopakované volby vrací pole; simulace ho dřív poslala
 * dál a spadla až hluboko (TypeError v `createAI` / `is_dir`), u ras dokonce vypsala pole do výsledku.
 */
final class VolbaSimulaceTest extends TestCase
{
    public function testChybejiciVolbaJeNull(): void
    {
        self::assertNull(volbaSimulace([], 'home-ai'));
        self::assertNull(volbaSimulace(['away-ai' => 'random'], 'home-ai'));
    }

    public function testZadanaVolbaVraciSvujText(): void
    {
        self::assertSame('learning', volbaSimulace(['home-ai' => 'learning', 'away-ai' => 'random'], 'home-ai'));
        self::assertSame('', volbaSimulace(['log' => ''], 'log'));
        self::assertSame('Wood Elf', volbaSimulace(['home-race' => 'Wood Elf'], 'home-race'));
    }

    public function testZopakovanaVolbaSkonciSrozumitelnouChybou(): void
    {
        $this->expectException(\InvalidArgumentException::class);
        $this->expectExceptionMessage('--home-race');

        volbaSimulace(['home-race' => ['Human', 'Orc']], 'home-race');
    }

    /** `false` dává getopt jen u přepínačů bez hodnoty (`--verbose`); textová volba ho nesmí propustit dál. */
    public function testFalseZGetoptuSkonciSrozumitelnouChybou(): void
    {
        $this->expectException(\InvalidArgumentException::class);
        $this->expectExceptionMessage('--log');

        volbaSimulace(['log' => false], 'log');
    }

    /**
     * Skutečné spuštění `cli/simulate.php` (`--matches=0`, bez hry): každá zopakovaná textová volba skončí chybou se
     * svým jménem, dřív než simulace začne.
     *
     * @return iterable<string, array{string, string}>
     */
    public static function zopakovaneVolby(): iterable
    {
        foreach (['home-ai' => 'greedy', 'away-ai' => 'greedy', 'weights' => 'w.json', 'log' => 'x', 'home-race' => 'Human', 'away-race' => 'Orc', 'away-weights' => 'w.json'] as $klic => $hodnota) {
            yield $klic => [$klic, $hodnota];
        }
    }

    #[\PHPUnit\Framework\Attributes\DataProvider('zopakovaneVolby')]
    public function testSimulaceSeZopakovanouVolbouSkonciSJmenemVolby(string $klic, string $hodnota): void
    {
        [$kod, $vystup, $chyby] = self::spustSimulaci(['--matches=0', "--{$klic}={$hodnota}", "--{$klic}={$hodnota}"]);

        self::assertSame(255, $kod, $vystup);
        self::assertStringContainsString("Volba --{$klic} má být zadaná jednou", $chyby);
        self::assertSame('', $vystup);
    }

    public function testSimulaceBezZopakovaniDobehne(): void
    {
        [$kod, $vystup, $chyby] = self::spustSimulaci(['--matches=0', '--home-race=Orc', '--away-ai=greedy']);

        self::assertSame(0, $kod, $chyby);
        self::assertStringContainsString('"homeRace": "Orc"', $vystup);
    }

    /**
     * Spustí `cli/simulate.php`; výstup a chyby jdou do dočasných souborů (ne rour), ať velký výstup nikdy nezablokuje proces.
     *
     * @param list<string> $argumenty
     *
     * @return array{int, string, string}
     */
    private static function spustSimulaci(array $argumenty): array
    {
        $soubory = [];
        try {
            foreach ([1 => 'bb_p441_out', 2 => 'bb_p441_err'] as $kanal => $predpona) {
                $soubor = tempnam(sys_get_temp_dir(), $predpona);
                self::assertIsString($soubor);
                $soubory[$kanal] = $soubor;
            }
            $proces = proc_open([PHP_BINARY, __DIR__ . '/../../cli/simulate.php', ...$argumenty], [1 => ['file', $soubory[1], 'w'], 2 => ['file', $soubory[2], 'w']], $roury, sys_get_temp_dir());
            self::assertIsResource($proces);
            $kod = proc_close($proces);
            $vystup = (string) file_get_contents($soubory[1]);
            $chyby = (string) file_get_contents($soubory[2]);
        } finally {
            foreach ($soubory as $soubor) {
                unlink($soubor);
            }
        }

        return [$kod, $vystup, $chyby];
    }
}
