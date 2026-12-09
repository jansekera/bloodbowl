# Pravidla a kontroly — zobecnění (9. 12. 2026)

Co všechno se v projektu hlídá, **proč** a **čím**. Každý oddíl má: obecný princip → jak se pozná porušení →
čím se to hlídá (stroj, test, člověk) → co dělat s nálezem. Podrobný seznam jednotlivých nástrojů (R1–R52, T1–T12)
je v `evidence/pravidla_a_postupy_20261205.md`; tady je jejich společný smysl.

**Jeden cíl za vším:** program hraje podle pravidel Blood Bowlu a když ne, **pozná to stroj dřív než člověk**.

---

## 1. Zdroj pravdy

| princip | v praxi |
|---|---|
| Pravda o hře je jen v `rules_bb2016.txt` | test i komentář u opravy cituje **řádek pravidel**, ne kód |
| Cizí text o pravidlech je podezřelý | web bývá edice 2020; text od AI se ověřuje větu po větě (9. 12.: „+2 ST = −2 ST“ neplatí) |
| „Smí jen X“ není „musí X“ | omezení v pravidlech nečíst jako povinnost (Ball & Chain smí jen pohyb, ale aktivovat se nemusí) |
| Pravidlová oprava se neměří zlepšením AI | otázka zní „nerozbilo se něco?“, ne „hraje AI líp?“ |

**Porušení se pozná:** test cituje kód místo pravidla; tvrzení „v pravidlech je…“ bez čísla řádku.

## 2. Dva enginy

| princip | v praxi |
|---|---|
| PHP (webová hra) a C++ (AI, měření) jsou dvě implementace téhož | oprava v jednom **neopravuje** druhý — u každého nálezu otázka „ve kterém enginu?“ |
| Každá pravidlová oprava v obou, nebo řádek v knize | commit se značkou `PRAVIDLA`; páteční audit parity, když takový commit za týden přibyl |
| Co se odstraní, odstraní se v obou | `turnoverPending` (9. 12.) zmizel z PHP, C++, frontendu i diagnostik naráz |
| Python modul se staví zvlášť | `make bb_engine` nepřestaví `bb_engine_py` ⇒ měření by běželo na starém kódu |

## 3. Kód

| princip | jak se pozná porušení | čím se hlídá |
|---|---|---|
| **Jedno pravidlo na jednom místě** (DRY, SSOT) | totéž opravuješ na třech místech | jscpd (0 duplicit), review; příklady 9. 12.: `bodnout()`, `utocnikDohral()` místo pěti kopií |
| **Nic navíc** (KISS, mrtvý kód pryč) | mutant přežije, protože na kódu nic nezávisí; pole se jen zapisuje | mutační testy, Rector/PHPMD (návrh), review |
| **Žádné fallbacky pro starý stav** | `?? starý_způsob`, větev „kdyby náhodou“ | review; starý kód po náhradě hned pryč i s testy |
| **Příčina, ne následek** | `try {} catch {}` kolem příznaku, výjimka pro jeden případ | review; „vadu opravit, ne schovat“ |
| **Týž princip jinde** | oprava jednoho místa, stejná chyba vedle zůstane | po každé opravě grep po stejném vzoru |
| **Vrstvy** | Engine sahá na databázi, Controller na pravidla | `tests/Architecture/LayerDependenciesTest.php` |
| **Typy a přísnost** | `mixed`, `==`, implicitní bool | PHPStan max **bez baseline** + vlastní pravidla, ESLint strictTypeChecked, C++ `-Werror` |
| **Komentář u opravy** | „opraveno“ bez důvodu | formát: co bylo špatně předtím + řádek pravidel |

## 4. Testy

| princip | proč | příklad |
|---|---|---|
| **Test hlídá požadavek, ne tvar kódu** | test psaný podle kódu je zelený i u rozbité funkce — dokonce vadu „potvrdí“ | Dump-Off: starý test kódoval vadu |
| **Test napřed, a musí spadnout** | test, který prošel i bez opravy, nic nedokazuje | — |
| **Kostky odliší starou a novou mechaniku** | na kostkách, kde se obě shodnou, projde obojí (5 z 8 testů napoprvé) | hranice brnění: 8 proti AV8 / AV7 |
| **Pozitivní kontrola** | jediný důkaz, že test umí spadnout: vadu ručně vrátit, test musí zčervenat | 9. 12. každý nový test proti svému mutantovi |
| **Chokepoint** | jeden test na místě, kudy prochází všechno, je lepší než stejné testy pro každý případ | `BlokUzavreAktivaciTest` — šest situací jedním testem s poskytovatelem dat |
| **Autor ≠ recenzent** | vlastní test v témže kontextu neschvalovat | review oddělený průchod |
| **Test, který nemůže spadnout, je horší než žádný** | dává falešnou jistotu | always-true assert, chyby jen vypsané (P100) |
| **Testy musí měřit i kvalitu testů** | pokrytí neřekne, jestli test výsledek kontroluje | mutační testy, MSI ≥ 83 % |

## 5. Kontroly strojem — co a kdy

| kdy | co | co hlídá |
|---|---|---|
| **před každým commitem** | `make check` (~10-12 min): formát PHP, ESLint, ruff, jscpd, PHPStan, PHPUnit, tsc, vitest, C++ `bb_tests`, 6 her greedy | že nic nespadlo; musí skončit „== check: vše zelené“ |
| při commitu | pre-commit hook: formát, PHPStan a ESLint změněných souborů | chyba se nedostane do historie |
| **po zelené** | commit + push bez ptaní | — |
| po 5-10 commitech | `/code-review` + `/simplify` | vady a zbytečná složitost v dávce |
| **každý pátek** | `composer audit`, `npm audit`, gitleaks, Semgrep (napřed na sondě s vloženou vadou); audit parity (jen při commitech `PRAVIDLA`); `make check-all` (+ Python, e2e); PHPStan bez baseline; další dávka pravidel R* a testů T* | závislosti, tajnosti, bezpečnost, shoda enginů, celé hraní v prohlížeči |
| **první pátek v měsíci** | `make check-cov` (C++ ≥ 92,8 % řádků), `make check-speed` (zpomalení testů, „počítá místo čtení“), obšírná kontrola (review týmem, mutační testy změněných modulů, security review, úklid) | pokrytí, výkon, hlubší vady |
| v noci | mutační testy | kvalita testů |
| ⛔ ne pravidelně | měření síly AI jako „regresní test“ | jen párově na konkrétní otázku |

Pokrytí nesmí klesnout: PHP 84,4 % řádků, C++ 92,8 %, MSI PHP 83 %.

## 6. Měření

| princip | proč |
|---|---|
| **Nula se nečte bez pozitivní kontroly** | „nic se nenašlo“ může znamenat rozbité měřidlo — napřed ověřit, že umí najít jedničku |
| **Pohyblivá báze ⇒ jen párové A/B** | stejné semínko pro obě varianty (`mcts_cli --seed=N`) |
| **Refaktor ⇒ stejné zápasy před a po** | bez změny chování musí vyjít totéž |
| **Měřit mechanismus, výsledek (TD) až nakonec** | TD je šumivý následek, mechanismus je příčina |
| **Špatný výsledek vypadá normálně** | podezřele hladký výsledek ověřit stejně jako podezřele špatný |
| **Cache je první podezřelý** | starý modul, stará kopie, stará data |

## 7. Rozhodování a záznam

| princip | v praxi |
|---|---|
| **Novou věc v enginu napřed představit** | nový mechanismus nebo volba AI ⇒ uživatel; oprava jasné vady ne |
| **Co nejde jednoduše, ukázat příkladem** | ekvivalentní mutant, sporné čtení pravidla ⇒ situace + otázka, číslovaně |
| **Všechny nálezy opravit hned** | i LOW a starší; nic do baseline nebo suppress |
| **Kniha úkolů je jediný seznam** | `evidence/task_queue.md`; ID se nepřečíslovávají; zapisuje se i to, co se rozhodlo **nedělat**, s důvodem |
| **Každý krok do „kde navázat“** | aby šlo po přerušení pokračovat bez hádání |
| **Nic nemazat, jen zálohovat** | `.bak_*` před každou úpravou |
| **Během `make check` repo neměnit** | jinak běh nic nedokazuje (9. 12. porušeno ⇒ běh zahozen a zopakován) |
| **Nikdy neschvalovat vlastní práci** | review a ověření jako oddělený průchod |

## 8. Co dělat s nálezem — jeden postup pro všechno

1. **Kde?** Který engine, který soubor, která situace ve hře.
2. **Proč?** Příčina, ne následek. Najít řádek pravidel.
3. **Jaký druh?** Chybí test / kód navíc / ekvivalentní / skutečná vada / nová věc (oddíl 3 v `mutacni_testy_vysvetleni_20261209.md`).
4. **Oprava** podle druhu; u vady i v druhém enginu; hledat týž princip jinde.
5. **Test podle pravidel**, napřed červený; **pozitivní kontrola**.
6. `make check` zelený → commit → push → kniha → „kde navázat“.
7. Co nejde jednoduše → **uživateli příklad a otázka**.
