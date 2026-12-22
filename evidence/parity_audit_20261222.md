# AUDIT SHODY PHP × C++ — DATA I CHOVÁNÍ — 22.12.2026 (P406, první běh)

Rozsah: celé oblasti pravidel a všechna data soupisek, ne commity za týden (tím se liší od auditů 12.12. a 19.12.).
Stav kódu: HEAD `800da8b29` + necommitnutá práce P404 v `engine/` (čítač lavičky; do pravidel nesahá). C++ moduly
z `engine/build` (nepřestavováno). Pravidla `rules_bb2016.txt`. Repo nezměněno kromě tohoto souboru.

Nástroje (vše ve `/tmp/claude-1000/s/049017867966/scratchpad/p406/`, mimo repo):

| nástroj | co dělá |
|---|---|
| `dump.cpp` → `cpp_rosters.txt` | C++ (linkováno na `engine/build/libbb_engine.so`): pro 26 ras × TV 1000/1100/1200/1500 šablony soupisky (`cost`, `quantity`, přehozy, cena přehozu, lékárník, úplatky) a skutečná sestava po `setupHalf` (11 + lavička 2) |
| `dump.php` → `php_rosters.txt` | PHP: `RACE_ROSTERS`, `DEVELOPED_ROSTERS`, `TV1500_ROSTERS` přes `getRaceRoster` / `getDevelopedRaceRoster` / `getTv1500RaceRoster` (hodnota z `PlayerValue`), `getTv1500TeamExtras` |
| `cmp.py` → `cmp_out.txt` | hráč po hráči (MA/ST/AG/AV + skilly, multimnožina) a cena |
| `cat_cmp.py` | každá C++ šablona × katalog `src/Roster/Catalog.php` (cena pozice + 20/30 za skill podle přístupu normal/double + vlastnosti), přehoz a lékárník × `Catalog::RACES` |
| `diff/gen.py`, `diff/h.cpp`, `diff/h.php` | **diferenciální test chování**: 4000 náhodných pozic (počasí, 2–12 hráčů, stavy stojí/leží/omráčen, ztracené zóny, 20 skillů), 54 146 dotazů do obou enginů: cíl úhybu (s/bez Diving Tackle a Break Tackle), zvednutí, chytání (přesná/nepřesná, modifikátor), zachycení, skok, vstání, modifikátor hodu pro 4 pásma, asistence útočníka i obránce |
| `rng.cpp`/`rng.php`, `sct.cpp`/`sct.php` | pravítko přihrávky pro všechny posuny −26..26 × −15..15 × 5 počasí (1643 řádků); rozptyl D8 a šablona vhazování (32 řádků) |
| `kick.cpp`, `apo.cpp` | cílené sondy C++ (Kick po rozestavení; rozhodnutí AI o lékárníkovi) |

Pozitivní kontroly měřidel: diferenciální test sám našel skutečný rozdíl (Titchy, 75 dotazů). Navíc mutace vstupu jen
pro C++ (PHP beze změny) — déšť → hezky: 1595 CATCH + 601 PICKUP + 264 INTERCEPT rozdílů; Guard → Block: 8 ASSIST;
Disturbing Presence → Block: 1086 CATCH + 161 INTERCEPT + 2228 THROW; Timmm-ber! a Very Long Legs → Block: 181 LEAP +
49 STANDUP + 133 INTERCEPT. Každý druh dotazu tedy umí ukázat jedničku; jeho „0 rozdílů“ níž je čtení, ne slepota.
Srovnávač soupisek: na týchž datech hlásí 13 rozdílných základních jedenáctek (pozitivní), TV1500 7/7 shodných potvrzuje
i stávající `python/tests/test_roster_parity.py` (spuštěno: 8 passed).

---

## A) DATA

### A1. Soupisky hráč po hráči

| úroveň | PHP | C++ | výsledek | známé |
|---|---|---|---|---|
| základní (26 ras) | `RACE_ROSTERS` = výslovný seznam 11 (`cli/race_rosters.php:21-183`) | jedenáctka **odvozená algoritmem** z řádků šablony a `quantity` (`game_simulator.cpp:136-146`: specialisté od zadního slotu podle pořadí řádků, zbytek řádek 0), `getDevelopedRoster(r,1000)` | **13 / 26 jiných** (34 hráčů); shodné: Amazon, Bretonnian, Goblin, Halfling, High Elf, Khemri, Khorne, Necromantic, Nurgle, Ogre, Pro Elf, Slann, Underworld | **nové** (P399 řeší jen rozvinuté) |
| rozvinuté | `DEVELOPED_ROSTERS` pro 26 ras (`cli/developed_rosters.php:20`) | `getDevelopedRoster(r,1200)` jen 5 ras (+ 3 varianty), ostatní propadnou na základ; 1100 = vždy základ (`roster.cpp:1045-1064`) | **26 / 26 jiných** | **P399** |
| TV1500 (7 ras) | `TV1500_ROSTERS` | `getDevelopedRoster(r,1500)` | **7 / 7 shodných** hráč po hráči i v ceně (0 řádků COST) | P397, P400a/b hotové |
| lavička | žádná (11) | 2 náhradníci = řádek 0 (`game_state.h:29`) | rozdíl | **P402** |

Rozdíly základních jedenáctek (C++ / PHP; TV jedenáctky v tis.):

| rasa | jen v C++ | jen v PHP | TV11 C++ / PHP |
|---|---|---|---|
| Human | Ogre, 2. Thrower, 2 Catcheři | 4 Linemani | 880 / 750 |
| Orc | 4 Goblini, 2. Thrower | 2 Linemani, 3 Blitzeři | 700 / 810 |
| Skaven | Rat Ogre, 2. Thrower | 2 Linemani | 890 / 770 |
| Dwarf | Deathroller | 1 Blocker | 940 / 850 |
| Wood Elf | Treeman, 2. Thrower | 2 Linemani | 1040 / 970 |
| Chaos | Minotaur | 1 Beastman | 910 / 820 |
| **Undead** | **11 Zombií** (řádek 1 má `quantity` 16 a spotřebuje všechny sloty, `roster.cpp:138`) | 2 Mummy, 2 Wight, 4 Ghoul (+3 Zombie) | **440** / 820 |
| Lizardmen | Kroxigor | 1 Skink | 860 / 780 |
| Dark Elf | 2 Assassini | 2 Linemani | 1030 / 990 |
| Norse | Snow Troll, 2 Ulfwerneři | 3 Linemani s Block | 960 / 750 |
| Vampire | 2 Vampiři navíc (6) | 2 Thrallové | 860 / 720 |
| Chaos Dwarf | 2 Blockeři | 2 Hobgoblini | 910 / 850 |
| Chaos Pact | Orc Renegade (Animosity) | 1 Marauder | 810 / 810 |

Obě strany jsou legální podle katalogu (viz A2) — jde o **dva zdroje jedenáctky**, ne o chybu ceny. Hrají je: C++
`mcts_cli` (`--home-roster=…` = základ, `engine/cli/mcts_cli.cpp:33-34`) a PHP `cli/simulate.php:75-76`. Hry „human ×
orc“ v obou enginech tedy hrají **jiné týmy**.

### A2. Ceny, přístupy, přehozy, lékárník, úplatky

| položka | PHP | C++ | výsledek |
|---|---|---|---|
| ceny základních pozic | `Catalog::POSITIONALS` | `PlayerTemplate::cost` ručně (`roster.h:16`) | `cat_cmp.py`: každá C++ šablona TV1000 má v katalogu pozici se shodnými vlastnostmi, skilly, cenou a max. počtem — **0 rozdílů** mimo Treeman halflingů (2 řádky po 1 kus, druhý +Piling On za 140; P310 zkušebně, PHP totéž) |
| ceny rozvinutých šablon (1200, 1500) | `PlayerValue::of` (`src/Roster/PlayerValue.php:22-43`) | ručně | **0 rozdílů** ceny (pozice + 20 normal / 30 double + 30 MA…); hvězdy Scrappa 150, Ripper 270 = `Catalog::STAR_PLAYERS` |
| přístupy normal / double | `Catalog` sl. 8-9, `PlayerValue::kategorie` | **chybí** — `SkillCategory` v `enums.h:153` nikdo nepoužívá (grep `SkillCategory` v `engine/src`: 0) | každý dokoupený skill v C++ šablonách je v přístupu (0 „no access“ mimo hvězdy); hlídá to jen PHP test ceny ⇒ **P405** |
| cena přehozu, lékárník (26 ras) | `Catalog::RACES` | `rerollCost`, `hasApothecary` | **0 rozdílů** (Undead, Necromantic, Khemri, Nurgle bez lékárníka v obou datech) |
| přehozy a úplatky TV1500 | `getTv1500TeamExtras` (`cli/tv1500_rosters.php:133-137`) | `rerolls`, `bribes` | čísla shodná (goblini 3 + 1 úplatek, ostatní 3 + 0) — **ale PHP je v žádné hře nepoužije**: volá je jen `tests/CLI/RostersMatchCatalogTest.php:70`; `cli/simulate.php:80-81` dává všem 3 přehozy, 0 úplatků a lékárníka (výchozí `hasApothecary = true`, `src/DTO/TeamStateDTO.php:44`) a TV1500 soupisky žádná PHP hra nenačítá (`getTv1500RaceRoster` jen v testech) |
| Weeping Dagger | základ ano v obou | rozvinutí Gutter Runneři (C++ 1200 i 1500, PHP TV1500 `cli/tv1500_rosters.php:58-59`) bez něj | stejně v obou; proti ř. 9039 (startovní skill); mimo ligu bez účinku |

---

## B) CHOVÁNÍ — oblast po oblasti

Sloupec „důkaz“: **běh** = diferenciální test nebo sonda výš (stejné vstupy do obou enginů); **kód** = obě strany
přečteny. Řádky „převzato“ odkazují na audit, který oblast už porovnal; tento běh je jen zkontroloval v HEAD.

| oblast | PHP | C++ | shoda | důkaz | úkol |
|---|---|---|---|---|---|
| cíl úhybu (+1, zóny na cíli, Stunty, Secret Weapon, Swoop, Two Heads, Titchy vlastní, Prehensile Tail, Diving Tackle −2, Break Tackle ST) | `TacklezoneCalculator.php:129-225` | `helpers.cpp:99-172` | **ano, mimo Titchy soupeře** | běh: 8000 dotazů, 75 rozdílů, **všech 75** = soupeř s Titchy vedle cílového pole | → R4, R5 |
| Titchy soupeře (ř. 8640-8642 „do not exert a −1 modifier when opponents dodge into“) | ano, +1 za Titchy u cíle (`:213-225`) — ale i když uhýbající je Stunty a zóny už ignoruje (dvojí započtení) | **chybí** (Titchy jen vlastní, `helpers.cpp:147-148`) | **rozdíl** | běh: 74× C++ o 1 těžší (C++ chyba), 1× uhýbající Stunty: PHP o 1 lehčí (PHP chyba) | R4, R5 |
| GFI 2+, vánice 3+ | `GfiRoll.php:29` | `helpers.cpp:90-92` | ano | kód | — |
| Sure Feet 1× za kolo (hod) | `GfiRoll.php:57-61` (`isSureFeetUsedThisTurn`) | `sureFeetRerollUsedThisTurn` `player.h:100`, `move_handler.cpp:242` | ano (hod) | kód | odhady → **P395a–c** |
| Dodge přehoz 1× za kolo, Tackle ruší | `MoveHandler.php` (převzato) | `move_handler.cpp:126-160` | ano (hod); odhad C++ nehlídá „Dodge použit“ | audit 19.12. + kód | **P395h** |
| skok (Leap, Very Long Legs) | `Pathfinder.php:333-336` | `helpers.cpp:94-97` | ano | běh: 4000 LEAP, 0 rozdílů | GFI skoku v šanci → **P395f** |
| vstání 4+, Timmm-ber! | `Pathfinder.php:77-99` | `standUpTarget` | ano | běh: 4000 STANDUP, 0 | — |
| Tentacles, Shadowing, Diving Tackle, Break Tackle (volba po hodu) | `MoveHandler.php:278-540` | `move_handler.cpp:40-160`, `helpers.cpp:789-883` | ano | převzato: audit 19.12. (`abed50cb`, `3a1c183d`, `fd77792b`); P394 | odhad PHP bez Tentacles → **P395e** |
| zvednutí (Big Hand, Extra Arms, déšť) | `BallResolver.php:524-560` | `helpers.cpp:188-…` | ano | běh: 4000 PICKUP, 0 | — |
| chytání (NoS, Extra Arms, Diving Catch jen přesná, DP, déšť) | `BallResolver.php:571-612` | `calculateCatchTarget` | ano | běh: 12 000 CATCH, 0 | — |
| zachycení (−2, NoS, DP, déšť, Extra Arms, VLL) | `PassResolver.php:306-331` | `interceptionTarget` `pass_handler.h:26` | ano | běh: 4000 INTERCEPT, 0 | — |
| modifikátor hodu přihrávky (pásmo, Strong Arm, Accurate, NoS, zóny, DP, Very Sunny, Stunty) | `PassResolver.php:166-…` | `throwRollMods` `helpers.cpp:400-412` | ano | běh: 16 000 THROW, 0 | — |
| pravítko a počasí (vánice jen rychlá/krátká) | `PassRange::fromOffset`, `povolenaZaPocasi` | `passRangeFromOffset`, `passBandAllowedInWeather` `enums.h:214-247` | ano | běh: 1643 posunů × 5 počasí, `diff` prázdný | — |
| rozptyl D8, šablona vhazování | `ScatterCalculator.php:95-110` | `scatterDirection`, `throwInTemplateStep` | ano | běh: 32 řádků, `diff` prázdný | — |
| přehoz přihrávky Pass / Pro / týmový, Loner 4+ | `ThrowReroll.php:16-163` | `helpers.cpp:587-660` | ano | kód (převzato P294) | — |
| Dump-Off (přehoz Pass/Pro, bez týmového) | `PassResolver.php:475-506` | `pass_handler.cpp:394-427` | ano | kód — nález 2 z 19.12. **opraven** (`OPRAVENO 19. 12.` ř. 503) | — |
| Hail Mary, Safe Throw, Pass Block | `PassResolver.php`, `PassBlockResolver.php` | `pass_handler.cpp:173-427` | ano (pravidla) | převzato: audity 12.12., 19.12. | otázky kouči → P364 |
| kostky bloku (počet, kdo volí) | `StrengthCalculator.php:165-185` | `helpers.cpp:302-309` | ano | kód (řádek po řádku stejné podmínky) | — |
| asistence (stojí, má zóny, Guard, cíl vyjmut) | `StrengthCalculator.php:34-85` | `countAssists` | ano | běh: 2146 ASSIST, 0 | — |
| Dauntless, Frenzy, Stand Firm, Juggernaut, Wrestle, Grab, Side Step, Fend, Piling On | `BlockHandler.php` (199, 227, 259-365, 560-583, 2464-2475), `PilingOn.php:29` | `block_handler.cpp` (134-261, 608-633, 806, 916, 1059, 1174, 1530, 1846-1882) | ano | převzato: audity 19.11., 12.12., 19.12. (P366b, P375, P377); kód v HEAD | — |
| Foul Appearance 1× (i Multiple Block) | `BlockHandler.php:1361` | `block_handler.cpp:1423-1434` (jediné místo) | ano | kód — nález 1 z 19.12. **opraven** | — |
| Chainsaw (blok i faul, zpětný ráz, +3) | `BlockHandler.php:885-888`, `FoulHandler.php:67-92` | `block_handler.cpp:1452-1460`, `foul_handler.cpp:74-100` | ano | kód | — |
| brnění / zranění (Claw 8+, MB na jeden hod, Stunty 7=KO 9=BH, Thick Skull 8, Decay, Nurgle's Rot) | `InjuryResolver.php:44-466` | `injury.cpp:27-300` | ano | kód | — |
| tabulka Casualty D68 | `InjuryResolver.php:315-334` | `injury.cpp:9-24` | ano | kód (stejné hranice 1-3/4/5x/6) | — |
| Regenerace po lékárníkovi | `InjuryResolver.php:138-155` | `injury.cpp:204-215` | ano | kód | — |
| **lékárník — rozhodnutí AI** | `ActionResolver.php:449-465`: BH/smrt, ne když stejná `positionalName` čeká mimo hřiště; jméno pozice má každý hráč | `injury.cpp:151-172`: totéž pravidlo, ale `positionName` je u **základních soupisek prázdné** (`""` = `""`) ⇒ „nahraditelný“ je každý, kdo má mimo hřiště kohokoli (lavička tam je vždy) | **rozdíl** | běh `apo`: Badly Hurt každého z 11 hráčů — C++ TV1000 lékárník **0/11** u human, orc, dwarf, skaven, woodelf; TV1500 8–11/11 (poz. kontrola) | R2 |
| lékárník — kdo smí (ř. 1197-1199) | data ano, **`cli/simulate.php:80-81` dá lékárníka všem** (i Undead, Necromantic, Khemri, Nurgle) | `TeamRoster::hasApothecary` (4 rasy false) | **rozdíl** | kód + výpis `cpp_rosters.txt` (apo=0 u 4 ras) | R3 |
| KO návrat 4+ před rozestavením | `GameFlowResolver.php:154-159`, `:219-226` | `game_simulator.cpp:410-414` | ano | kód | — |
| lavička a nástup náhradníků | **chybí** (11) | `game_simulator.cpp:116-300` | rozdíl | — | **P402**, **P404** |
| tajné zbraně: vyloučení po drivu, protest, úplatek | `GameFlowResolver.php:328-363`, `RefereeCall.php` | `game_simulator.cpp:383-396`, `helpers.cpp:622-630` | ano | kód (táž množina vyloučených: ne zraněný / mrtvý / už vyloučený) | — |
| výkop: Kick (ř. 8205-8213 — jen hráč, který Kick má) | jen hráč se skillem (`KickoffResolver.php:709-725`) | **nejhlubší hráč kopajících dostane Kick při každém rozestavení** (`game_simulator.cpp:467-487`), ač ho soupiska nemá | **rozdíl** | běh `kick`: 7 ras × TV 1000/1500, soupiska 0 řádků s Kick, po `setupHalf` má Kick 1 hráč kopajících (přijímající 0) | **R1** |
| výkopová tabulka 2-12 (7 Changing Weather, 8 Brilliant Coaching) | `KickoffEvent.php:9-20`, `KickoffResolver.php:198-208` | `enums.h:260-274`, `kickoff_handler.cpp:331-370` | ano | kód (převzato P69, audity 2.10. a 8.10.) | — |
| Get the Ref (+1 úplatek), Riot, High Kick, Quick Snap, Blitz!, Throw a Rock, Pitch Invasion | `KickoffResolver.php:229-…` | `kickoff_handler.cpp:300-370` | ano | převzato: audity 2.10., 8.10., 12.12. (P353-P361) | — |
| touchback, pole výkopu | `KickoffResolver.php:589-593`, `:773-785` | `kickoff_handler.cpp:47-71`, `:482-498` | ano (AI); otázky kouči jen PHP | převzato 19.12. | P364 |
| počasí 2D6 (2 / 3 / 4-10 / 11 / 12), jednou za zápas | `Weather.php:35-44` | `enums.h:251-256`, `game_simulator.cpp:555` | ano | kód | — |
| Sweltering Heat (D6 = 1 vynechá rozestavení) | `GameFlowResolver.php:189-197` | `game_simulator.cpp:403` | ano | kód | — |
| Throw Team-Mate, Always Hungry (přehoz) | `ThrowTeamMateHandler.php:91-104` | `ttm_handler.cpp:29-50` | ano | kód (P251) | — |
| Bombardier | `BombThrowHandler.php:55`, `BombTarget.php` | `bomb_handler.cpp`, `rules_engine.cpp:304` | ano | převzato: audity 12.12. (P339, P351) | — |
| Ball & Chain | `BallAndChainHandler.php:110-281` | `ball_and_chain_handler.cpp:55-131` | ano | převzato 19.12. (P366a/b) | otázka natočení → P364 |
| faul (asistence bez Guard, dublet na brnění i zranění, Sneaky Git) | `FoulHandler.php:92-141` | `foul_handler.cpp:100-159` | ano | kód | — |
| Bone-head 2+, Really Stupid 2+/4+, Wild Animal 2+/4+, Take Root 2+, Bloodlust 2+ | `BigGuyCheckResolver.php:199-428` | `big_guy_handler.cpp:35-200` | ano | kód (prahy řádek po řádku) | — |
| Hypnotic Gaze (AG, −1 za zónu kromě oběti) | `HypnoticGazeHandler.php:66-74` | `gaze_handler.cpp:15-31` | ano | kód | — |
| **Animosity** (ř. 7796) | `PassResolver.php:55`, `HandOffHandler.php:96` | **chybí** (0 použití mimo `roster.cpp`) | **rozdíl** | grep `SkillName::Animosity` v `engine/src` mimo soupisky = 0; poz. kontrola týmž grepem: `Bloodlust` = 7 | **T5.20** (živé v C++ Chaos Pact, `roster.cpp:479-484`) |
| **Leader** (ř. 8257-8266) | `GameFlowResolver.php:279-280`, `:392-410` — ale jen o poločase (ne na začátku zápasu), přičítá znovu každý poločas, nehlídá „Leader na hřišti“, nevyřadí mrtvého | **chybí** (grep `SkillName::Leader` v `engine/` = 0) | **rozdíl** | kód; grep poz. kontrola `SkillName::Kick` najde 2 | T5.20 + R6 |
| Pro (4+, 1× za kolo) | `ThrowReroll.php:36`, `ProCheck.php` | `helpers.cpp:659`, `block_handler.cpp:1613` | ano | kód | — |
| týmový přehoz 1× za kolo, jen tým na tahu | `TeamStateDTO.php:180-183` | `helpers.cpp:396`, `:792-794` | ano | kód | — |
| Kick-Off Return (kdo ho dostane) | `race_rosters.php:244-262` | `game_simulator.cpp:149-156` | ano | pytest `test_kick_off_return_holder…` (8 passed) | — |
| TV vč. lavičky | PHP bez lavičky | C++ `test_roster_cost.cpp` | rozdíl | — | P401 ✅, P402 |
| turnover, kolo, poločas po TD | — | — | ne-auditováno do hloubky | převzato: audit 12.12. (hranice poločasu po TD rozebrána) | sobotní běh 2 |

---

## C) ROZDÍLY PODLE DOPADU NA HRU

### 1. Pravidlová / herní chyba v jednom enginu

| # | engine | rozdíl | kdy nastane | návrh úkolu |
|---|---|---|---|---|
| **R1** | C++ | **Kick zdarma**: `buildTeam`/`setupHalf` přidá Kick nejhlubšímu hráči kopajících při každém rozestavení (`game_simulator.cpp:467-487`, z doby, kdy slot 10 byl „sweeper“). Ř. 8205-8213: Kick smí použít jen hráč, který ho má. Rozptyl výkopu se u C++ AI půlí (kouč smí, AI půlí vždy, P375) ⇒ každý výkop přesnější než podle soupisky. PHP ne. | **každý výkop každé C++ hry** (běh `kick`: 14/14 soupisek) | nový: odstranit přidávání Kick; test „soupiska bez Kick ⇒ po rozestavení nikdo Kick nemá“; měřidlo: rozptyl výkopu staré × nové na týchž semínkách |
| **R2** | C++ | **AI lékárník u základních soupisek nikdy**: `positionName` je u 26 základních soupisek `""`, takže kdokoli mimo hřiště (vždy 2 náhradníci) „nahradí“ zraněného (`injury.cpp:151-160`). PHP hráč pozici jmenuje ⇒ lékárníka použije. | každá C++ hra na základních soupiskách (`mcts_cli` default); běh `apo` 0/11 × 5 ras | nový: jméno pozice do základních šablon (nebo porovnávat šablonu, ne text); měřidlo `apo` 0/11 → >0 |
| **R3** | PHP | **lékárník i týmům, které ho mít nesmí** (`cli/simulate.php:80-81` bez `hasApothecary`, výchozí true; ř. 1197-1199). C++ bere z soupisky. | PHP CLI hry Undead, Necromantic, Khemri, Nurgle | nový: `TeamStateDTO::create(..., hasApothecary: …)` z `Catalog::RACES`; test |
| **R4** | C++ | **chybí Titchy soupeře** (ř. 8640-8642): úhyb do zóny Titchy hráče bez −1. PHP má. | Ogre (Snotlingové, i v C++ základní jedenáctce 5×) proti komukoli | nový: `calculateDodgeTarget` +1 za Titchy soupeře u cíle (kromě Stunty bez Secret Weapon); měřidlo: diferenciální test 75 → 0 |
| **R5** | PHP | **Titchy soupeře + uhýbající Stunty** = dvojí započtení (Stunty už zóny ignoruje, PHP přidá ještě +1; `TacklezoneCalculator.php:203-225`) | Stunty (goblini, halflingové, skink, snotling) proti Ogrům | spojit s R4 do jednoho úkolu „Titchy v obou enginech stejně“ — jedno pravidlo, dva enginy |
| **R6** | PHP | **Leader** jen o poločase, ne na začátku zápasu; počítá se znovu každý poločas; nehlídá, zda je Leader na hřišti (ř. 8264-8266); mrtvý ho nezruší | latentní — žádná soupiska Leader nemá; jen web po nákupu skillu | s T5.20 (C++ Leader chybí) jako jeden úkol |

### 2. Chybí v jednom enginu

| # | chybí v | co | stav |
|---|---|---|---|
| M1 | C++ | Animosity — **živé** v C++ Chaos Pact (4 řádky s Animosity, `roster.cpp:479-484`; jeden v základní jedenáctce) | **T5.20** |
| M2 | C++ | Leader | **T5.20** (+ R6 pro PHP) |
| M3 | PHP | lavička 2 náhradníků, nástup při rozestavení, čítač nástupů | **P402**, **P404** |
| M4 | C++ | tabulka přístupů ke skillům (ceny a legalita dokoupení jen ručně; dnes správně — `cat_cmp.py` 0 rozdílů) | **P405** |
| M5 | PHP hry | TV1500 soupisky a jejich přehozy/úplatky v žádné PHP hře (jen testy); `simulate.php` 3 přehozy, 0 úplatků | nový (nebo část P405): `cli/simulate.php` úroveň TV1500 + `getTv1500TeamExtras` |
| M6 | — | odhady rizika cesty (Sure Feet, Dodge, Tentacles, skok) | **P395a–h** |
| M7 | C++ | otázky kouči: touchback, Pass Block, natočení B&C | **P364/P200** (nález 4 z 19.12.) |

### 3. Data (jiné týmy, ne jiné pravidlo)

| # | co | stav |
|---|---|---|
| D1 | **základní jedenáctky 13/26 jiných** (34 hráčů) — PHP výslovný seznam, C++ odvozeno z pořadí řádků a `quantity`; C++ **Undead = 11 Zombií** (TV 440), protože řádek 1 má `quantity` 16 | **nový** — rozhodnout, která strana platí, a vést jedenáctku z jednoho souboru (patří k P405 „soupisky z jednoho datového souboru“) |
| D2 | rozvinuté 26/26 jiných (C++ 1200 jen 5 ras) | **P399** |
| D3 | TV vč. lavičky | **P401** ✅ C++, PHP čeká P402 |

### 4. Kosmetika

| # | co | stav |
|---|---|---|
| K1 | Weeping Dagger chybí rozvinutým Gutter Runnerům v obou enginech (ř. 9039 startovní skill; mimo ligu bez účinku); stejně v obou | zapsat při P405 |
| K2 | Treeman halflingů 2 řádky po 1 (druhý +Piling On) × katalog 1 řádek po 2 | P310 zkušebně, stejně v obou |

---

## D) SHRNUTÍ

- **Data:** základní soupisky 13 shodných / 13 jiných (34 hráčů); rozvinuté 0 / 26 (P399); TV1500 7 / 7 shodných hráč po
  hráči i v ceně; ceny C++ šablon × katalog 0 rozdílů; přehozy a lékárník podle ras 0 rozdílů; přehozy/úplatky TV1500
  čísla shodná, ale PHP je ve hře nepoužije; lavička jen C++ (P402).
- **Chování:** 49 řádků v tabulce B — **shoda 40** (z toho 11 doloženo během na stejných vstupech: 54 146 dotazů
  diferenciálního testu + 1643 posunů pravítka + 32 řádků rozptylu + pytest KOR, 0 rozdílů mimo Titchy; 29 čtením kódu
  obou stran, část převzata z auditů 19.11.–19.12. a zkontrolována v HEAD), **rozdíl 8** (Titchy soupeře, AI lékárník,
  lékárník u ras bez něj, Kick zdarma, lavička, TV s lavičkou, Animosity, Leader), **ne-auditováno do hloubky 1** (turnover).
- **Rozdíly celkem 18:** pravidlová/herní chyba v jednom enginu **6** (R1–R6, všechny nové), chybí v jednom **7** (M1–M7;
  nové M5, ostatní známé T5.20, P402/P404, P405, P395, P364), data **3** (D1 nové, D2 P399, D3 P401/P402), kosmetika **2**
  (K1 nové, K2 známé P310). **Nové úkoly navrženy: R1, R2, R3, R4+R5 (jeden úkol), R6 (k T5.20), M5, D1, K1.**
- Stará zjištění z 19.12. (nález 1 Foul Appearance ×2 v C++, nález 2 přehoz Dump-Off v PHP) jsou v HEAD opravená.

## E) Co tento běh neověřil (pro sobotní běh 2)

Turnover a pořadí v kole, Blitz! bonusové kolo, Changing Weather posun míče, Pass Block cesta, B&C pohyb, TTM dopad
a Right Stuff, Bombardier rozptyl — jen převzato z auditů po commitech, ne spuštěno na stejných vstupech. Rozšíření
diferenciálního testu o celé akce (stejná kostka → stejný stav) by potřebovalo společný formát stavu; navrhuji jako
součást P405/P406 (sobotní skript z `diff/` přenést do repa jako test).

## F. Nezávislá kontrola auditu (22.12.2026, jiný agent, vlastní data) — PASS s opravami

Potvrzeno vlastním během: R1, R2, R3, R4, R5, D1, M1; částečně M5, R6/M2, K1. Opravy textu výše:
1. **R1 není nový** — je v `task_queue.md` T5.13c (ODLOŽENO, ř. 8205-8213); chování navíc vyžaduje test `KickSkillOnDeepSafety`
   (`test_game_simulator.cpp:255`), commit `6abe7f74a` (24.2.2026, vědomé zjednodušení).
2. **R3 je širší:** i web `src/Service/MatchService.php:156-171` volá `TeamStateDTO::create` bez `hasApothecary` a `bribes` ⇒
   lékárník každému týmu bez ohledu na nákup i rasu (`TeamStateDTO.php:44` výchozí true).
3. **M5:** `cli/simulate.php --tv>=1500` načítá `getDevelopedRaceRoster`, ne `TV1500_ROSTERS` ⇒ C++ a PHP hrají při témže
   přepínači jiné týmy.
4. **K1:** PHP DEVELOPED Weeping Dagger MÁ; chybí v C++ rozvinutých (1200, 1500) a v PHP TV1500 (pravidla ř. 9039).
5. **R6:** „přičítá znovu každý poločas“ NENÍ vada (přehozy se vrací na `rerollsStart`; pravidla ř. 8257-8266 chtějí oba termíny).
   Vadou zůstává: chybí na začátku zápasu, mrtvý (DEAD) Leader se počítá, nehlídá se Leader na hřišti; C++ Leader nemá.
R4/R5 vlastními pozicemi: C++ špatně v 4 z 8 případů (Titchy u cíle: 4+ místo 3+, dva Titchy 5+ místo 3+), PHP Stunty+Titchy 2+ místo 3+.
Vzorek tří „shod“ vlastním testem: hody (371 789 dotazů, rozdíly jen Titchy; mutace počasí ⇒ 22 680 rozdílů), D68 48/48 shodně
s pravidly ř. 2405-2424, půlení rozptylu Kick jen čtením.
