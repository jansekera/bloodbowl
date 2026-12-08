<?php

declare(strict_types=1);

namespace App\Tests\Controller;

use App\Controller\ApiController;
use App\Database;
use App\Repository\RaceRepository;
use App\Repository\SkillRepository;
use PHPUnit\Framework\TestCase;

final class ApiControllerTest extends TestCase
{
    private ApiController $controller;

    protected function setUp(): void
    {
        $pdo = Database::getConnection();
        $this->controller = new ApiController(
            new RaceRepository($pdo),
            new SkillRepository($pdo),
        );
    }

    /**
     * @return array<string, mixed>
     */
    private function captureJson(callable $fn): array
    {
        ob_start();
        $fn();
        $output = (string) ob_get_clean();

        /** @var array<string, mixed> */
        return json_decode($output, true);
    }

    public function testGetRaces(): void
    {
        $data = $this->captureJson(fn() => $this->controller->getRaces());

        self::assertArrayHasKey('data', $data);
        self::assertArrayHasKey('_links', $data);
        self::assertCount(26, $data['data']);

        $names = array_column($data['data'], 'name');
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

    public function testGetRacesIncludesPositionals(): void
    {
        $data = $this->captureJson(fn() => $this->controller->getRaces());

        // P100: dřív smyčka nad prázdným seznamem ras prošla bez tvrzení.
        self::assertNotEmpty($data['data']);
        foreach ($data['data'] as $race) {
            self::assertArrayHasKey('positionals', $race);
            self::assertNotEmpty($race['positionals'], "Race {$race['name']} should have positionals");
        }
    }

    public function testGetSkills(): void
    {
        $data = $this->captureJson(fn() => $this->controller->getSkills());

        self::assertArrayHasKey('data', $data);
        self::assertArrayHasKey('_links', $data);
        self::assertGreaterThanOrEqual(30, count($data['data']));

        $first = $data['data'][0];
        self::assertArrayHasKey('id', $first);
        self::assertArrayHasKey('name', $first);
        self::assertArrayHasKey('category', $first);
        self::assertArrayHasKey('description', $first);
    }
}
