<?php

declare(strict_types=1);

namespace App\Tests\Architecture;

use PHPUnit\Framework\TestCase;

/**
 * R39 (pátek, plán evidence/pravidla_a_postupy_20261205.md; zavedeno 8.12.2026): hodnotový objekt se nemění — každá třída
 * v src/ValueObject je final a všechny její vlastnosti jsou readonly. Změna hodnoty = nový objekt (Position, PlayerStats…).
 */
final class ValueObjectsAreImmutableTest extends TestCase
{
    private const string DIR = __DIR__ . '/../../src/ValueObject';

    public function testEveryValueObjectIsFinalAndReadonly(): void
    {
        $files = glob(self::DIR . '/*.php');
        self::assertNotFalse($files);
        self::assertNotSame([], $files, 'pozitivní kontrola: složka ValueObject se našla');
        $vady = [];
        foreach ($files as $file) {
            $class = 'App\\ValueObject\\' . basename($file, '.php');
            self::assertTrue(class_exists($class), $class);
            $vady = [...$vady, ...self::vady(new \ReflectionClass($class))];
        }
        self::assertSame([], $vady);
    }

    public function testTheCheckFindsAMutableClass(): void
    {
        $mutable = new class {
            public int $x = 0;
        };
        self::assertNotSame([], self::vady(new \ReflectionClass($mutable)), 'pozitivní kontrola: měnitelná třída se pozná');
    }

    /**
     * @template T of object
     * @param \ReflectionClass<T> $c
     * @return list<string>
     */
    private static function vady(\ReflectionClass $c): array
    {
        $vady = [];
        if ($c->isFinal() === false) {
            $vady[] = $c->getName() . ' není final';
        }
        foreach ($c->getProperties() as $p) {
            if ($p->isReadOnly() === false) {
                $vady[] = $c->getName() . '::$' . $p->getName() . ' není readonly';
            }
        }
        return $vady;
    }
}
