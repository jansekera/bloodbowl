<?php

declare(strict_types=1);

namespace App\Tests\Engine;

use App\DTO\ActionResult;
use App\DTO\GameEvent;
use App\DTO\GameState;
use App\DTO\MatchPlayerDTO;
use App\Engine\ActionResolver;
use App\Engine\Animosity;
use App\Engine\FixedDiceRoller;
use App\Enum\ActionType;
use App\Enum\PlayerState;
use App\Enum\SkillName;
use App\Enum\TeamSide;
use App\AI\LearningAICoach;
use App\Roster\Catalog;
use App\ValueObject\Raw;
use PHPUnit\Framework\TestCase;

/**
 * Animosity (rules_bb2016.txt ř. 7796-7811; uživatel 25. 12. 2026 „přidej animosity všude“): „If this player at the end
 * of his Hand-off or Pass Action attempts to hand-off or pass the ball to a team-mate that is not the same race as the
 * Animosity player, roll a D6. On a 2+, the pass/hand-off is carried out as normal. On a 1, the player refuses to try to
 * give the ball to any team-mate except one of his own race. The coach may choose to change the target of the
 * pass/hand-off to another team-mate of the same race as the Animosity player, however no more movement is allowed for
 * the Animosity player, so the current Action may be lost for the turn.“ FAQ ř. 9285-9290: „Players with Animosity
 * never hate Star Players, regardless of their race.“
 * Vektory A1-A11 jsou tytéž jako v C++ engine/tests/test_animosity.cpp: domácí 1 = Skaven s Animosity na (5,7) s míčem,
 * 2 = Goblin, hosté nikde.
 */
final class AnimosityTest extends TestCase
{
    /**
     * P427a (31.12.2026): hod Animosity jde přehodit (Pro, týmový přehoz) ⇒ testy cesty „na 1 míč zůstane /
     * přesměrování“ jsou bez přehozů (`$prehozy` false), testy přehozu je zapnou.
     *
     * @param list<SkillName> $dovednostiHazece
     */
    private static function stav(int $goblinX, int $goblinY, ?string $rasaDvojky = 'Goblin', bool $sAnimosity = true, bool $prehozy = false, array $dovednostiHazece = []): GameStateBuilder
    {
        $b = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 7, skills: array_merge($sAnimosity ? [SkillName::Animosity] : [], $dovednostiHazece), id: 1, raceName: 'Skaven')
            ->addPlayer(TeamSide::HOME, $goblinX, $goblinY, id: 2, raceName: $rasaDvojky)
            ->withBallCarried(1);

        return $prehozy ? $b : $b->withNoRerolls();
    }

    /**
     * @param list<int> $kostky
     * @param list<TeamSide> $lide
     */
    private static function resolver(array $kostky, array $lide = []): ActionResolver
    {
        $r = new ActionResolver(new FixedDiceRoller($kostky));
        $r->setHumanSides($lide);

        return $r;
    }

    private static function prihravka(ActionResolver $r, GameState $s, int $x, int $y): ActionResult
    {
        return $r->resolve($s, ActionType::PASS, ['playerId' => 1, 'targetX' => $x, 'targetY' => $y]);
    }

    private static function predavka(ActionResolver $r, GameState $s, int $komu): ActionResult
    {
        return $r->resolve($s, ActionType::HAND_OFF, ['playerId' => 1, 'targetId' => $komu]);
    }

    /** @return list<GameEvent> */
    private static function animosity(ActionResult $r): array
    {
        return array_values(array_filter($r->getEvents(), static fn(GameEvent $e): bool => $e->getType() === 'animosity'));
    }

    /** A1: přihrávka spoluhráči téže rasy — bez hodu (kostky: přihrávka 4, chycení 5). */
    public function testA1PassToSameRaceNoRoll(): void
    {
        $r = self::prihravka(self::resolver([4, 5]), self::stav(8, 7, 'Skaven')->build(), 8, 7);

        self::assertSame([], self::animosity($r));
        self::assertSame(2, $r->getNewState()->getBall()->getCarrierId());
    }

    /** A2: jiná rasa, hod 2 — přihrávka proběhne (kostky: Animosity 2, přihrávka 4, chycení 5). */
    public function testA2PassToOtherRaceRoll2Proceeds(): void
    {
        $r = self::prihravka(self::resolver([2, 4, 5]), self::stav(8, 7)->build(), 8, 7);

        $a = self::animosity($r);
        self::assertCount(1, $a);
        self::assertTrue($a[0]->getData()['success']);
        self::assertSame(2, $r->getNewState()->getBall()->getCarrierId());
    }

    /** A3: jiná rasa, hod 1, AI — míč zůstane, turnover není, přihrávka týmu spotřebovaná, další kostka se nehází. */
    public function testA3PassRoll1BallStaysNoTurnover(): void
    {
        $r = self::prihravka(self::resolver([1]), self::stav(8, 7)->build(), 8, 7);

        self::assertFalse($r->isTurnover());
        self::assertSame(1, $r->getNewState()->getBall()->getCarrierId());
        self::assertTrue($r->getNewState()->getTeamState(TeamSide::HOME)->isPassUsedThisTurn());
        self::assertTrue($r->getNewState()->requirePlayer(1)->hasActed());
        self::assertNotContains('pass', array_map(static fn(GameEvent $e): string => $e->getType(), $r->getEvents()));
    }

    /** A4: předávka jiné rase, hod 1 — míč zůstane, turnover není, předávka týmu spotřebovaná (ř. 360-362). */
    public function testA4HandOffRoll1BallStaysAndActionIsUsed(): void
    {
        $r = self::predavka(self::resolver([1]), self::stav(6, 7)->build(), 2);

        self::assertFalse($r->isTurnover());
        self::assertSame(1, $r->getNewState()->getBall()->getCarrierId());
        self::assertTrue($r->getNewState()->getTeamState(TeamSide::HOME)->isHandOffUsedThisTurn());
        self::assertTrue($r->getNewState()->requirePlayer(1)->hasActed());
    }

    /** A5: předávka hvězdě — „never hate Star Players“: bez hodu (kostka: chycení 5). */
    public function testA5HandOffToStarNoRoll(): void
    {
        $r = self::predavka(self::resolver([5]), self::stav(6, 7, MatchPlayerDTO::RASA_HVEZDY)->build(), 2);

        self::assertSame([], self::animosity($r));
        self::assertSame(2, $r->getNewState()->getBall()->getCarrierId());
    }

    /** A6: házeč BEZ Animosity dává jiné rase — bez hodu (kostka: chycení 5). */
    public function testA6GiverWithoutSkillNoRoll(): void
    {
        $r = self::predavka(self::resolver([5]), self::stav(6, 7, sAnimosity: false)->build(), 2);

        self::assertSame([], self::animosity($r));
        self::assertSame(2, $r->getNewState()->getBall()->getCarrierId());
    }

    /** A7: hod 1, kouč přesměruje přihrávku na Skavena 3 na (7,9) — bez dalšího hodu (kostky: 1, přihrávka 4, chycení 5). */
    public function testA7CoachRedirectsPass(): void
    {
        $s = self::stav(8, 7)->addPlayer(TeamSide::HOME, 7, 9, id: 3, raceName: 'Skaven')->build();
        $q = self::prihravka(self::resolver([1, 4, 5], [TeamSide::HOME]), $s, 8, 7)->getNewState();
        $otazka = $q->getPendingVolba();
        self::assertNotNull($otazka);
        self::assertSame('animosity', $otazka->getDruh());
        self::assertSame([['playerId' => 3]], $otazka->getOptions());
        self::assertNull($otazka->getSuggested(), 'AI nepřesměruje');
        self::assertTrue($otazka->smiOdmitnout());

        // po odpovědi se akce přehraje se zaznamenanými kostkami (Animosity 1); dál nové: přihrávka 4, chycení 5
        $r = self::resolver([4, 5], [TeamSide::HOME])->resolve(GameState::fromArray($q->toArray()), ActionType::RESOLVE_VOLBA, ['use' => true, 'playerId' => 3]);
        self::assertFalse($r->isTurnover());
        self::assertSame(3, $r->getNewState()->getBall()->getCarrierId());
    }

    /** A8: hod 1, kouč odmítne přesměrovat — míč zůstane. */
    public function testA8CoachDeclinesRedirect(): void
    {
        $s = self::stav(8, 7)->addPlayer(TeamSide::HOME, 7, 9, id: 3, raceName: 'Skaven')->build();
        $q = self::prihravka(self::resolver([1], [TeamSide::HOME]), $s, 8, 7)->getNewState();
        $r = self::resolver([], [TeamSide::HOME])->resolve($q, ActionType::RESOLVE_VOLBA, ['use' => false]);

        self::assertFalse($r->isTurnover());
        self::assertSame(1, $r->getNewState()->getBall()->getCarrierId());
    }

    /** A9: kouč přesměruje PŘEDÁVKU jen na souseda téže rasy (3 na (5,8)); Skaven 4 na (8,7) vedle není (kostky: 1, chycení 5). */
    public function testA9CoachRedirectsHandOffOnlyAdjacent(): void
    {
        $s = self::stav(6, 7)
            ->addPlayer(TeamSide::HOME, 5, 8, id: 3, raceName: 'Skaven')
            ->addPlayer(TeamSide::HOME, 8, 7, id: 4, raceName: 'Skaven')
            ->build();
        $hazec = $s->requirePlayer(1);
        self::assertSame([3], array_map(static fn(MatchPlayerDTO $p): int => $p->getId(), Animosity::kandidati($s, $hazec, true)));
        self::assertSame([3, 4], array_map(static fn(MatchPlayerDTO $p): int => $p->getId(), Animosity::kandidati($s, $hazec, false)));

        $q = self::predavka(self::resolver([1, 5], [TeamSide::HOME]), $s, 2)->getNewState();
        self::assertSame([['playerId' => 3]], $q->getPendingVolba()?->getOptions());
        $r = self::resolver([5], [TeamSide::HOME])->resolve($q, ActionType::RESOLVE_VOLBA, ['use' => true, 'playerId' => 3]);
        self::assertFalse($r->isTurnover());
        self::assertSame(3, $r->getNewState()->getBall()->getCarrierId());
    }

    /** A10: hod 1, kouč, ale spoluhráč téže rasy není — bez otázky, míč zůstane. */
    public function testA10NoSameRaceMateNoQuestion(): void
    {
        $r = self::prihravka(self::resolver([1], [TeamSide::HOME]), self::stav(8, 7)->build(), 8, 7);

        self::assertNull($r->getNewState()->getPendingVolba());
        self::assertSame(1, $r->getNewState()->getBall()->getCarrierId());
    }

    /** A11: přihrávka na prázdné pole — není „to a team-mate“, bez hodu (kostky: přihrávka 4, odraz D8 3). */
    public function testA11PassToEmptySquareNoRoll(): void
    {
        $r = self::prihravka(self::resolver([4, 3]), self::stav(12, 2)->build(), 8, 7);

        self::assertSame([], self::animosity($r));
    }

    /** Odhad AI: 5/6 jen s hodem, jinak přesně 1.0. */
    public function testSanceProAi(): void
    {
        $s = self::stav(6, 7)->addPlayer(TeamSide::HOME, 5, 8, id: 3, raceName: 'Skaven')->build();
        self::assertEqualsWithDelta(5 / 6, Animosity::sance($s->requirePlayer(1), $s->requirePlayer(2)), 1e-12);
        self::assertSame(1.0, Animosity::sance($s->requirePlayer(1), $s->requirePlayer(3)));
        self::assertSame(1.0, Animosity::sance($s->requirePlayer(2), $s->requirePlayer(1)), 'goblin bez Animosity');
    }

    /**
     * Odhad PHP AI (`LearningAICoach::buildHandOffAction`): dva sousedé se stejným ziskem a AG — Goblin (id 2, v nabídce
     * první) a Skaven 3. Bez Animosity by vyhrál první (shoda skóre); s ní Skaven (šance předání 5/6 × chycení u Goblina).
     */
    public function testPhpAiPrefersSameRaceReceiver(): void
    {
        $s = self::stav(11, 7)->addPlayer(TeamSide::HOME, 11, 8, id: 3, raceName: 'Skaven')->build();
        $s = $s->withPlayer($s->requirePlayer(1)->withPosition(new \App\ValueObject\Position(10, 7)));
        $s = $s->withBall(\App\DTO\BallState::carried(new \App\ValueObject\Position(10, 7), 1));
        $build = new \ReflectionMethod(LearningAICoach::class, 'buildHandOffAction');
        $a = $build->invoke(new LearningAICoach(null, 0.0), $s, PravidlaHry::nove(), 1, TeamSide::HOME, 0.0);
        self::assertSame(3, Raw::int(Raw::map(Raw::toMap($a, 'akce'), 'params'), 'targetId'));
    }

    /** F2: kandidáti jen STOJÍCÍ — ležící a omráčený spoluhráč téže rasy v nabídce (předávka i přihrávka) není. */
    public function testKandidatiJenStojici(): void
    {
        $s = self::stav(6, 7)
            ->addPlayer(TeamSide::HOME, 5, 8, id: 3, raceName: 'Skaven')
            ->addPlayer(TeamSide::HOME, 4, 7, id: 4, raceName: 'Skaven')
            ->addPlayer(TeamSide::HOME, 5, 6, id: 5, raceName: 'Skaven')
            ->build();
        $s = $s->withPlayer($s->requirePlayer(3)->withState(PlayerState::PRONE))
            ->withPlayer($s->requirePlayer(5)->withState(PlayerState::STUNNED));
        foreach ([true, false] as $predavka) {
            self::assertSame([4], array_map(static fn(MatchPlayerDTO $p): int => $p->getId(), Animosity::kandidati($s, $s->requirePlayer(1), $predavka)));
        }
    }

    /** F2: jediný spoluhráč téže rasy leží — bez otázky, míč zůstane (volba ležícího by byl turnover). */
    public function testLezicihoNenabidne(): void
    {
        $s = self::stav(6, 7)->addPlayer(TeamSide::HOME, 5, 8, id: 3, raceName: 'Skaven')->build();
        $s = $s->withPlayer($s->requirePlayer(3)->withState(PlayerState::PRONE));
        $r = self::predavka(self::resolver([1], [TeamSide::HOME]), $s, 2);

        self::assertNull($r->getNewState()->getPendingVolba());
        self::assertFalse($r->isTurnover());
        self::assertSame(1, $r->getNewState()->getBall()->getCarrierId());
    }

    /** F4/P14: kandidáti přihrávky jen v dosahu pravítka — Skaven 5 na (20,7) je 15 polí daleko, v nabídce není. */
    public function testKandidatiPrihravkyJenLegalniCil(): void
    {
        $s = self::stav(8, 7)
            ->addPlayer(TeamSide::HOME, 7, 9, id: 3, raceName: 'Skaven')
            ->addPlayer(TeamSide::HOME, 20, 7, id: 5, raceName: 'Skaven')
            ->build();
        self::assertSame([3], array_map(static fn(MatchPlayerDTO $p): int => $p->getId(), Animosity::kandidati($s, $s->requirePlayer(1), false)));
    }

    /** F4/P7: přihrávka SOUPEŘI — není „team-mate“, žádný hod (kostky: přihrávka 4, chycení 5). */
    public function testPrihravkaSouperiBezHodu(): void
    {
        $s = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 7, skills: [SkillName::Animosity], id: 1, raceName: 'Skaven')
            ->addPlayer(TeamSide::AWAY, 8, 7, id: 2, raceName: 'Goblin')
            ->withBallCarried(1)
            ->build();
        $r = self::prihravka(self::resolver([4, 5, 5, 5]), $s, 8, 7);

        self::assertSame([], self::animosity($r));
    }

    /** F4/C11: dva kandidáti (3 na (7,9), 4 na (6,9)), kouč zvolí DRUHÉHO — míč dostane 4, ne první v nabídce. */
    public function testKoucVoliDruhehoKandidata(): void
    {
        $s = self::stav(8, 7)
            ->addPlayer(TeamSide::HOME, 7, 9, id: 3, raceName: 'Skaven')
            ->addPlayer(TeamSide::HOME, 6, 9, id: 4, raceName: 'Skaven')
            ->build();
        $q = self::prihravka(self::resolver([1, 4, 5], [TeamSide::HOME]), $s, 8, 7)->getNewState();
        self::assertSame([['playerId' => 3], ['playerId' => 4]], $q->getPendingVolba()?->getOptions());
        $r = self::resolver([4, 5], [TeamSide::HOME])->resolve($q, ActionType::RESOLVE_VOLBA, ['use' => true, 'playerId' => 4]);
        self::assertFalse($r->isTurnover());
        self::assertSame(4, $r->getNewState()->getBall()->getCarrierId());
    }

    /**
     * F4/P11: AI přihrávka — Goblin (id 2, v nabídce první) na (10,6) a Skaven 3 na (10,8) souměrně od házeče na (5,7):
     * shoda skóre, bez Animosity by vyhrál první; s ní Skaven (šance přihrávky 5/6 u Goblina).
     */
    public function testPhpAiPassPrefersSameRaceReceiver(): void
    {
        $s = self::stav(10, 6)->addPlayer(TeamSide::HOME, 10, 8, id: 3, raceName: 'Skaven')->build();
        $build = new \ReflectionMethod(LearningAICoach::class, 'buildPassAction');
        $a = $build->invoke(new LearningAICoach(null, 0.0), $s, PravidlaHry::nove(), 1, TeamSide::HOME, 0.0);
        self::assertNotNull($a);
        $params = Raw::map(Raw::toMap($a, 'akce'), 'params');
        self::assertSame(10, Raw::int($params, 'targetX'));
        self::assertSame(8, Raw::int($params, 'targetY'));
    }

    /**
     * F-N1/S25: házeč s Hail Mary Pass, hod 1, kouč přesměruje na Skavena 3 na (20,7) mimo pravítko — legalita se po
     * přesměrování přepočte, přihrávka je Hail Mary (bez přepočtu by šla pásmem původního cíle).
     */
    public function testRedirectPrepocitaLegalituHailMary(): void
    {
        $s = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 7, skills: [SkillName::Animosity, SkillName::HailMaryPass], id: 1, raceName: 'Skaven')
            ->addPlayer(TeamSide::HOME, 8, 7, id: 2, raceName: 'Goblin')
            ->addPlayer(TeamSide::HOME, 20, 7, id: 3, raceName: 'Skaven')
            ->withBallCarried(1)
            ->withNoRerolls()   // P427a: bez přehozu ⇒ po 1 rovnou volba přesměrování
            ->build();
        $q = self::prihravka(self::resolver([1], [TeamSide::HOME]), $s, 8, 7)->getNewState();
        self::assertSame([['playerId' => 3]], $q->getPendingVolba()?->getOptions());
        $r = self::resolver([4, 4, 4, 4, 4, 4, 4, 4], [TeamSide::HOME])->resolve($q, ActionType::RESOLVE_VOLBA, ['use' => true, 'playerId' => 3]);

        self::assertContains('hail_mary_pass', array_map(static fn(GameEvent $e): string => $e->getType(), $r->getEvents()));
    }

    /** Neznámá rasa: obě null = táž (bez hodu), jen jedna = různé (hod). */
    public function testNeznamaRasa(): void
    {
        $s = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 7, skills: [SkillName::Animosity], id: 1)
            ->addPlayer(TeamSide::HOME, 6, 7, id: 2)
            ->addPlayer(TeamSide::HOME, 5, 8, id: 3, raceName: 'Goblin')
            ->build();
        self::assertFalse(Animosity::hazi($s->requirePlayer(1), $s->requirePlayer(2)));
        self::assertTrue(Animosity::hazi($s->requirePlayer(1), $s->requirePlayer(3)));
    }

    /** Rasa ze soupisky (web `MatchService`, CLI `race_rosters.php`): podsvětí a Chaos Pact podle ř. 9137-9146, 9175-9189; hvězda. */
    public function testRasaZKatalogu(): void
    {
        self::assertSame('Skaven', Catalog::rasaHrace('Underworld', 'Skaven Thrower'));
        self::assertSame('Goblin', Catalog::rasaHrace('Underworld', 'Underworld Goblin'));
        self::assertSame('Troll', Catalog::rasaHrace('Underworld', 'Warpstone Troll'));
        self::assertSame('Human', Catalog::rasaHrace('Chaos Pact', 'Marauder'));
        self::assertSame('Orc', Catalog::rasaHrace('Chaos Pact', 'Orc Renegade'));
        self::assertSame(MatchPlayerDTO::RASA_HVEZDY, Catalog::rasaHrace('Orc', 'Ripper Bolgrot'));
        self::assertNull(Catalog::rasaHrace('Human', 'Blitzer'));
        // každá pozice podsvětí a Chaos Pact v katalogu má rasu
        foreach (Catalog::POSITIONALS as $p) {
            if (in_array($p[0], ['Underworld', 'Chaos Pact'], true) === true) {
                self::assertNotNull(Catalog::rasaHrace($p[0], $p[1]), "{$p[0]} {$p[1]}");
            }
        }
    }

    /**
     * P427a R1: AI, hod 1, týmový přehoz (ř. 929-932) 4 ⇒ přihrávka proběhne původnímu příjemci; týmový přehoz
     * spotřebovaný (kostky: Animosity 1, přehoz 4, přihrávka 4, chycení 5).
     */
    public function testR1AiPrehodiTymovymPrehozem(): void
    {
        $r = self::prihravka(self::resolver([1, 4, 4, 5]), self::stav(8, 7, prehozy: true)->build(), 8, 7);

        $a = self::animosity($r);
        self::assertCount(2, $a, 'první hod i přehoz se zapíšou');
        self::assertFalse($a[0]->getData()['success']);
        self::assertTrue($a[1]->getData()['success']);
        self::assertSame(2, $r->getNewState()->getBall()->getCarrierId());
        self::assertFalse($r->getNewState()->canUseTeamReroll(TeamSide::HOME), 'týmový přehoz spotřebován');
    }

    /** P427a R2: AI s Pro (ř. 8381-8386): Pro 4+ (4), přehoz 3 ⇒ předávka proběhne, týmový přehoz zůstane (kostky: 1, Pro 4, přehoz 3, chycení 5). */
    public function testR2AiPrehodiPro(): void
    {
        $r = self::predavka(self::resolver([1, 4, 3, 5]), self::stav(6, 7, prehozy: true, dovednostiHazece: [SkillName::Pro])->build(), 2);

        self::assertSame(2, $r->getNewState()->getBall()->getCarrierId());
        self::assertTrue($r->getNewState()->canUseTeamReroll(TeamSide::HOME), 'Pro nespotřebuje týmový přehoz');
        self::assertTrue($r->getNewState()->requirePlayer(1)->isProUsedThisTurn());
    }

    /** P427a R3: přehoz znovu 1 ⇒ míč zůstane (žádný spoluhráč téže rasy), týmový přehoz pryč, turnover není (kostky: 1, 1). */
    public function testR3PrehozZnovuJednaMicZustane(): void
    {
        $r = self::predavka(self::resolver([1, 1]), self::stav(6, 7, prehozy: true)->build(), 2);

        self::assertFalse($r->isTurnover());
        self::assertSame(1, $r->getNewState()->getBall()->getCarrierId());
        self::assertFalse($r->getNewState()->canUseTeamReroll(TeamSide::HOME));
    }

    /** P427a R4: Loner (ř. 8287-8290): 1-3 ⇒ přehoz propadne a je spotřebovaný, výsledek 1 platí (kostky: 1, Loner 3). */
    public function testR4LonerPrehozPropadne(): void
    {
        $r = self::predavka(self::resolver([1, 3]), self::stav(6, 7, prehozy: true, dovednostiHazece: [SkillName::Loner])->build(), 2);

        self::assertSame(1, $r->getNewState()->getBall()->getCarrierId());
        self::assertFalse($r->getNewState()->canUseTeamReroll(TeamSide::HOME));
    }

    /** P427a R5: kouč-člověk dostane po 1 otázku na přehoz druhu Animosity; týmový přehoz 2 ⇒ předávka proběhne (kostky: 1 | přehoz 2, chycení 5). */
    public function testR5KoucDostaneOtazkuNaPrehoz(): void
    {
        $q = self::predavka(self::resolver([1], [TeamSide::HOME]), self::stav(6, 7, prehozy: true)->build(), 2)->getNewState();
        $otazka = $q->getPendingReroll();
        self::assertNotNull($otazka, 'po 1 otázka na přehoz');
        self::assertSame('animosity', $otazka->toArray()['rollType']);

        $r = self::resolver([2, 5], [TeamSide::HOME])->resolve($q, ActionType::RESOLVE_REROLL, ['choice' => 'team_reroll']);
        self::assertSame(2, $r->getNewState()->getBall()->getCarrierId());
    }

    /**
     * P427a R6 (kontrola 1.1.2027): PŘIHRÁVKA s Pro — Pro 4, přehoz 3 ⇒ přihrávka proběhne a Pro zůstane zapsaný jako
     * použitý (PassResolver po hodu obnoví házeče ze stavu; bez toho by se zapsala stará kopie). Kostky: 1, Pro 4, přehoz 3,
     * přihrávka 4, chycení 5.
     */
    public function testR6PrihravkaSProZapiseProPouzity(): void
    {
        $r = self::prihravka(self::resolver([1, 4, 3, 4, 5]), self::stav(8, 7, prehozy: true, dovednostiHazece: [SkillName::Pro])->build(), 8, 7);

        self::assertSame(2, $r->getNewState()->getBall()->getCarrierId());
        self::assertTrue($r->getNewState()->requirePlayer(1)->isProUsedThisTurn(), 'Pro spotřebován i u přihrávky');
        self::assertTrue($r->getNewState()->canUseTeamReroll(TeamSide::HOME));
    }
}
