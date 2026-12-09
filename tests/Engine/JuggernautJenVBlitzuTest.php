<?php

declare(strict_types=1);

namespace App\Tests\Engine;

use App\DTO\ActionResult;
use App\Engine\ActionResolver;
use App\Engine\FixedDiceRoller;
use App\Enum\ActionType;
use App\Enum\PlayerState;
use App\Enum\SkillName;
use App\Enum\TeamSide;
use PHPUnit\Framework\TestCase;

/**
 * P339 (mutační testy 9. 12. 2026): Juggernaut ruší Fend a Wrestle obránce JEN v blitzu a jen sám.
 *
 * `rules_bb2016.txt` ř. 8191-8193 (Juggernaut): "If this player takes a Blitz Action, then opposing players
 * may not use their Fend, Stand Firm or Wrestle skills against blocks". Obě podmínky zároveň: Juggernaut
 * v obyčejném bloku Fend/Wrestle nezruší a blitz hráče bez Juggernautu také ne.
 * Fend ř. 8113-8118 (útočník nesmí následovat), Wrestle ř. 8670-8677 (oba položeni, bez brnění).
 *
 * Kostka bloku: 1 lebka · 2 Both Down · 3-4 Pushed · 5 Defender Stumbles · 6 Defender Down.
 * Útočník HOME (5,5) → obránce AWAY (6,5), stejná síla ⇒ jedna kostka.
 */
final class JuggernautJenVBlitzuTest extends TestCase
{
    /**
     * @param list<SkillName> $utocnik
     * @param list<SkillName> $obrance
     * @param list<int> $kostky
     * @param bool $soupeZaUtocnikem soupeř na (4,5) — v blitzu AI následuje, jen když na novém poli není víc
     *   zón než na starém (`wantsFollowUp`); bez něj by útočník nenásledoval ani bez Fend. Obránci asistuje ⇒ 2 kostky.
     */
    private function akce(ActionType $typ, array $utocnik, array $obrance, array $kostky, bool $soupeZaUtocnikem = false): ActionResult
    {
        $b = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, skills: $utocnik, id: 1)
            ->addPlayer(TeamSide::AWAY, 6, 5, skills: $obrance, id: 2)
            ->withBallOffPitch();
        if ($soupeZaUtocnikem === true) {
            $b = $b->addPlayer(TeamSide::AWAY, 4, 5, id: 3);
        }
        $s = $b->build();

        return (new ActionResolver(new FixedDiceRoller($kostky)))
            ->resolve($s, $typ, ['playerId' => 1, 'targetId' => 2, 'followUp' => true]);
    }

    public function testFendPlatiProtiJuggernautuVObycejnemBloku(): void
    {
        $r = $this->akce(ActionType::BLOCK, [SkillName::Juggernaut], [SkillName::Fend], [3]);   // Pushed

        self::assertSame(7, $r->getNewState()->requirePlayer(2)->requirePosition()->getX(), 'fixtura: obránce odtlačen');
        self::assertSame(5, $r->getNewState()->requirePlayer(1)->requirePosition()->getX(), 'Fend: útočník nenásleduje');
    }

    public function testFixturaBezFendUtocnikVBlitzuNasleduje(): void
    {
        $r = $this->akce(ActionType::BLITZ, [], [], [3, 3], soupeZaUtocnikem: true);   // asistence obránci ⇒ 2 kostky, obě Pushed

        self::assertSame(6, $r->getNewState()->requirePlayer(1)->requirePosition()->getX());
    }

    public function testFendPlatiVBlitzuHraceBezJuggernautu(): void
    {
        $r = $this->akce(ActionType::BLITZ, [], [SkillName::Fend], [3, 3], soupeZaUtocnikem: true);   // asistence obránci ⇒ 2 kostky, obě Pushed

        self::assertSame(7, $r->getNewState()->requirePlayer(2)->requirePosition()->getX(), 'fixtura: obránce odtlačen');
        self::assertSame(5, $r->getNewState()->requirePlayer(1)->requirePosition()->getX(), 'Fend: útočník nenásleduje');
    }

    public function testWrestlePlatiProtiJuggernautuVObycejnemBloku(): void
    {
        // Both Down; útočník s Blockem by stál ⇒ AI obránce Wrestle použije: oba položeni, bez brnění, bez turnoveru
        $r = $this->akce(ActionType::BLOCK, [SkillName::Juggernaut, SkillName::Block], [SkillName::Wrestle], [2, 1, 1]);
        $s = $r->getNewState();

        self::assertSame(PlayerState::PRONE, $s->requirePlayer(1)->getState(), 'Wrestle položí i útočníka');
        self::assertSame(PlayerState::PRONE, $s->requirePlayer(2)->getState());
        self::assertFalse($r->isTurnover(), 'Wrestle bez míče turnover nedělá (ř. 8676-8677)');
    }

    public function testWrestlePlatiVBlitzuHraceBezJuggernautu(): void
    {
        $r = $this->akce(ActionType::BLITZ, [SkillName::Block], [SkillName::Wrestle], [2, 1, 1]);
        $s = $r->getNewState();

        self::assertSame(PlayerState::PRONE, $s->requirePlayer(1)->getState(), 'Wrestle položí i útočníka');
        self::assertSame(PlayerState::PRONE, $s->requirePlayer(2)->getState());
        self::assertFalse($r->isTurnover());
    }
}
