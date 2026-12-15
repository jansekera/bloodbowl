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
use App\ValueObject\Position;
use PHPUnit\Framework\TestCase;

/**
 * Dodge proti Defender Stumbles jako volba obránce (uživatel 14. 12. 2026 „bb nachystej všech 5 bodů … jako
 * volitelné“; parita s C++ `CoachQuestion::USE_DODGE`). Ř. 8090-8092: „the Dodge skill, IF USED, affects the results
 * rolled on the Block dice“. Dřív se použil vždy. Útočník AI (domácí, ST 3) blokuje obránce s Dodge (hosté); kostka
 * 5 = Defender Stumbles; brnění 1+1 drží.
 */
final class DodgeBlokKoucTest extends TestCase
{
    private static function stav(bool $tackle = false): GameState
    {
        return (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 7, skills: $tackle ? [SkillName::Tackle] : [], id: 1)
            ->addPlayer(TeamSide::AWAY, 6, 7, skills: [SkillName::Dodge], id: 2)
            ->withBallOffPitch()
            ->build();
    }

    /** @param list<TeamSide> $lide */
    private static function resolver(array $lide): ActionResolver
    {
        $r = new ActionResolver(new FixedDiceRoller([5, 1, 1, 1, 1]));
        $r->setHumanSides($lide);

        return $r;
    }

    /** @param list<TeamSide> $lide */
    private static function blok(GameState $s, array $lide = []): ActionResult
    {
        return self::resolver($lide)->resolve($s, ActionType::BLOCK, ['playerId' => 1, 'targetId' => 2]);
    }

    public function testAiDodgePouzije(): void
    {
        self::assertSame(PlayerState::STANDING, self::blok(self::stav())->getNewState()->requirePlayer(2)->getState());
    }

    /** Kouč obránce dostane otázku; „ne“ ⇒ sražen, „ano“ ⇒ jen odtlačen. Přes uložený stav (web). */
    public function testKoucVoli(): void
    {
        $q = self::blok(self::stav(), [TeamSide::AWAY])->getNewState();
        $otazka = $q->getPendingVolba();
        self::assertNotNull($otazka);
        self::assertSame('dodge_blok', $otazka->getDruh());
        self::assertSame(['playerId' => 2], $otazka->getSuggested());

        $ne = self::resolver([TeamSide::AWAY])->resolve(GameState::fromArray($q->toArray()), ActionType::RESOLVE_VOLBA, ['use' => false]);
        self::assertSame(PlayerState::PRONE, $ne->getNewState()->requirePlayer(2)->getState());

        $ano = self::resolver([TeamSide::AWAY])->resolve($q, ActionType::RESOLVE_VOLBA, ['use' => true, 'playerId' => 2]);
        self::assertSame(PlayerState::STANDING, $ano->getNewState()->requirePlayer(2)->getState());
    }

    /** Tackle útočníka Dodge ruší (ř. 8566-8571) ⇒ kouče se neptá, obránce sražen. */
    public function testProtiTackleSeNepta(): void
    {
        $s = self::blok(self::stav(tackle: true), [TeamSide::AWAY])->getNewState();

        self::assertNull($s->getPendingVolba());
        self::assertSame(PlayerState::PRONE, $s->requirePlayer(2)->getState());
    }

    /**
     * P377 (uživatel 15. 12. 2026: „AI may opt to not use for preventing surf“): útočník (10,2) tlačí hosta s Dodge
     * z (10,1) na řadu 0; domácí id 3 na (14,5) ještě nehrál a blitz je volný ⇒ dojde ⇒ AI Dodge nepoužije (leží).
     *
     * @param list<SkillName> $obrance
     * @param list<SkillName> $utocnik
     */
    private static function naKraji(array $obrance = [SkillName::Dodge], array $utocnik = [], bool $treti = true): GameStateBuilder
    {
        $b = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 10, 2, skills: $utocnik, id: 1)
            ->addPlayer(TeamSide::AWAY, 10, 1, skills: $obrance, id: 2);
        if ($treti === true) {
            $b->addPlayer(TeamSide::HOME, 14, 5, id: 3);
        }

        return $b;
    }

    private static function stavPo(GameState $s): PlayerState
    {
        return self::blok($s)->getNewState()->requirePlayer(2)->getState();
    }

    public function testAiNaKrajiVDosahuDodgeNepouzije(): void
    {
        $r = self::blok(self::naKraji()->withBallOffPitch()->build())->getNewState();

        self::assertSame(PlayerState::PRONE, $r->requirePlayer(2)->getState());
        self::assertSame(0, $r->requirePlayer(2)->requirePosition()->getY());
    }

    public function testAiDodgePouzijeKdyzUzNikdoNeudeři(): void
    {
        $s = self::naKraji()->withBallOffPitch()->build();
        $blitzPryc = $s->withTeamState(TeamSide::HOME, $s->getTeamState(TeamSide::HOME)->withBlitzUsed());
        self::assertSame(PlayerState::STANDING, self::stavPo($blitzPryc), 'id 3 daleko, blitz pryč');
        $odehral = $s->withPlayer($s->requirePlayer(3)->withHasActed(true));
        self::assertSame(PlayerState::STANDING, self::stavPo($odehral), 'id 3 už hrál');
        self::assertSame(PlayerState::STANDING, self::stavPo(self::naKraji()->withBallCarried(2)->build()), 'nosič');
        self::assertSame(PlayerState::STANDING, self::stavPo(self::naKraji([SkillName::Dodge, SkillName::StandFirm])->withBallOffPitch()->build()), 'Stand Firm');
    }

    /** Frenzy útočník bez dalších soupeřů: po povinném follow-upu druhá rána z kraje do davu ⇒ Dodge ne. */
    public function testFrenzyNasleduje(): void
    {
        self::assertSame(PlayerState::PRONE, self::stavPo(self::naKraji(utocnik: [SkillName::Frenzy], treti: false)->withBallOffPitch()->build()));
    }

    /**
     * Rána z úhlopříčky od lajny posune podél lajny (volné pole na hřišti má přednost, ř. 639, 650-651) ⇒ do davu nejde
     * a Dodge se použije. Ork id 5, který ještě nehrál, stojí na (12,1); blitz už je pryč. (Situace 15. 12.: první verze
     * pravidla brala každé krajní pole s orkem vedle za hrozbu.)
     */
    public function testRanaZUhloprickyDoDavuNeposle(): void
    {
        $s = self::naKraji(treti: false)->addPlayer(TeamSide::HOME, 12, 1, id: 5)->withBallOffPitch()->build();
        $s = $s->withTeamState(TeamSide::HOME, $s->getTeamState(TeamSide::HOME)->withBlitzUsed());
        $po = self::blok($s)->getNewState()->requirePlayer(2);

        self::assertSame(PlayerState::STANDING, $po->getState());
        self::assertEquals(new Position(11, 0), $po->requirePosition(), 'dopad vedle orka 5 (úhlopříčka)');
    }

    /** Úniková pole podél lajny obsazená (orkové, kteří už hráli) ⇒ rána z úhlopříčky pošle do davu ⇒ Dodge ne. */
    public function testObsazenaUnikovaPoleDodgeNe(): void
    {
        // dopad (10,0) — jediné volné pole odtlačení; ork 5 (nehrál) na (11,1) ⇒ z úhlopříčky (9,-1), (10,-1) mimo, (9,0) obsazené
        $s = self::naKraji(treti: false)
            ->addPlayer(TeamSide::HOME, 11, 1, id: 5)
            ->addPlayer(TeamSide::HOME, 9, 0, id: 6)
            ->addPlayer(TeamSide::HOME, 11, 0, id: 7)
            ->withBallOffPitch()->build();
        $s = $s->withTeamState(TeamSide::HOME, $s->getTeamState(TeamSide::HOME)->withBlitzUsed());
        foreach ([6, 7] as $id) {
            $s = $s->withPlayer($s->requirePlayer($id)->withHasActed(true));
        }

        self::assertSame(PlayerState::PRONE, self::stavPo($s));
    }
}
