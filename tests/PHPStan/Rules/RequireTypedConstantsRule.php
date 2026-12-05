<?php

declare(strict_types=1);

namespace App\Tests\PHPStan\Rules;

use PhpParser\Node;
use PhpParser\Node\Stmt\ClassConst;
use PHPStan\Analyser\Scope;
use PHPStan\Rules\Rule;
use PHPStan\Rules\RuleErrorBuilder;

/**
 * Konstanta třídy, rozhraní i enumu musí mít typ (PHP 8.3; převzatá zásada; uživatel 5.12.2026).
 *
 * @implements Rule<ClassConst>
 */
final class RequireTypedConstantsRule implements Rule
{
    public function getNodeType(): string
    {
        return ClassConst::class;
    }

    public function processNode(Node $node, Scope $scope): array
    {
        if ($node->type !== null) {
            return [];
        }
        $errors = [];
        foreach ($node->consts as $const) {
            $errors[] = RuleErrorBuilder::message(sprintf('Konstanta %s nemá typ (PHP 8.3: `const int X = …`).', $const->name->toString()))
                ->identifier('bb.untypedConstant')->line($const->getStartLine())->build();
        }

        return $errors;
    }
}
