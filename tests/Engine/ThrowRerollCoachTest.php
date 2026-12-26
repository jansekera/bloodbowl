<?php

declare(strict_types=1);

namespace App\Tests\Engine;

use App\ValueObject\Raw;
use App\DTO\GameState;
use App\DTO\TeamStateDTO;
use App\Engine\ActionResolver;
use App\Engine\FixedDiceRoller;
use App\Enum\ActionType;
use App\Enum\SkillName;
use App\Enum\TeamSide;
use PHPUnit\Framework\TestCase;

/**
 * P292 (uživatel 10.11.2026: „oprav ať se ptá“). Týmový přehoz smí přehodit kterýkoli hod (`rules_bb2016.txt`
 * ř. 929-931) a je to volba kouče; Pro taky (ř. 8381-8387, po neúspěšném hodu Pro smí týmový přehoz jen hod Pro).
 * Kouče-člověka se hra zeptá i u přihrávky, bomby a hodu spoluhráčem; akce se přeruší a po odpovědi přehraje se
 * stejnými kostkami. AI přehazuje sama jako dosud. Parita s C++ coachAskReroll.
 *
 * Přihrávka z (5,5) na (10,5): přesnost 2 = nepřesná (jako DivingCatchKoucTest).
 */
final class ThrowRerollCoachTest extends TestCase
{
    /** @param list<int> $kostky */
    private function resolver(array $kostky): ActionResolver
    {
        $r = new ActionResolver(new FixedDiceRoller($kostky));
        $r->setHumanSides([TeamSide::HOME]);
        $r->setHumanSides([TeamSide::HOME]);

        return $r;
    }

    /** @param list<SkillName> $skills */
    private function prihravka(array $skills = [], bool $divingCatch = false): GameState
    {
        $b = (new GameStateBuilder())->addPlayer(TeamSide::HOME, 5, 5, agility: 3, skills: $skills, id: 1);
        if ($divingCatch === true) {
            $b->addPlayer(TeamSide::HOME, 10, 7, agility: 3, skills: [SkillName::DivingCatch], id: 2);
        }

        return $b->withBallCarried(1)->build();
    }

    public function testNepovedenaPrihravkaSeZeptaKouce(): void
    {
        $r = $this->resolver([2])->resolve($this->prihravka(), ActionType::PASS, ['playerId' => 1, 'targetX' => 10, 'targetY' => 5]);

        $q = $r->getNewState()->getPendingReroll();
        self::assertNotNull($q);
        self::assertSame('pass', $q->getRollType()->value);
        self::assertSame(2, $q->getRoll());
        self::assertTrue($q->isTeamRerollAvailable());
        self::assertFalse($q->isProAvailable());
        self::assertSame(1, $r->getNewState()->getBall()->getCarrierId(), 'stav před přihrávkou');
    }

    public function testOdmitnutiPrehozPrihravkaZustaneNepresnaAPrehozZustane(): void
    {
        $otazka = $this->resolver([2])->resolve($this->prihravka(), ActionType::PASS, ['playerId' => 1, 'targetX' => 10, 'targetY' => 5]);
        $s = $otazka->getNewState();
        // rozptyl 3× D8, pak odraz
        $r = $this->resolver(array_fill(0, 8, 2))->resolve($s, ActionType::RESOLVE_REROLL, ['choice' => 'decline']);

        self::assertNull($r->getNewState()->getPendingReroll());
        self::assertTrue($r->getNewState()->canUseTeamReroll(TeamSide::HOME), 'přehoz nespotřebován');
        // P294 krok 5a: první hod kouč vidí už u otázky, v odpovědi se neopakuje
        $hody = array_values(array_filter([...$otazka->getEvents(), ...$r->getEvents()], static fn($e) => $e->getType() === 'pass'));
        self::assertCount(1, $hody, 'hází se jen jednou');
    }

    /**
     * P294 krok 5b (Playwright): stav s otázkou jde přes DB (`jsonb` přeřadí klíče objektů) ⇒ události, které kouč
     * u otázky viděl, se po odpovědi nesmí v logu objevit znovu.
     */
    public function testUkazanyHodSePoUlozeniDoDbNeopakuje(): void
    {
        $otazka = $this->resolver([2])->resolve($this->prihravka(), ActionType::PASS, ['playerId' => 1, 'targetX' => 10, 'targetY' => 5]);
        $prehazet = static function (mixed $v) use (&$prehazet): mixed {
            if (is_array($v) === false) {
                return $v;
            }
            $v = array_map($prehazet, $v);

            return array_is_list($v) ? $v : array_reverse($v, true);   // jako jsonb: jiné pořadí klíčů
        };
        $s = GameState::fromArray(Raw::toMap($prehazet(json_decode((string) json_encode($otazka->getNewState()->toArray()), true)), 'stav z JSONu'));
        $r = $this->resolver([6, 2, 2, 2])->resolve($s, ActionType::RESOLVE_REROLL, ['choice' => 'team_reroll']);

        $hody = array_values(array_filter($r->getEvents(), static fn($e) => $e->getType() === 'pass'));
        self::assertCount(1, $hody, 'v odpovědi jen nový hod — první kouč viděl u otázky');
    }

    public function testTymovyPrehozPrihravkuPrehodi(): void
    {
        $otazka = $this->resolver([2])->resolve($this->prihravka(), ActionType::PASS, ['playerId' => 1, 'targetX' => 10, 'targetY' => 5]);
        $s = $otazka->getNewState();
        // přehoz 6 = přesná; chytat nikdo nechytá (prázdné pole) ⇒ odraz D8
        $r = $this->resolver([6, 2, 2, 2])->resolve($s, ActionType::RESOLVE_REROLL, ['choice' => 'team_reroll']);

        self::assertFalse($r->getNewState()->canUseTeamReroll(TeamSide::HOME));
        self::assertCount(1, array_filter($otazka->getEvents(), static fn($e) => $e->getType() === 'pass'), 'u otázky kouč vidí nepovedený hod');
        $hody = array_values(array_filter([...$otazka->getEvents(), ...$r->getEvents()], static fn($e) => $e->getType() === 'pass'));
        self::assertCount(2, $hody);
    }

    public function testProNeuspechDruhaOtazkaNaTymovyPrehozHoduPro(): void
    {
        $s = $this->resolver([2])->resolve($this->prihravka([SkillName::Pro]), ActionType::PASS, ['playerId' => 1, 'targetX' => 10, 'targetY' => 5])->getNewState();
        self::assertTrue($s->getPendingReroll()?->isProAvailable());

        // Pro 2 = neprošel ⇒ druhá otázka (ř. 8385-8387)
        $s2 = $this->resolver([2])->resolve($s, ActionType::RESOLVE_REROLL, ['choice' => 'pro'])->getNewState();
        $q = $s2->getPendingReroll();
        self::assertNotNull($q);
        self::assertTrue($q->isProFailed());
        self::assertFalse($q->isProAvailable());

        // týmový přehoz hodu Pro: 5 = prošel, přihrávka 6 = přesná, odraz
        $r = $this->resolver([5, 6, 2, 2, 2])->resolve($s2, ActionType::RESOLVE_REROLL, ['choice' => 'team_reroll']);
        self::assertNull($r->getNewState()->getPendingReroll());
        self::assertFalse($r->getNewState()->canUseTeamReroll(TeamSide::HOME));
    }

    /** Review P294 nález 3: druhá otázka (po nepovedeném hodu Pro) ukazuje stav, kde je Pro už použité. */
    public function testDruhaOtazkaUkazujePouziteProNaStavu(): void
    {
        $s = $this->resolver([2])->resolve($this->prihravka([SkillName::Pro]), ActionType::PASS, ['playerId' => 1, 'targetX' => 10, 'targetY' => 5])->getNewState();
        self::assertFalse($s->requirePlayer(1)->isProUsedThisTurn());
        $s2 = $this->resolver([2])->resolve($s, ActionType::RESOLVE_REROLL, ['choice' => 'pro'])->getNewState();

        self::assertTrue($s2->getPendingReroll()?->isProFailed());
        self::assertTrue($s2->requirePlayer(1)->isProUsedThisTurn(), 'zobrazený stav = okamžik druhé otázky');
    }

    public function testPrehozAPakDivingCatchVJedneAkciDobehne(): void
    {
        // review 10.11. bod 4: dvě různé otázky v jedné akci — odpovědi obou druhů se přehrají spolu
        $s = $this->resolver([2])->resolve($this->prihravka([], true), ActionType::PASS, ['playerId' => 1, 'targetX' => 10, 'targetY' => 5])->getNewState();
        // přehoz 2 = zase nepřesná; rozptyl J, V, Z ⇒ (10,6) vedle hráče 2 s Diving Catch
        $s2 = $this->resolver([2, 5, 3, 7])->resolve($s, ActionType::RESOLVE_REROLL, ['choice' => 'team_reroll'])->getNewState();
        self::assertNotNull($s2->getPendingDivingCatch());
        self::assertNull($s2->getPendingReroll());

        $r = $this->resolver([6])->resolve($s2, ActionType::RESOLVE_DIVING_CATCH, ['use' => true]);
        self::assertNull($r->getNewState()->getPendingReroll(), 'přehoz se znovu neptá');
        self::assertNull($r->getNewState()->getPendingDivingCatch());
        self::assertSame(2, $r->getNewState()->getBall()->getCarrierId());
    }

    public function testFumbleHoduSpoluhracemSeZeptaKouce(): void
    {
        $s = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, strength: 5, skills: [SkillName::ThrowTeamMate], id: 1)
            ->addPlayer(TeamSide::HOME, 6, 5, skills: [SkillName::RightStuff], id: 2)
            ->withBallOffPitch()
            ->build();
        $r = $this->resolver([1])->resolve($s, ActionType::THROW_TEAM_MATE, ['playerId' => 1, 'targetId' => 2, 'targetX' => 8, 'targetY' => 5]);

        self::assertSame('ttm', $r->getNewState()->getPendingReroll()?->getRollType()?->value);
    }

    public function testBezPrehozuSeNepta(): void
    {
        $s = (new GameStateBuilder())
            ->withHomeTeam(TeamStateDTO::create(1, 'Home', 'Human', TeamSide::HOME, 0))
            ->addPlayer(TeamSide::HOME, 5, 5, agility: 3, id: 1)
            ->withBallCarried(1)
            ->build();
        $r = $this->resolver(array_fill(0, 8, 2))->resolve($s, ActionType::PASS, ['playerId' => 1, 'targetX' => 10, 'targetY' => 5]);

        self::assertNull($r->getNewState()->getPendingReroll());
    }
}
