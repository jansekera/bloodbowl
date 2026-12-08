<?php

declare(strict_types=1);

namespace App\Tests\PHPStan\Rules;

use PhpParser\Node;
use PhpParser\Node\Expr;
use PhpParser\Node\Stmt;
use PHPStan\Analyser\Scope;
use PHPStan\Rules\Rule;
use PHPStan\Rules\RuleErrorBuilder;

/**
 * Podmínka v if / elseif / while / do-while musí být výslovné porovnání (převzatá zásada; uživatel 5.12.2026).
 * Výslovné: binární operátor (===, >, &&…), instanceof, konstanta true/false (`while (true)`, 8.12.2026);
 * `!` hlídá DisallowBooleanNotOperatorRule.
 *
 * @implements Rule<Node>
 */
final class RequireExplicitBooleanComparisonRule implements Rule
{
    public const string MESSAGE = 'Podmínka bez výslovného porovnání — napiš `=== true` / `=== false` / `!== null`.';

    public function getNodeType(): string
    {
        return Node::class;
    }

    public function processNode(Node $node, Scope $scope): array
    {
        $cond = match (true) {
            $node instanceof Stmt\If_, $node instanceof Stmt\ElseIf_,
            $node instanceof Stmt\While_, $node instanceof Stmt\Do_ => $node->cond,
            default => null,
        };
        if ($cond === null || $cond instanceof Expr\BinaryOp || $cond instanceof Expr\Instanceof_
            || $cond instanceof Expr\BooleanNot
            || ($cond instanceof Expr\ConstFetch && in_array($cond->name->toLowerString(), ['true', 'false'], true))) {
            return [];
        }

        return [RuleErrorBuilder::message(self::MESSAGE)->identifier('bb.implicitBoolean')->line($cond->getStartLine())->build()];
    }
}
