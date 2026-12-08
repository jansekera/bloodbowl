<?php

declare(strict_types=1);

namespace App\Tests\Http;

use App\Http\SecurityHeaders;
use PHPUnit\Framework\TestCase;

// R34: hlavičky proti XSS (CSP bez inline), MIME sniffingu, úniku Refereru a clickjackingu.
final class SecurityHeadersTest extends TestCase
{
    public function testThePolicyForbidsInlineCodeAndFraming(): void
    {
        $h = SecurityHeaders::all();
        $csp = $h['Content-Security-Policy'] ?? '';
        self::assertStringContainsString("script-src 'self'", $csp);
        self::assertStringContainsString("frame-ancestors 'none'", $csp);
        self::assertStringNotContainsString('unsafe-inline', $csp, 'inline skript/styl by CSP proti XSS vypnul');
        self::assertStringNotContainsString('unsafe-eval', $csp);
        self::assertSame('nosniff', $h['X-Content-Type-Options'] ?? null);
        self::assertSame('strict-origin-when-cross-origin', $h['Referrer-Policy'] ?? null);
        self::assertSame('DENY', $h['X-Frame-Options'] ?? null);
    }

    public function testNoTemplateUsesInlineScriptOrStyleTheCspWouldBlock(): void
    {
        $files = glob(dirname(__DIR__, 2) . '/templates/{,*/}*.twig', GLOB_BRACE);
        self::assertNotFalse($files);
        self::assertNotSame([], $files, 'pozitivní kontrola: šablony se našly');
        $vady = [];
        foreach ($files as $f) {
            $html = (string) file_get_contents($f);
            if (preg_match('/\son[a-z]+="|\sstyle="|<script(?![^>]*\ssrc=)|<style/i', $html) === 1) {
                $vady[] = basename($f);
            }
        }
        self::assertSame([], $vady, 'inline on…=, style="", <script> bez src nebo <style> by CSP zablokovala');
        self::assertSame(1, preg_match('/\sstyle="/', '<div style="x">'), 'pozitivní kontrola vzoru');
    }
}
