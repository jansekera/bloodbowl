#include <pybind11/pybind11.h>
#include <functional>
#include "bb/coach_choice.h"
#include "bb/helpers.h"
#include "bb/cage_advance.h"
#include "bb/block_handler.h"
#include <pybind11/stl.h>
#include <pybind11/functional.h>
#include <pybind11/numpy.h>

#include "bb/enums.h"
#include "bb/position.h"
#include "bb/player.h"
#include "bb/game_state.h"
#include "bb/ball_state.h"
#include "bb/team_state.h"
#include "bb/rules_engine.h"
#include "bb/action_resolver.h"
#include "bb/game_simulator.h"
#include "bb/ttm_chain.h"
#include "bb/kickoff_handler.h"
#include "bb/pass_handler.h"
#include "bb/roster.h"
#include "bb/dice.h"
#include "bb/feature_extractor.h"
#include "bb/action_features.h"
#include "bb/policy_network.h"
#include "bb/policies.h"
#include "bb/game_event.h"
#include "bb/action_result.h"
#include "bb/value_function.h"
#include "bb/mcts.h"
#include "bb/macro_mcts.h"
#include "bb/macro_actions.h"
#include "bb/pathfinder.h"

namespace py = pybind11;

// Jména typů událostí -- poziční mapa na GameEvent::Type, JEN PŘIDÁVAT NA KONEC.
// P145 (13.10.2026): byly tu dvě kopie (log zápasu a živá partie) a ta první
// neměla REROLL; jedna tabulka, aby se nemohly rozejít.
static const char* const kEventNames[] = {
    "MOVE", "DODGE", "GFI", "BLOCK", "PUSH", "INJURY",
    "TOUCHDOWN", "TURNOVER", "BALL_BOUNCE", "PASS", "CATCH",
    "PICKUP", "FOUL", "KICKOFF", "WEATHER", "SKILL",
    "KNOCKED_DOWN", "ARMOR_BREAK", "CASUALTY", "REGENERATION",
    "EJECTED", "HAND_OFF", "STAND_UP", "LEAP", "FOLLOW_UP",
    "BLOODLUST_FEED", "REROLL", "APOTHECARY", "CROWD_SURF", "KICKOFF_TABLE",
    "KO_RECOVERY", "BRIBE", "ARGUE_CALL", "MASTER_CHEF"};

PYBIND11_MODULE(bb_engine, m) {
    m.doc() = "Blood Bowl C++ Engine - Python bindings";

    // --- Enums ---
    py::enum_<bb::TeamSide>(m, "TeamSide")
        .value("HOME", bb::TeamSide::HOME)
        .value("AWAY", bb::TeamSide::AWAY);

    py::enum_<bb::PlayerState>(m, "PlayerState")
        .value("STANDING", bb::PlayerState::STANDING)
        .value("PRONE", bb::PlayerState::PRONE)
        .value("STUNNED", bb::PlayerState::STUNNED)
        .value("KO", bb::PlayerState::KO)
        .value("INJURED", bb::PlayerState::INJURED)
        .value("DEAD", bb::PlayerState::DEAD)
        .value("EJECTED", bb::PlayerState::EJECTED)
        .value("OFF_PITCH", bb::PlayerState::OFF_PITCH);

    py::enum_<bb::GamePhase>(m, "GamePhase")
        .value("COIN_TOSS", bb::GamePhase::COIN_TOSS)
        .value("SETUP", bb::GamePhase::SETUP)
        .value("KICKOFF", bb::GamePhase::KICKOFF)
        .value("PLAY", bb::GamePhase::PLAY)
        .value("TOUCHDOWN", bb::GamePhase::TOUCHDOWN)
        .value("HALF_TIME", bb::GamePhase::HALF_TIME)
        .value("GAME_OVER", bb::GamePhase::GAME_OVER);

    py::enum_<bb::ActionType>(m, "ActionType")
        .value("MOVE", bb::ActionType::MOVE)
        .value("BLOCK", bb::ActionType::BLOCK)
        .value("BLITZ", bb::ActionType::BLITZ)
        .value("PASS", bb::ActionType::PASS)
        .value("HAND_OFF", bb::ActionType::HAND_OFF)
        .value("FOUL", bb::ActionType::FOUL)
        .value("THROW_TEAM_MATE", bb::ActionType::THROW_TEAM_MATE)
        .value("BOMB_THROW", bb::ActionType::BOMB_THROW)
        .value("HYPNOTIC_GAZE", bb::ActionType::HYPNOTIC_GAZE)
        .value("BALL_AND_CHAIN", bb::ActionType::BALL_AND_CHAIN)
        .value("MULTIPLE_BLOCK", bb::ActionType::MULTIPLE_BLOCK)
        .value("END_TURN", bb::ActionType::END_TURN)
        .value("LEAP", bb::ActionType::LEAP);

    py::enum_<bb::Weather>(m, "Weather")
        .value("SWELTERING_HEAT", bb::Weather::SWELTERING_HEAT)
        .value("VERY_SUNNY", bb::Weather::VERY_SUNNY)
        .value("NICE", bb::Weather::NICE)
        .value("POURING_RAIN", bb::Weather::POURING_RAIN)
        .value("BLIZZARD", bb::Weather::BLIZZARD);

    // --- Position ---
    py::class_<bb::Position>(m, "Position")
        .def(py::init<>())
        .def(py::init<int8_t, int8_t>())
        .def_readwrite("x", &bb::Position::x)
        .def_readwrite("y", &bb::Position::y)
        .def("is_on_pitch", &bb::Position::isOnPitch)
        .def("distance_to", &bb::Position::distanceTo)
        .def("__repr__", [](const bb::Position& p) {
            return "Position(" + std::to_string(p.x) + ", " + std::to_string(p.y) + ")";
        })
        .def("__eq__", [](const bb::Position& a, const bb::Position& b) {
            return a == b;
        });

    // --- BallState ---
    py::class_<bb::BallState>(m, "BallState")
        .def_readwrite("position", &bb::BallState::position)
        .def_readwrite("is_held", &bb::BallState::isHeld)
        .def_readwrite("carrier_id", &bb::BallState::carrierId)
        .def("is_on_pitch", &bb::BallState::isOnPitch);

    // --- PlayerStats ---
    py::class_<bb::PlayerStats>(m, "PlayerStats")
        .def(py::init<>())
        .def_readwrite("movement", &bb::PlayerStats::movement)
        .def_readwrite("strength", &bb::PlayerStats::strength)
        .def_readwrite("agility", &bb::PlayerStats::agility)
        .def_readwrite("armour", &bb::PlayerStats::armour);

    // --- Player ---
    py::class_<bb::Player>(m, "Player")
        .def_readwrite("id", &bb::Player::id)
        .def_readwrite("team_side", &bb::Player::teamSide)
        .def_readwrite("state", &bb::Player::state)
        .def_readwrite("position", &bb::Player::position)
        .def_readwrite("stats", &bb::Player::stats)
        .def_readwrite("movement_remaining", &bb::Player::movementRemaining)
        .def_readwrite("has_moved", &bb::Player::hasMoved)
        .def_readwrite("used_blitz", &bb::Player::usedBlitz)
        .def_readwrite("has_acted", &bb::Player::hasActed)
        .def_readwrite("lost_tacklezones", &bb::Player::lostTacklezones)   // 16.10.: měření Bone-head / Hypnotic Gaze
        .def("has_skill", &bb::Player::hasSkill)
        // SkillName v Pythonu není (výčet má desítky hodnot); číslo = pořadí v enums.h,
        // jména si Python čte přímo z enums.h (P146 kontrola tahu: Frenzy, Guard).
        .def("has_skill_index", [](const bb::Player& p, int k) {
            if (k < 0 || k >= static_cast<int>(bb::SkillName::SKILL_COUNT))
                throw py::index_error("číslo skillu mimo rozsah: " + std::to_string(k));
            return p.hasSkill(static_cast<bb::SkillName>(k));
        })
        .def("is_on_pitch", &bb::Player::isOnPitch)
        .def("can_act", &bb::Player::canAct);

    // --- TeamState ---
    py::class_<bb::TeamState>(m, "TeamState")
        .def_readwrite("side", &bb::TeamState::side)
        .def_readwrite("score", &bb::TeamState::score)
        .def_readwrite("rerolls", &bb::TeamState::rerolls)
        .def_readwrite("leader_rerolls", &bb::TeamState::leaderRerolls)   // Leader (25.12.2026), mimo `rerolls`
        .def_readwrite("reroll_used_this_turn", &bb::TeamState::rerollUsedThisTurn)   // P130: výpis v partii
        .def_readwrite("turn_number", &bb::TeamState::turnNumber)
        // P146 kontrola tahu: nevyužitý blitz / faul (ř. 429-430 Blitz a Pass, ř. 359-361 Hand-off a Foul: jednou za tah)
        .def_readwrite("blitz_used_this_turn", &bb::TeamState::blitzUsedThisTurn)
        .def_readwrite("pass_used_this_turn", &bb::TeamState::passUsedThisTurn)
        .def_readwrite("hand_off_used_this_turn", &bb::TeamState::handOffUsedThisTurn)
        .def_readwrite("foul_used_this_turn", &bb::TeamState::foulUsedThisTurn);

    // --- GameState ---
    py::class_<bb::GameState>(m, "GameState")
        .def(py::init<>())
        .def_readwrite("half", &bb::GameState::half)
        .def_readwrite("phase", &bb::GameState::phase)
        .def_readwrite("active_team", &bb::GameState::activeTeam)
        .def_readwrite("home_team", &bb::GameState::homeTeam)
        .def_readwrite("away_team", &bb::GameState::awayTeam)
        .def_readwrite("ball", &bb::GameState::ball)
        .def_readwrite("weather", &bb::GameState::weather)
        .def_readwrite("kicking_team", &bb::GameState::kickingTeam)
        // Blitz! (ř. 1334-1341): míč ve vzduchu a známé místo dopadu (rozptyl je před tabulkou,
        // ř. 1242-1248). Uživatel 02.10. (#3): AI o něm má vědět i z Pythonu.
        .def_readwrite("kickoff_ball_in_air", &bb::GameState::kickoffBallInAir)
        .def_readwrite("kickoff_landing", &bb::GameState::kickoffLanding)
        .def("get_player", [](bb::GameState& gs, int id) -> bb::Player& {
            return gs.getPlayer(id);
        }, py::return_value_policy::reference_internal)
        .def("clone", &bb::GameState::clone);

    // --- Action ---
    py::class_<bb::Action>(m, "Action")
        .def(py::init<>())
        .def_readwrite("type", &bb::Action::type)
        .def_readwrite("player_id", &bb::Action::playerId)
        .def_readwrite("target_id", &bb::Action::targetId)
        .def_readwrite("target", &bb::Action::target)
        .def("__repr__", [](const bb::Action& a) {
            return "Action(type=" + std::to_string(static_cast<int>(a.type)) +
                   ", player=" + std::to_string(a.playerId) +
                   ", target_id=" + std::to_string(a.targetId) + ")";
        });

    // --- GameResult ---
    py::class_<bb::GameResult>(m, "GameResult")
        .def_readwrite("home_score", &bb::GameResult::homeScore)
        .def_readwrite("away_score", &bb::GameResult::awayScore)
        .def_readwrite("total_actions", &bb::GameResult::totalActions);

    // --- LoggedGameResult ---
    py::class_<bb::LoggedGameResult>(m, "LoggedGameResult")
        .def_readwrite("result", &bb::LoggedGameResult::result)
        .def("get_states", [](const bb::LoggedGameResult& lgr) {
            // Return list of (features_numpy, perspective_str) tuples
            py::list result;
            for (auto& s : lgr.states) {
                py::dict d;
                d["features"] = py::array_t<float>(bb::NUM_FEATURES, s.features);
                d["perspective"] = s.perspective == bb::TeamSide::HOME ? "home" : "away";
                result.append(d);
            }
            return result;
        })
        .def("get_policy_decisions", [](const bb::LoggedGameResult& lgr) {
            auto playersToList = [](const std::vector<bb::PlayerSnapshot>& players) {
                py::list out;
                for (auto& p : players) {
                    py::dict pd;
                    pd["id"] = p.id;
                    pd["x"] = p.x;
                    pd["y"] = p.y;
                    pd["state"] = p.state;
                    pd["has_ball"] = p.hasBall;
                    pd["name"] = p.name;
                    pd["ma"] = p.ma;
                    pd["st"] = p.st;
                    pd["ag"] = p.ag;
                    pd["av"] = p.av;
                    out.append(pd);
                }
                return out;
            };

            py::list result;
            for (auto& dec : lgr.policyDecisions) {
                py::dict d;
                d["state_features"] = py::array_t<float>(bb::NUM_FEATURES, dec.stateFeatures);
                d["perspective"] = dec.perspective == bb::TeamSide::HOME ? "home" : "away";

                py::list visits;
                for (auto& v : dec.visits) {
                    py::dict vd;
                    vd["action_features"] = py::array_t<float>(
                        bb::NUM_ACTION_FEATURES, v.actionFeatures);
                    vd["visit_fraction"] = v.visitFraction;
                    visits.append(vd);
                }
                d["visits"] = visits;

                // Raw board snapshot at decision time (offline per-player feature research)
                d["home_players"] = playersToList(dec.board.homePlayers);
                d["away_players"] = playersToList(dec.board.awayPlayers);
                d["ball_x"] = dec.board.ballX;
                d["ball_y"] = dec.board.ballY;
                d["ball_held"] = dec.board.ballHeld;
                d["ball_carrier_id"] = dec.board.ballCarrierId;

                result.append(d);
            }
            return result;
        })
        .def("get_turn_logs", [](const bb::LoggedGameResult& lgr) {
            py::list result;
            for (auto& turn : lgr.turnLogs) {
                py::dict t;
                t["half"] = turn.half;
                t["turn"] = turn.turnNumber;
                t["active_team"] = turn.activeTeam == bb::TeamSide::HOME ? "home" : "away";
                t["home_score"] = turn.homeScore;
                t["away_score"] = turn.awayScore;
                t["ball_x"] = turn.ballX;
                t["ball_y"] = turn.ballY;
                t["ball_held"] = turn.ballHeld;
                t["ball_carrier_id"] = turn.ballCarrierId;
                t["turnover"] = turn.turnover;
                t["touchdown"] = turn.touchdown;
                // Blitz! (výkopová tabulka 10): kolo kopajícího týmu, míč ještě ve vzduchu.
                t["kickoff_ball_in_air"] = turn.kickoffBallInAir;

                // What the turn planner decided (bb/turn_plan_record.h).
                // plan_written == false means no planner ran at all -- the
                // whole turn belonged to per-macro search().
                {
                    static const char* goalNames[] = {
                        "NONE", "PICKUP_BALL", "ADVANCE_BALL", "SCORE_BALL"};
                    static const char* verdictNames[] = {
                        "NOT_APPLICABLE", "TEMPO_INSUFFICIENT", "DICEY", "PLAN_READY",
                        "FILL_ONLY"};
                    const auto& pl = turn.plan;
                    py::dict pd;
                    pd["written"] = pl.written;
                    pd["goal"] = (pl.goal < 4) ? goalNames[pl.goal] : "UNKNOWN";
                    pd["verdict"] = (pl.verdict < 5) ? verdictNames[pl.verdict]
                                                     : "NOT_CONSULTED";
                    pd["adopted"] = pl.adopted;
                    pd["dist_to_endzone"] = pl.distToEndzone;
                    pd["turns_left"] = pl.turnsLeft;
                    pd["required_pace"] = pl.requiredPace;
                    pd["achievable_pace"] = pl.achievablePace;
                    pd["raw_achievable_step"] = pl.rawAchievableStep;
                    pd["step"] = pl.step;
                    pd["resistance"] = pl.resistance;
                    pd["filled_corners"] = pl.filledCorners;
                    pd["open_corners"] = pl.openCorners;
                    pd["carrier_gfi"] = pl.carrierGfi;
                    pd["n22_stand"] = pl.n22Stand;
                    pd["n22b_step"] = pl.n22bStep;
                    pd["blitz_threat"] = pl.blitzThreat;
                    pd["exposure"] = pl.exposure;
                    t["plan"] = pd;
                }
                // K9b (08-18): odpor mimo plánovač -- viz game_simulator.h
                t["corridor_resistance"] = turn.corridorResistance;
                t["corridor_strength"] = turn.corridorStrength;
                t["required_pace"] = turn.requiredPace;
                t["achievable_pace"] = turn.achievablePace;
                t["cage_corners"] = turn.cageCorners;
                t["cage_corners_marked"] = turn.cageCornersMarked;
                t["cage_ortho_occupied"] = turn.cageOrthoOccupied;
                t["cage_ortho_ours"] = turn.cageOrthoOurs;
                t["cage_ahead_occupied"] = turn.cageAheadOccupied;
                t["cage_ahead_ours"] = turn.cageAheadOurs;
                t["carrier_tz"] = turn.carrierTz;
                t["cage_phases"] = turn.cagePhases;         // bity 1 << CagePhase (NONE 1, PICKUP 2, CAGE 4, RELEASE 8)
                t["carrier_threat"] = turn.carrierThreat;   // hrozba na nosiče na začátku tahu, −1 = N/A
                t["carrier_threat_opp"] = turn.carrierThreatOpp;   // soupeř na tahu: nebezpečí klece po tahu držitele
                py::list decs;   // [hráč, makro, cíl id, x, y, zdroj, fáze] — TurnPlanRecord::DecisionNote
                for (const auto& n : turn.decisions)
                    decs.append(py::make_tuple(n.playerId, n.macroType, n.targetId, n.x, n.y, n.source, n.cagePhase));
                t["decisions"] = decs;
                t["activated"] = turn.activatedCount;
                t["eligible_at_start"] = turn.eligibleAtStart;
                t["moved"] = turn.movedCount;
                t["dist_to_endzone_board"] = turn.distToEndzone;
                switch (turn.weather) {
                    case bb::Weather::SWELTERING_HEAT: t["weather"] = "sweltering_heat"; break;
                    case bb::Weather::VERY_SUNNY:      t["weather"] = "very_sunny"; break;
                    case bb::Weather::NICE:            t["weather"] = "nice"; break;
                    case bb::Weather::POURING_RAIN:    t["weather"] = "pouring_rain"; break;
                    case bb::Weather::BLIZZARD:        t["weather"] = "blizzard"; break;
                }

                // Player snapshots
                py::list home_players, away_players;
                for (auto& p : turn.homePlayers) {
                    py::dict pd;
                    pd["id"] = p.id;
                    pd["x"] = p.x;
                    pd["y"] = p.y;
                    pd["state"] = p.state;
                    pd["has_ball"] = p.hasBall;
                    pd["name"] = p.name;
                    pd["ma"] = p.ma;
                    pd["st"] = p.st;
                    pd["ag"] = p.ag;
                    pd["av"] = p.av;
                    home_players.append(pd);
                }
                for (auto& p : turn.awayPlayers) {
                    py::dict pd;
                    pd["id"] = p.id;
                    pd["x"] = p.x;
                    pd["y"] = p.y;
                    pd["state"] = p.state;
                    pd["has_ball"] = p.hasBall;
                    pd["name"] = p.name;
                    pd["ma"] = p.ma;
                    pd["st"] = p.st;
                    pd["ag"] = p.ag;
                    pd["av"] = p.av;
                    away_players.append(pd);
                }
                t["home_players"] = home_players;
                t["away_players"] = away_players;

                // Events
                py::list events;
                for (auto& ev : turn.events) {
                    py::dict ed;
                    int typeIdx = static_cast<int>(ev.type);
                    // 2026-08-17: byla tu konstanta 21, zatímco eventNames má 22
                    // položek -- HAND_OFF (index 21) se proto exportoval jako
                    // "UNKNOWN". Commit 3b11d33b přidal jméno do tabulky a
                    // nezvedl tuhle stráž, takže log tvrdil ZERO hand-offů ve
                    // 3 000 hrách, ačkoli jich naše strana zahrála 130. Stálo
                    // to jeden nepravdivý doktrinální závěr (P21).
                    // Velikost se bere z pole, aby se to při dalším přidání
                    // typu nemohlo opakovat.
                    constexpr int kNumEventNames =
                        static_cast<int>(sizeof(kEventNames) / sizeof(kEventNames[0]));
                    ed["type"] = (typeIdx >= 0 && typeIdx < kNumEventNames)
                                     ? kEventNames[typeIdx] : "UNKNOWN";
                    ed["player_id"] = ev.playerId;
                    ed["target_id"] = ev.targetId;
                    ed["from_x"] = ev.from.x;
                    ed["from_y"] = ev.from.y;
                    ed["to_x"] = ev.to.x;
                    ed["to_y"] = ev.to.y;
                    ed["roll"] = ev.roll;
                    ed["success"] = ev.success;
                    ed["die1"] = ev.die1;
                    ed["die2"] = ev.die2;
                    events.append(ed);
                }
                t["events"] = events;
                result.append(t);
            }
            return result;
        });

    // --- DiceRoller ---
    py::class_<bb::DiceRoller>(m, "DiceRoller")
        .def(py::init<uint32_t>())
        .def("roll_d6", &bb::DiceRoller::rollD6)
        .def("roll_d8", &bb::DiceRoller::rollD8)
        .def("roll_2d6", &bb::DiceRoller::roll2D6);

    // --- TeamRoster ---
    py::class_<bb::TeamRoster>(m, "TeamRoster")
        .def_readonly("name", &bb::TeamRoster::name)
        .def_readonly("positional_count", &bb::TeamRoster::positionalCount)
        .def_readonly("reroll_cost", &bb::TeamRoster::rerollCost)
        .def_readonly("has_apothecary", &bb::TeamRoster::hasApothecary);

    // --- ActionResult ---
    py::class_<bb::ActionResult>(m, "ActionResult")
        .def_readwrite("success", &bb::ActionResult::success)
        .def_readwrite("turnover", &bb::ActionResult::turnover);

    // --- GameEvent ---
    py::class_<bb::GameEvent>(m, "GameEvent")
        .def_readwrite("player_id", &bb::GameEvent::playerId)
        .def_readwrite("target_id", &bb::GameEvent::targetId)
        .def_readwrite("from_pos", &bb::GameEvent::from)
        .def_readwrite("to_pos", &bb::GameEvent::to)
        .def_readwrite("roll", &bb::GameEvent::roll)
        .def_readwrite("success", &bb::GameEvent::success)
        .def_readwrite("die1", &bb::GameEvent::die1)
        .def_readwrite("die2", &bb::GameEvent::die2);

    // --- Free functions ---
    m.def("get_available_actions", [](const bb::GameState& state) {
        std::vector<bb::Action> actions;
        bb::getAvailableActions(state, actions);
        return actions;
    });

    // Živá partie s člověkem (02.10.2026): kouč volí pole odtlačení a follow-up.
    m.def("set_manual_push", [](int x, int y) {
        bb::setManualPushChoice(bb::Position{static_cast<int8_t>(x), static_cast<int8_t>(y)});
    });
    m.def("set_manual_follow_up", [](bool follow) { bb::setManualFollowUp(follow); });
    // P376: pole výkopu kouče kopajících v živé partii (jednorázové)
    m.def("set_manual_kick_target", [](int x, int y) {
        bb::setManualKickTarget(bb::Position{static_cast<int8_t>(x), static_cast<int8_t>(y)});
    });
    m.def("set_manual_blitz_square", [](int x, int y) {
        bb::setManualBlitzSquare(bb::Position{static_cast<int8_t>(x), static_cast<int8_t>(y)});
    });
    m.def("set_manual_block_face", [](int face) { bb::setManualBlockFace(face); });
    m.def("set_manual_no_tackle", [](bool v) { bb::setManualNoTackle(v); });
    m.def("set_manual_side_step", [](int x, int y) {
        bb::setManualSideStepSquare(bb::Position{static_cast<int8_t>(x), static_cast<int8_t>(y)});
    });
    m.def("clear_manual_block_choices", []() { bb::clearManualBlockChoices(); });
    // P243 (uživatel 3.11.2026): server partie varuje před ručním blokem, který by AI sama nedala.
    // Kostky z místa, kde útočník stojí (kladné = volí útočník, záporné = obránce), a hitAllowed.
    // as_offered = jako nabídka AI (Dauntless počítán jako úspěšný); bez něj = síla před hodem Dauntless.
    m.def("block_dice_count", [](const bb::GameState& s, int attackerId, int defenderId, bool asOffered) {
        return asOffered ? bb::blockDiceCountAsOffered(s, s.getPlayer(attackerId), s.getPlayer(defenderId))
                         : bb::blockDiceCount(s, s.getPlayer(attackerId), s.getPlayer(defenderId));
    }, py::arg("state"), py::arg("attacker_id"), py::arg("defender_id"), py::arg("as_offered") = false);
    m.def("hit_allowed", [](const bb::GameState& s, int attackerId, int dice) {
        return bb::hitAllowed(s, s.getPlayer(attackerId), dice);
    });

    m.def("execute_action", [](bb::GameState& state, const bb::Action& action, bb::DiceRoller& dice) {
        bb::DiceRollerBase& base = dice;
        return bb::executeAction(state, action, base, nullptr);
    });

    // Živá partie (02.10.2026): totéž jako execute_action, navíc události s hody,
    // ať hráč vidí, co padlo. Jména podle GameEvent::Type (pořadí jako get_turn_logs).
    // Události jako seznam slovníků — sdílí execute_action_logged a ai_plan_turn.
    auto eventsToList = [](const std::vector<bb::GameEvent>& events) {
        py::list ev;
        for (const auto& e : events) {
            py::dict d;
            const size_t t = static_cast<size_t>(e.type);
            d["type"] = t < sizeof(kEventNames) / sizeof(kEventNames[0]) ? kEventNames[t] : "?";
            d["player"] = e.playerId;
            d["target"] = e.targetId;
            d["roll"] = e.roll;
            d["success"] = e.success;
            d["die1"] = e.die1;
            d["die2"] = e.die2;
            d["from"] = py::make_tuple(e.from.x, e.from.y);
            d["to"] = py::make_tuple(e.to.x, e.to.y);
            ev.append(d);
        }
        return ev;
    };

    m.def("execute_action_logged", [eventsToList](bb::GameState& state, const bb::Action& action, bb::DiceRoller& dice) {
        std::vector<bb::GameEvent> events;
        bb::DiceRollerBase& base = dice;
        bb::ActionResult r = bb::executeAction(state, action, base, &events);
        return py::make_tuple(r, eventsToList(events));
    });

    // P130 (12.10.2026): akce živé partie, ve které za stranu `coach_side` rozhoduje
    // KOUČ -- přehoz (nechat / tým / Pro), výběr kostky bloku a volitelné skilly obránce
    // (Dodge, Wrestle, Stand Firm, Side Step). `answers` = dosavadní odpovědi v pořadí
    // otázek. Vrací (výsledek, události, None), nebo -- když akce narazí na otázku bez
    // odpovědi -- (None, události do té chvíle, otázka). V tom případě se stav, kostky
    // i ruční volby VRÁTÍ do stavu před akcí; volající odpověď přidá a zavolá znovu.
    // Totéž při chybě (neplatná odpověď): nic se nezmění a výjimka jde dál.
    // P130: jedna akce živé partie s otázkami kouče. P208 (9), 14.10.2026: týž mechanismus i pro
    // výkop (`kickoff_coach`) -- zranění z výkopové tabulky (kámen, invaze) řešilo lékárníka
    // za kouče engine, proti P201 (1). Narazí-li běh na otázku, stav i kostky se vrátí na
    // začátek a vrátí se otázka; s odpovědí se běh spustí znovu se stejnými kostkami.
    auto runCoached = [eventsToList](bb::GameState& state, bb::DiceRoller& dice, bb::TeamSide coachSide,
                                     const std::vector<int>& answers, bool bothSides, auto&& body) {
        const bb::GameState stateBefore = state;
        const bb::DiceRoller diceBefore = dice;
        const bb::ManualBlockChoices manualBefore = bb::saveManualBlockChoices();
        std::vector<bb::GameEvent> events;
        auto restore = [&]() {
            state = stateBefore;
            dice = diceBefore;
            bb::restoreManualBlockChoices(manualBefore);
        };
        try {
            bb::CoachChoiceScope scope(coachSide, answers, bothSides);
            py::object r = body(events);
            return py::make_tuple(r, eventsToList(events), py::none());
        } catch (const bb::CoachChoicePending& q) {
            // Review 16.10.: nabídka (pole, hráči) se čte ze stavu V OKAMŽIKU otázky — po události
            // z výkopové tabulky (Quick Snap, Blitz!) — a teprve potom se stav vrátí. Dřív se četla
            // až po restore(), tedy z pozic před výkopem, a odpověď „odp N“ mířila jinam než u enginu.
            // Druhé review 16.10.: stav se vrátí i tehdy, když sestavení nabídky vyhodí výjimku.
            struct RestoreGuard {
                std::function<void()> fn;
                ~RestoreGuard() { if (fn) fn(); }
            } guard{restore};
            py::dict d;
            static const char* names[] = {"REROLL", "PRO_GATE_REROLL", "BLOCK_REROLL", "PASS_REROLL",
                                          "USE_DODGE", "?", "USE_WRESTLE", "USE_STAND_FIRM",
                                          "USE_SIDE_STEP", "BLOCK_FACE", "USE_FOLLOW_UP", "USE_APOTHECARY",
                                          "APOTHECARY_PICK", "KICKOFF_RETURN", "KICKOFF_RETURN_PLAYER",
                                          "USE_GRAB", "USE_DIVING_CATCH", "BOMB_REROLL", "BOMB_RETHROW_TARGET",
                                          "REFEREE_CALL", "USE_JUGGERNAUT", "USE_PILING_ON", "USE_DIVING_TACKLE",
                                          "USE_BNC_GFI", "SHADOWING_ATTEMPT", "USE_SHADOWING", "USE_BREAK_TACKLE", "USE_KICK", "DUMP_OFF_TARGET", "KICK_TARGET",
                                          "TOUCHBACK_PLAYER", "PASS_BLOCK_TARGET", "BNC_ORIENTATION", "ANIMOSITY_TARGET"};
            const size_t k = static_cast<size_t>(q.question);
            d["question"] = k < sizeof(names) / sizeof(names[0]) ? names[k] : "?";
            d["player"] = q.playerId;
            d["other"] = q.otherId;
            d["roll"] = q.roll;
            d["target"] = q.target;
            d["options"] = q.options;
            if (!q.squares.empty()) {   // P385 A4: pole, která otázka nese sama (PASS_BLOCK_TARGET)
                py::list sq;
                for (const bb::Position& p : q.squares) sq.append(py::make_tuple(p.x, p.y));
                d["squares"] = sq;
            }
            if (q.question == bb::CoachQuestion::TOUCHBACK_PLAYER)   // P385 A4: komu dát míč
                d["players"] = bb::touchbackCandidates(state, bb::opponent(state.kickingTeam));
            if (q.question == bb::CoachQuestion::ANIMOSITY_TARGET) {   // Animosity: komu míč přesměrovat (hráči na polích nabídky)
                py::list ids;
                for (const bb::Position& p : q.squares) ids.append(state.getPlayerAtPosition(p)->id);
                d["players"] = ids;
            }
            if (q.question == bb::CoachQuestion::DUMP_OFF_TARGET)    // P375: komu hodit (dřív jen počet)
                d["players"] = bb::dumpOffCandidates(state, state.getPlayer(q.playerId));
            if (q.question == bb::CoachQuestion::KICKOFF_RETURN) {   // P200 (1): nabízená pole
                py::list sq;
                for (const bb::Position& p : bb::kickoffReturnSquares(
                         state, q.playerId, {static_cast<int8_t>(q.target / 100), static_cast<int8_t>(q.target % 100)}))
                    sq.append(py::make_tuple(p.x, p.y));
                d["squares"] = sq;
            }
            if (q.question == bb::CoachQuestion::BOMB_RETHROW_TARGET) {   // P272: kam hodit chycenou bombu
                py::list sq;
                for (const bb::Position& p : bb::bombRethrowCandidates(state, state.getPlayer(q.playerId)))
                    sq.append(py::make_tuple(p.x, p.y));
                d["squares"] = sq;
            }
            if (q.question == bb::CoachQuestion::KICKOFF_RETURN_PLAYER) {   // kdo smí jít
                d["players"] = bb::kickoffReturnCandidates(state, bb::opponent(state.kickingTeam),
                    {static_cast<int8_t>(q.target / 100), static_cast<int8_t>(q.target % 100)});
            }
            guard.fn = nullptr;
            restore();
            return py::make_tuple(py::none(), eventsToList(events), d);
        } catch (...) {
            restore();
            throw;
        }
    };
    m.def("execute_action_coach", [runCoached](bb::GameState& state, const bb::Action& action,
                                               bb::DiceRoller& dice, bb::TeamSide coachSide,
                                               const std::vector<int>& answers, bool bothSides) {
        return runCoached(state, dice, coachSide, answers, bothSides, [&](std::vector<bb::GameEvent>& ev) {
            bb::DiceRollerBase& base = dice;
            return py::cast(bb::executeAction(state, action, base, &ev));
        });
    }, py::arg("state"), py::arg("action"), py::arg("dice"), py::arg("coach_side"), py::arg("answers"),
       py::arg("both_sides") = false);
    // Výkop s otázkami kouče; vrací (None, události, otázka|None) jako execute_action_coach.
    m.def("kickoff_coach", [runCoached](bb::GameState& state, bb::DiceRoller& dice, bb::TeamSide coachSide,
                                        const std::vector<int>& answers, bool bothSides) {
        return runCoached(state, dice, coachSide, answers, bothSides, [&](std::vector<bb::GameEvent>& ev) {
            bb::DiceRollerBase& base = dice;
            bb::resolveKickoff(state, base, &ev);
            return py::object(py::none());
        });
    }, py::arg("state"), py::arg("dice"), py::arg("coach_side"), py::arg("answers"),
       py::arg("both_sides") = false);
    // P291 (10.11.2026): rozestavení po konci drive s otázkami kouče — rozhodčí u tajné zbraně (úplatek / protest).
    //   `second_half` = začátek 2. poločasu (jako setup_second_half), jinak jako setup_drive. Vrací (události,
    //   otázka|None); při otázce se stav i kostky vrátí a volající zavolá znovu s odpovědí.
    m.def("setup_coach", [runCoached](bb::GameState& state, const bb::TeamRoster& home, const bb::TeamRoster& away,
                                      bb::TeamSide kickingTeam, bb::DiceRoller& dice, bool secondHalf,
                                      bb::TeamSide coachSide, const std::vector<int>& answers, bool bothSides) {
        py::tuple t = runCoached(state, dice, coachSide, answers, bothSides, [&](std::vector<bb::GameEvent>& ev) {
            bb::DiceRollerBase& base = dice;
            if (secondHalf) {
                state.half = 2;
                bb::setupHalf(state, home, away, kickingTeam, &base, &ev);
            } else {
                bb::setupDrive(state, home, away, kickingTeam, &base, &ev);
            }
            return py::object(py::none());
        });
        return py::make_tuple(t[1], t[2]);
    }, py::arg("state"), py::arg("home"), py::arg("away"), py::arg("kicking_team"), py::arg("dice"),
       py::arg("second_half"), py::arg("coach_side"), py::arg("answers"), py::arg("both_sides") = false);

    // P146 (05.10.2026): „AI plánuje tah“ — jak by AI odehrála celý tah týmu, který je na tahu.
    // Běží NANEČISTO na kopii stavu a s VLASTNÍMI kostkami (politika i hody), takže se nedotkne
    // proudu kostek živé partie. AI je nastavená jako vyhodnocovací cesta simulate_game (výš):
    // explorationC 1.0, bez Dirichletova šumu, politika z vah, když ji soubor obsahuje (zapíná
    // heuristické priory v macro_mcts.cpp i při policyBlend 0), vfBlend / riskDeferral jako parametry.
    // ⚠️ Druhá kopie téže konfigurace (první je makePolicy v simulate_game) — sjednotit = kniha P147.
    // Ruční volby kouče se po dobu plánu odloží stranou a pak vrátí (ManualBlockChoicesSetAside).
    struct TurnPlanner {
        bb::DiceRoller policyDice;
        std::unique_ptr<bb::ValueFunction> vf;
        std::unique_ptr<bb::PolicyNetwork> policyNet;
        std::unique_ptr<bb::MacroMCTSPolicy> macro;
        bb::ActionSelector pick;
        TurnPlanner(const std::string& ai, uint32_t seed, const std::string& weightsPath, int mctsIterations,
                    float vfBlend, float policyBlend, bool riskDeferral)
            : policyDice(seed) {
            if (!weightsPath.empty()) {
                vf = bb::loadValueFunction(weightsPath);
                if (!vf) throw std::invalid_argument("váhy se nepodařilo načíst: " + weightsPath);
                policyNet = bb::loadPolicyNetworkFromFile(weightsPath);
            }
            if (ai == "greedy") {
                pick = [this](const bb::GameState& s) { return bb::greedyPolicy(s, policyDice); };
            } else if (ai == "macro_mcts") {
                if (mctsIterations <= 0) throw std::invalid_argument("macro_mcts potřebuje mcts_iterations > 0");
                bb::MCTSConfig cfg;
                cfg.maxIterations = mctsIterations;
                cfg.timeBudgetMs = 0;
                cfg.explorationC = 1.0;
                cfg.dirichletAlpha = 0.0f;
                cfg.vfBlend = vfBlend;
                cfg.riskDeferral = riskDeferral;
                if (policyNet) {
                    cfg.policy = policyNet.get();
                    cfg.policyBlend = policyBlend;
                }
                macro = std::make_unique<bb::MacroMCTSPolicy>(vf.get(), cfg, seed);
                pick = [this](const bb::GameState& s) { return (*macro)(s); };
            } else {
                throw std::invalid_argument("ai musí být greedy nebo macro_mcts, ne: " + ai);
            }
        }
        // `pick` drží `this` ⇒ objekt se nesmí kopírovat ani přesouvat
        TurnPlanner(const TurnPlanner&) = delete;
        TurnPlanner(TurnPlanner&&) = delete;
    };

    // P149: strop na úhyb 4+ a horší v makrech BLITZ / REPOSITION — vypínač jen pro měření před / po.
    // P149 bod 2: hodnota nevyužité aktivace v listovém odhadu (0 = vypnuto, jen pro měření).
    m.def("set_activation_value", [](double v) { bb::setActivationValue(v); });
    m.def("activation_value", []() { return bb::activationValue(); });
    m.def("set_dodge_cap", [](bool on) { bb::setDodgeCapEnabled(on); });
    m.def("set_n2b_lane_blitz", [](bool on) { bb::setN2bLaneBlitzEnabled(on); });   // N2b vypnuto od 27.11.2026
    m.def("set_foul_only_last", [](bool on) { bb::setFoulOnlyLastEnabled(on); });
    m.def("set_cage_features_off", [](unsigned mask) { bb::setCageFeaturesOff(mask); });
    // jen pro měření: 1 = P213 útěk před TD vypnut, 2 = P213 útěk s GFI/úhybem vypnut, 4 = P216 příprava i bez bezpečného pole vypnuta
    m.def("set_extra_features_off", [](unsigned long long mask) { bb::setExtraFeaturesOff(mask); });
    m.def("set_side_features", [](unsigned long long homeOff, unsigned long long awayOff, bool n2bHome, bool n2bAway) {
        bb::setSideFeatures(homeOff, awayOff, n2bHome, n2bAway);   // A/B jen pro jednu stranu (27.11.2026)
    });
    m.def("cage_features_off", []() { return bb::cageFeaturesOff(); });
    // Měřidlo P178: hrozba nejlepší rány soupeře na nosiče na této desce (0–1); −1, když míč nikdo nedrží.
    m.def("carrier_blitz_threat", [](const bb::GameState& s) {
        if (!s.ball.isHeld || s.ball.carrierId <= 0) return -1.0;
        return bb::blitzThreat(s, s.getPlayer(s.ball.carrierId));
    });
    m.def("set_cage_leaf_weight", [](double w) { bb::setCageLeafWeight(w); });
    m.def("cage_leaf_weight", []() { return bb::cageLeafWeight(); });
    // P196 (14.10.2026): čítač K6 -- [0] rozhodnutí, [1] první rozbalení prázdné, [2] záchrana
    // jiným makrem, [3] konec tahu, protože nic z nabídky nešlo provést; [4+typ] prázdné podle typu.
    // Čte a nuluje (thread_local, tj. za proces / vlákno).
    m.def("take_macro_noop_stats", []() {
        long out[bb::kMacroNoopSlots];
        bb::takeMacroNoopStats(out);
        return std::vector<long>(out, out + bb::kMacroNoopSlots);
    });
    m.def("take_p244_blitz_first", []() {   // P244b: (blitz stupně 1, platí výjimka, změnila volbu); čte a nuluje
        long v[3]; bb::takeP244BlitzFirst(v);
        return py::make_tuple(v[0], v[1], v[2]);
    });
    m.def("take_p245_obstruct", []() {   // P245: (přesunů posouzeno, cíl změněn, blitz na nosiče nenabídnut, výjimkou nabídnut); čte a nuluje
        long v[4]; bb::takeP245Obstruct(v);
        return py::make_tuple(v[0], v[1], v[2], v[3]);
    });
    m.def("take_p248_hunter", []() {   // P248: (blok lovce nenabídnut, lovec jako blitzující vynechán, lovec stažen za hradbu); čte a nuluje
        long v[3]; bb::takeP248Hunter(v);
        return py::make_tuple(v[0], v[1], v[2]);
    });
    m.def("take_p395a", []() {   // P395a: skutečný tah (odhady, se SF, převrácení: pruh, dvůr, přesun, odskok, nosič přes
        long v[bb::kP395aCounters]; bb::takeP395a(v);   //   GFI, klec přes GFI); čte a nuluje
        return py::make_tuple(v[0], v[1], v[2], v[3], v[4], v[5], v[6], v[7]);
    });
    m.def("set_p395a_sure_feet", [](bool on) { return bb::setP395aSureFeet(on); });
    m.def("take_p404", []() {   // P404: (rozestavení stran, s náhradníkem na hřišti, náhradníků celkem); čte a nuluje
        long v[3]; bb::takeP404BenchSubs(v);
        return py::make_tuple(v[0], v[1], v[2]);
    });
    m.def("take_p418a", []() {   // P418a: (rozestavení s 1 zbývajícím tahem, s dvojicí TTM + RS, dvojice postavená, vrhač na lajně bez souseda); čte a nuluje
        long v[4]; bb::takeP418a(v);
        return py::make_tuple(v[0], v[1], v[2], v[3]);
    });
    m.def("take_p418b", []() {   // P418b1: řetěz E suchý běh — 18 čítačů (bb/ttm_chain.h kP418bCounters); čte a nuluje
        long v[bb::kP418bCounters]; bb::takeP418b(v);
        py::tuple t(bb::kP418bCounters);
        for (int i = 0; i < bb::kP418bCounters; ++i) t[static_cast<size_t>(i)] = v[i];
        return t;
    });
    m.def("take_p407", []() {   // P407: (výkopů, s hráčem s Kick, půleno, touchback); čte a nuluje
        long v[4]; bb::takeP407Kickoffs(v);
        return py::make_tuple(v[0], v[1], v[2], v[3]);
    });
    m.def("take_p389", []() {   // P389: (na 1 kostku napřed pomocník, pomocník padl, pruh na 2+ kostky, pojistka) ve skutečném tahu; čte a nuluje
        long v[bb::kP389Counters]; bb::takeP389LaneHelper(v);
        return py::make_tuple(v[0], v[1], v[2], v[3]);
    });
    m.def("take_p250", []() {   // P250: (zvedač změněn kvůli riziku cesty, přesun k obestoupení nabídnut, hráč odtlačen na míč); čte a nuluje
        long v[3]; bb::takeP250(v);
        return py::make_tuple(v[0], v[1], v[2]);
    });
    m.def("take_animosity", []() {   // Animosity (ř. 7796-7811): (hodů, z nich 1, přesměrováno); čte a nuluje
        long v[3]; bb::takeAnimosityCounts(v);
        return py::make_tuple(v[0], v[1], v[2]);
    });
    m.def("take_p253", []() {   // P253: (přihrávka nabídnuta jen díky přehozům, nabídka vyřazena kvůli přednosti skillů); čte a nuluje
        long v[2]; bb::takeP253(v);
        return py::make_tuple(v[0], v[1]);
    });
    m.def("take_p249_extra", []() {   // P249b–f: (blok navíc, přehoz, odsun jinam, blitz odložen za mimo-zálohu, strop úhybu nepoužit); čte a nuluje
        long v[bb::kP249ExtraSlots]; bb::takeP249Extra(v);
        return py::make_tuple(v[0], v[1], v[2], v[3], v[4]);
    });
    m.def("carrier_blitz_odds", [](const bb::GameState& s) {   // měřidlo P249f: (riziko neúspěchu, šance srazit/vzít míč) nebo None
        double f = 0, su = 0;
        if (!bb::carrierBlitzOdds(s, f, su)) return py::object(py::none());
        return py::object(py::make_tuple(f, su));
    });
    m.def("take_p249_carrier_blitz_first", []() {   // P249: (B4 platilo, blitz na jiný cíl vynechán, brána přeskočena); čte a nuluje
        long v[3]; bb::takeP249CarrierBlitzFirst(v);
        return py::make_tuple(v[0], v[1], v[2]);
    });
    // Měřidlo P248: nejlepší rána soupeře na tohoto hráče na této desce (0–1) — totéž, čím engine hlídá lovce.
    m.def("player_blitz_threat", [](const bb::GameState& s, int playerId) {
        return bb::blitzThreat(s, s.getPlayer(playerId));
    });
    m.def("carrier_outlook",[](const bb::GameState& s, int carrierId, double maxFail) {   // P245: (šance na TD, vzdálenost od zóny s rizikem do maxFail)
        const bb::CarrierOutlook o = bb::carrierNextTurnOutlook(s, s.getPlayer(carrierId), maxFail);
        return py::make_tuple(o.tdChance, o.bestDistance);
    }, py::arg("state"), py::arg("carrier_id"), py::arg("max_fail") = 1.0 / 3.0);
    m.def("take_p381", []() {   // P381 měřidlo: [domácí 11, hosté 11] — viz game_simulator.h
        long v[2 * bb::kP381PerSide]; bb::takeP381(v);
        return std::vector<long>(v, v + 2 * bb::kP381PerSide);
    });
    m.def("take_p302", []() {   // P302: (obestoupení jinam než na nejbližší pole, obestoupení nenabídnuto); čte a nuluje
        long v[2]; bb::takeP302(v);
        return py::make_tuple(v[0], v[1]);
    });
    // P302 (11.11.2026): měřidlo A18 — nejlepší šance strany `side` zvednout volný míč v jejím příštím tahu (−1 = míč není volný)
    m.def("opponent_pickup_chance", [](const bb::GameState& s, bb::TeamSide side) { return bb::opponentPickupChance(s, side); },
          py::arg("state"), py::arg("side"));
    m.def("take_p310_piling_on", []() {   // P310: (nabídnuto, použito na brnění, použito na zranění); čte a nuluje
        const bb::PilingOnCounts c = bb::takePilingOnCounts();
        return py::make_tuple(c.offered, c.armour, c.injury);
    });
    m.def("take_p220_stops", []() { return bb::takeP220RealStops(); });   // P220: jen skutečně hrané tahy; čte a nuluje
    m.def("take_n1_path_clear", []() {   // N1: [vyzkoušeno, cíl, blok, blitz, z toho 1 kostka, z toho rohem klece], čte a nuluje
        long v[12]; bb::takeN1PathClear(v);   // 27.11.: [domácí 6, hosté 6]
        py::list l; for (long x : v) l.append(x); return py::tuple(l);
    });
    m.def("take_n2_lane_blitz", []() {   // N2: [nabídky v útoku s míčem, cíl v pruhu, kandidát v pruhu byl], čte a nuluje
        long v[6]; bb::takeN2LaneBlitz(v);   // 27.11.: [domácí 3, hosté 3]
        py::list l; for (long x : v) l.append(x); return py::tuple(l);
    });
    m.def("take_n2b_lane_blitz", []() {   // N2b: [v pruhu a blitz volný, blitzující nalezen, zdržování, blitz použit, pruh prázdný, nikdo], čte a nuluje
        long v[12]; bb::takeN2bLaneBlitz(v);   // 27.11.: [domácí 6, hosté 6]
        py::list l; for (long x : v) l.append(x); return py::tuple(l);
    });
    m.def("take_dodge4_real_log", []() {   // P157d: jednotlivé úhyby na 4+ (tah, hráč, z, na, cíl, makro, druh)
        std::vector<std::array<int, 9>> v; bb::takeDodge4RealLog(v);
        py::list l; for (const auto& r : v) { py::list x; for (int i : r) x.append(i); l.append(x); } return l;
    });
    m.def("take_dodge4_real", []() {   // P157d: úhyby na 4+ ve skutečném tahu podle makra (16×3), čte a nuluje
        long v[static_cast<int>(bb::MacroType::MACRO_COUNT) * 3]; bb::takeDodge4Real(v);
        py::list l; for (long x : v) l.append(x); return l;
    });
    m.def("take_dodge_cap_stops", []() {
        long v[3]; bb::takeDodgeCapStops(v);
        return py::make_tuple(v[0], v[1], v[2]);
    });
    // P225: kolikrát AI obránce odmítl Stand Firm kvůli pasti na Frenzy (čte a nuluje).
    m.def("take_stand_firm_declined_for_frenzy", []() { return bb::takeStandFirmDeclinedForFrenzy(); });
    // P377: kolikrát AI obránce odmítl Dodge proti Defender Stumbles kvůli hrozbě davu (čte a nuluje).
    m.def("take_dodge_declined_for_surf", []() { return bb::takeDodgeDeclinedForSurf(); });
    // P379: (follow-up vynechán kvůli davu, blitz na pole rány do davu) — čte a nuluje.
    m.def("take_surf_setups", []() { long v[4]; bb::takeSurfSetups(v); return py::make_tuple(v[0], v[1], v[2], v[3]); });
    // P378: kolikrát se Break Tackle opravdu použil po hodu úhybu (čte a nuluje).
    m.def("take_break_tackle_used", []() { return bb::takeBreakTackleUsed(); });
    // P418i-1: čítač výběru cíle bomby (8 čísel, viz helpers.h takeBombEvCounters) — čte a nuluje.
    m.def("take_bomb_ev_counters", []() {
        long v[8]; bb::takeBombEvCounters(v);
        py::list l; for (long x : v) l.append(x); return py::tuple(l);
    });
    m.def("choose_bomb_target", [](const bb::GameState& s, int throwerId, bool mustThrow) {
        const bb::BombChoice c = bb::chooseBombTarget(s, s.getPlayer(throwerId), mustThrow);
        return py::make_tuple(c.pos.x, c.pos.y, c.value, c.hailMary, c.ev);
    });
    m.def("estimate_bomb_throw", [](const bb::GameState& s, int throwerId, int x, int y) {
        const bb::BombThrowEstimate e = bb::estimateBombThrow(s, s.getPlayer(throwerId),
                                                              bb::Position{static_cast<int8_t>(x), static_cast<int8_t>(y)});
        py::dict d;
        d["ev"] = e.ev; d["p_turnover"] = e.pTurnover; d["p_accurate"] = e.pAccurate; d["p_inaccurate"] = e.pInaccurate;
        d["p_fumble"] = e.pFumble; d["p_intercept"] = e.pIntercept; d["ev_accurate"] = e.evAccurate;
        d["ev_scatter"] = e.evScatter; d["ev_fumble"] = e.evFumble; d["ev_intercept"] = e.evIntercept;
        return d;
    });

    m.def("ai_choose_action", [](const bb::GameState& state, const std::string& ai, uint32_t seed,
                                 const std::string& weightsPath, int mctsIterations,
                                 float vfBlend, float policyBlend, bool riskDeferral) {
        bb::ManualBlockChoicesSetAside asideChoices;
        TurnPlanner planner(ai, seed, weightsPath, mctsIterations, vfBlend, policyBlend, riskDeferral);
        return planner.pick(state);
    }, py::arg("state"), py::arg("ai") = "macro_mcts", py::arg("seed") = 1,
       py::arg("weights_path") = "", py::arg("mcts_iterations") = 50,
       py::arg("vf_blend") = 0.0f, py::arg("policy_blend") = 0.0f, py::arg("risk_deferral") = true);

    // Vrací (kroky, stav_po_tahu, dokončeno). dokončeno = False, když došlo `max_actions`
    // dřív, než tah skončil (END_TURN / turnover / konec fáze).
    m.def("ai_plan_turn", [eventsToList](const bb::GameState& start, const std::string& ai, uint32_t seed,
                                         const std::string& weightsPath, int mctsIterations, int maxActions,
                                         float vfBlend, float policyBlend, bool riskDeferral) {
        bb::ManualBlockChoicesSetAside asideChoices;
        TurnPlanner planner(ai, seed, weightsPath, mctsIterations, vfBlend, policyBlend, riskDeferral);
        bb::DiceRoller rollDice(seed ^ 0x5bd1e995u);   // hody nanečisto, nezávislé na kostkách politiky
        bb::GameState s = start.clone();
        const bb::TeamSide side = s.activeTeam;
        const int turn = s.getTeamState(side).turnNumber;
        auto tahBezi = [&] {
            return s.phase == bb::GamePhase::PLAY && s.activeTeam == side && s.getTeamState(side).turnNumber == turn;
        };
        if (!tahBezi()) throw std::invalid_argument("tah AI jde plánovat jen ve fázi PLAY (po TD napřed výkop)");
        py::list steps;
        bool hotovo = false;
        // P149: ke kroku, kterým začíná nové makro, přiložit, PROČ se hraje (makro, kdo rozhodl,
        // jak hledání ocenilo nabídku). Jen macro_mcts; u greedy klíč "macro" chybí.
        static const char* macroNames[] = {
            "SCORE", "ADVANCE", "CAGE", "BLITZ", "BLOCK", "PICKUP", "PASS_ACTION", "FOUL", "REPOSITION",
            "END_TURN", "BLITZ_AND_SCORE", "HAND_OFF_SCORE", "PASS_SCORE", "CHAIN_SCORE", "BOMB",
            "THROW_TEAM_MATE"};
        static_assert(sizeof(macroNames) / sizeof(macroNames[0]) == static_cast<size_t>(bb::MacroType::MACRO_COUNT),
                      "macroNames musí krýt celý výčet MacroType");
        static const char* sourceNames[] = {"cage", "search", "rescue", "greedy_fallback", "no_actions", "escape"};
        auto macroDict = [](const bb::Macro& mac) {
            py::dict d;
            d["type"] = macroNames[static_cast<size_t>(mac.type)];
            d["player"] = mac.playerId;
            d["target"] = mac.targetId;
            d["target_pos"] = py::make_tuple(mac.targetPos.x, mac.targetPos.y);
            d["gfi_allowance"] = mac.gfiAllowance;
            d["declare_blitz"] = mac.declareBlitz;   // P156
            return d;
        };
        int decisionsSeen = 0;
        for (int n = 0; n < maxActions && tahBezi(); ++n) {
            const bb::Action a = planner.pick(s);   // v PLAY nabídka vždy obsahuje END_TURN
            py::dict step;
            if (planner.macro && planner.macro->decisionCount() != decisionsSeen) {
                decisionsSeen = planner.macro->decisionCount();
                const bb::MacroDecisionInfo& dec = planner.macro->lastDecision();
                py::dict md = macroDict(dec.macro);
                md["source"] = sourceNames[static_cast<size_t>(dec.source)];
                py::list children;
                for (const auto& c : dec.children) {
                    py::dict cd = macroDict(c.macro);
                    cd["visits"] = c.visits;
                    cd["prior"] = c.prior;
                    cd["q"] = c.q;
                    children.append(cd);
                }
                md["children"] = children;
                // listový odhad stavu PŘED makrem (z pohledu týmu na tahu) — s "leaf" kroku níž
                // dává zisk makra v jednotkách, ve kterých hledání rozhoduje (P149 bod 2)
                md["leaf_before"] = planner.macro->evaluateLeaf(s, side);
                step["macro"] = md;
            }
            std::vector<bb::GameEvent> events;
            const bb::ActionResult r = bb::executeAction(s, a, rollDice, &events);
            step["action"] = a;
            step["events"] = eventsToList(events);
            step["turnover"] = r.turnover;
            if (planner.macro) step["leaf"] = planner.macro->evaluateLeaf(s, side);   // odhad PO akci
            steps.append(step);
            if (a.type == bb::ActionType::END_TURN || r.turnover) { hotovo = true; break; }
        }
        if (!tahBezi()) hotovo = true;
        return py::make_tuple(steps, s, hotovo);
    }, py::arg("state"), py::arg("ai") = "macro_mcts", py::arg("seed") = 1,
       py::arg("weights_path") = "", py::arg("mcts_iterations") = 50, py::arg("max_actions") = 200,
       py::arg("vf_blend") = 0.0f, py::arg("policy_blend") = 0.0f, py::arg("risk_deferral") = true);

    // KO recovery (package G) needs a dice source; without `dice` the binding keeps
    // its old shape and passes nullptr, which simply means KO'd players stay out
    // rather than rolling to return — and no Master Chef roll (stavba pozice, zrcadlo).
    // P425 (27.12.2026): s `dice` (začátek zápasu v živé partii) hází kuchař jako v simulateGame;
    //   vrací události (MASTER_CHEF), bez kostek prázdný seznam.
    m.def("setup_half",
          [eventsToList](bb::GameState& state, const bb::TeamRoster& home,
             const bb::TeamRoster& away, bb::TeamSide kickingTeam, bb::DiceRoller* dice) {
              // state.kickingTeam nastavuje setupHalf sám (P163; dřív tady, P195 12.10.2026).
              std::vector<bb::GameEvent> events;
              bb::DiceRollerBase* base = dice;
              bb::setupHalf(state, home, away, kickingTeam, base, &events);
              return eventsToList(events);
          },
          py::arg("state"), py::arg("home"), py::arg("away"),
          py::arg("kicking_team") = bb::TeamSide::AWAY, py::arg("dice") = static_cast<bb::DiceRoller*>(nullptr));
    // 02.10.2026 (živá partie): rozestavení po touchdownu uvnitř poločasu (KO hráči hází na návrat).
    m.def("setup_drive",
          [eventsToList](bb::GameState& state, const bb::TeamRoster& home, const bb::TeamRoster& away,
             bb::TeamSide kickingTeam, bb::DiceRoller& dice) {
              bb::DiceRollerBase& base = dice;
              std::vector<bb::GameEvent> events;   // P201 (13): návrat z KO
              bb::setupDrive(state, home, away, kickingTeam, &base, &events);
              return eventsToList(events);
          },
          py::arg("state"), py::arg("home"), py::arg("away"), py::arg("kicking_team"), py::arg("dice"));
    // 02.10.2026 (živá partie): začátek 2. poločasu jako v simulateGame (half=2, kopou přijímající z 1. poločasu,
    // KO hráči hází na návrat — proto vždy s kostkami; setup_half je má od P425 jen volitelně).
    m.def("setup_second_half",
          [eventsToList](bb::GameState& state, const bb::TeamRoster& home, const bb::TeamRoster& away,
             bb::TeamSide kickingTeam, bb::DiceRoller& dice) {
              bb::DiceRollerBase& base = dice;
              state.half = 2;
              std::vector<bb::GameEvent> events;   // P201 (13): návrat z KO
              bb::setupHalf(state, home, away, kickingTeam, &base, &events);
              return eventsToList(events);
          },
          py::arg("state"), py::arg("home"), py::arg("away"), py::arg("kicking_team"), py::arg("dice"));
    // Jméno zůstalo kvůli skriptům; od 02.10.2026 je to JEDINÝ výkop enginu (resolveKickoff:
    // tabulka, Kick-Off Return, touchback). Po Blitz! je na tahu KOPAJÍCÍ tým a míč letí
    // (state.ball mimo hřiště); dopadne po jeho END_TURN v execute_action.
    // P200 (14.10.2026): vrací události výkopu (rozptyl, tabulka, Kick-Off Return, chytání).
    m.def("simple_kickoff", [eventsToList](bb::GameState& state, bb::DiceRoller& dice) {
        bb::DiceRollerBase& base = dice;
        std::vector<bb::GameEvent> events;
        bb::resolveKickoff(state, base, &events);
        return eventsToList(events);
    });
    // P66 (29.09.2026): výkop už počasí nehází -- hra řízená z Pythonu ho
    // musí hodit sama, jednou před prvním výkopem (BB2016 l. 2571-2573).
    m.def("roll_match_weather", [](bb::GameState& state, bb::DiceRoller& dice) {
        bb::DiceRollerBase& base = dice;
        bb::rollMatchWeather(state, base);
    });

    // P195 (12.10.2026): co po vyhraném losu volí AI s touto soupiskou (true = KOPAT).
    // Táž funkce, kterou používá simulace (game_simulator.cpp, kniha Q13).
    m.def("ai_toss_elects_kick", [](const bb::TeamRoster* roster) {
        return bb::defaultTossElection(*roster) == bb::TossElection::KICK;
    });

    m.def("extract_features", [](const bb::GameState& state, bb::TeamSide perspective) {
        float features[bb::NUM_FEATURES];
        bb::extractFeatures(state, perspective, features);
        return py::array_t<float>(bb::NUM_FEATURES, features);
    });

    // simulate_game: supports "random", "greedy", "learning", and "mcts" AI types
    m.def("simulate_game", [](const bb::TeamRoster& home, const bb::TeamRoster& away,
                               const std::string& homeAI, const std::string& awayAI,
                               uint32_t seed,
                               const std::string& weightsPath,
                               float epsilon,
                               int mctsIterations,
                               float policyBlend,
                               float vfBlend,
                               bool riskDeferral) {
        bb::DiceRoller dice(seed);

        // Load value function if needed
        std::unique_ptr<bb::ValueFunction> vf;
        if ((homeAI == "learning" || awayAI == "learning" ||
             homeAI == "mcts" || awayAI == "mcts" ||
             homeAI == "macro_mcts" || awayAI == "macro_mcts") && !weightsPath.empty()) {
            vf = bb::loadValueFunction(weightsPath);
        }

        // Load policy network from weights file (if it contains policy data)
        std::unique_ptr<bb::PolicyNetwork> policyNet;
        if (!weightsPath.empty() && (homeAI == "mcts" || awayAI == "mcts" ||
            homeAI == "macro_mcts" || awayAI == "macro_mcts")) {
            policyNet = bb::loadPolicyNetworkFromFile(weightsPath);
        }

        // MCTS/MacroMCTS policies need to persist across calls (they hold state)
        std::shared_ptr<bb::MCTSPolicy> homeMcts, awayMcts;
        std::shared_ptr<bb::MacroMCTSPolicy> homeMacroMcts, awayMacroMcts;

        auto makePolicy = [&](const std::string& ai,
                              std::shared_ptr<bb::MCTSPolicy>& mctsOut,
                              std::shared_ptr<bb::MacroMCTSPolicy>& macroMctsOut) -> bb::ActionSelector {
            if (ai == "greedy") {
                return [&dice](const bb::GameState& s) { return bb::greedyPolicy(s, dice); };
            } else if (ai == "macro_mcts" && mctsIterations > 0) {
                bb::MCTSConfig cfg;
                cfg.maxIterations = mctsIterations;
                cfg.timeBudgetMs = 0;
                cfg.explorationC = 1.0;   // Eval: low C for exploitation
                cfg.dirichletAlpha = 0.0f; // No noise during evaluation
                cfg.vfBlend = vfBlend;
                cfg.riskDeferral = riskDeferral;
                if (policyNet) {
                    cfg.policy = policyNet.get();
                    cfg.policyBlend = policyBlend;
                }
                macroMctsOut = std::make_shared<bb::MacroMCTSPolicy>(vf.get(), cfg, seed);
                return [m = macroMctsOut](const bb::GameState& s) { return (*m)(s); };
            } else if (ai == "mcts" && vf && mctsIterations > 0) {
                bb::MCTSConfig cfg;
                cfg.maxIterations = mctsIterations;
                cfg.timeBudgetMs = 0;
                cfg.maxChildren = 40;
                if (policyNet) {
                    cfg.policy = policyNet.get();
                    cfg.explorationC = 2.5;
                }
                mctsOut = std::make_shared<bb::MCTSPolicy>(vf.get(), cfg, seed);
                return [mcts = mctsOut](const bb::GameState& s) { return (*mcts)(s); };
            } else if (ai == "learning" && vf) {
                return [&dice, &vf, epsilon](const bb::GameState& s) {
                    return bb::learningPolicy(s, dice, *vf, epsilon);
                };
            } else {
                return [&dice](const bb::GameState& s) { return bb::randomPolicy(s, dice); };
            }
        };

        return bb::simulateGame(home, away,
            makePolicy(homeAI, homeMcts, homeMacroMcts),
            makePolicy(awayAI, awayMcts, awayMacroMcts), dice);
    }, py::arg("home"), py::arg("away"),
       py::arg("home_ai") = "random", py::arg("away_ai") = "random",
       py::arg("seed") = 42,
       py::arg("weights_path") = "",
       py::arg("epsilon") = 0.3f,
       py::arg("mcts_iterations") = 0,
       py::arg("policy_blend") = 0.0f,
       py::arg("vf_blend") = 0.0f,
       py::arg("risk_deferral") = true);  // 2026-07-28 (item 10): Q-guarded risk-sequencing defer (macro_mcts only)

    // simulate_game_logged: returns result + features at turn boundaries + policy decisions
    m.def("simulate_game_logged", [](const bb::TeamRoster& home, const bb::TeamRoster& away,
                                      const std::string& homeAI, const std::string& awayAI,
                                      uint32_t seed,
                                      const std::string& weightsPath,
                                      float epsilon,
                                      int mctsIterations,
                                      const std::string& policyWeightsPath,
                                      float policyBlend,
                                      float vfBlend,
                                      const std::string& awayWeightsPath,
                                      float dirichletAlpha,
                                      float explorationC,
                                      int nRollouts,
                                      bool leafLookahead,
                                      bool riskDeferral,
                                      const std::string& awayPolicyWeightsPath,
                                      float awayPolicyBlend,
                                      bool dauntlessInOffer) {
        bb::DiceRoller dice(seed);

        // Home VF (training weights)
        std::unique_ptr<bb::ValueFunction> vf;
        if ((homeAI == "learning" || homeAI == "mcts" || homeAI == "macro_mcts") && !weightsPath.empty()) {
            vf = bb::loadValueFunction(weightsPath);
        }

        // Away VF: frozen weights if provided, otherwise same as home
        std::unique_ptr<bb::ValueFunction> awayVf;
        const std::string& awayWPath = awayWeightsPath.empty() ? weightsPath : awayWeightsPath;
        if ((awayAI == "learning" || awayAI == "mcts" || awayAI == "macro_mcts") && !awayWPath.empty()) {
            awayVf = bb::loadValueFunction(awayWPath);
        }

        // Load policy network if provided. A separate away-side net (plus
        // blend) enables a fair policy A/B -- with a single shared net a
        // candidate-policy-vs-champion-policy match was impossible to set up
        // (fable_pipeline_audit_20260730 N1).
        std::unique_ptr<bb::PolicyNetwork> policyNet;
        if (!policyWeightsPath.empty()) {
            policyNet = bb::loadPolicyNetworkFromFile(policyWeightsPath);
        }
        std::unique_ptr<bb::PolicyNetwork> awayPolicyNet;
        if (!awayPolicyWeightsPath.empty()) {
            awayPolicyNet = bb::loadPolicyNetworkFromFile(awayPolicyWeightsPath);
        }

        std::shared_ptr<bb::MCTSPolicy> homeMcts, awayMcts;
        std::shared_ptr<bb::MacroMCTSPolicy> homeMacroMcts, awayMacroMcts;

        auto makePolicy = [&](const std::string& ai,
                              bb::ValueFunction* vfPtr,
                              bb::PolicyNetwork* polPtr,
                              float polBlend,
                              std::shared_ptr<bb::MCTSPolicy>& mctsOut,
                              std::shared_ptr<bb::MacroMCTSPolicy>& macroMctsOut) -> bb::ActionSelector {
            if (ai == "greedy") {
                return [&dice](const bb::GameState& s) { return bb::greedyPolicy(s, dice); };
            } else if (ai == "macro_mcts" && mctsIterations > 0) {
                bb::MCTSConfig cfg;
                cfg.maxIterations = mctsIterations;
                cfg.timeBudgetMs = 0;
                cfg.explorationC = explorationC;
                cfg.dirichletAlpha = dirichletAlpha;
                cfg.dirichletWeight = 0.25f;
                cfg.vfBlend = vfBlend;
                cfg.nRollouts = nRollouts;
                cfg.leafLookahead = leafLookahead;
                cfg.riskDeferral = riskDeferral;
                // 2026-08-14: applies to BOTH sides on purpose -- it is the block offer refusing to see a skill the resolver
                // already honours, so leaving it on one side would compare two
                // different engines rather than two arms.
                cfg.dauntlessInOffer = dauntlessInOffer;
                if (polPtr) {
                    cfg.policy = polPtr;
                    cfg.policyBlend = polBlend;
                }
                macroMctsOut = std::make_shared<bb::MacroMCTSPolicy>(vfPtr, cfg, seed);
                macroMctsOut->setLogDecisions(true, 20);
                return [m = macroMctsOut](const bb::GameState& s) { return (*m)(s); };
            } else if (ai == "mcts" && mctsIterations > 0) {
                bb::MCTSConfig cfg;
                cfg.maxIterations = mctsIterations;
                cfg.timeBudgetMs = 0;
                cfg.maxChildren = 40;
                if (polPtr) {
                    cfg.policy = polPtr;
                    cfg.explorationC = 2.5;
                }
                mctsOut = std::make_shared<bb::MCTSPolicy>(vfPtr, cfg, seed);
                mctsOut->setLogDecisions(true, 20);
                return [mcts = mctsOut](const bb::GameState& s) { return (*mcts)(s); };
            } else if (ai == "learning" && vfPtr) {
                return [&dice, vfPtr, epsilon](const bb::GameState& s) {
                    return bb::learningPolicy(s, dice, *vfPtr, epsilon);
                };
            } else {
                return [&dice](const bb::GameState& s) { return bb::randomPolicy(s, dice); };
            }
        };

        // ⭐ M1/N10 NASAZENO 07.09.2026 (blitz nechava aktivaci otevrenou,
        // BB2016 l. 347-350). Prepinac `blitz_continuation` ZRUSEN spolu
        // s ramenem: chovani je od ted v produkci vzdy, takze korpus sbirany
        // pres tuhle vazbu hraje totez co produkce -- coz je presne to, kvuli
        // cemu je `dauntless_in_offer` defaultne TRUE.
        auto logged = bb::simulateGameLogged(
            home, away,
            makePolicy(homeAI, vf.get(), policyNet.get(), policyBlend,
                       homeMcts, homeMacroMcts),
            makePolicy(awayAI, awayVf.get(),
                       awayPolicyNet ? awayPolicyNet.get() : policyNet.get(),
                       awayPolicyBlend < 0.0f ? policyBlend : awayPolicyBlend,
                       awayMcts, awayMacroMcts),
            dice);

        // Copy policy decisions from MCTS policies
        if (homeMcts) {
            for (auto& d : homeMcts->decisions()) {
                logged.policyDecisions.push_back(d);
            }
        }
        if (awayMcts) {
            for (auto& d : awayMcts->decisions()) {
                logged.policyDecisions.push_back(d);
            }
        }
        // Copy from MacroMCTS policies
        if (homeMacroMcts) {
            for (auto& d : homeMacroMcts->decisions()) {
                logged.policyDecisions.push_back(d);
            }
        }
        if (awayMacroMcts) {
            for (auto& d : awayMacroMcts->decisions()) {
                logged.policyDecisions.push_back(d);
            }
        }

        return logged;
    }, py::arg("home"), py::arg("away"),
       py::arg("home_ai") = "random", py::arg("away_ai") = "random",
       py::arg("seed") = 42,
       py::arg("weights_path") = "",
       py::arg("epsilon") = 0.3f,
       py::arg("mcts_iterations") = 0,
       py::arg("policy_weights_path") = "",
       py::arg("policy_blend") = 0.0f,
       py::arg("vf_blend") = 0.0f,
       py::arg("away_weights_path") = "",
       py::arg("dirichlet_alpha") = 0.3f,
       py::arg("exploration_c") = 0.5f,   // T2: 2.0 over-explored, flat target; 0.5 sharpens. eval path (simulate_game) uses its own 1.0
       py::arg("n_rollouts") = 1,
       py::arg("leaf_lookahead") = false,  // 2026-07-02 experiment: bounded greedy 1-ply leaf look-ahead (macro_mcts only)
       py::arg("risk_deferral") = true,
       py::arg("away_policy_weights_path") = "",
       py::arg("away_policy_blend") = -1.0f,  // -1 = inherit policy_blend  // 2026-07-28 (item 10): Q-guarded risk-sequencing defer (macro_mcts only)
       // staged_pickup / cage_advance zrušeny 02.10.2026 (P126): klec je jedna a vždy zapnutá.
       py::arg("dauntless_in_offer") = true);  // 2026-08-14: price a block at the strength Dauntless would equalise to. BOTH sides. 2026-08-17: default TRUE = production, after the A/B passed (+3.59 pp vs the null arms). Corpora collected through this binding must match what production plays, or we go back to measuring one engine and shipping another.
    // ⛔ `blitz_continuation` ZRUSEN 07.09.2026 -- M1/N10 nasazeno do produkce
    //    (noc 27.->28.08.: +0,0177 +- 0,0069). Neni co prepinat.

    // --- Roster getters ---
    m.def("get_roster", [](const std::string& name) -> const bb::TeamRoster* {
        return bb::getRosterByName(name);
    }, py::return_value_policy::reference);

    // Developed (skilled) roster for a team value; tv >= 1200 returns a TV~1200
    // variant for orc/human/dwarf/skaven, otherwise falls back to the base roster.
    m.def("get_developed_roster", [](const std::string& name, int tv) -> const bb::TeamRoster* {
        return bb::getDevelopedRoster(name, tv);
    }, py::arg("name"), py::arg("tv") = 1000, py::return_value_policy::reference);

    m.def("get_human_roster", &bb::getHumanRoster, py::return_value_policy::reference);
    m.def("get_orc_roster", &bb::getOrcRoster, py::return_value_policy::reference);
    m.def("get_skaven_roster", &bb::getSkavenRoster, py::return_value_policy::reference);
    m.def("get_dwarf_roster", &bb::getDwarfRoster, py::return_value_policy::reference);

    m.attr("NUM_FEATURES") = bb::NUM_FEATURES;
    m.attr("NUM_ACTION_FEATURES") = bb::NUM_ACTION_FEATURES;
}
