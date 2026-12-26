<?php

declare(strict_types=1);

namespace App\Tests\Engine;

use App\DTO\TeamStateDTO;
use App\Engine\ActionResolver;
use App\Engine\BallResolver;
use App\Engine\FixedDiceRoller;
use App\Engine\GameFlowResolver;
use App\Engine\InjuryResolver;
use App\Engine\KickoffResolver;
use App\Engine\ScatterCalculator;
use App\Engine\TacklezoneCalculator;
use App\Enum\ActionType;
use App\Enum\GamePhase;
use App\Enum\PlayerState;
use App\Enum\SkillName;
use App\Enum\TeamSide;
use App\ValueObject\Position;
use PHPUnit\Framework\TestCase;

final class Phase12SkillsTest extends TestCase
{
    // ========== STEP 3: Sneaky Git, Fend, Piling On ==========

    public function testSneakyGitAvoidsEjectionOnDoubles(): void
    {
        // Attacker with SneakyGit fouls, doubles → no ejection
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, skills: [SkillName::SneakyGit], id: 1)
            ->addPronePlayer(TeamSide::AWAY, 6, 5, armour: 8, id: 2)
            ->withBallOffPitch()
            ->build();

        // Die1=3, Die2=3 (doubles), total=3+3+1=7 vs AV8 → not broken
        $dice = new FixedDiceRoller([3, 3]);
        $resolver = new ActionResolver($dice);

        $result = $resolver->resolve($state, ActionType::FOUL, ['playerId' => 1, 'targetId' => 2]);

        self::assertTrue($result->isSuccess());
        $types = array_map(fn($e) => $e->getType(), $result->getEvents());
        // No ejection despite doubles
        self::assertNotContains('ejection', $types);
        // Attacker still on pitch
        self::assertNotNull($result->getNewState()->requirePlayer(1)->getPosition());
    }

    public function testFendPreventsFollowUp(): void
    {
        // Defender with Fend, push result → attacker stays on original square
        // Equal ST (3v3) → 1 die, roll 3 = PUSHED
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, id: 1)
            ->addPlayer(TeamSide::AWAY, 6, 5, skills: [SkillName::Fend], id: 2)
            ->withBallOffPitch()
            ->build();

        $dice = new FixedDiceRoller([3]); // PUSHED
        $resolver = new ActionResolver($dice);

        $result = $resolver->resolve($state, ActionType::BLOCK, ['playerId' => 1, 'targetId' => 2]);

        self::assertTrue($result->isSuccess());
        // Attacker should still be at (5,5) — no follow-up
        $attPos = $result->getNewState()->requirePlayer(1)->requirePosition();
        self::assertEquals(5, $attPos->getX());
        self::assertEquals(5, $attPos->getY());
        // Fend event
        $types = array_map(fn($e) => $e->getType(), $result->getEvents());
        self::assertContains('fend', $types);
    }

    public function testFendAlsoWorksOnKnockdown(): void
    {
        // OPRAVENO 14.10.2026 (P198) -- test dřív tvrdil opak („Fend only works when standing“) a
        // kódoval vadu. Fend ř. 8113-8118: "Opposing players may not follow-up blocks made against
        // this player EVEN IF the Fend player is Knocked Down."
        // Equal ST → 1 die, roll 6 = DEFENDER_DOWN
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, id: 1)
            ->addPlayer(TeamSide::AWAY, 6, 5, skills: [SkillName::Fend], armour: 10, id: 2)
            ->withBallOffPitch()
            ->build();

        // DD roll, armor 2+3=5 vs AV10 → not broken
        $dice = new FixedDiceRoller([6, 2, 3]);
        $resolver = new ActionResolver($dice);

        $result = $resolver->resolve($state, ActionType::BLOCK, ['playerId' => 1, 'targetId' => 2]);

        self::assertTrue($result->isSuccess());
        $attPos = $result->getNewState()->requirePlayer(1)->requirePosition();
        self::assertEquals(5, $attPos->getX(), 'útočník nenásleduje ani sraženého obránce s Fend');
        $types = array_map(fn($e) => $e->getType(), $result->getEvents());
        self::assertContains('fend', $types);
    }

    // P310 (24.11.2026): testy Piling On odsud kódovaly vadu (použit vždy, bez týmového přehozu, Loneru a sousedství,
    //   přehoz celého brnění i zranění) — nahradil je `PilingOnTest` podle ř. 8361-8371.

    public function testDirtyPlayerBonusFoulArmor(): void
    {
        // Dirty Player: +1 to foul armor roll
        // ⛔ UPRAVENO 16.09.2026: pausalni "+1 prone" zrusen (r. 1843-1850).
        //   4+2+1(DP) = 7 vs AV6 → prolomeno; BEZ Dirty Player by 6 vs 6 neprolomilo,
        //   takze test skutecne meri ten skill.
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, skills: [SkillName::DirtyPlayer], id: 1)
            ->addPronePlayer(TeamSide::AWAY, 6, 5, armour: 6, id: 2)
            ->withBallOffPitch()
            ->build();

        // Die1=4, Die2=2 (not doubles), injury: 3+4=7 = stunned
        $dice = new FixedDiceRoller([4, 2, 3, 4]);
        $resolver = new ActionResolver($dice);

        $result = $resolver->resolve($state, ActionType::FOUL, ['playerId' => 1, 'targetId' => 2]);

        self::assertTrue($result->isSuccess());
        // Defender should be injured (armor broken from DP bonus)
        $defState = $result->getNewState()->requirePlayer(2)->getState();
        self::assertContains($defState, [PlayerState::STUNNED, PlayerState::KO, PlayerState::INJURED]);
    }

    // ========== STEP 4: Kick, Kick-Off Return, Leader ==========

    public function testKickHalvesScatterDistance(): void
    {
        // Kicking team (AWAY) has a player with Kick skill
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::AWAY, 15, 7, skills: [SkillName::Kick], id: 1)
            ->addPlayer(TeamSide::HOME, 5, 7, id: 2)
            ->withPhase(GamePhase::SETUP)
            ->withBallOffPitch()
            ->build();

        // D8=1, D6=6 → Kick: ceil(6/2)=3
        // Kickoff table: 4+4=8 (Changing Weather), weather roll: 3+4=7 (Nice)
        // Ball lands on pitch, no player → bounce: D8=1
        $dice = new FixedDiceRoller([1, 6, 4, 4, 3, 4, 1]);
        $tzCalc = new TacklezoneCalculator();
        $scatterCalc = new ScatterCalculator();
        $ballResolver = new BallResolver($dice, $tzCalc, $scatterCalc);
        $kickoffResolver = new KickoffResolver($dice, $scatterCalc, $ballResolver, new InjuryResolver(), new TacklezoneCalculator());

        $result = $kickoffResolver->resolveKickoff($state, new Position(6, 7));

        $types = array_map(fn($e) => $e->getType(), $result['events']);
        self::assertContains('kick_skill', $types);
    }

    public function testKickMinimumOne(): void
    {
        // ⛔ PREPSANO 12.09.2026 (PHP32): tenhle test ZAKOTVOVAL VADU --
        //    tvrdil `ceil(1/2) = 1`. Pravidla r. 8205-8213 rikaji opak:
        //    "halve the number of squares ... ROUNDING ANY FRACTIONS DOWN
        //    (i.e., 1 = 0, 2-3 = 1, 4-5 = 2, 6 = 3)." Hod 1 tedy dava 0.
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::AWAY, 15, 7, skills: [SkillName::Kick], id: 1)
            ->addPlayer(TeamSide::HOME, 5, 7, id: 2)
            ->withPhase(GamePhase::SETUP)
            ->withBallOffPitch()
            ->build();

        // D8=1, D6=1 → Kick: intdiv(1,2) = 0 (r. 8213: "1 = 0")
        // Kickoff table: 4+4=8 (Changing Weather), weather: 3+4 (Nice)
        // Ball bounce: D8=1
        $dice = new FixedDiceRoller([1, 1, 4, 4, 3, 4, 1]);
        $tzCalc = new TacklezoneCalculator();
        $scatterCalc = new ScatterCalculator();
        $ballResolver = new BallResolver($dice, $tzCalc, $scatterCalc);
        $kickoffResolver = new KickoffResolver($dice, $scatterCalc, $ballResolver, new InjuryResolver(), new TacklezoneCalculator());

        $result = $kickoffResolver->resolveKickoff($state, new Position(6, 7));

        $kickEvent = null;
        foreach ($result['events'] as $e) {
            if ($e->getType() === 'kick_skill') {
                $kickEvent = $e;
                break;
            }
        }
        self::assertNotNull($kickEvent);
        self::assertEquals(
            0,
            $kickEvent->getData()['reducedDistance'],
            'r. 8213 rika "1 = 0" -- zaokrouhluje se DOLU',
        );
    }

    public function testKickInWideZoneDoesNotCount(): void
    {
        // ⭐ r. 8207-8210: "The player may not be set up in either wide zone
        //    or on the line of scrimmage." Do 12.09. stacilo byt kdekoli
        //    na hristi a stat -- kopalo se pak presneji, nez pravidla dovoluji.
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::AWAY, 15, 1, skills: [SkillName::Kick], id: 1)  // y=1 => siroky pas
            ->addPlayer(TeamSide::HOME, 5, 7, id: 2)
            ->withPhase(GamePhase::SETUP)
            ->withBallOffPitch()
            ->build();

        $dice = new FixedDiceRoller([1, 1, 4, 4, 3, 4, 1, 1, 1]);
        $scatterCalc = new ScatterCalculator();
        $kickoffResolver = new KickoffResolver(
            $dice,
            $scatterCalc,
            new BallResolver($dice, new TacklezoneCalculator(), $scatterCalc),
            new InjuryResolver(),
            new TacklezoneCalculator(),
        );

        $result = $kickoffResolver->resolveKickoff($state, new Position(6, 7));

        $typy = array_map(static fn($e) => $e->getType(), $result['events']);
        self::assertNotContains(
            'kick_skill',
            $typy,
            'hrac s Kick stal v sirokem pasu, dovednost se pouzit nesmela',
        );
    }

    public function testKickOnLineOfScrimmageDoesNotCount(): void
    {
        // ⭐ Druha polovina teze podminky: lajna. Pro AWAY je to x=13.
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::AWAY, 13, 7, skills: [SkillName::Kick], id: 1)
            ->addPlayer(TeamSide::HOME, 5, 7, id: 2)
            ->withPhase(GamePhase::SETUP)
            ->withBallOffPitch()
            ->build();

        $dice = new FixedDiceRoller([1, 1, 4, 4, 3, 4, 1, 1, 1]);
        $scatterCalc = new ScatterCalculator();
        $kickoffResolver = new KickoffResolver(
            $dice,
            $scatterCalc,
            new BallResolver($dice, new TacklezoneCalculator(), $scatterCalc),
            new InjuryResolver(),
            new TacklezoneCalculator(),
        );

        $result = $kickoffResolver->resolveKickoff($state, new Position(6, 7));

        $typy = array_map(static fn($e) => $e->getType(), $result['events']);
        self::assertNotContains(
            'kick_skill',
            $typy,
            'hrac s Kick stal na lajne, dovednost se pouzit nesmela',
        );
    }

    public function testLeaderPlusOneReroll(): void
    {
        // Team with Leader player gets +1 reroll at half-time
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, skills: [SkillName::Leader], id: 1)
            ->addPlayer(TeamSide::AWAY, 15, 5, id: 2)
            ->withHomeTeam(TeamStateDTO::create(1, 'Home', 'Human', TeamSide::HOME, 3))
            ->withBallOffPitch()
            ->build();

        $dice = new FixedDiceRoller([]);
        $gfr = new GameFlowResolver($dice);

        $result = $gfr->resolveHalfTime($state);

        // Home: 3 běžné + 1 Leader přehoz zvlášť (ř. 8259-8268)
        self::assertEquals(3, $result['state']->getHomeTeam()->getRerolls());
        self::assertEquals(1, $result['state']->getHomeTeam()->getLeaderRerolls());
        // Away should have 2 (no Leader)
        self::assertEquals(2, $result['state']->getAwayTeam()->getRerolls());
    }

    public function testLeaderMaxOneBonus(): void
    {
        // Two Leader players → still only +1 reroll
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, skills: [SkillName::Leader], id: 1)
            ->addPlayer(TeamSide::HOME, 5, 6, skills: [SkillName::Leader], id: 2)
            ->addPlayer(TeamSide::AWAY, 15, 5, id: 3)
            ->withHomeTeam(TeamStateDTO::create(1, 'Home', 'Human', TeamSide::HOME, 3))
            ->withBallOffPitch()
            ->build();

        $dice = new FixedDiceRoller([]);
        $gfr = new GameFlowResolver($dice);

        $result = $gfr->resolveHalfTime($state);

        // Still 1 Leader přehoz, not 2
        self::assertEquals(3, $result['state']->getHomeTeam()->getRerolls());
        self::assertEquals(1, $result['state']->getHomeTeam()->getLeaderRerolls());
    }

    public function testNoKickNormalScatter(): void
    {
        // Without Kick skill, scatter distance is not halved
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::AWAY, 15, 7, id: 1) // no Kick skill
            ->addPlayer(TeamSide::HOME, 5, 7, id: 2)
            ->withPhase(GamePhase::SETUP)
            ->withBallOffPitch()
            ->build();

        // D8=1, D6=6, kickoff table: 4+4=8 (Changing Weather), weather: 3+4
        // Ball bounce: D8=1
        $dice = new FixedDiceRoller([1, 6, 4, 4, 3, 4, 1]);
        $tzCalc = new TacklezoneCalculator();
        $scatterCalc = new ScatterCalculator();
        $ballResolver = new BallResolver($dice, $tzCalc, $scatterCalc);
        $kickoffResolver = new KickoffResolver($dice, $scatterCalc, $ballResolver, new InjuryResolver(), new TacklezoneCalculator());

        $result = $kickoffResolver->resolveKickoff($state, new Position(6, 7));

        $types = array_map(fn($e) => $e->getType(), $result['events']);
        self::assertNotContains('kick_skill', $types);
    }

    // ========== STEP 5: Secret Weapon, Take Root ==========

    public function testSecretWeaponEjectedAfterTouchdown(): void
    {
        // Player with SecretWeapon is ejected during post-touchdown
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, skills: [SkillName::SecretWeapon], id: 1)
            ->addPlayer(TeamSide::HOME, 10, 5, id: 2)
            ->addPlayer(TeamSide::AWAY, 15, 5, id: 3)
            ->withBallOffPitch()
            ->build();

        $dice = new FixedDiceRoller([3]); // + protest Argue the call 3 = nic (P287)
        $gfr = new GameFlowResolver($dice);

        $result = $gfr->resolvePostTouchdown($state, TeamSide::HOME);

        // Secret weapon player should be ejected
        $sw = $result['state']->requirePlayer(1);
        self::assertSame(PlayerState::EJECTED, $sw->getState());
        $types = array_map(fn($e) => $e->getType(), $result['events']);
        self::assertContains('secret_weapon', $types);
    }

    public function testSecretWeaponNormalPlay(): void
    {
        // SecretWeapon player can play normally during the drive
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, skills: [SkillName::SecretWeapon], id: 1)
            ->withBallOffPitch()
            ->build();

        // Normal move
        $dice = new FixedDiceRoller([]);
        $resolver = new ActionResolver($dice);

        $result = $resolver->resolve($state, ActionType::MOVE, [
            'playerId' => 1, 'x' => 6, 'y' => 5,
        ]);

        self::assertTrue($result->isSuccess());
        self::assertSame(PlayerState::STANDING, $result->getNewState()->requirePlayer(1)->getState());
    }

    public function testTakeRootFailCantMove(): void
    {
        // TakeRoot player rolls 1 on move → can't move
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, skills: [SkillName::TakeRoot], id: 1)
            ->withBallOffPitch()
            ->build();

        $dice = new FixedDiceRoller([1]); // Take Root roll = 1 → rooted
        $resolver = new ActionResolver($dice);

        $result = $resolver->resolve($state, ActionType::MOVE, [
            'playerId' => 1, 'x' => 6, 'y' => 5,
        ]);

        // Action blocked (success, not turnover — like big guy fails)
        self::assertTrue($result->isSuccess());
        $types = array_map(fn($e) => $e->getType(), $result->getEvents());
        self::assertContains('take_root', $types);
        // Player didn't move
        $pos = $result->getNewState()->requirePlayer(1)->requirePosition();
        self::assertEquals(5, $pos->getX());
    }

    // ⛔ PREPSANO 11.09.2026 (PHP15d). Puvodne se jmenoval
    //    `testTakeRootDoesNotAffectBlock` a tvrdil `assertNotContains
    //    ('take_root')`, tedy ze se u bloku NEHAZI VUBEC -- zakotvoval tim
    //    vadu. `rules_bb2016.txt` r. 8573: „**Immediately after declaring an
    //    Action** with this player, roll a D6." Tedy i u bloku.
    //    Co u bloku PLATI je r. 8581-8582: „The player **may block adjacent
    //    players** without following-up as part of a Block Action" -- tedy
    //    zakorenení bloku nebrani. To uz je jina vec nez „nehazi se".
    public function testTakeRootRollsOnBlockButRootingDoesNotStopIt(): void
    {
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, skills: [SkillName::TakeRoot], id: 1)
            ->addPlayer(TeamSide::AWAY, 6, 5, armour: 10, id: 2)
            ->withBallOffPitch()
            ->build();

        // Take Root: 1 = zakoreni. Pak block: 3 = PUSHED.
        $dice = new FixedDiceRoller([1, 3]);
        $resolver = new ActionResolver($dice);

        $result = $resolver->resolve($state, ActionType::BLOCK, ['playerId' => 1, 'targetId' => 2]);

        self::assertTrue($result->isSuccess());
        $types = array_map(fn($e) => $e->getType(), $result->getEvents());
        self::assertContains('take_root', $types, 'hod se hazi i u bloku (r. 8573)');
        self::assertContains('block', $types, 'zakorenení bloku nebrani (r. 8581-8582)');
        self::assertTrue(
            $result->getNewState()->requirePlayer(1)->isRooted(),
            'zakorenení ma pretrvat (r. 8575-8576)',
        );
    }

    public function testTakeRootPassedOnBlockLeavesThePlayerFree(): void
    {
        // ⭐ Druha pulka paru: na 2+ se nezakoreni.
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, skills: [SkillName::TakeRoot], id: 1)
            ->addPlayer(TeamSide::AWAY, 6, 5, armour: 10, id: 2)
            ->withBallOffPitch()
            ->build();

        $dice = new FixedDiceRoller([2, 3]);
        $resolver = new ActionResolver($dice);

        $result = $resolver->resolve($state, ActionType::BLOCK, ['playerId' => 1, 'targetId' => 2]);

        self::assertTrue($result->isSuccess());
        self::assertFalse(
            $result->getNewState()->requirePlayer(1)->isRooted(),
            'dvojka zakorenit NESMI (r. 8574)',
        );
    }

    // ========== STEP 6: Hail Mary Pass, Dump-Off ==========

    public function testHailMaryPassAlwaysInaccurate(): void
    {
        // HMP: distance > 13, always inaccurate, scatter 3x, no interception
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 1, 5, agility: 3, skills: [SkillName::HailMaryPass], id: 1)
            ->addPlayer(TeamSide::HOME, 20, 5, agility: 3, id: 2)
            ->withBallCarried(1)
            ->build();

        // Not fumble roll: 4, scatter D8x3: 1,1,1, then ball bounces D8: 3
        $dice = new FixedDiceRoller([4, 1, 1, 1, 3]);
        $resolver = new ActionResolver($dice);

        $result = $resolver->resolve($state, ActionType::PASS, [
            'playerId' => 1,
            'targetX' => 20,
            'targetY' => 5,
        ]);

        $types = array_map(fn($e) => $e->getType(), $result->getEvents());
        self::assertContains('hail_mary_pass', $types);
    }

    public function testHailMaryPassNoInterception(): void
    {
        // HMP: enemy in path is NOT checked for interception
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 1, 5, agility: 3, skills: [SkillName::HailMaryPass], id: 1)
            ->addPlayer(TeamSide::HOME, 20, 5, agility: 3, id: 2)
            ->addPlayer(TeamSide::AWAY, 10, 5, agility: 4, id: 3) // would intercept normally
            ->withBallCarried(1)
            ->build();

        // Not fumble: 4, scatter D8x3: 1,1,1, bounce D8: 3
        $dice = new FixedDiceRoller([4, 1, 1, 1, 3]);
        $resolver = new ActionResolver($dice);

        $result = $resolver->resolve($state, ActionType::PASS, [
            'playerId' => 1,
            'targetX' => 20,
            'targetY' => 5,
        ]);

        $types = array_map(fn($e) => $e->getType(), $result->getEvents());
        self::assertNotContains('interception', $types);
    }

    public function testHailMaryPassFumbleOnOne(): void
    {
        // HMP fumbles on natural 1
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 1, 5, agility: 3, skills: [SkillName::HailMaryPass], id: 1)
            ->addPlayer(TeamSide::HOME, 20, 5, agility: 3, id: 2)
            ->withBallCarried(1)
            ->build();

        // Roll 1 = fumble, bounce D8: 3
        $dice = new FixedDiceRoller([1, 3]);
        $resolver = new ActionResolver($dice);

        $result = $resolver->resolve($state, ActionType::PASS, [
            'playerId' => 1,
            'targetX' => 20,
            'targetY' => 5,
        ]);

        self::assertTrue($result->isTurnover());
        $types = array_map(fn($e) => $e->getType(), $result->getEvents());
        self::assertContains('hail_mary_pass', $types);
    }

    public function testDumpOffQuickPassBeforeBlock(): void
    {
        // Defender with DumpOff and ball: quick pass before block resolves
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, strength: 4, id: 1)   // P375: 2 kostky — blok riskantnější než Dump-Off ⇒ AI hází // attacker
            ->addPlayer(TeamSide::AWAY, 6, 5, agility: 3, skills: [SkillName::DumpOff], id: 2) // defender with ball
            ->addPlayer(TeamSide::AWAY, 8, 5, agility: 3, id: 3) // dump-off target
            ->withBallCarried(2)
            ->build();

        // Dump-off: accuracy roll 4 (quick pass target 3+), catch roll 4
        // Block: roll 3 = PUSHED
        $dice = new FixedDiceRoller([4, 4, 3, 3]);
        $resolver = new ActionResolver($dice);

        $result = $resolver->resolve($state, ActionType::BLOCK, ['playerId' => 1, 'targetId' => 2]);

        $types = array_map(fn($e) => $e->getType(), $result->getEvents());
        self::assertContains('dump_off', $types);
        // Ball should now be with the dump-off target
        self::assertEquals(3, $result->getNewState()->getBall()->getCarrierId());
    }

    public function testDumpOffFumbleBallBounces(): void
    {
        // Dump-off fumbles → ball bounces, block continues
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, strength: 4, id: 1)   // P375: 2 kostky — blok riskantnější než Dump-Off ⇒ AI hází
            ->addPlayer(TeamSide::AWAY, 6, 5, agility: 3, skills: [SkillName::DumpOff], id: 2)
            ->addPlayer(TeamSide::AWAY, 8, 5, agility: 3, id: 3)
            ->withBallCarried(2)
            ->build();

        // Dump-off: accuracy roll 1 (fumble), bounce D8: 3
        // Block: roll 3 = PUSHED
        $dice = new FixedDiceRoller([1, 3, 3, 3]);
        $resolver = new ActionResolver($dice);

        $result = $resolver->resolve($state, ActionType::BLOCK, ['playerId' => 1, 'targetId' => 2]);

        $types = array_map(fn($e) => $e->getType(), $result->getEvents());
        self::assertContains('dump_off', $types);
        // Ball should NOT be with defender anymore
        self::assertNotEquals(2, $result->getNewState()->getBall()->getCarrierId());
    }

    /**
     * OPRAVENO 9.12.2026 (P339, mutační test) -- test se jmenoval `testDumpOffNotTriggeredIfPassUsed` a hlídal vadu:
     * Dump-Off chtěl, aby tým obránce „ještě nepřihrával“, a ten příznak je z jeho minulého tahu. Ř. 8093-8103:
     * Dump-Off je rychlá přihrávka mimo akci Pass, žádné takové omezení nemá. Kostky jako výš: fumble 1, odraz 3, blok 3.
     */
    public function testDumpOffPlatiIKdyzTymObranceVMinulemTahuPrihraval(): void
    {
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, strength: 4, id: 1)   // P375: 2 kostky — blok riskantnější než Dump-Off ⇒ AI hází
            ->addPlayer(TeamSide::AWAY, 6, 5, agility: 3, skills: [SkillName::DumpOff], id: 2)
            ->addPlayer(TeamSide::AWAY, 8, 5, agility: 3, id: 3)
            ->withBallCarried(2)
            ->withAwayTeam(TeamStateDTO::create(2, 'Away', 'Orc', TeamSide::AWAY, 2)->withPassUsed())
            ->withNoRerolls()->build();

        $result = (new ActionResolver(new FixedDiceRoller([1, 3, 3, 3])))->resolve($state, ActionType::BLOCK, ['playerId' => 1, 'targetId' => 2]);

        $types = array_map(fn($e) => $e->getType(), $result->getEvents());
        self::assertContains('dump_off', $types);
    }
}
