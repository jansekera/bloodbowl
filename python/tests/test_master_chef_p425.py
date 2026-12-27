"""P425 (27.12.2026): Python `setup_half` s kostkami hází kuchaře (Halfling Master Chef, ř. 2883-2891).

Do 27.12. předávala vazba `dice=nullptr` ⇒ v živé partii (bb_play_session) kuchař v 1. poločase nehodil, jen ve
2. (`setup_second_half`). Bez kostek (stavba pozice, zrcadlo) se dál nehází nic. Pozitivní kontrola: tým bez kuchaře
(orkové) nehází ani s kostkami.
"""
import os
import sys

sys.path.insert(0, os.path.join(os.path.dirname(__file__), "..", ".."))
import bb_play_session_20261012 as ps  # noqa: E402

bb = ps.bb


def _rr(s):
    return s.home_team.rerolls, s.away_team.rerolls


def test_setup_half_s_kostkami_hazi_kuchare_bez_kostek_ne():
    hobiti, orkove = bb.get_developed_roster("halfling-b", 1500), bb.get_developed_roster("orc", 1500)
    s = bb.GameState()
    assert bb.setup_half(s, hobiti, orkove, bb.TeamSide.AWAY) == []
    assert _rr(s) == (4, 3), "bez kostek přehozy podle soupisky"

    hody = 0
    for seed in range(1, 41):
        s = bb.GameState()
        ev = bb.setup_half(s, hobiti, orkove, bb.TeamSide.AWAY, dice=bb.DiceRoller(seed))
        kuchar = [e for e in ev if e["type"] == "MASTER_CHEF"]
        assert len(kuchar) == 1, f"seed {seed}: jeden hod kuchaře (domácí hobiti)"
        hody += 1
        h, a = _rr(s)
        assert h >= 4 and a <= 3 and (h - 4) >= (3 - a), f"seed {seed}: zisk {h - 4}, soupeři −{3 - a}"
    assert hody == 40

    zmena = 0
    for seed in range(1, 41):
        s = bb.GameState()
        bb.setup_half(s, hobiti, orkove, bb.TeamSide.AWAY, dice=bb.DiceRoller(seed))
        zmena += _rr(s) != (4, 3)
    assert zmena > 20, "kuchař ve většině ze 40 začátků něco změnil (P(0 úspěchů) = 1/8)"


def test_bez_kuchare_s_kostkami_nic():
    orkove = bb.get_developed_roster("orc", 1500)
    s = bb.GameState()
    assert [e for e in bb.setup_half(s, orkove, orkove, bb.TeamSide.HOME, dice=bb.DiceRoller(3))
            if e["type"] == "MASTER_CHEF"] == []
    assert _rr(s) == (3, 3)


def test_zahaj_zive_partie_hodi_kuchare(monkeypatch):
    """bb_play_session `zahaj` (první výkop) s béčkem: kuchař hodí a jeho řádek je ve výpisu. Pozitivní kontrola:
    lidé × orkové bez kuchaře — žádný řádek kuchaře."""
    monkeypatch.setattr(ps, "ROSTERS", getattr(ps, "ROSTERS", None), raising=False)   # new_game ho přepisuje
    for soupisky, kuchari in ((["halfling-b", "orc"], 1), (["human-b", "halfling-b"], 2), (["human", "orc"], 0)):
        monkeypatch.setattr(ps, "P", dict(ps.P, soupisky=soupisky, tv=1500, seminko=5))
        state, dice = ps.new_game()
        radky = ps.zahaj(state, dice, bb.TeamSide.AWAY)
        assert sum("MASTER_CHEF" in r for r in radky) == kuchari, (soupisky, radky)


def test_los_a_volba_predavaji_kostky():
    """main(): první výkop po losu a po `volba` (cesta kopni, mimo zahaj) — obě lambdy předávají kostky výkopu."""
    kod = open(ps.__file__, encoding="utf-8").read()
    assert "bb.setup_half(s, ROSTERS[0], ROSTERS[1], k) or []" not in kod
    assert kod.count("kopni(prvni_kope, lambda s, k, d: bb.setup_half(s, ROSTERS[0], ROSTERS[1], k, dice=d))") == 2
