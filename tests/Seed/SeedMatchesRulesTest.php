<?php

declare(strict_types=1);

namespace App\Tests\Seed;

use PHPUnit\Framework\TestCase;

/**
 * Data ze seed.php proti textu pravidel (`rules_bb2016.txt`). P351 (8.12.2026): čtyři skilly měly v seedu jinou
 * kategorii než nadpis „Jméno (Kategorie)“ v pravidlech — a kategorie řídí nabídku skillů při postupu (SPPService).
 */
final class SeedMatchesRulesTest extends TestCase
{
    private const string KATEGORIE = 'General|Agility|Strength|Passing|Mutation|Extraordinary';

    private static function jmeno(string $s): string
    {
        return (string) preg_replace('/[^a-z]/', '', strtolower($s));
    }

    public function testEverySkillCategoryMatchesItsHeadingInTheRules(): void
    {
        $radky = file(__DIR__ . '/../../rules_bb2016.txt', FILE_IGNORE_NEW_LINES);
        self::assertIsArray($radky);
        $pravidla = [];
        foreach ($radky as $i => $radek) {
            if (preg_match('/^([A-Z][A-Za-z’\'&\- ]+?) \((' . self::KATEGORIE . ')\)\s*$/u', trim($radek), $m) === 1) {
                $pravidla[self::jmeno($m[1])] ??= [$m[2], $i + 1];
            }
        }
        preg_match_all("/^\\s*\\['((?:[^'\\\\]|\\\\.)*)',\\s*'(" . self::KATEGORIE . ")'/m", (string) file_get_contents(__DIR__ . '/../../seed.php'), $seed, PREG_SET_ORDER);

        $porovnano = 0;
        $nesoulady = [];
        foreach ($seed as [, $nazev, $kategorie]) {
            $r = $pravidla[self::jmeno(stripslashes($nazev))] ?? null;
            if ($r === null) {
                continue;   // Claw Mutation, Timmm-ber!: nadpis v pravidlech je jiného tvaru
            }
            $porovnano++;
            if ($r[0] !== $kategorie) {
                $nesoulady[] = "{$nazev}: seed {$kategorie}, pravidla {$r[0]} (ř. {$r[1]})";
            }
        }
        self::assertGreaterThan(70, $porovnano, 'pozitivní kontrola: porovnaly se skoro všechny skilly');
        self::assertSame([], $nesoulady);
    }
}
