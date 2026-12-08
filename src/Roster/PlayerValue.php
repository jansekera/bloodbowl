<?php

declare(strict_types=1);

namespace App\Roster;

use App\Enum\SkillName;
use App\ValueObject\PlayerStats;

/**
 * Hodnota hráče ve zlaťácích — `rules_bb2016.txt` ř. 2513-2525: „Every player has a value. This amount is recorded
 * when they are hired. As they get better … their value increases“: +20’000 New Skill, +30’000 skill jen na double,
 * +30’000 +1 MA nebo +1 AV, +40’000 +1 AG, +50’000 +1 ST; zranění hodnotu nesnižuje.
 * P351 (8.12.2026, uživatel: „cena hráče musí být v soupisce - podle toho je sestaven tým s TV“) — bomba podle ní
 * váží zásah. Táž čísla jako C++ PlayerTemplate::cost (engine/src/roster.cpp).
 */
final class PlayerValue
{
    /**
     * @param list<SkillName> $skills všechny skilly hráče (startovní i dokoupené)
     */
    public static function of(string $race, string $positional, array $skills, PlayerStats $stats): int
    {
        $hvezda = Catalog::STAR_PLAYERS[$positional] ?? null;
        if ($hvezda !== null) {
            return $hvezda;   // hvězda se najímá za pevnou cenu se svými skilly
        }
        [, , , $cena, $ma, $st, $ag, $av, $normal, , $startovni] = self::pozice($race, $positional);
        $hodnota = $cena
            + 30000 * max(0, $stats->getMovement() - $ma)
            + 50000 * max(0, $stats->getStrength() - $st)
            + 40000 * max(0, $stats->getAgility() - $ag)
            + 30000 * max(0, $stats->getArmour() - $av);
        foreach ($skills as $skill) {
            if (in_array($skill->value, $startovni, true) === false) {
                $hodnota += str_contains($normal, self::kategorie($skill)[0]) === true ? 20000 : 30000;
            }
        }

        return $hodnota;
    }

    /**
     * Hodnota bez zvýšení vlastností — webová hra je nezná (postup jen skilly). Vlastnosti hráče se od šablony liší jen
     * u hráčů najatých před opravou šablony (P321: např. Peasant Lineman AG 3 → 2, ř. 8700) a to zlepšení není.
     *
     * @param list<SkillName> $skills
     */
    public static function bezVlastnosti(string $race, string $positional, array $skills): int
    {
        if (isset(Catalog::STAR_PLAYERS[$positional]) === true) {
            return Catalog::STAR_PLAYERS[$positional];
        }
        [, , , , $ma, $st, $ag, $av] = self::pozice($race, $positional);

        return self::of($race, $positional, $skills, new PlayerStats($ma, $st, $ag, $av));
    }

    /**
     * @return array{0: string, 1: string, 2: int, 3: int, 4: int, 5: int, 6: int, 7: int, 8: string, 9: string, 10: list<string>}
     */
    private static function pozice(string $race, string $positional): array
    {
        foreach (Catalog::POSITIONALS as $p) {
            if ($p[0] === $race && $p[1] === $positional) {
                return $p;
            }
        }
        throw new \InvalidArgumentException("Pozice {$race} / {$positional} v katalogu není");
    }

    /** Kategorie skillu z katalogu (General, Agility, …); první písmeno = kód přístupu (G, A, S, P, M). */
    private static function kategorie(SkillName $skill): string
    {
        foreach (Catalog::SKILLS as [$jmeno, $kategorie]) {
            if ($jmeno === $skill->value) {
                return $kategorie;
            }
        }
        throw new \InvalidArgumentException("Skill {$skill->value} v katalogu není — dokoupený skill musí mít kategorii");
    }
}
