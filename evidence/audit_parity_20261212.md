# AUDIT PARITY PHP × C++ — 12.12.2026 (páteční kontrola, posunuto na sobotu)

Rozsah: (a) `git log --since=2026-11-20 --grep=PRAVIDLA` = **22 commitů** (`7219eea5` měsíční review 3.12. … `52673d6a` P365);
(b) commity `P339` od 9.12. = 38, z toho **28 sahá do kódu pravidel** (`src/Engine|DTO|Enum|Roster`, `engine/src|include`),
3 jsou zároveň v (a) (`a47153ad`, `acb2c4a0`, `006b7ddb`) ⇒ **25 navíc**. Celkem **47 auditovaných commitů**. Zbylých 10 P339
(`22328a4e`, `c33cf9cc`, `10df8b20`, `2cf26f19`, `9be6cac6`, `36e3a8a1`, `9b4835a9`, `22cc06ae`, `7efb8ffb`, `53ed8edc`)
mění jen testy, kniha nebo infrastrukturu testů — mimo rozsah.
Audit čtením diffů a kódu v HEAD `37b48090`; **nic se nepřekládalo ani nespouštělo**. Čísla řádků PHP jsou z HEAD
(`git show HEAD:…`). ⚠️ Pracovní strom má necommitnuté změny jiného běhu (P363 krok 4 — otázka kouči u Pass Block,
`PassBlockResolver.php`, `PendingVolbaDTO`, `VolbaQuestion` …) — **neauditováno**, patří do příštího auditu.
Pravidla: `rules_bb2016.txt`. Klasifikace: SHODNÉ / CHYBÍ V C++ / CHYBÍ V PHP / NEMÁ SMYSL (jen UI kouče-člověka, AI, nástroje).

## Změny pravidla nebo herního výsledku — protějšek ověřen

| commit | engine | co se mění | druhý engine | stav |
|---|---|---|---|---|
| `52673d6a` P365 | oba | Hráč s Ball & Chain nesmí Diving Tackle, Frenzy, Kick-Off Return, Leap, Pass Block, Shadowing (ř. 7832-7834). | PHP `MatchPlayerDTO.php:279` `smiPouzit` (seznam 6 skillů) × C++ `player.h:118` `canUseSkill` (týchž 6). Použití 1:1: Diving Tackle −2 k úhybu PHP `TacklezoneCalculator.php:152` × C++ `helpers.cpp:175`; Shadowing PHP `MoveHandler.php:406` × C++ `move_handler.cpp:83`; Kick-Off Return PHP `KickoffResolver.php:600` × C++ `kickoff_handler.cpp:405`; Pass Block PHP `PassBlockResolver.php:55` × C++ `pass_handler.cpp:205`. Položení DT hráče: PHP `MoveHandler.php:346` (C++ položení nemá vůbec — známé N3, viz níže). Grep ostatních `hasSkill` těch 6 skillů v obou enginech: žádné další použití. | **SHODNÉ** |
| `201d9d6d` + `8e618a3a` + `ae7adca0` P363 | oba | Pass Block podle ř. 8338-8360: každý hráč s Pass Block (id vzestupně), jen stojící, ≤ 3 kroky po volných polích jen do legálního cíle (pozice k zachycení / prázdné cílové pole / zóna na házeči či chytajícím, ř. 8347-8350), úhyb ze zón, Tentacles drží, pád = sražen na poli úhybu; po změření, před zachycením (ř. 8343-8344); ne bomba, ne Hail Mary. | PHP `PassBlockResolver.php:50-74` (smyčka), `:81-103` (hodnota cíle), `:112-141` (BFS 3 kroky, `h·s − 5·(1−s)`, jen > zůstat), `:144-149` (šance úhybu, Dodge jako dva pokusy), `:158-184` (`MoveHandler::uhyb` `MoveHandler.php:278`, týmový přehoz jen ve vlastním tahu) × C++ `pass_handler.cpp:148-221` (tytéž konstanty 10/3/2/1/5, `passBlockPath` BFS, `resolveFreeStep` `move_handler.cpp:111-136`: Tentacles, Break Tackle, Dodge/Pro/týmový přes `teamRerollAllowed` `helpers.cpp:760-762` = jen tým na tahu, pád + brnění, Shadowing). Legální „pozice k zachycení“ jedním místem: PHP `PassResolver::smiZachytit` `:350` × C++ `canInterceptAt` `pass_handler.cpp:57-64` (stojí, zóna, ruce, blíž oběma koncům, pravítko ≤ 4/4); cíl zachycení PHP `:298` × C++ `interceptionTarget` `:47-55` (stejné modifikátory). Volání: PHP `PassResolver.php:101` (po Hail Mary návratu, tj. jen normální přihrávka) × C++ `pass_handler.cpp:299` (za větví Hail Mary). Bomba Pass Block nespouští v žádném (jediná volání výše). Rozdíly jen známé: PHP i proti Dump-Off (`PassResolver.php:484`) — C++ Dump-Off nemá (P311); úhyb s Diving Tackle — C++ DT hráče nepokládá (N3). | **SHODNÉ** (mimo známé P311, N3) |
| `aafa4f06` P362, `42077755` | PHP | Dump-Off jen rychlá přihrávka, smí se zachytit (ř. 8094-8098); nezávisí na přihrávce týmu v minulém tahu (ř. 8093-8103); `d7bd08ec` Dump-Off bere i Safe Throw. | C++ Dump-Off nemá vůbec — **známé P311**. | **CHYBÍ V C++ (známé P311)** |
| `006b7ddb` P361 | C++ | Kick jen hráč mimo lajnu a křídla (ř. 8207-8209). | C++ `kickoff_handler.cpp:367-375` (`STANDING`, Kick, `!isInWideZone`, `x != losXOf`) × PHP `KickoffResolver.php:696-715` `kopac` (totéž). Křídla stejně: PHP `Position::isInWideZone` y < 4 nebo ≥ 11 × C++ `position.h:25-27`. Půlení dolů obě (`intdiv` × `dist / 2`). | **SHODNÉ** (C++ srovnáno podle PHP) |
| `57c8ed30` P359 | PHP | Kick-Off Return před tabulkou, jen míč v přijímající polovině, kandidát mimo lajnu a zóny, BFS ≤ 3 kroky ve vlastní polovině, ze zóny dál ne; AI nejbližší kandidát na nejlepší pole (blíž míči, pak mimo zónu), jen když je lepší než stát (ř. 8249-8256). | PHP `KickoffResolver.php:70` (podmínka; `isInReceivingHalf` zahrnuje „na hřišti“), `:595-640`, `:649-676`, klíč `:679-682` × C++ `kickoff_handler.cpp:506-507`, `:121-163`, `:401-446` (klíč `2·d + zóna` = lexikograficky totéž). Otázka kouči: PHP jeden seznam hráč+pole (P364), C++ dvě otázky kdo/kam (P200) — **známé, jen UI**. | **SHODNÉ** (PHP srovnáno podle C++) |
| `0988a7c6` P360 | PHP | Touchback jen stojícímu bez No Hands; AI Sure Hands, pak nejhlubší od lajny kopajících; nikdo ⇒ míč doprostřed poloviny (6/19, 7), z obsazeného pole odraz (ř. 280-282, 8318-8320, 857-858). | PHP `KickoffResolver.php:562-586` (klíč [SureHands, \|x − lajna\|]) × C++ `kickoff_handler.cpp:45-64` (skóre \|x − lajna\| + 100·SureHands — stejné pořadí, shoda = první v pořadí). | **SHODNÉ** (PHP srovnáno podle C++) |
| `cf0352c2` P357 | PHP | Tabulka zná místo dopadu: High Kick (ne v zóně, ne No Hands, jen volné pole v přijímající polovině; AI Catch > AG > blízkost), Quick Snap (stojící mimo lajnu krok k dopadu, nejbližší napřed, jen volné pole), poryv D8 o pole při „Nice“ jen pro míč mířící do přijímající poloviny (ř. 1300-1306, 1318-1320, 1327-1333; FAQ ř. 9315-9317). | PHP `:277-311`, `:391-420`, `:202-207` × C++ `kickoff_handler.cpp:206-218`, `:225-245`, `:339-342`. Pořadí kostek v tabulce stejné (počasí 2D6, pak D8). | **SHODNÉ** (PHP srovnáno podle C++) |
| `e4a9ca4c` P358 | PHP | Blitz!: bonusové kolo kopajících s míčem ve vzduchu; příznaky kola bez posunu ukazatele; hráči v zóně soupeře `hasActed`; konec kola (i turnoverem) ⇒ dopad míče a kolo přijímajících; TD z dopadu posune ukazatele jako výkop (ř. 1334-1341, 997-1004). | PHP `KickoffResolver.php:431-450`, `TeamStateDTO.php:251` `resetForBonusTurn`, `EndTurnHandler.php:33-40`, `ActionResolver.php:171` (`priVykopu`), `GameFlowResolver.php:107` × C++ `kickoff_handler.cpp:252-262` (`resetForNewTurn` v C++ ukazatel nehýbe — `team_state.h:36-42`), `turn_handler.cpp:34-41`, `action_resolver.cpp:25` (`endTurn` → `resolveKickoffLanding`), `finishKickoff` `kickoff_handler.cpp:381-397` (TD kopajících +1 / přijímající −1). Otočení omráčených kopajících na konci bonusového kola i reset Pro: obě (`turn_handler.cpp:22-26`, `:35` × `EndTurnHandler.php:29`, `GameState::resetPlayersForNewTurn`). Volba AI v kole (pod míč) — jen AI. | **SHODNÉ** (PHP srovnáno podle C++) |
| `750afa34` P353 | PHP | Oba týmy 8 kol: `turnNumber` = začatá kola, výkop přijímajícímu +1 (před tabulkou); Riot obě značky (7. kolo zpět, nehrál vpřed, jinak D6), kopající ne pod 0 (ř. 1034, 406-409, 1284-1296). | PHP `SetupHandler.php:168`, `KickoffResolver.php:237-259` × C++ `kickoff_handler.cpp:469` (++ před tabulkou), `:168-178` (Riot týž vzorec). | **SHODNÉ** (PHP srovnáno podle C++) |
| `01010efd` P354 | PHP | Po touchdownu kope skórující (ř. 1014-1015). | PHP `GameFlowResolver.php:171` × C++ `game_simulator.cpp:576`, `:771`. | **SHODNÉ** |
| `ec7355d0` P355 | PHP | Ukazatel kol při TD mimo vlastní kolo (+1 skórujícímu), po turnoveru se skórováním ve vlastním kole soupeř −1; tah AI po turnoveru TD kontroluje (ř. 997-1004). | PHP `GameFlowResolver.php:107-128`, `ActionResolver::dohratAkci` × C++ `action_resolver.cpp` ~689-701 (`mover`, `turnoverPassedTheTurn` — tytéž tři větve). | **SHODNÉ** |
| `a47153ad` P339 R6 | PHP | Konec rozestavení: na čáře `min(3, k dispozici)` (ř. 257-259). Commit: „C++ rozestavení nevaliduje (čáru plní první) — převod netřeba.“ | ⛔ **Tvrzení o C++ neplatí** — C++ obsazuje napřed NEJHLUBŠÍ sloty, pak čáru (`game_simulator.cpp:276-285`). Viz **nález 1**. | **CHYBÍ V C++ (nález 1)** |
| `acb2c4a0` P339 krok 13 | oba | GFI 2+, vánice 3+ na jednom místě; Sure Feet 1× za kolo, po něm nic, jinak Pro → týmový (ř. 1701-1703, 1489-1491, 8540-8542, 925-927); PHP šance GFI v nabídce tahů i za vánice (dřív natvrdo 5/6). | PHP `GfiRoll.php:27` + `hodit`, `RulesEngine.php:530` × C++ `helpers.cpp:90-92` `gfiTarget`, `move_handler.cpp:213`, `:338`, pathfinder + `gfiSequenceFailProb`. | **SHODNÉ** |
| `91856240` P339 | oba | Cíl hodu na AG `clamp(7 − AG − mod, 2, 6)` na jednom místě (ř. 445-449); bez změny chování (commit: stejné zápasy). | PHP `AgilityRoll::cil` × C++ `helpers.cpp:83-85` — týž vzorec. | **SHODNÉ** |
| `d7bd08ec` P339 P1, `3e7bd18c` P2 | oba | Pravítko jen kolmá vzdálenost (ekvivalent podle výčtu poloh); výběr zachycujícího klíčem [cíl, bez Catch, id]. | PHP `PassResolver.php:330-345`, `vzdalenostOdCary4` × C++ `pass_handler.cpp:17-21`, `:66-82` (shoda: Catch, pak nižší id). | **SHODNÉ** |
| `f42b0511` P352 | oba | Hody odtlačení až po follow-upu i v řetězu — dav (vhazování + zranění) a odraz volného míče pod odtlačeným, v pořadí vzniku (ř. 609-610). | PHP `BlockHandler.php:1601-1602` + `dokoncitOdlozene` `:1734` × C++ `block_handler.cpp:632-652` (`OdlozenyHod`, `dokoncitOdlozene`), volání `:1682`, `:1720`. Dohánění chycení ve follow-upu odstraněno v obou. B&C hází hned v obou. | **SHODNÉ** |
| `7219eea5` měsíční review | oba | PHP: Claw ne u Stab a pily (ř. 8018-8022, 8494-8496, 7997-8004); C++: ležící Treeman, který zakoření při MOVE jinam, vstane a zůstane (ř. 8583-8584, 8575-8578); PHP: propadlý Big Guy na bombě nebere Pass (ř. 7949-7951). | C++ Stab/pila `block_handler.cpp:1226-1282` `hasClaw` nenastavuje (jen `:1584`, `:1756` v bloku). PHP Take Root `MoveHandler.php:149` (zakořeněný jen vstane) × C++ `action_resolver.cpp` (`standUpAttempt` bez podmínky cíle). Bomba: C++ `consumeDeclaredTeamAction` `action_resolver.cpp:35-45` bombu nemá × PHP `ActionResolver.php:221-223`. | **SHODNÉ** (každá polovina srovnána podle druhého enginu) |
| `71e4510f` P350 | PHP | AI kouči nestaví zkolabované v Sweltering Heat (ř. 1477-1481). | PHP `Formation.php:25` × C++ `game_simulator.cpp:181-184` (`takeAvailability`, `!outNextSetup`). | **SHODNÉ** |
| `3276925a` P351 | PHP | Cena hráče (ř. 2513-2525) a váha bomby × cena / 50 tis. | Ceny: test `RostersMatchCatalogTest` (TV1500 PHP = C++ u 6 ras). Bomba PHP `BombTarget` × C++ `helpers.cpp:443` (`cost / 50.0`, cena v tis.). Výběr cíle bomby je volba AI. | **SHODNÉ** (část bomba = AI) |
| `faa14551` P339 B1, `1194378f` krok 21 | PHP | B&C: zranění z davu i ze sražení jedním hodem na zranění, Stunned = KO, z davu vždy mimo hřiště (ř. 7815-7816, 7827-7830). | C++ `ball_and_chain_handler.cpp:47-53` (`injureBnC`), dav `:172` → `resolveCrowdSurf` → `resolveInjuryRoll`, kde B&C Stunned → KO (`injury.cpp:53-57`). | **SHODNÉ** |

## Bez vlivu na pravidla — NEMÁ SMYSL

| commit | co |
|---|---|
| `4696ea1b` P351 | kategorie 4 skillů v `seed.php` (postup hráče na webu); C++ kategorie skillů nevede |
| `42852dca` | agenti recenzentů + CLAUDE.md (grep zachytil slovo v těle commitu) |
| `0ab6d597` K1 | událost Kick nese id kopajícího (záznam), `?? throw` místo nedosažitelných výchozích hodnot |
| `37b48090` B2, `e23cb65a` krok 18, `e70955b5` krok 22, `8ce30d2b` krok 19, `1efa082c` krok 17, `81611179` krok 12, `ca7f0a47`, `4e350ade` | refaktor BlockHandler / BallAndChainHandler bez změny výsledku (sdílené kostky bloku, mrtvá `POW`, `$dx <=> 0`, Regenerace jednou cestou, `pastFace`, `requirePosition`, Foul Appearance jedním místem — C++ ho má v Block, Blitz i MB `block_handler.cpp:1211`, `:1856`, `:1897`); commity uvádějí testy s pozitivní kontrolou |
| `510086d2` krok 15 | validace vstupu volby kostky (`followUp` jen boolean, index) — API webu |
| `1f0e4f8d` R1, `3d3ee93d` R3, `5039a1dd` R4, `49517c89` R5, `4c51b399` R7, `63bba020` R8, `66685dc4` R10 | refaktor `RulesEngine` (validace, nabídka) bez změny chování; závislosti v konstruktoru |
| `5f0cfaa6` K5, `25d4ee17` K2, `3f9637c6` K3 | refaktor KickoffResolver (klíče řazení = totéž pořadí, `lajna()`), testy — pravidlová část zahrnuta výš u P357/P359 |

## Nálezy

### Nález 1 — C++: při málo hráčích nestaví na čáru, kolik jde (DROBNÉ)

- **Chybný engine:** C++.
- **Pravidlo:** ř. 318-319 „At least three players must be set up next to the half way line, on the line of scrimmage.“;
  ř. 257-259 „If you cannot set up 3 players on the Line of Scrimmage you must either concede the match, or carry on playing
  by placing as many players on the line of scrimmage as possible.“
- **C++:** `engine/src/game_simulator.cpp:276-280` obsadí napřed **nejhlubší** sloty formace (nejlepším nosičem), teprve
  `:281-285` čáru (`dx == 0`), pak zbytek. Nejhlubší sloty: obranná formace kopajících 2 (`:53` `{-5, 5}, {-5, 9}`), tlaková
  1 (`:77`), přijímající 1 (`:101`). Kontrola počtu na čáře v C++ není (rozestavení nevaliduje nic).
- **PHP (správně):** `src/Engine/Formation.php:58-70` a `SetupHandler.php:223-245` mají čáru jako první pozice a
  `Formation::place` plní v pořadí; `RulesEngine.php:1150-1152` (HEAD) chce `min(3, k dispozici)`.
- **Scénář:** kopající tým proti pomalému soupeři (obranná formace) má po zraněních k dispozici 4 hráče ⇒ C++: 2 na
  `dx = −5`, jen 2 na čáře (pravidlo: 3). Přijímající se 3 hráči ⇒ 1 hluboko, 2 na čáře (pravidlo podle ř. 257-259 a
  výkladu uživatele 10.12.: všichni 3). Stejná situace v PHP: 3 na čáře.
- **Dosah:** soupiska C++ má 13 hráčů (`game_state.h:28-30`, lavička 2) ⇒ nastane až při 9 (kopající) resp. 10
  (přijímající) hráčích mimo hru — v měřených hrách prakticky nikdy. Vada je ale zapsaná jako „převod netřeba“ v `a47153ad`
  a týká se pravidla, ne volby.
- **Oprava (návrh, neprovedeno):** v `buildTeam` obsadit čáru (nejvýš 3 sloty `dx == 0`) PŘED nejhlubším slotem, nebo
  nejhlubší slot obsadit jen tehdy, když `nAvail > 3`. Test: 4 a 3 dostupní ⇒ `min(3, nAvail)` na `losX`.
- **Návrh řádku do knihy:** „C++: `buildTeam` při ≤ 4 dostupných staví nejhlubší slot před čárou — ř. 318-319, 257-259
  (audit 12.12.; PHP správně od R6 `a47153ad`)“.

### K ověření

- žádné otevřené — každý řádek tabulky výš je ověřen čtením kódu v obou enginech.

## Známé otevřené (znovu nehlásím jako nové)

- **P311** — C++ nemá Dump-Off ⇒ P362, `42077755` a Pass Block proti Dump-Off (P363 krok 2) jsou jen v PHP. Návratová
  hodnota C++ `resolvePassBlock` („sražen ve vlastním tahu“) zatím nevyužitá.
- **P364 / P200** — otázky kouči-člověku jsou v každém enginu vlastní (PHP Kick-Off Return jako jeden seznam; C++ kdo a kam).
  P363 krok 4 (otázka u Pass Block) je rozpracovaný v pracovním stromu, necommitnutý.
- **T5.20** — latentní dovednosti C++ (Animosity: PHP hází Animosity před Pass Block `PassResolver.php` ř. 56-70, C++ ji
  nemá; Leader); Pass Block v C++ je nově implementovaný, ale soupisky C++ ho nemají.
- **N3** (`evidence/fable_movement_parity_20260824.md`) — C++ Diving Tackle jen −2, DT hráče nepokládá (`helpers.cpp:166-178`
  komentář „⚠️ NEUPLNE“); od P363 se to týká i úhybu při Pass Block (`resolveFreeStep`). PHP pokládá jen po úspěšném úhybu
  a na jeho vlastním poli, −2 automaticky (`MoveHandler.php:344-354`, `TacklezoneCalculator.php:152`) — zapsáno už
  v `audit_pravidla_20260915.md` ř. 43. Ř. 8072-8085. Latentní: v PHP i C++ jen Lizardmen Saurus Blitzer (`Catalog.php:304`,
  `roster.cpp:419-420`), mimo měřené sestavy.
- Poznámka z 19.11. trvá: C++ `resolveBlock` / `resolveMultipleBlock` sousedství nekontrolují (PHP ano), legalitu drží nabídka.
- Hranice poločasu po TD: PHP `hasRemainingTurns` (kterýkoli tým < 8, `GameFlowResolver.php:427`) × C++ výkop jen když
  přijímající < 8 (`kickoff_handler.cpp:448-477`) — tvarem jiné, ale rozdíl by vyžadoval přijímající 8 a kopající < 8 po TD;
  rozebráno: běžně nenastane (skórující má vždy aspoň tolik kol jako soupeř; ořez Riotu na 0 se kopajícího s 0 koly po TD
  týkat nemůže). Nehlásím.

## Výsledek

**1 nová neshoda: nález 1 (C++, drobné) — rozestavení při ≤ 4 dostupných hráčích nedá na čáru, kolik jde.** Všechny ostatní
pravidlové změny období jsou dvojité (P365, P363, P352, GFI, AG) nebo srovnávají jeden engine podle druhého: PHP podle C++
(P353, P354, P355, P357, P358, P359, P360), C++ podle PHP (P361, Take Root v review 3.12.). Jen v PHP zůstává Dump-Off (P311).
Nový řádek do knihy: **nález 1** (návrh výš). Příští audit: necommitnutá otázka kouči u Pass Block (P363 krok 4) — PHP volba
cesty se v ní mění na „nejbezpečnější cesta do zvoleného cíle“, C++ `passBlockPath` volí cestu podle očekávané hodnoty;
po commitu porovnat.

HOTOVO — 47 commitů (22 PRAVIDLA + 25 P339 s kódem pravidel): SHODNÉ 22 commitů (18 řádků tabulky), CHYBÍ V C++ 3 commity
(`aafa4f06`, `42077755` — známé P311; `a47153ad` — nález 1), CHYBÍ V PHP 0, NEMÁ SMYSL 22 commitů. Nové neshody: 1 (drobná).
