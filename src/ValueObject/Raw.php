<?php

declare(strict_types=1);

namespace App\ValueObject;

use App\Exception\ValidationException;

/**
 * Čtení hodnot z netypovaných dat — řádek z databáze (PDO vrací čísla jako řetězce), parametry akce z požadavku,
 * JSON stavu hry. Dřív `(int) $row['x']`: z `null`, chybějícího klíče nebo nesmyslu udělal tiše 0 / ''.
 * Teď hodnota projde kontrolou, jinak ValidationException se jménem klíče (kontrolery ji ukážou uživateli; baseline
 * PHPStan cast.int / cast.string, 8.12.2026). Kontrolery čtou přes App\Http\Input (vrstva Controller nesmí na ValueObject).
 */
final class Raw
{
    /** @param array<mixed> $data */
    public static function int(array $data, string $key): int
    {
        return self::toInt($data[$key] ?? null, $key);
    }

    /** @param array<mixed> $data */
    public static function intOr(array $data, string $key, int $default): int
    {
        $v = $data[$key] ?? null;
        return $v === null ? $default : self::toInt($v, $key);
    }

    /** @param array<mixed> $data */
    public static function nullableInt(array $data, string $key): ?int
    {
        $v = $data[$key] ?? null;
        return $v === null ? null : self::toInt($v, $key);
    }

    /** @param array<mixed> $data */
    public static function string(array $data, string $key): string
    {
        return self::toString($data[$key] ?? null, $key);
    }

    /** @param array<mixed> $data */
    public static function stringOr(array $data, string $key, string $default): string
    {
        $v = $data[$key] ?? null;
        return $v === null ? $default : self::toString($v, $key);
    }

    /** @param array<mixed> $data */
    public static function nullableString(array $data, string $key): ?string
    {
        $v = $data[$key] ?? null;
        return $v === null ? null : self::toString($v, $key);
    }

    /**
     * @param array<mixed> $data
     * @return array<mixed>
     */
    public static function arr(array $data, string $key): array
    {
        $v = $data[$key] ?? null;
        if (is_array($v) === false) {
            throw self::invalid(sprintf('%s: čekáno pole, je %s', $key, get_debug_type($v)));
        }
        return $v;
    }

    /**
     * Vnořený objekt z JSONu / řádku: pole s řetězcovými klíči (dřív `(array) $data['x']` bez kontroly).
     *
     * @param array<mixed> $data
     * @return array<string, mixed>
     */
    public static function map(array $data, string $key): array
    {
        return self::toMap($data[$key] ?? null, $key);
    }

    /**
     * @param array<mixed> $data
     * @return array<string, mixed>|null
     */
    public static function nullableMap(array $data, string $key): ?array
    {
        $v = $data[$key] ?? null;
        return $v === null ? null : self::toMap($v, $key);
    }

    /** @return array<string, mixed> */
    public static function toMap(mixed $v, string $what): array
    {
        if (is_array($v) === false) {
            throw self::invalid(sprintf('%s: čekán objekt, je %s', $what, get_debug_type($v)));
        }
        $out = [];
        foreach ($v as $k => $item) {
            if (is_string($k) === false) {
                throw self::invalid(sprintf('%s: čekán objekt s pojmenovanými klíči, klíč %s', $what, $k));
            }
            $out[$k] = $item;
        }
        return $out;
    }

    /**
     * Seznam objektů (řádky z PDO, `players` v JSONu stavu).
     *
     * @param array<mixed> $list
     * @return list<array<string, mixed>>
     */
    public static function maps(array $list, string $what): array
    {
        $out = [];
        foreach ($list as $item) {
            $out[] = self::toMap($item, $what . '[]');
        }
        return $out;
    }

    public static function toFloat(mixed $v, string $what): float
    {
        if (is_int($v) || is_float($v)) {
            return (float) $v;
        }
        if (is_string($v) && is_numeric($v)) {
            return (float) $v;
        }
        throw self::invalid(sprintf('%s: čekáno číslo, je %s', $what, get_debug_type($v)));
    }

    /**
     * Seznam čísel (váhy modelu z JSONu) — dřív `array_map('floatval', …)` z nesmyslu tiše 0.
     *
     * @return list<float>
     */
    public static function floats(mixed $v, string $what): array
    {
        if (is_array($v) === false) {
            throw self::invalid(sprintf('%s: čekán seznam čísel, je %s', $what, get_debug_type($v)));
        }
        $out = [];
        foreach ($v as $item) {
            $out[] = self::toFloat($item, $what . '[]');
        }
        return $out;
    }

    /** @return list<list<float>> */
    public static function floatRows(mixed $v, string $what): array
    {
        if (is_array($v) === false) {
            throw self::invalid(sprintf('%s: čekána matice čísel, je %s', $what, get_debug_type($v)));
        }
        $out = [];
        foreach ($v as $row) {
            $out[] = self::floats($row, $what . '[]');
        }
        return $out;
    }

    /**
     * Seznam celých čísel (id, kostky) — dřív `array_map('intval', (array) …)` z nesmyslu tiše 0.
     *
     * @return list<int>
     */
    public static function ints(mixed $v, string $what): array
    {
        if (is_array($v) === false) {
            throw self::invalid(sprintf('%s: čekán seznam čísel, je %s', $what, get_debug_type($v)));
        }
        $out = [];
        foreach ($v as $item) {
            $out[] = self::toInt($item, $what . '[]');
        }
        return $out;
    }

    /** @return list<string> */
    public static function strings(mixed $v, string $what): array
    {
        if (is_array($v) === false) {
            throw self::invalid(sprintf('%s: čekán seznam řetězců, je %s', $what, get_debug_type($v)));
        }
        $out = [];
        foreach ($v as $item) {
            $out[] = self::toString($item, $what . '[]');
        }
        return $out;
    }

    public static function toInt(mixed $v, string $what): int
    {
        if (is_int($v) === true) {
            return $v;
        }
        if (is_string($v) && preg_match('/^-?\d+$/', $v) === 1) {
            return (int) $v;
        }
        if (is_bool($v) === true) {
            return $v === true ? 1 : 0;            // PDO/SQLite u BOOLEAN sloupců
        }
        if (is_float($v) && floor($v) === $v) {
            return (int) $v;                        // JSON 3.0
        }
        throw self::invalid(sprintf('%s: čekáno celé číslo, je %s', $what, get_debug_type($v)));
    }

    public static function toString(mixed $v, string $what): string
    {
        if (is_string($v) === true) {
            return $v;
        }
        if (is_int($v) || is_float($v)) {
            return (string) $v;
        }
        throw self::invalid(sprintf('%s: čekán řetězec, je %s', $what, get_debug_type($v)));
    }

    private static function invalid(string $message): ValidationException
    {
        return new ValidationException([$message], $message);
    }
}
