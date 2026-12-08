<?php

declare(strict_types=1);

namespace App\Http;

use App\ValueObject\Raw;

/**
 * Hodnoty z požadavku (JSON tělo, $_POST) pro kontrolery — táž kontrola jako App\ValueObject\Raw (vrstva Controller
 * na ValueObject záviset nesmí). Neplatná hodnota ⇒ ValidationException, kterou kontrolery ukazují uživateli.
 */
final class Input
{
    /** @param array<mixed> $data */
    public static function intOr(array $data, string $key, int $default): int
    {
        return Raw::intOr($data, $key, $default);
    }

    /** @param array<mixed> $data */
    public static function stringOr(array $data, string $key, string $default): string
    {
        return Raw::stringOr($data, $key, $default);
    }
}
