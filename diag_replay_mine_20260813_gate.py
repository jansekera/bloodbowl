"""Korpus se ZAPNUTOU bránou klece (noc 13.→14.08.2026).

Proč vzniká: v korpusu z 11.08. je `plán: NOT_CONSULTED` ve 100 % kol, protože
`cageAdvance` je v produkci vypnutá. Dokud se nezapne, **nelze spočítat K9b**
(kvóta je funkcí odporu, a `resistance` je všude 0), `paceAch` se loguje jako
0.0, a hranice S2/S3/S4 v rozložení situací se podle volby konstanty hýbe mezi
6 a 354 koly. Tři nezávislé měřicí díry, jedna příčina.

⚑ POTŘEBUJEME HO BEZ OHLEDU NA VÝSLEDEK A/B `run_gate_20260813.sh`.
   To A/B se ptá „hraje se s bránou lépe?". Tenhle korpus se ptá „co brána
   vlastně dělá?" — a na to potřebujeme odpověď i tehdy (zvlášť tehdy), když
   A/B vyjde neprůkazně.

⚑ KONFIGURACE JE ZÁMĚRNĚ TOTOŽNÁ s korpusem `diag_replay_mine_20260811b_data`
   — tytéž seedy, tíž soupeři, totéž pořadí orientací, TV1200, MCTS-100,
   vf_blend=0.0, tytéž váhy. **Jediný rozdíl je zapnutá brána na NAŠÍ straně.**
   ⇒ Srovnání je párové hra po hře, ne dvě nezávislé sady. Rozdíl v K9a, K29,
   K31 a K36 mezi korpusy je pak přímo dopadem brány na chování, ne šum
   mezi vzorky. NEMĚNIT ani jednu z konstant níž.

⚑ Brána se zapíná té straně, kde stojí trpaslík — `cage_advance` je per-side
   a hry se střídají doma/venku.

Usage:
    python3 diag_replay_mine_20260813_gate.py collect [n=120]
"""
import gzip
import json
import os
import sys
import time
from multiprocessing import Pool
from pathlib import Path

# Vše až po DATA_ROOT musí zůstat shodné s diag_replay_mine_20260811b.py,
# jinak přestane platit párovost korpusů.
# ⭐ 19.08.: přibylo ZRCADLO (uživatel). Měřák klece je „dal drive TD do konce
# půle", a zrcadlo je zrovna ten matchup, kde vzniká 0:0 — podpis rasy — a
# v žádném měření konverze dosud nebylo. Seznam je nově vstup prostředí, aby
# šlo sebrat samostatný zrcadlový korpus, aniž se přepisuje baseline.
# ⚠️ Přidáním do DEFAULTU se mění SKLADBA příštích baselinů: dnešní
# `corpus_baseline_20260819` má čtyři soupeře, příští bude mít pět, takže se
# jejich souhrnné řádky (VŠE) nesmí srovnávat přímo. Per-soupeř řádky ano.
OPPONENTS = os.environ.get("OPPONENTS", "skaven,wood-elf,orc,human,dwarf").split(",")
# 21.08.2026: dosud byl domácí VŽDY trpaslík, takže korpus uměl jen kříže
# "dwarf vs X" -- pět z patnácti dvojic. HOME_RACE to otevírá, aniž se cokoli
# mění pro dosavadní volání (default je pořád dwarf, orientace se dál střídá
# podle idx % 2, takže každý sběr pokrývá obě strany).
HOME_RACE = os.environ.get("HOME_RACE", "dwarf")
W = "weights_best.json"
POLICY_PATH = "weights_policy.json"
TV, VF_BLEND, MCTS = 1200, 0.0, 100
# TV (2.12.2026): úroveň sestav z prostředí — výchozí 1200 (ab14–ab18 a starší data); 1500 = sestavy P165 podle
#   doktríny rohů (+ goblini, chaos). Uživatel 2.12.: chaos proti orkům ⇒ obě strany TV1500.
TV = int(os.environ.get("TV", TV))
WORKERS = int(os.environ.get("WORKERS", "10"))

# Parametrizace přes prostředí, aby existovala JEDNA implementace sběru místo
# třetí kopie téhož souboru. Defaulty reprodukují gate korpus z 13.08. beze
# změny; velký noční korpus si přepíná bránu, adresář i seed.
#   CAGE_GATE=1  brána zapnutá na NAŠÍ straně (default, gate korpus)
#   CAGE_GATE=0  produkční stav -- A/B brány 13.08. NEPROŠLO, takže korpus,
#                který má popisovat hranou hru, ji má vypnutou
CAGE_GATE = os.environ.get("CAGE_GATE", "1") != "0"
#   DAUNTLESS=0  vypne nabídku bloku oceňující sílu, na kterou by Dauntless
#                srovnal (P13). ⚠️ 17.08.: DEFAULT JE TEĎ 1, protože A/B prošlo
#                a produkce to má zapnuté — korpus, který má popisovat hranou
#                hru, ji musí mít zapnutou taky. S defaultem 0 by se od teď
#                sbíral korpus jiného enginu, než jaký běží.
#                Platí pro OBĚ strany: není to naše doktrína, je to filtr, který
#                neviděl dovednost, kterou resolver už ctí — na jedné straně by
#                to srovnávalo dva různé enginy, ne dvě ramena.
DAUNTLESS = os.environ.get("DAUNTLESS", "1") != "0"
#   ⛔ BLITZ_CONT ZRUŠENO 07.09.2026 -- M1/N10 nasazeno do produkce (noc
#     27.->28.08.: +0,0177 ± 0,0069, předpovědi 6/6). Engine už žádný přepínač
#     nemá a chová se vždy tak, jak se dřív choval jen se zapnutým ramenem:
#     blitz nechává aktivaci otevřenou (BB2016 ř. 347-350), blitzující dostane
#     nabídku ústupu a follow-up je VOLBA. Korpus sbíraný přes tenhle skript
#     tedy hraje totéž co produkce -- což je týž důvod, proč má DAUNTLESS
#     default 1.
BASE_SEED = int(os.environ.get("SEED_BASE", "20260811"))
DATA_ROOT = Path(os.environ.get(
    "DATA_ROOT", "diag_replay_mine_20260813_gate_data"))


def _add_engine_to_path() -> None:
    """bb_engine je zkompilovaná .so v engine/build, ne nainstalovaný balík.
    Stejně jako `diag_utils.py:69-70`; ve workeru zvlášť, aby to platilo i při
    startovací metodě `spawn` (fork by cestu zdědil, spawn ne)."""
    # ENGINE_DIR (25.11.2026, N1 A/B): zmrazená kopie .so, aby přestavba engine/build během běhu korpus nezměnila
    for p in (os.environ.get("ENGINE_DIR", "engine/build"), "python"):
        if p not in sys.path:
            sys.path.insert(0, p)


def _dwarf_half(bb_engine, name: str, dwarf_home: bool):
    """Čítač enginu: starší vrací jedno pole (obě strany dohromady), nový [domácí…, hosté…] — vrátí trpasličí část."""
    if not hasattr(bb_engine, name):
        return None
    v = list(getattr(bb_engine, name)())
    if name == "take_n2_lane_blitz":
        per = 3
    else:
        per = 6
    if len(v) == 2 * per:
        return v[:per] if dwarf_home else v[per:]
    return v


def _game_worker(args: tuple) -> dict:
    seed, idx, out_path = args
    os.nice(19)
    _add_engine_to_path()
    import bb_engine
    # EXTRA_FEATURES_OFF (25.11.2026, N1 A/B): maska vypnutých úprav (ExtraFeature) pro rameno A/B, obě strany
    off = int(os.environ.get("EXTRA_FEATURES_OFF", "0"), 0)
    n2b = os.environ.get("N2B_ON") == "1"   # N2B_ON=1 (27.11.2026): N2b je v enginu vypnuté, pro A/B jde zapnout
    opp = OPPONENTS[(idx // 2) % len(OPPONENTS)]
    dwarf_home = (idx % 2 == 0)          # obě orientace, ať se nemíchá bias
    if os.environ.get("BOTH_SIDES") == "1":
        # staré chování (do 26.11.2026): maska i N2b oběma stranám — soupeř má tutéž AI s řadičem klece
        if off:
            bb_engine.set_extra_features_off(off)
        if n2b:
            bb_engine.set_n2b_lane_blitz(True)
    else:
        # 27.11.2026: rameno A/B mění jen trpaslíky; soupeř hraje s OPP_FEATURES_OFF / OPP_N2B_ON (výchozí: produkce)
        opp_off = int(os.environ.get("OPP_FEATURES_OFF", "0"), 0)
        opp_n2b = os.environ.get("OPP_N2B_ON") == "1"
        home_off, away_off = (off, opp_off) if dwarf_home else (opp_off, off)
        home_n2b, away_n2b = (n2b, opp_n2b) if dwarf_home else (opp_n2b, n2b)
        bb_engine.set_side_features(home_off, away_off, home_n2b, away_n2b)
    ra, rb = (HOME_RACE, opp) if dwarf_home else (opp, HOME_RACE)
    hr = bb_engine.get_developed_roster(ra, TV)
    ar = bb_engine.get_developed_roster(rb, TV)
    lgr = bb_engine.simulate_game_logged(
        hr, ar, home_ai="macro_mcts", away_ai="macro_mcts",
        seed=seed, mcts_iterations=MCTS,
        weights_path=W, away_weights_path=W,
        epsilon=0.0, vf_blend=VF_BLEND,
        policy_weights_path=POLICY_PATH,
        # 18.11.2026: parametr `cage_advance` binding už nemá (klec je v produkci bez ramene) ⇒ CAGE_GATE se ignoruje
        dauntless_in_offer=DAUNTLESS,
    )
    turns = lgr.get_turn_logs()
    rec = {
        "seed": seed, "home_race": ra, "away_race": rb,
        "home_score": lgr.result.home_score, "away_score": lgr.result.away_score,
        "turn_logs": turns,
        # N1 čítač (vyzkoušeno, cíl, blok, blitz) — počítá i hledání; chybí u starších enginů
        # čítače: od 27.11.2026 po stranách [domácí, hosté] ⇒ uloží se jen trpasličí polovina (+ celé pod *_obe)
        "n1": _dwarf_half(bb_engine, "take_n1_path_clear", dwarf_home),
        "n2": _dwarf_half(bb_engine, "take_n2_lane_blitz", dwarf_home),
        "n2b": _dwarf_half(bb_engine, "take_n2b_lane_blitz", dwarf_home),
    }
    with gzip.open(out_path, "wt") as f:
        json.dump(rec, f, default=lambda o: o.tolist() if hasattr(o, "tolist") else o)
    return {"seed": seed, "hs": lgr.result.home_score, "as": lgr.result.away_score,
            "races": f"{ra}/{rb}", "n_turns": len(turns)}


def _check_frozen_engine() -> None:
    """ENGINE_DIR musí zmrazit i libbb_engine.so (26.11.2026: Python modul je jen vazba, engine je sdílená knihovna
    s RUNPATH na engine/build — bez kopie a LD_LIBRARY_PATH by proces spuštěný po přestavbě hrál nový kód)."""
    ed = os.environ.get("ENGINE_DIR")
    if not ed:
        return
    lib = Path(ed) / "libbb_engine.so"
    ld = os.environ.get("LD_LIBRARY_PATH", "").split(":")
    if not lib.exists() or os.path.abspath(ed) not in [os.path.abspath(x) for x in ld if x]:
        sys.exit(f"ENGINE_DIR={ed}: chybí kopie libbb_engine.so nebo LD_LIBRARY_PATH={ed} — zmrazení by nebylo úplné")


def cmd_collect(n: int) -> None:
    _check_frozen_engine()
    DATA_ROOT.mkdir(parents=True, exist_ok=True)
    tasks = [(BASE_SEED + i, i, str(DATA_ROOT / f"g{i:04d}.json.gz"))
             for i in range(n)]
    t0 = time.time()
    done = 0
    with Pool(WORKERS) as pool:
        for r in pool.imap_unordered(_game_worker, tasks):
            done += 1
            print(f"[{done}/{n}] seed={r['seed']} {r['races']} "
                  f"{r['hs']}-{r['as']} turns={r['n_turns']} "
                  f"({time.time()-t0:.0f}s)", flush=True)
    Path(DATA_ROOT / "COLLECT_DONE").touch()
    print(f"HOTOVO {n} her za {time.time()-t0:.0f}s", flush=True)


if __name__ == "__main__":
    cmd = sys.argv[1] if len(sys.argv) > 1 else "collect"
    if cmd == "collect":
        cmd_collect(int(sys.argv[2]) if len(sys.argv) > 2 else 120)
    else:
        print(__doc__)
