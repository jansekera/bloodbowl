<?php

declare(strict_types=1);

namespace App\Tests\AI;

use App\AI\LearningAICoach;
use App\Tests\Engine\PravidlaHry;
use App\ValueObject\Raw;
use App\Enum\ActionType;
use App\Enum\TeamSide;
use App\Tests\Engine\GameStateBuilder;
use PHPUnit\Framework\TestCase;

/**
 * ⭐⭐ KLEC — PHP33, zadání uživatele 12.09.2026:
 *    *„začni správným postavením klece a pak pohybem celé klece dopředu."*
 *
 * Definice, kterou uživatel potvrdil: **klec = nosič + ČTYŘI DIAGONÁLNÍ ROHY.**
 * Ortogonální soused je k ničemu — soupeř na nosiče dosáhne stejně.
 *
 * ⛔ Do 12.09. dával kouč `+1.0` za **jakékoli** sousední pole ⇒ vznikala
 *    hvězda kolem nosiče, ne klec.
 */
final class CageFormationTest extends TestCase
{
    /** Nosič HOME uprostřed, jeden volný spoluhráč, soupeř daleko. */
    private function stateWithCarrierAndOneHelper(int $helperX, int $helperY): \App\DTO\GameState
    {
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 10, 7, movement: 6, id: 1)          // nosič
            ->addPlayer(TeamSide::HOME, $helperX, $helperY, movement: 6, id: 2)
            ->addPlayer(TeamSide::AWAY, 24, 1, id: 3)
            ->withBallCarried(1)
            ->build();

        // Nosič už jednal ⇒ rozhoduje se jen o pomocníkovi.
        return $state->withPlayer(
            $state->requirePlayer(1)->withHasActed(true)->withHasMoved(true),
        );
    }

    public function testPlayerAlreadyOnACornerHoldsPosition(): void
    {
        // Pomocník stojí na rohu (9,6) — diagonála od nosiče (10,7).
        $state = $this->stateWithCarrierAndOneHelper(9, 6);
        $rules = PravidlaHry::nove();

        // SEBEKONTROLA FIXTURY: hráč se opravdu MŮŽE hnout, takže „zůstal stát"
        // je rozhodnutí, ne nedostatek možností.
        self::assertNotSame(
            [],
            $rules->getValidMoveTargets($state, 2),
            'fixtura je vadná: hráč nemá kam, držení pozice by nic neznamenalo',
        );

        $decision = (new LearningAICoach())->decideAction($state, $rules);

        self::assertSame(
            ActionType::STAND_PAT,
            $decision['action'],
            'hráč stál v rohu klece a přesto se hnul — klec se tím rozsype',
        );
        self::assertSame(2, $decision['params']['playerId']);
    }

    public function testPlayerOffTheCageMovesToACornerNotToAnEdge(): void
    {
        // Pomocník stojí dál (12,7) a má se zařadit. Roh je diagonála,
        // hrana (např. 11,7 nebo 10,6) je k ničemu.
        $state = $this->stateWithCarrierAndOneHelper(13, 7);
        $rules = PravidlaHry::nove();

        $decision = (new LearningAICoach())->decideAction($state, $rules);

        self::assertSame(ActionType::MOVE, $decision['action']);
        $dx = abs(Raw::int($decision['params'], 'x') - 10);
        $dy = abs(Raw::int($decision['params'], 'y') - 7);
        self::assertTrue(
            $dx === 1 && $dy === 1,
            sprintf(
                'kouč šel na (%d,%d) — to je hrana nebo mimo klec, ne roh',
                Raw::int($decision['params'], 'x'),
                Raw::int($decision['params'], 'y'),
            ),
        );
    }

    public function testHoldingBeatsShufflingToAnotherCorner(): void
    {
        // ⭐ Držení musí přebít přesun na JINÝ roh, jinak by kouč rohy jen
        //    přehazoval a klec by se pořád rozpadala a skládala.
        $state = $this->stateWithCarrierAndOneHelper(11, 8);   // taky roh
        $rules = PravidlaHry::nove();

        $decision = (new LearningAICoach())->decideAction($state, $rules);

        self::assertSame(ActionType::STAND_PAT, $decision['action']);
    }

    public function testCarrierIsCappedByTheSlowestCageMember(): void
    {
        // ⭐ PHP33 (B), upřesněno uživatelem 12.09.: *„max pohyb klece podle
        //    nejmenšího MA ze všech pěti."* Klec se posouvá celá, takže dál,
        //    než ujde nejpomalejší z ní, jít nemůže — jinak zůstane roh prázdný.
        //    Tady má jeden roh MA 2, ostatní 6 ⇒ strop jsou DVĚ pole.
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 10, 7, movement: 6, id: 1)   // nosič
            ->addPlayer(TeamSide::HOME, 9, 6, movement: 2, id: 2)    // ⭐ nejpomalejší roh
            ->addPlayer(TeamSide::HOME, 9, 8, movement: 6, id: 3)
            ->addPlayer(TeamSide::HOME, 11, 6, movement: 6, id: 4)
            ->addPlayer(TeamSide::HOME, 11, 8, movement: 6, id: 5)
            // ⭐ Soupeř musí být V DOSAHU (MA 6 + 2 GFI = 8 polí), jinak by
            //    podle rozhodnutí uživatele z 12.09. platila přednost běhu
            //    s míčem a strop klece by se vůbec neuplatnil.
            ->addPlayer(TeamSide::AWAY, 16, 7, movement: 6, id: 6)
            ->withBallCarried(1)
            ->build();
        // Rohy už jednaly ⇒ rozhoduje se jen o nosiči.
        foreach ([2, 3, 4, 5] as $id) {
            $state = $state->withPlayer(
                $state->requirePlayer($id)->withHasActed(true)->withHasMoved(true),
            );
        }

        $rules = PravidlaHry::nove();

        // SEBEKONTROLA: nosič se OPRAVDU může dostat dál než o jedno pole.
        $daleko = array_filter(
            $rules->getValidMoveTargets($state, 1),
            static fn(array $t) => max(abs($t['x'] - 10), abs($t['y'] - 7)) > 2,
        );
        self::assertNotSame(
            [],
            $daleko,
            'fixtura je vadná: nosič se dál než o dvě pole nedostane, strop by nic neznamenal',
        );

        $decision = (new LearningAICoach())->decideAction($state, $rules);

        self::assertSame(ActionType::MOVE, $decision['action']);
        $krok = max(abs(Raw::int($decision['params'], 'x') - 10), abs(Raw::int($decision['params'], 'y') - 7));
        // ⭐ Upřesněno uživatelem 12.09.: nejpomalejší klec nezastaví — dožene
        //    ji přes GFI, jen se aktivuje poslední, protože to je riziko.
        //    Strop je tedy MA nejpomalejšího + 2 pole na GFI.
        self::assertLessThanOrEqual(
            4,
            $krok,
            sprintf('nosič skočil o %d pole; nejpomalejší roh ujde 2 a s GFI 4', $krok),
        );
    }

    public function testCarrierWithoutACageStillSprints(): void
    {
        // ⭐ POZITIVNÍ KONTROLA OBRÁCENĚ: pokuta se smí projevit JEN tehdy,
        //    když klec existuje. Bez rohů se nosič pohybuje jako dřív —
        //    jinak bych zpomalil hru všude, ne jen v kleci.
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 10, 7, movement: 6, id: 1)
            ->addPlayer(TeamSide::AWAY, 24, 1, id: 6)
            ->withBallCarried(1)
            ->build();

        $decision = (new LearningAICoach())->decideAction($state, PravidlaHry::nove());

        self::assertSame(ActionType::MOVE, $decision['action']);
        $krok = max(abs(Raw::int($decision['params'], 'x') - 10), abs(Raw::int($decision['params'], 'y') - 7));
        self::assertGreaterThan(
            1,
            $krok,
            'bez klece nemá co nosiče brzdit — pokuta se pouští i tam, kde nemá',
        );
    }

    public function testCarrierNeverStepsNextToAnOpponent(): void
    {
        // ⛔⛔ Uživatel 12.09.: „a postavit nosiče vedle soupeře nesmíme už vůbec."
        //    Nosič má před sebou soupeře na (12,7). Postup vpřed k němu je
        //    bodově lákavý (blíž ke koncové zóně), ale skončit v jeho zóně
        //    zachycení znamená blok, sražení a ztrátu míče.
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 10, 7, movement: 6, id: 1)
            ->addPlayer(TeamSide::AWAY, 12, 7, id: 2)
            ->withBallCarried(1)
            ->build();

        $rules = PravidlaHry::nove();

        // SEBEKONTROLA: pole vedle soupeře jsou vůbec dosažitelná.
        $vedle = array_filter(
            $rules->getValidMoveTargets($state, 1),
            static fn(array $t) => max(abs($t['x'] - 12), abs($t['y'] - 7)) === 1,
        );
        self::assertNotSame(
            [],
            $vedle,
            'fixtura je vadná: vedle soupeře se nedá stoupnout, zákaz by nic neznamenal',
        );

        $decision = (new LearningAICoach())->decideAction($state, $rules);

        self::assertSame(ActionType::MOVE, $decision['action']);
        $odstup = max(abs(Raw::int($decision['params'], 'x') - 12), abs(Raw::int($decision['params'], 'y') - 7));
        self::assertGreaterThan(
            1,
            $odstup,
            sprintf(
                'nosič skončil na (%d,%d), tedy vedle soupeře',
                Raw::int($decision['params'], 'x'),
                Raw::int($decision['params'], 'y'),
            ),
        );
    }

    public function testPickingUpTheBallBeatsAnyRiskFreeMove(): void
    {
        // ⭐ Uživatel 12.09.: „dej prioritu tahu zvednutí míče před ostatními
        //    pohyby bez rizika." Míč leží volně; hráč 2 na něj dosáhne, a
        //    zároveň by mohl bez rizika zaujmout roh u spoluhráče. Zvednutí
        //    musí vyhrát — bez míče není co vozit v kleci.
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 10, 7, movement: 6, id: 1)
            ->addPlayer(TeamSide::HOME, 12, 7, movement: 6, id: 2)
            ->addPlayer(TeamSide::AWAY, 24, 1, id: 3)
            ->withBallOnGround(13, 8)
            ->build();
        $state = $state->withPlayer(
            $state->requirePlayer(1)->withHasActed(true)->withHasMoved(true),
        );

        $rules = PravidlaHry::nove();
        $decision = (new LearningAICoach())->decideAction($state, $rules);

        self::assertSame(ActionType::MOVE, $decision['action']);
        self::assertSame(13, Raw::int($decision['params'], 'x'), 'nešel pro míč');
        self::assertSame(8, Raw::int($decision['params'], 'y'), 'nešel pro míč');
    }

    public function testUncontestedBallIsPickedUpByTheSpecialist(): void
    {
        // ⭐⭐ Uživatel 12.09.: „pokud je míč na zemi a nejsou kolem soupeři —
        //    musí runner nebo thrower k míči a zvednout = nejen v prvním kole,
        //    nej priorita." A důvod dodal taky: *„dokud neneseme míč, nemůžeme
        //    dát TD."*
        //    Oba hráči na míč dosáhnou stejně; jeden má Sure Hands, tedy je to
        //    ten, kdo míč udrží. (Positional name builder nastavit neumí,
        //    proto se tu testuje ta větev přes dovednost.)
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 11, 7, movement: 6, id: 1)
            ->addPlayer(
                TeamSide::HOME,
                15,
                7,
                movement: 6,
                id: 2,
                skills: [\App\Enum\SkillName::SureHands],
            )
            ->addPlayer(TeamSide::AWAY, 24, 1, id: 3)
            ->withBallOnGround(13, 7)
            ->build();

        $rules = PravidlaHry::nove();

        // SEBEKONTROLA: na míč dosáhnou OBA, jinak by volba nic neznamenala.
        foreach ([1, 2] as $id) {
            $cile = array_filter(
                $rules->getValidMoveTargets($state, $id),
                static fn(array $t) => $t['x'] === 13 && $t['y'] === 7,
            );
            self::assertNotSame([], $cile, "fixtura je vadná: hráč {$id} na míč nedosáhne");
        }

        $decision = (new LearningAICoach())->decideAction($state, $rules);

        self::assertSame(ActionType::MOVE, $decision['action']);
        self::assertSame(
            2,
            $decision['params']['playerId'],
            'pro nekrytý míč šel někdo jiný než specialista',
        );
        self::assertSame(13, Raw::int($decision['params'], 'x'));
        self::assertSame(7, Raw::int($decision['params'], 'y'));
    }

    public function testRiskIsPricedByWhoTakesIt(): void
    {
        // ⛔⛔ Uživatel 12.09.: „proč trpaslík dělá dodge? to nemá dělat — je to
        //    trpaslík", a dodal: „má ho zastavit, že je dodge hodně nebezpečný
        //    pro něj."
        //    Do 12.09. stál dodge paušálních 0,15 bez ohledu na to, kdo ho dělá:
        //    trpaslík s AG 2 (šance 33 %) platil stejně jako elf s AG 4 (67 %).
        //    Nabídka přitom `successChance` nese a AG v ní už je.
        //
        //    Fixtura: dva naši hráči ve stejné situaci — každý má vedle sebe
        //    soupeře, takže oba musí dodgovat. Liší se JEN agilitou.
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 3, movement: 6, agility: 2, id: 1)   // trpaslík
            ->addPlayer(TeamSide::AWAY, 6, 3, id: 2)
            ->addPlayer(TeamSide::HOME, 5, 11, movement: 6, agility: 4, id: 3)  // elf
            ->addPlayer(TeamSide::AWAY, 6, 11, id: 4)
            ->withBallOffPitch()
            ->build();

        $rules = PravidlaHry::nove();

        // SEBEKONTROLA: oba opravdu musí dodgovat, a šance se liší.
        $sance = [];
        foreach ([1, 3] as $id) {
            $cile = $rules->getValidMoveTargets($state, $id);
            $sanceCest = array_column($cile, 'successChance');
            if ($sanceCest === []) {
                self::fail("fixtura je vadná: hráč {$id} nemá kam");
            }
            $sance[$id] = max($sanceCest);
        }
        self::assertLessThan(
            $sance[3],
            $sance[1],
            'fixtura je vadná: trpaslík nemá horší šanci než elf, není co rozlišovat',
        );

        // ⭐ Porovnávají se POHYBY, ne celé rozhodnutí: v téhle pozici je
        //    k dispozici i blok a ten by měření přebil. Měří se tedy přesně
        //    to, co se změnilo — cena rizika v ohodnocení pohybu.
        $ai = new LearningAICoach();
        $build = new \ReflectionMethod(LearningAICoach::class, 'buildScoredAction');
        $skore = [];
        foreach ([1, 3] as $id) {
            $b = $build->invoke($ai, $state, $rules, ActionType::MOVE, $id, TeamSide::HOME, 0.0);
            self::assertNotNull($b, "fixtura je vadná: hráč {$id} nemá postavený pohyb");
            $skore[$id] = Raw::toFloat(Raw::toMap($b, 'akce')['score'] ?? null, 'score');
        }

        self::assertLessThan(
            $skore[3],
            $skore[1],
            sprintf(
                'pohyb trpaslíka (%d %%, skóre %.2f) není horší než elfův (%d %%, skóre %.2f) -- riziko se pořád oceňuje paušálem',
                $sance[1],
                $skore[1],
                $sance[3],
                $skore[3],
            ),
        );
    }

    public function testCleanCornerBeatsDirtyOne(): void
    {
        // ⚠️ Uživatel 12.09.: „špinavý roh — soused se soupeřem."
        //    Měřením vyšlo, že ani jedno z 13 kol, která začala s klecí,
        //    neskončilo se čtyřmi ČISTÝMI rohy — kouč mezi rohy nerozlišoval.
        //    Nosič na (10,7); roh (11,6) má vedle sebe soupeře na (12,5),
        //    roh (9,8) je čistý. Pomocník stojí stejně daleko od obou.
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 10, 7, movement: 6, id: 1)
            ->addPlayer(TeamSide::HOME, 10, 12, movement: 6, id: 2)
            ->addPlayer(TeamSide::AWAY, 12, 5, id: 3)
            ->withBallCarried(1)
            ->build();
        $state = $state->withPlayer(
            $state->requirePlayer(1)->withHasActed(true)->withHasMoved(true),
        );

        $decision = (new LearningAICoach())->decideAction($state, PravidlaHry::nove());

        self::assertSame(ActionType::MOVE, $decision['action']);
        $vzdalenostOdSoupere = max(abs(Raw::int($decision['params'], 'x') - 12), abs(Raw::int($decision['params'], 'y') - 5));
        self::assertGreaterThan(
            1,
            $vzdalenostOdSoupere,
            sprintf(
                'kouč zaujal roh (%d,%d), který má soupeře vedle sebe',
                Raw::int($decision['params'], 'x'),
                Raw::int($decision['params'], 'y'),
            ),
        );
    }

    public function testBallIsPickedUpByTheBetterAgilityPlayer(): void
    {
        // ⛔⛔ Měřením 12.09. vyšlo, že kouč pro míč jde v 56 z 56 případů --
        //    rozhodování bylo v pořádku. Míč přesto ležel volně v 71 kolech
        //    z 245, protože se zvednutí NEDAŘILO: je to hod na obratnost
        //    a u AG 2 vychází na 33 %. Cena selhání je přitom turnover.
        //    ⇒ Mezi dvěma kandidáty musí jít ten, kdo má lepší šanci.
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 11, 7, movement: 6, agility: 2, id: 1)
            ->addPlayer(TeamSide::HOME, 15, 7, movement: 6, agility: 4, id: 2)
            ->addPlayer(TeamSide::AWAY, 24, 1, id: 3)
            ->withBallOnGround(13, 7)
            ->build();

        $rules = PravidlaHry::nove();

        // SEBEKONTROLA: na míč dosáhnou OBA, jinak by volba nic neznamenala.
        foreach ([1, 2] as $id) {
            $cile = array_filter(
                $rules->getValidMoveTargets($state, $id),
                static fn(array $t) => $t['x'] === 13 && $t['y'] === 7,
            );
            self::assertNotSame([], $cile, "fixtura je vadná: hráč {$id} na míč nedosáhne");
        }

        $decision = (new LearningAICoach())->decideAction($state, $rules);

        self::assertSame(
            2,
            $decision['params']['playerId'],
            'pro míč šel hráč s AG 2 (33 %) místo hráče s AG 4 (67 %)',
        );
        self::assertSame(13, Raw::int($decision['params'], 'x'));
        self::assertSame(7, Raw::int($decision['params'], 'y'));
    }

    public function testCarrierPicksSpaceWhereTheCageCanBeClean(): void
    {
        // ⭐⭐ Uživatel 12.09.: „kolem rohů nesmí být sousedi soupeři" a
        //    „může se posunout i do boku, nejen čistě dopředu."
        //    ⇒ Nosič si nevybírá pole pro sebe, ale MÍSTO PRO CELOU KLEC.
        //    Vpravo je soupeř, takže rohy tamtoho směru by byly špinavé;
        //    do boku je čisto. Nosič tedy nemá jít rovně k soupeři.
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 10, 7, movement: 6, id: 1)
            ->addPlayer(TeamSide::AWAY, 14, 7, id: 2)
            ->addPlayer(TeamSide::AWAY, 14, 8, id: 3)
            ->addPlayer(TeamSide::AWAY, 14, 6, id: 4)
            ->withBallCarried(1)
            ->build();

        $decision = (new LearningAICoach())->decideAction($state, PravidlaHry::nove());

        self::assertSame(ActionType::MOVE, $decision['action']);
        // Žádný z rohů cílového pole nesmí mít soupeře v sousedství.
        foreach ([[-1, -1], [1, -1], [-1, 1], [1, 1]] as [$dx, $dy]) {
            $rx = Raw::int($decision['params'], 'x') + $dx;
            $ry = Raw::int($decision['params'], 'y') + $dy;
            foreach ([[14, 6], [14, 7], [14, 8]] as [$sx, $sy]) {
                self::assertGreaterThan(
                    1,
                    max(abs($rx - $sx), abs($ry - $sy)),
                    sprintf(
                        'roh (%d,%d) cílového pole (%d,%d) má soupeře vedle sebe',
                        $rx,
                        $ry,
                        Raw::int($decision['params'], 'x'),
                        Raw::int($decision['params'], 'y'),
                    ),
                );
            }
        }
    }
}
