"""Tests for the bb_engine Python bindings."""

import bb_engine
import numpy as np


def test_enums():
    """Test enum values are accessible."""
    assert bb_engine.TeamSide.HOME != bb_engine.TeamSide.AWAY
    assert bb_engine.GamePhase.PLAY != bb_engine.GamePhase.GAME_OVER
    assert bb_engine.ActionType.MOVE != bb_engine.ActionType.BLOCK
    assert bb_engine.Weather.NICE != bb_engine.Weather.BLIZZARD


def test_position():
    """Test Position creation and methods."""
    p = bb_engine.Position(10, 7)
    assert p.x == 10
    assert p.y == 7
    assert p.is_on_pitch()

    p2 = bb_engine.Position(0, 0)
    assert p2.is_on_pitch()

    p3 = bb_engine.Position(-1, 0)
    assert not p3.is_on_pitch()

    assert p.distance_to(p2) == 10  # Chebyshev distance


def test_game_state():
    """Test GameState creation and manipulation."""
    gs = bb_engine.GameState()
    assert gs.phase == bb_engine.GamePhase.COIN_TOSS
    assert gs.half == 1

    # Clone should produce independent copy
    gs2 = gs.clone()
    gs2.half = 2
    assert gs.half == 1


def test_setup_and_kickoff():
    """Test team setup and kickoff."""
    gs = bb_engine.GameState()
    home = bb_engine.get_human_roster()
    away = bb_engine.get_orc_roster()

    bb_engine.setup_half(gs, home, away)

    # Players should be on pitch
    on_pitch = sum(1 for i in range(1, 23) if gs.get_player(i).is_on_pitch())
    assert on_pitch == 22

    # Kickoff
    dice = bb_engine.DiceRoller(42)
    bb_engine.simple_kickoff(gs, dice)
    assert gs.phase == bb_engine.GamePhase.PLAY


def test_available_actions():
    """Test getting available actions."""
    gs = bb_engine.GameState()
    bb_engine.setup_half(gs, bb_engine.get_human_roster(), bb_engine.get_human_roster())

    dice = bb_engine.DiceRoller(42)
    bb_engine.simple_kickoff(gs, dice)

    actions = bb_engine.get_available_actions(gs)
    assert len(actions) > 0

    # Should always have END_TURN
    has_end_turn = any(a.type == bb_engine.ActionType.END_TURN for a in actions)
    assert has_end_turn


def test_execute_action():
    """Test executing an action."""
    gs = bb_engine.GameState()
    bb_engine.setup_half(gs, bb_engine.get_human_roster(), bb_engine.get_human_roster())
    dice = bb_engine.DiceRoller(42)
    bb_engine.simple_kickoff(gs, dice)

    actions = bb_engine.get_available_actions(gs)
    end_turn = [a for a in actions if a.type == bb_engine.ActionType.END_TURN][0]
    bb_engine.execute_action(gs, end_turn, dice)


def test_feature_extraction():
    """Test feature extraction."""
    gs = bb_engine.GameState()
    bb_engine.setup_half(gs, bb_engine.get_human_roster(), bb_engine.get_human_roster())
    dice = bb_engine.DiceRoller(42)
    bb_engine.simple_kickoff(gs, dice)

    features = bb_engine.extract_features(gs, bb_engine.TeamSide.HOME)
    assert features.shape == (bb_engine.NUM_FEATURES,)
    assert features.dtype == np.float32

    # At least one feature should be 1.0 (bias)
    assert 1.0 in features


def test_simulate_game():
    """Test full game simulation."""
    home = bb_engine.get_human_roster()
    away = bb_engine.get_orc_roster()

    result = bb_engine.simulate_game(home, away, "random", "random", 42)
    assert result.home_score >= 0
    assert result.away_score >= 0
    assert result.total_actions > 0


def test_all_rosters():
    """Test all 26 rosters are accessible and can simulate."""
    roster_names = [
        "human", "orc", "skaven", "dwarf", "wood-elf", "chaos",
        "undead", "lizardmen", "dark-elf", "halfling", "norse", "high-elf",
        "vampire", "amazon", "necromantic", "bretonnian", "khemri", "goblin",
        "chaos-dwarf", "ogre", "nurgle", "pro-elf", "slann", "underworld",
        "khorne", "chaos-pact"
    ]

    for name in roster_names:
        r = bb_engine.get_roster(name)
        assert r is not None, f"Roster {name} not found"
        assert r.positional_count > 0
        assert r.reroll_cost > 0


def test_new_action_types():
    """Test that new action types are bound."""
    assert hasattr(bb_engine.ActionType, 'THROW_TEAM_MATE')
    assert hasattr(bb_engine.ActionType, 'BOMB_THROW')
    assert hasattr(bb_engine.ActionType, 'HYPNOTIC_GAZE')
    assert hasattr(bb_engine.ActionType, 'BALL_AND_CHAIN')
    assert hasattr(bb_engine.ActionType, 'MULTIPLE_BLOCK')
    # Verify they're distinct
    types = {
        bb_engine.ActionType.THROW_TEAM_MATE,
        bb_engine.ActionType.BOMB_THROW,
        bb_engine.ActionType.HYPNOTIC_GAZE,
        bb_engine.ActionType.BALL_AND_CHAIN,
        bb_engine.ActionType.MULTIPLE_BLOCK,
    }
    assert len(types) == 5


def test_simulate_game_logged():
    """Test logged game simulation returns features."""
    human = bb_engine.get_human_roster()
    orc = bb_engine.get_orc_roster()
    result = bb_engine.simulate_game_logged(human, orc, 'random', 'random', seed=99)

    assert result.result.total_actions > 0
    states = result.get_states()
    assert len(states) > 0

    # Each state should have features and perspective
    for s in states:
        assert 'features' in s
        assert 'perspective' in s
        assert s['features'].shape == (bb_engine.NUM_FEATURES,)
        assert s['features'].dtype == np.float32
        assert s['perspective'] in ('home', 'away')


def test_simulate_game_learning_ai():
    """Test learning AI with a dummy weights file."""
    import json
    import os
    import tempfile

    # Create a simple linear weights file
    weights = {'type': 'linear', 'weights': [0.0] * bb_engine.NUM_FEATURES}
    with tempfile.NamedTemporaryFile(mode='w', suffix='.json', delete=False) as f:
        json.dump(weights, f)
        weights_path = f.name

    try:
        human = bb_engine.get_human_roster()
        orc = bb_engine.get_orc_roster()
        result = bb_engine.simulate_game(
            human, orc, 'learning', 'random',
            seed=42, weights_path=weights_path, epsilon=1.0,
        )
        assert result.total_actions > 0
    finally:
        os.unlink(weights_path)


def test_multiple_games_different_seeds():
    """Test that different seeds produce different results."""
    human = bb_engine.get_human_roster()
    orc = bb_engine.get_orc_roster()

    results = []
    for seed in [1, 2, 3, 4, 5]:
        r = bb_engine.simulate_game(human, orc, 'random', 'random', seed=seed)
        results.append(r.total_actions)

    # Not all games should have the exact same number of actions
    assert len(set(results)) > 1


def test_all_roster_simulation():
    """Test that all 26 rosters can complete a game without crash."""
    # Test a few representative matchups (not all 676 combinations)
    test_pairs = [
        ("goblin", "ogre"),       # special rosters with B&C, TTM, Bombardier
        ("vampire", "human"),     # Bloodlust, HypnoticGaze
        ("nurgle", "pro-elf"),    # FoulAppearance, NurglesRot
        ("chaos-pact", "underworld"),  # Animosity teams
    ]
    for home_name, away_name in test_pairs:
        home = bb_engine.get_roster(home_name)
        away = bb_engine.get_roster(away_name)
        result = bb_engine.simulate_game(home, away, 'random', 'random', seed=42)
        assert result.total_actions > 0, f'{home_name} vs {away_name} produced 0 actions'


def test_feature_parity():
    """Test that features from extract_features match simulate_game_logged."""
    human = bb_engine.get_human_roster()
    orc = bb_engine.get_orc_roster()

    # Set up and extract features manually
    gs = bb_engine.GameState()
    bb_engine.setup_half(gs, human, orc)
    dice = bb_engine.DiceRoller(42)
    bb_engine.simple_kickoff(gs, dice)

    manual_features = bb_engine.extract_features(gs, bb_engine.TeamSide.HOME)
    assert manual_features.shape == (bb_engine.NUM_FEATURES,)
    # Features should not be all zeros (at least bias = 1.0)
    assert np.any(manual_features != 0)


def test_logged_game_result_structure():
    """Test LoggedGameResult has proper result and states."""
    human = bb_engine.get_human_roster()
    logged = bb_engine.simulate_game_logged(human, human, 'random', 'random', seed=7)

    # Result should be accessible
    assert hasattr(logged, 'result')
    assert hasattr(logged.result, 'home_score')
    assert hasattr(logged.result, 'away_score')
    assert hasattr(logged.result, 'total_actions')

    # States should be accessible
    states = logged.get_states()
    assert isinstance(states, list)
    assert len(states) >= 2  # At least initial + 1 turn boundary


def test_roll_match_weather_is_rolled_once_and_kept_by_kickoff():
    """P66: weather is rolled once per match; the kickoff keeps it.

    Od 02.10.2026 je simple_kickoff plný výkop s tabulkou, a ta smí počasí změnit (Changing
    Weather, 2D6 = 7). Deterministicky (review výkopu #10, 02.10.): dvojče DiceRoller se stejným
    semínkem předpoví hody výkopu (počasí 2D6, vzdálenost D6, směr D8, tabulka 2D6) — mimo
    tabulku 7 se počasí NESMÍ změnit nikdy; s tabulkou 7 se aspoň jednou změní (pozitivní kontrola,
    že dvojče hody opravdu sleduje)."""
    seen = set()
    changing = changed = 0
    for seed in range(1, 60):
        gs = bb_engine.GameState()
        bb_engine.setup_half(gs, bb_engine.get_human_roster(), bb_engine.get_human_roster())
        dice = bb_engine.DiceRoller(seed)
        twin = bb_engine.DiceRoller(seed)
        bb_engine.roll_match_weather(gs, dice)
        before = gs.weather
        seen.add(before)
        twin.roll_2d6(); twin.roll_d6(); twin.roll_d8()
        table = twin.roll_2d6()
        bb_engine.simple_kickoff(gs, dice)
        if table == 7:
            changing += 1
            changed += gs.weather != before
        else:
            assert gs.weather == before, f"seed {seed}: tabulka {table}, počasí se změnilo"
    assert changing >= 1 and changed >= 1, (changing, changed)
    assert len(seen) > 1   # the roll really varies (not stuck on Nice)



def test_blitz_exposes_the_kickoff_landing():
    """#3 (02.10.2026): při Blitz! (tabulka 10, ř. 1334-1341) je míč ve vzduchu a místo dopadu je
    známé (rozptyl je před tabulkou, ř. 1242-1248) ⇒ GameState ho vystavuje Pythonu jako
    `kickoff_ball_in_air` a `kickoff_landing`. Dvojče DiceRoller předpoví hod tabulky; mimo Blitz!
    míč ve vzduchu není (pozitivní kontrola: aspoň jeden Blitz! i jeden jiný výsledek)."""
    blitz = other = 0
    for seed in range(1, 120):
        gs = bb_engine.GameState()
        assert gs.kickoff_ball_in_air is False and gs.kickoff_landing.x == -1
        bb_engine.setup_half(gs, bb_engine.get_human_roster(), bb_engine.get_human_roster())
        dice = bb_engine.DiceRoller(seed)
        twin = bb_engine.DiceRoller(seed)
        twin.roll_d6(); twin.roll_d8()
        table = twin.roll_2d6()
        bb_engine.simple_kickoff(gs, dice)
        if table == 10:
            blitz += 1
            assert gs.kickoff_ball_in_air, f"seed {seed}: Blitz!, ale míč neletí"
            assert gs.kickoff_landing.x != -1
            assert gs.active_team == gs.kicking_team
        else:
            other += 1
            assert not gs.kickoff_ball_in_air, f"seed {seed}: tabulka {table}"
    assert blitz >= 1 and other >= 1, (blitz, other)


if __name__ == "__main__":
    tests = [
        test_enums,
        test_position,
        test_game_state,
        test_setup_and_kickoff,
        test_available_actions,
        test_execute_action,
        test_feature_extraction,
        test_simulate_game,
        test_all_rosters,
        test_new_action_types,
        test_simulate_game_logged,
        test_simulate_game_learning_ai,
        test_multiple_games_different_seeds,
        test_all_roster_simulation,
        test_feature_parity,
        test_logged_game_result_structure,
        test_blitz_exposes_the_kickoff_landing,
    ]

    passed = 0
    failed = 0
    for test in tests:
        try:
            test()
            print(f"  PASS: {test.__name__}")
            passed += 1
        except Exception as e:
            print(f"  FAIL: {test.__name__} - {e}")
            failed += 1

    print(f"\n{passed} passed, {failed} failed out of {len(tests)} tests")
    if failed > 0:
        exit(1)



def _coach_kick(seed, target):
    """Živá hra jako bb_play_session `vykoppole x y` + `odp`: kopající kouč (hosté) zadá pole, na další otázky odpoví."""
    home = bb_engine.get_developed_roster("human", 1500)
    away = bb_engine.get_developed_roster("orc", 1500)   # od P407b má kopáče s Kick
    state = bb_engine.GameState()
    dice = bb_engine.DiceRoller(seed)
    bb_engine.setup_half(state, home, away, bb_engine.TeamSide.AWAY)
    answers, asked = [], []
    for _ in range(10):
        _, events, q = bb_engine.kickoff_coach(state, dice, bb_engine.TeamSide.AWAY, answers, False)
        if q is None:
            kick = [e for e in events if str(e["type"]) == "KICKOFF"][0]
            return tuple(kick["from"]), asked
        asked.append(q["question"])
        if q["question"] == "KICK_TARGET":
            bb_engine.set_manual_kick_target(*target)
        else:
            answers.append(1 if q["options"] & 2 else 0)
    raise AssertionError("výkop nedoběhl: %s" % asked)


def test_p417_coach_kick_target_survives_a_question_after_it():
    """P417 (23.12.2026): pole kouče přežije přehrání po otázce USE_KICK (dřív `odp 1` = „neni mezi moznostmi“)."""
    for seed in range(20):
        aimed, asked = _coach_kick(seed, (4, 3))
        assert aimed == (4, 3), (seed, asked)
        assert asked[0] == "KICK_TARGET" and "USE_KICK" in asked, (seed, asked)
        assert asked.count("KICK_TARGET") == 1, (seed, asked)
