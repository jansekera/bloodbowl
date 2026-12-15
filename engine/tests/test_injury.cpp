#include <gtest/gtest.h>
#include "test_support.h"
#include <algorithm>
#include "bb/injury.h"
#include "bb/helpers.h"

using namespace bb;
using bb::test::placePlayer;

TEST(Injury, ArmourNotBroken) {
    GameState gs;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    gs.getPlayer(1).state = PlayerState::PRONE;
    // AV8: need > 8 to break. Roll 3+4=7, not broken
    FixedDiceRoller dice({3, 4});
    InjuryContext ctx;
    bool broken = resolveArmourAndInjury(gs, 1, dice, ctx, nullptr);
    EXPECT_FALSE(broken);
    EXPECT_EQ(gs.getPlayer(1).state, PlayerState::PRONE); // unchanged
}

TEST(Injury, ArmourBrokenStunned) {
    GameState gs;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    gs.getPlayer(1).state = PlayerState::PRONE;
    // AV8: 5+4=9 > 8, broken. Injury: 2+3=5 ≤ 7 → stunned
    FixedDiceRoller dice({5, 4, 2, 3});
    InjuryContext ctx;
    bool broken = resolveArmourAndInjury(gs, 1, dice, ctx, nullptr);
    EXPECT_TRUE(broken);
    EXPECT_EQ(gs.getPlayer(1).state, PlayerState::STUNNED);
}

TEST(Injury, EventsCarryIndividualDice) {
    // 2026-07-24 (item 3.6): `roll` alone can't tell an unmodified 2d6
    // result apart from a modified one during forensic replay analysis --
    // ARMOR_BREAK/INJURY events now also carry the individual d6 faces.
    GameState gs;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    gs.getPlayer(1).state = PlayerState::PRONE;
    // AV8: 5+4=9 > 8, broken. Injury: 2+3=5 ≤ 7 → stunned
    FixedDiceRoller dice({5, 4, 2, 3});
    InjuryContext ctx;
    std::vector<GameEvent> events;
    bool broken = resolveArmourAndInjury(gs, 1, dice, ctx, &events);
    ASSERT_TRUE(broken);

    auto armorEvt = std::find_if(events.begin(), events.end(), [](const GameEvent& e) {
        return e.type == GameEvent::Type::ARMOR_BREAK;
    });
    ASSERT_NE(armorEvt, events.end());
    EXPECT_EQ(armorEvt->die1, 5);
    EXPECT_EQ(armorEvt->die2, 4);

    auto injuryEvt = std::find_if(events.begin(), events.end(), [](const GameEvent& e) {
        return e.type == GameEvent::Type::INJURY;
    });
    ASSERT_NE(injuryEvt, events.end());
    EXPECT_EQ(injuryEvt->die1, 2);
    EXPECT_EQ(injuryEvt->die2, 3);
}

TEST(Injury, DecayDoesNotAffectTheInjuryRoll) {
    // Rules parity 2026-08-10: Decay fires only AFTER a Casualty result and
    // doubles the CASUALTY roll -- it never modifies the Injury roll itself.
    // We used to roll the injury twice and keep the worse, which made a Decay
    // player markedly easier to remove. With no Casualty table in this
    // single-match engine, a correct Decay is inert here.
    GameState gs;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    gs.getPlayer(1).state = PlayerState::PRONE;
    gs.getPlayer(1).skills.add(SkillName::Decay);
    // Armour: 5+4=9 > 8, broken. Injury: 3+3=6 -> Stunned, and that stands.
    // The trailing 5,4 must NOT be consumed as a second injury roll.
    FixedDiceRoller dice({5, 4, 3, 3, 5, 4});
    InjuryContext ctx;
    std::vector<GameEvent> events;
    bool broken = resolveArmourAndInjury(gs, 1, dice, ctx, &events);
    ASSERT_TRUE(broken);
    EXPECT_EQ(gs.getPlayer(1).state, PlayerState::STUNNED);

    auto injuryEvt = std::find_if(events.begin(), events.end(), [](const GameEvent& e) {
        return e.type == GameEvent::Type::INJURY;
    });
    ASSERT_NE(injuryEvt, events.end());
    EXPECT_EQ(injuryEvt->roll, 6);
    EXPECT_EQ(injuryEvt->die1, 3);
    EXPECT_EQ(injuryEvt->die2, 3);
}

TEST(Injury, ArmourBrokenKO) {
    GameState gs;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    gs.getPlayer(1).state = PlayerState::PRONE;
    // AV8: 5+4=9 > 8. Injury: 4+4=8 → KO
    FixedDiceRoller dice({5, 4, 4, 4});
    InjuryContext ctx;
    bool broken = resolveArmourAndInjury(gs, 1, dice, ctx, nullptr);
    EXPECT_TRUE(broken);
    EXPECT_EQ(gs.getPlayer(1).state, PlayerState::KO);
    EXPECT_EQ(gs.getPlayer(1).position, (Position{-1, -1}));
}

TEST(Injury, ArmourBrokenCasualty) {
    GameState gs;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    gs.getPlayer(1).state = PlayerState::PRONE;
    // AV8: 5+4=9 > 8. Injury: 5+5=10 -> casualty.
    // Casualty table is D68: tens=1 -> Badly Hurt, out for the match.
    FixedDiceRoller dice({5, 4, 5, 5, 1, 1});
    InjuryContext ctx;
    bool broken = resolveArmourAndInjury(gs, 1, dice, ctx, nullptr);
    EXPECT_TRUE(broken);
    EXPECT_EQ(gs.getPlayer(1).state, PlayerState::INJURED);
}

TEST(Injury, ClawBreaksOn8Plus) {
    GameState gs;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME, 6, 3, 3, 9); // AV9
    gs.getPlayer(1).state = PlayerState::PRONE;
    // Without Claw: 4+4=8, not > 9. With Claw: 8 >= 8 → broken
    // Injury: 2+2=4 → stunned
    FixedDiceRoller dice({4, 4, 2, 2});
    InjuryContext ctx;
    ctx.hasClaw = true;
    bool broken = resolveArmourAndInjury(gs, 1, dice, ctx, nullptr);
    EXPECT_TRUE(broken);
}

TEST(Injury, ArmourModifier) {
    GameState gs;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    gs.getPlayer(1).state = PlayerState::PRONE;
    // AV8: 4+4+1=9 > 8. Injury: 2+2=4 → stunned
    FixedDiceRoller dice({4, 4, 2, 2});
    InjuryContext ctx;
    ctx.armourModifier = 1;
    bool broken = resolveArmourAndInjury(gs, 1, dice, ctx, nullptr);
    EXPECT_TRUE(broken);
}

TEST(Injury, ThickSkullTurnsAnEightIntoStunned) {
    // CRP Thick Skull: "treats a roll of 8 on the Injury table, after any
    // modifiers have been applied, as a Stunned result rather than a KO'd
    // result." Deterministic -- no save roll, so no extra die is consumed.
    GameState gs;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    gs.getPlayer(1).state = PlayerState::PRONE;
    gs.getPlayer(1).skills.add(SkillName::ThickSkull);
    // Armour: 5+4=9 > 8, broken. Injury: 4+4=8 -> Stunned.
    FixedDiceRoller dice({5, 4, 4, 4});
    InjuryContext ctx;
    bool broken = resolveArmourAndInjury(gs, 1, dice, ctx, nullptr);
    EXPECT_TRUE(broken);
    EXPECT_EQ(gs.getPlayer(1).state, PlayerState::STUNNED);
}

TEST(Injury, ThickSkullDoesNotSaveANine) {
    // Only an 8 is downgraded; a 9 is still a KO. We used to roll a D6 and
    // save on 4+ for ANY KO result, which rescued nines that should stand.
    GameState gs;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    gs.getPlayer(1).state = PlayerState::PRONE;
    gs.getPlayer(1).skills.add(SkillName::ThickSkull);
    // Armour: 5+4=9. Injury: 4+5=9 -> KO despite Thick Skull.
    FixedDiceRoller dice({5, 4, 4, 5});
    InjuryContext ctx;
    bool broken = resolveArmourAndInjury(gs, 1, dice, ctx, nullptr);
    EXPECT_TRUE(broken);
    EXPECT_EQ(gs.getPlayer(1).state, PlayerState::KO);
}

TEST(Injury, RegenerationSaves) {
    GameState gs;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    gs.getPlayer(1).state = PlayerState::PRONE;
    gs.getPlayer(1).skills.add(SkillName::Regeneration);
    // Armour 5+5=10, injury 5+5=10 -> casualty; D68 6,1 -> DEAD; regen 4 saves.
    // CRP: a successful Regeneration puts the player "in the Reserves box" --
    // available again -- not standing stunned on the pitch as we used to have
    // it. And it saves from DEATH too, not just from a lesser casualty.
    FixedDiceRoller dice({5, 5, 5, 5, 6, 1, 4});
    InjuryContext ctx;
    bool broken = resolveArmourAndInjury(gs, 1, dice, ctx, nullptr);
    EXPECT_TRUE(broken);
    EXPECT_EQ(gs.getPlayer(1).state, PlayerState::OFF_PITCH) << "back in Reserves";
}

// P374 (uživatel 15.12.2026 „1 ano“): Stakes ř. 8504-8508 = jen +1 k brnění při Stab proti týmu Khemri, Necromantic,
// Undead nebo Vampire; o Regeneraci ani o bloku nic. Dřív `ctx.hasStakes` Regeneraci rušil. PHP StakesTest.
#include "bb/block_handler.h"
#include "bb/roster.h"
namespace {
// Domácí 1 (Stab + Stakes) bodne hosta 12 (AV 8, Regeneration); hosté `stakesTarget` = nemrtví.
GameState stakesState(bool undeadTeam, bool stab) {
    GameState gs;
    gs.phase = GamePhase::PLAY;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    placePlayer(gs, 12, {11, 7}, TeamSide::AWAY);
    gs.getPlayer(1).stats.strength = 4;
    if (stab) gs.getPlayer(1).skills.add(SkillName::Stab);
    gs.getPlayer(1).skills.add(SkillName::Stakes);
    gs.getPlayer(12).skills.add(SkillName::Regeneration);
    gs.getTeamState(TeamSide::AWAY).stakesTarget = undeadTeam;
    return gs;
}
}  // namespace

TEST(Injury, StakesAddOneToTheStabArmourRollAgainstUndeadTeams) {
    for (const bool undead : {true, false}) {
        auto gs = stakesState(undead, true);
        FixedDiceRoller dice({4, 4, 1, 1});   // brnění 8: drží, se Stakes 9 prorazí; zranění 2 = omráčen
        BlockParams params{1, 12, false, false};
        resolveBlock(gs, params, dice, nullptr);
        EXPECT_EQ(gs.getPlayer(12).state, undead ? PlayerState::STUNNED : PlayerState::STANDING) << undead;
    }
}

TEST(Injury, StakesDoNotStopRegeneration) {
    // běžný blok (bez Stab): 6,6 Defender Down, brnění 5+4, zranění 6+5 casualty, D68 1,1, Regenerace 4 ⇒ rezervy
    auto gs = stakesState(true, false);
    FixedDiceRoller dice({6, 6, 5, 4, 6, 5, 1, 1, 4});
    BlockParams params{1, 12, false, false};
    resolveBlock(gs, params, dice, nullptr);
    EXPECT_EQ(gs.getPlayer(12).state, PlayerState::OFF_PITCH) << "Regenerace 4+ ⇒ rezervy";
}

TEST(Injury, StakesTargetComesFromTheRosterName) {
    EXPECT_TRUE(isStakesTarget(getUndeadRoster()));
    EXPECT_TRUE(isStakesTarget(getVampireRoster()));
    EXPECT_TRUE(isStakesTarget(getNecromanticRoster()));
    EXPECT_TRUE(isStakesTarget(getKhemriRoster()));
    EXPECT_FALSE(isStakesTarget(getOrcRoster()));
    EXPECT_FALSE(isStakesTarget(getHumanRoster()));
}

TEST(Injury, CrowdSurfHasNoInjuryModifier) {
    // Rules parity 2026-08-10 (user decision): "beaten up only by the crowd
    // and receives one roll on the Injury table. The crowd does not have any
    // injury modifying skills." The +1 we used to add had no basis in the
    // text. 3+3=6 is a Stunned result, so the player only leaves the pitch
    // through the crowd-surf removal below, not through the injury itself.
    GameState gs;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    FixedDiceRoller dice({3, 3});
    std::vector<GameEvent> events;
    resolveCrowdSurf(gs, 1, gs.getPlayer(1).position, dice, &events);
    auto injuryEvt = std::find_if(events.begin(), events.end(), [](const GameEvent& e) {
        return e.type == GameEvent::Type::INJURY && e.roll > 0;
    });
    ASSERT_NE(injuryEvt, events.end());
    EXPECT_EQ(injuryEvt->roll, 6);  // was 7 with the old +1
}

TEST(Injury, CrowdSurf) {
    GameState gs;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    // No modifier (the +1 was ours, not the rules'). Roll 3+3=6 -> Stunned,
    // and CRP sends a Stunned crowd-surf result to the RESERVES box, not to
    // the KO box: "must remain there until a touchdown is scored or the half
    // ends." We used to force a KO, which is harsher -- a KO then needs 4+ to
    // return at all.
    FixedDiceRoller dice({3, 3});
    resolveCrowdSurf(gs, 1, gs.getPlayer(1).position, dice, nullptr);
    EXPECT_EQ(gs.getPlayer(1).state, PlayerState::OFF_PITCH);
    EXPECT_EQ(gs.getPlayer(1).position, (Position{-1, -1}));
}

// T5.23 (9.11.2026, živé od goblinů TV1500): ř. 8534-8536 — Stunty „treats a roll of 7 and 9 on the Injury table
// after any modifiers have been applied as a KO'd and Badly Hurt result respectively“. Dřív +1 ke zranění (test
// 7 + 1 = 8 ⇒ KO přišpendloval tvar, ne pravidlo — KO dává 7 i podle pravidla).
static GameState stuntyProne() {
    GameState gs;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    gs.getPlayer(1).state = PlayerState::PRONE;
    gs.getPlayer(1).skills.add(SkillName::Stunty);
    return gs;
}

TEST(Injury, StuntySevenIsKo) {
    GameState gs = stuntyProne();
    FixedDiceRoller dice({5, 4, 3, 4});              // zbroj 9 > 8; zranění 7 ⇒ KO
    InjuryContext ctx;
    EXPECT_TRUE(resolveArmourAndInjury(gs, 1, dice, ctx, nullptr));
    EXPECT_EQ(gs.getPlayer(1).state, PlayerState::KO);
}

TEST(Injury, StuntySixIsStunned) {
    // dřív 6 + 1 = 7 ⇒ omráčen taky; hranice omráčení se nemění — kontrola, že 6 zůstává omráčení
    GameState gs = stuntyProne();
    FixedDiceRoller dice({5, 4, 3, 3});
    InjuryContext ctx;
    resolveArmourAndInjury(gs, 1, dice, ctx, nullptr);
    EXPECT_EQ(gs.getPlayer(1).state, PlayerState::STUNNED);
}

TEST(Injury, StuntyNineIsBadlyHurtWithoutTheCasualtyTable) {
    // dřív 9 + 1 = 10 ⇒ hod na tabulku Casualty (1/6 smrt); teď Badly Hurt rovnou — žádná další kostka
    GameState gs = stuntyProne();
    FixedDiceRoller dice({5, 4, 4, 5});
    InjuryContext ctx;
    resolveArmourAndInjury(gs, 1, dice, ctx, nullptr);
    EXPECT_EQ(gs.getPlayer(1).state, PlayerState::INJURED);
    EXPECT_EQ(dice.remaining(), 0u);
}

TEST(Injury, StuntyEightIsKoAndThickSkullStillSavesIt) {
    GameState gs = stuntyProne();
    FixedDiceRoller dice({5, 4, 4, 4});              // zranění 8 ⇒ KO (dřív 9 ⇒ KO taky)
    InjuryContext ctx;
    resolveArmourAndInjury(gs, 1, dice, ctx, nullptr);
    EXPECT_EQ(gs.getPlayer(1).state, PlayerState::KO);
    GameState ts = stuntyProne();
    ts.getPlayer(1).skills.add(SkillName::ThickSkull);
    FixedDiceRoller d2({5, 4, 4, 4});                // Thick Skull: 8 ⇒ omráčen (dřív 8 + 1 = 9 ⇒ KO)
    resolveArmourAndInjury(ts, 1, d2, ctx, nullptr);
    EXPECT_EQ(ts.getPlayer(1).state, PlayerState::STUNNED);
}


// --- Casualty table (package G, 2026-08-10) ---------------------------

TEST(Injury, CasualtyTableCanKill) {
    // Until the table existed a 10+ was flatly INJURED, so DEAD/game read
    // 0.00 across 3200 games. D68 with tens=6 is the fatal band, 8 of 48.
    GameState gs;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    gs.getPlayer(1).state = PlayerState::PRONE;
    FixedDiceRoller dice({5, 5, 5, 5, 6, 3});   // armour, injury 10, D68 63
    InjuryContext ctx;
    resolveArmourAndInjury(gs, 1, dice, ctx, nullptr);
    EXPECT_EQ(gs.getPlayer(1).state, PlayerState::DEAD);
}

TEST(Injury, ApothecaryPicksTheMilderOfTwoCasualties) {
    // CRP: the opponent rolls again and you choose which result to apply;
    // if the outcome is only Badly Hurt the player goes to Reserves -- back
    // into this match. That is the whole reason a single-match engine needs
    // the casualty table at all.
    GameState gs;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    gs.getPlayer(1).state = PlayerState::PRONE;
    gs.getPlayer(1).positionName = "Blitzer";     // not a lineman: worth saving
    gs.getTeamState(TeamSide::HOME).hasApothecary = true;
    // armour, injury 10, first D68 = 6,1 (DEAD), apothecary D68 = 1,1 (BH)
    FixedDiceRoller dice({5, 5, 5, 5, 6, 1, 1, 1});
    InjuryContext ctx;
    resolveArmourAndInjury(gs, 1, dice, ctx, nullptr);
    EXPECT_EQ(gs.getPlayer(1).state, PlayerState::OFF_PITCH);
    EXPECT_TRUE(gs.getTeamState(TeamSide::HOME).apothecaryUsed);
}

// Rewritten 2026-08-11. The old rule asked whether the position was called
// "Lineman", which is a label rather than a property -- and it silently did
// nothing for the dwarves, whose roster has no such name, so every Longbeard
// counted as irreplaceable. The generic question is whether an identical
// team-mate is already sitting in Reserves: if one is, a once-per-match asset
// buys nothing.
TEST(Injury, ApothecaryIsNotSpentWhenTheBenchCanReplaceHim) {
    GameState gs;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    gs.getPlayer(1).state = PlayerState::PRONE;
    gs.getPlayer(1).positionName = "Longbeard";
    // An identical team-mate waiting in Reserves.
    placePlayer(gs, 2, {11, 7}, TeamSide::HOME);
    gs.getPlayer(2).state = PlayerState::OFF_PITCH;
    gs.getPlayer(2).positionName = "Longbeard";
    gs.getTeamState(TeamSide::HOME).hasApothecary = true;
    FixedDiceRoller dice({5, 5, 5, 5, 6, 1});    // DEAD, no apothecary reroll
    InjuryContext ctx;
    resolveArmourAndInjury(gs, 1, dice, ctx, nullptr);
    EXPECT_EQ(gs.getPlayer(1).state, PlayerState::DEAD);
    EXPECT_FALSE(gs.getTeamState(TeamSide::HOME).apothecaryUsed)
        << "an identical body is on the bench -- keep it for someone scarce";
}

// The converse, which the name test could never express: the same cheap
// position IS worth saving once the bench has run out of him.
TEST(Injury, ApothecaryIsSpentWhenNobodyCanReplaceHim) {
    GameState gs;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    gs.getPlayer(1).state = PlayerState::PRONE;
    gs.getPlayer(1).positionName = "Longbeard";
    // A team-mate of a different type on the bench does not replace him.
    placePlayer(gs, 2, {11, 7}, TeamSide::HOME);
    gs.getPlayer(2).state = PlayerState::OFF_PITCH;
    gs.getPlayer(2).positionName = "Runner +Block";
    gs.getTeamState(TeamSide::HOME).hasApothecary = true;
    // armour, injury 10, casualty D68 = 6,1 -> DEAD, then the apothecary
    // re-roll 1,1 -> Badly Hurt, which returns him to Reserves.
    FixedDiceRoller dice({5, 5, 5, 5, 6, 1, 1, 1});
    InjuryContext ctx;
    resolveArmourAndInjury(gs, 1, dice, ctx, nullptr);
    EXPECT_TRUE(gs.getTeamState(TeamSide::HOME).apothecaryUsed)
        << "nobody on the bench can take his place";
    EXPECT_EQ(gs.getPlayer(1).state, PlayerState::OFF_PITCH)
        << "patched up to Badly Hurt goes back to Reserves";
}

TEST(Injury, ApothecaryIsHeldOnTheWeakMiddleBand) {
    // Spending on "miss next game" buys only a coin flip on the re-roll,
    // for a once-per-match asset. Badly Hurt (a certain return) and Dead
    // (the only irreversible result) are the cases worth it; the middle is
    // not. Placeholder policy - the real decision is queued.
    GameState gs;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    gs.getPlayer(1).state = PlayerState::PRONE;
    gs.getPlayer(1).positionName = "Blitzer";
    gs.getTeamState(TeamSide::HOME).hasApothecary = true;
    // armour, injury 10, D68 = 4,1 -> Miss next game
    FixedDiceRoller dice({5, 5, 5, 5, 4, 1});
    InjuryContext ctx;
    resolveArmourAndInjury(gs, 1, dice, ctx, nullptr);
    EXPECT_EQ(gs.getPlayer(1).state, PlayerState::INJURED);
    EXPECT_FALSE(gs.getTeamState(TeamSide::HOME).apothecaryUsed) << "kept back";
}

TEST(Injury, ApothecaryOnAnOriginalBadlyHurtIsACertainReturn) {
    // CRP: the Reserves rescue applies "even if it was the original Casualty
    // roll" -- no second roll is needed to earn it. This is the strongest
    // possible use of the apothecary and must not be missed.
    GameState gs;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    gs.getPlayer(1).state = PlayerState::PRONE;
    gs.getPlayer(1).positionName = "Gutter Runner";
    gs.getTeamState(TeamSide::HOME).hasApothecary = true;
    // armour, injury 10, D68 = 1,1 -> Badly Hurt already
    FixedDiceRoller dice({5, 5, 5, 5, 1, 1, 6, 8});
    InjuryContext ctx;
    resolveArmourAndInjury(gs, 1, dice, ctx, nullptr);
    EXPECT_EQ(gs.getPlayer(1).state, PlayerState::OFF_PITCH) << "back in Reserves";
    EXPECT_TRUE(gs.getTeamState(TeamSide::HOME).apothecaryUsed);
}

// ---------------------------------------------------------------------------
// P145 (b), (d) -- 13.10.2026, výpis partie 02.10.:
// (b) lékárník se posílal jako SKILL_USED s `roll` = výsledek zranění, takže se
//     tiskl jako skill s tímtéž číslem („SKILL Block“);
// (d) vytlačení do davu se značilo událostí INJURY s hodem 0 („INJURY hráč N: 0“),
//     nerozlišitelnou od hodu na zranění.
// Obojí má vlastní typ události.
// ---------------------------------------------------------------------------
TEST(Injury, P145ApothecaryHasItsOwnEventNotASkillEvent) {
    GameState gs;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    gs.getPlayer(1).state = PlayerState::PRONE;
    gs.getPlayer(1).positionName = "Blitzer";
    gs.getTeamState(TeamSide::HOME).hasApothecary = true;
    // brnění, zranění 10, první D68 = 6,1 (DEAD), lékárník D68 = 1,1 (BH)
    FixedDiceRoller dice({5, 5, 5, 5, 6, 1, 1, 1});
    InjuryContext ctx;
    std::vector<GameEvent> events;
    resolveArmourAndInjury(gs, 1, dice, ctx, &events);
    int apo = 0;
    for (const auto& e : events) {
        EXPECT_NE(e.type, GameEvent::Type::SKILL_USED) << "lékárník není skill";
        if (e.type != GameEvent::Type::APOTHECARY) continue;
        ++apo;
        EXPECT_EQ(e.playerId, 1);
        EXPECT_EQ(e.roll, static_cast<int>(CasualtyResult::BADLY_HURT)) << "platný výsledek";
        EXPECT_EQ(e.die1, static_cast<int>(CasualtyResult::DEAD) + 1) << "první výsledek + 1";
        EXPECT_EQ(e.die2, static_cast<int>(CasualtyResult::BADLY_HURT) + 1) << "druhý výsledek + 1";
    }
    EXPECT_EQ(apo, 1);
}

TEST(Injury, P145CrowdSurfHasItsOwnEventAndNoZeroInjuryRoll) {
    GameState gs;
    placePlayer(gs, 1, {10, 0}, TeamSide::HOME);
    FixedDiceRoller dice({3, 3});
    std::vector<GameEvent> events;
    resolveCrowdSurf(gs, 1, gs.getPlayer(1).position, dice, &events);
    int surf = 0;
    for (const auto& e : events) {
        if (e.type == GameEvent::Type::INJURY) {
            EXPECT_GT(e.roll, 0) << "INJURY s hodem 0 není hod na zranění";
        }
        if (e.type == GameEvent::Type::CROWD_SURF) {
            ++surf;
            EXPECT_EQ(e.playerId, 1);
            EXPECT_EQ(e.from, (Position{10, 0})) << "pole, ze kterého šel do davu";
        }
    }
    EXPECT_EQ(surf, 1);
}

// ---------------------------------------------------------------------------
// P192 review (1), 13.10.2026 -- pořadí při odchodu ze hřiště. Pravidla ř. 678-681:
// „The dropped ball will bounce one square in a random direction AFTER the player's
// armour and injury rolls (if any) are FULLY RESOLVED.“ Hráč, který jde do KO /
// zranění, je tedy ze hřiště pryč dřív, než se míč odrazí: vrátí-li se míč na jeho
// pole, je PRÁZDNÉ a míč tam zůstane. Dřív se míč pouštěl, dokud tam hráč ještě
// ležel, a odrážel se od něj znovu.
// ---------------------------------------------------------------------------
TEST(Injury, P192BallBouncingBackToTheSquareOfARemovedCarrierRestsThere) {
    GameState gs;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    gs.getPlayer(1).state = PlayerState::PRONE;
    placePlayer(gs, 2, {11, 7}, TeamSide::HOME);
    gs.getPlayer(2).state = PlayerState::PRONE;
    gs.ball = BallState::carried({10, 7}, 1);
    // brnění 6+6, zranění 4+4 = 8 => KO. Odraz D8 = 3 (východ) -> (11,7), leží tam
    // hráč 2 => odraz D8 = 7 (západ) -> (10,7): pole po hráči 1 je prázdné, míč zůstane.
    // (Poslední kostka 1 je pro starou mechaniku: odraz od „ležícího“ hráče 1 na sever.)
    FixedDiceRoller dice({6, 6, 4, 4, 3, 7, 1});
    InjuryContext ctx;
    resolveArmourAndInjury(gs, 1, dice, ctx, nullptr);
    ASSERT_EQ(gs.getPlayer(1).state, PlayerState::KO);
    EXPECT_FALSE(gs.ball.isHeld);
    EXPECT_EQ(gs.ball.position, (Position{10, 7}));
    EXPECT_EQ(dice.remaining(), 1u) << "dva odrazy, třetí už ne";
}

// P192 parita (20.10.2026) — Decay, ř. 8036-8042: „When this player suffers a Casualty result on
// the Injury table, roll twice on the Casualty table and apply both results … A successful
// Regeneration roll will heal both results.“ V zápase rozhoduje smrt: je-li mrtvý kterýkoli
// z obou výsledků, hráč je mrtvý. Dřív se druhý hod na tabulce nehodil (komentář výš z doby,
// kdy engine tabulku Casualty neměl) ⇒ Decay neměl žádný účinek.
TEST(Injury, P192DecayRollsTheCasualtyTableTwiceAndDeathStands) {
    auto vysledek = [](bool decay) {
        GameState gs;
        placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
        gs.getPlayer(1).state = PlayerState::PRONE;
        if (decay) gs.getPlayer(1).skills.add(SkillName::Decay);
        // brnění 5+5 > 8 · zranění 5+5 = 10 ⇒ Casualty · D68: 1,1 = Badly Hurt · 6,1 = Dead
        FixedDiceRoller dice({5, 5, 5, 5, 1, 1, 6, 1});
        InjuryContext ctx;
        resolveArmourAndInjury(gs, 1, dice, ctx, nullptr);
        return gs.getPlayer(1).state;
    };
    EXPECT_EQ(vysledek(true), PlayerState::DEAD) << "druhý hod na tabulce Casualty = smrt";
    EXPECT_EQ(vysledek(false), PlayerState::INJURED) << "pozitivní kontrola: bez Decay jen první hod";
}

// Regenerace léčí oba výsledky (ř. 8041-8042) a hází se i po smrti (ř. 8406-8411: „If the
// player suffers a Casualty result“ — Dead je výsledek tabulky Casualty). Hlídka.
TEST(Injury, P192RegenerationHealsDecaysBothResultsIncludingDeath) {
    GameState gs;
    placePlayer(gs, 1, {10, 7}, TeamSide::HOME);
    gs.getPlayer(1).state = PlayerState::PRONE;
    gs.getPlayer(1).skills.add(SkillName::Decay);
    gs.getPlayer(1).skills.add(SkillName::Regeneration);
    FixedDiceRoller dice({5, 5, 5, 5, 6, 1, 6, 2, 4});   // … dvakrát Dead, Regenerace 4
    InjuryContext ctx;
    resolveArmourAndInjury(gs, 1, dice, ctx, nullptr);
    EXPECT_EQ(gs.getPlayer(1).state, PlayerState::OFF_PITCH);
    EXPECT_EQ(dice.remaining(), 0u);
}

// T5.23 (9.11.2026): ř. 8538-8539 — „Stunties that are armed with a Secret Weapon are not allowed to ignore enemy
// tackle zones“. AG3, cíl se 2 zónami soupeře: Stunty 7−3−1 = 3; se Secret Weapon 3 + 2 = 5. Parita s PHP.
TEST(Injury, StuntyWithASecretWeaponDoesNotIgnoreTackleZonesOnDodge) {
    GameState gs;
    placePlayer(gs, 1, {5, 7}, TeamSide::HOME);
    gs.getPlayer(1).skills.add(SkillName::Stunty);
    placePlayer(gs, 12, {7, 6}, TeamSide::AWAY);
    placePlayer(gs, 13, {7, 8}, TeamSide::AWAY);
    EXPECT_EQ(calculateDodgeTarget(gs, gs.getPlayer(1), {6, 7}, {5, 7}), 3);   // pozitivní kontrola
    gs.getPlayer(1).skills.add(SkillName::SecretWeapon);
    EXPECT_EQ(calculateDodgeTarget(gs, gs.getPlayer(1), {6, 7}, {5, 7}), 5);
}
