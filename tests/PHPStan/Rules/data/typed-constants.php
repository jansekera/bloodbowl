<?php

declare(strict_types=1);

namespace App\Tests\PHPStan\Rules\Data;

final class TypedConstants
{
    public const int TYPED = 1;
    public const UNTYPED = 2;                  // 10
    private const string ALSO_TYPED = 'a';
    const A = 1, B = 2;                        // 12
}

interface WithConstant
{
    public const LIMIT = 3;                    // 17
}

enum Suit: string
{
    case Hearts = 'h';
    public const DEFAULT = self::Hearts;       // 23
}
