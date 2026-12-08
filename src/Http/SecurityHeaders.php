<?php

declare(strict_types=1);

namespace App\Http;

/**
 * R34 (pátek, plán evidence/pravidla_a_postupy_20261205.md; zavedeno 8.12.2026): bezpečnostní hlavičky každé odpovědi.
 * CSP bez 'unsafe-inline': skripty a styly jen ze stejného původu (inline onsubmit a style="" z šablon pryč —
 * data-confirm + dist/confirm.js, atribut hidden, barva počasí přes CSSOM). frame-ancestors 'none' = žádné vložení
 * do cizího rámu (clickjacking).
 */
final class SecurityHeaders
{
    /** @return array<string, string> */
    public static function all(): array
    {
        return [
            'Content-Security-Policy' => implode('; ', [
                "default-src 'self'",
                "script-src 'self'",
                "style-src 'self'",
                "img-src 'self' data:",
                "connect-src 'self'",
                "object-src 'none'",
                "base-uri 'self'",
                "form-action 'self'",
                "frame-ancestors 'none'",
            ]),
            'X-Content-Type-Options' => 'nosniff',
            'Referrer-Policy' => 'strict-origin-when-cross-origin',
            'X-Frame-Options' => 'DENY',
        ];
    }

    public static function send(): void
    {
        foreach (self::all() as $name => $value) {
            header($name . ': ' . $value);
        }
    }
}
