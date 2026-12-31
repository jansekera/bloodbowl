<?php

declare(strict_types=1);

namespace App\Tests\Container;

use App\AI\GreedyAICoach;
use App\AI\LearningAICoach;
use App\Container\ServiceProvider;
use App\Http\ErrorResponse;
use PHPUnit\Framework\Attributes\DataProvider;
use PHPUnit\Framework\TestCase;

/**
 * P459 (31.12.2026): chyba formátu souboru vah nově nese cestu k souboru. Ve webové hře je `weights.json`
 * konfigurace serveru, ne vstup hráče — vadný soubor musí skončit obecnou 500 (text jen v logu, P115), ne 422
 * s absolutní cestou na serveru v odpovědi stránky nebo API.
 */
final class AiKoucZeSouboruVahTest extends TestCase
{
    public function testBezSouboruVahHrajeGreedy(): void
    {
        $cesta = sys_get_temp_dir() . '/bb_web_vahy_neni_' . uniqid() . '.json';
        self::assertInstanceOf(GreedyAICoach::class, ServiceProvider::aiKoucZeSouboruVah($cesta));
    }

    public function testPlatnySouborVahDaLearning(): void
    {
        $cesta = sys_get_temp_dir() . '/bb_web_vahy_ok_' . uniqid() . '.json';
        file_put_contents($cesta, (string) json_encode(['type' => 'alphazero_linear', 'value_weights' => [0.5]]));
        try {
            self::assertInstanceOf(LearningAICoach::class, ServiceProvider::aiKoucZeSouboruVah($cesta));
        } finally {
            unlink($cesta);
        }
    }

    /** @return iterable<string, array{bool}> */
    public static function odpovedi(): iterable
    {
        yield 'API' => [true];
        yield 'stránka' => [false];
    }

    #[DataProvider('odpovedi')]
    public function testVadnySouborVahJeObecna500BezCesty(bool $api): void
    {
        $cesta = sys_get_temp_dir() . '/bb_web_vahy_vadne_' . uniqid() . '.json';
        file_put_contents($cesta, '{"type": "alphazero_neural", "value_weights": ["x"]}');
        $chyba = null;
        try {
            ServiceProvider::aiKoucZeSouboruVah($cesta);
        } catch (\Throwable $e) {
            $chyba = $e;
        } finally {
            unlink($cesta);
        }
        self::assertNotNull($chyba, 'vadný soubor vah musí skončit chybou');
        $odpoved = ErrorResponse::from($chyba, $api);
        self::assertSame(500, $odpoved->status);
        // Jméno souboru (bez lomítek) — JSON API píše `/` jako `\/`, celá cesta by se v těle nenašla ani při úniku.
        self::assertStringNotContainsString(basename($cesta), $odpoved->body);
        self::assertStringContainsString($cesta, (string) $chyba, 'do logu (send → error_log) jde i cesta');
    }
}
