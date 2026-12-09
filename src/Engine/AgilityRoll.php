<?php

declare(strict_types=1);

namespace App\Engine;

/**
 * Cíl hodu na AG na jednom místě (P339, 9. 12. 2026 — dřív `max(2, min(6, 7 - AG ...))` na 13 místech enginu):
 * tabulka „7 − AG“ s modifikátory hodu (+ pomáhá, − ztěžuje) a „A roll of 1 before modification always fails and
 * a roll of 6 before modification always succeeds“ (`rules_bb2016.txt` ř. 445-449, 491-492) ⇒ potřeba je 2..6.
 * Parita s C++ `agilityRollTarget` (engine/src/helpers.cpp).
 */
final class AgilityRoll
{
    public static function cil(int $agility, int $modifikator): int
    {
        return max(2, min(6, 7 - $agility - $modifikator));
    }
}
