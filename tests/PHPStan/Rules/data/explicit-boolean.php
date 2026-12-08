<?php

declare(strict_types=1);

namespace App\Tests\PHPStan\Rules\Data;

function explicitBoolean(bool $ok, int $n, ?object $o): void
{
    if ($ok) {                 // 9: implicitní
        echo 1;
    } elseif ($n) {            // 11: implicitní
        echo 2;
    }
    while ($ok) {              // 14: implicitní
        break;
    }
    do {
        echo 3;
    } while ($o);              // 19: implicitní
    if ($ok === true) {
        echo 4;
    }
    if ($n > 0) {
        echo 5;
    }
    if ($o instanceof \Countable) {
        echo 6;
    }
    if (!$ok) {                // `!` hlídá druhé pravidlo
        echo 7;
    }
    while (true) {             // konstanta true je výslovná (nekonečná smyčka s break)
        break;
    }
    while (false) {            // i false
        echo 8;
    }
}
