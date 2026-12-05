<?php

declare(strict_types=1);

namespace App\Tests\PHPStan\Rules;

use PHPStan\Rules\Rule;
use PHPStan\Testing\RuleTestCase;

/** @extends RuleTestCase<DisallowBooleanNotOperatorRule> */
final class DisallowBooleanNotOperatorRuleTest extends RuleTestCase
{
    protected function getRule(): Rule
    {
        return new DisallowBooleanNotOperatorRule();
    }

    public function testEveryNotIsReported(): void
    {
        $msg = DisallowBooleanNotOperatorRule::MESSAGE;
        $this->analyse([__DIR__ . '/data/boolean-not.php'], [[$msg, 9], [$msg, 12]]);
    }
}
