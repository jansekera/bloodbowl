# Vyzkoušeno — nevyšlo

Uživatel 3.12.2026: *„úklid co nevyšlo a zapiš, ať víme, když si to později vymyslím znovu“.*

Rejstřík nápadů, které se v enginu udělaly, změřily a **zahodily**. Kód má být z enginu pryč (zůstává v gitu —
commit odstranění je u položky; dokud tam commit není, kód v enginu ještě je). **Než se začne dělat něco nového, grep sem** (`grep -i "<slovo>" evidence/vyzkouseno_nevyslo.md`).
Když se nápad vrátí, nemusí být špatný — ale musí se říct, **co je teď jinak** proti měření níž.

Kniha úkolů (`task_queue.md`) zůstává jediný seznam úkolů; tady je jen trvalý záznam „proč ne“ s čísly.

| nápad | co dělal | jak se měřilo a výsledek | proč pryč | kdy, kód |
|---|---|---|---|---|
| **N2b — blitz do pruhu klece hned po postupu** | Řadič klece po postupu sám zahrál blitz na soupeře 1–3 sloupce před nosičem (±2 řady), před zaostalci; ne zeď P233, ne rohy, ne držení P232/P230/P180, ne při zdržování TD. Uživatel 26.11.: „1 má se zahrát, když se vybere — nevybírat z jiných“. Motivace: ve 105 tazích s míčem a soupeřem v pruhu žádný blitz, 41 mimo pruh. | A/B jen trpaslíci 128+128 her (ab8, 28.11.): výhry proti orkům 11 → 8, **turnovery 33 → 58**, proti elfům výhry 12 → 8. Varianta **N2b2** jen na 2+ kostky (ab10): ještě hůř — TD proti orkům 16 → 11, proti elfům 34 → 27. Přehrání g0005: turnover byl úhyb 3+ v hledání, ne doběh N2b ⇒ škoda rozptýlená — blitz se spotřebuje hned po postupu a pak chybí. | Uživatel 28.11. „1 ano“ ⇒ NEDĚLAT; platí **N2** (blitz do pruhu jen jako přednostní nabídka hledání). Kód byl dál vypnutý v enginu (dva vypínače, výpočet kandidáta jen pro čítač) — měsíční review 3.12. | uzavřeno 28.11.; ⚠️ kód ještě v enginu (6.12.: `one_cage.cpp`, `macro_actions.cpp`) — odstranění čeká (stav_20261203 krok 2) |
