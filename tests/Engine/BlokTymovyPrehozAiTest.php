<?php

declare(strict_types=1);

namespace App\Tests\Engine;

use App\DTO\GameState;
use App\DTO\TeamStateDTO;
use App\Engine\ActionResolver;
use App\Engine\FixedDiceRoller;
use App\Enum\ActionType;
use App\Enum\PlayerState;
use App\Enum\SkillName;
use App\Enum\TeamSide;
use PHPUnit\Framework\TestCase;

/**
 * P328 (uživatel 25.11.2026: „6 ano“) — AI na webu použije týmový přehoz na blok jako C++ `resolveBlock`: špatná kostka
 * (`shouldRerollBlock`) ⇒ Pro, po neúspěšném Pro týmový přehoz hodu Pro (`rules_bb2016.txt` ř. 8385-8387), bez Pro
 * týmový přehoz kostek; na soupeřova nosiče i výsledek, který ho nesrazí ani mu nevezme míč (C++ P249c). Dřív PHP
 * AI týmový přehoz na blok nebralo nikdy. Kostky: 1 lebka · 2 Both Down · 3-4 Pushed · 5 Stumbles · 6 Defender Down.
 * Útočník HOME (5,5) ST4 proti ST3 ⇒ dvě kostky, volí útočník.
 */
final class BlokTymovyPrehozAiTest extends TestCase
{
    /**
     * @param list<SkillName> $utocnik
     * @param list<SkillName> $obrance
     */
    private function stav(array $utocnik = [], bool $obranceNese = false, array $obrance = []): GameState
    {
        $b = (new GameStateBuilder())
            ->withHomeTeam(TeamStateDTO::create(1, 'Home', 'Human', TeamSide::HOME, 3))
            ->addPlayer(TeamSide::HOME, 5, 5, strength: 4, skills: $utocnik, id: 1)
            ->addPlayer(TeamSide::AWAY, 6, 5, skills: $obrance, id: 2);

        return ($obranceNese ? $b->withBallCarried(2) : $b->withBallOffPitch())->build();
    }

    /** @param list<int> $kostky */
    private function blok(GameState $s, array $kostky): GameState
    {
        return (new ActionResolver(new FixedDiceRoller($kostky)))->resolve($s, ActionType::BLOCK, ['playerId' => 1, 'targetId' => 2])->getNewState();
    }

    public function testDvojiLebkaPrehodiTymovymPrehozem(): void
    {
        $s = $this->blok($this->stav(), [1, 1, 6, 6, 1, 1]);   // lebky; přehoz 6,6 = Defender Down; brnění 2

        self::assertSame(2, $s->getTeamState(TeamSide::HOME)->getRerolls(), 'týmový přehoz nevzat (dřív nikdy)');
        self::assertSame(PlayerState::STANDING, $s->requirePlayer(1)->getState());
        self::assertSame(PlayerState::PRONE, $s->requirePlayer(2)->getState());
    }

    /** Pozitivní kontrola: dobrá kostka se nepřehazuje. */
    public function testDobraKostkaBezPrehozu(): void
    {
        $s = $this->blok($this->stav(), [6, 1, 1, 1]);

        self::assertSame(3, $s->getTeamState(TeamSide::HOME)->getRerolls());
        self::assertSame(PlayerState::PRONE, $s->requirePlayer(2)->getState());
    }

    /** Pro 2 neuspěje ⇒ týmový přehoz přehodí HOD PRO (5), ten pustí nové kostky 6,6. */
    public function testPoNeuspesnemProPrehodiHodPro(): void
    {
        $r = (new ActionResolver(new FixedDiceRoller([1, 1, 2, 5, 6, 6, 1, 1])))
            ->resolve($this->stav([SkillName::Pro]), ActionType::BLOCK, ['playerId' => 1, 'targetId' => 2]);
        $s = $r->getNewState();
        $pro = array_values(array_filter($r->getEvents(), fn($e) => $e->getType() === 'pro'));
        self::assertFalse($pro[0]->getData()['proSuccess'], 'Pro 2 neuspěl');
        self::assertCount(2, $pro, 'týmový přehoz přehazuje hod Pro (ř. 8385-8387), ne rovnou kostky');
        self::assertTrue($pro[1]->getData()['proSuccess']);

        self::assertSame(2, $s->getTeamState(TeamSide::HOME)->getRerolls());
        self::assertTrue($s->requirePlayer(1)->isProUsedThisTurn());
        self::assertSame(PlayerState::STANDING, $s->requirePlayer(1)->getState());
        self::assertSame(PlayerState::PRONE, $s->requirePlayer(2)->getState());
    }

    /**
     * Pro 4 uspěje a nové kostky jsou zase lebky ⇒ týmový přehoz už ne (ř. 926: kostka se přehazuje nejvýš jednou;
     * C++ `rerolled`). Útočník padá: brnění 1,1.
     */
    public function testPoUspesnemProUzTymovyPrehozNe(): void
    {
        $r = (new ActionResolver(new FixedDiceRoller([1, 1, 4, 1, 1, 1, 1, 1, 1])))
            ->resolve($this->stav([SkillName::Pro]), ActionType::BLOCK, ['playerId' => 1, 'targetId' => 2]);

        $pro = array_values(array_filter($r->getEvents(), fn($e) => $e->getType() === 'pro'));
        self::assertCount(1, $pro);
        self::assertTrue($pro[0]->getData()['proSuccess']);
        self::assertSame(3, $r->getNewState()->getTeamState(TeamSide::HOME)->getRerolls(), 'po úspěšném Pro týmový přehoz ne');
        self::assertSame(PlayerState::PRONE, $r->getNewState()->requirePlayer(1)->getState());
    }

    /** Pushed na soupeřova nosiče je špatný výsledek (P249c), mimo nosiče ne. */
    public function testPushedNaNosicePrehodi(): void
    {
        $naNosice = $this->blok($this->stav(obranceNese: true), [3, 3, 6, 6, 1, 1, 1, 1, 1, 1]);
        self::assertSame(2, $naNosice->getTeamState(TeamSide::HOME)->getRerolls());
        self::assertSame(PlayerState::PRONE, $naNosice->requirePlayer(2)->getState());

        $mimo = $this->blok($this->stav(), [3, 3, 1, 1, 1, 1]);
        self::assertSame(3, $mimo->getTeamState(TeamSide::HOME)->getRerolls(), 'Pushed mimo nosiče se nepřehazuje');
    }

    /**
     * Na soupeřova nosiče AI přehodí výsledek, který ho nesrazí ani mu nevezme míč (C++ `blockFaceDownsOrStrips`):
     * Stumbles proti Dodge bez Tackle (ř. 8086-8092, 8566), Pushed, Both Down proti Blocku — leda Strip Ball (ř. 8517-8520)
     * (vezme míč i při odtlačení, Sure Hands brání) nebo Wrestle kohokoli (oba leží, míč odskočí). Mimo nosiče jen
     * špatná kostka. Obě kostky stejné ⇒ výsledek je jistý; přehoz 6,6 = Defender Down; zbytek jedničky (brnění,
     * odskok míče).
     *
     * @return iterable<string, array{list<SkillName>, list<SkillName>, list<int>, bool, bool}>
     */
    public static function vysledkyNaNosice(): iterable
    {
        yield 'Stumbles proti Dodge' => [[], [SkillName::Dodge], [5, 5], true, true];
        yield 'Stumbles proti Dodge, útočník Tackle' => [[SkillName::Tackle], [SkillName::Dodge], [5, 5], true, false];
        yield 'Stumbles proti Dodge, útočník Strip Ball' => [[SkillName::StripBall], [SkillName::Dodge], [5, 5], true, false];
        yield 'Stumbles proti Dodge a Sure Hands, útočník Strip Ball' => [[SkillName::StripBall], [SkillName::Dodge, SkillName::SureHands], [5, 5], true, true];
        yield 'Stumbles bez Dodge' => [[], [], [5, 5], true, false];
        yield 'Stumbles proti Dodge mimo nosiče' => [[], [SkillName::Dodge], [5, 5], false, false];
        yield 'Pushed, útočník Strip Ball' => [[SkillName::StripBall], [], [3, 3], true, false];
        yield 'Pushed, útočník Strip Ball proti Sure Hands' => [[SkillName::StripBall], [SkillName::SureHands], [3, 3], true, true];
        yield 'Both Down: Block proti Blocku' => [[SkillName::Block], [SkillName::Block], [2, 2], true, true];
        yield 'Both Down: Block proti Blocku mimo nosiče' => [[SkillName::Block], [SkillName::Block], [2, 2], false, false];
        yield 'Both Down: Block proti obránci bez Blocku' => [[SkillName::Block], [], [2, 2], true, false];
        yield 'Both Down: Block a Wrestle proti Blocku' => [[SkillName::Block, SkillName::Wrestle], [SkillName::Block], [2, 2], true, false];
        yield 'Both Down: Block proti Blocku a Wrestle' => [[SkillName::Block], [SkillName::Block, SkillName::Wrestle], [2, 2], true, false];
        yield 'Both Down bez Blocku útočníka (špatná kostka)' => [[], [], [2, 2], false, true];
        yield 'Defender Down' => [[], [], [6, 6], true, false];
    }

    /**
     * @param list<SkillName> $utocnik
     * @param list<SkillName> $obrance
     * @param list<int> $kostky
     */
    #[\PHPUnit\Framework\Attributes\DataProvider('vysledkyNaNosice')]
    public function testPrehozNaNosice(array $utocnik, array $obrance, array $kostky, bool $obranceNese, bool $prehodi): void
    {
        $dalsi = $prehodi ? [6, 6] : [];
        $s = $this->blok($this->stav($utocnik, $obranceNese, $obrance), [...$kostky, ...$dalsi, ...array_fill(0, 20, 1)]);

        self::assertSame($prehodi ? 2 : 3, $s->getTeamState(TeamSide::HOME)->getRerolls());
    }
}
