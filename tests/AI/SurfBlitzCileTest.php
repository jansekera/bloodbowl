<?php

declare(strict_types=1);

namespace App\Tests\AI;

use App\AI\GreedyAICoach;
use App\AI\LearningAICoach;
use App\AI\CoachHeuristics;
use App\DTO\GameState;
use App\Engine\Action\BlitzHandler;
use App\Engine\StrengthCalculator;
use App\Enum\ActionType;
use App\Enum\SkillName;
use App\Enum\TeamSide;
use App\Tests\Engine\GameStateBuilder;
use App\Tests\Engine\PravidlaHry;
use App\ValueObject\Raw;
use PHPUnit\Framework\TestCase;

/**
 * P379b (uživatel 16. 12. 2026: „sražení nosiče > surf nosiče > surf jiného hráče > vše ostatní“; parita s C++
 * `PripravaDavu.OfferPutsTheCarrierFirstThenTheSurf`). Cíl blitzu: soupeř, kterého rána z pole, kam blitz dojde, pošle do
 * davu (ř. 639, 650-651), má přednost před ostatními cíli kromě nosiče míče.
 *
 * Domácí 1 z (15,3) dojde bez hodu na (12,1); odtud rána pošle hosta 12 z lajny (12,0) do davu (všechna tři pole
 * odtlačení mimo hřiště). Host 15 (ST 2 = 2 kostky) na (17,2) do davu nejde. Míč drží host 13.
 */
final class SurfBlitzCileTest extends TestCase
{
    /** @param list<SkillName> $skillyCile */
    private static function stav(bool $nosicNaDosah = false, array $skillyCile = [], int $silaCile = 3): GameState
    {
        return (new GameStateBuilder())->withActiveTeam(TeamSide::HOME)
            ->addPlayer(TeamSide::HOME, 15, 3, id: 1)
            ->addPlayer(TeamSide::AWAY, 12, 0, strength: $silaCile, skills: $skillyCile, id: 12)
            ->addPlayer(TeamSide::AWAY, 17, 2, strength: 2, id: 15)
            ->addPlayer(TeamSide::AWAY, $nosicNaDosah ? 16 : 3, $nosicNaDosah ? 7 : 10, id: 13)
            ->withBallCarried(13)->build();
    }

    /**
     * Nabídka blitzu u obou koučů (vstupní bod pro hráče a typ akce, jako `BlitzDiceThresholdTest::cilBlitzu`).
     *
     * @return array<string, ?int>
     */
    private function cilBlitzu(GameState $state): array
    {
        return array_map(static fn(array $b): ?int => $b['cil'], $this->blitz($state, 1));
    }

    /**
     * Nabídka blitzu hráče `$hrac` u obou koučů: cíl a skóre (skóre rozhoduje i o tom, KDO blitzuje).
     *
     * @return array<string, array{cil: ?int, skore: float}>
     */
    private function blitz(GameState $state, int $hrac): array
    {
        $rules = PravidlaHry::nove();
        $learning = new \ReflectionMethod(LearningAICoach::class, 'buildScoredAction');
        $greedy = new \ReflectionMethod(GreedyAICoach::class, 'scoreAction');
        $l = $learning->invoke(new LearningAICoach(null, 0.0), $state, $rules, ActionType::BLITZ, $hrac, TeamSide::HOME, 0.0);
        $g = $greedy->invoke(new GreedyAICoach(), $state, $rules, ActionType::BLITZ, $hrac, TeamSide::HOME);

        $vysledek = static function (mixed $r): array {
            if ($r === null) {
                return ['cil' => null, 'skore' => -INF];
            }
            $akce = Raw::toMap($r, 'akce');

            // P379c: Learning řadí blitzy mezi sebou klíčem `klic` (`jedenBlitzPodleKlice`), `score` je skóre proti jiným akcím
            return ['cil' => Raw::nullableInt(Raw::map($akce, 'params'), 'targetId'), 'skore' => Raw::toFloat($akce['klic'] ?? $akce['score'] ?? null, 'score')];
        };

        return ['Learning' => $vysledek($l), 'Greedy' => $vysledek($g)];
    }

    /**
     * A (id 1) z (15,3) dojde na (12,1) a ránou pošle cíl 12 z lajny (12,0) do davu; B (id 2) stojí vedle cíle na (11,0),
     * odkud rána do davu nejde. Host 20 na (10,1) drží B v zóně, takže B nedává A asistenci (ř. 1662-1669) — A má tak
     * proti cíli síly 3 jednu kostku. Míč drží cíl (`$cilNeseMic`), jinak host 13 daleko na (3,10).
     *
     * @param list<SkillName> $skillyCile
     * @param list<SkillName> $skillyB
     */
    private static function dvaBlitzujici(int $silaA, int $silaB, int $silaCile, bool $cilNeseMic, array $skillyCile = [], array $skillyB = []): GameState
    {
        $b = (new GameStateBuilder())->withActiveTeam(TeamSide::HOME)
            ->addPlayer(TeamSide::HOME, 15, 3, strength: $silaA, id: 1)
            ->addPlayer(TeamSide::HOME, 11, 0, strength: $silaB, skills: $skillyB, id: 2)
            ->addPlayer(TeamSide::AWAY, 12, 0, strength: $silaCile, skills: $skillyCile, id: 12)
            ->addPlayer(TeamSide::AWAY, 10, 1, id: 20);
        if ($cilNeseMic === false) {
            $b = $b->addPlayer(TeamSide::AWAY, 3, 10, id: 13);
        }

        return $b->withBallCarried($cilNeseMic ? 12 : 13)->build();
    }

    /** Předpoklad situace: A jde na cíl 12 do davu, B ne; kostky A a B (znaménkové, z pole dopadu). */
    private static function predpoklady(GameState $state, int $kostkyA, int $kostkyB): void
    {
        $rules = PravidlaHry::nove();
        $cil = $state->requirePlayer(12);
        $str = new StrengthCalculator();
        foreach ([1 => [true, $kostkyA], 2 => [false, $kostkyB]] as $id => [$surf, $kostky]) {
            $hrac = $state->requirePlayer($id);
            $dopad = $rules->blitzLandingSquares($state, $id, [$cil])[12];
            self::assertNotNull($dopad, "hráč {$id} k cíli dojde");
            self::assertSame($surf, BlitzHandler::blitzPosleDoDavu($state, $hrac, $cil, $dopad), "hráč {$id}: surf");
            self::assertSame($kostky, CoachHeuristics::kostkyBloku($str, $state, $hrac, $cil, 0, $dopad)['signed'], "hráč {$id}: kostky");
        }
    }

    /**
     * Pomocník pro S5/S6: oba blitzují cíl 12 a blitzovat má `$ocekavany`.
     */
    private function blitzujeHrac(GameState $state, int $ocekavany, string $proc): void
    {
        $a = $this->blitz($state, 1);
        $b = $this->blitz($state, 2);
        foreach (['Learning', 'Greedy'] as $kouc) {
            self::assertSame(12, $a[$kouc]['cil'], "{$kouc}: A blitzuje cíl 12");
            self::assertSame(12, $b[$kouc]['cil'], "{$kouc}: B blitzuje cíl 12");
            $vyhral = $a[$kouc]['skore'] > $b[$kouc]['skore'] ? 1 : ($b[$kouc]['skore'] > $a[$kouc]['skore'] ? 2 : 0);
            self::assertSame($ocekavany, $vyhral, "{$kouc}: {$proc} (A {$a[$kouc]['skore']}, B {$b[$kouc]['skore']})");
        }
    }

    public function testSurfJinehoPredDvemaKostkami(): void
    {
        foreach ($this->cilBlitzu(self::stav()) as $kouc => $cil) {
            self::assertSame(12, $cil, "{$kouc}: surf hosta 12 před 2 kostkami na hosta 15");
        }
    }

    /** Stand Firm: do davu ho rána nepošle ⇒ zpátky ke kostkám (pozitivní kontrola, že rozhoduje surf, ne kraj). */
    public function testStandFirmSurfNeni(): void
    {
        foreach ($this->cilBlitzu(self::stav(skillyCile: [SkillName::StandFirm])) as $kouc => $cil) {
            self::assertSame(15, $cil, "{$kouc}: Stand Firm, 2 kostky na hosta 15");
        }
    }

    /**
     * S14 (P379c): nosič na 1 kostce má přednost i před surfem jiného hráče na 3 kostkách (host 12 síly 1). Dřív u
     * Learning nosič 1,5 + 0,1 (1 kostka) prohrál se surfem 1,0 + 1,2 (3 kostky).
     */
    public function testNosicNaJedneKostcePredSurfemNaTrech(): void
    {
        $state = self::stav(nosicNaDosah: true, silaCile: 1);
        foreach ($this->cilBlitzu($state) as $kouc => $cil) {
            self::assertSame(13, $cil, "{$kouc}: nosič (1 kostka) před surfem hosta 12 (3 kostky)");
        }
    }

    /**
     * S5 (P379c): na nosiče rozhoduje šance srazit, ne surf. Nosič s Dodge na lajně (12,0): A (ST 3, 1 kostka, surf)
     * srazí jen Defender Down a Both Down (Stumbles proti Dodge bez Tackle nic, ř. 8566-8571) = 2/6; B s Tackle (ST 4,
     * proti asistenci hosta 20 jedna kostka, bez surfu) i Stumbles = 3/6 ⇒ blitzuje B. Dřív rozhodl surf (+10 / +0,1)
     * při shodném počtu kostek.
     */
    public function testNaNosiceRozhodujeSanceSrazitNeSurf(): void
    {
        $state = self::dvaBlitzujici(3, 4, 3, true, [SkillName::Dodge], [SkillName::Tackle]);
        self::predpoklady($state, 1, 1);
        $this->blitzujeHrac($state, 2, 'B s Tackle srazí nosiče s Dodge častěji než surf A');
    }

    /** S5 kontrola: bez Tackle srazí B stejně často jako A (2/6) ⇒ při shodě rozhodne surf nosiče, blitzuje A. */
    public function testNaNosiceSurfPriShodeSance(): void
    {
        $state = self::dvaBlitzujici(3, 4, 3, true, [SkillName::Dodge]);
        self::predpoklady($state, 1, 1);
        $this->blitzujeHrac($state, 1, 'shodná šance, surf nosiče');
    }

    /**
     * S6 (P379c): surf jiného hráče má přednost před sražením jiného hráče („dáváš přednost surf protihráče před
     * sražením – souhlasím“). A (ST 2, 1 kostka) pošle cíl síly 2 do davu; B (ST 4, 2 kostky) stojí vedle bez surfu.
     */
    public function testSurfJinehoPredDvemaKostkamiJinehoBlitzujiciho(): void
    {
        $state = self::dvaBlitzujici(2, 4, 2, false);
        self::predpoklady($state, 1, 2);
        $this->blitzujeHrac($state, 1, 'surf A před 2 kostkami B');
    }

    /** S6b: totéž proti B síly 7 (3 kostky) — surf na 1 kostce i tak před sražením na 3 kostkách. */
    public function testSurfJinehoPredTremaKostkamiJinehoBlitzujiciho(): void
    {
        $state = self::dvaBlitzujici(2, 7, 2, false);
        self::predpoklady($state, 1, 3);
        $this->blitzujeHrac($state, 1, 'surf A před 3 kostkami B');
    }

    /** Nosič na dosah (1 kostka, (16,7)) má přednost i před surfem jiného hráče. */
    public function testNosicPredSurfem(): void
    {
        foreach ($this->cilBlitzu(self::stav(nosicNaDosah: true)) as $kouc => $cil) {
            self::assertSame(13, $cil, "{$kouc}: nosič před surfem");
        }
    }

    /**
     * P382 (N2 z C++, uživatel 25.11.: „vyhodnocení blitzu pro klec má vždy přednost“; 19.12.: „postup klece má přednost
     * před ostatním blitzem“, „přednost má klec“): v útoku má soupeř v pruhu postupu klece (1–3 sloupce před naším
     * nosičem ve směru útoku, řady ±2) přednost před každým jiným cílem blitzu, i před surfem. Situace S10 kontroly P379b:
     * náš nosič 5 na (8,7), host 15 (ST 2) na (10,9) v pruhu; host 12 na lajně (12,0) by šel do davu.
     */
    private static function pruhKlece(bool $sSurfem = true, int $nosicX = 8): GameState
    {
        $b = (new GameStateBuilder())->withActiveTeam(TeamSide::HOME)
            ->addPlayer(TeamSide::HOME, 15, 3, id: 1)
            ->addPlayer(TeamSide::HOME, $nosicX, 7, id: 5)
            ->addPlayer(TeamSide::AWAY, 10, 9, strength: 2, id: 15);
        if ($sSurfem === true) {
            $b = $b->addPlayer(TeamSide::AWAY, 12, 0, id: 12);
        }

        return $b->withBallCarried(5)->build();
    }

    public function testPruhKlecePredSurfem(): void
    {
        foreach ($this->cilBlitzu(self::pruhKlece()) as $kouc => $cil) {
            self::assertSame(15, $cil, "{$kouc}: soupeř v pruhu klece před surfem");
        }
    }

    /**
     * „Přednost má klec“ (19.12.): stupeň pruhu řadí jen blitzy mezi sebou (`klic`); skóre proti pohybu a jiným akcím
     * (`score`) zůstává jako bez pruhu. Pozitivní kontrola: klíč se mezi nosičem na (8,7) a na (3,7) (pruh 7 sloupců
     * daleko = mimo) liší.
     */
    public function testPruhKleceNemeniSkoreProtiJinymAkcim(): void
    {
        $rules = PravidlaHry::nove();
        $hodnoty = function (GameState $state) use ($rules): array {
            $l = (new \ReflectionMethod(LearningAICoach::class, 'buildScoredAction'))
                ->invoke(new LearningAICoach(null, 0.0), $state, $rules, ActionType::BLITZ, 1, TeamSide::HOME, 0.0);
            $g = (new \ReflectionMethod(GreedyAICoach::class, 'scoreAction'))
                ->invoke(new GreedyAICoach(), $state, $rules, ActionType::BLITZ, 1, TeamSide::HOME);
            $vyber = static function (mixed $r): array {
                $akce = Raw::toMap($r, 'akce');

                return [Raw::toFloat($akce['score'] ?? null, 'score'), Raw::toFloat($akce['klic'] ?? $akce['score'] ?? null, 'klic')];
            };

            return ['Learning' => $vyber($l), 'Greedy' => $vyber($g)];
        };
        $vPruhu = $hodnoty(self::pruhKlece(false, 8));
        $mimo = $hodnoty(self::pruhKlece(false, 3));
        foreach (['Learning', 'Greedy'] as $kouc) {
            self::assertEqualsWithDelta($mimo[$kouc][0], $vPruhu[$kouc][0], 1e-9, "{$kouc}: skóre proti jiným akcím beze změny");
            self::assertGreaterThan($mimo[$kouc][1], $vPruhu[$kouc][1], "{$kouc}: klíč pruhu výš");
        }
    }

    /**
     * Nezávislá kontrola P382 (19.12.): Greedy po pruhu v S10 blitz vůbec nehrál — klíč vybral cíl v pruhu a s ostatními
     * akcemi soutěžil jeho nižším skóre (roh klece 200 > blitz 160, ač surf 300+). „Přednost má klec“ = O TOM, ZDA se
     * blitzuje, rozhoduje nejvyšší skóre blitzu jako dřív; pruh mění jen KOHO.
     */
    public function testGreedyVPruhuBlitzujeJakoBezPruhuJenJinyCil(): void
    {
        $tah = (new GreedyAICoach())->decideAction(self::pruhKlece(), PravidlaHry::nove());
        self::assertSame(ActionType::BLITZ, $tah['action'], 'blitz se hraje jako bez pruhu');
        self::assertSame(15, Raw::nullableInt(Raw::map($tah, 'params'), 'targetId'), 'na soupeře v pruhu');

        $skore = static fn(GameState $state): float => Raw::toFloat(Raw::toMap((new \ReflectionMethod(GreedyAICoach::class, 'scoreAction'))
            ->invoke(new GreedyAICoach(), $state, PravidlaHry::nove(), ActionType::BLITZ, 1, TeamSide::HOME), 'akce')['score'] ?? null, 'score');
        self::assertEqualsWithDelta($skore(self::pruhKlece(true, 3)), $skore(self::pruhKlece(true, 8)), 1e-9, 'skóre blitzu = nejlepší cíl (surf), i když se jde na pruh');
    }

    /** Nezávislá kontrola P382 (LOW): ležící soupeř v pruhu není cíl blitzu (C++ `inCageLane` bere jen stojící). */
    public function testVPruhuKleceJenStojiciSouper(): void
    {
        $stav = self::pruhKlece(false);
        self::assertTrue(CoachHeuristics::vPruhuKlece($stav, $stav->requirePlayer(15), TeamSide::HOME), 'stojící v pruhu');
        $lezi = $stav->withPlayer($stav->requirePlayer(15)->withState(\App\Enum\PlayerState::PRONE));
        self::assertFalse(CoachHeuristics::vPruhuKlece($lezi, $lezi->requirePlayer(15), TeamSide::HOME), 'ležící ne');
    }

    /**
     * P388 (uživatel 19.12.2026: „pokud je na jednu kostku — přidejme útočníkovi pomocníka, ať jsou ty kostky dvě — stále
     * chci preferovat podporu pohybu klece kupředu před surfem — pokud však ten blitz nevyjde, tak jsem pro surf a další cíle
     * podle priorit — místo zahození blitzu“). Náš nosič 5 na (8,7); host 15 (ST 3) na (10,7) v pruhu = 1 kostka.
     * Blitzující 1 z (15,3); host 12 na lajně (12,0) jde do davu. `$pomocnik`: domácí 6 na (13,10) dojde bez hodu
     * na (11,8) vedle hosta 15 (asistence, ř. 1662-1669) ⇒ 2 kostky.
     */
    private static function pruhNaJednuKostku(bool $pomocnik): GameState
    {
        return self::pruhSPomocnikem($pomocnik ? [13, 10, 6] : null);
    }

    /**
     * @param array{0: int, 1: int, 2: int}|null $pomocnik x, y, pohyb domácího 6 (null = bez něj)
     */
    private static function pruhSPomocnikem(?array $pomocnik, int $silaCile = 3, bool $hostUPomocnika = false): GameState
    {
        $b = (new GameStateBuilder())->withActiveTeam(TeamSide::HOME)
            ->addPlayer(TeamSide::HOME, 15, 3, id: 1)
            ->addPlayer(TeamSide::HOME, 8, 7, id: 5)
            ->addPlayer(TeamSide::AWAY, 10, 7, strength: $silaCile, id: 15)
            ->addPlayer(TeamSide::AWAY, 12, 0, id: 12);
        if ($pomocnik !== null) {
            $b = $b->addPlayer(TeamSide::HOME, $pomocnik[0], $pomocnik[1], movement: $pomocnik[2], id: 6);
            if ($hostUPomocnika === true) {
                $b = $b->addPlayer(TeamSide::AWAY, $pomocnik[0] + 1, $pomocnik[1] + 1, id: 16);
            }
        }
        $stav = $b->withBallCarried(5)->build();

        // nosič už táhl (klec postoupila) — na řadě je blitz; Learning by jinak napřed táhl nosičem
        return $stav->withPlayer($stav->requirePlayer(5)->withHasActed(true)->withHasMoved(true));
    }

    /** Pruh na 1 kostku bez pomocníka: přednost nemá, blitz jde na surf (nezahodí se). */
    public function testPruhNaJednuKostkuBezPomocnikaSurf(): void
    {
        foreach ($this->cilBlitzu(self::pruhNaJednuKostku(false)) as $kouc => $cil) {
            self::assertSame(12, $cil, "{$kouc}: pruh na 1 kostku bez pomoci ⇒ surf");
        }
    }

    /**
     * Pruh na 1 kostku s pomocníkem k ruce: kouč, který se rozhodl blitzovat, táhne napřed pomocníkem vedle cíle (bez hodu),
     * pak blitz do pruhu na 2 kostky. Greedy celou cestou `decideAction`; Learning výběrem z kandidátů (`vyberZKandidatu`),
     * kde vyhrává blitz — v téhle pozici by Learning sám blitz nezvolil (táhne klec), a pomocník se volá jen k blitzu.
     */
    public function testPruhNaJednuKostkuNapredPomocnik(): void
    {
        $rules = PravidlaHry::nove();
        $learning = new LearningAICoach(null, 0.0);
        $vyber = new \ReflectionMethod(LearningAICoach::class, 'vyberZKandidatu');
        $rozhodni = [
            'Learning' => static fn(GameState $s): array => Raw::toMap($vyber->invoke($learning, $s, $rules, [
                ['action' => ActionType::MOVE, 'params' => ['playerId' => 1, 'x' => 14, 'y' => 3], 'score' => 0.5],
                ['action' => ActionType::BLITZ, 'params' => ['playerId' => 1, 'targetId' => 12], 'score' => 1.0, 'klic' => 6.0],
            ]), 'tah'),
            'Greedy' => static fn(GameState $s): array => (new GreedyAICoach())->decideAction($s, $rules),
        ];
        foreach ($rozhodni as $kouc => $ai) {
            $stav = self::pruhNaJednuKostku(true);
            $tah = $ai($stav);
            self::assertSame(ActionType::MOVE, $tah['action'], "{$kouc}: napřed pomocník");
            $p = Raw::map($tah, 'params');
            self::assertSame(6, Raw::int($p, 'playerId'), "{$kouc}: pomocník 6");
            $pole = new \App\ValueObject\Position(Raw::int($p, 'x'), Raw::int($p, 'y'));
            self::assertSame(1, $pole->distanceTo(new \App\ValueObject\Position(10, 7)), "{$kouc}: pomocník vedle cíle v pruhu");

            $poPomoci = $stav->withPlayer($stav->requirePlayer(6)->withPosition($pole)->withHasActed(true)->withHasMoved(true));
            self::assertSame(15, $this->cilBlitzu($poPomoci)[$kouc], "{$kouc}: pak blitz do pruhu na 2 kostky");
        }
        $blitz = (new GreedyAICoach())->decideAction(self::pruhNaJednuKostku(true)->withPlayer(
            self::pruhNaJednuKostku(true)->requirePlayer(6)->withPosition(new \App\ValueObject\Position(11, 8))->withHasActed(true)->withHasMoved(true),
        ), $rules);
        self::assertSame(ActionType::BLITZ, $blitz['action'], 'Greedy: po pomocníkovi blitz');
        self::assertSame(15, Raw::nullableInt(Raw::map($blitz, 'params'), 'targetId'), 'Greedy: do pruhu');
        self::assertSame(['action' => ActionType::BLITZ, 'params' => ['playerId' => 1, 'targetId' => 12]], ($rozhodni['Learning'])(self::pruhNaJednuKostku(false)), 'Learning bez pomocníka: zvolený blitz (surf)');
    }

    /** Learning: blitz se nezahodí — blitz s nejvyšším klíčem soutěží s ostatními akcemi skóre nejlepšího blitzu. */
    public function testJedenBlitzPodleKliceNesePrinejlepsimSkore(): void
    {
        $m = new \ReflectionMethod(LearningAICoach::class, 'jedenBlitzPodleKlice');
        $a = ['action' => ActionType::BLITZ, 'params' => ['playerId' => 1], 'score' => 1.0, 'klic' => 12.0];
        $b = ['action' => ActionType::BLITZ, 'params' => ['playerId' => 2], 'score' => 5.0, 'klic' => 2.0];
        $tah = ['action' => ActionType::MOVE, 'params' => ['playerId' => 3], 'score' => 3.0];
        $zbyle = $m->invoke(null, [$b, $tah, $a]);

        $ocekavany = $a;
        $ocekavany['score'] = 5.0;
        self::assertSame([$tah, $ocekavany], $zbyle, 'zůstane blitz s vyšším klíčem se skóre nejlepšího blitzu');
    }

    /**
     * P388 omezení pomocníka (nezávislá kontrola 19.12.: mutanty přežily). Výchozí `pruhNaJednuKostku(true)` pomocníka má;
     * každá varianta ho musí vyloučit. `$vyhrazeni` = hráči, jejichž blitz rozhodl, že se blitzuje (pomocníkem být nesmí).
     *
     * @param list<int> $vyhrazeni
     */
    private static function pomocnik(GameState $stav, array $vyhrazeni = []): ?int
    {
        $rules = PravidlaHry::nove();
        $p = CoachHeuristics::pomocnikKBlitzuDoPruhu(new StrengthCalculator(), $rules, $stav, TeamSide::HOME, [1, 6], $vyhrazeni);

        return $p['pomocnik'] ?? null;
    }

    public function testPomocnikJenBezHoduMimoRohKleceAMimoNosice(): void
    {
        // blitzuje 1 (vyhrazený); pomocníkem smí být jen 6
        self::assertSame(6, self::pomocnik(self::pruhSPomocnikem([13, 10, 6]), [1]), 'pozitivní kontrola: pomocník 6');
        self::assertNotSame(6, self::pomocnik(self::pruhSPomocnikem([13, 10, 6]), [6]), 'vyhrazený hráč (jeho blitz rozhodl) pomocníkem není');
        // host 16 na (14,11) drží pomocníka v zóně ⇒ každý krok je úhyb
        self::assertNull(self::pomocnik(self::pruhSPomocnikem([13, 10, 6], hostUPomocnika: true), [1]), 'pomocník jen bez úhybu');
        // jediný kandidát na rohu klece (7,6); z (6,5) mimo roh by na (11,6) došel bez hodu
        self::assertSame(6, self::pomocnik(self::pruhSPomocnikem([6, 5, 6]), [1]), 'pozitivní kontrola: z (6,5) mimo roh dojde');
        self::assertNull(self::pomocnik(self::pruhSPomocnikem([7, 6, 6]), [1]), 'roh klece pomocníkem není');
        // jediný kandidát (MA 1) z (8,5) dojde vedle cíle jen na (9,6) — to je vedle nosiče
        self::assertNull(self::pomocnik(self::pruhSPomocnikem([8, 5, 1]), [1]), 'pomocník se nestaví vedle nosiče');
        // MA 1 z (13,10): (11,8) jen přes GFI
        self::assertNull(self::pomocnik(self::pruhSPomocnikem([13, 10, 1]), [1]), 'pomocník jen bez GFI');
    }

    /** Má-li už některý blitzující do pruhu 2+ kostky, pomocník se nehledá (blitzuje se rovnou). */
    public function testPomocnikNeniKdyzUzJsouDveKostky(): void
    {
        self::assertSame(6, self::pomocnik(self::pruhSPomocnikem([13, 10, 6]), [1]), 'pozitivní kontrola');
        // host 15 se silou 2 ⇒ blitzující 1 (ST 3) má 2 kostky i bez pomoci
        self::assertNull(self::pomocnik(self::pruhSPomocnikem([13, 10, 6], silaCile: 2), [1]), '2+ kostky už jsou');
    }

    /**
     * P388 (nezávislá kontrola 19.12., nález 2): i JEDEN blitzující nese proti ostatním akcím skóre nejlepšího cíle, ne cíle
     * s nejvyšším klíčem — jinak Learning blitz zahodil („místo zahození blitzu“). Pruh na 2 kostky + surf (nosič na x 8)
     * proti témuž bez pruhu (nosič na x 3): skóre stejné, klíč v pruhu vyšší.
     */
    public function testJedenBlitzujiciNeseSkoreNejlepsihoCile(): void
    {
        $rules = PravidlaHry::nove();
        $hodnota = static function (GameState $state) use ($rules): array {
            $l = Raw::toMap((new \ReflectionMethod(LearningAICoach::class, 'buildScoredAction'))
                ->invoke(new LearningAICoach(null, 0.0), $state, $rules, ActionType::BLITZ, 1, TeamSide::HOME, 0.0), 'akce');

            return [Raw::toFloat($l['score'] ?? null, 'score'), Raw::toFloat($l['klic'] ?? null, 'klic')];
        };
        [$skorePruh, $klicPruh] = $hodnota(self::pruhKlece(true, 8));
        [$skoreBez, $klicBez] = $hodnota(self::pruhKlece(true, 3));
        self::assertEqualsWithDelta($skoreBez, $skorePruh, 1e-9, 'Learning: skóre = nejlepší cíl (surf)');
        self::assertGreaterThan($klicBez, $klicPruh, 'pozitivní kontrola: klíč pruhu vyšší');
    }
}
