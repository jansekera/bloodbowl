<?php

declare(strict_types=1);

namespace App\Tests\Engine;

use App\Engine\ActionResolver;
use App\Engine\BallResolver;
use App\Engine\FixedDiceRoller;
use App\Engine\InjuryResolver;
use App\Engine\KickoffResolver;
use App\Engine\ScatterCalculator;
use App\Engine\TacklezoneCalculator;
use App\Enum\ActionType;
use App\Enum\PlayerState;
use App\Enum\SkillName;
use App\Enum\TeamSide;
use App\ValueObject\Position;
use PHPUnit\Framework\TestCase;

/**
 * P365 (12. 12. 2026): `rules_bb2016.txt` ř. 7832-7834 „A Ball & Chain player may never use the Diving Tackle, Frenzy,
 * Kick-Off Return, Leap, Pass Block or Shadowing skills“. Dřív se nekontrolovalo nikde (nalezeno při mutačních testech
 * BallAndChainHandler). Jedno místo `MatchPlayerDTO::smiPouzit`; tady každé jeho použití.
 */
final class BallAndChainZakazaneDovednostiTest extends TestCase
{
    public function testSmiPouzit(): void
    {
        $s = (new GameStateBuilder())
            ->addPlayer(TeamSide::AWAY, 5, 5, skills: [SkillName::BallAndChain, SkillName::PassBlock, SkillName::Block, SkillName::Shadowing], id: 1)
            ->addPlayer(TeamSide::AWAY, 7, 5, skills: [SkillName::PassBlock], id: 2)
            ->build();

        self::assertFalse($s->requirePlayer(1)->smiPouzit(SkillName::PassBlock));
        self::assertFalse($s->requirePlayer(1)->smiPouzit(SkillName::Shadowing));
        self::assertTrue($s->requirePlayer(1)->smiPouzit(SkillName::Block), 'jiné dovednosti ano');
        self::assertTrue($s->requirePlayer(2)->smiPouzit(SkillName::PassBlock), 'bez Ball & Chain ano');
        self::assertFalse($s->requirePlayer(2)->smiPouzit(SkillName::Shadowing), 'nemá ji');
    }

    /** Diving Tackle hráče s Ball & Chain nepřidá +2 k úhybu (AG 3: 3+, hod 4 projde) a hráč si nelehne. */
    public function testDivingTackle(): void
    {
        $s = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, agility: 3, id: 1)
            ->addPlayer(TeamSide::AWAY, 6, 5, skills: [SkillName::DivingTackle, SkillName::BallAndChain], id: 2)
            ->withBallOffPitch()
            ->build();

        $r = (new ActionResolver(new FixedDiceRoller([4])))->resolve($s, ActionType::MOVE, ['playerId' => 1, 'x' => 4, 'y' => 5]);

        self::assertFalse($r->isTurnover());
        self::assertSame(PlayerState::STANDING, $r->getNewState()->requirePlayer(2)->getState());
    }

    /** Shadowing hráče s Ball & Chain nenásleduje (úhyb 4, 3+4 = 7 by jinak následoval). */
    public function testShadowing(): void
    {
        $s = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, id: 1)
            ->addPlayer(TeamSide::AWAY, 6, 5, skills: [SkillName::Shadowing, SkillName::BallAndChain], id: 2)
            ->withBallOffPitch()
            ->build();

        $r = (new ActionResolver(new FixedDiceRoller([4, 3, 4])))->resolve($s, ActionType::MOVE, ['playerId' => 1, 'x' => 5, 'y' => 4]);

        self::assertEquals(new Position(6, 5), $r->getNewState()->requirePlayer(2)->requirePosition());
    }

    /** Pass Block hráče s Ball & Chain: nepohne se (bez Ball & Chain by šel do legálního cíle — PassBlockPravidlaTest). */
    public function testPassBlock(): void
    {
        $s = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, agility: 3, id: 1)
            ->addPlayer(TeamSide::HOME, 11, 5, agility: 3, id: 2)
            ->addPlayer(TeamSide::AWAY, 8, 8, skills: [SkillName::PassBlock, SkillName::BallAndChain], id: 10)
            ->withBallCarried(1)
            ->withActiveTeam(TeamSide::HOME)
            ->build();

        $r = (new ActionResolver(new FixedDiceRoller(array_fill(0, 20, 4))))->resolve($s, ActionType::PASS, ['playerId' => 1, 'targetX' => 11, 'targetY' => 5]);

        self::assertEquals(new Position(8, 8), $r->getNewState()->requirePlayer(10)->requirePosition());
    }

    /** Kick-Off Return hráče s Ball & Chain: nepohne se (bez něj ano — KickOffReturnPravidlaTest). */
    public function testKickOffReturn(): void
    {
        $s = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 7, 7, skills: [SkillName::KickOffReturn, SkillName::BallAndChain], id: 1)
            ->addPlayer(TeamSide::AWAY, 20, 7, id: 2)
            ->build();
        $dice = new FixedDiceRoller([3, 1, 1, 3, 3, 3]);
        $scatter = new ScatterCalculator();
        $tz = new TacklezoneCalculator();

        $po = (new KickoffResolver($dice, $scatter, new BallResolver($dice, $tz, $scatter), new InjuryResolver(), $tz))->resolveKickoff($s, new Position(10, 7));

        self::assertEquals(new Position(7, 7), $po['state']->requirePlayer(1)->requirePosition());
    }
    /** Review 12. 12. 2026 (M2): zakořeněný Shadowing nepoužije (ř. 8578-8579 „move out of his current square“). */
    public function testZakorenenyNenasleduje(): void
    {
        $s = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, id: 1)
            ->addPlayer(TeamSide::AWAY, 6, 5, skills: [SkillName::Shadowing], id: 2)
            ->withBallOffPitch()
            ->build();
        $s = $s->withPlayer($s->requirePlayer(2)->withRooted(true));

        $r = (new ActionResolver(new FixedDiceRoller([4, 3, 4])))->resolve($s, ActionType::MOVE, ['playerId' => 1, 'x' => 5, 'y' => 4]);

        self::assertEquals(new Position(6, 5), $r->getNewState()->requirePlayer(2)->requirePosition());
    }
}
