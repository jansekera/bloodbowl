<?php

declare(strict_types=1);

require __DIR__ . '/vendor/autoload.php';

use App\Database;
use App\Roster\Catalog;

$pdo = Database::getConnection();

echo "Seeding Blood Bowl database...\n";

// ========== SKILLS ==========
$skills = Catalog::SKILLS;

$skillStmt = $pdo->prepare('INSERT INTO skills (name, category, description) VALUES (:name, :category, :description) ON CONFLICT (name) DO NOTHING');

foreach ($skills as [$name, $category, $description]) {
    $skillStmt->execute([
        'name' => $name,
        'category' => $category,
        'description' => $description,
    ]);
}

echo "  Inserted " . count($skills) . " skills\n";

// Helper to get skill ID by name
$skillIds = [];
$stmt = $pdo->query('SELECT id, name FROM skills');
foreach ($stmt->fetchAll() as $row) {
    $skillIds[$row['name']] = (int) $row['id'];
}

// ========== RACES ==========
$races = Catalog::RACES;

$raceStmt = $pdo->prepare('INSERT INTO races (name, reroll_cost, has_apothecary) VALUES (:name, :reroll_cost, :has_apothecary) ON CONFLICT (name) DO UPDATE SET reroll_cost = EXCLUDED.reroll_cost, has_apothecary = EXCLUDED.has_apothecary');  // P321: opravy se propíší i do založené DB

foreach ($races as [$name, $rerollCost, $hasApothecary]) {
    $raceStmt->execute([
        'name' => $name,
        'reroll_cost' => $rerollCost,
        'has_apothecary' => $hasApothecary ? 't' : 'f',
    ]);
}

echo "  Inserted " . count($races) . " races\n";

// Get race IDs
$raceIds = [];
$stmt = $pdo->query('SELECT id, name FROM races');
foreach ($stmt->fetchAll() as $row) {
    $raceIds[$row['name']] = (int) $row['id'];
}

// ========== POSITIONAL TEMPLATES ==========
// Format: [race, name, max, cost, MA, ST, AG, AV, normal_access, double_access, [starting_skills]]
// [rasa, pozice, …] z katalogu; rasa se tu převede na id
$positionals = array_map(static fn(array $p): array => [$raceIds[$p[0]], ...array_slice($p, 1)], Catalog::POSITIONALS);

$posStmt = $pdo->prepare(
    'INSERT INTO positional_templates (race_id, name, max_count, cost, ma, st, ag, av, normal_access, double_access)
     VALUES (:race_id, :name, :max_count, :cost, :ma, :st, :ag, :av, :normal_access, :double_access)
     ON CONFLICT (race_id, name) DO UPDATE SET
         max_count = EXCLUDED.max_count, cost = EXCLUDED.cost,
         ma = EXCLUDED.ma, st = EXCLUDED.st, ag = EXCLUDED.ag, av = EXCLUDED.av,
         normal_access = EXCLUDED.normal_access, double_access = EXCLUDED.double_access
     RETURNING id',  // P321 (uživatel 23.11.): přepsat i existující řádky podle pravidel
);

$posSkillStmt = $pdo->prepare(
    'INSERT INTO positional_template_skills (positional_template_id, skill_id)
     VALUES (:template_id, :skill_id)
     ON CONFLICT (positional_template_id, skill_id) DO NOTHING',
);

$posCount = 0;
foreach ($positionals as [$raceId, $name, $max, $cost, $ma, $st, $ag, $av, $normal, $double, $startSkills]) {
    $posStmt->execute([
        'race_id' => $raceId,
        'name' => $name,
        'max_count' => $max,
        'cost' => $cost,
        'ma' => $ma,
        'st' => $st,
        'ag' => $ag,
        'av' => $av,
        'normal_access' => $normal,
        'double_access' => $double,
    ]);

    $templateRow = $posStmt->fetch();
    if ($templateRow !== false) {
        $templateId = (int) $templateRow['id'];
        $posCount++;

        // P321: schopnosti šablony srovnat se seznamem — co v seznamu není, se odebere
        $keepIds = [];
        foreach ($startSkills as $skillName) {
            if (isset($skillIds[$skillName])) {
                $keepIds[] = $skillIds[$skillName];
            }
        }
        $pdo->prepare(
            'DELETE FROM positional_template_skills WHERE positional_template_id = ?'
            . ($keepIds === [] ? '' : ' AND skill_id NOT IN (' . implode(',', array_fill(0, count($keepIds), '?')) . ')'),
        )->execute([$templateId, ...$keepIds]);

        foreach ($startSkills as $skillName) {
            if (isset($skillIds[$skillName])) {
                $posSkillStmt->execute([
                    'template_id' => $templateId,
                    'skill_id' => $skillIds[$skillName],
                ]);
            } else {
                echo "  WARNING: Skill '{$skillName}' not found\n";
            }
        }
    }
}

echo "  Inserted {$posCount} positional templates\n";
echo "Done!\n";
