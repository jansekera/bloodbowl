<?php

declare(strict_types=1);

namespace App\Tests\PHPStan\Rules;

use PhpParser\Node;
use PhpParser\Node\Expr\BooleanNot;
use PHPStan\Analyser\Scope;
use PHPStan\Rules\Rule;
use PHPStan\Rules\RuleErrorBuilder;

/**
 * Operátor `!` je zakázaný — `=== false` se čte bez přehlédnutí (převzatá zásada; uživatel 5.12.2026).
 *
 * @implements Rule<BooleanNot>
 */
final class DisallowBooleanNotOperatorRule implements Rule
{
    public const string MESSAGE = 'Operátor `!` je zakázaný — napiš `=== false`.';

    public function getNodeType(): string
    {
        return BooleanNot::class;
    }

    public function processNode(Node $node, Scope $scope): array
    {
        return [RuleErrorBuilder::message(self::MESSAGE)->identifier('bb.booleanNot')->build()];
    }
}
