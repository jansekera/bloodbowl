"""P439 — živá partie (bb_play_session_20261012) s rasami mimo `_RASY`: béčka a ostatní rasy enginu.

Do 29. 12. 2026 `_strany()` četl `_RASY[rasa]` přímo ⇒ PARTIE s `halfling-b`, `human-b`, `orc-b` (a jakoukoli rasou mimo
dwarf/orc/human/skaven) spadla na KeyError. Navíc stejné písmeno na desce u obou stran (human × human-b) by hráče
HOME a AWAY nerozlišilo.
"""
import gzip
import json
import os
import re
import sys

import pytest

sys.path.insert(0, os.path.join(os.path.dirname(__file__), "..", ".."))
import bb_play_session_20261012 as ps  # noqa: E402

bb = ps.bb
KLICE = ("jmena", "kratce", "pismena", "kdo", "role", "legenda")
RASY_ENGINU = ("human", "human-b", "orc", "orc-b", "halfling-b", "halfling", "dwarf", "skaven", "woodelf", "goblin",
               "chaos", "underworld", "chaospact")


# Hodnoty partií z HEAD před P439 doslovně (kontrola P439: porovnání s `_RASY` téhož modulu bylo kruhové);
# P442 (30.12.2026): legendy orků, skavenů a trpaslíků záměrně doplněny o kódy B / BH / BG / S (G jen s Guardem)
_LEGENDA = {
    "human": "role lidé: L lineman · LW lineman Wrestle · T thrower (Pro) · C catcher · BG blitzer s GUARD"
             " · BT blitzer MB+Tackle · BH lovec míče · OG ogre",
    "orc": "role orkové: L · LW lineman Wrestle · T thrower · B blitzer · BG blitzer s GUARD · BP blitzer MB+Pro"
           " · BH lovec míče · KG black orc s GUARD · KX black orc s GUARD a GRAB",
    "skaven": "role skaveni: LW lineman Wrestle · T thrower (Pro) · B storm vermin · BG storm vermin s GUARD"
              " · BH storm vermin lovec míče · R gutter runner"
              " · RW runner Horns+Wrestle · RS runner Sprint · OG rat ogre",
    "dwarf": "role trpaslíci: L longbeard · LW longbeard Wrestle · LG longbeard s GUARD · R runner"
             " · B blitzer · BG blitzer s GUARD · BP blitzer s Pro · SG troll slayer s GUARD · S troll slayer",
}
_HEAD = {"human": ("LIDÉ", "LID", "H", "člověk", "_role_lide"), "orc": ("ORKOVÉ", "ORK", "O", "ork", "_role_orkove"),
         "skaven": ("SKAVENI", "SKA", "S", "skaven", "_role_skaveni"),
         "dwarf": ("TRPASLÍCI", "TRP", "D", "trpaslík", "_role_trpaslici")}


def test_puvodni_partie_beze_zmeny():
    """Partie se základními rasami: tytéž hodnoty jako před P439 (doslovně z HEAD)."""
    for jmeno, partie in ps.PARTIE.items():
        for i, rasa in enumerate(partie["soupisky"]):
            j, k, pis, kdo, role = _HEAD[rasa]
            got = (partie["jmena"][i], partie["kratce"][i], partie["pismena"][i], partie["kdo"][i],
                   partie["role"][i].__name__, partie["legenda"][i])
            assert got == (j, k, pis, kdo, role, _LEGENDA[rasa]), (jmeno, i)


def test_becko_prevezme_zakladni_rasu():
    s = ps._strany("human-b", "orc-b")
    assert s["jmena"] == ("LIDÉ B", "ORKOVÉ B")
    assert s["kratce"] == ("LIB", "ORB")
    assert s["pismena"] == ("H", "O")
    assert s["legenda"][0] == ps._RASY["human"][5]
    assert "TR troll" in s["legenda"][1] and "RT goblin" in s["legenda"][1]
    assert s["legenda"][1] != _LEGENDA["orc"] and ps._RASY["orc"][5] == _LEGENDA["orc"]


@pytest.mark.parametrize("klic,jmeno,kratce", [("humanb", "LIDÉ B", "LIB"), ("Human_B", "LIDÉ B", "LIB"),
                                               ("HUMAN-B", "LIDÉ B", "LIB"), ("dwarf-nw", "TRPASLÍCI NW", "TRN"),
                                               ("dwarfnw", "TRPASLÍCI NW", "TRN"), ("orc-mb", "ORKOVÉ MB", "ORM"),
                                               ("orcmb", "ORKOVÉ MB", "ORM"), ("orcb", "ORKOVÉ B", "ORB"),
                                               ("Orc B", "ORKOVÉ B", "ORB"), ("orc_b", "ORKOVÉ B", "ORB")])
def test_varianty_klice_jako_engine(klic, jmeno, kratce):
    """Engine (roster.cpp) bere humanb / human_b / Human-B; varianty dwarf-nw, orc-mb (TV 1200, partie z logu)."""
    r = ps._rasa(klic)
    assert (r[0], r[1]) == (jmeno, kratce)
    assert r[4] is not ps._rasa("neznama")[4]          # role základní rasy, ne obecné „?“
    if r[0] == "ORKOVÉ B":
        assert r == ps._RASY["orc-b"]                      # vlastní záznam Orc B (legenda s TR, RT), ne obecní orkové


_DEATHROLLER = (4, 7, 1, 10)


# Lineman základní rasy — jediný hráč, který smí mít kód „L“ (kontrola P439: troll a goblin Orc B byli „L“)
_LINEMAN = {"human": (6, 3, 3, 8), "orc": (5, 3, 3, 9), "dwarf": (4, 3, 2, 9)}


@pytest.mark.parametrize("soupisky,tv", [(("human-b", "orc-b"), 1500), (("dwarf-nw", "orc-mb"), 1200),
                                          (("orc", "human"), 1500), (("skaven", "dwarf"), 1500),
                                          (("skaven", "dwarf"), 1200), (("orc", "human"), 1200),
                                          (("skaven", "dwarf"), 1000), (("orc", "human"), 1000),
                                          (("dwarf-nw", "orc-mb"), 1500)])
def test_role_na_skutecne_soupisce(monkeypatch, soupisky, tv):
    """Kódy rolí ze skutečných soupisek enginu (po rozestavení): žádné „?“ a „L“ jen lineman základní rasy."""
    monkeypatch.setattr(ps, "ROSTERS", getattr(ps, "ROSTERS", None), raising=False)   # new_game ho přepisuje; vrátit
    monkeypatch.delenv("BB_SEED", raising=False)
    monkeypatch.setattr(ps, "P", dict(ps.P, soupisky=soupisky, tv=tv, seminko=7, **ps._strany(*soupisky)))
    state, dice = ps.new_game()
    ps.zahaj(state, dice, bb.TeamSide.AWAY)
    pocet, kody = 0, set()
    for p in ps._hraci(state):
        st = (p.stats.movement, p.stats.strength, p.stats.agility, p.stats.armour)
        if st == (0, 0, 0, 0):
            continue
        rasa = soupisky[p.team_side != bb.TeamSide.HOME]
        kod = ps.role(p)
        assert kod != "?", (rasa, st)
        kody.add((rasa, kod))
        if st in ((4, 5, 1, 9), (6, 2, 3, 7)):            # troll a goblin: žádné „G“ (= Guard) bez Guardu
            assert "G" not in kod, (rasa, st, kod)
        if kod == "L" and st != _DEATHROLLER:              # deathroller „L“ = P447 (vlastní test níž)
            assert st == _LINEMAN.get(rasa.split("-")[0], st), (rasa, st, ps.skilly(p))
        # P442 (30.12.2026): deska tvrdí „G v kódu role = Guard“ — platí pro každého hráče kromě OG (ogre lidí, rat ogre:
        #   „G“ bez Guardu) a KX (black orc s Guardem a Grabem). Dřív „BG“/„SG“ podle statů i bez Guardu.
        if kod not in ("OG", "KX"):
            assert ("G" in kod) == ("Guard" in ps.skilly(p)), (rasa, tv, st, kod, ps.skilly(p))
        if st == (7, 3, 3, 8) and rasa.startswith("skaven"):  # storm vermin: BH = Strip Ball (P442)
            assert (kod == "BH") == ("StripBall" in ps.skilly(p)), (tv, kod, ps.skilly(p))
        pocet += 1
    assert pocet >= 22
    if "orc-b" in soupisky:
        assert {("orc-b", "TR"), ("orc-b", "RT")} <= kody


@pytest.mark.xfail(strict=True, reason="P447: deathroller trpaslíků (TV 1000) má kód role L (= lineman)")
def test_deathroller_neni_lineman(monkeypatch):
    monkeypatch.setattr(ps, "ROSTERS", getattr(ps, "ROSTERS", None), raising=False)
    monkeypatch.delenv("BB_SEED", raising=False)
    monkeypatch.setattr(ps, "P", dict(ps.P, soupisky=("dwarf", "orc"), tv=1000, seminko=7, **ps._strany("dwarf", "orc")))
    state, dice = ps.new_game()
    ps.zahaj(state, dice, bb.TeamSide.AWAY)
    kody = [ps.role(p) for p in ps._hraci(state) if p.team_side == bb.TeamSide.HOME
            and (p.stats.movement, p.stats.strength, p.stats.agility, p.stats.armour) == _DEATHROLLER]
    assert kody and "L" not in kody, kody


def test_rasa_mimo_rasy_obecne_udaje():
    s = ps._strany("halfling-b", "woodelf")
    assert s["jmena"] == ("HALFLING-B", "WOODELF")
    assert s["kratce"] == ("HAL", "WOO")
    assert s["pismena"] == ("H", "W")
    assert s["kdo"] == ("halfling-b", "woodelf")
    assert [r(None, (6, 3, 3, 8), []) for r in s["role"]] == ["?", "?"]
    assert s["legenda"] == ("", "")


@pytest.mark.parametrize("home,away", [("human", "human-b"), ("halfling-b", "human"), ("orc-b", "orc"),
                                       ("chaos", "chaospact"), ("goblin", "goblin")])
def test_stejne_pismeno_hoste_dostanou_jine(home, away):
    s = ps._strany(home, away)
    assert s["pismena"][0] == ps._rasa(home)[2]          # domácí beze změny
    assert s["pismena"][1] != s["pismena"][0]
    assert s["pismena"][1] in "XYZ"
    assert s["jmena"][0] == ps._rasa(home)[0]
    assert s["jmena"][1].startswith(ps._rasa(away)[0])   # jméno hostů nejvýš s „ 2“ (stejná zkratka)
    assert s["kratce"][0] != s["kratce"][1]


def test_vsechny_dvojice_ras_enginu_bez_chyby():
    for h in RASY_ENGINU:
        for a in RASY_ENGINU:
            s = ps._strany(h, a)
            assert len(set(s["pismena"])) == 2, (h, a)


def test_ziva_partie_s_becky_vykresli_desku(monkeypatch):
    """Celá cesta: PARTIE s béčky ⇒ new_game, první výkop a deska — buňky hráčů obou stran rozlišené písmenem."""
    monkeypatch.setattr(ps, "ROSTERS", getattr(ps, "ROSTERS", None), raising=False)   # new_game ho přepisuje; vrátit
    monkeypatch.delenv("BB_SEED", raising=False)
    for soupisky in (("human", "human-b"), ("halfling-b", "orc-b"), ("dwarf", "dwarf")):
        monkeypatch.setattr(ps, "P", dict(ps.P, soupisky=soupisky, tv=1500, seminko=7, **ps._strany(*soupisky)))
        state, dice = ps.new_game()
        ps.zahaj(state, dice, bb.TeamSide.AWAY)
        bunky = re.findall(r"\|([A-Za-z])[A-Za-z?]*\d", "\n".join(r for r in ps.board(state).splitlines()
                                                                  if r.startswith("y=")))
        h, a = ps.P["pismena"]
        assert h != a
        pismena = [b.upper() for b in bunky]
        assert pismena.count(h) == 11 and pismena.count(a) == 11, (soupisky, bunky)
        assert "výjimky: OG ogre (bez Guardu), KX black orc s Guardem a Grabem" in ps.board(state)   # P442


def test_legenda_stejne_rasy_jen_jednou(monkeypatch):
    """Výstup desky: legenda rolí lidí jednou u human × human-b, u lidí × orků obě legendy."""
    monkeypatch.setattr(ps, "ROSTERS", getattr(ps, "ROSTERS", None), raising=False)   # new_game ho přepisuje; vrátit
    monkeypatch.delenv("BB_SEED", raising=False)
    for soupisky, cekam in ((("human", "human-b"), {"role lidé:": 1}), (("human", "orc"), {"role lidé:": 1, "role orkové:": 1})):
        monkeypatch.setattr(ps, "P", dict(ps.P, soupisky=soupisky, tv=1500, seminko=7, **ps._strany(*soupisky)))
        state, dice = ps.new_game()
        ps.zahaj(state, dice, bb.TeamSide.AWAY)
        radky = ps.board(state).splitlines()
        for zacatek, pocet in cekam.items():
            assert sum(r.startswith(zacatek) for r in radky) == pocet, (soupisky, zacatek)


def test_domaci_s_x_hoste_dostanou_y():
    """Obecné rasy na X (žádná rasa enginu na X nezačíná): hosté nesmí dostat X, které už mají domácí."""
    s = ps._strany("xeno", "xylo")
    assert s["pismena"] == ("X", "Y")
    assert ps._strany("xeno", "human")["pismena"] == ("X", "H")


def test_stejna_rasa_rozlisena_i_ve_vypisu_hracu():
    s = ps._strany("dwarf", "dwarf")
    assert s["kratce"] == ("TRP", "TR2")
    assert s["jmena"] == ("TRPASLÍCI", "TRPASLÍCI 2")
    assert ps._strany("human", "human-b")["kratce"] == ("LID", "LIB")   # různé zkratky beze změny


def _log(cesta, home, away):
    hrac = lambda i, x: {"id": i, "x": x, "y": 7, "state": 0}   # noqa: E731
    tah = {"active_team": "home", "turn": 3, "half": 1, "home_players": [hrac(1, 10)], "away_players": [hrac(12, 15)],
           "ball_held": False, "ball_carrier_id": -1, "ball_x": 12, "ball_y": 7, "home_score": 0, "away_score": 1}
    with gzip.open(cesta, "wt") as f:
        json.dump({"home_race": home, "away_race": away, "seed": 5, "turn_logs": [tah]}, f)


@pytest.mark.parametrize("home,away", [("dwarf", "skaven"), ("woodelf", "dwarf"), ("dwarf", "dwarf"),
                                       ("orc-mb", "dwarf-nw")])
def test_partie_z_logu(tmp_path, monkeypatch, home, away):
    """Partie z logu (dřív vlastní `_RASY.setdefault`): rasy z logu přes `_strany`, i mimo `_RASY` (woodelf)."""
    monkeypatch.delenv("BB_SEED", raising=False)
    cesta = tmp_path / "g0001.json.gz"
    _log(cesta, home, away)
    p = ps._partie_z_logu(str(cesta), 0)
    assert p["soupisky"] == (home, away)
    for k in ("jmena", "kratce", "pismena", "kdo", "legenda"):
        assert p[k] == ps._strany(home, away)[k], k
    assert p["pozice"] == {1: (10, 7), 12: (15, 7)} and p["skore"] == (0, 1) and p["seminko"] == 5
    assert len(set(p["pismena"])) == 2
    assert set(ps._RASY) == {"dwarf", "orc", "orc-b", "human", "skaven"}   # z logu do `_RASY` nic nepřibude
