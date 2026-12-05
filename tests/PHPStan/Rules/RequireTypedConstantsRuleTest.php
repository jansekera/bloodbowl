<?php

declare(strict_types=1);

namespace App\Tests\PHPStan\Rules;

use PHPStan\Rules\Rule;
use PHPStan\Testing\RuleTestCase;

/** @extends RuleTestCase<RequireTypedConstantsRule> */
final class RequireTypedConstantsRuleTest extends RuleTestCase
{
    protected function getRule(): Rule
    {
        return new RequireTypedConstantsRule();
    }

    public function testUntypedConstantsAreReported(): void
    {
        $this->analyse([__DIR__ . '/data/typed-constants.php'], [
            ['Konstanta UNTYPED nemá typ (PHP 8.3: `const int X = …`).', 10],
            ['Konstanta A nemá typ (PHP 8.3: `const int X = …`).', 12],
            ['Konstanta B nemá typ (PHP 8.3: `const int X = …`).', 12],
            ['Konstanta LIMIT nemá typ (PHP 8.3: `const int X = …`).', 17],
            ['Konstanta DEFAULT nemá typ (PHP 8.3: `const int X = …`).', 23],
        ]);
    }
}
