# Mutační testy — celá problematika (P339, stav 9. 12. 2026)

Podklad k učení i záznam práce. Všechny pojmy jsou vysvětlené tady; příklady jsou ze skutečné práce na
`src/Engine/BombTarget.php` a `src/Engine/Action/BlockHandler.php`.

Obsah: 1 otázka · 2 pojmy · 3 druhy přeživších · 4 postup · 5 pasti · 6 stav čísel · 7 BlockHandler krok po kroku ·
8 ekvivalentní mutanti podrobně · 9 měřidlo samo (timeouty) · 10 co dál · 11 kde co je

---

## 1. Otázka, na kterou mutační testy odpovídají

Běžné testy říkají: „kód dělá, co test čeká“. Neříkají, **jestli by si test všiml, kdyby kód dělal něco jiného**.
Pokrytí (coverage) to taky neřekne — řádek je „pokrytý“, i když ho test jen projde a výsledek nekontroluje.

Mutační test to zkouší přímo: **schválně do kódu zanese malou chybu a podívá se, jestli některý test spadne.**

## 2. Pojmy

| pojem | význam |
|---|---|
| **mutant** | kopie kódu s jednou drobnou změnou (mutací) na jednom místě |
| **mutátor** | druh změny. Příklady z BlockHandleru: `=== false` → `!== false` (Identical), `true` → `false` (TrueValue), `0` → `-1` / `1` (Decrement/IncrementInteger), `\|\|` → `&&` (LogicalOr), `?? throw new X` → `?? new X` (Throw_), odstranění větve `match` (MatchArmRemoval), prohození `a <=> b` (Spaceship) |
| **zabitý mutant** (killed) | aspoň jeden test spadl ⇒ testy tu změnu poznají. Dobře. |
| **přeživší mutant** (escaped) | všechny testy prošly ⇒ chování se dá změnit a nic to nepozná. **Tohle se řeší.** |
| **timeout** | testy s mutantem běžely déle než limit (`infection.json5`) — počítá se jako zabitý. ⚠️ Může jít o falešné zabití (oddíl 9). |
| **„Skipped mutants“ v textovém logu** | v Infection 0.35.12 jsou v tomhle oddílu logu právě mutanty **s timeoutem** (počet sedí se souhrnem „required more time than configured“). Nejsou to přeživší. |
| **nepokrytý** (not covered) | řádek neprochází žádný test — mutant nemá co zabít |
| **MSI** (Mutation Score Indicator) | podíl zabitých (včetně timeoutů) ze všech vyzkoušených mutantů. **Covered Code MSI** = totéž jen z pokrytých řádků. Vyšší = testy hlídají víc. |
| **ekvivalentní mutant** | změna, která v žádné situaci nezmění výsledek ⇒ zabít ho nejde (oddíl 8) |
| **pozitivní kontrola** | mutant ručně vrátit do kódu a ověřit, že nový test spadne — důkaz, že test opravdu hlídá |

Nástroj: **Infection 0.35.12** (PHP), konfigurace `infection.json5`. Jeden soubor:

```bash
vendor/bin/infection --filter=src/Engine/Action/BlockHandler.php --min-covered-msi=0 --threads=max --no-progress
```

Opakovaná kontrola: `make check-mutation` (moduly změněné za měsíc), MSI nesmí klesnout pod
`evidence/php_msi_baseline.txt` (83). V denním `make check` není — je pomalá.

## 3. Proč přeživší vadí — čtyři druhy a co s nimi

Přeživší mutant ukazuje **místo v kódu, kde se dá změnit chování hry a žádný test to nezjistí**. Má jednu ze čtyř
příčin — a každá se řeší jinak.

### a) Chybí test požadavku → napsat test podle pravidel

Kód je správně, ale nic ho nehlídá. Příště ho někdo rozbije a nikdo si nevšimne.

- `withHasMoved(true)` → `withHasMoved(false)` na šesti místech (konec Multiple Block, Stab, pila, zpětný ráz pily,
  nepovedený Jump Up, nezaplatitelná rána v blitzu). Co by se stalo ve hře: útočník by po akci dostal nabídku
  **pohybu** — porušení „Each player may only perform one Action per turn“ (`rules_bb2016.txt` ř. 423-429).
- `isProUsedThisTurn() === false` → `!== false` v Multiple Block: Pro se nesmí použít dvakrát za kolo
  (ř. 8381 „Once per turn“). Žádný test Pro v Multiple Block nebyl.
- Stab: brnění `0` → `-1` / `+1`. Testy házely brnění daleko od hranice (6 proti AV8), posun o jedna nic nezměnil.
  Nový test hází přesně na hranici: 8 proti AV8 drží, 8 proti AV7 prolomí.

### b) Kód je navíc → smazat (zjednodušit)

Mutant přežije, protože na tom kódu **nic nezávisí**. Správná oprava není test, ale odstranění.

- `turnoverPending`: pole stavu hry se v obou enginech **jen zapisovalo**, nikde nečetlo (PHP 21 zápisů, C++ 6).
- Podmínka „útočník stojí **nebo** nemá pozici“: hráč mimo hřiště nikdy nestojí ⇒ druhá půlka zbytečná.
- Regenerace útočníka se počítala zvlášť po `resolve(... regenerace: false)` — `resolve` to umí sám.
- Pouštění míče po Stabu mělo vlastní větev pro hráče mimo hřiště, i když `handleBallOnPlayerDown` to zvládá.
- Pozitivní kontrola, která **nespadla**, prozradila nadbytečné podmínky `isProFailed` a `isRerollUsed`.

### c) Ekvivalentní mutant → ukázat uživateli, zapsat jako přeživší s důvodem

Změna nemůže ovlivnit výsledek v žádné situaci. Test napsat nejde. Podrobně v oddílu 8.

### d) Mutant odhalí skutečnou vadu → opravit podle pravidel (v obou enginech)

Nejcennější případ: při hledání, proč mutant přežil, se ukáže, že **kód je špatně**.

- **Dump-Off** (commit 42077755): Dump-Off nefungoval, když tým obránce v **minulém** svém tahu přihrával
  (příznak „přihrávka použita“ se nuluje až na začátku jeho tahu). Pravidla ř. 8093-8103: Dump-Off není Pass Action.
  Starý test tu vadu dokonce **kódoval** — psal se podle kódu, ne podle pravidel.
- **P352 pořadí hodů** (f42b0511): hráč v řetězu odtlačený do davu se zraňoval **před** rozhodnutím o follow-upu.
  Pravidla ř. 609-610: follow-up se rozhoduje „before any other dice rolls are made“. Opraveno v PHP i C++.

## 4. Postup u jednoho přeživšího

1. **Přečíst diff mutantu** v logu (co přesně se změnilo).
2. **Zeptat se: co by se změnilo ve hře?** Ne „jak to otestovat“, ale „jakou situaci by to pokazilo“.
3. **Najít řádek pravidel** v `rules_bb2016.txt`. Test cituje pravidlo, ne kód.
4. Rozhodnout podle oddílu 3: test / smazat / ekvivalentní / vada.
5. **Test napřed musí spadnout.** Kostky volit tak, aby odlišily správné a špatné chování (hranice, ne hod daleko od ní).
6. **Pozitivní kontrola**: mutant ručně vrátit (zálohu napřed), test **musí spadnout**; kód obnovit a ověřit `cmp`.
   Když nespadne: buď je test slabý, nebo je mutant ekvivalentní, nebo je kód navíc (to se pak řeší).
7. `make check` celý zelený (během běhu repo neměnit) → commit → push → zápis do knihy a do „kde navázat“.
8. Co nejde jednoduše (ekvivalence, sporné čtení pravidla, nová věc v enginu) → **ukázat uživateli situaci a zeptat se**.

## 5. Pasti, do kterých se už spadlo

| past | co se stalo | jak se vyhnout |
|---|---|---|
| **druhá řada v logu vypadá jako přeživší** | log má dvě číslované řady; druhá (od „Skipped mutants:“) jsou mutanty s timeoutem | přeživší jsou jen v oddílu „Escaped mutants“ |
| **timeout = falešné zabití** | testy celého zápasu jsou nad limitem; mutant, kterého rychlé testy nezabijí, skončí timeoutem a počítá se jako zabitý | oddíl 9 |
| **čísla řádků v logu stárnou** | po každé úpravě se řádky posunou; log je z běhu před úpravami | hledat podle textu diffu; po dávce oprav pustit Infection znovu |
| **test prošel i bez opravy** | kostky, na kterých se stará i nová mechanika shodnou | kostky na hranici; pozitivní kontrola |
| **test kóduje vadu** | Dump-Off: starý test potvrzoval špatné chování | test psát proti pravidlům, ne proti kódu |
| **„FixedDiceRoller: no more rolls“** | kostky došly ⇒ kód šel jinudy, než test čekal (Piling On v Multiple Block se nezeptal — bez follow-upu je oběť 2 pole daleko) | vypsat události a zjistit proč; Piling On v MB jde jen po Both Down / Stand Firm |
| **odpověď na otázku kouče** | výsledek po odpovědi nese jen události od otázky dál | ptát se na konkrétní událost (blok proti cíli 3), ne na počet všech |
| **pomalý test vypadá jako zaseknutý** | `LearningAIIntegrationTest::testZeroWeightsCompletesMatch` trvá 76-87 s | před zastavením změřit test sám a na starém kódu |
| **úpravy během `make check`** | výsledek běhu pak nedokazuje nic (9. 12. porušeno ⇒ běh zahozen a zopakován) | během běhu jen číst |
| **text od AI o pravidlech** | „+2 ST obránci = −2 ST útočníkovi“ neplatí (počet kostek podle poměru, ř. 567, 631) | každé tvrzení ověřit v `rules_bb2016.txt`; web bývá edice 2020 |
| **nepoužitá pomocná metoda v testu** | po úpravě testu zůstala `typy()` bez volání ⇒ PHPStan `method.unused` | po úpravě testů pustit PHPStan dřív než celý `make check` |

## 6. Stav v číslech

**Celé `src/`, první běh 8. 12. 2026:** 12 336 mutantů, zabito 8 919, **přežilo 1 806**, timeout 26, MSI 83 %.
Přeživší podle vrstev: Engine 1 084, AI 302, DTO 296. Pořadí práce: Engine napřed, soubor po souboru.

| soubor | přeživší na začátku | teď | commity |
|---|---|---|---|
| `src/Engine/BombTarget.php` | 81 | **1** (tolerance 0,999 — ekvivalentní, zapsáno) | 5ca080d2 (testy, 81 → 50), 840623bc (zjednodušení, 50 → 1) |
| `src/Engine/Action/BlockHandler.php` | 150 (z 1 304 mutantů, Covered MSI 87 %) | **56** (z 1 155 mutantů, Covered MSI 94 %) — měřeno s limitem 60 s, nové měření se 180 s běží | oddíl 7 |

Rozhodnutí uživatele 9. 12.: „pokračuj stejně důkladně“ — žádný hromadný zápis přeživších, každý se posoudí.

## 7. BlockHandler krok po kroku (9. 12. 2026)

| krok | co mutanti ukázali | co se udělalo | druh | commit |
|---|---|---|---|---|
| 1 | dvě funkce pro rozhodnutí AI o přehozu bloku na nosiče (`srazNeboVyrazi`, `aiChcePrehoz`) s podmínkami, které nic neměnily | sloučeno do jedné tabulky po stěnách kostky; 15 případů testu `BlokTymovyPrehozAiTest` | b + a | c8902930 |
| 2 | vhazování z rohu a hráč bez míče v davu bez testu; podmínka `\|\| nanecisto` navíc | testy v `PushbackCrowdOrderTest`; podmínka pryč | a + b | 3f031499 |
| P352 | hráč v řetězu do davu se zraňoval před follow-upem | hody odtlačení až po follow-upu (ř. 609-610), PHP i C++ | **d** | f42b0511 |
| — | `scoreBlockFace` ±1 | zapsáno jako přeživší (uživatel „2 a“) | c | f42b0511 (kniha) |
| 3 | AI přehoz bloku: příznaky `proZkouseno`, `isRerollUsed`, `isProFailed` nic neměnily | jeden krok na volání (smyčku má ActionResolver); testy Pro úspěch / neúspěch | b + a | 943e3893 |
| 4 | Dump-Off v Multiple Block; zbytečná kontrola pozic | **vada Dump-Off opravena**; Multiple Block zjednodušen; test nesousedního cíle | **d** + b | 42077755 |
| 5 | `withHasMoved(true)` na 6 místech; Stab, Pro, Juggernaut, Grab v Multiple Block bez testu | `BlokUzavreAktivaciTest` (6 situací); `bodnout()` jedno místo pro Stab; výsledek bloku MB jako trojice; 5 testů MB | a + b | 5fb76d91 |
| 6 | `withTurnoverPending(true)` — mutant přežil všude | pole `turnoverPending` odstraněno v obou enginech | b | daa7aaf2 |
| 7 | vnitřní větev pouštění míče; čtyři kopie „útočník dohrál“; zpětný ráz pily u nosiče bez testu | `handleBallOnPlayerDown` jednou; `utocnikDohral()`; test nosič drží míč | b + a | a64dcb41 |
| 8 | kontrola „útočník stojí“ před 2. blokem MB (jen po Piling On kouče-člověka) | test podle ř. 8305-8306 + 8366-8368; podmínka zjednodušena | a + b | a64dcb41 |
| 9 | zranění útočníka sraženého blokem: dvojí cesta regenerace; brnění bez testu hranice | regenerace v `resolve`; `UtocnikSrazenNaBlokuTest` | b + a | 93d73ab6 |
| 10 | +3 za pilu oběti v odhadu AI pro Piling On mimo `PilingOn`; typ přehozu bez testu; Grab v přehrání | přesunuto do `PilingOn::aiPouzit` + test hranice; test `rerollType`; Grab = ekvivalentní (oddíl 8) | b + a + c | d58683e6 |
| 11 | (po 900 s) Juggernaut ruší Fend a Wrestle jen v blitzu a jen sám — `&&` → `||` neodhaleno (Fend ř. 223, Wrestle ř. 2216) | `JuggernautJenVBlitzuTest`: obyčejný blok s Juggernautem a blitz bez něj, Fend i Wrestle platí (ř. 8191-8193); C++ `defenderWouldWrestle` totéž | a | 22cc06ae |
| 12 | kontroly `null` pozic a hráčů: blok mimo hřiště bez testu (ř. 107); tichý `failure` v `applyBlockResult` (ř. 1465) a `null` v háčku Piling On (ř. 2231) pro cesty, které nenastávají | `BlokMimoHristeTest` (ř. 539-540, `InvalidArgumentException` = chyba požadavku); `requirePosition` / `requirePlayer` | a + b | 81611179 |
| 13 | (uživatel 10. 12. „1 sjednoť a proveď změnu“) hod GFI ve třech kopiích v PHP (krok, skok, rána v blitzu; mutanti ř. 538-549) a práh `BLIZZARD ? 3 : 2` 3× v C++ + vlastní `2/6 : 1/6` v odhadu rizika AI | `GfiRoll::cil/hodit` (PHP), `gfiTarget` (C++, i v `gfiSequenceFailProb`); `GfiRollTest` (ř. 1701-1703, 1489-1491, Sure Feet 1× za kolo ř. 8540-8542, ř. 925-927), `BlitzBlockCostTest` poslední pole bez GFI; C++ stejné zápasy se semínkem 777 (6 + 3×20) shodné, poz. kontrola měřidla. **Nalezena vada:** `RulesEngine::getValidMoveTargets` počítal šanci GFI 5/6 i ve vánici (AI i nabídka člověku) → `MoveTargetGfiChanceTest`; C++ měl správně | b + a + d | acb2c4a0 |
| 14 | blitz po ráně: AI bez zbytku pohybu (0) následuje i do víc zón (ř. 612 `<= 0`); po ráně za poslední GFI už dál nejde (ř. 551-552, `ukoncitRanu` `> gfiPodlaha`) | `FollowUpChoiceTest::testTheAiFollowsInABlitzWhenTheBlockUsedTheLastSquare`, `BlitzBlockCostTest::testAfterTheBlockPaidWithTheLastGfiTheBlitzerCannotMoveOn` (−1 ⇒ dál ne, 0 ⇒ smí); C++ `wantsFollowUp` totéž, `endBlockActivation` nechá aktivaci otevřenou i bez GFI — bez pohybu bez účinku | a | 9b4835a9 |
| 15 | vstup volby kostky od kouče-člověka: výchozí `faceIndex` −1 (mutanti −2 / 0, ř. 796), meze indexu bez testu (ř. 797), `(bool)` u `followUp` (ř. 826) — řetězec `"false"` = ano | `Raw::int` (chybějící index odmítnut), pravidla `followUp must be a boolean` i u `CHOOSE_BLOCK_DIE` (jako u Grabu), handler `=== true`; `VolbaKostkyVstupTest` (ř. 633-634, 608-611); jen PHP (vstup z webu) | b + a + d | 510086d2 |
| 16 | druhá rána Frenzy jen když oba stojí (`&&` → `||`, ř. 870 nyní) a po obyčejném bloku pohyb zavřený (`$isBlitz &&` → `||` v ukončení rány) | `FrenzySecondBlockTriggerTest` Defender Stumbles bez Dodge (ř. 8138-8141), `BlokUzavreAktivaciTest` případ „obyčejný blok“ (ř. 539-540, 675); C++ `canAct(att) && canAct(def)` totéž | a | 36e3a8a1 |
| 17 | Dauntless proti stejně silnému (`<` → `<=`, ř. 1319 dřív); výchozí hodnoty `applyBlockResult` (`isBlitz`, `noFollowUp`, `druhaRanaFrenzy`) nikdo nepoužil, příznak druhé rány v MB bez účinku | `DauntlessRulesTest::testProtiStejneSilnemuSeDauntlessNehazi` (ř. 8026-8027); dva příznaky → jeden parametr `?BlockDiceFace $pastFace` bez výchozí hodnoty; **mezera nalezená cestou**: past na Frenzy u druhé rány nehlídal žádný test → `StandFirmFrenzyPastTest::testDruhaRanaVGeometriiPastiStandFirmPouzije` (padá i se starým kódem bez příznaku); C++ `!frenzySecondBlock` totéž | b + a | 1efa082c |
| 18 | `BlockDiceFace::POW` se nikdy nehodí (`rollBlockDie` dává za 6 `DEFENDER_DOWN`) — 8 větví jen opakovalo `DEFENDER_DOWN`; mutanti 8 (ř. 508), 31 (ř. 1473), 97 (ř. 2340) ekvivalentní | případ `POW` z enumu i ze všech větví odstraněn (BlockHandler 4×, BallAndChainHandler 4×); C++ ani frontend ho nemají, v uložených partiích být nemůže | b | e23cb65a |
| 19 | sražený obránce: `regenerace: false` + vlastní `resolveRegeneration` (mutant `true` ⇒ dvojí hod), Mighty Blow `? 1 : 0` a pak `(bool)` (mutant 2 ekvivalentní), `?? $defender` (hráč nemizí) | Regenerace v `InjuryResolver::resolve` jako u útočníka (krok 9), MB rovnou bool, `requirePlayer`; `ObranceSrazenNaBlokuTest` (Regenerace jednou ř. 8406-8411, Mighty Blow ř. 8291-8293); poz. kontroly: dvojí i žádná regenerace padají | b + a | 8ce30d2b |
| 20 | Strip Ball u obránce, který zůstal na poli: podmínka `odtlačení padlo && nepohnul se && neleží && nese míč` bez testu (mutanti 32-34) | `StripBallSureHandsTest`: Both Down s Blockem u obou míč nevyrazí (ř. 8518-8519, zabíjí všechny tři), odtlačený nosič pustí míč jednou | a | 9be6cac6 |
| 21 | výchozí hodnoty odtlačení: `resolvePushback` `odlozitPoFollowUp`/`grabNeplati` (první používal jen B&C bez testu, druhý nikdo), `odtlacit` `grabNeplati` (jen řetěz, kde Grab není), `kostkaKouce` `isFrenzy` (MB, B&C) | `grabNabidka` počítá `resolvePushback`, řetěz dostane `[]`; B&C předává `odlozitPoFollowUp: false` výslovně. **Mezera nalezená sondou**: B&C s odkládáním by nechal hráče v davu „stojícího“ bez zranění — `BallAndChainGrabTest` teď hlídá hod a rezervy (ř. 655-658); `BlockDieObranceKoucTest::testOtazkaVMultipleBlockNeniFrenzy` (ř. 8304-8305) | b + a | 1194378f |
| 22 | směry odtlačení (svislé, doleva, šikmo; mutanti 42-49), bližší dolní postranní čára (č. 41), stav „nanečisto“ po přehrání (č. 4), `array_values` u `pushToDependsOn` (č. 7) | `SmerOdtlaceniTest` (ř. 636-639, 6 směrů + dolní čára); `$dx <=> 0` (větve `>`/`>=` se nelišily); `StandFirmKoucTest`: dva bloky AI na člověka v jednom tahu ⇒ druhá otázka (dřív by engine rozhodl „drží“ za člověka, ř. 8510-8516), `pushToDependsOn` je seznam (JSON pole) | a + b | e70955b5 |

Mutanti, kteří zmizeli spolu s kódem: 42 ve staré `srazNeboVyrazi` (krok 1), 4 u `withTurnoverPending` (krok 6),
retro-chycení po follow-upu (P352).

### 7b. RulesEngine krok po kroku (od 10. 12. 2026)

Výchozí měření (limit 900 s, 74 min): 988 mutantů, 806 zabito, **182 přeživších**, Covered MSI 81 %
(`var/infection_rulesengine_20261210.log`).


**Kontrolní měření po R1-R8 (10. 12., `var/infection_rulesengine_20261210b.log`):** 9 min, 944 mutantů, 932 zabito, **12 přeživších, Covered MSI 98 %** (ráno 182 / 81 %).
| krok | přeživší (co testy neviděly) | co se udělalo | druh | commit |
|---|---|---|---|---|
| R1 | otázky kouči uprostřed akce ve `validate` (ř. 57-157): čtyři kopie „čeká otázka ano/ne ⇒ jen odpověď s booleanem“, Side Step pole, „odpověď bez otázky“ — žádný test | `odpovedAnoNe` (jeden výraz místo čtyř), kontrola `use` jednou podmínkou `is_bool(… ?? null)` (3 místa); `OtazkyKoucValidaceTest` (Diving Catch, Juggernaut, Wrestle, Piling On, Side Step) | b + a | 1f0e4f8d |
| R2 | chycená bomba (napřed kam, obě souřadnice), rozhodčí (napřed odpověď, oba booleany, hádat se jen s trenérem), Grab (napřed odpověď) — ř. 112-157 bez testu | `OtazkyKoucValidaceTest`: bomba, rozhodčí („ne“ vždy platí; ř. 1091-1100), Grab | a | c33cf9cc |
| R3 | `validate` po otázkách: seznam `$errors`, do kterého řetěz `elseif` přidal nejvýš jednu chybu (mutant „jen první chyba“ ekvivalentní, ř. 205); ohlášený blitz (ř. 210-211) a větve `match` Gaze, B&C, AUTO_SETUP, REROLL_BLOCK, RESOLVE_REROLL bez testu | `match (true)` s jednou chybou místo seznamu; `ValidaceAkciTest` (ohlášený blitzující jen pohyb a blitz ř. 346-349, konec tahu bez hráče projde, čekající blok / přehoz, příprava, Gaze a B&C bez skillu ⇒ chyba, ne výjimka) | b + a | 3d3ee93d |
| R4 | nabídka akcí `getAvailableActions` (ř. 315-479): ohlášený blitzující a B&C (smyčka nesmí skončit u nich), `playerId` u Multiple Block, přihrávky, podání, bomby, hodu spoluhráčem, přípravy; podmínka nosiče 2× opsaná; Gaze/TTM/faul kontrolovaly skill a „smí jednat“ dvakrát (i ve funkci na cíle) | `nosicSmiHrat` (jedno místo pro přihrávku a podání); vnější podmínky Gaze/TTM/faulu pryč; `NabidkaAkciTest` (11 testů: kdo co dostane a kdo ne, týmové akce 1× za kolo, bomba bez pohybu ř. 7953-7954, B&C jen svou akci ř. 7809-7810) | b + a | 5039a1dd |
| R5 | cíle pohybu (šance cesty, vstání na místě, klíče kroků; ř. 490-516), `validateMove`/`validateSetupPlayer`/`validateBlock`/`validateBlitz` (ř. 548-799): seznam `$errors` s nejvýš jednou chybou (ekvivalentní „jen první“), mrtvá kontrola pozic v bloku, `validateBlitz` vracel vždy prázdný `$errors`; hranice polovin, obsazené pole, stání na místě bez testu | přímé `return`, `requirePosition`; `CilePohybuSanceTest` (šance = součin kroků nabídky, Timmm-ber 4+/3+/2+ ř. 8625-8636), `ValidacePohybuAPripravyTest` (každá chyba, hranice x 12/13, víc chyb naráz), `ValidaceAkciTest` (blitz bez cíle 1×, blok jen souseda) | b + a | 49517c89 |
| R6 | konec rozestavení `validateEndSetup` (ř. 1150-1213) skoro bez testu: kdo se počítá do „kolik jich tým má“, horní mez 11, čára (HOME 12 / AWAY 13), křídla (y 0-3 / 11-14) a jejich hranice, víc chyb naráz. **Vada nalezená cestou (PRAVIDLA):** na čáře natvrdo 3 — tým se 2 hráči rozestavení nikdy neukončil | čára `min(3, k dispozici)` podle ř. 257-259 „as many players on the line of scrimmage as possible“ (uživatel 10. 12. ověřil: 3 a méně ⇒ všichni na čáře); `KonecRozestaveniTest` (9 testů, starý kód padá na čáře); C++ rozestavení nevaliduje (čára se plní první) — převod netřeba | a + d | a47153ad |
| R7 | přihrávka, podání, hod spoluhráčem (ř. 847-1136): „nese míč“ dvojí podmínkou, cíl hodu jen s jednou souřadnicí, cíle podání / hodu (stojící, Right Stuff, sousední, víc cílů) bez testu; mrtvé kontroly pozic null (4×) a v `blitzLandingSquares` | „nese míč“ = `getCarrierId() === hráč`; `requirePosition`/`requirePlayer` místo mrtvých kontrol; `PrihravkaPodaniHodTest` (ř. 8608-8613) | b + a | 4c51b399 |
| R8 | `canPlayerMoveAnywhere` (ř. 1289-1301, 22 mutantů): vlastní kopie smyčky a hranic z `Position::getAdjacentPositions`; cíle faulu a Hypnotic Gaze (víc cílů, stav, vzdálenost), cíl bomby, odpověď na Grab (x a y celá), druhý cíl Multiple Block bez testu; mrtvé kontroly pozic (faul, Gaze, MB) | `array_any(getAdjacentPositions …)`, `requirePosition`; `DalsiAkceCileTest` (roh a obklíčení, ležící vstane ř. 670-672, faul na ležícího i omráčeného, Gaze jen na stojícího souseda, Grab jen nabídnuté pole, MB oba cíle ř. 8298-8306) | b + a | 63bba020 |
| R9 | po kontrolním měření (12 přeživších): chyby validace Hypnotic Gaze a Ball & Chain (č. 4-12), zkolabovaný hráč první v soupisce (`continue` → `break`, č. 3) | `ValidaceAkciTest` (každá chyba Gaze ř. 8178-8190 a B&C ř. 7809-7826), `KonecRozestaveniTest` (zkolabovaný první) | a | 22328a4e |
| R10 | konstruktor `$tzCalc ?? new …`, `$pathfinder ?? new …` (č. 1/2): bezstavové final třídy, prohozené pořadí nešlo odlišit; `TacklezoneCalculator` navíc `RulesEngine` vůbec nečetl | uživatel 10. 12. „A — ať je nutí vždy předat“: povinný jediný parametr `Pathfinder`, nepoužitý `TacklezoneCalculator` pryč; kontejner předává, testy `PravidlaHry::nove()` (231 míst v 71 souborech) | b | 66685dc4 |

### 7c. KickoffResolver krok po kroku (od 10. 12. 2026)

Výchozí měření (limit 900 s, 16 min): 367 mutantů, 290 zabito, **77 přeživších**, Covered MSI 79 %
(`var/infection_kickoff_20261210.log`).

| krok | přeživší (co testy neviděly) | co se udělalo | druh | commit |
|---|---|---|---|---|
| K1 | průběh výkopu (ř. 33-133): záložní kopající strana `?? HOME`/`?? AWAY` (nikdy nenastala), Kick 6 = 3, touchback mazal záznam výkopu (3 místa), Diving Catch přijímajícího z kopající poloviny, mrtvá kontrola pozice skokana. **Vada nalezená cestou:** událost Kick nesla hráče 0 — záznam neříkal, kdo kopal | kopající strana povinná (`?? throw`), `kopac()` vrací hráče místo `bool`, `requirePosition`; `VykopPrubehTest` (Kick ř. 8211-8213, přijímající podle kopající, touchback se záznamem ř. 280-282, Diving Catch ř. 8065-8068) | b + a + d | 0ab6d597 |
| — | **vady nalezené mezi K1 a K2 (PHP, C++ měl správně):** P353 kopající 7 kol v poločase + Riot, P354 po TD kope skórující, P355 ukazatel kol při TD mimo kolo + tah AI po turnoveru, P357 tabulka výkopu bez místa dopadu (High Kick nikdy nic, Quick Snap, poryv) | viz kniha P353-P357; nové měření 10. 12. večer: 412 mutantů, 83 přeživších, MSI 79 % (`var/infection_kickoff_20261210b.log`) | d | 750afa34 … cf0352c2 |
| K2 | (nové měření) výběr hráče u High Kick jako skóre s magickými čísly (14 mutantů), záznamy Riot / High Kick, Cheering bez postihu za trenéra, výkop bez kopající strany, stav po touchbacku z Diving Catch | řazení podle klíče (Catch, AG, blízkost); `VykopTabulkaTest` (pořadí volby 3 dvojice, záznamy, Cheering ř. 1309-1314), `VykopPrubehTest` (bez kopající strany ⇒ LogicException, stav po touchbacku) | b + a | 25d4ee17 |
| K3 | soutěž o přehoz (D3, vyhozený trenér, záznam vítěze), Quick Snap (lajna hostů 13, bližší napřed, jen blíž a jen na volné, počet v záznamu), Throw a Rock (FAME, záznam), rovnoměrný los oběti (hranice 33 / 36) | `VykopUdalostiTest` (9: Cheering/Brilliant ř. 1309-1326, Quick Snap ř. 1327-1333, Throw a Rock ř. 1342-1350 s Fan Favourite, los); zbytečné `array_values` pryč. Kandidát ekvivalent: č. 56 `intdiv(37, n)` = `intdiv(36, n)` pro 1-11 hráčů. Mutanti Blitz! (č. 43-48) čekají na P358 | a + b | 3f9637c6 |
| K4 | Kick-Off Return podle pravidel (**P359**: před tabulkou, mimo lajnu a zóny, do šířky ≤ 3); touchback jen stojícímu s rukama (**P360**); kdo smí Kick (`KopacACilVykopuTest`: křídla, lajna, ležící, první nezpůsobilý a druhý ano, práh rychlého týmu 6,0); mrtvá větev `xOd > xDo` a `getDefaultKickTarget` (+ jeho test) pryč; střed hřiště `STRED_Y` jedno místo; mrtvá kontrola `null` pozice kopáče pryč. Vedlejší nález **P361** (C++ Kick z lajny a křídla). | 57c8ed30, 0988a7c6, 006b7ddb |
| K5 | Kontrolní měření po K1–K4 (`var/infection_kickoff_20261212.log`): **432 mutantů, 43 přeživších (MSI 90 %, dřív 79 %)**. Lajna `lajna()` na jednom místě (dřív 4× `? 12 : 13`); klíč volby pole Kick-Off Return `[vzdálenost, v zóně]` místo `2·d + zóna` (totéž pořadí bez aritmetiky) na jednom místě; pole Kick-Off Return vrací jen nejlepší (PHP se kouče neptá); zbytečné `array_values` (High Kick) a výchozí pole v `videno` pryč; zastaralá věta „FAME engine nevede“ u Throw a Rock pryč. Testy: blíž míči před mimo zónu, stejně dobré pole ⇒ stojí, jen volná pole ve vlastní polovině, ze zóny dál ne, touchback hostů (19,7), FAME hostů u kamene, počet v záznamu Pitch Invasion. Kandidát ekvivalent: shoda klíče ⇒ dřív nalezené pole (`<` × `<=`), jen kosmetika volby AI. Blitz! (6 mutantů) čeká na P358, #56 na schválení. | 5f0cfaa6 |

### 7e. BallAndChainHandler (12. 12. 2026)

První měření (`var/infection_bac_20261212.log`): **250 mutantů, 58 přeživších (MSI 77 %)**.

| krok | co | commit |
|---|---|---|
| B0 | Vedlejší nález **P365** (Ball & Chain nesmí Diving Tackle, Shadowing, Kick-Off Return, Pass Block — oba enginy). | 52673d6a |
| B1 | `zranitBnc`: dav i sražení jedním hodem na zranění — u B&C je výsledek vždy KO nebo zranění, takže větev `resolveCrowdSurf` a převod rezerv na KO výsledek nikdy nezměnily (mutanty 35-40); z davu mimo hřiště i s odloženým lékárníkem — test `testDavKoSOdlozenymLekarnikemJeMimoHriste` (poz. kontrola padá). | faa14551 |
| B2 | Kostky bloku B&C z `BlockHandler::rollBlockDice` (dřív kopie `match` 1-6, mutanty 44-48); mrtvé kontroly `null` pozic pryč (`requirePosition`, mutanty 3, 42, 57); sražený spoluhráč přes `array_any` (5, 6); `$direction` jen ve větvi nového kroku (1); příznaky „hrál“ na cestě turnoveru pryč — konec tahu je vynuluje (10, 11); cíl z davu už sražen není — jedna podmínka (53). Testy: volba strany kostky (vlastní / volí B&C / volí soupeř — rozhodnutí 25. 9., mutanty 54-56), vytlačený do davu bez hodu na brnění. Poz. kontroly padají. ⏳ Natočení šablony (mutanty 12-34) čeká na otázku: volba kouče-člověka? | (tento krok) |

## 8. Ekvivalentní mutanti podrobně

Ekvivalentní mutant se zapisuje do knihy (`evidence/task_queue.md`, řádek P339) s důvodem — jinak se za rok
neodliší „nedá se“ od „nikdo to neřešil“. Uživatel rozhoduje, jestli zapsat, nebo kód raději zjednodušit.

### 7d. PassResolver (12. 12. 2026)

První měření (`var/infection_pass_20261212.log`): **355 mutantů, 55 přeživších (MSI 85 %)**.

| krok | co | commit |
|---|---|---|
| P1 | Hod na přihrávku `hodPrihravky` na jednom místě (dřív 3×: první hod, přehoz, Dump-Off); Dump-Off bere Safe Throw ze `safeThrowKeeps` (dřív kopie); `requirePlayer`/`requirePosition` místo mrtvé kontroly; výběr zachycujícího klíčem `[cíl, bez Catch, id]` (dřív složená podmínka); `vzdalenostOdCary4` jen kolmá vzdálenost — větve pro konce úsečky výsledek nikdy nezměnily (výčet všech poloh), totéž v C++ `distSqToSegment4`; `isDifferentRace` jedno porovnání; `getPassRollModifier` soukromý. Testy `PrihravkaPrubehTest` (konec akce po přihrávce i po Animosity, přehoz na hranici cíle, záznam Safe Throw, Hail Mary 2+, hranice pásu pravítka, kdo zachycuje) + C++ `Interception.RulerCorridorBoundary`. Nálezy **P362** (Dump-Off bez zachycení) a **P363** (Pass Block proti pravidlům — otázka). Stejné semínko greedy (6 i 40 her) změnu pásu NEPOZNÁ ani s pokaženým pásem ⇒ jako důkaz neplatí; důkaz = výčet + testy (starý i nový kód zelený, mutant padá). | d7bd08ec |
| P2 | **P362** Dump-Off (`aafa4f06`). Kontrolní měření (`var/infection_pass_20261212b.log`): **284 mutantů, 13 přeživších (MSI 95 %)**, 8 z nich Pass Block (čeká na přepis P363, uživatel 12.12. „ano“). Výběr zachycujícího: filtr + seřazení klíčem (dřív smyčka s porovnáním — mutant `<=` byl ekvivalentní, id jsou jedinečná); mrtvé kontroly pozice `null`, pole házeče a pole cíle pryč (obě vyřadí podmínka vzdálenosti). Testy: ležící a hráč na cíli nezachytávají, zachycení = turnover i v záznamu. | 3e7bd18c |

### 8.1 `scoreBlockFace` — body za stranu kostky (zapsáno: ±1 i logické změny 100-104)

**Jak AI vybírá kostku bloku:** každá strana dostane body; útočník bere nejvyšší, obránce nejnižší. Porovnávají se
**jen kostky z téhož hodu** (`autoChooseBlockDie`).

| strana | body |
|---|---|
| Attacker Down | 0 |
| Pushed | 50 |
| Defender Stumbles | 50 (obránce má Dodge a útočník ne Tackle) nebo 90 |
| Defender Down / POW | 100 |
| Both Down | 80 (padne jen obránce) · 70 / 60 (my Wrestle) · 40 (oba Block, nic) · 30 (padnou oba) · 10 (padneme jen my, nebo jeho Wrestle) |

**Proč ±1 a logické změny nic nezmění:** všechny kostky Both Down v jednom hodu mají stejné body (titíž dva hráči).
Both Down tedy soupeří jen s 0, 50, 90 a 100. Změna 10 → 11, 30 → 29, nebo mutant 100 `$attBlock && $defBlock` →
`$attBlock || $defBlock` (náš hráč bez Blocku proti soupeři s Blockem: 10 → 40) jen přehazuje hodnoty uvnitř
pásma 0–50 nebo 50–90 — pořadí proti ostatním stranám zůstane.

**Situace:** náš lineman bez Blocku blokuje orčího Blitzera s Blockem, 2 kostky, volíme my.
Both Down + Pushed: 10 (s mutantem 40) proti 50 → Pushed. Both Down + Attacker Down: 10 (40) proti 0 → Both Down.
Volba stejná.

**Kdy by to začalo vadit:** kdyby se body sčítaly nebo porovnávaly mezi různými bloky (např. „koho blokovat“).
Dnes je čte jen výběr kostky v jednom hodu.

**Zvážená druhá možnost:** zjednodušit Both Down na dvě hodnoty („lepší než Pushed“ 70, „horší“ 30). Mutanti
by zmizeli, ale PHP by se tvarem rozešlo s C++ `scoreFace`, které má stejnou škálu. Uživatel 9. 12.: „zapiš jako přeživší“.

### 8.2 Tolerance `<= 0.999` v BombTarget (zapsáno)

Porovnání podílu s tolerancí na zaokrouhlení; mutant `< 0.999` / `<= 1.0` nezmění volbu cíle v žádné dosažitelné
situaci. Tolerance byla v kódu před P351; uživatel chtěl u bomby řešit jen pravidlo o ceně cíle.

### 8.3 Mutant 99: Grab v přehrání odtlačení u Juggernautu s Wrestle (zapsáno)

**Situace:** náš útočník s Juggernautem a Wrestle (bez Blocku) blitzuje a padne Both Down. AI volí: Juggernaut smí
Both Down brát jako Pushed (ř. 8191-8195), nebo Wrestle (oba si lehnou, bez brnění). Pravidlo P323: když by
odtlačení poslalo obránce do davu, AI volí Pushed. Aby to zjistila, přehraje si odtlačení nanečisto — s argumentem
„Grab neplatí“, protože Grab funguje jen v Block Action, ne v blitzu (ř. 8146-8148).

**Grab v blitzu je vypnutý** — skutečné odtlačení dostává `grabNeplati: $isBlitz` (BlockHandler, `applyBlockResult`)
a hlídají to testy `GrabPravyTest::testGrabVBlitzuNeplati` a `GrabKoucTest::testVBlitzuSeNeptaGrabNeplati`.
Přehrání u Juggernautu předává „Grab neplatí“ taky (`true`).

**Mutant** je umělá změna, kterou Infection zkouší: v tomhle jednom přehrání Grab povolí (`true` → `false`) a sleduje,
jestli si toho některý test všimne.

**Proč nic nezmění:**
- Vede-li běžné odtlačení do davu (obránce na horní lajně (5,0), útočník (5,1) pod ním — všechna tři pole mimo
  hřiště), AI s Grabem ho **nepoužije**, protože dav je pro soupeře horší (pravidlo z 10. 10.: „může grab nevyužít
  pro vysurfování“). Přehrání tedy i s Grabem skončí v davu.
- Nevede-li běžné odtlačení do davu, Grab smí jen na volné pole na hřišti — dav nevytvoří.

Odpověď přehrání je stejná ve všech situacích. Správná hodnota v kódu zůstává; test
`JuggernautWrestleP323Test::testSurfMaPrednostIUtocnikaSGrabem` hlídá výsledek (dav má přednost), mutanta zabít nemůže.

### 8.4 Mutant 8: Dauntless `$rozdil > 0` → `>= 0` (zapsáno, uživatel 9. 12. „1 ano“)

`BlockHandler` (srovnání druhé rány Frenzy, ř. 283): seznam `$silaNavic` začíná vždy `[0]` (bez Dauntless).
Mutant při `$rozdil === 0` přidá druhou nulu — tatáž větev se spočítá dvakrát se stejným výsledkem.
Výsledek funkce se nemůže změnit ⇒ ekvivalentní; správná hodnota v kódu zůstává.

### 8.5 Mutanti 5 a 6: `finally` v `sOtazkouNaStandFirm` (zapsáno, uživatel 10. 12. „zapiš jako přeživší“)

`finally` vrací uložené odpovědi kouče na Stand Firm (`standFirmOdpovedi`) i tehdy, když vyhodnocení přeruší jiná
výjimka než otázka na Stand Firm. Mutanti `finally` rozbalí (č. 5) nebo odstraní (č. 6) — odpovědi pak „uniknou“.
Dnes je ale mimo tuto metodu nic nečte: každé volání (blok, Multiple Block, B&C) si je nastaví samo a přehrání
nanečisto je ukládá a vrací vlastním kódem. Sonda se dvěma bloky AI na člověka v jednom tahu (jeden resolver) dala
s mutantem i bez něj stejný výsledek. `finally` zůstává jako pojistka pro budoucí vnořené volání.

### 8.6 Mutant 53: Grab v přehrání pro volbu Juggernaut × Wrestle (zapsáno, uživatel 10. 12.)

`juggernautWrestleNechaBothDown` přehrává odtlačení nanečisto s `grabNeplati: true` (Juggernaut převádí jen v blitzu,
kde Grab neplatí, ř. 8148). Otázka přehrání je jediná: skončí obránce v davu? Do davu jde jen tehdy, když ze tří polí
diagramu není žádné volné (ř. 650-651) — a právě pak Grab AI nepoužije (`odtlacit`: Grab jen když běžné odtlačení
nevede do davu). Výsledek přehrání je tedy s Grabem i bez něj stejný; mutant `true` → `false` nejde zabít.

## 9. Měřidlo samo: timeouty jako falešná zabití (nález 9. 12. 2026)

Druhý běh Infection na BlockHandleru: 1 155 mutantů, zabito 1 010, přežilo 56, **timeout 89**.

**Příčina:** dva testy celého zápasu — `LearningAIIntegrationTest::testZeroWeightsCompletesMatch` (76 s) a
`testRandomWeightsCompletesMatch` (56,5 s) — byly nad limitem 60 s (pod zátěží 7 vláken ještě pomalejší). Infection
pouští testy od nejrychlejších; mutant, kterého rychlé testy nezabijí, doběhne k pomalému testu a skončí na limitu
⇒ **počítá se jako zabitý, i když ho nic nezabilo**.

**Důkaz (pozitivní kontrola měřidla):** timeout dostaly i mutanty `scoreBlockFace` ±1 (ř. 2311-2326), o kterých
víme, že jsou ekvivalentní — zabít je nejde, takže jejich „zabití“ je falešné.

**Rozhodnutí uživatele („1 B - máme čas“):** limit zvednut na **180 s** (`infection.json5`). Měření je poctivé za
cenu delšího běhu. Skutečný počet přeživších může být až 56 + 89; nové měření BlockHandleru běží
(`var/infection_blockhandler_20261209c.log`). Důsledek: i MSI 83 % z 8. 12. mohla být nadhodnocená timeouty
(tehdy jich bylo 26) — přeměří se při příštím celém běhu.

**Výsledek (9. 12. večer):** 180 s nestačilo (89 timeoutů dál, 47 min). Změřen nejhorší případ — celá sada PHPUnit 7× souběžně: **486 s** (dva testy celého zápasu 234 s + 183 s) ⇒ uživatel „1 a — ať se nemusí posouvat“ ⇒ **limit 900 s**. Běh BlockHandleru trval **94 min**: 1 120 mutantů, zabito 1 020, **přežilo 97**, timeout 1, chyby 2, **Covered MSI 91 %**. ⇒ Z 89 „zabitých“ timeoutů bylo skoro všech **41 falešných zabití** (přeživší 56 → 97). Z 97 je 43 v tabulce `scoreBlockFace` (ekvivalentní, zapsané), 54 k projití.

**Druhý nález o měřidle:** 38 testů zapisujících do sdílené databáze (MatchOwnershipTest, RosterValidatorTest, PlayerRepositoryTest…) při souběžném běhu kolidují (cizí a unikátní klíče) ⇒ v Infection s více vlákny možná falešná zabití u Service/Repository. **Vyřešeno 9. 12.** (uživatel „2 a“): trait `tests/Support/DatabaseTransaction` — transakce před `setUp`, rollback po `tearDown` (6 tříd: MatchOwnership, TeamService, RosterValidator, Player/Team/CoachRepository). Měření DB testů 7× souběžně × 5 opakování: před 34/35 běhů s chybami (14–32 chyb), po 35/35 zelených; pozitivní kontrola (trait u MatchOwnershipTest vypnut) ⇒ chyby jen v té třídě (257).

**Kontrolní měření po krocích 11-22 (10. 12. 2026, limit 900 s, `var/infection_blockhandler_20261210.log`):** 42 min,
1055 mutantů, zabito 1008, **přežilo 46 — všichni schválení ekvivalentní** (42 `scoreBlockFace` oddíl 8.1, č. 8 Dauntless
8.4, č. 5/6 `finally` 8.5, č. 53 Grab v přehrání Juggernaut × Wrestle 8.3/8.6), 1 timeout, **Covered MSI 95 %**
(91 % → 95 %; mutantů ubylo o 65 se smazaným kódem). Timeout je skutečné odhalení, ne falešné zabití: mutant
`$squares !== []` → `=== []` (ř. 807) se na Grab ptá pořád dokola a hra neskončí.

## 10. Co dál

1. Výsledek měření se 180 s → projít skutečné přeživší BlockHandleru stejným postupem (oddíl 4).
2. ~~Rozhodnutí o mutantech 99 a 100-104~~ — zapsány jako přeživší (uživatel 9. 12.).
3. Další soubory Engine podle počtu přeživších z 8. 12.: RulesEngine 100, KickoffResolver 66, PassResolver 66,
   BallAndChainHandler 60, ThrowTeamMateHandler 59, ActionResolver 54, … pak AI (302) a DTO (296).
4. Po dokončení Engine: celý běh `src/` se 180 s, nová baseline MSI do `evidence/php_msi_baseline.txt`.
5. **Frekvence (uživatel 9. 12. „3 ano“):** týdně jen soubory `src/` změněné za týden, měsíčně celé `src/` přes noc
   (s limitem 900 s jeden velký soubor ~1,5 h, celé `src/` řádově noc).
6. Mutační testy C++ (Mull, R15) a TypeScriptu (Stryker, R21) — v plánu `evidence/pravidla_a_postupy_20261205.md`.

## 11. Kde co je

- logy BlockHandleru: `var/infection_blockhandler_20261209.log` (ráno, 150), `…209b.log` (po krocích, 56, limit 60 s),
  `…209c.log` (limit 180 s); celkový: `var/infection.log`
- kniha úkolů: `evidence/task_queue.md` — **P339** (přeživší zapsaní s důvodem), **P352** (vada nalezená mutantem)
- zálohy před úpravami: `src/Engine/Action/BlockHandler.php.bak_p339bh*`
- zobecnění pravidel a kontrol projektu: `evidence/pravidla_a_kontroly_zobecneni_20261209.md`


### 8.7 KickoffResolver: los oběti `intdiv(36, n)` → `intdiv(37, n)` (zapsáno, uživatel 12. 12. „zapiš jako přeživší“)

Los oběti hází dvě D6 = číslo 0–35; nad nejvyšší násobek počtu hráčů `n` se hází znovu, aby byl los rovnoměrný.
Hranice `intdiv(36, n) · n` a `intdiv(37, n) · n` vyjdou pro **1–11 hráčů stejně** (37 není násobek žádného čísla 2–11
a pro n = 1 je obojí ≥ 36) ⇒ chování se nezmění. Víc než 11 hráčů na hřišti být nemůže (ř. 308-310).

### 8.8 KickoffResolver: shoda polí u Kick-Off Return `<` → `<=` (zapsáno, uživatel 12. 12.)

Pole se vybírá klíčem [vzdálenost k míči, v zóně soupeře]; bližší pole vyhraje vždy. Mutant mění jen volbu mezi poli
se **stejným klíčem** (stejně daleko od míče, obě mimo zóny / obě v zóně): AI vezme dřív nalezené (méně kroků), mutant
pozdější. Pravidla volbu nechávají kouči (ř. 8249-8256) a obě pole jsou pro hru rovnocenná ⇒ jen kosmetika volby AI.
