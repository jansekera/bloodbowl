<?php

declare(strict_types=1);

namespace App\Container;

final class Container
{
    /** @var array<string, \Closure> */
    private array $factories = [];

    /** @var array<string, object> */
    private array $instances = [];

    public function set(string $id, \Closure $factory): void
    {
        $this->factories[$id] = $factory;
        unset($this->instances[$id]);
    }

    /**
     * @template T of object
     * @param class-string<T>|string $id   služba pod jménem třídy i pod libovolným klíčem (R1, 8.12.2026)
     * @return ($id is class-string<T> ? T : object)
     */
    public function get(string $id): object
    {
        if (isset($this->instances[$id]) === true) {
            /** @var T */
            return $this->instances[$id];
        }

        if (isset($this->factories[$id]) === false) {
            throw new \RuntimeException("Service not found: {$id}");
        }

        $instance = ($this->factories[$id])($this);
        if (is_object($instance) === false) {
            throw new \RuntimeException("Service {$id}: továrna nevrátila objekt");
        }
        $this->instances[$id] = $instance;
        /** @var T */
        return $this->instances[$id];
    }

    public function has(string $id): bool
    {
        return isset($this->factories[$id]) || isset($this->instances[$id]);
    }
}
