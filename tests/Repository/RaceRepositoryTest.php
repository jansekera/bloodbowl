<?php

declare(strict_types=1);

namespace App\Tests\Repository;

use App\Database;
use App\Repository\RaceRepository;
use PHPUnit\Framework\TestCase;

final class RaceRepositoryTest extends TestCase
{
    private RaceRepository $repository;

    protected function setUp(): void
    {
        $this->repository = new RaceRepository(Database::getConnection());
    }

    public function testFindAll(): void
    {
        $races = $this->repository->findAll();

        self::assertCount(26, $races);
        $names = array_map(fn($r) => $r->getName(), $races);
        self::assertContains('Human', $names);
        self::assertContains('Orc', $names);
        self::assertContains('Skaven', $names);
        self::assertContains('Dwarf', $names);
        self::assertContains('Wood Elf', $names);
        self::assertContains('Chaos', $names);
        self::assertContains('Undead', $names);
        self::assertContains('Lizardmen', $names);
        self::assertContains('Dark Elf', $names);
    }

    public function testFindById(): void
    {
        $races = $this->repository->findAll();
        $first = $races[0];

        $found = $this->repository->findById($first->getId());

        self::assertNotNull($found);
        self::assertSame($first->getName(), $found->getName());
    }

    public function testFindByIdNotFound(): void
    {
        $found = $this->repository->findById(99999);
        self::assertNull($found);
    }

    public function testFindByIdWithPositionals(): void
    {
        $races = $this->repository->findAll();
        $first = $races[0];

        $race = $this->repository->findByIdWithPositionals($first->getId());

        self::assertNotNull($race);
        self::assertNotEmpty($race->getPositionals());

        foreach ($race->getPositionals() as $pos) {
            self::assertSame($race->getId(), $pos->getRaceId());
            self::assertGreaterThan(0, $pos->getCost());
            self::assertGreaterThan(0, $pos->getStats()->getMovement());
        }
    }

    public function testFindAllWithPositionals(): void
    {
        $races = $this->repository->findAllWithPositionals();

        self::assertCount(26, $races);

        foreach ($races as $race) {
            self::assertNotEmpty($race->getPositionals(), "{$race->getName()} should have positionals");
        }
    }

    public function testHumanPositionals(): void
    {
        $races = $this->repository->findAllWithPositionals();
        $human = null;
        foreach ($races as $race) {
            if ($race->getName() === 'Human') {
                $human = $race;
                break;
            }
        }

        self::assertNotNull($human);
        self::assertSame(50000, $human->getRerollCost());  // P321: ř. 8885
        self::assertTrue($human->hasApothecary());

        $positionalNames = array_map(fn($p) => $p->getName(), $human->getPositionals());
        self::assertContains('Lineman', $positionalNames);
        self::assertContains('Blitzer', $positionalNames);
        self::assertContains('Catcher', $positionalNames);
        self::assertContains('Thrower', $positionalNames);
        self::assertContains('Ogre', $positionalNames);
    }

    public function testBlitzerHasBlockSkill(): void
    {
        $races = $this->repository->findAllWithPositionals();
        $human = null;
        foreach ($races as $race) {
            if ($race->getName() === 'Human') {
                $human = $race;
                break;
            }
        }

        self::assertNotNull($human);

        $blitzer = null;
        foreach ($human->getPositionals() as $pos) {
            if ($pos->getName() === 'Blitzer') {
                $blitzer = $pos;
                break;
            }
        }

        self::assertNotNull($blitzer);
        $skillNames = array_map(fn($s) => $s->getName(), $blitzer->getStartingSkills());
        self::assertContains('Block', $skillNames);
    }
}
