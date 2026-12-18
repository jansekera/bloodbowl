# CLAUDE.md — Blood Bowl (dva enginy, AI, webová hra)

## Než řekneš „hotovo“

```bash
make check          # formát PHP + ESLint · PHPStan + PHPUnit · tsc + vitest · C++ bb_tests (+ přestaví mcts_cli a bb_engine_py) · 6 her greedy
```
Musí skončit **„== check: vše zelené“** (~14 min, z toho C++ `bb_tests` ~10 min jedním procesem — změřeno 8. 12. po P346). Delší `make check-all` (+ Python testy a e2e v prohlížeči) před dávkou commitů a jednou denně. Jednotlivě `make check-lint`, `check-php`, `check-front`, `check-cpp`, `check-smoke`.
Po zelené: **commit + push bez ptaní**.
Na novém klonu: `make install-hooks` (pre-commit: formát + PHPStan + ESLint změněných souborů, R29).

## Pravidelně — spouští se RUČNĚ (uživatel 01.10.: „naplánování neřeš — mělo by se spustit např. každé pondělí, pak spustíme ručně“)

⭐ **Týdenní a měsíční kontroly jsou od 19.12.2026 v SOBOTU** (uživatel 18.12.: „přesuň páteční kontroly na sobotu od teď do budoucna“ — ať jsou na ně tokeny). Citace „pátek“ v řádcích níž jsou původní slova uživatele; platí sobota.

| kdy | co |
|---|---|
| před každým commitem | `make check` |
| po dávce oprav (~5–10 commitů) | `/code-review` + `/simplify` (nebo `bb-review-lead` s recenzenty podle technologií); refaktor ⇒ stejné zápasy se stejným semínkem před/po; pravidlová oprava ⇒ řádek „převést do druhého enginu“ |
| **každou sobotu** (uživatel 7.11.: „přesuň pondělní bezpečnostní kontroly taky na pátek“) | `php composer.phar audit` + `npm audit --omit=dev` · gitleaks (`gitleaks git .` celá historie) + Semgrep (`semgrep --config p/default --metrics=off src public frontend/src config.php`) — oba napřed na sondě s vloženou vadou (pozitivní kontrola); nástroje nejsou v repu (gitleaks binárka z GitHub release s kontrolou SHA-256, Semgrep `pip install --target`) |
| **každou sobotu** (uživatel 2.11.: „změň na pátek“; 3.12.: „u pravidel nečekám větší průšvihy“ ⇒ jen při změně) | **audit parity PHP × C++** (`evidence/fable_brief_rules_parity_20260821.md`) — **jen když za týden přibyl commit `PRAVIDLA`** (`git log --since=<poslední audit> --grep=PRAVIDLA`); bez nich zapsat „bez změn pravidel, přeskočeno“; měsíčně ho projde obšírná kontrola za změny měsíce |
| **každou sobotu** (uživatel 3.12.: „2 ano“) | **`make check-all`** = `make check` + Python testy + **e2e** (`check-e2e`: PHP server + `e2e_human_vs_ai_smoke.mjs`) — vytíží stroj, ne během A/B běhů ani před schůzkou |
| **každou sobotu** (uživatel 5.12.: „spouštět se bude pravidelně a doplňovat a dotahovat, ať se dorovná“) | **PHPStan bez baseline** (8.12.: 1314 → 0, uživatel „oprav i starou baseline“; „proč něco dáváš do suppress a ne opravíš?“): nový nález pravidla nebo nástroje se **opravuje**, do baseline / `--suppress-all` nejde (PHPStan max + převzatá pravidla v `tests/PHPStan/Rules`, ESLint strictTypeChecked); pokrytí PHP (pcov) nesmí klesnout (5.12.: 84,4 % ř.) · **dávka z plánu testů a pravidel** (uživatel 5.12.: „doplň to do každotýdenního testování, ať postupně dospouštíme a dořešíme všechny testy“): každý pátek zapnout další pravidla R* a dopsat další testy T* z `evidence/pravidla_a_postupy_20261205.md` v navrženém pořadí (první: C++ varování R10 — změřit, zapnout se seznamem starých, pak ubírat); co přibylo a co zbývá, zapsat do knihy (P343) — dokud není plán celý hotový |
| **první sobota v měsíci** (R14, 8.12.) | **`make check-cov`** — pokrytí C++ testy (gcov/gcovr, `engine/build-cov`); řádky nesmí klesnout pod `evidence/cpp_coverage_baseline.txt` (8.12.: 92,8 %) |
| **první sobota v měsíci** (uživatel 8.12.: „do měsíčních kontrol přidej kontrolu zpomalení“) | **`make check-speed`** — časy C++ testů proti `evidence/test_times_baseline.txt` (test > 2 s o víc než 20 %, sada o víc než 10 % ⇒ profilem najít příčinu) + hlídač **„počítá místo čtení“** (`OffTurnSearch.*`: hledání cesty za stranu, která není na tahu = nejhorší odpověď se hledá, má se číst; běží i denně v `make check`) a výpis jeho pojmenovaných výjimek — každá s důvodem v knize |
| **první sobota v měsíci** (uživatel 3.12.: „2 ano“ — týdně levné, obšírné měsíčně) | **obšírná kontrola**: review změn za měsíc týmem `bb-review-lead` (recenzenti podle technologií v `.claude/agents/bb-*-reviewer.md`), mutační testy na změněných modulech (`make check-mutation`, MSI nesmí klesnout pod `evidence/php_msi_baseline.txt`), security review webu, srovnání s převzatými zásadami, úklid nepoužívaných bitů funkcí a knihy úkolů; po velké změně (nová vrstva, velký refaktor) hned, nečekat na měsíc |
| v noci, volná kapacita | mutační testy (po P104) |
| měsíčně / větší změna webu | security review (jako P98), aktualizace závislostí |
| ⛔ ne pravidelně | měření síly AI jako „regresní test“ — jen párově na konkrétní otázku |

## Zásady (převzato z praxe, uživatel 01.10.)

- **DRY, KISS, SSOT, SoC.** Jedno pravidlo na jednom místě; když ho opravuješ na třech místech, je to nález.
- **Žádné fallbacky kvůli zpětné kompatibilitě.** Starý kód po dokončení náhrady hned pryč, i s jeho testy.
- **Postupně, úkol po úkolu** — žádný úkol nepřeskakovat, hotový hned zapsat do knihy.
- Před opravou vady hledat **příčinu**, ne obcházet následek.
- **Testy:**
  - test hlídá **požadavek**, ne tvar implementace — test psaný na míru kódu je zelený i u rozbité funkce;
  - **autor testu a jeho reviewer = oddělené průchody**, nikdy neschvalovat vlastní test v témže kontextu;
  - test číst proti **zadání / řádku pravidel**, ne proti diffu;
  - přednost má **jeden test na místě, kudy prochází všechno** (chokepoint), před stejnými testy pro každý případ;
  - test, který **nemůže spadnout** (always-true assert, chyby jen vypsané), je horší než žádný — viz P100.

## Vrstvy PHP (hlídá `tests/Architecture/LayerDependenciesTest.php`, P102)

Tři převzatá pravidla (Domain Protection, Repository Pattern, No Direct DB Access) přeložená na BB:

| vrstva | smí záviset na | proč |
|---|---|---|
| `Engine/` (pravidla hry) | `DTO`, `Enum`, `ValueObject`, `Engine` | pravidla se testují bez databáze a webu; jsou jádro, ne doplněk |
| `DTO/`, `Entity/`, `ValueObject/`, `Enum/` | jen sebe navzájem (+ `Exception`) | datové typy nevědí o pravidlech ani o úložišti |
| `AI/` | `Engine`, `DTO`, `Enum`, `ValueObject` (+ `Event`) | kouč rozhoduje nad stavem hry, ne nad databází |
| `Controller/` | `Service`, `Repository`, `Exception`, `Enum`, `Http` | HTTP vrstva; pravidla hry jen přes `Service` |
| **databáze (`PDO`, `Database`)** | **jen `Repository/`** (a `Database.php`) | No Direct DB Access |

## Dva enginy — ⛔ most mezi nimi není

| | kde | k čemu |
|---|---|---|
| **C++** | `engine/` | AI: MCTS, makroakce, měření, trénink. `engine/build/mcts_cli`, Python modul `bb_engine_py` |
| **PHP** | `src/`, `tests/` | webová hra pro člověka (`public/`, `frontend/`), vlastní kouči |

- U nálezu se vždy ptej **„ve kterém enginu?“** — oprava v jednom **neopravuje** druhý.
- Každá pravidlová oprava ⇒ v knize úkolů řádek **„převést do druhého enginu“** (audit parity jednou týdně).
- ⛔ `make bb_engine` **nepřestaví** Python modul — cíl je `bb_engine_py`, jinak měření běží na starém kódu
  a výsledek vypadá jako „žádná změna“ (`make check-cpp` ho staví).
- ⛔ PHP: `seed` **neřídí kostky** (`random_int()` ignoruje `mt_srand`) ⇒ A/B napříč běhy PHP není párové.

## Python prostředí

- **`venv` na Pythonu 3.8** (engine se sestavuje jako `bb_engine.cpython-38`): `/usr/local/bin/python3.8 -m venv venv && venv/bin/python -m pip install -r requirements-py38.txt`.
- `venv` **není v gitu** (P118 — dřív byl, z jiného stroje a na Pythonu 3.12, tady se nenačítal). Stará záloha: `venv.py312-jiny-stroj-20261001/`.

## Pravidla hry

- Zdroj pravdy je **`rules_bb2016.txt`** — test pravidla cituje **řádek pravidel**, ne implementaci.
  Testy psané podle kódu v minulosti **kódovaly vadu**.
- **Test napřed, a musí spadnout.** Kostky volit tak, aby **odlišily starou a novou mechaniku** —
  napoprvé prošlo 5 z 8 nových testů i bez opravy (kostky, na kterých se obě mechaniky shodnou).
- ⛔ **„Smí jen X“ není „musí X“.** Omezení v pravidlech nečíst jako povinnost.
- ⛔ **Pravidlová oprava se neměří zlepšením.** Otázka zní *„nerozbilo se to?“*, ne *„hraje AI líp?“*.
  Kouř: `engine/build/mcts_cli --home=greedy --away=greedy --games=6 --home-roster=wood-elf --away-roster=orc`.
- ⭐ **Novou věc v enginu (nový mechanismus, nová volba AI) napřed představit uživateli.** Opravu jasné vady ne.

## Měření

- ⛔⛔ **Nula se nečte bez pozitivní kontroly** — ověř, že měřidlo umí najít jedničku.
- Pohyblivá báze ⇒ jen **párové A/B** (stejné semínko). `mcts_cli --seed=N`: hra *g* má semínko *N+g*.
- Refaktor bez změny chování ⇒ **stejné zápasy se stejným semínkem** před a po.
- Kapacita: laptop 8 jader, noc = den stroje. Noční běh třídit předem, dimenzovat s rezervou.
- Do gitu nepatří artefakty běhů (logy, korpusy, váhy) — jen kód, testy, `evidence/*.md`.

## Kniha úkolů — `evidence/task_queue.md`

- **Jediný platný seznam.** ID (`P98`…) se **nikdy nepřečíslovávají**.
- Mění se jen stav ve sloupci; **přepisuje se jedině oddíl „CO JE TEĎ PRVNÍ“**.
- Co se rozhodlo **nedělat**, se zapisuje taky (s důvodem) — jinak se po roce neodliší „nevyplatilo se“ od „nikoho to nenapadlo“.

## Hodnocení tahu AI (uživatel opakuje dokola, 19.10.2026)

- ⛔⛔⛔ **Počítá se JEN náš aktuální tah × nejhorší odpověď soupeře v jeho příštím tahu.** Víc dopředu ne,
  složitý výpočet ne (*„počítej jen aktuální kolo a pak maximální odpověď oponenta v příštím kole — víc dopředu
  určitě ne a složitý výpočet taky ne“*). Nejhorší odpověď se **čte** (dosah, nejlepší rána), nehledá.
- Co jeden tah neukáže (časová rezerva, „klec nestihne dojít“), řeší **podmínka**, ne delší výpočet.

## Kód

- Komentář u opravy pravidla: **co bylo špatně předtím + řádek pravidel** (`OPRAVENO 16. 9. — tady bylo +1. Pravidla ř. 651–654: …`).
- Vadu opravit, ne schovat (žádné `try { } catch {}` kolem příznaku).
- Ke každé nesrovnalosti hledej **týž princip jinde** — jedna oprava je jeden vzorek.

## Známé mezery (01.10.2026)

- ~~PHPUnit hlásí 3 *PHPUnit Deprecations*~~ — odstraněno 14.10.2026 (`@dataProvider` → atribut `#[DataProvider]`).
- Testy architektury, mutační testy, bezpečnostní brány a CI zatím nejsou — kniha **P98–P116**.
- Lint: `vendor/bin/php-cs-fixer fix` opraví formát PHP; commity jen s formátem patří do `.git-blame-ignore-revs`.
