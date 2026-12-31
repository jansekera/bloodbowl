<?php

declare(strict_types=1);

namespace App\Tests\AI;

use App\AI\FeatureExtractor;
use App\AI\LearningAICoach;
use PHPUnit\Framework\TestCase;

/**
 * ⛔ VADA (11.09.2026): konstruktor dělal
 *    `array_values(array_map('floatval', $data))` nad CELÝM objektem JSON,
 *    tedy nad klíči `type` / `value_weights` / `policy_weights` /
 *    `policy_bias` / `policy_temperature` -- ne nad vahami.
 *    `floatval('alphazero_linear')`=0, `floatval(pole)`=1 ⇒ vektor vah byl
 *    **[0, 1, 1, ~0, 1]**, tedy PĚT čísel místo 73.
 *
 * ⛔ A nebylo to vidět: `dotProduct` bere `min(count($a), count($b))` a zbytek
 *    TIŠE USEKNE. Stav se hodnotil jako `f1 + f2 + f4`.
 */
final class LearningWeightsLoadingTest extends TestCase
{
    /**
     * @param array<int|string, mixed> $data
     */
    private function writeWeights(array $data): string
    {
        $path = sys_get_temp_dir() . '/bb_weights_' . uniqid() . '.json';
        file_put_contents($path, json_encode($data));
        return $path;
    }

    public function testStructuredFileLoadsValueWeightsNotTheTopLevelKeys(): void
    {
        $vw = array_fill(0, 70, 0.0);
        $vw[0] = 0.25;
        $vw[69] = -0.5;

        $path = $this->writeWeights([
            'type' => 'alphazero_linear',
            'value_weights' => $vw,
            'policy_weights' => array_fill(0, 85, 1.0),
            'policy_bias' => 0.0,
            'policy_temperature' => 1.0,
        ]);

        $w = (new LearningAICoach($path, 0.0))->getWeights();
        unlink($path);

        // ⛔ Tohle je ta vada: dřív vyšla délka 5.
        self::assertCount(
            FeatureExtractor::NUM_FEATURES,
            $w,
            'vektor vah musí mít tolik prvků, kolik je příznaků',
        );
        self::assertSame(0.25, $w[0], 'první váha se má vzít z value_weights');
        self::assertSame(-0.5, $w[69], 'a poslední natrénovaná taky');
    }

    public function testShorterWeightVectorIsPaddedNotSilentlyTruncatedByDotProduct(): void
    {
        // Soubor má 70 vah, příznaků je 73 (tři přibyly NA KONEC, `30539d65`).
        // Doplnění nulami drží indexy 0-69 na tomtéž významu.
        $vw = array_fill(0, 70, 0.125);
        $path = $this->writeWeights([
            'type' => 'alphazero_linear',
            'value_weights' => $vw,
            'policy_weights' => [],
            'policy_bias' => 0.0,
            'policy_temperature' => 1.0,
        ]);

        $w = (new LearningAICoach($path, 0.0))->getWeights();
        unlink($path);

        self::assertCount(73, $w);
        self::assertSame(0.125, $w[69], 'natrénované indexy se nesmí posunout');
        self::assertSame(0.0, $w[70], 'nové příznaky dostanou nulu');
        self::assertSame(0.0, $w[72]);
    }

    public function testFlatLegacyListStillLoads(): void
    {
        // Starší formát: holé pole floatů. Kvůli němu tam `array_map` byl.
        $path = $this->writeWeights(array_fill(0, 73, 0.5));

        $w = (new LearningAICoach($path, 0.0))->getWeights();
        unlink($path);

        self::assertCount(73, $w);
        self::assertSame(0.5, $w[0]);
        self::assertSame(0.5, $w[72]);
    }

    public function testNoFileGivesZeroWeightsOfTheRightLength(): void
    {
        $w = (new LearningAICoach(null, 0.0))->getWeights();
        self::assertCount(FeatureExtractor::NUM_FEATURES, $w);
        self::assertSame(0.0, $w[0]);
    }

    /**
     * P454 (31.12.2026): zadaný, ale neexistující soubor vah dával TIŠE nulové váhy (stejné jako `null`) — překlep
     * v `--weights` hrál s nulami bez chyby. Zadaná cesta, která není soubor, musí skončit chybou se jménem souboru.
     */
    public function testNeexistujiciSouborVahJeChyba(): void
    {
        $cesta = sys_get_temp_dir() . '/bb_weights_neexistuje_' . uniqid() . '.json';
        self::assertFileDoesNotExist($cesta);

        $this->expectException(\InvalidArgumentException::class);
        $this->expectExceptionMessage($cesta);
        new LearningAICoach($cesta, 0.0);
    }

    /**
     * P459 (31.12.2026): chyba formátu souboru vah neříkala, o který soubor jde („value_weights[]: čekáno číslo…“).
     * Zpráva musí obsahovat cestu — pro lineární i neuronový tvar a pro prázdný / rozbitý JSON.
     *
     * @return iterable<string, array{string}>
     */
    public static function vadneSoubory(): iterable
    {
        yield 'prázdný soubor' => [''];
        yield 'rozbitý JSON' => ['{bad'];
        yield 'value_weights s textem' => ['{"type": "alphazero_linear", "value_weights": ["x"]}'];
        yield 'neural bez W1' => ['{"type": "neural", "b1": [0.1]}'];
        yield 'neural s b1 textem' => ['{"type": "neural", "W1": [[0.1]], "b1": "x"}'];
        yield 'neural s W2 textem' => ['{"type": "neural", "W1": [[0.1]], "b1": [0.1], "W2": "x"}'];
        yield 'neural s b2 textem' => ['{"type": "neural", "W1": [[0.1]], "b1": [0.1], "W2": [[0.1]], "b2": "x"}'];
    }

    #[\PHPUnit\Framework\Attributes\DataProvider('vadneSoubory')]
    public function testChybaFormatuObsahujeCestuKSouboru(string $obsah): void
    {
        $cesta = sys_get_temp_dir() . '/bb_weights_vadny_' . uniqid() . '.json';
        file_put_contents($cesta, $obsah);
        try {
            new LearningAICoach($cesta, 0.0);
            self::fail('vadný soubor vah musí skončit chybou');
        } catch (\App\Exception\ValidationException $e) {
            self::assertStringContainsString($cesta, $e->getMessage());
        } finally {
            unlink($cesta);
        }
    }

    public function testAdresarMistoSouboruVahJeChyba(): void
    {
        $this->expectException(\InvalidArgumentException::class);
        new LearningAICoach(sys_get_temp_dir(), 0.0);
    }
}
