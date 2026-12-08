<?php

declare(strict_types=1);

namespace App\Tests\Engine;

use App\Engine\ActionResolver;
use App\Engine\FixedDiceRoller;
use App\Engine\RulesEngine;
use App\Enum\ActionType;
use App\Enum\SkillName;
use App\Enum\TeamSide;
use PHPUnit\Framework\TestCase;

/**
 * ⭐ PHP25 (11.09.2026) — „NIC NEDĚLAT" JAKO VOLBA.
 *
 * Uživatel: *„bez balonu můžu stát na TD zóně s předními rohy klece a čekat
 * s celou klecí na poslední tah, kdy nosič provede jeden krok dopředu a dá
 * TD."* ⇒ Pro přední hráče klece je **správný tah žádný tah**, a do dneška
 * to kouč neuměl říct jinak než koncem kola pro CELÝ tým.
 *
 * ⛔⛔ A pro big guye to znamená víc než úsporu pohybu — uživatel:
 * *„pro big guye to navíc znamená se neaktivovat, tak nemusí házet po
 * aktivaci."* Kontrola před akcí *(Bone Head, Really Stupid, Wild Animal,
 * Bloodlust, Take Root)* je důsledek AKTIVACE. Kdo nehraje, nehází.
 */
final class StandPatTest extends TestCase
{
    public function testStandPatCostsNoRollEvenForAReallyStupidBigGuy(): void
    {
        $state = (new GameStateBuilder())
            ->addPlayer(
                TeamSide::HOME,
                5,
                7,
                movement: 6,
                id: 1,
                skills: [SkillName::ReallyStupid],
            )
            ->addPlayer(TeamSide::AWAY, 20, 3, id: 2)
            ->withBallOffPitch()
            ->build();

        // SEBEKONTROLA: hráč na začátku opravdu ještě může jednat.
        self::assertTrue(
            $state->requirePlayer(1)->canAct(),
            'fixtura je vadná: hráč už jednal, volba nehrát nemá co ušetřit',
        );

        // ⛔ KOSTKA BEZ JEDINÉHO HODU: kdyby se sáhlo na kontrolu před akcí,
        //    `FixedDiceRoller` vyhodí výjimku a test spadne.
        $dice = new FixedDiceRoller([]);
        $result = (new ActionResolver($dice))->resolve(
            $state,
            ActionType::STAND_PAT,
            ['playerId' => 1],
        );

        self::assertSame(
            0,
            $dice->getRollCount(),
            'neaktivovaný hráč házel -- to je přesně to, co se nesmí',
        );
        self::assertFalse($result->isTurnover());

        $after = $result->getNewState()->requirePlayer(1);
        self::assertTrue($after->hasActed(), 'hráč zůstal aktivovatelný');
        self::assertTrue($after->hasMoved(), 'hráč zůstal pohyblivý');

        $types = array_map(fn($e) => $e->getType(), $result->getEvents());
        self::assertSame(['stand_pat'], $types);
    }

    public function testPositiveControlTheSameBigGuyDoesRollWhenHeActs(): void
    {
        // ⭐ POZITIVNÍ KONTROLA K PŘEDCHOZÍMU TESTU: nula hodů výš má cenu jen
        //    tehdy, když se nad TOUTÉŽ fixturou dá jednička najít. Tentýž hráč,
        //    tentýž stav, jen místo „nic nedělat" opravdový pohyb ⇒ Really
        //    Stupid se hází.
        $state = (new GameStateBuilder())
            ->addPlayer(
                TeamSide::HOME,
                5,
                7,
                movement: 6,
                id: 1,
                skills: [SkillName::ReallyStupid],
            )
            ->addPlayer(TeamSide::AWAY, 20, 3, id: 2)
            ->withBallOffPitch()
            ->build();

        $dice = new FixedDiceRoller([6, 6, 6, 6, 6, 6]);
        (new ActionResolver($dice))->resolve(
            $state,
            ActionType::MOVE,
            ['playerId' => 1, 'x' => 6, 'y' => 7],
        );

        self::assertGreaterThan(
            0,
            $dice->getRollCount(),
            'měřidlo je vadné: ani skutečná akce big guye nevyvolala hod',
        );
    }

    public function testStandPatIsOfferedOnlyWhileThePlayerCanStillDoSomething(): void
    {
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 7, movement: 6, id: 1)
            ->addPlayer(TeamSide::AWAY, 20, 3, id: 2)
            ->withBallOffPitch()
            ->build();

        $rules = new RulesEngine();
        $offered = fn(\App\DTO\GameState $s) => array_values(array_filter(
            $rules->getAvailableActions($s),
            fn(array $a) => $a['type'] === ActionType::STAND_PAT->value,
        ));

        self::assertCount(1, $offered($state), 'volba nehrát se vůbec nenabídla');

        $done = $state->withPlayer(
            $state->requirePlayer(1)->withHasActed(true)->withHasMoved(true),
        );
        self::assertSame(
            [],
            $offered($done),
            'volba nehrát se nabízí i hráči, který už jednal',
        );
    }

    public function testBallAndChainPlayerMayAlsoBeLeftAlone(): void
    {
        // ⛔ OPRAVENO 11.09.2026 UŽIVATELEM. První verze tvrdila opak — že
        //    Ball & Chain hráč jednat MUSÍ. Pravidla to nikde neříkají:
        //    r. 414-427: „Each player in a team **may** perform one Action per
        //    turn … until all of the players have performed an Action, **or the
        //    coach does not want to perform an Action with any more players**."
        //    ⇒ Aktivace je dobrovolná pro KAŽDÉHO hráče.
        //    Záznam Ball & Chain (r. 7809-7810) omezuje jen to, JAKOU akci smí
        //    vzít („can only take Move Actions"), ne jestli ji vzít musí.
        // ⭐ A uživatel dodal i proč to je strategicky důležité: neaktivovaný
        //    Fanatic drží místo, dává asistence a má zónu zachycení, ale koule
        //    se neroztočí — takže nemůže vrazit do vlastních hráčů.
        $state = (new GameStateBuilder())
            ->addPlayer(
                TeamSide::HOME,
                5,
                7,
                movement: 3,
                id: 1,
                skills: [SkillName::BallAndChain],
            )
            ->addPlayer(TeamSide::AWAY, 20, 3, id: 2)
            ->withBallOffPitch()
            ->build();

        $types = array_column((new RulesEngine())->getAvailableActions($state), 'type');

        self::assertContains(
            ActionType::BALL_AND_CHAIN->value,
            $types,
            'fixtura je vadná: B&C hráči se nenabízí ani jeho vlastní akce',
        );
        self::assertContains(
            ActionType::STAND_PAT->value,
            $types,
            'Ball & Chain hráč nedostal volbu nehrát, kterou podle pravidel má',
        );

        // A když ji vezme, nesmí se roztočit koule ani padnout kostka.
        $dice = new FixedDiceRoller([]);
        $result = (new ActionResolver($dice))->resolve(
            $state,
            ActionType::STAND_PAT,
            ['playerId' => 1],
        );
        self::assertSame(0, $dice->getRollCount(), 'koule se roztočila, ač hráč nehrál');
        self::assertFalse($result->isTurnover());
    }

    /** `RulesEngine` STAND_PAT sam nabizi -- validace na nem nesmi spadnout (UnhandledMatchError). */
    public function testRulesEngineValidatesStandPat(): void
    {
        $state = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, id: 1)
            ->addPlayer(TeamSide::AWAY, 10, 5, id: 2)
            ->build();
        $engine = new \App\Engine\RulesEngine();

        self::assertSame([], $engine->validate($state, ActionType::STAND_PAT, ['playerId' => 1]));
        self::assertNotSame(
            [],
            $engine->validate($state, ActionType::STAND_PAT, ['playerId' => 2]),
            'hrac soupere se neaktivuje za nas',
        );
        self::assertNotSame([], $engine->validate($state, ActionType::STAND_PAT, []));
    }

    /** STAND_PAT se nabizi i LEZICIMU (`canMove`) -- validace ho nesmi odmitnout. */
    public function testRulesEngineValidatesStandPatForPronePlayer(): void
    {
        $state = (new GameStateBuilder())
            ->addPronePlayer(TeamSide::HOME, 5, 5, id: 1)
            ->addPlayer(TeamSide::AWAY, 10, 5, id: 2)
            ->build();
        $engine = new \App\Engine\RulesEngine();

        $nabidnuto = array_filter(
            $engine->getAvailableActions($state),
            fn(array $a) => $a['type'] === ActionType::STAND_PAT->value && ($a['playerId'] ?? null) === 1,
        );
        self::assertNotSame([], $nabidnuto, 'fixtura: lezicimu se STAND_PAT nabizi');
        self::assertSame([], $engine->validate($state, ActionType::STAND_PAT, ['playerId' => 1]));
    }
}
