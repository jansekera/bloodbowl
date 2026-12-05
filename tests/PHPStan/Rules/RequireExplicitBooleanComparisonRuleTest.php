<?php

declare(strict_types=1);

namespace App\Tests\PHPStan\Rules;

use PHPStan\Rules\Rule;
use PHPStan\Testing\RuleTestCase;

/** @extends RuleTestCase<RequireExplicitBooleanComparisonRule> */
final class RequireExplicitBooleanComparisonRuleTest extends RuleTestCase
{
    protected function getRule(): Rule
    {
        return new RequireExplicitBooleanComparisonRule();
    }

    public function testImplicitConditionsAreReported(): void
    {
        $msg = RequireExplicitBooleanComparisonRule::MESSAGE;
        $this->analyse([__DIR__ . '/data/explicit-boolean.php'], [[$msg, 9], [$msg, 11], [$msg, 14], [$msg, 19]]);
    }
}
