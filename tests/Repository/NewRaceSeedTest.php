<?php

declare(strict_types=1);

namespace App\Tests\Repository;

use App\Database;
use App\Repository\RaceRepository;
use PHPUnit\Framework\TestCase;

final class NewRaceSeedTest extends TestCase
{
    private RaceRepository $repository;

    protected function setUp(): void
    {
        $this->repository = new RaceRepository(Database::getConnection());
    }

    public function testChaosRaceSeeded(): void
    {
        $races = $this->repository->findAllWithPositionals();
        $chaos = null;
        foreach ($races as $race) {
            if ($race->getName() === 'Chaos') {
                $chaos = $race;
                break;
            }
        }

        self::assertNotNull($chaos, 'Chaos race should be seeded');
        self::assertSame(60000, $chaos->getRerollCost());  // P321: ř. 8692
        self::assertTrue($chaos->hasApothecary());

        $names = array_map(fn($p) => $p->getName(), $chaos->getPositionals());
        self::assertContains('Beastman', $names);
        self::assertContains('Chaos Warrior', $names);
        self::assertContains('Minotaur', $names);
        self::assertCount(3, $chaos->getPositionals());
    }

    public function testChaosPositionalStats(): void
    {
        $races = $this->repository->findAllWithPositionals();
        $chaos = null;
        foreach ($races as $race) {
            if ($race->getName() === 'Chaos') {
                $chaos = $race;
                break;
            }
        }
        self::assertNotNull($chaos);

        // Find Beastman and check stats + skills
        $beastman = null;
        $minotaur = null;
        foreach ($chaos->getPositionals() as $pos) {
            if ($pos->getName() === 'Beastman') {
                $beastman = $pos;
            }
            if ($pos->getName() === 'Minotaur') {
                $minotaur = $pos;
            }
        }

        self::assertNotNull($beastman);
        self::assertSame(6, $beastman->getStats()->getMovement());
        self::assertSame(3, $beastman->getStats()->getStrength());
        self::assertSame(3, $beastman->getStats()->getAgility());
        self::assertSame(8, $beastman->getStats()->getArmour());
        $skillNames = array_map(fn($s) => $s->getName(), $beastman->getStartingSkills());
        self::assertContains('Horns', $skillNames);

        self::assertNotNull($minotaur);
        self::assertSame(5, $minotaur->getStats()->getStrength());
        $skillNames = array_map(fn($s) => $s->getName(), $minotaur->getStartingSkills());
        self::assertContains('Loner', $skillNames);
        self::assertContains('Wild Animal', $skillNames);
        self::assertContains('Mighty Blow', $skillNames);
        self::assertContains('Horns', $skillNames);
        self::assertContains('Frenzy', $skillNames);
    }

    public function testUndeadRaceSeeded(): void
    {
        $races = $this->repository->findAllWithPositionals();
        $undead = null;
        foreach ($races as $race) {
            if ($race->getName() === 'Undead') {
                $undead = $race;
                break;
            }
        }

        self::assertNotNull($undead, 'Undead race should be seeded');
        self::assertSame(70000, $undead->getRerollCost());
        self::assertFalse($undead->hasApothecary());

        $names = array_map(fn($p) => $p->getName(), $undead->getPositionals());
        self::assertContains('Skeleton', $names);
        self::assertContains('Zombie', $names);
        self::assertContains('Ghoul', $names);
        self::assertContains('Wight', $names);
        self::assertContains('Mummy', $names);
        self::assertCount(5, $undead->getPositionals());
    }

    public function testUndeadPositionalStats(): void
    {
        $races = $this->repository->findAllWithPositionals();
        $undead = null;
        foreach ($races as $race) {
            if ($race->getName() === 'Undead') {
                $undead = $race;
                break;
            }
        }
        self::assertNotNull($undead);

        $wight = null;
        $mummy = null;
        $ghoul = null;
        foreach ($undead->getPositionals() as $pos) {
            if ($pos->getName() === 'Wight') {
                $wight = $pos;
            }
            if ($pos->getName() === 'Mummy') {
                $mummy = $pos;
            }
            if ($pos->getName() === 'Ghoul') {
                $ghoul = $pos;
            }
        }

        // Wight: 6/3/3/8, Block+Regen
        self::assertNotNull($wight);
        self::assertSame(6, $wight->getStats()->getMovement());
        self::assertSame(3, $wight->getStats()->getStrength());
        self::assertSame(8, $wight->getStats()->getArmour());
        $wightSkills = array_map(fn($s) => $s->getName(), $wight->getStartingSkills());
        self::assertContains('Block', $wightSkills);
        self::assertContains('Regeneration', $wightSkills);

        // Mummy: 3/5/1/9, MB+Regen
        self::assertNotNull($mummy);
        self::assertSame(3, $mummy->getStats()->getMovement());
        self::assertSame(5, $mummy->getStats()->getStrength());
        self::assertSame(1, $mummy->getStats()->getAgility());
        self::assertSame(9, $mummy->getStats()->getArmour());
        $mummySkills = array_map(fn($s) => $s->getName(), $mummy->getStartingSkills());
        self::assertContains('Mighty Blow', $mummySkills);
        self::assertContains('Regeneration', $mummySkills);

        // Ghoul: 7/3/3/7, Dodge
        self::assertNotNull($ghoul);
        self::assertSame(7, $ghoul->getStats()->getMovement());
        self::assertSame(3, $ghoul->getStats()->getAgility());
        $ghoulSkills = array_map(fn($s) => $s->getName(), $ghoul->getStartingSkills());
        self::assertContains('Dodge', $ghoulSkills);
    }

    // ========== STEP 9: Lizardmen + Dark Elf ==========

    public function testLizardmenRaceSeeded(): void
    {
        $races = $this->repository->findAllWithPositionals();
        $lizardmen = null;
        foreach ($races as $race) {
            if ($race->getName() === 'Lizardmen') {
                $lizardmen = $race;
                break;
            }
        }

        self::assertNotNull($lizardmen, 'Lizardmen race should be seeded');
        self::assertSame(60000, $lizardmen->getRerollCost());
        self::assertTrue($lizardmen->hasApothecary());

        $names = array_map(fn($p) => $p->getName(), $lizardmen->getPositionals());
        self::assertContains('Skink', $names);
        self::assertContains('Saurus', $names);
        self::assertContains('Kroxigor', $names);
        self::assertCount(3, $lizardmen->getPositionals());
    }

    public function testLizardmenPositionalStats(): void
    {
        $races = $this->repository->findAllWithPositionals();
        $lizardmen = null;
        foreach ($races as $race) {
            if ($race->getName() === 'Lizardmen') {
                $lizardmen = $race;
                break;
            }
        }
        self::assertNotNull($lizardmen);

        $skink = null;
        $saurus = null;
        $kroxigor = null;
        foreach ($lizardmen->getPositionals() as $pos) {
            if ($pos->getName() === 'Skink') {
                $skink = $pos;
            }
            if ($pos->getName() === 'Saurus') {
                $saurus = $pos;
            }
            if ($pos->getName() === 'Kroxigor') {
                $kroxigor = $pos;
            }
        }

        // Skink: 8/2/3/7, Dodge+Stunty
        self::assertNotNull($skink);
        self::assertSame(8, $skink->getStats()->getMovement());
        self::assertSame(2, $skink->getStats()->getStrength());
        self::assertSame(3, $skink->getStats()->getAgility());
        self::assertSame(7, $skink->getStats()->getArmour());
        $skinkSkills = array_map(fn($s) => $s->getName(), $skink->getStartingSkills());
        self::assertContains('Dodge', $skinkSkills);
        self::assertContains('Stunty', $skinkSkills);

        // Saurus: 6/4/1/9
        self::assertNotNull($saurus);
        self::assertSame(6, $saurus->getStats()->getMovement());
        self::assertSame(4, $saurus->getStats()->getStrength());
        self::assertSame(1, $saurus->getStats()->getAgility());
        self::assertSame(9, $saurus->getStats()->getArmour());
        self::assertEmpty($saurus->getStartingSkills());

        // Kroxigor: 6/5/1/9, big guy skills
        self::assertNotNull($kroxigor);
        self::assertSame(5, $kroxigor->getStats()->getStrength());
        $kroxSkills = array_map(fn($s) => $s->getName(), $kroxigor->getStartingSkills());
        self::assertContains('Loner', $kroxSkills);
        self::assertContains('Bone-head', $kroxSkills);
        self::assertContains('Mighty Blow', $kroxSkills);
        self::assertContains('Prehensile Tail', $kroxSkills);
    }

    public function testDarkElfRaceSeeded(): void
    {
        $races = $this->repository->findAllWithPositionals();
        $darkElf = null;
        foreach ($races as $race) {
            if ($race->getName() === 'Dark Elf') {
                $darkElf = $race;
                break;
            }
        }

        self::assertNotNull($darkElf, 'Dark Elf race should be seeded');
        self::assertSame(60000, $darkElf->getRerollCost());  // P321: ř. 8761
        self::assertTrue($darkElf->hasApothecary());

        $names = array_map(fn($p) => $p->getName(), $darkElf->getPositionals());
        self::assertContains('Lineman', $names);
        self::assertContains('Runner', $names);
        self::assertContains('Assassin', $names);
        self::assertContains('Blitzer', $names);
        self::assertContains('Witch Elf', $names);
        self::assertCount(5, $darkElf->getPositionals());
    }

    public function testDarkElfPositionalStats(): void
    {
        $races = $this->repository->findAllWithPositionals();
        $darkElf = null;
        foreach ($races as $race) {
            if ($race->getName() === 'Dark Elf') {
                $darkElf = $race;
                break;
            }
        }
        self::assertNotNull($darkElf);

        $runner = null;
        $assassin = null;
        $witchElf = null;
        foreach ($darkElf->getPositionals() as $pos) {
            if ($pos->getName() === 'Runner') {
                $runner = $pos;
            }
            if ($pos->getName() === 'Assassin') {
                $assassin = $pos;
            }
            if ($pos->getName() === 'Witch Elf') {
                $witchElf = $pos;
            }
        }

        // Runner: 7/3/4/7, Dump-Off
        self::assertNotNull($runner);
        self::assertSame(7, $runner->getStats()->getMovement());
        self::assertSame(4, $runner->getStats()->getAgility());
        self::assertSame(7, $runner->getStats()->getArmour());
        $runnerSkills = array_map(fn($s) => $s->getName(), $runner->getStartingSkills());
        self::assertContains('Dump-Off', $runnerSkills);

        // Assassin: 6/3/4/7, Shadowing+Stab (P321: AV7, ř. 8756)
        self::assertNotNull($assassin);
        self::assertSame(6, $assassin->getStats()->getMovement());
        self::assertSame(4, $assassin->getStats()->getAgility());
        self::assertSame(7, $assassin->getStats()->getArmour());
        $assassinSkills = array_map(fn($s) => $s->getName(), $assassin->getStartingSkills());
        self::assertContains('Shadowing', $assassinSkills);
        self::assertContains('Stab', $assassinSkills);

        // Witch Elf: 7/3/4/7, Dodge+Frenzy+JumpUp
        self::assertNotNull($witchElf);
        self::assertSame(7, $witchElf->getStats()->getMovement());
        self::assertSame(7, $witchElf->getStats()->getArmour());
        $witchSkills = array_map(fn($s) => $s->getName(), $witchElf->getStartingSkills());
        self::assertContains('Dodge', $witchSkills);
        self::assertContains('Frenzy', $witchSkills);
        self::assertContains('Jump Up', $witchSkills);
    }
}
