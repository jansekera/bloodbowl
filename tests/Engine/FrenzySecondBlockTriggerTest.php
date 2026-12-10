<?php

declare(strict_types=1);

namespace App\Tests\Engine;

use App\DTO\ActionResult;
use App\DTO\GameState;
use App\Engine\ActionResolver;
use App\Engine\FixedDiceRoller;
use App\Enum\ActionType;
use App\Enum\PlayerState;
use App\Enum\SkillName;
use App\Enum\TeamSide;
use PHPUnit\Framework\TestCase;

/**
 * FRENZY: DRUHÁ RÁNA JEN PO 'PUSHED' / 'DEFENDER STUMBLES' (audit parity 08.10.2026, nález 7).
 *
 * `rules_bb2016.txt` ř. 8138-8141: "If a **'Pushed' or 'Defender Stumbles'** result was
 * chosen, the player must immediately throw a second block against the same opponent so
 * long as they are both still standing and adjacent."
 *
 * Stará mechanika: druhá rána se házela po každém výsledku, po kterém oba stáli a
 * sousedili -- tedy i po Both Down, když mají oba Block a nikdo nepadne.
 *
 * Kostky: první je kostka bloku (stejná síla ⇒ 1 kostka). Další kostky by spotřebovala
 * jen druhá rána: 6 = Defender Down + brnění 1+1 (neprorazí).
 */
final class FrenzySecondBlockTriggerTest extends TestCase
{
    /**
     * @param list<SkillName> $obrance
     * @param list<int> $kostky
     */
    private function blok(array $obrance, array $kostky): ActionResult
    {
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 7, skills: [SkillName::Block, SkillName::Frenzy], id: 1)
            ->addPlayer(TeamSide::AWAY, 6, 7, skills: $obrance, id: 2)
            ->build();

        return (new ActionResolver(new FixedDiceRoller($kostky)))
            ->resolve($state, ActionType::BLOCK, ['playerId' => 1, 'targetId' => 2]);
    }

    /** @return list<string> */
    private function typy(ActionResult $r): array
    {
        return array_map(fn($e) => $e->getType(), $r->getEvents());
    }

    public function testPoBothDownKdyzObaStojiDikyBlockuSeDruhaRanaNehazi(): void
    {
        // 2 = Both Down; oba mají Block ⇒ nikdo nepadne, oba stojí a sousedí.
        $r = $this->blok([SkillName::Block], [2, 6, 1, 1]);

        self::assertNotContains('frenzy', $this->typy($r), 'ř. 8138-8141: jen po Pushed / Defender Stumbles');
        self::assertSame(PlayerState::STANDING, $r->getNewState()->requirePlayer(2)->getState());
        self::assertSame(6, $r->getNewState()->requirePlayer(2)->requirePosition()->getX());
        self::assertCount(1, array_filter($this->typy($r), fn(string $t) => $t === 'block'), 'hozena jediná rána');
    }

    public function testPoPushedSeDruhaRanaHazi(): void
    {
        // Kontrola opačným směrem: 3 = Pushed ⇒ follow-up a druhá rána (6 = Defender Down).
        $r = $this->blok([SkillName::Block], [3, 6, 1, 1]);

        self::assertContains('frenzy', $this->typy($r));
        self::assertSame(PlayerState::PRONE, $r->getNewState()->requirePlayer(2)->getState());
    }

    public function testPoDefenderStumblesKdyObranceUstalDikyDodgeSeDruhaRanaHazi(): void
    {
        // 5 = Defender Stumbles; Dodge z něj dělá odtlačení ⇒ obránce stojí, druhá rána.
        $r = $this->blok([SkillName::Dodge], [5, 6, 1, 1]);

        self::assertContains('frenzy', $this->typy($r));
        self::assertSame(PlayerState::PRONE, $r->getNewState()->requirePlayer(2)->getState());
    }

    public function testPoDefenderStumblesKdyObranceLeziSeDruhaRanaNehazi(): void
    {
        // P339 (mutant `&&` → `||` u „oba stojí“): 5 = Defender Stumbles bez Dodge ⇒ obránce sražen; útočník
        //   (Frenzy následuje) stojí vedle něj, ale ř. 8138-8141 „so long as they are BOTH still standing“. Brnění 1+1;
        //   3 navíc = kostka případné druhé rány (aby ji test chytil asercí, ne došlými kostkami).
        $r = $this->blok([], [5, 1, 1, 3]);

        self::assertSame(PlayerState::PRONE, $r->getNewState()->requirePlayer(2)->getState(), 'fixtura: obránce leží');
        self::assertSame(6, $r->getNewState()->requirePlayer(1)->requirePosition()->getX(), 'fixtura: útočník následoval, sousedí');
        self::assertNotContains('frenzy', $this->typy($r));
        self::assertCount(1, array_filter($this->typy($r), fn(string $t) => $t === 'block'), 'hozena jediná rána');
    }

    // === P339 (9.12.2026): druhá rána v blitzu a nabídka Pro ===

    /**
     * Útočník HOME (5,7) Block + Frenzy, obránce AWAY (6,7); `$pohyb` = zbývající pohyb útočníka.
     *
     * @param list<SkillName> $navic
     */
    private function stav(int $pohyb = 6, array $navic = []): GameState
    {
        $s = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 7, skills: [SkillName::Block, SkillName::Frenzy, ...$navic], id: 1)
            ->addPlayer(TeamSide::AWAY, 6, 7, id: 2)
            ->withBallOffPitch()
            ->withNoRerolls()
            ->build();

        return $s->withPlayer($s->requirePlayer(1)->withMovementRemaining($pohyb));
    }

    /** Každá rána v blitzu stojí pole (P82, C++ `block_handler.cpp`), i druhá rána Frenzy; follow-up je zdarma. */
    public function testDruhaRanaVBlitzuStojiPole(): void
    {
        $r = (new ActionResolver(new FixedDiceRoller([3, 6, 1, 1])))->resolve($this->stav(), ActionType::BLITZ, ['playerId' => 1, 'targetId' => 2]);

        self::assertContains('frenzy', $this->typy($r));
        self::assertSame(4, $r->getNewState()->requirePlayer(1)->getMovementRemaining(), '6 − 1 − 1');
    }

    /** Mimo blitz rána pole nestojí — ani druhá rána Frenzy. */
    public function testDruhaRanaMimoBlitzPoleNestoji(): void
    {
        $r = (new ActionResolver(new FixedDiceRoller([3, 6, 1, 1])))->resolve($this->stav(), ActionType::BLOCK, ['playerId' => 1, 'targetId' => 2]);

        self::assertContains('frenzy', $this->typy($r));
        self::assertSame(6, $r->getNewState()->requirePlayer(1)->getMovementRemaining());
    }

    /**
     * Útočník po jednom GFI (pohyb −1): první rána stojí druhé GFI (hod 6), na druhou ránu už pole nemá ⇒ druhá rána
     * Frenzy se nehodí (ř. 8138-8141 „must … so long as“ — bez pole ji hodit nesmí), bez turnoveru.
     */
    public function testNezaplatitelnaDruhaRanaVBlitzuNeni(): void
    {
        $r = (new ActionResolver(new FixedDiceRoller([6, 3])))->resolve($this->stav(-1), ActionType::BLITZ, ['playerId' => 1, 'targetId' => 2]);

        self::assertFalse($r->isTurnover());
        self::assertNotContains('frenzy', $this->typy($r));
        self::assertCount(1, array_keys($this->typy($r), 'block', true));
    }

    /** Pro „once per turn“ (ř. 8381): použitý v tomto kole se u druhé rány Frenzy nenabízí; nepoužitý ano. */
    public function testDruhaRanaNabidneProJenNepouzity(): void
    {
        foreach ([[false, true], [true, false]] as [$pouzity, $nabidnut]) {
            $s = $this->stav(navic: [SkillName::Pro]);
            $s = $s->withPlayer($s->requirePlayer(1)->withProUsedThisTurn($pouzity));
            $r = new ActionResolver(new FixedDiceRoller([3]));
            $r->setInteractiveBlocks(true);
            $r->setHumanSides([TeamSide::HOME]);
            $hod = $r->resolve($s, ActionType::BLOCK, ['playerId' => 1, 'targetId' => 2])->getNewState();
            $r2 = new ActionResolver(new FixedDiceRoller([4]));
            $r2->setInteractiveBlocks(true);
            $r2->setHumanSides([TeamSide::HOME]);
            $druha = $r2->resolve($hod, ActionType::CHOOSE_BLOCK_DIE, ['faceIndex' => 0])->getNewState()->getPendingBlock();

            self::assertNotNull($druha);
            self::assertTrue($druha->isFrenzy());
            self::assertSame($nabidnut, $druha->isProAvailable(), $pouzity ? 'Pro použitý' : 'Pro nepoužitý');
        }
    }
}
