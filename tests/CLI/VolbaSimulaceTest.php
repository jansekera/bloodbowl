<?php

declare(strict_types=1);

namespace App\Tests\CLI;

use PHPUnit\Framework\TestCase;

require_once __DIR__ . '/../../cli/simulate_start.php';

/**
 * `cli/simulate.php` — textové volby z `getopt` (P441). `getopt` u zopakované volby vrací pole; simulace ho dřív poslala
 * dál a spadla až hluboko (TypeError v `createAI` / `is_dir`), u ras dokonce vypsala pole do výsledku. Číselné volby
 * (P443): zopakování dalo tiše 1 / 1.0 (`(int)` / `(float)` pole), nečíselný text 0.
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

    public function testCiselnaVolbaChybejiciDaVychozi(): void
    {
        self::assertSame(7, celeCisloSimulace([], 'tv', 7));
        self::assertSame(0.25, desetinneCisloSimulace(['epsilon' => '0.1'], 'away-epsilon', 0.25));
    }

    public function testCiselnaVolbaVraciSveCislo(): void
    {
        self::assertSame(1500, celeCisloSimulace(['tv' => '1500'], 'tv', 1000));
        self::assertSame(0, celeCisloSimulace(['matches' => '0'], 'matches', 1));
        self::assertSame(0.05, desetinneCisloSimulace(['epsilon' => '0.05'], 'epsilon', 0.0));
        self::assertSame(1.0, desetinneCisloSimulace(['epsilon' => '1'], 'epsilon', 0.0));
    }

    /** Výchozí hodnoty `cli/simulate.php` (P443): hosté bez vlastního epsilon a vah převezmou domácí. */
    public function testVolbySimulaceVychoziHodnoty(): void
    {
        self::assertSame([
            'homeAi' => 'greedy', 'awayAi' => 'random', 'matches' => 1, 'verbose' => false, 'weights' => null,
            'epsilon' => 0.0, 'log' => null, 'homeRace' => 'Human', 'awayRace' => 'Human', 'awayWeights' => null,
            'awayEpsilon' => 0.0, 'tv' => 1000,
        ], volbySimulace([]));
    }

    public function testVolbySimulaceHosteProvezmouEpsilonAVahy(): void
    {
        $volby = volbySimulace(['epsilon' => '0.3', 'weights' => 'w.json', 'verbose' => false]);

        self::assertSame(0.3, $volby['awayEpsilon']);
        self::assertSame('w.json', $volby['awayWeights']);
        self::assertTrue($volby['verbose']);
    }

    public function testVolbySimulaceVlastniHodnotyHostu(): void
    {
        $volby = volbySimulace(['epsilon' => '0.3', 'away-epsilon' => '0.05', 'weights' => 'w.json', 'away-weights' => 'a.json', 'matches' => '4', 'tv' => '1500']);

        self::assertSame(0.05, $volby['awayEpsilon']);
        self::assertSame('a.json', $volby['awayWeights']);
        self::assertSame(4, $volby['matches']);
        self::assertSame(1500, $volby['tv']);
    }

    /** @return iterable<string, array{string, mixed, bool}> */
    public static function spatneCiselneVolby(): iterable
    {
        yield 'zopakované matches' => ['matches', ['3', '5'], true];
        yield 'zopakované tv' => ['tv', ['1500', '1500'], true];
        yield 'zopakovaný epsilon' => ['epsilon', ['0.1', '0.2'], false];
        yield 'text místo tv' => ['tv', 'abc', true];
        yield 'desetinné matches' => ['matches', '2.5', true];
        yield 'prázdné matches' => ['matches', '', true];
        yield 'text místo epsilon' => ['epsilon', 'x', false];
        yield 'prázdný away-epsilon' => ['away-epsilon', '', false];
    }

    #[\PHPUnit\Framework\Attributes\DataProvider('spatneCiselneVolby')]
    public function testSpatnaCiselnaVolbaSkonciChybouSJmenemVolby(string $klic, mixed $hodnota, bool $cele): void
    {
        $this->expectException(\InvalidArgumentException::class);
        $this->expectExceptionMessage("--{$klic}");

        $cele === true ? celeCisloSimulace([$klic => $hodnota], $klic, 1) : desetinneCisloSimulace([$klic => $hodnota], $klic, 0.0);
    }

    /**
     * Skutečné spuštění `cli/simulate.php` (`--matches=0`, bez hry): každá zopakovaná textová volba skončí chybou se
     * svým jménem, dřív než simulace začne.
     *
     * @return iterable<string, array{string, string}>
     */
    public static function zopakovaneVolby(): iterable
    {
        foreach (['home-ai' => 'greedy', 'away-ai' => 'greedy', 'weights' => 'w.json', 'log' => 'x', 'home-race' => 'Human', 'away-race' => 'Orc', 'away-weights' => 'w.json', 'matches' => '0', 'epsilon' => '0.1', 'away-epsilon' => '0.1', 'tv' => '1500'] as $klic => $hodnota) {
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

    /**
     * Skutečné spuštění s nečíselnou hodnotou (P443): dřív `--tv=abc` ⇒ TV 0 a `--epsilon=x` ⇒ 0.0 bez chyby.
     *
     * @return iterable<string, array{string, string}>
     */
    public static function neciselneVolby(): iterable
    {
        yield 'tv' => ['tv', 'abc'];
        yield 'epsilon' => ['epsilon', 'x'];
        yield 'away-epsilon' => ['away-epsilon', 'půl'];
    }

    #[\PHPUnit\Framework\Attributes\DataProvider('neciselneVolby')]
    public function testSimulaceSNeciselnouVolbouSkonciSJmenemVolby(string $klic, string $hodnota): void
    {
        [$kod, $vystup, $chyby] = self::spustSimulaci(['--matches=0', "--{$klic}={$hodnota}"]);

        self::assertSame(255, $kod, $vystup);
        self::assertStringContainsString("Volba --{$klic} má být", $chyby);
        self::assertSame('', $vystup);
    }

    public function testSimulaceBezZopakovaniDobehne(): void
    {
        [$kod, $vystup, $chyby] = self::spustSimulaci(['--matches=0', '--home-race=Orc', '--away-ai=greedy', '--tv=1500', '--epsilon=0.1']);

        self::assertSame(0, $kod, $chyby);
        self::assertStringContainsString('"homeRace": "Orc"', $vystup);
        self::assertStringContainsString('"matches": 0', $vystup);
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
