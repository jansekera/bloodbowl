<?php

declare(strict_types=1);

namespace App\Tests\PHPStan\Rules\Data;

function booleanNot(bool $ok): bool
{
    if (!$ok) {                // 9
        return false;
    }
    $x = !$ok;                 // 12
    return $ok === false || $x === true;
}
