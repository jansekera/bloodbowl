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
    monkeypatch.delenv("BB_SEED", raising=False)   # new_game by jím přebil semínko (očekávání bere DiceRoller(seed))
    for soupisky, kuchari in ((["halfling-b", "orc"], 1), (["human-b", "halfling-b"], 2), (["human", "orc"], 0)):
        for seed in range(1, 31):
            monkeypatch.setattr(ps, "P", dict(ps.P, soupisky=soupisky, tv=1500, seminko=seed))
            state, dice = ps.new_game()
            radky = ps.zahaj(state, dice, bb.TeamSide.AWAY)
            assert sum("KUCHAŘ" in r for r in radky) == kuchari, (soupisky, seed, radky)   # P438: čitelný řádek kuchaře
            # očekávání nezávisle: samostatné setup_half se stejnými kostkami (kuchař hází jako první hod partie) —
            #   ne stav po výkopu (Brilliant Coaching / Cheering Fans přidávají přehoz až potom; kontrola P438)
            s = bb.GameState()
            bb.setup_half(s, *ps.ROSTERS, bb.TeamSide.AWAY, dice=bb.DiceRoller(seed))
            po = [r for r in radky if "týmové přehozy po kuchaři" in r]
            assert po == ([f"   týmové přehozy po kuchaři: HOME {s.home_team.rerolls}, AWAY {s.away_team.rerolls}"]
                          if kuchari else []), (soupisky, seed, radky)


def test_los_a_volba_predavaji_kostky():
    """main(): první výkop po losu a po `volba` (cesta kopni, mimo zahaj) — obě lambdy předávají kostky výkopu."""
    kod = open(ps.__file__, encoding="utf-8").read()
    assert "bb.setup_half(s, ROSTERS[0], ROSTERS[1], k) or []" not in kod
    assert kod.count("kopni(prvni_kope, lambda s, k, d: bb.setup_half(s, ROSTERS[0], ROSTERS[1], k, dice=d))") == 2


def test_p438_radek_kuchare_je_citelny(monkeypatch):
    """P438: event_str kuchaře — kdo, hody, zisk, kolik vzal soupeři (dřív obecné „MASTER_CHEF hráč -1 cíl 0 hod 1“).
    Hodnoty události z C++ (game_simulator.cpp resolveMasterChef) i ze skutečného setup_half."""
    monkeypatch.setattr(ps, "P", dict(ps.P, jmena=["Hobiti", "Orkové"]))
    e = {"type": "MASTER_CHEF", "player": -1, "target": 0, "roll": 2, "die1": 2, "die2": 416, "success": False}
    assert ps.event_str(e) == "KUCHAŘ Hobiti (HOME): 3D6 = 4, 1, 6 (4+) -> týmové přehozy +2, soupeři −2"
    e2 = dict(e, target=1, roll=0, die1=0, die2=123)
    assert ps.event_str(e2) == "KUCHAŘ Orkové (AWAY): 3D6 = 1, 2, 3 (4+) -> týmové přehozy +0, soupeři −0"
    # zisk ≠ vzato (soupeř bez přehozů, např. lidé B) — hlídá prohození roll a die1 (kontrola P438)
    e3 = dict(e, target=1, roll=3, die1=0, die2=646)
    assert ps.event_str(e3) == "KUCHAŘ Orkové (AWAY): 3D6 = 6, 4, 6 (4+) -> týmové přehozy +3, soupeři −0"
    for seed in range(1, 21):
        s = bb.GameState()
        ev = bb.setup_half(s, bb.get_developed_roster("orc", 1500), bb.get_developed_roster("halfling-b", 1500),
                           bb.TeamSide.HOME, dice=bb.DiceRoller(seed))
        (k,) = [x for x in ev if x["type"] == "MASTER_CHEF"]
        hody = [int(c) for c in str(k["die2"])]
        assert len(hody) == 3 and k["roll"] == sum(h >= 4 for h in hody), (seed, k)
        assert (s.home_team.rerolls, s.away_team.rerolls) == (3 - k["die1"], 4 + k["roll"]), (seed, k)
        assert ps.event_str(k) == (f"KUCHAŘ Orkové (AWAY): 3D6 = {hody[0]}, {hody[1]}, {hody[2]} (4+) -> "
                                   f"týmové přehozy +{k['roll']}, soupeři −{k['die1']}"), (seed, k)
