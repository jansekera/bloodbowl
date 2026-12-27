"""P130: rozhodnutí kouče uprostřed akce (vazba execute_action_coach) a výpis otázek v partii.

Pozitivní kontrola: test projde jen tehdy, když se v odehraných akcích objeví KAŽDÝ druh otázky,
který soupisky lidí a orků TV1500 umožňují — měřidlo, které se nikdy nezeptá, by jinak prošlo.
Výjimka: touchback (test_tri_otazky_a4_v_zive_partii) kopou orkové TV1100 bez Kick (P428).
"""
import os
import sys

sys.path.insert(0, os.path.join(os.path.dirname(__file__), "..", ".."))
import bb_play_session_20261012 as ps  # noqa: E402

bb = ps.bb
H, A = bb.TeamSide.HOME, bb.TeamSide.AWAY


def otisk(s):
    hraci = tuple((i, s.get_player(i).position.x, s.get_player(i).position.y, str(s.get_player(i).state))
                  for i in range(1, 23))
    return (hraci, s.home_team.rerolls, s.away_team.rerolls, s.ball.position.x, s.ball.position.y,
            s.ball.is_held, str(s.active_team))


def nova_hra(seed):
    s = bb.GameState()
    bb.setup_half(s, bb.get_developed_roster("human", 1500), bb.get_developed_roster("orc", 1500), A)
    d = bb.DiceRoller(seed)
    bb.simple_kickoff(s, d)
    return s, d


def test_otazka_vrati_stav_i_kostky_a_potka_vsechny_druhy():
    videno = set()
    for seed in range(1, 31):
        s, d = nova_hra(seed)
        for krok in range(100):
            akce = list(bb.get_available_actions(s))
            if not akce or s.phase != bb.GamePhase.PLAY:
                break
            ostre = [a for a in akce if any(k in str(a.type) for k in ("BLOCK", "BLITZ", "PASS"))] or akce
            a = ostre[(seed * 7 + krok * 13) % len(ostre)]
            odpovedi = []
            for pokus in range(12):
                pred = otisk(s)
                r, ev, q = bb.execute_action_coach(s, a, d, H, odpovedi)
                if q is None:
                    assert r is not None
                    break
                assert r is None
                videno.add(q["question"])
                assert otisk(s) == pred, "otázka nesmí změnit stav"
                _, _, q2 = bb.execute_action_coach(s, a, d, H, odpovedi)
                assert q2 == q, "stejné kostky ⇒ stejná otázka"
                assert ps.otazka_str(q).startswith("❓")
                volby = [i for i in range(8) if q["options"] & (1 << i)]
                assert volby and 0 in volby or q["question"] == "BLOCK_FACE"
                odpovedi.append(volby[(seed + krok + pokus) % len(volby)])
            else:
                raise AssertionError("akce se ptá donekonečna")
    assert videno >= {"REROLL", "BLOCK_REROLL", "BLOCK_FACE", "USE_DODGE", "USE_WRESTLE",
                      "USE_STAND_FIRM", "USE_SIDE_STEP", "USE_FOLLOW_UP", "USE_APOTHECARY"}, videno


def test_neplatna_odpoved_nic_nezmeni():
    for seed in range(1, 31):
        s, d = nova_hra(seed)
        for a in bb.get_available_actions(s):
            _, _, q = bb.execute_action_coach(s, a, d, H, [])
            if q is None:
                break                      # akce proběhla, stav se změnil -- další semínko
            pred = otisk(s)
            spatna = next(i for i in range(8) if not q["options"] & (1 << i))
            try:
                bb.execute_action_coach(s, a, d, H, [spatna])
            except Exception:
                assert otisk(s) == pred
                return
            raise AssertionError("neplatná odpověď měla skončit chybou")
    raise AssertionError("žádná otázka se nenašla — test nic neověřil")


def test_p309_otazka_juggernaut_ve_vypisu_a_odpoved():
    """P309: Juggernaut v blitzu (ř. 8191-8195 "may choose") — otázka má text a „ano“ = převést na Pushed (1)."""
    q = {"question": "USE_JUGGERNAUT", "player": 3, "other": 15, "roll": 0, "target": 0, "options": 3}
    assert "Juggernaut" in ps.otazka_str(q) and ps.otazka_str(q).startswith("❓")
    assert ps.preloz_odpoved(q, "ano") == 1
    assert ps.preloz_odpoved(q, "ne") == 0


def test_bez_kouce_se_druha_strana_nepta():
    # kouč je AWAY, na tahu HOME: přehozy HOME zůstávají automatické; ptát se smí jen na skilly AWAY
    s, d = nova_hra(3)
    for krok in range(60):
        akce = list(bb.get_available_actions(s))
        if not akce or s.phase != bb.GamePhase.PLAY or s.active_team != H:
            break
        _, _, q = bb.execute_action_coach(s, akce[(krok * 5) % len(akce)], d, A, [])
        if q is not None:
            assert q["question"].startswith("USE_"), q
            assert s.get_player(q["player"]).team_side == A
            break


def test_preklad_odpovedi():
    prehoz = {"question": "REROLL", "player": 1, "other": -1, "roll": 2, "target": 4, "options": 0b011}
    assert ps.preloz_odpoved(prehoz, "ne") == 0
    assert ps.preloz_odpoved(prehoz, "tym") == 1
    assert ps.preloz_odpoved(prehoz, "pro") is None          # Pro není mezi možnostmi
    skill = {"question": "USE_DODGE", "player": 5, "other": 20, "roll": 0, "target": 0, "options": 0b11}
    assert ps.preloz_odpoved(skill, "ano") == 1 and ps.preloz_odpoved(skill, "ne") == 0
    assert ps.preloz_odpoved(skill, "tym") is None
    kostka = {"question": "BLOCK_FACE", "player": 1, "other": 16, "roll": (3 + 1) | ((0 + 1) << 3), "target": 2,
              "options": (1 << 3) | (1 << 0)}
    assert ps.preloz_odpoved(kostka, "3") == 3
    assert ps.preloz_odpoved(kostka, "4") is None
    assert "Defender Stumbles" in ps.otazka_str(kostka) and "lebka" in ps.otazka_str(kostka)


def test_preklad_odpovedi_follow_up_a_lekarnik():
    # P201 (1) a (12): ano / ne; u výběru výsledku lékárníka „1“ = první hod, „2“ = druhý
    f = {"question": "USE_FOLLOW_UP", "player": 1, "other": 16, "roll": 0, "target": 0, "options": 0b11}
    assert ps.preloz_odpoved(f, "ano") == 1 and ps.preloz_odpoved(f, "ne") == 0
    assert "následovat" in ps.otazka_str(f)
    ko = {"question": "USE_APOTHECARY", "player": 11, "other": -1, "roll": -1, "target": 0, "options": 0b11}
    assert ps.preloz_odpoved(ko, "ano") == 1 and "KO" in ps.otazka_str(ko)
    cas = dict(ko, roll=7)
    assert "MRTEV" in ps.otazka_str(cas)
    vyber = {"question": "APOTHECARY_PICK", "player": 11, "other": -1, "roll": 7, "target": 0, "options": 0b11}
    assert ps.preloz_odpoved(vyber, "1") == 0 and ps.preloz_odpoved(vyber, "2") == 1
    assert ps.preloz_odpoved(vyber, "ano") is None
    assert "MRTEV" in ps.otazka_str(vyber) and "Badly Hurt" in ps.otazka_str(vyber)
    ev = {"type": "APOTHECARY", "player": 11, "target": -1, "roll": -1, "success": True, "die1": 0, "die2": 0,
          "to": (0, 0)}
    assert "omráčený" in ps.event_str(ev)


def test_vypis_prehozu():
    e = {"type": "REROLL", "player": 7, "target": -1, "roll": 0, "success": True, "die1": 2, "die2": 5, "to": (0, 0)}
    assert "původní hod 2" in ps.event_str(e) and "nový hod 5" in ps.event_str(e)
    e.update(roll=3, die1=2, die2=0, success=False)
    assert "PROPADL" in ps.event_str(e)


def test_prvni_vykop_respektuje_kopajici_stranu():
    # P195: setup_half nenastavoval state.kicking_team ⇒ výkop vždy proběhl, jako by kopali AWAY.
    # Po výkopu je (až na události výkopu) na tahu ten, kdo PŘIJÍMÁ.
    for kope, prijima in ((H, A), (A, H)):
        na_tahu = []
        for seed in range(1, 41):
            s = bb.GameState()
            d = bb.DiceRoller(seed)
            bb.setup_half(s, bb.get_developed_roster("human", 1500), bb.get_developed_roster("orc", 1500), kope)
            assert s.kicking_team == kope
            bb.simple_kickoff(s, d)
            na_tahu.append(s.active_team)
        assert na_tahu.count(prijima) > 30, (kope, na_tahu.count(prijima))


def test_vypis_vykopu():
    # P200 (3) a P201 (13): výkop má ve výpisu rozptyl, tabulku a návrat z KO
    e = {"type": "KICKOFF", "player": -1, "target": -1, "roll": 1, "success": True, "die1": 3, "die2": 8,
         "from": (3, 7), "to": (2, 6)}
    r = ps.event_str(e)
    assert "D6 = 3" in r and "Kick půlí 3 -> 1" in r and "D8 = 8" in r and "(2, 6)" in r
    e.update(type="KICKOFF_TABLE", roll=6, target=6)
    assert "2D6 = 6" in ps.event_str(e) and "Cheering Fans" in ps.event_str(e)
    e.update(type="KO_RECOVERY", player=4, roll=3, success=False)
    assert "zůstává v KO" in ps.event_str(e)
    # celý výkop: ve 40 výkopech se objeví tabulka v každém a aspoň jednou přesun i reroll navíc
    tabulka = presun = rr = 0
    for seed in range(1, 41):
        s, d = ps.new_game(seed)
        out = ps.zahaj(s, d, A)
        tabulka += sum("VÝKOPOVÁ TABULKA" in l for l in out)
        presun += any("přesun při výkopu" in l for l in out)
        rr += any("týmové rerolly" in l for l in out)
    assert tabulka == 40 and presun > 0 and rr > 0, (tabulka, presun, rr)


def test_vypis_p201_body_2_3_4_9_11():
    u = lambda **kw: dict({"player": 7, "target": -1, "roll": 0, "success": True, "die1": 0, "die2": 0,
                           "from": (0, 0), "to": (0, 0)}, **kw)
    assert "potřeba 3+, padlo 4" in ps.event_str(u(type="PASS", roll=3, die1=4))                   # (9)
    assert "ZRANĚNÍ" in ps.event_str(u(type="INJURY", roll=10, die1=5, die2=5))                    # (2)
    lek = ps.event_str(u(type="APOTHECARY", roll=0, die1=8, die2=1))
    assert "REZERV" in lek and "vrátí se příští zápas" not in lek                                   # (3)
    assert "STAND FIRM" in ps.event_str(u(type="SKILL", roll=ps.SKILL_NAMES.index("StandFirm")))    # (4)
    assert "engine" in ps.event_str(u(type="REROLL", roll=4))                                      # (11)


def test_vypis_mighty_blow():
    # P201 (8): kam se započetl +1, a modifikátor u hodu zvlášť
    u = lambda **kw: dict({"player": 12, "target": -1, "roll": 0, "success": True, "die1": 0, "die2": 0,
                           "from": (0, 0), "to": (0, 0)}, **kw)
    mb = ps.SKILL_NAMES.index("MightyBlow")
    assert "+1 na brnění" in ps.event_str(u(type="SKILL", roll=mb, die1=1))
    assert "+1 na zranění" in ps.event_str(u(type="SKILL", roll=mb, die1=2))
    assert "9 (4+4 +1)" in ps.event_str(u(type="ARMOR_BREAK", roll=9, die1=4, die2=4))
    assert "8 (4+4)" in ps.event_str(u(type="ARMOR_BREAK", roll=8, die1=4, die2=4))


def test_kouc_za_obe_strany():
    # P201 (6): s both_sides se ptá i strana, za kterou by jinak rozhodl engine
    s, d = nova_hra(3)
    ptala = set()
    for seed in range(1, 31):
        s, d = nova_hra(seed)
        for krok in range(80):
            akce = list(bb.get_available_actions(s))
            if not akce or s.phase != bb.GamePhase.PLAY:
                break
            a = akce[(seed * 7 + krok * 13) % len(akce)]
            odp = []
            for _ in range(12):
                r, ev, q = bb.execute_action_coach(s, a, d, H, odp, True)
                if q is None:
                    break
                ptala.add(s.get_player(q["player"]).team_side)
                odp.append(next(i for i in range(8) if q["options"] & (1 << i)))
    assert ptala == {H, A}, ptala


def test_varovani_nosic_s_rozehranou_akci():
    # P201 (7) a (15): najít v náhodných hrách nosiče po pohybu, který ještě smí přihrát/předat
    nalezeno = 0
    for seed in range(1, 60):
        s, d = nova_hra(seed)
        for krok in range(120):
            akce = list(bb.get_available_actions(s))
            if not akce or s.phase != bb.GamePhase.PLAY:
                break
            if s.ball.is_held:
                n = s.ball.carrier_id
                tah = [a for a in akce if a.player_id == n and str(a.type).endswith("MOVE")]
                if tah:                                   # nosič udělá krok ⇒ akce je rozehraná
                    bb.execute_action_logged(s, tah[0], d)
                    akce = list(bb.get_available_actions(s))
                    jiny = [a for a in akce if a.player_id not in (n, -1) and a.player_id is not None and a.player_id > 0]
                    prihr = [a for a in akce if a.player_id == n and str(a.type).split(".")[-1] in ("PASS", "HAND_OFF")]
                    if jiny and prihr and s.get_player(n).team_side == s.active_team:
                        assert ps.varovani_nosic(s, akce, jiny[0]) is not None
                        assert ps.varovani_nosic(s, akce, prihr[0]) is None     # nosič sám: bez varování
                        nalezeno += 1
                        break
            bb.execute_action_logged(s, akce[(seed * 7 + krok * 13) % len(akce)], d)
    assert nalezeno >= 3, nalezeno                        # pozitivní kontrola: situace opravdu nastala


def test_varovani_blok_ktery_by_ai_nedala():
    # P243 (uživatel 3.11.2026): ruční BLOCK, který AI sama nedá (kostky volí obránce, 1 kostka bez
    # Block a Wrestle), server odmítne s varováním; ostatní bloky projdou. Kostky ve varování se musí
    # shodovat s tím, kolik jich blok opravdu hodí (v partii 2 se plán a provedení rozešly).
    varovano = povoleno = porovnano = dauntless_videt = bez_hodu = 0
    for seed in range(1, 80):
        s, d = nova_hra(seed)
        for krok in range(150):
            akce = list(bb.get_available_actions(s))
            if not akce or s.phase != bb.GamePhase.PLAY:
                break
            bloky = [a for a in akce if a.type.name == "BLOCK"]
            for b in bloky:
                k = bb.block_dice_count(s, b.player_id, b.target_id, True)   # jako nabídka AI
                v = ps.varovani_blok(s, b)
                u = s.get_player(b.player_id)
                ma = lambda jm, u=u: u.has_skill_index(ps.SKILL_NAMES.index(jm))   # noqa: E731
                nese = s.ball.is_held and s.ball.carrier_id == u.id   # Wrestle nosiči nepomůže (turnover)
                if k < 0 or (k == 1 and not ma("Block") and not (ma("Wrestle") and not nese)):
                    assert v is not None, (seed, krok, k)
                    assert (f"{-k} kost" in v and "OBRÁNCE" in v) if k < 0 else "1 kostka bez Block" in v
                    varovano += 1
                else:
                    assert v is None, (seed, krok, k, v)
                    povoleno += 1
            a = (bloky or akce)[(seed * 7 + krok * 13) % len(bloky or akce)]
            blok = a.type.name == "BLOCK"
            # bez Dauntless = síla před hodem; po úspěšném hodu Dauntless platí vyrovnaná (jako nabídka)
            k0 = bb.block_dice_count(s, a.player_id, a.target_id) if blok else None
            kd = bb.block_dice_count(s, a.player_id, a.target_id, True) if blok else None
            _, ev = bb.execute_action_logged(s, a, d)
            if not blok:
                continue
            prvni = next((e for e in ev if e["type"] == "BLOCK"), None)
            if prvni is None:                     # blok se nehodil (Bone Head) — kostky není s čím srovnat
                bez_hodu += 1
                continue
            dauntless_prosel = any(e["type"] in ("SKILL", "SKILL_USED") and e["success"]
                                   and e["roll"] == ps.SKILL_NAMES.index("Dauntless") for e in ev)
            ocek = kd if dauntless_prosel else k0
            assert prvni["die2"] == abs(ocek), (seed, krok, k0, kd, prvni["die2"])
            porovnano += 1
            dauntless_videt += dauntless_prosel
    # pozitivní kontrola: obě větve i porovnání s provedeným blokem opravdu nastaly
    assert varovano >= 5 and povoleno >= 5 and porovnano >= 20 and dauntless_videt >= 1, (
        varovano, povoleno, porovnano, dauntless_videt, bez_hodu)
    # jiná akce než BLOCK varování nedostane
    s, d = nova_hra(1)
    assert all(ps.varovani_blok(s, a) is None for a in bb.get_available_actions(s) if a.type.name != "BLOCK")


def test_vykop_se_pta_na_lekarnika():
    # P208 (9): zranění z výkopové tabulky (kámen, invaze) — lékárník jen na požádání kouče;
    # při výkopu se ptá i Pro u chytání (týmový přehoz u výkopu ne, ř. 1261-1263)
    druhy, lekarnik = set(), 0
    for seed in range(1, 400):
        s = bb.GameState()
        bb.setup_half(s, bb.get_developed_roster("human", 1500), bb.get_developed_roster("orc", 1500), A)
        d = bb.DiceRoller(seed)
        pred = otisk(s)
        odp = []
        for _ in range(10):
            _, ev, q = bb.kickoff_coach(s, d, H, odp)
            if q is None:
                break
            assert otisk(s) == pred, "otázka nesmí změnit stav"
            druhy.add(q["question"])
            if q["question"] == "USE_APOTHECARY":
                lekarnik += 1
            odp.append(0)
        else:
            raise AssertionError("výkop se ptá donekonečna")
    assert lekarnik >= 1, f"pozitivní kontrola: ve 400 výkopech žádný dotaz na lékárníka ({druhy})"


def test_kick_off_return_na_volbu_kouce():
    # P200 (1): přijímající kouč volí, zda a kam jde hráč s Kick-Off Return
    for seed in range(1, 60):
        s = bb.GameState()
        bb.setup_half(s, bb.get_developed_roster("skaven", 1500), bb.get_developed_roster("dwarf", 1500), A)
        d = bb.DiceRoller(seed)
        _, _, q = bb.kickoff_coach(s, d, H, [])
        if q is None or q["question"] != "KICKOFF_RETURN":
            continue
        assert q["squares"] and q["options"] == (1 << (len(q["squares"]) + 1)) - 1
        assert "odp 0 = nepoužít" in ps.otazka_str(q)
        assert ps.preloz_odpoved(q, str(len(q["squares"]))) == len(q["squares"])
        kor = q["player"]
        cil = tuple(q["squares"][-1])
        odp = [len(q["squares"])]
        for _ in range(8):
            _, _, q2 = bb.kickoff_coach(s, d, H, odp)
            if q2 is None:
                break
            odp.append(0)
        p = s.get_player(kor)
        assert (p.position.x, p.position.y) == cil
        return
    raise AssertionError("pozitivní kontrola: v 60 výkopech se Kick-Off Return nenabídl")


def test_grab_otazka_a_odpoved():
    # P222 (2): útočník s Grabem — ano / ne, nápověda k volbě pole příkazem `push`
    g = {"question": "USE_GRAB", "player": 1, "other": 16, "roll": 0, "target": 0, "options": 0b11}
    assert ps.preloz_odpoved(g, "ano") == 1 and ps.preloz_odpoved(g, "ne") == 0
    assert "Grab" in ps.otazka_str(g) and "push x y" in ps.otazka_str(g)



def test_grab_otazka_prijde_z_vazby_jako_use_grab():
    # P222 review LOW: `test_grab_otazka_a_odpoved` si slovník s "USE_GRAB" vyrobí sám, takže nečte, jak
    # vazba (bb_module.cpp, `names[15]`) přeloží CoachQuestion::USE_GRAB = 15. Tady otázka přijde z enginu:
    # Black Ork TV1500 s Grabem blokuje lidského hráče bez Side Step a Stand Firm na volném hřišti.
    grab, side_step, stand_firm = (ps.SKILL_NAMES.index(n) for n in ("Grab", "SideStep", "StandFirm"))
    videno = set()
    for seed in range(1, 41):
        s, d = nova_hra(seed)
        s.phase = bb.GamePhase.PLAY
        s.active_team = A
        hraci = [s.get_player(i) for i in range(1, 23)]
        ork = next(p for p in hraci if p.team_side == A and p.is_on_pitch() and p.has_skill_index(grab))
        clovek = next(p for p in hraci if p.team_side == H and p.is_on_pitch()
                      and not p.has_skill_index(side_step) and not p.has_skill_index(stand_firm))
        obsazeno = {(p.position.x, p.position.y) for p in hraci if p.is_on_pitch() and p.id not in (ork.id, clovek.id)}
        x, y = next((x, y) for y in range(2, 13) for x in range(2, 23)
                    if not {(x + dx, y + dy) for dx in range(-1, 3) for dy in range(-1, 2)} & obsazeno)
        ork.position = bb.Position(x, y)
        clovek.position = bb.Position(x + 1, y)
        a = next(a for a in bb.get_available_actions(s)
                 if str(a.type).endswith("BLOCK") and a.player_id == ork.id and a.target_id == clovek.id)
        odpovedi = []
        for pokus in range(12):
            _, _, q = bb.execute_action_coach(s, a, d, A, odpovedi)
            if q is None:
                break
            videno.add(q["question"])
            if q["question"] == "USE_GRAB":
                assert (q["player"], q["other"]) == (ork.id, clovek.id)
                assert q["options"] == 0b11
                return
            volby = [i for i in range(8) if q["options"] & (1 << i)]
            odpovedi.append(volby[(seed + pokus) % len(volby)])
    raise AssertionError("ve 40 blocích orka s Grabem otázka USE_GRAB nepřišla: %s" % videno)


def test_diving_catch_otazka_a_odpoved():
    # 30.10.2026: Diving Catch jako otázka kouči — ano / ne a pole dopadu ve výpisu
    q = {"question": "USE_DIVING_CATCH", "player": 7, "other": -1, "roll": 0, "target": 1006, "options": 0b11}
    assert ps.preloz_odpoved(q, "ano") == 1 and ps.preloz_odpoved(q, "ne") == 0
    text = ps.otazka_str(q)
    assert "DIVING CATCH" in text and "hráč 7" in text and "(10,6)" in text and "odp ano / ne" in text
    assert "ruší" not in text, "jediný kandidát — o rušení pokusů nemluví"


def test_diving_catch_otazka_s_dalsimi_kandidaty():
    # Varianta B (uživatel 30.10.2026): víc kandidátů ⇒ otázka na každého. Text řekne, kolik dalších hráčů
    # dopad stihne, že dva pokusy se ruší (ř. 8069-8071) a kdo už skáče (other).
    q = {"question": "USE_DIVING_CATCH", "player": 7, "other": -1, "roll": 2, "target": 1006, "options": 0b11}
    text = ps.otazka_str(q)
    assert "další 2" in text and "ruší" in text and "už skáče" not in text
    q2 = dict(q, roll=1, other=15)
    text2 = ps.otazka_str(q2)
    assert "další 1" in text2 and "hráč 15 už skáče" in text2


def test_diving_catch_otazka_prijde_z_vazby_jako_use_diving_catch():
    # Otázka přijde z enginu (vazba `names[16]` přeloží CoachQuestion::USE_DIVING_CATCH = 16): Wood Elf
    # TV1500 má Catchera s Diving Catch. Elf přihrává přesně na prázdné pole vedle něj (ř. 8065-8068);
    # kouč hraje za soupeře (AWAY) ⇒ ptá se i v cizím tahu ("any pass").
    dc = ps.SKILL_NAMES.index("DivingCatch")
    for seed in range(1, 41):
        s = bb.GameState()
        bb.setup_half(s, bb.get_developed_roster("orc", 1500), bb.get_developed_roster("wood-elf", 1500), A)
        d = bb.DiceRoller(seed)
        s.phase = bb.GamePhase.PLAY
        s.active_team = H
        hraci = [s.get_player(i) for i in range(1, 23)]
        for p in hraci:            # prázdné hřiště kromě dvou hráčů
            p.position = bb.Position(-1, -1)
        nahravac = next(p for p in hraci if p.team_side == H)
        chytac = next(p for p in hraci if p.team_side == A and p.has_skill_index(dc))
        nahravac.position = bb.Position(5, 7)
        nahravac.state = bb.PlayerState.STANDING
        chytac.position = bb.Position(10, 8)
        chytac.state = bb.PlayerState.STANDING
        s.ball.position = bb.Position(5, 7)
        s.ball.is_held = True
        s.ball.carrier_id = nahravac.id
        a = bb.Action()
        a.type = bb.ActionType.PASS
        a.player_id = nahravac.id
        a.target = bb.Position(10, 7)
        _, _, q = bb.execute_action_coach(s, a, d, A, [], False)
        if q is not None and q["question"] == "USE_DIVING_CATCH":
            assert q["player"] == chytac.id and q["options"] == 0b11
            assert "DIVING CATCH" in ps.otazka_str(q)
            return
    raise AssertionError("ve 40 přihrávkách vedle Catchera s Diving Catch otázka USE_DIVING_CATCH nepřišla")


def test_kazda_otazka_enginu_ma_text_a_odpoved():
    # P385 A4 (19.12.2026): chokepoint — každá CoachQuestion z coach_choice.h má jméno v bb_module a ve skriptu živé
    # partie vlastní text i překlad odpovědi. Dřív DUMP_OFF_TARGET / KICK_TARGET a ano/ne otázky ze 14.12. šly přeložit
    # jen jako „ne / tym / pro“ a padaly do obecného textu.
    import re
    root = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
    hlavicka = open(os.path.join(root, "engine", "include", "bb", "coach_choice.h")).read()
    telo = hlavicka[hlavicka.index("enum class CoachQuestion"):]
    telo = re.sub(r"//[^\n]*", "", telo[telo.index("{") + 1: telo.index("};")])
    otazky = [n.split("=")[0].strip() for n in telo.split(",") if n.strip()]
    assert len(otazky) >= 32, otazky
    modul = open(os.path.join(root, "engine", "python", "bb_module.cpp")).read()
    jmena = re.findall(r'"([A-Z_?]+)"', modul[modul.index("static const char* names[]"):modul.index("};", modul.index("static const char* names[]"))])
    assert [j for j in jmena if j != "?"] == otazky, "pořadí jmen v bb_module = pořadí enumu"
    for t in otazky:
        q = {"question": t, "player": 1, "other": 2, "roll": 2, "target": 101, "options": (1 << 31) - 1,
             "squares": [(1, 1), (2, 2)], "players": [3, 4]}
        assert ps.otazka_str(q) != f"❓ {q}", f"{t}: chybí text otázky"
        assert ps.preloz_odpoved(q, "1") is not None or ps.preloz_odpoved(q, "ano") is not None \
            or ps.preloz_odpoved(q, "tym") is not None, f"{t}: odpověď nejde přeložit"
        if t in ps.CISELNE:
            assert ps.preloz_odpoved(q, "2") == 2


def test_tri_otazky_a4_v_zive_partii():
    # P385 A4: touchback se kouče přijímajících ptá a Python dostane nabídku hráčů (Pass Block a B&C hlídají C++ testy
    # KoucPassBlock / KoucBallAndChain).
    # P428 (27.12.2026): kopající orkové TV1100, ne TV1500. Od P407c (23.12.: s Kick z P407b míří AI 5 polí od zadní
    # lajny; Kick půlí rozptyl, ř. 8205-8213) je ve 299 výkopech TV1500 0 touchbacků (změřeno; po samotném P407b 10),
    # test padal na „žádný touchback“. Hlídá se otázka touchbacku, ne cíl výkopu — kopáč bez Kick dá touchback
    # v 59 z 299 výkopů (první semínko 4).
    bb.take_p407()   # vynulovat čítač výkopů (výkopů, s hráčem s Kick, půleno, touchback)
    nalezeno = set()
    for seed in range(1, 300):
        s = bb.GameState()
        bb.setup_half(s, bb.get_developed_roster("human", 1500), bb.get_developed_roster("orc", 1100), A)
        d = bb.DiceRoller(seed)
        odp = []
        for _ in range(12):
            _, _, q = bb.kickoff_coach(s, d, H, odp)
            if q is None:
                break
            if q["question"] == "TOUCHBACK_PLAYER":
                assert len(q["players"]) == q["roll"] >= 2
                assert "TOUCHBACK" in ps.otazka_str(q)
                nalezeno.add(q["question"])
            odp.append(0)
        if nalezeno:
            break
    vykopu, s_kick, _, _ = bb.take_p407()
    assert s_kick == 0, f"kopající tým má hráče s Kick ({s_kick} z {vykopu} výkopů) — touchback je pak vzácný, vyber kopáče bez Kick"
    assert "TOUCHBACK_PLAYER" in nalezeno, "pozitivní kontrola: ve 300 výkopech žádný touchback s otázkou"
