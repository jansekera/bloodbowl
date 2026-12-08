<?php

declare(strict_types=1);

namespace App\Tests\Entity;

use App\Entity\Player;
use App\Entity\Skill;
use App\Enum\PlayerStatus;
use App\ValueObject\PlayerStats;
use PHPUnit\Framework\TestCase;

final class PlayerTest extends TestCase
{
    public function testFromRow(): void
    {
        $player = Player::fromRow([
            'id' => '1',
            'team_id' => '1',
            'positional_template_id' => '4',
            'name' => 'Griff Oberwald',
            'number' => '7',
            'ma' => '7',
            'st' => '3',
            'ag' => '3',
            'av' => '8',
            'spp' => '16',
            'level' => '3',
            'status' => 'active',
            'created_at' => '2025-01-01 00:00:00',
            'positional_name' => 'Blitzer',
        ]);

        self::assertSame(1, $player->getId());
        self::assertSame(1, $player->getTeamId());
        self::assertSame(4, $player->getPositionalTemplateId());
        self::assertSame('Griff Oberwald', $player->getName());
        self::assertSame(7, $player->getNumber());
        self::assertSame(7, $player->getStats()->getMovement());
        self::assertSame(3, $player->getStats()->getStrength());
        self::assertSame(16, $player->getSpp());
        self::assertSame(3, $player->getLevel());
        self::assertSame(PlayerStatus::ACTIVE, $player->getStatus());
        self::assertSame('Blitzer', $player->getPositionalName());
        self::assertTrue($player->isActive());
    }

    public function testWithSkills(): void
    {
        $player = Player::fromRow([
            'id' => '1', 'team_id' => '1', 'positional_template_id' => '1',
            'name' => 'Test', 'number' => '1', 'ma' => '6', 'st' => '3',
            'ag' => '3', 'av' => '8', 'spp' => '0', 'level' => '1',
            'status' => 'active', 'created_at' => '2025-01-01',
        ]);

        $skill = Skill::fromRow([
            'id' => '1', 'name' => 'Block', 'category' => 'General',
            'description' => 'Test',
        ]);

        $withSkills = $player->withSkills([$skill]);

        self::assertCount(1, $withSkills->getSkills());
        self::assertSame('Block', $withSkills->getSkills()[0]->getName());
        self::assertSame([], $player->getSkills()); // immutable
    }

    public function testIsActiveForVariousStatuses(): void
    {
        $makePlayer = fn(string $status) => Player::fromRow([
            'id' => '1', 'team_id' => '1', 'positional_template_id' => '1',
            'name' => 'Test', 'number' => '1', 'ma' => '6', 'st' => '3',
            'ag' => '3', 'av' => '8', 'spp' => '0', 'level' => '1',
            'status' => $status, 'created_at' => '2025-01-01',
        ]);

        self::assertTrue($makePlayer('active')->isActive());
        self::assertFalse($makePlayer('injured')->isActive());
        self::assertFalse($makePlayer('dead')->isActive());
        self::assertFalse($makePlayer('retired')->isActive());
    }

    public function testToArray(): void
    {
        $player = Player::fromRow([
            'id' => '1', 'team_id' => '1', 'positional_template_id' => '4',
            'name' => 'Test', 'number' => '5', 'ma' => '7', 'st' => '3',
            'ag' => '3', 'av' => '8', 'spp' => '6', 'level' => '2',
            'status' => 'active', 'created_at' => '2025-01-01',
            'positional_name' => 'Blitzer',
        ]);

        $array = $player->toArray();

        self::assertSame(1, $array['id']);
        self::assertSame('Test', $array['name']);
        self::assertSame(5, $array['number']);
        self::assertSame('Blitzer', $array['positional_name']);
        self::assertSame(['movement' => 7, 'strength' => 3, 'agility' => 3, 'armour' => 8], $array['stats']);
        self::assertSame(6, $array['spp']);
        self::assertSame('active', $array['status']);
    }
}
