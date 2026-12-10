<?php

declare(strict_types=1);

namespace App\Tests\Engine;

use App\DTO\GameState;
use App\Engine\ActionResolver;
use App\Engine\FixedDiceRoller;
use App\Engine\RulesEngine;
use App\Enum\ActionType;
use App\Enum\SkillName;
use App\Enum\TeamSide;
use PHPUnit\Framework\Attributes\DataProvider;
use PHPUnit\Framework\TestCase;

/**
 * Akce s ranou, která skončí bez turnoveru, uzavře aktivaci útočníka: „Each player may only perform one Action per
 * turn“ a „a player must finish his Action before another player can take one“ (`rules_bb2016.txt` ř. 423-429).
 * Útočník (pořád aktivní hráč) už nesmí táhnout dál — server mu pohyb nenabídne a web pohyb nemá za otevřený
 * (`GameState::openMovePlayerId`). P339: každé místo, kde akce končí, má svou situaci.
 */
final class BlokUzavreAktivaciTest extends TestCase
{
    /** @return array<string, array{GameState, ActionType, array<string, int|bool>, list<int>}> */
    public static function akce(): array
    {
        $dvaCile = self::dvaCile(...);
        $lezi = (new GameStateBuilder())
            ->addPronePlayer(TeamSide::HOME, 5, 5, skills: [SkillName::JumpUp], id: 1)
            ->addPlayer(TeamSide::AWAY, 6, 5, id: 2)
            ->withBallOffPitch()
            ->build();
        $lezi = $lezi->withTeamState(TeamSide::HOME, $lezi->getTeamState(TeamSide::HOME)->withRerolls(0));
        $vycerpany = $dvaCile([]);
        $vycerpany = $vycerpany->withPlayer($vycerpany->requirePlayer(1)->withMovementRemaining(-2));
        $odpudivy = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, id: 1)
            ->addPlayer(TeamSide::AWAY, 6, 5, skills: [SkillName::FoulAppearance], id: 2)
            ->withBallOffPitch()
            ->build();

        $obycejny = (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, id: 1)
            ->addPlayer(TeamSide::AWAY, 6, 5, id: 2)
            ->withBallOffPitch()
            ->build();

        return [
            // P339 (mutant `$isBlitz &&` → `||` v ukončení rány): akce Block pohyb nemá (ř. 539-540, 675) — Pushed
            'obyčejný blok' => [$obycejny, ActionType::BLOCK, ['targetId' => 2], [3]],
            // oba bloky POW, brnění 3+3 drží
            'Multiple Block' => [$dvaCile([SkillName::MultipleBlock, SkillName::Block]), ActionType::MULTIPLE_BLOCK, ['targetId' => 2, 'targetId2' => 3], [6, 6, 3, 3, 6, 6, 3, 3]],
            // brnění 3+3 drží (ř. 8491-8503)
            'Stab' => [$dvaCile([SkillName::Stab]), ActionType::BLOCK, ['targetId' => 2], [3, 3]],
            // pila 5, brnění 1+1 +3 drží (ř. 7996-8017)
            'pila' => [$dvaCile([SkillName::Chainsaw]), ActionType::BLOCK, ['targetId' => 2], [5, 1, 1]],
            // pila 1 = zpětný ráz, vlastní brnění 1+1 +3 = 5 ≤ AV9 drží ⇒ stojí, bez turnoveru
            'zpětný ráz pily' => [$dvaCile([SkillName::Chainsaw], 9), ActionType::BLOCK, ['targetId' => 2], [1, 1, 1]],
            // Jump Up z lehu: 1 < 2+ a bez přehozu ⇒ blok propadne, hráč leží (ř. 8199-8203)
            'nepovedený Jump Up' => [$lezi, ActionType::BLOCK, ['targetId' => 2], [1]],
            // po dvou GFI už rána v blitzu nemá čím zaplatit (P82)
            'nezaplatitelná rána blitzu' => [$vycerpany, ActionType::BLITZ, ['targetId' => 2], []],
            // Foul Appearance 1 ⇒ rána propadne (ř. 8127-8132); mimo blitz tím akce Block končí
            'Foul Appearance odradil' => [$odpudivy, ActionType::BLOCK, ['targetId' => 2], [1]],
        ];
    }

    /** @param list<SkillName> $skills */
    private static function dvaCile(array $skills, int $armour = 8): GameState
    {
        return (new GameStateBuilder())
            ->addPlayer(TeamSide::HOME, 5, 5, strength: 7, armour: $armour, skills: $skills, id: 1)
            ->addPlayer(TeamSide::AWAY, 6, 5, strength: 3, armour: 7, id: 2)
            ->addPlayer(TeamSide::AWAY, 5, 6, strength: 3, armour: 7, id: 3)
            ->withBallOffPitch()
            ->build();
    }

    /**
     * @param array<string, int|bool> $params
     * @param list<int> $kostky
     */
    #[DataProvider('akce')]
    public function testPoAkciUtocnikDalNetahne(GameState $state, ActionType $akce, array $params, array $kostky): void
    {
        $r = (new ActionResolver(new FixedDiceRoller($kostky)))->resolve($state, $akce, ['playerId' => 1, ...$params]);

        self::assertFalse($r->isTurnover(), 'fixtura: akce má skončit bez turnoveru');
        $s = $r->getNewState();
        self::assertSame(1, $s->getActivePlayerId(), 'fixtura: útočník je pořád aktivní hráč');
        self::assertNull($s->openMovePlayerId(), 'pohyb útočníka zůstal otevřený');
        $pohyby = array_filter(
            (new RulesEngine())->getAvailableActions($s),
            static fn(array $a): bool => $a['type'] === ActionType::MOVE->value && ($a['playerId'] ?? null) === 1,
        );
        self::assertSame([], $pohyby, 'útočníkovi se po akci nabízí pohyb');
    }
}
