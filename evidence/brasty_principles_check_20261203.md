# Srovnání BB se zásadami Brasty — 3. 12. 2026

Uživatel 3.12.2026 („4 ano“): projít `~/brasty/architektura-ddd.md` a `~/brasty/docs-testing-k1.md` a sepsat,
které zásady v BB chybí. Součást první měsíční obšírné kontroly (CLAUDE.md, oddíl „Pravidelně“).

Většina obou dokumentů je specifická pro Brasty (Elasticsearch, multi-tenance, K1/WMS napojení, SQLite/PostgreSQL
schémata testů) — do BB nepřenositelné. Níž jen obecné zásady.

## Už převzato a vynucováno

| zásada Brasty | v BB | jak se hlídá |
|---|---|---|
| Domain Protection (doména nezávisí na infrastruktuře) | `Engine/` jen na `DTO`, `Enum`, `ValueObject` | `tests/Architecture/LayerDependenciesTest.php` (P102) |
| No Direct DB Access | `PDO`/`Database` jen v `Repository/` | týž archtest |
| Repository Pattern | `Repository/` | týž archtest (rozhraní vs implementace se nerozlišuje — BB nemá rozhraní repozitářů; viz níž) |
| PHPStan level 8 | `phpstan.neon` level 8 | `make check` |
| DRY / KISS / SSOT / SoC, žádné fallbacky, test hlídá požadavek | CLAUDE.md „Zásady“ | review (`bb-review-lead` a recenzenti podle technologií, 3.12.) |
| orchestrace: plán → celky → kód+testy+doku → review jiným agentem → všechny testy | `.claude/agents/bb-*` | ruční spuštění po dávce / první pátek v měsíci |

## Chybí — kandidáti (rozhodne uživatel)

| # | zásada Brasty | stav v BB | návrh | cena |
|---|---|---|---|---|
| B1 | **Line coverage ≥ 80 %** (quality gate) | v BB se pokrytí **neměří vůbec** — PHP nemá ovladač (`php -m`: ani xdebug, ani pcov), C++ bez gcov/gcovr | už v knize jako **P109** (práh pokrytí) a **P104** (mutační testy Infection/Stryker/Mull) — obojí **ODLOŽENO** od 1.10.; Infection i pokrytí potřebují pcov ⇒ první krok: nainstalovat pcov a změřit PHP pokrytí jednou (bez prahu); C++ gcov jen u měsíční kontroly. ⚠️ Proto ani „mutační testy na změněných modulech“ z měsíční kontroly dnes nejdou automaticky — u klece (N24/N9) se dělaly ručně (mutace kódu + test musí spadnout) | střední |
| B2 | **Velikost a složitost tříd** (LOC třídy ≤ 400, metoda ≤ 60, CCN metody ≤ 10, CRAP ≤ 30, MI ≥ 50) | bez měření; PHP `BlockHandler.php` 2498 ř., `LearningAICoach.php` 1997, `RulesEngine.php` 1662; C++ `macro_actions.cpp` 5461, `one_cage.cpp` 3884 | měřit (phpmetrics / lizard pro C++) a **jen hlásit** v měsíční kontrole; prahy jako v Brasty by dnes padly na desítkách souborů ⇒ ne jako brána | nízká (měření), vysoká (rozdělení) |
| B3 | **Doménové výjimky** („z výjimky poznat, které pravidlo se porušilo“, arch. 4.7 bod 6) | 7 souborů hází obecné `\RuntimeException`/`\Exception` (`Service/MatchService.php:229` „Match has no game state“, `AuthService`, `GreedyAICoach`, `LearningAICoach`, `Container`, `Twig/AssetUrl`, `Engine/FixedDiceRoller`) | v `Service/` a `Engine/` nahradit pojmenovanými výjimkami; `Container`/`Twig` nechat | nízká |
| B4 | **Archtest „rozhraní repozitáře v doméně“** | BB nemá rozhraní repozitářů — `Service` závisí přímo na třídách `Repository` | **nedělat**: BB nemá druhou implementaci úložiště ani testy s náhradou DB; rozhraní by byla jen obřad (KISS) | — |
| B5 | **Smoke test domény** („nejsložitější pravidlo jde otestovat přes `new` a pár VO“) | C++ testy pravidel ano (bb_tests); PHP `Engine/` testy přes `GameState` — splněno | nic | — |
| B6 | Custom PHPStan pravidla (explicitní `=== true`, typované konstanty, CQRS) | nepřevzato | **nedělat** krom typovaných konstant: první dvě jsou styl, CQRS v BB není | — |
| B7 | Test „za rok, v jiné časové zóně“ (arch. 4.7 bod 3) | `src/Engine` bez `time()`/`DateTime` (grep 3.12.) — splněno | nic | — |

## Doporučení

B1 (jednorázově změřit pokrytí PHP) a B2 (měřit a hlásit velikost/složitost v měsíční kontrole) — levné a dají
číslo, které dnes chybí. B3 drobnost k opravě. B4 a B6 zapsat jako „nedělat“ s důvodem.
