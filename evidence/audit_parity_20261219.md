# AUDIT PARITY PHP × C++ — 19.12.2026 (sobotní kontrola)

Rozsah: `git log 20f8650c..3b1d1c9e` = **18 commitů**. Auditováno **16**: 11 s `PRAVIDLA` v předmětu (`418a54d4`, `d0dc9300`,
`6131ef1d`, `abed50cb`, `10575f93`, `7650bb46`, `3a1c183d`, `8ad42996`, `fd77792b`, `498921e6`, `031d3590`), 3 bez slova
`PRAVIDLA`, ale s kódem pravidel (`97b6647a` review 12.12. — M2 `smiPouzit`/`canUseSkill`; `d24da69a` P367 — volba cesty
Pass Block; `e12dec78` P378 SOUPISKY — skilly a ceny TV1500) a 2 AI commity, které mění herní výsledek (`7dd2d1a8` P379,
`3b1d1c9e` P379b). **Vyřazeny 2**: `3f0650e7` (CLAUDE.md, Makefile, plán kontrol — přesun na sobotu), `5d9002dd` (hláška
pre-commit hooku) — žádný kód `src/Engine|DTO|Enum|Roster`, `engine/src|include`.
Audit čtením diffů a kódu v HEAD `3b1d1c9e`; nic se nepřekládalo ani nespouštělo (v repu souběžně běží testy jiného agenta).
Pracovní strom: jen `composer.lock` a zálohy `*.bak*` — necommitnuté změny pravidel nejsou.
Pravidla: `rules_bb2016.txt`. Klasifikace: SHODNÉ / CHYBÍ V C++ / CHYBÍ V PHP / NEMÁ SMYSL (jen UI kouče-člověka, AI, nástroje).

## Změny pravidla nebo herního výsledku — protějšek ověřen

| commit | engine | co se mění | druhý engine | stav |
|---|---|---|---|---|
| `418a54d4` P368 | C++ | Při < 11 dostupných napřed `min(3, n)` na čáru, pak nejhlubší slot (ř. 318-319, 257-259). Oprava nálezu 1 z 12.12. | C++ `game_simulator.cpp:280-284` (smyčka jen při `nAvail < STARTERS`, sloty `dx == 0`), nejhlubší slot přeskočí obsazené `:285-289`. Čáry všech formací mají ≥ 3 sloty `dx == 0` (`:24-110`). PHP `Formation.php` / `SetupHandler.php` čára první (beze změny). Tvrzení commitu ověřeno. | **SHODNÉ** (C++ srovnáno podle PHP; nález 1 z 12.12. uzavřen) |
| `d0dc9300` P369-P371 | PHP | (a) Blitz!: hráč kopajících v zóně nesmí ani pohyb (`hasMoved`), ř. 1336-1338; (b) 2. poločas kope ten, kdo nekopal úvodní výkop (ř. 1015-1017), nové `uvodniKopajici`; (c) kopající se rozestavuje první (ř. 314), kouč-člověk se rozestaví sám; orchestrátor nedrží HALF_TIME / SETUP. | (a) C++ `kickoff_handler.cpp:254-263` jen `hasActed = true`, ale nabídka akcí C++ vyžaduje `canDeclareAction()` = `!hasActed` (`player.h:162-165`, `rules_engine.cpp:24`) ⇒ ani MOVE — totéž. (b) C++ `game_simulator.cpp:556-558`, `:607` (`opponent(openingKickingTeam)`), `:733-735`, `:799` — totéž. PHP `GameFlowResolver.php:264`, `SetupHandler.php:166`. (c) C++ rozestavuje oba týmy šablonou (`buildTeam`), pořadí nemá vliv; orchestrátor jen PHP web. | **SHODNÉ** (a, b — PHP podle C++); (c) NEMÁ SMYSL |
| `97b6647a` review 12.12. (M2) | oba | Zakořeněný (ř. 8578-8579) a bez zón po Bone-head / Really Stupid / Hypnotic Gaze (ř. 7984-7986, 8186-8187) nepoužije Diving Tackle, Kick-Off Return, Leap, Pass Block, Shadowing. Ostatní body (M1 přehrání otázky, L1-L6) jen PHP web / refaktor. | PHP `MatchPlayerDTO.php:279-283` + `POHYB_NEBO_LEHNUTI` `:299-301` × C++ `player.h:120-126` (týchž 5 skillů, `rooted \|\| lostTacklezones`). Použití: PHP `TacklezoneCalculator.php:116`, `KickoffResolver.php:622`, `PassBlockResolver.php:57`, `MoveHandler.php:513` × C++ `helpers.cpp:179`, `kickoff_handler.cpp:407`, `pass_handler.cpp:205`, `move_handler.cpp:85`. Leap: obě nabídky přes `hasSkill` + vlastní `!rooted` (C++ `rules_engine.cpp:71`; bez zón hráč akci začne až po návratu zón) — shodně. Frenzy B&C: PHP `smiPouzit` `BlockHandler.php:335`, `:1063`; C++ blok B&C s `frenzyDisabled=true` (`ball_and_chain_handler.cpp:129`). | **SHODNÉ** |
| `d24da69a` P367 | PHP | Pass Block: kouč-člověk volí cíl; AI cesta = pro každý legální cíl nejbezpečnější cesta, pak max. `h·s − 5·(1−s)`. Natočení B&C otázkou. | C++ `pass_handler.cpp:173-197` `passBlockPath` = max. přes všechny cesty `v·c − 5·(1−c)`; pro pevný cíl je výraz rostoucí v `c` ⇒ vybere týž cíl i touž (nejbezpečnější) cestu, rozdíl jen v pořadí při shodě. (Úkol „po commitu porovnat“ z auditu 12.12. tím splněn.) Otázky kouči: C++ nemá — viz nález 4. | **SHODNÉ** (AI cesta); otázky NEMÁ SMYSL (nález 4) |
| `6131ef1d` P372 | PHP | Touchback: komu dát míč, volí kouč přijímajících (ř. 280-282); jediný kandidát bez otázky. | AI volba beze změny a stejná jako C++ `kickoff_handler.cpp:47-71` (klíč Sure Hands, \|x − lajna\|). Otázku kouči C++ nemá — commit to přiznává („C++ = jen AI“), viz nález 4. | **SHODNÉ** (pravidlo); otázka NEMÁ SMYSL (nález 4) |
| `abed50cb` P373 | oba | Diving Tackle po hodu úhybu, jen jeden skokan, skokan si lehne do opuštěného pole (úspěch i pád), bez zbroje, nesl-li míč, odrazí se; vyhlášený platí i pro přehoz, nevyhlášený smí na přehoz (ř. 8072-8085). Stín na ležícího skokana nevstoupí. | PHP `MoveHandler.php:278-381` (`uhyb`), `:398-416` (`volbyPoHodu` po prvním hodu, po Dodge přehozu `:332`, po Pro/týmovém `:361`), `skok` `:441-452`, `skokanLehne` `:461-472`, kandidáti `TacklezoneCalculator.php:112-118` × C++ `move_handler.cpp:126-160` (`divingTacklerGoesProne`, `dodgeRoll`), `helpers.cpp:806-829` (`considerDivingTackle` po prvním hodu `:842`, po skill přehozu `:865`, po Pro/týmovém `:883`), `divingTacklers` `:173-185`. Úhyb Pass Blocku jde touž cestou v obou (`MoveHandler::uhyb` × `resolveFreeStep` → `dodgeRoll` `move_handler.cpp:166`). Stín: PHP `MoveHandler.php:532-537` × C++ `move_handler.cpp:116` (`getPlayerAtPosition(from)`). | **SHODNÉ** (uzavírá známé **N3**) |
| `10575f93` P366a | oba | B&C smí po krocích MA jít GFI (ř. 7817-7819); hod GFI před krokem šablonou, pád = zranění bez brnění (ř. 7826-7828) a turnover. | PHP `BallAndChainHandler.php:110` (`$ma + Pathfinder::maxGfi`), `gfiKrok` `:252-281` (`GfiRoll::hodit` — Sure Feet, Pro, týmový) × C++ `ball_and_chain_handler.cpp:87-101` (`maxGfiSquares`, `attemptRollLogged` se Sure Feet a týmovým, `gfiTarget(weather)`, `injureBnC` + turnover). AI podmínka „nikdo nečeká + natočení ≥ 0,5“ shodná (`:55-61` × `:266-271`). | **SHODNÉ** |
| `7650bb46` P366b | oba | Blok B&C týmž vyhodnocením jako každý blok (ř. 7819-7822): bez Foul Appearance, bez Dump-Off, bez Frenzy, follow-up povinný (ř. 7824-7825), spoluhráč = nejmírnější kostka bez přehozu, MB/Claw/Piling On/Strip Ball/Grab jen proti soupeři, sražený spoluhráč = turnover (ř. 366-367), B&C položený Wrestlem = hod na zranění. | PHP `BlockHandler.php:822-839` (`blokBnc` — přímo čekající blok, mimo `resolve` ⇒ bez Dump-Off i FA), `wantsFollowUp` `:733`, nejmírnější kostka `:2411`, bez přehozu `:2597`, MB/Claw/Piling On `:1849-1865`, turnover `:1890`, Strip Ball `:539-543`, Grab `:601-606`, Wrestle `:1700-1709` × C++ `block_handler.cpp:118-126`, `:1348` (Dump-Off ne), `:1422` (FA ne), `:1598-1599`, `knockdownContext` `:1294-1300`, `:1806-1809`, `:1966`, `:1985-1989`, Grab `pushSkills` `:808`, Wrestle `:1769-1774`, `wantsFollowUp` `:1173-1176`. Zranění B&C bez brnění: PHP `InjuryResolver.php:64` × C++ `injury.cpp:241-246`. | **SHODNÉ** |
| `3a1c183d` P375 | oba | Volitelné skilly: Shadowing (kdo zkusí, zda vstoupí; ř. 8455-8469), Dodge proti Defender Stumbles (ř. 8090-8092), Break Tackle (ř. 7987-7991), Kick půlení (ř. 8211-8213). AI: stín nejvyšší MA, vstoupí; Dodge použije; Kick půlí. | Shadowing PHP `MoveHandler.php:505-540` × C++ `move_handler.cpp:76-118` (stable sort podle MA, 2D6 + MA utíkajícího − MA stínu ≤ 7). Dodge vs Stumbles PHP `BlockHandler.php:1730-1745` × C++ `block_handler.cpp:1836-1851` (USE_DODGE). Kick PHP `KickoffResolver.php:57-74` × C++ `kickoff_handler.cpp:505-518`. Break Tackle — dál přepsán v `fd77792b`. Volání stínu: PHP `:375` (po úspěšném úhybu), `:612` (Leap) × C++ `:184` (volný krok), `:280` (úhyb), `:394` (Leap). | **SHODNÉ** |
| `8ad42996` P375 | oba | Dump-Off jako volba (komu / nic), v C++ nově (dřív P311): rychlá přihrávka před blokem, Pass Block blokujícího týmu (ne sám blokující), zachycení, Safe Throw, rozptyl, bez turnoveru; ne na 2. ránu Frenzy ani B&C. | C++ `block_handler.cpp:1342-1368`, `dumpOffAiChoice` `:1318-1337`, `pass_handler.cpp:379-427` × PHP `BlockHandler.php:2267-2290` (blok `:871`, Multiple Block `:1356`), `dumpOffKandidati` `:2296-2310`, `dumpOffAi` `:2318-2337`, `PassResolver.php:468-525`. Kandidáti i AI vzorec 1:1. **Rozdíl:** C++ dovolí přehoz Pass / Pro (`rerollThrow` `pass_handler.cpp:410`), PHP žádný přehoz — nález 2. | **SHODNÉ mimo nález 2** (P311 uzavřeno) |
| `fd77792b` P377 + P378 | oba | P378 pravidlo: Break Tackle se volí PO hodu úhybu (i po přehozu), jen když hod obrátí; pořadí BT → Diving Tackle → BT; spotřebuje se při použití. P377 AI: obránce nepoužije Dodge proti Stumbles, hrozí-li vestoje odtlačení do davu. | P378: PHP `MoveHandler.php:297-311`, `volbyPoHodu` `:398-416`, `breakTackleVolba` `:419-434` × C++ `move_handler.cpp:140-160` (`DodgeChoices` 4 cíle), `helpers.cpp:789-829`. Odmítnutý BT se na týž hod neptá znovu: PHP `:358-363` × C++ `:876-883`. P377: PHP `dodgeNechaDav` `BlockHandler.php:317` × C++ `dodgeKeepsSurfRisk` `block_handler.cpp:998` — AI v obou. | **SHODNÉ** (P377 = AI v obou) |
| `e12dec78` P378 SOUPISKY | oba | TV1500: Troll Slayer ×2 a Rat Ogre + Break Tackle (+20 tis.; přístup S u obou). | PHP `cli/tv1500_rosters.php:30`, `:59` × C++ `roster.cpp:794-798` (170), `:866-868` (170). Hodnoty týmů hlídá `RostersMatchCatalogTest` (1530 / 1540 v obou). | **SHODNÉ** |
| `498921e6` P374 | oba | Stakes jen +1 k brnění při Stab proti Khemri / Necromantic / Undead / Vampire (ř. 8504-8508, 8491-8492); dřív rušily Regeneraci (i blok, faul). | PHP `BlockHandler.php:1554-1562` (`STAKES_RASY` `:40`, `getRaceName`) × C++ `block_handler.cpp:1488` (`TeamState::stakesTarget` z `isStakesTarget` `roster.cpp:1092-1097`, `game_simulator.cpp` buildTeam). Regenerace bez výjimky: PHP `InjuryResolver` (parametr odstraněn) × C++ `injury.cpp:208`. Faul a blok bez Stakes v obou. Latentní: Stakes nemá žádná soupiska v PHP ani C++. | **SHODNÉ** |
| `031d3590` P376 | oba | Pole výkopu volí kouč kopajících (ř. 261-264), libovolné pole poloviny přijímajících. | PHP `KickoffResolver.php:773-785` (`cilVykopu`), volání `SetupHandler.php:180` × C++ `kickoff_handler.cpp:482-498` (`setManualKickTarget`, otázka KICK_TARGET). AI pole beze změny v obou. | **SHODNÉ** (otázka = UI) |
| `7dd2d1a8` P379 | oba | AI: follow-up od lajny zadržet pro surf; blitz na pole, odkud rána pošle do davu. | C++ `surfFollowHold` (`block_handler.cpp` `wantsFollowUp` `:1189-1192`), `action_resolver.cpp:460-473` × PHP `drzetProDav` `BlockHandler.php:690`, `:739-743`, `BlitzHandler.php` `findBlitzMoveTarget`. Volba AI, pravidla odtlačení nemění. | **NEMÁ SMYSL** (AI, v obou) |
| `3b1d1c9e` P379b | oba | AI: surf ve výběru blitzujícího a cílů blitzu. | C++ `macro_actions.cpp`, `helpers.cpp`, `pathfinder.cpp` × PHP `GreedyAICoach.php`, `LearningAICoach.php`, `BlitzHandler.php`, `BlockHandler.php`. | **NEMÁ SMYSL** (AI, v obou) |

## Bez vlivu na pravidla — vyřazeno

| commit | co |
|---|---|
| `3f0650e7` | přesun pravidelných kontrol z pátku na sobotu (CLAUDE.md, Makefile, `evidence/pravidla_a_postupy_20261205.md`) |
| `5d9002dd` | text hlášky gitleaks v `tools/git-hooks/pre-commit` |

## Nálezy

### Nález 1 — C++: Multiple Block hází Foul Appearance dvakrát (DROBNÉ, latentní, starší)

- **Chybný engine:** C++. Starší než období (`20f8650c` měl totéž: `:1211` + `:1856`/`:1897`); našel jsem ho při kontrole
  sdíleného `resolveBlock`, do kterého P366b a P375 (Dump-Off) přidaly větve. Audit 12.12. ho popsal jako „Foul Appearance
  jedním místem“ — to neplatí.
- **Pravidlo:** ř. 8127-8133 Foul Appearance: „any opposing player that wants to block the player … must first roll a D6 and
  score 2 or more“ — jeden hod na ránu.
- **C++:** `resolveMultipleBlock` hází FA sám (`block_handler.cpp:2086-2094` první cíl, `:2127-2134` druhý) a pak volá
  `resolveBlock` (`:2106`, `:2146`), jehož `resolveBlockCore` hází FA znovu (`:1422-1435`). Šance, že FA ránu zmaří:
  11/36 místo 6/36. K tomu pořadí: v C++ MB jde FA před Dump-Off (vnější FA → `resolveBlock` → Dump-Off `:1348` → FA),
  v PHP Dump-Off před FA (`BlockHandler.php:1356` → `:1361`; u běžného bloku obě shodně Dump-Off → FA, `:871` → `:881`
  × `:1348` → `:1422`).
- **PHP (správně):** `resolveSingleMultipleBlock` `BlockHandler.php:1361` — jedno volání `foulAppearanceOdradi`.
- **Dosah:** žádná C++ soupiska nemá Multiple Block (`roster.cpp`, grep) ⇒ v měřených hrách nenastane.
- **Oprava (návrh, neprovedeno):** v `resolveMultipleBlock` smazat oba vnější FA bloky — vnitřní FA v `resolveBlockCore`
  vrátí `fail` (ne turnover) a MB přejde na druhou ránu. Test: MB proti FA obránci, kostky 2 a pak 1 ⇒ rána proběhne
  (dnes propadne).

### Nález 2 — PHP: Dump-Off bez přehozu Pass / Pro (DROBNÉ, latentní)

- **Chybný engine:** PHP (C++ teď má Dump-Off nově podle pravidel).
- **Pravidlo:** ř. 8097-8098 „The normal throwing rules apply“; Pass ř. 8335-8337 „allowed to re-roll the D6 if he throws an
  inaccurate pass or fumbles“; Pro ř. 8378 a dál. Týmový přehoz ne (ř. 929-933 — házející není na tahu).
- **PHP:** `PassResolver::resolveDumpOff` `PassResolver.php:468-525` hodí jen jednou (`hodPrihravky` `:256-264` nepřehazuje),
  docblock `:465` to i píše („no rerolls“).
- **C++:** `resolveDumpOff` `pass_handler.cpp:394-427` volá `rerollThrow` (`:410`) — Pass, Pro, týmový jen tým na tahu
  (`helpers.cpp:754`, `teamRerollAllowed`).
- **Dosah:** Dump-Off má jen Dark Elf Runner (PHP `Catalog.php:218`, C++ `roster.cpp:170`), bez Pass i Pro ⇒ dnes jen hráč
  webu, který Runnerovi Pass nebo Pro dokoupí.
- **Oprava (návrh, neprovedeno):** v PHP `resolveDumpOff` po hodu stejný žebříček přehozu jako u běžné přihrávky
  (`PassResolver.php:113-130`) s vypnutým týmovým přehozem; opravit docblock. Test: Dump-Off s Pass, kostky 1, pak 6 ⇒
  přesná přihrávka.

### Nález 3 — PHP: zastaralý komentář o C++ Dump-Off (LOW)

- `src/Engine/Action/BlockHandler.php:2262` „C++ Dump-Off zatím nemá (P311)“ — od `8ad42996` neplatí
  (`engine/src/block_handler.cpp:1342-1368`). Oprava: přepsat na odkaz na C++ `resolveBlock` / `resolveDumpOff`.

### Nález 4 — C++ živá partie: chybí tři otázky kouči, které PHP má (INFO, UI)

- Touchback (ř. 280-282 „the receiving coach … must give the ball to any player“): PHP `KickoffResolver.php:589-593` ×
  C++ `awardTouchback` `kickoff_handler.cpp:47-71` volí AI i za kouče.
- Cíl Pass Block (ř. 8338-8342 „is allowed to move“): PHP `PassBlockResolver.php` `zvolCestu` × C++ `passBlockPath`
  `pass_handler.cpp:173-197` bez `askCoach`.
- Natočení šablony B&C (ř. 7810-7812): PHP `BallAndChainHandler::natoceni` × C++ `chooseOrientation` bez otázky.
- Tatáž kategorie jako známé P364/P200 (otázky kouči jsou v každém enginu vlastní); AI hry nemění. Návrh: buď doplnit
  `CoachQuestion` (TOUCHBACK_PLAYER, PASS_BLOCK_TARGET, BNC_ORIENTATION), nebo zapsat do knihy jako vědomě nedělané (C++
  je engine pro AI).

### Ověřená tvrzení commitů (bez nálezu)

`418a54d4` (čára první při nedostatku), `7650bb46` (FA, Dump-Off, Frenzy u B&C; follow-up povinný), `abed50cb` (stín
nevstoupí na skokana; skok i na přehoz), `498921e6` (Stakes nemá žádná soupiska), `6131ef1d` („C++ = jen AI“),
`e12dec78` (hodnoty 1530 / 1540 v obou) — všechna sedí s kódem v HEAD.

## Známé otevřené — stav

- **P311** (C++ bez Dump-Off) — **uzavřeno** `8ad42996`; zbývá nález 2 (přehoz v PHP).
- **N3** (C++ Diving Tackle jen −2, bez položení) — **uzavřeno** `abed50cb`; oba enginy teď podle ř. 8072-8085.
- **Nález 1 z 12.12.** (C++ čára při ≤ 4 hráčích) — **uzavřeno** `418a54d4`.
- **P364 / P200** — otázky kouči-člověku vlastní v každém enginu; rozšířeno o nález 4.
- **T5.20** (Animosity, Leader v C++) — beze změny.
- Poznámka z 19.11. (C++ `resolveBlock` nekontroluje sousedství, drží ho nabídka) trvá; blok B&C cíl vždy sousedí (krok šablonou).

## Výsledek

1. Commity v rozsahu: 18; auditováno 16 (11 PRAVIDLA + 3 s kódem pravidel bez slova PRAVIDLA + 2 AI s vlivem na výsledek), vyřazeny 2 (`3f0650e7`, `5d9002dd` — infrastruktura).
2. SHODNÉ: 14 commitů (`418a54d4`, `d0dc9300`, `97b6647a`, `d24da69a`, `6131ef1d`, `abed50cb`, `10575f93`, `7650bb46`, `3a1c183d`, `8ad42996` mimo nález 2, `fd77792b`, `e12dec78`, `498921e6`, `031d3590`); NEMÁ SMYSL 2 (`7dd2d1a8`, `3b1d1c9e` — AI v obou enginech); CHYBÍ V C++ 0; CHYBÍ V PHP 1 část (přehoz Dump-Off, nález 2).
3. Uzavřeny staré rozdíly: P311 (Dump-Off v C++), N3 (Diving Tackle), nález 1 z 12.12. (čára v C++).
4. Nálezy: 2 drobné latentní (1: C++ MB hází Foul Appearance dvakrát — starší, audit 12.12. ho přehlédl; 2: PHP Dump-Off bez přehozu Pass / Pro), 1 LOW (zastaralý komentář), 1 INFO (C++ živá partie bez 3 otázek kouči).
5. Nic z toho se neprojeví v měřených hrách (Multiple Block ani Dump-Off s Pass / Pro na měřených soupiskách nejsou); do knihy navrhuji řádky pro nálezy 1-3 a rozhodnutí k nálezu 4.
