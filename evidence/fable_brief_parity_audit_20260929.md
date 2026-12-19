# ZADÁNÍ — PONDĚLNÍ AUDIT PARITY PHP × C++ (první, 29.09.2026)

## 0. Proč

Uživatel 25.09.: *„kontrolu, jestli PHP a C++ jsou stejné — naplánuj pravidelné kontroly.“*
Máme DVA enginy: **PHP** (`src/`, v něm běží práce na pravidlech) a **C++** (`engine/src/`, v něm běží měření a trénink).
Od posledního auditu parity (24.08.) se pravidla opravovala **skoro jen v PHP** — 25.09. se takhle našly
dvě mezery, které měl uživatel za vyřešené: `holdsGround` (E18–E19) a **pohyb po bloku v Blitzu**
(C++ `7e8140a1` 07.09., PHP nikdy — E28).

## 1. Úkol

Pro **KAŽDÝ** commit v tabulce níž zjisti: **má druhý engine totéž chování?**
- commit v **PHP** ⇒ najdi odpovídající místo v `engine/src/` (C++) a rozhodni.
- commit v **C++** ⇒ najdi odpovídající místo v `src/` (PHP) a rozhodni.
- K tomu **C++ commity bez slova PRAVIDLA od 24.08.**, které mění chování hry (`git log --since=2026-08-24 -- engine/src/`) — projdi je stejně, jen stručně.

Postup u každého: `git show <hash>` → co přesně se změnilo a proč → najdi totéž v druhém enginu (`grep`, čtení) →
verdikt. **Nečti jen název commitu** — ten bývá zkratka.

Verdikt je jeden z:
- **SHODNÉ** — druhý engine se chová stejně (uveď soubor:řádek, kde to vidíš).
- **CHYBÍ** — druhý engine má staré / jiné chování (uveď soubor:řádek a v čem se liší).
- **NEMÁ SMYSL** — druhý engine danou věc vůbec nemá (skill, akce, událost neexistuje) — i to je nález, napiš co chybí.
- **NEJDE ROZHODNOUT ČTENÍM** — napiš, jaký krátký test by to rozhodl.

Pravidlo, když je potřeba: `rules_bb2016.txt` (hrajeme **BB2016**, ne CRP) — cituj číslo řádku.

## 2. Commity k projití

| commit | datum | engine | název |
|---|---|---|---|
| `b1b6e1a2` | 2026-09-25 | PHP | PRAVIDLA: Blood Lust -- krmeni az na konci akce, Block -> Move (balik E, E25) |
| `de999635` | 2026-09-25 | PHP | PRAVIDLA: Regeneration az PO lekarnikovi a jen jednou (balik E, E26) |
| `12c80e11` | 2026-09-25 | PHP | PRAVIDLA: Hypnotic Gaze -- Agility roll a konec efektu dalsi akci (balik E, E21+E22) |
| `aa1900b8` | 2026-09-25 | PHP | REFAKTOR+PRAVIDLA: odtlaceni vc. retezu na jednom miste (BlockHandler::odtlacit) |
| `76c82c28` | 2026-09-25 | PHP | PRAVIDLA: kdo drzi pole -- Take Root a Stand Firm (balik E, E18, E19, E20b) |
| `07c74be6` | 2026-09-25 | PHP | PRAVIDLA: Ball & Chain -- blok podle sily, lezici odtlacit + brneni, follow-up (balik E, E14+E15) |
| `5239c9d3` | 2026-09-25 | PHP | PRAVIDLA: Ball & Chain -- sablona vhazovani, dav, zraneni bez brneni (balik E, E12+E13+E16) |
| `ff7bbc41` | 2026-09-25 | PHP | PRAVIDLA: Bombardier -- sedm rozporu s pravidly (balik E, E10) |
| `548e1940` | 2026-09-25 | PHP | PRAVIDLA: Always Hungry -- dva hody, smrt, rozptyl z pole obeti, fumble (balik E, E9) |
| `2c1d33c8` | 2026-09-25 | PHP | PRAVIDLA: No Hands nezachytava prihravky (balik E, E8) |
| `1c13cfb4` | 2026-09-25 | PHP | PRAVIDLA: Secret Weapon -- vylouceni kazdeho, kdo v drivu hral (balik E, E7) |
| `abe178a6` | 2026-09-25 | PHP | PRAVIDLA: pila nejde s Multiple Block (balik E, E3) |
| `63674802` | 2026-09-25 | PHP | PRAVIDLA: faul pilou -- +3 k brneni a hod na zpetny raz (balik E, E4) |
| `da249887` | 2026-09-25 | PHP | PRAVIDLA: Chainsaw -- nositel pily srazeny => souper +3 k brneni (balik E, E5) |
| `cc1c8e13` | 2026-09-25 | PHP | PRAVIDLA: Chainsaw -- +3 k brneni zasazeneho a turnover pri zpetnem razu (balik E) |
| `85554efd` | 2026-09-24 | PHP | PRAVIDLA: Sweltering Heat -- D6 za kazdeho hrace na konci drivu (balik G, 4/4) |
| `7af06492` | 2026-09-24 | PHP | PRAVIDLA: na hriste smi jen 11 hracu, zbytek je lavicka (balik G, 3/4) |
| `cf56f663` | 2026-09-24 | PHP | PRAVIDLA: tabulka nasledku D68 -- smrt uz muze nastat (balik G, 2/4) |
| `7d26b634` | 2026-09-24 | PHP | PRAVIDLA: surf -- "Stunned" jde do REZERV, ne na hriste (balik G, 1/4) |
| `e2d06d9f` | 2026-09-21 | PHP | PRAVIDLA: TTM -- -1 k hodu, jen quick/short a fumble na PUVODNI pole |
| `d9610ce3` | 2026-09-21 |  C++ | PRAVIDLA (C++): po neuspesnem Pro jde tymovy prehoz na HOD PRO, ne na kostky bloku |
| `a96213f7` | 2026-09-21 | PHP | PRAVIDLA: Dirty Player je VOLBA zbroj/zraneni; Break Tackle jen 1x za kolo a jen kdyz pomuze |
| `4bdf1438` | 2026-09-21 | PHP | PRAVIDLA: tymovy prehoz u chytani po odskoku (vcetne prehozu HODU PRO) |
| `511fb0c7` | 2026-09-21 | PHP | PRAVIDLA: TTM -- presny i nepresny hod rozptyluje hrace TRIKRAT |
| `366052b4` | 2026-09-21 | PHP | PRAVIDLA: faul -- dublet se cte i na hodu na ZRANENI, nejen na brneni |
| `06ad0307` | 2026-09-21 | PHP | PRAVIDLA: Pro u chytani po odskoku a vhazeni; prehoz z Catch uz neni potichu |
| `b564e0d8` | 2026-09-21 | PHP | PRAVIDLA: hozeny NOSIC v davu vrati mic vhazenim, misto aby mic zmizel |
| `a4fa5377` | 2026-09-21 | PHP | PRAVIDLA: Dodge prehodi jen JEDEN neuspesny uhyb za kolo |
| `4e597197` | 2026-09-18 | PHP | PRAVIDLA: throw-in sablonou + 2D6, chytani/odskok, znovu od posledniho pole; nosic v davu a odskok na leziciho |
| `93368066` | 2026-09-18 | PHP | PRAVIDLA: interaktivni prehoz jen z nabidky; Hail Mary zapise tymovy prehoz |
| `e8d8f263` | 2026-09-18 | PHP | PRAVIDLA: Pro 1x za kolo a kostka nejvys 1x prehozena; Sure Feet 1x za kolo |
| `55f0e52f` | 2026-09-18 | PHP | PRAVIDLA: nepresna prihravka se rozptyluje 3x po jednom poli, ne 1 smer x min(3, D6) |
| `f004636a` | 2026-09-16 | PHP | PRAVIDLA: faul -- asistence misto pausalniho +1, a vylouceni je turnover |
| `66129d0d` | 2026-09-16 | PHP | PRAVIDLA: tymove prehozy se o polocase vraci na vychozi pocet |
| `0f3ce152` | 2026-09-16 | PHP | PRAVIDLA: hod na navrat KO hracu i po touchdownu, nejen o polocase |
| `e7bc89a4` | 2026-09-16 | PHP | PRAVIDLA: vytlaceni do publika nema zadny modifikator zraneni (+1 odstraneno) |
| `93ec0fd9` | 2026-09-15 | PHP | PRAVIDLA: tri kostky bloku az pri VICE nez dvojnasobne sile, ne pri dvojnasobku |
| `f8ac68f9` | 2026-09-15 | PHP | PRAVIDLA: Thick Skull byl podle jine edice -- v BB2016 je to "modifikovana 8 = Stunned", bez kostky navic |
| `98ea8bc2` | 2026-09-15 | PHP | PRAVIDLA: tabulka vykopu -- vysledky 7 a 8 byly prohozene (Changing Weather / Brilliant Coaching) |
| `6c5b02fb` | 2026-09-15 | PHP | PRAVIDLA: tabulka pocasi -- pekne pocasi padalo v 16/36 hodu misto 30/36, vanice 3x casteji |
| `2d57bcbd` | 2026-09-15 | PHP | PRAVIDLA: ve vanici jen quick a short prihravky (a Hail Mary vubec) |
| `d2aa8191` | 2026-09-15 | PHP | PRAVIDLA: Disturbing Presence pusobi i lezici a omraceny |
| `719b9d58` | 2026-09-15 | PHP | PRAVIDLA: fumble prihravky je "1 nebo mene PO modifikaci", ne jen prirozena 1 -- a Safe Throw si mic udrzi |
| `20eec447` | 2026-09-15 | PHP | PRAVIDLA: Safe Throw -- hazi HAZEC na svou AG, ne zachycujici znovu; Very Long Legs ho vypina |
| `ee2895fc` | 2026-09-15 | PHP | PRAVIDLA: intercepce -- chybely zony, dest, Disturbing Presence, Extra Arms, Nerves of Steel a podminka zony |
| `885ca03b` | 2026-09-15 | PHP | PRAVIDLA: zvedani mice -- Nerves of Steel tam nepatri, Big Hand ignoruje i dest |
| `92310ea2` | 2026-09-15 | PHP | PRAVIDLA: pocasi davalo postih tam, kam nepatri -- dest a vanice u prihravky, vanice u chytani a zvedani |
| `cf404434` | 2026-09-14 | PHP | PHP37 (1. krok) + PRAVIDLA: skill Pass se pocital dvakrat |
| `a415e305` | 2026-09-14 | PHP | PRAVIDLA: Mighty Blow je VOLBA, ne pevny bonus na brneni -- a tenhle SEPNE |
| `2478fa66` | 2026-09-14 | PHP | PRAVIDLA: dve latentni vady -- Stunty a Mighty Blow u Stab/Chainsaw |
| `6ce639b6` | 2026-09-11 | PHP | OPRAVA MOJI OPRAVY PHP17 + zakotveno pravidlo "lezici nechyta mic" |
| `a06b730a` | 2026-09-11 | PHP | PRAVIDLA/PHP: hand-off a TTM vyhlasovaly turnover, kdyz ho katalog nezna |
| `37e994e5` | 2026-09-11 | PHP | PRAVIDLA/PHP: neuspesny gaze NENI turnover + obet se nepocita do modifikatoru |
| `a0cca481` | 2026-09-11 | PHP | PHP/PRAVIDLA: Wild Animal podle textu + blitz mimo dosah uz nehazi vyjimku |
| `3f22ecc6` | 2026-09-10 |  C++ | PRAVIDLA: dodge se hazi pri VYSTUPU z tacklezony, ne pri vstupu |
| `cba02b4e` | 2026-09-10 |  | A1 Leap: zmereny PRILEZITOSTI -- premisa "preskoceni zdi" se nepotvrdila |

Známé otevřené mezery (neověřovat znovu do hloubky, jen potvrdit stav): **E28** pohyb po bloku v Blitzu (PHP chybí) ·
**E18/E19** holdsGround / Take Root (dnes opraveno v PHP — má to C++?).

## 3. Tvrdá omezení

⛔ **NEOPRAVUJ KÓD. Nic neměň v `src/` ani `engine/`. Nekompiluj, nespouštěj hry ani testy.** Je to audit ČTENÍM.
⛔ Nepiš do `evidence/task_queue.md` — řádky do knihy jen navrhni ve výstupu, zapíše je hlavní sezení.
Smíš psát **jen** do souboru `evidence/parity_audit_20260929.md`.

## 4. Výstup — `evidence/parity_audit_20260929.md`

Založ ho jako **první akci** (kostra + seznam commitů s `[ ]`) a po **každém** commitu dopiš výsledek a odškrtni `[x]`.
1. **Nahoře souhrn:** kolik SHODNÉ / CHYBÍ / NEMÁ SMYSL / NEJDE ROZHODNOUT.
2. **Tabulka:** `commit | co se měnilo (1 věta) | druhý engine: soubor:řádek | verdikt | dopad na měření (vysoký/střední/nízký)`.
3. **Navržené řádky do knihy** pro každé CHYBÍ ve tvaru: `| **P??** | PORT do C++/PHP: <co> | commit <hash> | OTEVŘENO |`.
4. **Pořadí** CHYBÍ podle toho, jak moc mění výsledky her v C++ (tam se měří).
5. Poslední řádek souboru, až budeš úplně hotov: **HOTOVO**
