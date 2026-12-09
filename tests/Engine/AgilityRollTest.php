<?php

declare(strict_types=1);

namespace App\Tests\Engine;

use App\Engine\AgilityRoll;
use PHPUnit\Framework\TestCase;

/**
 * P339 (9.12.2026): cíl hodu na AG na jednom místě — tabulka 7 − AG s modifikátory hodu a „A roll of 1 before
 * modification always fails and a roll of 6 before modification always succeeds“ (`rules_bb2016.txt` ř. 445-449).
 * Stejné případy jako C++ `Helpers.AgilityRollTargetTableAndNaturalOneAndSix`.
 */
final class AgilityRollTest extends TestCase
{
    public function testTabulkaAPrirozenaJednickaAPestka(): void
    {
        self::assertSame(4, AgilityRoll::cil(3, 0), 'AG3 4+');
        self::assertSame(3, AgilityRoll::cil(3, 1), '+ pomáhá');
        self::assertSame(6, AgilityRoll::cil(3, -2), '− ztěžuje');
        self::assertSame(2, AgilityRoll::cil(4, 1), '7 − 4 − 1 = 2: přesně na hranici');
        self::assertSame(2, AgilityRoll::cil(4, 2), 'přirozená 1 vždy selže');
        self::assertSame(6, AgilityRoll::cil(1, 0), '7 − 1 = 6: přesně na hranici');
        self::assertSame(6, AgilityRoll::cil(1, -1), 'přirozená 6 vždy uspěje');
    }
}
