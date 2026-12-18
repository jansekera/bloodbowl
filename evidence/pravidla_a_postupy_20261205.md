# Pravidla a postupy — co přidat (návrh 5. 12. 2026)

Uživatel 5.12.: *„obsáhnout co nejvíce pravidel a principů — nejen těch, co jsou v převzatých zásadách“*; *„zapiš a naplánuj vše dnes, spusť jen první základ“*.
Kniha: P337–P343. Pravidlo pro všechno níž: **zapnout hned, staré nálezy do baseline, baseline jen ubývá** (jako PHPStan).

## Co v BB už běží (nezdvojovat)

| oblast | nástroj / pravidlo |
|---|---|
| PHP typy | PHPStan **max** + baseline (5.12.), 3 vlastní pravidla (výslovné porovnání, zákaz `!`, typované konstanty) |
| PHP styl | php-cs-fixer `@PER-CS`; `declare(strict_types=1)` ve všech souborech `src/` (0 chybí) |
| architektura | `tests/Architecture/LayerDependenciesTest.php` (Engine jen na DTO/Enum/VO, DB jen v Repository) |
| pokrytí | pcov — PHP řádky 84,4 % (5.12., zatím bez brány) |
| TS | `tsc --strict`, eslint `recommended` (bez typové kontroly), vitest |
| bezpečnost | composer/npm audit, gitleaks, Semgrep (sobota) |
| pravidla hry | parita PHP × C++ (při commitu PRAVIDLA), testy pravidel v obou enginech |
| proces | test napřed (musí spadnout), pozitivní kontrola, review jiným agentem, `make check` před commitem, `make check-all` v sobotu |

## Chybí — návrh podle oblasti

Pořadí ⭐ = levné a hned užitečné, ◐ = střední, ○ = větší krok.

### PHP
| # | pravidlo / nástroj | co hlídá | cena |
|---|---|---|---|
| R1 ⭐ | `phpstan/phpstan-strict-rules` | zakázané `==`, `empty()`, dynamické volání, nepřesné porovnání v `in_array` (bez `true`), proměnné mimo rozsah | nízká (baseline) |
| R2 ⭐ | `phpstan/phpstan-deprecation-rules` + `phpstan/phpstan-phpunit` | volání zastaralého API; správné asserty v testech | nízká |
| R3 ⭐ | PHPStan `checkUninitializedProperties`, `checkFunctionNameCase` (jako v praxi), `reportUnmatchedIgnoredErrors` | neinicializované vlastnosti; baseline, která už nesedí, spadne ⇒ vynucuje ubývání | nízká |
| R4 ◐ | `shipmonk/phpstan-rules` (výběr) | vynucené `match` místo `switch`, zákaz `mixed` v rozhraní, nevyužité `@throws`, zachycení `Throwable` | střední |
| R5 ◐ | Rector (sada PHP 8.3, dead code, type declarations) jen jako **kontrola** (`--dry-run`) | mrtvý kód, chybějící typy, readonly kde jde | střední |
| R6 ◐ | PHPMD (jako v praxi) — naming, unused, cyclomatic | nepoužité proměnné/parametry, příliš dlouhé jméno | nízká |
| R7 ◐ | `composer-unused` + `composer-require-checker` | závislosti nepoužité / použité bez zápisu v composer.json | nízká |
| R8 ○ | Deptrac (vrstvy jako v praxi) místo / vedle archtestu | závislosti vrstev deklarativně, i Service → Repository přes rozhraní (B4) | střední |
| R9 ◐ | php-cs-fixer `@PER-CS` + `@PHP83Migration` + `strict_comparison`, `final_class`, `void_return` | styl + jazykové prvky 8.3 | nízká |

### C++ engine (dnes bez varovných přepínačů — největší mezera)
| # | pravidlo / nástroj | co hlídá | cena |
|---|---|---|---|
| R10 ⭐ | `-Wall -Wextra -Wpedantic -Wshadow -Wconversion` (+ `-Werror` až po vyčištění; staré jako seznam) | stínění, ztrátové převody, nepoužité proměnné | střední (počet varování neznámý — změřit) |
| R11 ⭐ | **ASan + UBSan** build pro `bb_tests` (měsíčně / sobota) | přetečení, use-after-free, nedefinované chování | nízká |
| R12 ◐ | clang-tidy (`bugprone-*`, `performance-*`, `modernize-*`, `readability-function-cognitive-complexity`) | typové chyby, kopie, složitost (souvisí s B2) | střední |
| R13 ◐ | cppcheck | druhý nezávislý statický rozbor | nízká |
| R14 ◐ | gcov/gcovr pokrytí C++ (P338) | pokrytí enginu | nízká |
| R15 ○ | Mull — mutační testy C++ (P339) | testy pravidel opravdu padají | vyšší |
| R16 ○ | fuzzing (libFuzzer) `ActionResolver` / dekódování akcí | pád enginu na nečekaném vstupu | střední |
| R17 ◐ | clang-format | jednotný formát | nízká |

### Frontend (TS)
| # | pravidlo | co hlídá | cena |
|---|---|---|---|
| R18 ⭐ | eslint `strictTypeChecked` + `stylisticTypeChecked` | `any`, neošetřené promisy, zbytečné podmínky | nízká (baseline) |
| R19 ⭐ | tsconfig `noUncheckedIndexedAccess`, `exactOptionalPropertyTypes`, `noImplicitOverride` | přístup mimo pole, nedefinované vlastnosti | střední |
| R20 ◐ | vitest coverage (v8) + brána | pokrytí UI | nízká |
| R21 ○ | Stryker — mutační testy TS | | střední |

### Python (210 skriptů v kořeni — měření a trénink, bez kontroly)
| # | pravidlo | co hlídá | cena |
|---|---|---|---|
| R22 ⭐ | ruff (pyflakes, bugbear, isort) | nepoužité, chybné, mrtvé | nízká |
| R23 ◐ | mypy (napřed jen moduly měření) | typy ve výpočtech A/B | střední |

### Testy a pravidla hry
| # | postup | co hlídá | cena |
|---|---|---|---|
| R24 ⭐ | **invarianty jako vlastnostní testy** (property-based: náhodné stavy → po každé akci platí: hráčů ≤ 11 na hřišti, míč právě u jednoho / na zemi, TZ, kostky v mezích) | vady, které konkrétní test nepostaví | střední |
| R25 ◐ | **diferenciální test PHP × C++** na náhodných stavech (stejné kostky ⇒ stejný výsledek) | parita automaticky místo ručního auditu | střední |
| R26 ◐ | zlatá přehrávání (determinismus: seed ⇒ stejná partie) jako regresní test | nechtěná změna chování AI | nízká |
| R27 ◐ | benchmark výkonu (hry/s, čas tahu) s mezí v `check-all` | výkonová regrese | nízká |
| R28 ⭐ | test = **pozitivní kontrola zapsaná v testu** (mutace, která ho shodí, v komentáři) — dnes postup, ne pravidlo | testy, co nemůžou spadnout (H3, M20/M21) | nízká |

### Proces a repozitář
| # | postup | co hlídá | cena |
|---|---|---|---|
| R29 ⭐ | **git pre-commit hook** (rychlé: cs-fixer, phpstan na změněné, eslint, gitleaks na staged) jako v praxi `install-hooks` | chyba se nedostane do commitu | nízká |
| R30 ◐ | ADR (rozhodnutí architektury) v `docs/adr/` | proč je co takhle — dnes rozházené v knize a paměti | nízká |
| R31 ◐ | pravidlo commitů (typ: PRAVIDLA / AI / WEB / MĚŘENÍ / ÚKLID) vynucené hookem | dohledatelnost (parita už podle `PRAVIDLA` grepuje) | nízká |
| R32 ○ | CI (GitHub Actions) se stejným `make check` | kontrola nezávislá na stroji | střední |
| R33 ◐ | SBOM + kontrola licencí závislostí | | nízká |

### Bezpečnost webu (navazuje na P330)
| # | pravidlo | cena |
|---|---|---|
| R34 ⭐ | hlavičky: CSP, `X-Content-Type-Options`, `Referrer-Policy`, `frame-ancestors` + test hlaviček | nízká |
| R35 ◐ | kontrolní seznam OWASP ASVS úroveň 1 v měsíční kontrole | nízká |
| R36 ◐ | omezení pokusů o přihlášení (rate limit) | nízká |

### Principy návrhu — jak je hlídat strojem
| princip | čím |
|---|---|
| SRP / malé třídy | B2 prahy (P340), clang-tidy složitost |
| DRY | `phpcpd` / jscpd (duplicitní bloky — „Claw na 3 místech“ by chytil) — **R37 ⭐** |
| SSOT | archtest „konstanta pravidla jen na jednom místě“ (např. bonusy zbroje) — R38 ◐ |
| fail-fast | B3 pojmenované výjimky, PHPStan `@throws` kontrola |
| neměnnost VO | PHPStan / Rector `readonly` u `ValueObject` — archtest R39 ⭐ |
| žádná magická čísla | `phpmnd` (PHP Magic Number Detector) — R40 ◐ (v pravidlech hry hodně čísel z knihy ⇒ jen pojmenovat) |
| Demeter, YAGNI, KISS | review (měsíčně), ne strojem |

## Navržené pořadí

1. **hned po základu (levné):** R1–R3, R18, R22, R29, R37, R39, R34 — každé zapnout s baseline
2. **C++ mezera:** R10 (napřed změřit počet varování), R11 ASan/UBSan, R14 gcov
3. **testy:** P339 Infection, R24 vlastnostní invarianty, R25 diferenciální parita, R26 zlatá přehrávání
4. **velké kroky:** P340 B2 přepracování, R8 Deptrac + B4, R12 clang-tidy, R15/R21 mutace C++/TS
5. **průběžně (sobota):** baseline každého nástroje jen ubývá; počty do knihy

---

# Testy — co přidat (změřeno 5. 12. 2026)

Uživatel 5.12.: *„jde mi teď o to navrhnout a sepsat a rozšířit testy a pravidla — pak je postupně plnit“*.
Čísla z pcov (`make check` 5.12., clover) a grepu `SkillName::X` v testech. **T = test**, plní se postupně, stav v knize (P338).

## Kde testy chybí — podle dat

### T1 ⭐ HTTP vrstva PHP — pokrytí 0 %
`MatchApiController` (130 ř.), `TeamApiController` (126), `TeamPageController` (95), `PageController` (48), `MatchPageController` (41).
Testy: každý endpoint — úspěch, chybný vstup (400), nepřihlášený (401/přesměrování), **cizí zápas / cizí tým (403 — IDOR)**, neexistující id (404), CSRF u POST. Jeden společný pomocník „pošli požadavek do aplikace bez serveru“.

### T2 ⭐ služby a AI s nízkým pokrytím
| soubor | pokrytí | chybí ř. | co testovat |
|---|---|---|---|
| `Service/MatchService.php` | 54,5 % | 115 | založení, tah, konec zápasu, „Match has no game state“ |
| `Service/TeamService.php` | 65,0 % | 57 | najímání, rozpočet, limity soupisky |
| `AI/RandomAICoach.php` | 57,4 % | 63 | vrací jen platné akce (vlastnostní test) |
| `AI/GreedyAICoach.php` | 69,5 % | 127 | volba na sestavených situacích |
| `Engine/Action/SetupHandler.php` | 74,4 % | 31 | neplatná rozestavení (LOS 3, křídla ≤ 2, 11 hráčů) — řádky pravidel |
| `Repository/MatchEventRepository.php` | 40,4 % | 28 | zápis/čtení událostí (testovací DB) |
| `DTO/PendingApothecaryDTO.php` | 27,0 % | 27 | serializace tam a zpět |
| `Engine/RulesEngine.php` | 78,5 % | 172 | nepokryté větve podle řádků pravidel |

### T3 ⭐ dovednosti bez testu
- **PHP:** `NurglesRot`, `WeepingDagger` — žádný test nezmíní.
- **C++:** `DivingTackle`, `DumpOff`, `Animosity`, `NurglesRot`, `Titchy`, `Stakes` — v `engine/tests` bez `SkillName::X` (Titchy/Stakes jen jako text).
- **C++ neimplementováno:** `Leader` (audit L7, 29.8.), `PassBlock` (parita 10.8.: „v enginu není vůbec“; žádná soupiska ho nemá) — známé, latentní; test „dovednost bez implementace = seznam výjimek“ (T4), aby nový skill bez kódu neprošel tiše.

### T4 ⭐ úplnost — test nad výčty (chokepoint)
- **každá hodnota `SkillName` má aspoň jeden test v obou enginech** nebo je na seznamu výjimek s důvodem (dnes výjimky: výš) — jeden test místo kontroly ručně;
- **každá hodnota `ActionType` / události** má obsluhu v obou enginech (parita výčtů PHP × C++ — 5.12. dovednosti shodné: 78 = 78, C++ navíc jen zarážka `SKILL_COUNT`; test to má hlídat trvale);
- **každý test pravidla cituje řádek `rules_bb2016.txt`** (`check_rules_citations.py` existuje — udělat z něj bránu).

### T5 ◐ frontend bez testů
`ApothecaryModal`, `DugoutPanel`, `GameLog`, `PhaseBanner`, `PlayerCard`, `ReservesPanel`, `Tooltip`, `PitchRenderer` (canvas — jen geometrie/hit-test), `DemoState`. Hlavně **escapování** u všeho, co vypisuje jména (týž princip jako XSS 3.12.).

### T6 ◐ e2e toky (H2 z review)
Blok s volbou kostky, přehoz, Apothecary, kickoff, TD a nový výkop, poločas, konec zápasu, odpojení a návrat. Dnes jen `e2e_human_vs_ai_smoke.mjs`.

## Nové druhy testů

### T7 ⭐ vlastnostní testy invariantů (oba enginy)
Náhodný platný stav + náhodná platná akce ⇒ po vyhodnocení vždy platí:
1. na hřišti ≤ 11 hráčů týmu, dva hráči nikdy na jednom poli;
2. míč právě jednou: u jednoho stojícího hráče, nebo na poli, nebo mimo hru při výkopu;
3. nosič míče stojí (ležící / omráčený míč nedrží);
4. přehozy, Apothecary, kola ≥ 0 a nerostou mimo pravidla;
5. vyřazený / zraněný hráč není na hřišti;
6. po turnoveru hraje soupeř; čítač tahů roste jen o 1;
7. MA zbytek ≥ −2 (GFI), akce Blitz/Pass/Handoff/Foul nejvýš jednou za tah;
8. skóre roste jen při TD a jen o 1.
C++ přes gtest + vlastní generátor; PHP přes `DataProvider` se seedem (PHP `random_int` seed neřídí ⇒ vlastní kostky `FixedDiceRoller`).

### T8 ◐ diferenciální parita PHP × C++
Stejný stav + stejné kostky ⇒ stejný výsledný stav (JSON). Korpus situací z testů pravidel + náhodné. Nahradí ruční sobotní audit parity nálezem s konkrétním vstupem.

### T9 ◐ zlatá přehrávání
`mcts_cli --seed=N` 6 her ⇒ uložený otisk (hash událostí). Změna otisku = změna chování AI — u refaktoru (B2!) musí zůstat stejný. **Nutné před P340.**

### T10 ◐ měřicí skripty Pythonu — test se známou odpovědí
Každý skript, ze kterého se dělá verdikt (`cage_fail.py`, `polocasy.py`, `drives.py`, `n24_mech.py`, gate skript): malý ručně sestavený vstup se známým výsledkem (pozitivní kontrola) — H4 z review (dvojí započtení) by chytil.

### T11 ◐ bezpečnostní testy
Hlavičky (CSP…), session cookie příznaky, CSRF na každém POST, IDOR (T1), escapování v každé šabloně a UI komponentě, limit pokusů o přihlášení.

### T12 ○ výkon
Hry/s a čas tahu MCTS s mezí (−20 % = spadne) v `check-all`.

## Pravidla pro samotné testy (kvalita)

| # | pravidlo | jak vynutit | cena |
|---|---|---|---|
| R41 ⭐ | test bez assertu, s výstupem nebo varováním = chyba | `phpunit.xml`: `failOnRisky`, `failOnWarning`, `failOnDeprecation`, `beStrictAboutOutputDuringTests`, `beStrictAboutTestsThatDoNotTestAnything` (dnes nic z toho) | nízká |
| R42 ⭐ | pořadí testů náhodné (skrytá závislost testů) | PHPUnit `executionOrder="random"`, gtest `--gtest_shuffle` v `check-all` | nízká |
| R43 ◐ | `#[CoversClass]` u každého testu — pokrytí se počítá jen tomu, co test opravdu hlídá | `requireCoverageMetadata` | střední |
| R44 ◐ | každá oprava vady = regresní test se jménem vady (P/M/H číslo) | review + grep v knize | nízká |
| R45 ◐ | test pravidla: kostky odliší starou a novou mechaniku (CLAUDE.md) — v testu komentář „stará mechanika by dala X“ | review | nízká |
| R46 ◐ | MSI z Infection nesmí klesnout (po P339) | brána v `check-all` | nízká |

## Další pravidla (doplněk k R1–R40)

| # | pravidlo | cena |
|---|---|---|
| R47 ⭐ | **parita výčtů PHP × C++** (dovednosti, akce, stavy hráče) — test porovná názvy | nízká |
| R48 ◐ | konstanty pravidel (bonusy zbroje, prahy) jen v jednom souboru na engine — archtest „číslo X v `Engine/` jen v `Rules*`“ (SSOT) | střední |
| R49 ◐ | `Engine/` bez `static` stavu a bez `random_int` mimo `DiceRoller` (determinismus, testovatelnost) | nízká |
| R50 ◐ | C++: žádné `std::getenv` mimo diagnostiku (`BB_CAGE_DEBUG`) a jedno místo čtení — skrytý vstup do AI | nízká |
| R51 ◐ | žádné `TODO`/`FIXME` bez čísla úkolu z knihy | nízká |
| R52 ◐ | `*.bak_*` mimo strom (dnes desítky v `engine/src`) — přesun do `Zalohy/` místo repa, kontrola v `check` (NIC NEMAZAT — jen přesunout) | nízká |

## R10 — změřeno 5. 12. 2026 (první část)

Zvláštní build (`-Wall -Wextra -Wpedantic -Wshadow -Wconversion`, Release, `bb_engine bb_tests mcts_cli`, 2,5 min): **203 různých varování** (gtest sám 0).
- podle místa: **src + include 86**, testy 117; nejvíc `src/feature_extractor.cpp` 55 (převody), `tests/test_block_handler.cpp` 21
- podle druhu: `-Wconversion` 104, `unused-but-set-variable` 27, `dangling-else` 22 (vše v testech — `EXPECT` v `if` bez závorek), `unused-variable` 18, `unused-parameter` 18, `narrowing` 6, `unused-function` 4, `shadow` 3, `parentheses` 1
- v produkčním kódu prohlédnuto: `position.h:26` `isInWideZone` — závorky chybí, ale logika správná (`&&` váže silněji) ⇒ jen doplnit; `block_handler.cpp:1139` `attOldPos` nastavená a nepoužitá (mrtvá); `game_simulator.cpp:115` `placeTeam` nepoužitá funkce; `cage_advance.cpp:108/1758` `my`, `macro_actions.cpp:2662` `ezX`/`dx` nepoužité; 3× stínění (`plan`, `adj`, `opp`); `mcts.cpp:277` nepoužité parametry
- ⇒ **počet je malý — místo baseline navrhuji vyčistit vše a zapnout přepínače natrvalo s `-Werror`** (druhá část: po souborech, `make check` + zlaté přehrávání T9 kvůli převodům v `feature_extractor`)

## R10 — druhá část 6. 12. 2026: zdroj enginu čistý, `-Werror` zapnuto

- **src + include + `mcts_cli` + `bb_engine_py`: 0 varování**, v `CMakeLists.txt` `BB_WARNINGS` + `-Werror` na `bb_engine`, `mcts_cli`, `bb_engine_py` (pozitivní kontrola: sonda s nepoužitou proměnnou překlad zastaví).
- Co se změnilo (chování beze změny): převody int→float explicitně `static_cast<float>` (táž hodnota; celočíselná dělení ponechána, kde byla); závorky v `isInWideZone`; pryč mrtvé `attOldPos`, `placeTeam`, `my` ×2, `ezX`/`dx`, `deepestOppX`; nepoužité parametry `MCTSSearch::backpropagate` odstraněny; stínění přejmenováno (`candPlan`, `adjOpp`, `mac` v `bb_module.cpp` — ten první měření nekrylo).
- Ověření: greedy 3×20 her (semínka 1–3) před/po **shodné**; 8 her macro-MCTS přes `diag_replay … collect` (TV1500 orc + wood-elf, SEED_BASE 20261206, zmrazené 125eed7d × nové) **8/8 bitově shodných** (měřidlo rozdíl umí: každá hra má jiný otisk; v ab21 se při změně enginu hry rozešly).
- **Testy: 117 → 0 varování**, `BB_WARNINGS` + `-Werror` i na `bb_tests`. Co se při tom našlo a opravilo:
  - prázdný RAII `ProneArmOn` (zbytek vypínače M13 odebraného 02.09.) ve 12 testech — pryč (žádné fallbacky);
  - **`placePlayer(…, TeamSide side, …)` ve 14 souborech stranu tiše ignoroval** (strana se bere z id) — test, který omylem pošle hráče 12 jako HOME, by testoval něco jiného, než píše; teď `EXPECT_EQ(p.teamSide, side)`; ⚠️ 16 kopií téhož pomocníka = nález DRY ⇒ společný `tests/test_support.h` (kniha P344);
  - nepoužité `result` (22×), `gs`, `action`, funkce `actionIsAvailable` ×2, `plannerConfig`, parametr `cageConfig(enable)`;
  - 22× `if (…) EXPECT_…;` bez závorek (`dangling-else` — makra gtest mají vlastní `else`) ⇒ závorky;
  - převody `int` → `int8_t`/`float` explicitně.
- ⇒ **R10 hotovo.** Nové varování = rozbitý build (gcc/clang novější verze může přidat nová — opravit, ne vypnout).

## R11 — ✅ zavedeno 7. 12. 2026

- `engine/CMakeLists.txt`: `option(BB_SANITIZE … OFF)`; zapnutý přidá `-fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer` na `bb_engine` (PUBLIC ⇒ i `bb_tests`). Běžný build beze změny.
- `make check-asan`: konfigurace `engine/build-asan` (Debug, bez Python modulu), build `bb_tests`, běh s `ASAN_OPTIONS=detect_leaks=1:abort_on_error=1`. Mimo `make check` — vytíží stroj, ručně v pátek / měsíčně.
- ✅ Pozitivní kontrola 7. 12.: sonda `scratchpad/r11/probe.cpp` (čtení za konec pole, přetečení `int`) — obojí chyceno; `ldd bb_tests` ukazuje libasan + libubsan.
- **Nálezy 7. 12. (3 skutečné vady):**
  1. UBSan: `1 << (roll+1)` v `int` přeteče při stropu 30 polí — `test_kickoff_handler.cpp`, `test_bomb_handler.cpp` ⇒ maska bez znaménka.
  2. ASan heap-use-after-free: `find()` v `test_bomb_ttm_macros.cpp` vracel ukazatel do dočasného vektoru ⇒ `std::optional<Macro>` (kopie). Týž princip: `najdi`/`passEvent`/`firstEvent` v `test_coach_choice`, `test_pass_handler`, `test_move_handler` dostaly smazané přetížení pro `&&` (překlad dočasný vektor odmítne — ověřeno sondou).
  3. **ASan stack-buffer-overflow v enginu** (`pathfinder.cpp:194`, `key[gridIdx(-1,-1)]`): otevřená smyčka `replayToNode` v makro-MCTS přehrávala makro hráče, kterého větev mezitím srazila z hřiště ⇒ hledání cesty startovalo z (-1,-1) a psalo mimo pole na zásobníku — i v běžných měřicích bězích, tiše. Oprava: `greedyExpandMacro` vrací prázdno pro hráče mimo hřiště; test `MacroActions.MacroOfAPlayerOffThePitchDoesNothing` (pod ASan bez opravy padá).
- Spouštět ručně v sobotu / měsíčně: `make check-asan` ≈ 62 min i s přestavbou (7. 12.: `-O1 -g` a 6 gtest shardů paralelně, logy `engine/build-asan/shard_N.log`; s `-O0` v jednom procesu by běžel přes 10 h — běžná sada trvá 34 min, viz P346). Detekce padlého shardu ověřena sondou (smyčka s jedním neúspěšným procesem ⇒ „NÁLEZ“, exit 1).
