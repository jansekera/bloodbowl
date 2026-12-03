# Měsíční obšírná kontrola — listopad 2026 (provedeno 3. 12. 2026)

Rozsah 58b4f34f..42852dca (189 commitů). Tým recenzentů podle technologií (`.claude/agents/bb-*.md`, 9 průchodů),
vedoucí sloučil a HIGH + část MED ověřil v kódu (✔). ⛔ Uživatel: všechny nálezy opravit hned, i LOW.
Stav oprav se vede v `task_queue.md` (P330–P336) a tady ve sloupci „stav“.

## HIGH

| # | engine | nález | místo | stav |
|---|---|---|---|---|
| H1 | web | ✔ uložené XSS: jméno týmu / vítěz do `innerHTML` bez escapování; jméno týmu se nevaliduje; cookie bez HttpOnly zesiluje (krádež sezení) | `frontend/src/ui/ActionPanel.ts:45-52`, `TeamService.php:34-42` | |
| H2 | web | e2e nepokrývá žádný nový tok partie (smoke skončí u `<canvas>`, nezměněn od 1.10.) — plán trasy P296, bomba P272, 7 otázek kouči, `answerQuestion`, `offeredTo` | `e2e_human_vs_ai_smoke.mjs` | |
| H3 | C++ test | ✔ Piling On „kouče se ani neptá“ nemůže spadnout (odpověď `{NONE}`); mutace bez `canUseReroll()` přežije ⇒ AI utratí neexistující přehoz | `engine/tests/test_p310_piling_on.cpp:118,126`, `engine/src/piling_on.cpp:41` | |
| H4 | měření | ✔ P250c „+2,8σ“ sčítá tatáž data dvakrát (P250b+P250c vahou 1/σ², engine beze změny); samostatně elfové 1,7σ | `evidence/p250b_20261105/vysledek_p250c.md:22-24`, `task_queue.md:1439` | |
| H5 | měření | A/B klece 25.–26.11. (N1, N1c, N2, N2b, N5) čtené jako účinek u trpaslíků, ale maska platila oběma stranám (po stranách až od 27.11.); verdikty ✅ N1b, N1c, N2, N5 bez výhrady | `task_queue.md:753`, `macro_actions.cpp:77-83` | |

## MED

| # | engine | nález | místo | stav |
|---|---|---|---|---|
| M6 | C++ (PORT) | ležící Treeman s Take Root a MOVE jinam v C++ nevstane; PHP hází 4+ a vstane (ř. 8575-8576, 8583-8584) — ❓ uživatel | `action_resolver.cpp:268-271` | |
| M7 | PHP | ✔ bomba spotřebuje týmovou Pass akci při propadlé kontrole velkého hráče (ř. 7949-7951: nespotřebuje) | `src/Engine/ActionResolver.php:185-186` | |
| M8 | PHP | Multiple Block: jen Pro, automaticky i za člověka, chybí týmový přehoz (ř. 919-924, 929-931) | `BlockHandler.php:1328-1344` | |
| M9 | PHP | ✔ chytání odraženého míče po follow-upu bez týmového přehozu (obchází SSOT `tymovyPrehozPoRuce`) | `BlockHandler.php:1759` | |
| M10 | web | CSRF a sezení: `session_start()` bez httponly/samesite/strict_mode, bez `session_regenerate_id`, odhlášení přes GET, `text/plain` POST na JSON API (P113) | `AuthService.php:18`, `public/index.php:235` | |
| M11 | web | ✔ uložené XSS v přehrávání (`${desc}` s jménem hráče) | `frontend/src/ui/ReplayControls.ts:113` | |
| M12 | web | zvýraznění cílů hodu chycené bomby hned zmizí (pořadí `clearAllTargets` × `handleActionResult`) | `frontend/src/match.ts:1243-1246, 358-361, 565-568` | |
| M13 | web | odmítnutá odpověď (přehoz, kostka bloku, lékárník) nechá kouče uvíznout do reloadu | `match.ts:549-578, 487-537, 467-485` | |
| M14 | PHP/web SSOT | pořadí a seznam „čeká se na kouče?“ v mnoha rozcházejících se kopiích ⇒ jedno `GameState::hasPendingQuestion()` + jedno pořadí | `RulesEngine.php:249-275`, `match.ts:242-283,1379-1395`, `GameOrchestrator.php`, `AITurnService.php` | |
| M15 | C++ AI | N1 se může potichu nezahrát (plán ověřuje bez N21a, `next()` s N21a ránu přeskočí; pomocník N1d už odešel, čítač započítal) | `one_cage.cpp:2255,2294,2323,2353` × `3821-3824` | |
| M16 | C++ AI | ✔ `knockDownChance` počítá Defender Stumbles jako 2 stěny (správně 1) — 0,889 místo 0,75; 4. kopie modelu sražení | `one_cage.cpp:1887` (+ `cage_advance.cpp:251`, `macro_actions.cpp:1069`, `blockDieKnockFraction`) | |
| M17 | C++ AI SSOT | `n22bMarkers` = starší kopie výběru markovačů bez P232 `vet` a rezervy rohů ⇒ vada ab18 tudy obchází opravu; má volat `markThreats(..., cage=true)` | `cage_advance.cpp:1013-1085` | |
| M18 | C++ test | chokepoint klece pouští krok do hrozby až 1,0; „nejnižší pásmo“ nehlídá nic; mutace `lim = 1.0` přežije; `:595` předpoklad zmizel z ASSERT | `test_cage_invariants.cpp:113,595`, `cage_advance.cpp:1260` | |
| M19 | C++ test | výjimky odkladu rizika (P244b, P249e) bez testu; smazání `if (blitzFirst) return pick;` přežije | `test_macro_mcts.cpp:935`, `macro_mcts.cpp:441,456,466` | |
| M20 | C++ test | testy, které projdou, i když se chování nestane: `test_bomb_handler.cpp:521` (try/catch bez FAIL), `test_ttm_handler.cpp:258`, `test_bomb_ttm_macros.cpp:72`, `test_one_cage.cpp:3837` | | |
| M21 | PHP test | `WrestleSideStepKoucTest.php:119` hledá `armor_roll` (engine `armour_roll`) — nemůže selhat; `BlitzGfiKoucTest.php:51-58`; `WrestleSideStepKoucTest.php:211`; `hlidatLog` bez pozitivní kontroly | | |
| M22 | PHP data | vyřazené pozice (Storm Vermin, Underworld Troll) v založené DB zůstávají — upsert nemaže | `seed.php:215-216, 346-347` | |
| M23 | měření | P302 krok 2 bez ramene `bez_b`; P249e/f různé jednotky; P248 „0/156“ jako nezávislé (26–50 situací, mez 6–11 %, na tom stojí mez 0,30) | evidence | |

## LOW

- C++ pravidla: P305 zamítnutá akce spálí aktivaci (`action_resolver.cpp:636-645`); předání spotřebuje limit a `hasActed` před kontrolou sousedství (`pass_handler.cpp:309-315`); TTM resolver neověřuje skill/sousedství/Right Stuff/passUsed (`ttm_handler.cpp:9-22`); fumble Hail Mary nejde přehodit (oba enginy, ř. 8336-8337, 929-931); SSOT „jen Stunned“ 3× (`injury.cpp:54/59`, `piling_on.cpp:18`), Juggernaut × Wrestle 2× (`block_handler.cpp:1490/1492`); zastaralé komentáře `move_handler.cpp:394-399, 437`; Swoop šablonu natáčí engine i za člověka (❓ uživatel).
- Pravidla/parita: Claw u Stab a pily v PHP ano, C++ ne (ř. 8018-8022 „during a block“ ⇒ správně C++?; ❓ uživatel); chybí C++ test Stand Firm × Strip Ball (P194/7); docblock `KickoffResolver.php:473`.
- PHP: pořadí `pendingReroll` (`RulesEngine.php:186-193`); kopie fumble/přesnosti (`BombThrowHandler.php:129,163,198`, `ThrowTeamMateHandler.php:160,171`); AI Wrestle 3× (`BlockHandler.php:2316/2431/2475`); Jump Up mimo `ThrowReroll` (`BlockHandler.php:68`); turnover B&C z logu (`BallAndChainHandler.php:158`); Hail Mary „poslední akce“ (`CoachHeuristics.php:366-372`); fallback `movedThisTurn ?? hasMoved` (`MatchPlayerDTO.php:632`); odpovědi `coach` ke klientovi (`PendingStandFirmDTO.php:173`, `PendingGrabDTO.php:120`); latentní IDOR otázek v tahu soupeře (`MatchService.php:287-300`).
- Web: self-XSS `MatchSummary.ts:41,46`, `templates/teams/show.html.twig:108`; registrace ukazuje chybu DB (`PageController.php:74-81`); chybí CSP a hlavičky; `proFailed` chybí v `types.ts:48-58`; polknuté chyby `match.ts:726,1057`; tlačítko Bomb rozhoduje klient (`ActionPanel.ts:71`); tsconfig bez `*.test.ts`; testy escapování modálů jen na `<b>`.
- C++ AI: čítač P157c (`macro_actions.cpp:2622-2633`); `n22Applies` plné `blitzThreat` (`cage_advance.cpp:999`); mrtvá podmínka `:1209`; komentář `:1132-1140`; „stání nestojí TD“ 3× (`cage_advance.cpp:1003/1250`, `one_cage.cpp:420`); P249f 2× (`macro_actions.cpp:1337/1343`); komentáře čítačů N1/N2b (`macro_actions.h:216,223`).
- C++ testy: `unsigned off` ořízne bity ≥ 32 (`test_macro_actions.cpp:5926,5992`); masky bez RAII (`test_one_cage.cpp:2579-2584`); EdgeCage bez `ASSERT plan.valid` (`test_cage_invariants.cpp:1290-1309`); `test_bomb_handler.cpp:599`, `test_action_resolver.cpp:699` bez pozitivní kontroly.
- Měření: `situace.py` nehlídá `libbb_engine.so`; P304 „0/64“ bez pozitivní kontroly; `p302/situace.py` krok 3; řádek P245 zastaralý; chybí `rozbor.py` P245/P248/P249; řádek 753 bez jmenovatelů a σ.

## Bity a mrtvý kód

- **Registry NEJSOU plné:** volný CageFeature 1024 (nikdy nepřidělen) a ExtraFeature 1<<5 (volný od P219) ⇒ komentáře `macro_actions.h:98,107,164,171` nepravdivé; rezerva rohů N24 může dostat vlastní bit (oddělené měření).
- Kandidáti na úklid (❓ uživatel): N2b celé (vypnuté od 27.11., dva vypínače = porušení SSOT, `planLaneBlitz` počítá jen kvůli čítači); `kN1bWiderHit` (s N6 bez účinku); `kFeatSlackSafety` (popis neplatí); `kN7FollowUpThreat`+`kN7bAllBlockers` (kniha: sloučit); `setStandUpEscapeArm`/`setStandUpRemoveStayArm` (jen nestavěný harness); vypnuté větve bez testu: ExtraFeature `kP244BlitzFirst`, `kP253PassPricing`, `kP304ProneBlock`; CageFeature `PathRisk`, `PickupForCage`, `CarrierByCtl`, `CornersPassive`, `TimeRun`, `Sideline`, `LateFill`, `Markers`, `RootVeto`, `SafeRetreat`, `ScoreEarly`, `FallValue`, `SlackSafety`.
- Mrtvý kód PHP: `InjuryResolver::resolveWithPrerolledArmor`, `ActionResolver::getBlockHandler/getBallResolver`, `SeededDiceRoller::getSeed`, kontroly `getPendingReroll()` v `BlitzHandler.php:176-180,259`, `ActionResolver.php:632`; gettery bez volání v Pending*DTO; `getTv1500TeamExtras`; `CoachHeuristics::pVyhozeniZaFaul`; `LearningAICoach.php:480-488`; osiřelé docblocky. C++: `opponentHitThreat` (jen testy). Frontend: `api/client.ts:23-41`, `match.ts:317-318`, `RefereeModal.test.ts:64`.
- ~30 neverzovaných `*.bak_*` v engine/ ⇒ přesunout mimo strom (nemazat).

## Otázky pro uživatele (z review)

1. Claw u Stab a pily — platí (ř. 8018-8022 „during a block“)?
2. Ležící Treeman s pohybem jinam — srovnat C++ podle PHP (4+)?
3. N2b a kandidáti úklidu — odstranit, nebo nechat jako rameno A/B?
4. `LearningAICoach::dveGfiNosiceSmi` — co znamená „levný pád“?
5. Swoop — ptát se kouče-člověka na natočení šablony?
