# Mutační testy — co to je a jak se s nimi pracuje (P339, 9. 12. 2026)

Podklad k učení. Všechny pojmy jsou vysvětlené tady, příklady jsou ze skutečné práce na `src/Engine/Action/BlockHandler.php`.

## 1. Otázka, na kterou mutační testy odpovídají

Běžné testy říkají: „kód dělá, co test čeká“. Neříkají, **jestli by si test všiml, kdyby kód dělal něco jiného**.
Pokrytí (coverage) to taky neřekne — řádek je „pokrytý“, i když ho test jen projde a výsledek nekontroluje.

Mutační test to zkouší přímo: **schválně do kódu zanese malou chybu a podívá se, jestli některý test spadne.**

## 2. Pojmy

| pojem | význam |
|---|---|
| **mutant** | kopie kódu s jednou drobnou změnou (mutací) na jednom místě |
| **mutátor** | druh změny. Příklady z BlockHandleru: `=== false` → `!== false` (Identical), `true` → `false` (TrueValue), `0` → `-1` / `1` (Decrement/IncrementInteger), `\|\|` → `&&` (LogicalOr), `?? throw new X` → `?? new X` (Throw_), odstranění větve `match` (MatchArmRemoval) |
| **zabitý mutant** (killed) | aspoň jeden test spadl ⇒ testy tu změnu poznají. Dobře. |
| **přeživší mutant** (escaped) | všechny testy prošly ⇒ chování se dá změnit a nic to nepozná. **Tohle se řeší.** |
| **timeout** | testy s mutantem běžely moc dlouho (typicky nekonečná smyčka) — počítá se jako zabitý |
| **skipped** | mutant se vůbec nespustil. ⚠️ Není to přeživší. |
| **nepokrytý** (not covered) | řádek neprochází žádný test — mutant nemá co zabít |
| **MSI** (Mutation Score Indicator) | podíl zabitých ze všech vyzkoušených mutantů, v procentech. Vyšší = testy hlídají víc. |

Nástroj: **Infection 0.35.12** (PHP), konfigurace `infection.json5`. Jeden soubor:

```bash
vendor/bin/infection --filter=src/Engine/Action/BlockHandler.php --min-covered-msi=0 --threads=max --no-progress
```

BlockHandler trvá asi 20 minut. Opakovaná kontrola: `make check-mutation`, MSI nesmí klesnout pod `evidence/php_msi_baseline.txt` (83).

**Výchozí stav 8. 12. 2026** (celé `src/`): 12 336 mutantů, zabito 8 919, **přežilo 1 806** (Engine 1 084, AI 302,
DTO 296), timeout 26, MSI 83 %. Samotný BlockHandler 9. 12.: 1 304 mutantů, **150 přeživších**.

## 3. Proč přeživší vadí

Přeživší mutant ukazuje **místo v kódu, kde se dá změnit chování hry a žádný test to nezjistí**. Má jednu ze čtyř
příčin — a každá se řeší jinak:

### a) Chybí test požadavku → napsat test podle pravidel

Kód je správně, ale nic ho nehlídá. Příště ho někdo rozbije a nikdo si nevšimne.

- `withHasMoved(true)` → `withHasMoved(false)` na šesti místech (konec Multiple Block, Stab, pila, zpětný ráz pily,
  nepovedený Jump Up, nezaplatitelná rána v blitzu). Co by se stalo ve hře: útočník by po akci dostal nabídku
  **pohybu** — porušení „Each player may only perform one Action per turn“ (`rules_bb2016.txt` ř. 423-429).
  Test `BlokUzavreAktivaciTest` — šest situací, jedna na každé místo.
- `isProUsedThisTurn() === false` → `!== false` v Multiple Block: Pro se nesmí použít dvakrát za kolo
  (ř. 8381 „Once per turn“). Žádný test Pro v Multiple Block nebyl.
- Stab: brnění `0` → `-1` / `+1`. Testy házely brnění daleko od hranice (6 proti AV8), takže posun o jedna nic
  nezměnil. Nový test hází přesně na hranici: 8 proti AV8 drží, 8 proti AV7 prolomí.

### b) Kód je navíc → smazat (zjednodušit)

Mutant přežije, protože na tom kódu **nic nezávisí**. Správná oprava není test, ale odstranění.

- `turnoverPending`: pole stavu hry se v obou enginech **jen zapisovalo**, nikde nečetlo (PHP 21 zápisů, C++ 6).
  Odstraněno všude.
- Podmínka „útočník stojí **nebo** nemá pozici“: hráč mimo hřiště nikdy nestojí ⇒ druhá půlka je zbytečná.
- Regenerace útočníka se počítala zvlášť po `resolve(... regenerace: false)` — `resolve` to umí sám.
- Pouštění míče po Stabu měl vlastní větev pro hráče mimo hřiště, i když `handleBallOnPlayerDown` to zvládá.
- Pozitivní kontrola (oddíl 4), která **nespadla**, prozradila nadbytečné podmínky `isProFailed` a `isRerollUsed`.

### c) Ekvivalentní mutant → zapsat jako přeživší s důvodem

Změna nemůže ovlivnit výsledek v žádné situaci. Test napsat nejde (nebylo by co ověřit).

- `scoreBlockFace` ±1: hodnocení stran kostky je na škále ×10 (0, 30, 50, 90, 100…) a porovnávají se jen hodnoty
  z jednoho bloku. Posun o 1 pořadí nezmění. Zapsáno v knize u P339.
- Tolerance zaokrouhlení `<= 0.999` v BombTarget — zapsána jako přeživší (uživatel chtěl řešit jen cenu cíle).

Ekvivalentní mutant se **ukáže uživateli** a zapíše s důvodem — „neřešilo se“ a „nedá se“ se jinak za rok neodliší.

### d) Mutant odhalí skutečnou vadu → opravit podle pravidel

Nejcennější případ: při hledání, proč mutant přežil, se ukáže, že **kód je špatně**.

- **Dump-Off**: mutant na `isPassUsedThisTurn()` vedl k nálezu, že Dump-Off nefungoval, když tým obránce
  v **minulém** svém tahu přihrával (příznak se nuluje až na začátku jeho tahu). Pravidla ř. 8093-8103:
  Dump-Off není Pass Action. Starý test tu vadu dokonce **kódoval** — psal se podle kódu, ne podle pravidel.
- **P352 pořadí hodů**: mutant v odtlačení vedl k nálezu, že hráč v řetězu odtlačený do davu se zraňoval **před**
  rozhodnutím o follow-upu. Pravidla ř. 609-610: follow-up se rozhoduje „before any other dice rolls are made“.
  Opraveno v obou enginech.

## 4. Postup u jednoho přeživšího

1. **Přečíst diff mutantu** v logu (co přesně se změnilo).
2. **Zeptat se: co by se změnilo ve hře?** Ne „jak to otestovat“, ale „jakou situaci by to pokazilo“.
3. **Najít řádek pravidel** v `rules_bb2016.txt`. Test cituje pravidlo, ne kód.
4. Rozhodnout podle oddílu 3: test / smazat / zapsat jako ekvivalentní / opravit vadu.
5. **Test napřed musí spadnout.** Kostky volit tak, aby odlišily správné a špatné chování (hranice brnění, ne hod daleko od ní).
6. **Pozitivní kontrola**: mutant ručně vrátit do kódu (zálohu napřed), pustit test — **musí spadnout**.
   Kdyby prošel, test mutanta nezabije a je k ničemu. Pak kód obnovit a ověřit `cmp`.
7. `make check` celý zelený → commit → push → zápis do knihy a do „kde navázat“.
8. Co nejde jednoduše (rozhodnutí, ekvivalence, nová věc v enginu) → **ukázat uživateli příklad** a zeptat se.

## 5. Pasti, do kterých se už spadlo

| past | co se stalo | jak se vyhnout |
|---|---|---|
| **Skipped vypadá jako přeživší** | log má dvě číslované řady; druhá (od „Skipped mutants:“) nejsou přeživší | číst jen oddíl „Escaped mutants“ |
| **čísla řádků v logu stárnou** | po každé úpravě se řádky posunou; log je z běhu před úpravami | hledat podle textu diffu, ne podle čísla; po dávce oprav pustit Infection znovu |
| **test prošel i bez opravy** | kostky, na kterých se stará i nová mechanika shodnou | kostky na hranici; pozitivní kontrola |
| **test kóduje vadu** | Dump-Off: starý test potvrzoval špatné chování | test psát proti pravidlům, ne proti kódu |
| **„FixedDiceRoller: no more rolls“** | kostky došly ⇒ kód šel jinudy, než test čekal (Piling On v Multiple Block se nezeptal) | vypsat události a zjistit proč; tady: bez follow-upu je oběť 2 pole daleko, Piling On jde jen po Both Down / Stand Firm |
| **odpověď na otázku kouče** | výsledek po odpovědi nese jen události od otázky dál | ptát se na konkrétní událost (blok proti cíli 3), ne na počet všech |
| **pomalý test vypadá jako zaseknutý** | `LearningAIIntegrationTest::testZeroWeightsCompletesMatch` trvá 83-87 s | před zastavením změřit test sám a na starém kódu |
| **úpravy během `make check`** | výsledek běhu pak nedokazuje nic | během běhu jen číst; po úpravě nový běh |
| **text od AI o pravidlech** | „+2 ST obránci = −2 ST útočníkovi“ neplatí (počet kostek podle poměru, ř. 567, 631) | každé tvrzení ověřit v `rules_bb2016.txt`; web bývá edice 2020 |

## 6. Kde co je

- log běhu BlockHandleru: `var/infection_blockhandler_20261209.log`
- celkový log: `var/infection.log`
- kniha úkolů: `evidence/task_queue.md` řádek **P339** (přeživší zapsaní s důvodem), P352 (vada nalezená mutantem)
- zálohy před úpravami: `src/Engine/Action/BlockHandler.php.bak_p339bh*`
