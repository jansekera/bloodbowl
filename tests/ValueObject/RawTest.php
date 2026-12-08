<?php

declare(strict_types=1);

namespace App\Tests\ValueObject;

use App\Exception\ValidationException;
use App\ValueObject\Raw;
use PHPUnit\Framework\Attributes\DataProvider;
use PHPUnit\Framework\TestCase;

// Raw čte netypovaná data (řádek PDO, parametry akce, JSON stavu): platné hodnoty projdou, nesmysl už netvoří tiše 0.
final class RawTest extends TestCase
{
    /** @return iterable<string, array{mixed, int}> */
    public static function validInts(): iterable
    {
        yield 'int' => [7, 7];
        yield 'řetězec z PDO' => ['12', 12];
        yield 'záporný' => ['-3', -3];
        yield 'bool z SQLite' => [true, 1];
        yield 'celé číslo jako float z JSON' => [3.0, 3];
    }

    #[DataProvider('validInts')]
    public function testValidIntegersAreRead(mixed $raw, int $expected): void
    {
        self::assertSame($expected, Raw::int(['k' => $raw], 'k'));
    }

    /** @return iterable<string, array{mixed}> */
    public static function invalidInts(): iterable
    {
        yield 'text' => ['abc'];
        yield 'desetinné' => ['1.5'];
        yield 'float s desetinami' => [1.5];
        yield 'null' => [null];
        yield 'pole' => [[1]];
    }

    #[DataProvider('invalidInts')]
    public function testNonsenseIsRejectedWithTheKeyName(mixed $raw): void
    {
        $this->expectException(ValidationException::class);
        $this->expectExceptionMessage('playerId');
        Raw::int(['playerId' => $raw], 'playerId');
    }

    public function testAMissingKeyIsRejected(): void
    {
        $this->expectException(ValidationException::class);
        Raw::int([], 'x');
    }

    public function testDefaultsAndNullApplyOnlyToMissingOrNull(): void
    {
        self::assertSame(5, Raw::intOr([], 'k', 5));
        self::assertSame(5, Raw::intOr(['k' => null], 'k', 5));
        self::assertSame(9, Raw::intOr(['k' => '9'], 'k', 5));
        self::assertNull(Raw::nullableInt(['k' => null], 'k'));
        self::assertSame('x', Raw::stringOr([], 'k', 'x'));
        self::assertNull(Raw::nullableString([], 'k'));
        $this->expectException(ValidationException::class);
        Raw::intOr(['k' => 'abc'], 'k', 5);                 // výchozí hodnota není výmluva pro nesmysl
    }

    public function testStringsAndArrays(): void
    {
        self::assertSame('Grim', Raw::string(['n' => 'Grim'], 'n'));
        self::assertSame('42', Raw::string(['n' => 42], 'n'));
        self::assertSame(['x' => 1], Raw::arr(['p' => ['x' => 1]], 'p'));
        $this->expectException(ValidationException::class);
        Raw::arr(['p' => 'x'], 'p');
    }

    public function testNumberListsForModelWeights(): void
    {
        self::assertSame([1.0, 0.5, -2.0], Raw::floats([1, 0.5, '-2'], 'w'));
        self::assertSame([[1.0], [2.0, 3.0]], Raw::floatRows([[1], [2, 3]], 'W1'));
        $this->expectException(ValidationException::class);
        $this->expectExceptionMessage('w[]');
        Raw::floats([1, 'alphazero_linear'], 'w');          // dřív floatval ⇒ tiše 0 (vada z 11. 9.)
    }
}
