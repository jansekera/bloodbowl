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
use App\Enum\Weather;
use App\Tests\Engine\GameStateBuilder;
use App\Tests\Engine\PravidlaHry;
use App\ValueObject\Position;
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
     * @param list<SkillName> $dovednostiPomocnika
     */
    private static function pruhSPomocnikem(?array $pomocnik, int $silaCile = 3, bool $hostUPomocnika = false, array $dovednostiPomocnika = []): GameState
    {
        $b = (new GameStateBuilder())->withActiveTeam(TeamSide::HOME)
            ->addPlayer(TeamSide::HOME, 15, 3, id: 1)
            ->addPlayer(TeamSide::HOME, 8, 7, id: 5)
            ->addPlayer(TeamSide::AWAY, 10, 7, strength: $silaCile, id: 15)
            ->addPlayer(TeamSide::AWAY, 12, 0, id: 12);
        if ($pomocnik !== null) {
            $b = $b->addPlayer(TeamSide::HOME, $pomocnik[0], $pomocnik[1], movement: $pomocnik[2], skills: $dovednostiPomocnika, id: 6);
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

    /**
     * P389 (nezávislá kontrola C++ P389, H2 — platí pro oba enginy): pomocník „bez hodu“ nesmí házet ani na aktivaci
     * (velký hráč: Bone-head, Really Stupid, Wild Animal, Take Root, Bloodlust) — se samými jedničkami nedošel a blitz šel
     * na 1 kostku.
     */
    public function testPomocnikNehaziNaAktivaci(): void
    {
        self::assertSame(6, self::pomocnik(self::pruhSPomocnikem([13, 10, 6]), [1]), 'pozitivní kontrola: bez dovednosti pomocník 6');
        foreach ([SkillName::BoneHead, SkillName::ReallyStupid, SkillName::WildAnimal, SkillName::TakeRoot, SkillName::Bloodlust] as $sk) {
            self::assertNull(self::pomocnik(self::pruhSPomocnikem([13, 10, 6], dovednostiPomocnika: [$sk]), [1]), "{$sk->value}: hod na aktivaci");
        }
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

    /**
     * P389 (uživatel 19.12.2026 „3 ano“): riskantní blitz (cesta pod 50 %) nemá přednost pruhu klece — Learning jde dál
     * podle priorit (surf). Blitzující 1 začíná v zónách hostů 20 a 21; s AG 3 dojde se šancí 0,67, s AG 1 jen 0,33.
     */
    public function testLearningRiskantniCestaDoPruhuBezPrednosti(): void
    {
        $stav = static fn(int $ag): GameState => (new GameStateBuilder())->withActiveTeam(TeamSide::HOME)
            ->addPlayer(TeamSide::HOME, 15, 3, agility: $ag, id: 1)
            ->addPlayer(TeamSide::HOME, 8, 7, id: 5)
            ->addPlayer(TeamSide::AWAY, 10, 9, strength: 2, id: 15)
            ->addPlayer(TeamSide::AWAY, 12, 0, id: 12)
            ->addPlayer(TeamSide::AWAY, 16, 4, id: 20)
            ->addPlayer(TeamSide::AWAY, 14, 2, id: 21)
            ->withBallCarried(5)->build();
        self::assertSame(15, $this->cilBlitzu($stav(3))['Learning'], 'pozitivní kontrola: cesta 0,67 ⇒ pruh');
        self::assertSame(12, $this->cilBlitzu($stav(1))['Learning'], 'cesta 0,33 ⇒ bez přednosti pruhu, surf');
    }

    /**
     * Pozice `testLearningRiskantniCestaDoPruhuBezPrednosti` s AG 3 (cesta 0,67); blitzující 1 s dovednostmi `$sk`,
     * se stojícím spoluhráčem 7 vedle na (16,2), je-li `$soused`.
     *
     * @param list<SkillName> $sk
     */
    private static function pruhSHodemNaAktivaci(array $sk, bool $soused): GameState
    {
        $b = (new GameStateBuilder())->withActiveTeam(TeamSide::HOME)
            ->addPlayer(TeamSide::HOME, 15, 3, skills: $sk, id: 1)
            ->addPlayer(TeamSide::HOME, 8, 7, id: 5)
            ->addPlayer(TeamSide::AWAY, 10, 9, strength: 2, id: 15)
            ->addPlayer(TeamSide::AWAY, 12, 0, id: 12)
            ->addPlayer(TeamSide::AWAY, 16, 4, id: 20)
            ->addPlayer(TeamSide::AWAY, 14, 2, id: 21);
        if ($soused === true) {
            $b = $b->addPlayer(TeamSide::HOME, 16, 2, id: 7);
        }

        return $b->withBallCarried(5)->build();
    }

    /**
     * Kontrola C++ P389 č. 4 (L5): přednost pruhu v Learning počítá i hod na aktivaci, jako C++ `laneTierFor`. Pozice jako
     * výš s AG 3 (cesta 0,67): Really Stupid bez spoluhráče vedle (4+) ⇒ 0,33 ⇒ surf; se stojícím spoluhráčem vedle (2+)
     * ⇒ 0,56 ⇒ pruh; Bone Head (2+) ⇒ 0,56 ⇒ pruh (práh, ne „velký hráč nikdy“).
     */
    public function testLearningPrednostPruhuPocitaHodNaAktivaci(): void
    {
        $stav = self::pruhSHodemNaAktivaci(...);
        self::assertSame(15, $this->cilBlitzu($stav([], false))['Learning'], 'pozitivní kontrola: bez hodu ⇒ pruh');
        self::assertSame(12, $this->cilBlitzu($stav([SkillName::ReallyStupid], false))['Learning'], 'Really Stupid sám: 0,67 × 1/2 ⇒ surf');
        self::assertSame(15, $this->cilBlitzu($stav([SkillName::ReallyStupid], true))['Learning'], 'Really Stupid se sousedem: 0,67 × 5/6 ⇒ pruh');
        self::assertSame(15, $this->cilBlitzu($stav([SkillName::BoneHead], false))['Learning'], 'Bone Head: 0,67 × 5/6 ⇒ pruh');
    }

    /**
     * Kontrola C++ P389 č. 4 (L5): ležící blitzující vedle cíle v pruhu — dřív šance 1,0 („už stojí vedle“). S MA 2 vstává
     * na 4+ (ř. 690-695) a ránu platí GFI (rána v blitzu stojí pole, ř. 347-350, 548-551) ⇒ 1/2 × 5/6 < 0,5 ⇒ bez přednosti; jde na hosta 13
     * vedle sebe (3 kostky; domácí 6 a 7 drží 13 a 15 v zónách, takže si navzájem neasistují, ř. 1662-1669). Pozitivní kontrola:
     * MA 6 vstane bez hodu a na ránu pohyb zbude ⇒ pruh.
     */
    public function testLearningLeziciVedleCilePocitaVstaniAGfiRany(): void
    {
        $stav = static fn(int $ma): GameState => (new GameStateBuilder())->withActiveTeam(TeamSide::HOME)
            ->addPronePlayer(TeamSide::HOME, 11, 10, movement: $ma, id: 1)
            ->addPlayer(TeamSide::HOME, 8, 7, id: 5)
            ->addPlayer(TeamSide::AWAY, 10, 9, strength: 2, id: 15)
            ->addPlayer(TeamSide::AWAY, 12, 11, strength: 1, id: 13)
            ->addPlayer(TeamSide::HOME, 13, 12, id: 6)
            ->addPlayer(TeamSide::HOME, 9, 8, id: 7)
            ->withBallCarried(5)->build();
        self::assertSame(15, $this->cilBlitzu($stav(6))['Learning'], 'pozitivní kontrola: MA 6 ⇒ pruh');
        self::assertSame(13, $this->cilBlitzu($stav(2))['Learning'], 'MA 2: vstání 4+ a GFI rány ⇒ bez přednosti');
    }

    /**
     * Pozice `testLearningRiskantniCestaDoPruhuBezPrednosti` (cíl 15 v pruhu, surf 12): blitzující 1 na (15,3) uhýbá
     * ze zón 20 a 21 k poli dopadu (10,8). `$tent` = 20 má Tentacles ST 4, `$tackle` = 21 má Tackle.
     *
     * @param list<SkillName> $sk
     */
    private static function pruhSUhybem(int $ag, array $sk, bool $tent, bool $tackle, int $ma = 6, Weather $pocasi = Weather::NICE): GameState
    {
        return (new GameStateBuilder())->withActiveTeam(TeamSide::HOME)->withWeather($pocasi)
            ->addPlayer(TeamSide::HOME, 15, 3, movement: $ma, agility: $ag, skills: $sk, id: 1)
            ->addPlayer(TeamSide::HOME, 8, 7, id: 5)
            ->addPlayer(TeamSide::AWAY, 10, 9, strength: 2, id: 15)
            ->addPlayer(TeamSide::AWAY, 12, 0, id: 12)
            ->addPlayer(TeamSide::AWAY, 16, 4, strength: $tent ? 4 : 3, skills: $tent ? [SkillName::Tentacles] : [], id: 20)
            ->addPlayer(TeamSide::AWAY, 14, 2, skills: $tackle ? [SkillName::Tackle] : [], id: 21)
            ->withBallCarried(5)->build();
    }

    /**
     * Kontrola P389 č. 5 (M1): přednost pruhu v Learning počítá Tentacles a přehoz z Dodge jako C++ `laneTierFor`
     * (`DodgeRolls`, `tentaclesEscape`). Monte Carlo PHP enginem (kontrola, 400 her): chapadlák ST 4 u startu 0,37
     * (dřív odhad 0,67 ⇒ pruh proti „riskantní blitz bez přednosti“); AG 1 + Dodge 0,55 (dřív 0,33 ⇒ surf).
     * Tackle u startu přehoz z Dodge ruší (ř. 8566-8571) ⇒ AG 1 + Dodge zase 0,33.
     */
    public function testLearningPrednostPruhuPocitaChapadlaAPrehozDodge(): void
    {
        self::assertSame(15, $this->cilBlitzu(self::pruhSUhybem(3, [], false, false))['Learning'], 'pozitivní kontrola: 0,67 ⇒ pruh');
        self::assertSame(12, $this->cilBlitzu(self::pruhSUhybem(3, [], true, false))['Learning'], 'Tentacles ST 4: 0,37 ⇒ surf');
        self::assertSame(15, $this->cilBlitzu(self::pruhSUhybem(1, [SkillName::Dodge], false, false))['Learning'], 'AG 1 + Dodge: 0,55 ⇒ pruh');
        self::assertSame(12, $this->cilBlitzu(self::pruhSUhybem(1, [SkillName::Dodge], false, true))['Learning'], 'Tackle ruší Dodge: 0,33 ⇒ surf');
    }

    /**
     * Kontrola P389 č. 5 (L3): každý činitel odhadu má vlastní případ, který ho rozhodne. MA 5: cesta 2/3 a GFI rány 5/6
     * = 0,556 ⇒ pruh; hod na aktivaci 5/6 (Bone Head, Wild Animal, Take Root) ⇒ 0,463 ⇒ surf; GFI rány za sněhové bouře
     * 2/3 (ř. 1489-1491) ⇒ 0,444 ⇒ surf.
     */
    public function testLearningPrednostPruhuKazdyCinitel(): void
    {
        self::assertSame(15, $this->cilBlitzu(self::pruhSUhybem(3, [], false, false, 5))['Learning'], 'pozitivní kontrola: 0,556 ⇒ pruh');
        foreach ([SkillName::BoneHead, SkillName::WildAnimal, SkillName::TakeRoot] as $k) {
            self::assertSame(12, $this->cilBlitzu(self::pruhSUhybem(3, [$k], false, false, 5))['Learning'], "{$k->value}: 0,463 ⇒ surf");
        }
        self::assertSame(12, $this->cilBlitzu(self::pruhSUhybem(3, [], false, false, 5, Weather::BLIZZARD))['Learning'], 'bouře: 0,444 ⇒ surf');
    }

    /**
     * Pozice `testLearningPrahPruhuVcetneAZakorenenyBezHodu`: blitzující 1 (ST 4, dovednosti `$sk`) vedle cílů 15 (pruh)
     * a 16 (Guard, mimo pruh); `$rooted` = zakořeněný.
     *
     * @param list<SkillName> $sk
     */
    private static function prahovaPozice(array $sk, bool $rooted = false): GameState
    {
        $s = (new GameStateBuilder())->withActiveTeam(TeamSide::HOME)
            ->addPlayer(TeamSide::HOME, 11, 10, strength: 4, skills: $sk, id: 1)
            ->addPlayer(TeamSide::HOME, 8, 7, id: 5)
            ->addPlayer(TeamSide::AWAY, 10, 9, strength: 2, id: 15)
            ->addPlayer(TeamSide::AWAY, 12, 11, strength: 2, skills: [SkillName::Guard], id: 16)
            ->withBallCarried(5)->build();

        return $rooted === true ? $s->withPlayer($s->requirePlayer(1)->withRooted(true)) : $s;
    }

    /**
     * Kontrola P389 č. 5 (L3): práh 0,5 včetně (≥, ne >) a zakořeněný hráč na Take Root nehází (ř. 8572-8584).
     * Blitzující 1 (ST 4) stojí vedle dvou cílů po 2 kostkách (ST 2 + asistence druhého): 15 v pruhu klece a 16 s Guard
     * mimo pruh (P240 bonus).
     * Bez hodu ⇒ přednost pruhu ⇒ 15. Really Stupid bez spoluhráče vedle = 0,5 ⇒ pruh. Zakořeněný s Take Root
     * a Really Stupid zase 0,5 (Take Root už neplatí) ⇒ pruh; nezakořeněný 0,417 ⇒ 16.
     */
    public function testLearningPrahPruhuVcetneAZakorenenyBezHodu(): void
    {
        $stav = self::prahovaPozice(...);
        self::assertSame(15, $this->cilBlitzu($stav([]))['Learning'], 'pozitivní kontrola: bez hodu ⇒ pruh');
        self::assertSame(15, $this->cilBlitzu($stav([SkillName::ReallyStupid]))['Learning'], 'Really Stupid sám: 0,5 ⇒ pruh (práh včetně)');
        self::assertSame(15, $this->cilBlitzu($stav([SkillName::ReallyStupid, SkillName::TakeRoot], true))['Learning'], 'zakořeněný: Take Root se nehází ⇒ 0,5 ⇒ pruh');
        self::assertSame(16, $this->cilBlitzu($stav([SkillName::ReallyStupid, SkillName::TakeRoot]))['Learning'], 'pozitivní kontrola: nezakořeněný s Take Root 0,417 ⇒ 16');
    }

    /**
     * Kontrola P389 č. 5 (L3): Tentacles se počítá od pole, ZE KTERÉHO krok uhýbá, ne od startu. Cesta (5,5) → (6,4) bez
     * úhybu → (6,3) s úhybem 3+ z (6,4), kde drží chapadlák ST 4 z (7,5); hráč ST 3 ⇒ 2D6 ≥ 7 = 21/36. Šance 4/6 × 21/36.
     */
    public function testLearningChapadloOdPoleKroku(): void
    {
        $state = (new GameStateBuilder())->withActiveTeam(TeamSide::HOME)
            ->addPlayer(TeamSide::HOME, 5, 5, id: 1)
            ->addPlayer(TeamSide::AWAY, 7, 5, strength: 4, skills: [SkillName::Tentacles], id: 20)
            ->withBallOffPitch()->build();
        $cesta = [self::krok(6, 4, 1), self::krok(6, 3, 2, 3)];
        $m = new \ReflectionMethod(LearningAICoach::class, 'sanceKrokuCesty');
        self::assertEqualsWithDelta(4 / 6 * 21 / 36, $m->invoke(new LearningAICoach(null, 0.0), $state, $state->requirePlayer(1), $cesta), 1e-12);
    }

    /**
     * Hráč 1 (ST 3, MA `$ma`, dovednosti `$sk`) na (5,5), ležící, je-li `$lezi`.
     *
     * @param list<SkillName> $sk
     */
    private static function chodec(int $ma = 6, array $sk = [], bool $lezi = false): GameStateBuilder
    {
        $b = (new GameStateBuilder())->withActiveTeam(TeamSide::HOME);

        return $lezi === true
            ? $b->addPronePlayer(TeamSide::HOME, 5, 5, movement: $ma, skills: $sk, id: 1)
            : $b->addPlayer(TeamSide::HOME, 5, 5, movement: $ma, skills: $sk, id: 1);
    }

    /** @return array{x: int, y: int, dodge: bool, gfi: bool, dodgeTarget: int, leap: bool, cost: int} */
    private static function krok(int $x, int $y, int $cost, int $cil = 0, bool $skok = false): array
    {
        return ['x' => $x, 'y' => $y, 'dodge' => $cil > 0 && $skok === false, 'gfi' => false, 'dodgeTarget' => $cil, 'leap' => $skok, 'cost' => $cost];
    }

    /**
     * Kontrola P389 č. 6: šance cesty k ráně v pruhu (Learning `sanceKrokuCesty` / `sanceRanyVPruhu`) — jedna tabulka přes
     * všechny hody; očekávané hodnoty ručně z pravidel. Hráč 1 (ST 3) na (5,5), kroky na (6,5) a (7,5).
     * - Dodge: přehoz jen jednoho neúspěšného úhybu za kolo (ř. 959-962) — úhyby 3+ a 4+: 2/3 · 1/2 · (1 + 1/3 + 1/2) = 11/18;
     *   Dodge už použitý ⇒ 1/3; Tackle (ř. 8566-8571) u pole druhého úhybu (soupeř na (7,6)) ⇒ přehoz jen u prvního: 1/3 · 4/3 = 4/9.
     * - Tentacles (ř. 8586-8591, ST 4 na (4,5) u startu, hráč ST 3 ⇒ 2D6 ≥ 7 = 21/36) i ve větvi s přehozem: úhyb 3+ s Dodge
     *   (2/3 + 1/3 · 2/3) · 21/36 = 14/27; skok 4+ z téhož pole (ř. 8272-8277, skok není úhyb ⇒ bez Dodge) 1/2 · 21/36 = 7/24.
     * - GFI (ř. 1701-1703, každé pole nad MA): MA 2 a 3 kroky ⇒ 5/6; MA 1 a 3 kroky ⇒ (5/6)² = 25/36 (kontrola č. 7: GFI
     *   se počítá od pohybu před krokem, ne znovu od MA); skok za 2 pole s MA 0 ⇒ 1/2 · (5/6)² = 25/72; Dodge, MA 1, úhyb 3+
     *   a krok za GFI ⇒ GFI platí i větev s přehozem: (2/3 + 1/3 · 2/3) · 5/6 = 20/27; MA 1, skok (2 pole, 1 GFI) a krok
     *   (3. pole, 1 GFI) ⇒ GFI se počítá od ceny skoku, ne od počtu kroků (kontrola č. 8): 1/2 · (5/6)² = 25/72; vánice
     *   (ř. 1489-1491: GFI padá na 1-2) MA 2 a 3 kroky ⇒ 4/6.
     * - Rána v blitzu stojí pole (ř. 347-350, 548-551): MA 2 a skok na celé MA ⇒ GFI rány: 1/2 · 5/6 = 5/12; ležící MA 2 vstává 4+ (ř. 690-695), krok
     *   i rána za GFI ⇒ 1/2 · 5/6 · 5/6 = 25/72.
     */
    public function testSanceCestyKRanePoKrocich(): void
    {
        $kroky = new \ReflectionMethod(LearningAICoach::class, 'sanceKrokuCesty');
        $rana = new \ReflectionMethod(LearningAICoach::class, 'sanceRanyVPruhu');
        $kouc = new LearningAICoach(null, 0.0);
        $dva = [self::krok(6, 5, 1, 3), self::krok(7, 5, 2, 4)];
        $zaklad = self::chodec(...);
        $pripady = [
            'Dodge 2 úhyby' => [$zaklad(6, [SkillName::Dodge])->build(), $dva, 11 / 18],
            'bez Dodge' => [$zaklad()->build(), $dva, 1 / 3],
            'Tackle u druhého úhybu' => [$zaklad(6, [SkillName::Dodge])->addPlayer(TeamSide::AWAY, 7, 6, skills: [SkillName::Tackle], id: 12)->build(), $dva, 4 / 9],
            'Tentacles + Dodge' => [$zaklad(6, [SkillName::Dodge])->addPlayer(TeamSide::AWAY, 4, 5, strength: 4, skills: [SkillName::Tentacles], id: 12)->build(), [self::krok(6, 5, 1, 3)], 14 / 27],
            'skok vedle chapadel, Dodge nepomůže' => [$zaklad(6, [SkillName::Dodge])->addPlayer(TeamSide::AWAY, 4, 5, strength: 4, skills: [SkillName::Tentacles], id: 12)->build(), [self::krok(7, 5, 2, 4, true)], 7 / 24],
            'GFI cesty' => [$zaklad(2)->build(), [self::krok(6, 5, 1), self::krok(7, 5, 2), self::krok(8, 5, 3)], 5 / 6],
            'krok za skokem přes MA' => [$zaklad(1)->build(), [self::krok(7, 5, 2, 4, true), self::krok(8, 5, 3)], 25 / 72],
            'GFI cesty za vánice' => [$zaklad(2)->withWeather(Weather::BLIZZARD)->build(), [self::krok(6, 5, 1), self::krok(7, 5, 2), self::krok(8, 5, 3)], 4 / 6],
            'GFI cesty, 2 pole navíc' => [$zaklad(1)->build(), [self::krok(6, 5, 1), self::krok(7, 5, 2), self::krok(8, 5, 3)], 25 / 36],
            'Dodge, úhyb a krok za GFI' => [$zaklad(1, [SkillName::Dodge])->build(), [self::krok(6, 5, 1, 3), self::krok(7, 5, 2)], 20 / 27],
            'skok za 2 GFI' => [$zaklad(0)->build(), [self::krok(7, 5, 2, 4, true)], 25 / 72],
        ];
        foreach ($pripady as $nazev => [$stav, $cesta, $ocekavano]) {
            self::assertEqualsWithDelta($ocekavano, $kroky->invoke($kouc, $stav, $stav->requirePlayer(1), $cesta), 1e-12, $nazev);
        }
        $stav = $zaklad(6, [SkillName::Dodge])->build();
        self::assertEqualsWithDelta(1 / 3, $kroky->invoke($kouc, $stav, $stav->requirePlayer(1)->withDodgeUsedThisTurn(true), $dva), 1e-12, 'Dodge už použitý');

        $pole = static fn(array $cesta): array => [['x' => 7, 'y' => 5, 'dodges' => 0, 'gfis' => 0, 'successChance' => 0, 'path' => $cesta]];
        $stav = $zaklad(2)->build();
        self::assertEqualsWithDelta(5 / 12, $rana->invoke($kouc, $stav, $stav->requirePlayer(1), new Position(7, 5), $pole([self::krok(7, 5, 2, 4, true)])), 1e-12, 'skok na celé MA ⇒ GFI rány');
        $stav = $zaklad(2, [], true)->build();
        self::assertEqualsWithDelta(25 / 72, $rana->invoke($kouc, $stav, $stav->requirePlayer(1), new Position(6, 5), [['x' => 6, 'y' => 5, 'dodges' => 0, 'gfis' => 1, 'successChance' => 0, 'path' => [self::krok(6, 5, 1)]]]), 1e-12, 'ležící MA 2');
    }

    /**
     * Kontrola P389 č. 7: příznaky `leap` a `cost` z nabídky pohybu (`RulesEngine::getValidMoveTargets`), ne z ručně psané
     * cesty. Hráč 1 (MA 2, AG 3, Leap) na (5,5), zeď soupeřů na (6,4), (6,5), (6,6) ⇒ na (7,5) jen skokem: skok stojí 2 pole
     * (ř. 8272-8274) a hází se 4+ (1/2); po skoku je MA vyčerpané ⇒ rána v blitzu stojí pole navíc = GFI (ř. 347-350,
     * 1701-1703): 1/2 · 5/6 = 5/12.
     */
    public function testLearningPruhCteSkokZNabidkyPohybu(): void
    {
        $s = (new GameStateBuilder())->withActiveTeam(TeamSide::HOME)
            ->addPlayer(TeamSide::HOME, 5, 5, movement: 2, skills: [SkillName::Leap], id: 1)
            ->addPlayer(TeamSide::AWAY, 6, 4, id: 12)
            ->addPlayer(TeamSide::AWAY, 6, 5, id: 13)
            ->addPlayer(TeamSide::AWAY, 6, 6, id: 14)
            ->withBallOffPitch()->build();
        $nabidka = PravidlaHry::nove()->getValidMoveTargets($s, 1);
        $cesta = null;
        foreach ($nabidka as $t) {
            if ($t['x'] === 7 && $t['y'] === 5) {
                $cesta = $t['path'];
            }
        }
        self::assertNotNull($cesta, '(7,5) v nabídce');
        self::assertCount(1, $cesta);
        self::assertTrue($cesta[0]['leap'], 'krok je skok');
        self::assertSame(2, $cesta[0]['cost'], 'skok stojí 2 pole');
        $rana = new \ReflectionMethod(LearningAICoach::class, 'sanceRanyVPruhu');
        self::assertEqualsWithDelta(5 / 12, $rana->invoke(new LearningAICoach(null, 0.0), $s, $s->requirePlayer(1), new Position(7, 5), $nabidka), 1e-12);
    }

    /**
     * Kontrola P389 č. 7 (pozitivní kontrola rozhodnutí): blitzující 1 (MA 2, ST 4, Leap) na (13,9) za zdí spoluhráčů
     * (12,7)–(12,11); k cíli 15 v pruhu klece (ST 2 na (10,9)) se dostane jen skokem na (11,9): skok 4+ (1/2), stojí 2 pole
     * (ř. 8272-8274) ⇒ MA vyčerpané ⇒ rána za GFI (ř. 347-350) ⇒ 5/12 < 0,5 ⇒ bez přednosti pruhu ⇒ 16 (Guard, vedle).
     * Dřív (skok = 1 pole) 0,5 ⇒ pruh ⇒ 15. Bez Leap se k 15 nedostane ⇒ 16.
     */
    public function testLearningSkokNaCeleMaBerePruhuPrednost(): void
    {
        $stav = static function (bool $skok): GameState {
            $b = (new GameStateBuilder())->withActiveTeam(TeamSide::HOME)->withNoRerolls()
                ->addPlayer(TeamSide::HOME, 13, 9, movement: 2, strength: 4, skills: $skok ? [SkillName::Leap] : [], id: 1)
                ->addPlayer(TeamSide::HOME, 8, 7, id: 5);
            foreach ([7, 8, 9, 10, 11] as $i => $y) {
                $b = $b->addPlayer(TeamSide::HOME, 12, $y, id: 6 + $i);
            }

            return $b->addPlayer(TeamSide::AWAY, 10, 9, strength: 2, id: 15)
                ->addPlayer(TeamSide::AWAY, 14, 9, strength: 2, skills: [SkillName::Guard], id: 16)
                ->withBallCarried(5)->build();
        };
        self::assertSame(16, $this->cilBlitzu($stav(true))['Learning'], 'skok na celé MA: 5/12 ⇒ bez přednosti pruhu');
        self::assertSame(16, $this->cilBlitzu($stav(false))['Learning'], 'bez Leap k pruhu nedojde');
    }
}
