<?php

declare(strict_types=1);

namespace App\Engine;

use App\DTO\GameState;
use App\ValueObject\Raw;
use App\DTO\MatchPlayerDTO;
use App\Enum\ActionType;
use App\Enum\GamePhase;
use App\Enum\PassRange;
use App\Enum\PlayerState;
use App\Enum\SkillName;
use App\Enum\TeamSide;
use App\ValueObject\Position;

/**
 * @phpstan-type MoveTarget array{x: int, y: int, dodges: int, gfis: int, successChance: int, path: list<array{x: int, y: int, dodge: bool, gfi: bool, dodgeTarget: int}>}
 */
final class RulesEngine
{
    /**
     * ⭐ BALIK G 24.09.2026: kolik hracu smi stat na hristi.
     * Soupiska ma az `RosterValidator::MAX_PLAYERS` = 16, na hriste jich
     * smi 11 -- r. 308-309. Zbytek ceka v rezervach (lavicka).
     * ⚠️ Pravidla znaji vyjimky (napr. karta "GASSY ERUPTION", r. 4723,
     * ktera dovoli 11 prekrocit) -- ty v enginu nejsou, takze strop je tvrdy.
     */
    public const int MAX_PLAYERS_ON_PITCH = 11;

    private readonly TacklezoneCalculator $tzCalc;
    private readonly Pathfinder $pathfinder;

    public function __construct(
        ?TacklezoneCalculator $tzCalc = null,
        ?Pathfinder $pathfinder = null,
    ) {
        $this->tzCalc = $tzCalc ?? new TacklezoneCalculator();
        $this->pathfinder = $pathfinder ?? new Pathfinder($this->tzCalc);
    }

    /**
     * Čeká otázka kouči s odpovědí ano/ne (`use`) uprostřed akce (Diving Catch, Juggernaut, Wrestle, Piling On): smí
     * přijít jen odpověď, a to s booleanem. P339 (10. 12. 2026): dřív čtyři kopie téhož výrazu ve `validate`.
     *
     * @param array<string, mixed> $params
     * @return list<string>
     */
    private function odpovedAnoNe(ActionType $odpoved, string $otazka, ActionType $action, array $params): array
    {
        if ($action !== $odpoved) {
            return ["Must answer the {$otazka} first"];
        }

        return is_bool($params['use'] ?? null) ? [] : ['use must be a boolean'];
    }

    /**
     * Validate whether an action is legal in the current game state.
     *
     * @param array<string, mixed> $params
     * @return list<string> List of validation errors (empty = valid)
     */
    public function validate(GameState $state, ActionType $action, array $params): array
    {
        $errors = [];

        // 30.10.2026: otázka na Diving Catch má přednost úplně před vším — stav je okamžik otázky uprostřed
        //   akce (P294 5a; může nést i jiné čekající volby) a po odpovědi se akce přehraje z výchozího stavu.
        if ($state->getPendingDivingCatch() !== null) {
            return $this->odpovedAnoNe(ActionType::RESOLVE_DIVING_CATCH, 'Diving Catch question', $action, $params);
        }
        if ($action === ActionType::RESOLVE_DIVING_CATCH) {
            return ['No pending Diving Catch question'];
        }
        // P309: Juggernaut v blitzu — Both Down brát jako Pushed? Stejně přednostně (přehrání akce po odpovědi).
        if ($state->getPendingJuggernaut() !== null) {
            return $this->odpovedAnoNe(ActionType::RESOLVE_JUGGERNAUT, 'Juggernaut question', $action, $params);
        }
        if ($action === ActionType::RESOLVE_JUGGERNAUT) {
            return ['No pending Juggernaut question'];
        }
        // P312: Wrestle a Side Step — stejně přednostně; pole Side Step jen z nabídnutých.
        if ($state->getPendingWrestle() !== null) {
            return $this->odpovedAnoNe(ActionType::RESOLVE_WRESTLE, 'Wrestle question', $action, $params);
        }
        if ($action === ActionType::RESOLVE_WRESTLE) {
            return ['No pending Wrestle question'];
        }
        $sideStep = $state->getPendingSideStep();
        if ($sideStep !== null) {
            if ($action !== ActionType::RESOLVE_SIDE_STEP) {
                return ['Must answer the Side Step question first'];
            }
            if (is_bool($params['use'] ?? null) === false) {
                return ['use must be a boolean'];
            }
            if ($params['use'] === false) {
                return [];
            }
            foreach ($sideStep->getSquares() as $p) {
                if (($params['x'] ?? null) === $p->getX() && ($params['y'] ?? null) === $p->getY()) {
                    return [];
                }
            }

            return ['Side Step square not offered'];
        }
        if ($action === ActionType::RESOLVE_SIDE_STEP) {
            return ['No pending Side Step question'];
        }
        // P310: Piling On — stejně přednostně (přehrání akce po odpovědi).
        if ($state->getPendingPilingOn() !== null) {
            return $this->odpovedAnoNe(ActionType::RESOLVE_PILING_ON, 'Piling On question', $action, $params);
        }
        if ($action === ActionType::RESOLVE_PILING_ON) {
            return ['No pending Piling On question'];
        }
        // P272 (10.11.2026): kam hodit chycenou bombu — stejně přednostně; cíl jen z nabídnutých (legálních) polí.
        $bomba = $state->getPendingBombRethrow();
        if ($bomba !== null) {
            if ($action !== ActionType::RESOLVE_BOMB_RETHROW) {
                return ['Must choose where to throw the caught bomb first'];
            }
            if (is_int($params['targetX'] ?? null) === false || is_int($params['targetY'] ?? null) === false) {
                return ['targetX and targetY must be integers'];
            }
            return $bomba->isTarget($params['targetX'], $params['targetY']) ? [] : ['Bomb cannot be thrown to that square'];
        }
        if ($action === ActionType::RESOLVE_BOMB_RETHROW) {
            return ['No pending bomb rethrow question'];
        }
        // P308: kostka bloku, kterou v tahu AI vybírá obránce-člověk (ř. 633-634) — jen odpověď, jen padlá kostka
        $kostka = $state->getPendingBlockDie();
        if ($kostka !== null) {
            if ($action !== ActionType::RESOLVE_BLOCK_DIE) {
                return ['Must choose the block die first'];
            }
            return $kostka->isFaceIndex($params['faceIndex'] ?? null) ? [] : ['Invalid face index'];
        }
        if ($action === ActionType::RESOLVE_BLOCK_DIE) {
            return ['No pending block die question'];
        }
        // P291: rozhodčí vylučuje hráče kouče-člověka — jen odpověď; volit smí jen to, co tým má
        $rozhodci = $state->getPendingReferee();
        if ($rozhodci !== null) {
            if ($action !== ActionType::RESOLVE_REFEREE) {
                return ['Must answer the referee first'];
            }
            if (is_bool($params['bribe'] ?? null) === false || is_bool($params['argue'] ?? null) === false) {
                return ['bribe and argue must be booleans'];
            }
            if ($params['bribe'] && $rozhodci->canBribe() === false) {
                return ['No bribe available'];
            }
            return $params['argue'] && $rozhodci->canArgue() === false ? ['Head coach was sent off and cannot argue'] : [];
        }
        if ($action === ActionType::RESOLVE_REFEREE) {
            return ['No pending referee question'];
        }
        // P206 (b), review 16.10.: čekající volba o lékárníkovi má přednost před VŠÍM (i před volbou kostky
        //   bloku a výkopem) — jinak by další odložené zranění přepsalo nabídku.
        if ($state->getPendingApothecary() !== null && $action !== ActionType::RESOLVE_APOTHECARY) {
            return ['Must resolve the apothecary choice first'];
        }
        // P224: otázka na Grab přeruší blok před odtlačením — do odpovědi nejde nic jiného
        if ($state->getPendingGrab() !== null && $action !== ActionType::RESOLVE_GRAB) {
            return ['Must answer the Grab question first'];
        }
        // P226: otázka na Stand Firm přeruší blok před odtlačením (i v tahu AI) — do odpovědi nic jiného.
        //   Review P226: s nabídkou lékárníka může čekat naráz (první rána Frenzy zranila, druhá se ptá)
        //   — lékárník (výsledek první rány) má přednost (výš), na Stand Firm se odpovídá potom.
        if ($state->getPendingStandFirm() !== null && $action !== ActionType::RESOLVE_STAND_FIRM
            && $action !== ActionType::RESOLVE_APOTHECARY) {
            return ['Must answer the Stand Firm question first'];
        }

        // Check game phase
        if ($action === ActionType::SETUP_PLAYER || $action === ActionType::END_SETUP || $action === ActionType::AUTO_SETUP) {
            if ($state->getPhase()->isSetup() === false) {
                $errors[] = 'Can only set up players during setup phase';
            }
        } elseif ($action === ActionType::CHOOSE_BLOCK_DIE || $action === ActionType::REROLL_BLOCK) {
            if ($state->getPendingBlock() === null) {
                $errors[] = 'No pending block to resolve';
            }
        } elseif ($action === ActionType::RESOLVE_APOTHECARY) {
            if ($state->getPendingApothecary() === null) {
                $errors[] = 'No pending apothecary choice';
            }
        } elseif ($action === ActionType::RESOLVE_GRAB) {
            if ($state->getPendingGrab() === null) {
                $errors[] = 'No pending Grab question';
            }
        } elseif ($action === ActionType::RESOLVE_STAND_FIRM) {
            if ($state->getPendingStandFirm() === null) {
                $errors[] = 'No pending Stand Firm question';
            } elseif (is_bool($params['use'] ?? null) === false) {
                $errors[] = 'use must be a boolean';
            }
        } elseif ($action === ActionType::RESOLVE_REROLL) {
            if ($state->getPendingReroll() === null) {
                $errors[] = 'No pending reroll to resolve';
            }
        } elseif ($state->getPendingBlock() !== null) {
            $errors[] = 'Must resolve pending block first';
        } elseif ($state->getPendingReroll() !== null) {
            $errors[] = 'Must resolve pending reroll first';
        } elseif ($action !== ActionType::END_TURN) {
            if ($state->getPhase()->isPlayable() === false) {
                $errors[] = 'Game is not in a playable phase';
            }
        }

        if ($errors !== []) {
            return $errors;
        }

        // P210 (16.10.2026): kdo ohlasil blitz, smi uz jen chodit a dat jednu ranu (r. 346-349).
        $declared = $state->getDeclaredBlitzerId();
        if ($declared !== null && isset($params['playerId']) && Raw::int($params, 'playerId') === $declared
            && $action !== ActionType::MOVE && $action !== ActionType::BLITZ) {
            return ['A player who declared a Blitz may only move and make one block'];
        }

        return match ($action) {
            ActionType::MOVE => $this->validateMove($state, $params),
            ActionType::BLOCK => $this->validateBlock($state, $params),
            ActionType::BLITZ => $this->validateBlitz($state, $params),
            ActionType::PASS => $this->validatePass($state, $params),
            ActionType::HAND_OFF => $this->validateHandOff($state, $params),
            ActionType::FOUL => $this->validateFoul($state, $params),
            ActionType::THROW_TEAM_MATE => $this->validateThrowTeamMate($state, $params),
            ActionType::BOMB_THROW => $this->validateBombThrow($state, $params),
            ActionType::HYPNOTIC_GAZE => $this->validateHypnoticGaze($state, $params),
            ActionType::BALL_AND_CHAIN => $this->validateBallAndChain($state, $params),
            ActionType::MULTIPLE_BLOCK => $this->validateMultipleBlock($state, $params),
            ActionType::STAND_PAT => $this->validateStandPat($state, $params),
            ActionType::END_TURN => [],
            ActionType::SETUP_PLAYER => $this->validateSetupPlayer($state, $params),
            ActionType::END_SETUP => $this->validateEndSetup($state),
            ActionType::CHOOSE_BLOCK_DIE => $this->validateChooseBlockDie($state, $params),
            ActionType::REROLL_BLOCK => [],
            ActionType::AUTO_SETUP => [],
            ActionType::RESOLVE_REROLL => [],
            ActionType::RESOLVE_APOTHECARY => [],
            ActionType::RESOLVE_GRAB => $this->validateResolveGrab($state, $params),
            ActionType::RESOLVE_STAND_FIRM => [],
        };
    }

    /**
     * Get available actions for the active team.
     *
     * @return list<array{type: string, playerId?: int}>
     */
    public function getAvailableActions(GameState $state): array
    {
        $actions = [];
        $side = $state->getActiveTeam();

        // 30.10.2026: čekající otázka na Diving Catch — jen odpověď kouče (přednost před vším, viz validate)
        if ($state->getPendingDivingCatch() !== null) {
            return [['type' => ActionType::RESOLVE_DIVING_CATCH->value]];
        }
        // P309: Juggernaut — jen odpověď kouče
        if ($state->getPendingJuggernaut() !== null) {
            return [['type' => ActionType::RESOLVE_JUGGERNAUT->value]];
        }
        // P312: Wrestle / Side Step — jen odpověď kouče
        if ($state->getPendingWrestle() !== null) {
            return [['type' => ActionType::RESOLVE_WRESTLE->value]];
        }
        if ($state->getPendingSideStep() !== null) {
            return [['type' => ActionType::RESOLVE_SIDE_STEP->value]];
        }
        // P310: Piling On — jen odpověď kouče
        if ($state->getPendingPilingOn() !== null) {
            return [['type' => ActionType::RESOLVE_PILING_ON->value]];
        }
        // P272: kam hodit chycenou bombu — jen odpověď kouče
        if ($state->getPendingBombRethrow() !== null) {
            return [['type' => ActionType::RESOLVE_BOMB_RETHROW->value]];
        }
        // P291: rozhodčí — jen odpověď kouče
        if ($state->getPendingReferee() !== null) {
            return [['type' => ActionType::RESOLVE_REFEREE->value]];
        }
        // P308: kostka bloku obránce-člověka v tahu AI — jen odpověď kouče
        if ($state->getPendingBlockDie() !== null) {
            return [['type' => ActionType::RESOLVE_BLOCK_DIE->value]];
        }

        // P206 (b): čekající volba o lékárníkovi — jen odpověď kouče
        if ($state->getPendingApothecary() !== null) {
            return [['type' => ActionType::RESOLVE_APOTHECARY->value]];
        }

        // P224: čekající otázka na Grab — jen odpověď kouče
        if ($state->getPendingGrab() !== null) {
            return [['type' => ActionType::RESOLVE_GRAB->value]];
        }

        // P226: čekající otázka na Stand Firm — jen odpověď kouče
        if ($state->getPendingStandFirm() !== null) {
            return [['type' => ActionType::RESOLVE_STAND_FIRM->value]];
        }

        // When there's a pending block, only block-choice actions are available
        if ($state->getPendingBlock() !== null) {
            $actions[] = ['type' => ActionType::CHOOSE_BLOCK_DIE->value];
            $pending = $state->getPendingBlock();
            if ($pending->isProAvailable() || $pending->isTeamRerollAvailable()) {
                $actions[] = ['type' => ActionType::REROLL_BLOCK->value];
            }
            return $actions;
        }

        if ($state->getPhase()->isPlayable() === true) {
            $teamState = $state->getTeamState($side);

            $declaredId = $state->getDeclaredBlitzerId();
            foreach ($state->getTeamPlayers($side) as $player) {
                // P210 (16.10.2026): ohlaseny blitzujici smi jen chodit (kamkoli) a dat jednu ranu.
                if ($player->getId() === $declaredId) {
                    if ($player->canMove() && $this->canPlayerMoveAnywhere($state, $player)) {
                        $actions[] = ['type' => ActionType::MOVE->value, 'playerId' => $player->getId()];
                    }
                    if ($player->canDeclareNonBlockAction() === true) {
                        $actions[] = ['type' => ActionType::BLITZ->value, 'playerId' => $player->getId()];
                    }
                    continue;
                }
                // ⭐ PHP25: "nic nedelat" se nabizi KAZDEMU, kdo jeste ma co
                //   utratit -- vcetne Ball & Chain.
                // ⛔ OPRAVA 11.09.2026: nejdriv jsem B&C hrace vyradil s tim,
                //   ze "musi jednat". Uzivatel to opravil a pravidla mu davaji
                //   za pravdu: r. 414-427 rikaji *"may perform one Action"* a
                //   *"until all of the players have performed an Action, OR THE
                //   COACH DOES NOT WANT to perform an Action with any more
                //   players"* -- aktivace je dobrovolna pro kazdeho hrace.
                //   Zaznam u Ball & Chain (r. 7809-7810) omezuje jen to, JAKOU
                //   akci hrac smi vzit (*"can only take Move Actions"*), ne
                //   jestli ji vzit MUSI.
                // ⭐ A je to casto nejlepsi tah: neaktivovany Fanatic drzi
                //   misto, dava asistence a ma zonu zachycenі, ale koule se
                //   neroztoci -- takze nemuze vrazit do vlastnich hracu.
                if ($player->canStandPat() === true) {
                    $actions[] = ['type' => ActionType::STAND_PAT->value, 'playerId' => $player->getId()];
                }

                // Ball & Chain players can ONLY use BALL_AND_CHAIN action
                if ($player->hasSkill(SkillName::BallAndChain) === true) {
                    if ($player->canAct() === true) {
                        $actions[] = ['type' => ActionType::BALL_AND_CHAIN->value, 'playerId' => $player->getId()];
                    }
                    continue;
                }

                if ($player->canMove() === true) {
                    // Quick check: can the player move at all? (any adjacent empty square)
                    if ($this->canPlayerMoveAnywhere($state, $player) === true) {
                        $actions[] = ['type' => ActionType::MOVE->value, 'playerId' => $player->getId()];
                    }
                }

                // Block: hráč, který se v tomto kole nepohnul (ř. 674-676), vedle stojícího soupeře
                if ($player->canTakeBlockAction() === true) {
                    $targets = $this->getBlockTargets($state, $player);
                    if ($targets !== []) {
                        $actions[] = ['type' => ActionType::BLOCK->value, 'playerId' => $player->getId()];
                    }
                    // Multiple Block: player with skill and 2+ adjacent enemies
                    // Pila nejde s Multiple Block (`rules_bb2016.txt` r. 8014-8015).
                    if ($player->hasSkill(SkillName::MultipleBlock) && $player->hasSkill(SkillName::Chainsaw) === false && count($targets) >= 2) {
                        $actions[] = ['type' => ActionType::MULTIPLE_BLOCK->value, 'playerId' => $player->getId()];
                    }
                }

                // Hypnotic Gaze: once per turn, player with HypnoticGaze, adjacent opponent
                if ($player->canDeclareNonBlockAction() && $player->hasSkill(SkillName::HypnoticGaze)) {
                    $gazeTargets = $this->getHypnoticGazeTargets($state, $player);
                    if ($gazeTargets !== []) {
                        $actions[] = ['type' => ActionType::HYPNOTIC_GAZE->value, 'playerId' => $player->getId()];
                    }
                }
            }

            // Blitz: once per turn, any unmoved player (excluding B&C). P210: ohlasuje se na zacatku
            //   aktivace -- kdo uz ohlasil pohyb (MOVE), blitz nedostane (r. 346-349, 414-427).
            //   P86: i lezici (r. 676), `canDeclareNonBlockAction`.
            if ($teamState->isBlitzUsedThisTurn() === false) {
                foreach ($state->getTeamPlayers($side) as $player) {
                    if ($player->canDeclareNonBlockAction() && $player->hasMovedThisTurn() === false && $player->hasSkill(SkillName::BallAndChain) === false) {
                        $actions[] = ['type' => ActionType::BLITZ->value, 'playerId' => $player->getId()];
                    }
                }
            }

            // Pass: once per turn, ball carrier (excluding B&C)
            if ($teamState->isPassUsedThisTurn() === false) {
                $ball = $state->getBall();
                if ($ball->isHeld() && $ball->getCarrierId() !== null) {
                    $carrier = $state->getPlayer($ball->getCarrierId());
                    if ($carrier !== null && $carrier->getTeamSide() === $side && $carrier->canAct()
                        && $carrier->hasSkill(SkillName::BallAndChain) === false) {
                        $actions[] = ['type' => ActionType::PASS->value, 'playerId' => $carrier->getId()];
                    }
                }
            }

            // Bomb throw: NESDILI akci Pass (`rules_bb2016.txt` r. 7950-7951) a hrac
            //   se pred hodem nesmi hnout (r. 7953-7954).
            foreach ($state->getTeamPlayers($side) as $player) {
                if ($player->canAct() && $player->hasMovedThisTurn() === false && $player->hasSkill(SkillName::Bombardier)
                    && $player->hasSkill(SkillName::BallAndChain) === false) {
                    $actions[] = ['type' => ActionType::BOMB_THROW->value, 'playerId' => $player->getId()];
                }
            }

            // Hand-off: ball carrier to adjacent teammate (excluding B&C)
            // ⛔ DOPLNENO 11.09.2026 (PHP21): `isHandOffUsedThisTurn` tu
            //   CHYBELO -- hand-off nemel zadny tymovy limit. Podavajici
            //   dostal `hasActed`, ale PRIJEMCE ne, takze smel podat dal
            //   => mic putoval RETEZEM pres cele hriste. BB2016 dava tymu
            //   jednu Hand-off Action za kolo, stejne jako Blitz/Pass/Foul.
            $ball = $state->getBall();
            if ($teamState->isHandOffUsedThisTurn() === false
                && $ball->isHeld() && $ball->getCarrierId() !== null) {
                $carrier = $state->getPlayer($ball->getCarrierId());
                if ($carrier !== null && $carrier->getTeamSide() === $side && $carrier->canAct()
                    && $carrier->hasSkill(SkillName::BallAndChain) === false) {
                    $handOffTargets = $this->getHandOffTargets($state, $carrier);
                    if ($handOffTargets !== []) {
                        $actions[] = ['type' => ActionType::HAND_OFF->value, 'playerId' => $carrier->getId()];
                    }
                }
            }

            // Throw Team-Mate: player with TTM skill adjacent to RightStuff teammate
            if ($teamState->isPassUsedThisTurn() === false) {
                foreach ($state->getTeamPlayers($side) as $player) {
                    if ($player->canDeclareNonBlockAction() === false || $player->hasSkill(SkillName::ThrowTeamMate) === false) {
                        continue;
                    }
                    $ttmTargets = $this->getThrowTeamMateTargets($state, $player);
                    if ($ttmTargets !== []) {
                        $actions[] = ['type' => ActionType::THROW_TEAM_MATE->value, 'playerId' => $player->getId()];
                    }
                }
            }

            // Foul: once per turn, standing player with adjacent prone/stunned enemy (excluding B&C)
            // P316 (24.11.2026): i ležící (ř. 670-676) — `ActionResolver` ho napřed postaví; totéž Pass, Hand-off,
            //   Throw Team-Mate, Hypnotic Gaze (`canDeclareNonBlockAction`). Bomba ne (ř. 7953-7954).
            if ($teamState->isFoulUsedThisTurn() === false) {
                foreach ($state->getTeamPlayers($side) as $player) {
                    if ($player->canDeclareNonBlockAction() && $player->hasSkill(SkillName::BallAndChain) === false) {
                        $foulTargets = $this->getFoulTargets($state, $player);
                        if ($foulTargets !== []) {
                            $actions[] = ['type' => ActionType::FOUL->value, 'playerId' => $player->getId()];
                        }
                    }
                }
            }

            $actions[] = ['type' => ActionType::END_TURN->value];
        }

        if ($state->getPhase()->isSetup() === true) {
            foreach ($state->getTeamPlayers($side) as $player) {
                $actions[] = ['type' => ActionType::SETUP_PLAYER->value, 'playerId' => $player->getId()];
            }
            $actions[] = ['type' => ActionType::AUTO_SETUP->value];
            $actions[] = ['type' => ActionType::END_SETUP->value];
        }

        return $actions;
    }

    /**
     * Get valid move targets for a specific player.
     *
     * @return list<MoveTarget>
     */
    public function getValidMoveTargets(GameState $state, int $playerId): array
    {
        $player = $state->getPlayer($playerId);
        if ($player === null || $player->canMove() === false) {
            return [];
        }

        $moves = $this->pathfinder->findValidMoves($state, $player);
        $targets = [];
        // P86: pod 3 pole se vstává na 4+ (ř. 690-692) -- šance cesty i vstání na místě ho zahrnuje
        $vstani = Pathfinder::sanceVstani($player, $state);

        // PRONE players can always stand in place
        if ($player->getState() === PlayerState::PRONE && $player->getPosition() !== null) {
            $pos = $player->getPosition();
            $targets[] = [
                'x' => $pos->getX(),
                'y' => $pos->getY(),
                'dodges' => 0,
                'gfis' => 0,
                'successChance' => (int) round($vstani * 100),
                'path' => [],
            ];
        }

        foreach ($moves as $path) {
            $dest = $path->getDestination();
            $pathSteps = [];
            foreach ($path->getSteps() as $step) {
                $stepPos = $step->getPosition();
                $pathSteps[] = [
                    'x' => $stepPos->getX(),
                    'y' => $stepPos->getY(),
                    'dodge' => $step->requiresDodge(),
                    'gfi' => $step->isGfi(),
                    'dodgeTarget' => $step->getDodgeTarget(),
                ];
            }
            $chance = $vstani;
            foreach ($path->getSteps() as $step) {
                if ($step->requiresDodge() === true) {
                    $chance *= (7 - $step->getDodgeTarget()) / 6.0;
                }
                if ($step->isGfi() === true) {
                    // OPRAVENO 10. 12. 2026 (P339) -- tady bylo natvrdo 5/6 i za sněhové bouře, kde GFI padá na 1-2
                    //   (`rules_bb2016.txt` ř. 1489-1491) ⇒ AI i nabídka člověku riziko podceňovaly. C++ to mělo správně
                    //   (`gfiSequenceFailProb`). Bez přehozů, jako úhyb výš.
                    $chance *= (7 - GfiRoll::cil($state->getWeather())) / 6.0;
                }
            }
            $targets[] = [
                'x' => $dest->getX(),
                'y' => $dest->getY(),
                'dodges' => $path->getDodgeCount(),
                'gfis' => $path->getGfiCount(),
                'successChance' => (int) round($chance * 100),
                'path' => $pathSteps,
            ];
        }

        return $targets;
    }

    /**
     * @param array<string, mixed> $params
     * @return list<string>
     */
    private function validateMove(GameState $state, array $params): array
    {
        $errors = [];

        if (isset($params['playerId']) === false) {
            $errors[] = 'playerId is required';
            return $errors;
        }

        $playerId = Raw::int($params, 'playerId');
        $player = $state->getPlayer($playerId);

        if ($player === null) {
            $errors[] = "Player {$playerId} not found";
            return $errors;
        }

        if ($player->getTeamSide() !== $state->getActiveTeam()) {
            $errors[] = 'Can only move players from the active team';
            return $errors;
        }

        if ($player->canMove() === false) {
            $errors[] = 'Player cannot move (already moved or not standing)';
            return $errors;
        }

        if (isset($params['x']) === false || isset($params['y']) === false) {
            $errors[] = 'Target position (x, y) is required';
            return $errors;
        }

        $destination = new Position(Raw::int($params, 'x'), Raw::int($params, 'y'));
        if ($destination->isOnPitch() === false) {
            $errors[] = 'Target position is off the pitch';
            return $errors;
        }

        // PRONE player standing in place: no pathfinding needed
        $isProne = $player->getState() === PlayerState::PRONE;
        $isStandInPlace = $isProne && $player->getPosition() !== null && $player->getPosition()->equals($destination);

        if ($isStandInPlace === false) {
            $path = $this->pathfinder->findPathTo($state, $player, $destination);
            if ($path === null) {
                $errors[] = 'No valid path to target position';
            }
        }

        return $errors;
    }

    /**
     * @param array<string, mixed> $params
     * @return list<string>
     */
    private function validateSetupPlayer(GameState $state, array $params): array
    {
        $errors = [];

        if (isset($params['playerId']) === false) {
            $errors[] = 'playerId is required';
            return $errors;
        }

        $playerId = Raw::int($params, 'playerId');
        $player = $state->getPlayer($playerId);

        if ($player === null) {
            $errors[] = "Player {$playerId} not found";
            return $errors;
        }

        if ($player->getTeamSide() !== $state->getActiveTeam()) {
            $errors[] = 'Can only set up players from the active team';
            return $errors;
        }

        if (isset($params['x']) === false || isset($params['y']) === false) {
            $errors[] = 'Position (x, y) is required';
            return $errors;
        }

        $x = Raw::int($params, 'x');
        $y = Raw::int($params, 'y');
        $position = new Position($x, $y);

        if ($position->isOnPitch() === false) {
            $errors[] = 'Position is off the pitch';
            return $errors;
        }

        $side = $player->getTeamSide();
        if ($side === TeamSide::HOME && $x > 12) {
            $errors[] = 'Home team must set up on left half (x <= 12)';
        }
        if ($side === TeamSide::AWAY && $x < 13) {
            $errors[] = 'Away team must set up on right half (x >= 13)';
        }

        $occupant = $state->getPlayerAtPosition($position);
        if ($occupant !== null && $occupant->getId() !== $playerId) {
            $errors[] = 'Position already occupied by another player';
        }

        // ⭐ BALIK G 24.09.2026 -- Sweltering Heat (r. 1477-1481): kdo zkolaboval,
        //   nesmi byt rozestaven pri tomhle vykopu.
        if ($player->isOutNextSetup() === true) {
            $errors[] = 'Player collapsed from Sweltering Heat and may not be set up for this kick-off';
        }

        // ⭐ BALIK G 24.09.2026 -- soupiska smi mit az 16 hracu
        //   (`RosterValidator::MAX_PLAYERS`), ale na hriste jich smi jen 11:
        //   r. 308-309 "Each coach must set up 11 players, or if they can't
        //   field 11 then as many players as they have in Reserves".
        //   Zbytek zustava v rezervach = LAVICKA.
        //   ⚠️ Hrac, ktery uz na hristi STOJI, se smi prestavet -- tim se
        //   pocet nezvysi, takze strop se na nej nevztahuje.
        if ($player->getState()->isOnPitch() === false
            && count($state->getPlayersOnPitch($side)) >= self::MAX_PLAYERS_ON_PITCH) {
            $errors[] = 'Cannot set up more than ' . self::MAX_PLAYERS_ON_PITCH
                . ' players on the pitch (rest stay in Reserves)';
        }

        return $errors;
    }

    /**
     * @param array<string, mixed> $params
     * @return list<string>
     */
    private function validateBlock(GameState $state, array $params): array
    {
        $errors = [];

        if (isset($params['playerId']) === false) {
            return ['playerId is required'];
        }
        if (isset($params['targetId']) === false) {
            return ['targetId is required'];
        }

        $playerId = Raw::int($params, 'playerId');
        $targetId = Raw::int($params, 'targetId');

        $player = $state->getPlayer($playerId);
        if ($player === null) {
            return ["Player {$playerId} not found"];
        }

        if ($player->getTeamSide() !== $state->getActiveTeam()) {
            return ['Can only block with players from the active team'];
        }

        if ($player->canTakeBlockAction() === false) {
            return ['Player cannot block (already acted, moved this turn or not standing)'];
        }

        $target = $state->getPlayer($targetId);
        if ($target === null) {
            return ["Target player {$targetId} not found"];
        }

        if ($target->getTeamSide() === $player->getTeamSide()) {
            return ['Cannot block a friendly player'];
        }

        if ($target->getState()->isOnPitch() === false) {
            return ['Target is not on the pitch'];
        }
        // Blokovat lze jen STOJICIHO hrace (`rules_bb2016.txt` r. 540-541).
        if ($target->getState()->canAct() === false) {
            return ['Can only block a standing player'];
        }

        $playerPos = $player->getPosition();
        $targetPos = $target->getPosition();

        if ($playerPos === null || $targetPos === null) {
            return ['Players must be on the pitch'];
        }

        if ($playerPos->distanceTo($targetPos) !== 1) {
            $errors[] = 'Target must be adjacent to block';
        }

        return $errors;
    }

    /**
     * @param array<string, mixed> $params
     * @return list<string>
     */
    private function validateBlitz(GameState $state, array $params): array
    {
        $errors = [];

        if (isset($params['playerId']) === false) {
            return ['playerId is required'];
        }
        $playerId = Raw::int($params, 'playerId');

        $player = $state->getPlayer($playerId);
        if ($player === null) {
            return ["Player {$playerId} not found"];
        }

        if ($player->getTeamSide() !== $state->getActiveTeam()) {
            return ['Can only blitz with players from the active team'];
        }

        // P86: i ležící, který ještě nejednal (vstane na začátku akce, ř. 670-676)
        if ($player->canDeclareNonBlockAction() === false) {
            return ['Player cannot act'];
        }

        // P210 (16.10.2026): ohlaseny blitzujici uz blitz ma -- jeho rana je soucast teze akce.
        $declared = $state->getDeclaredBlitzerId() === $playerId;
        if ($declared === false) {
            $teamState = $state->getTeamState($player->getTeamSide());
            if ($teamState->isBlitzUsedThisTurn() === true) {
                return ['Blitz already used this turn'];
            }
            // Blitz se ohlasuje na zacatku aktivace; kdo ohlasil pohyb, z neho blitz neudela.
            // OPRAVENO 11.11.2026 (P296) -- stalo tu `hasMoved()` ("pohyb ukoncen"): po dilcim kroku nebo
            //   prehozenem uhybu sel blitz ohlasit uprostred pohybu (r. 420-422: akce se ohlasuje napred).
            if ($player->hasMovedThisTurn() === true) {
                return ['A player who has moved cannot declare a Blitz'];
            }
            if ($player->hasSkill(SkillName::BallAndChain) === true) {
                return ['Ball & Chain can only move'];
            }
        }

        // Ohlaseni bez cile (r. 346-349: cil se nerika, rana je volitelna).
        if (isset($params['targetId']) === false) {
            return $declared ? ['Blitz already declared'] : [];
        }
        $targetId = Raw::int($params, 'targetId');

        $target = $state->getPlayer($targetId);
        if ($target === null) {
            return ["Target player {$targetId} not found"];
        }

        if ($target->getTeamSide() === $player->getTeamSide()) {
            return ['Cannot blitz a friendly player'];
        }

        if ($target->getState()->isOnPitch() === false) {
            return ['Target is not on the pitch'];
        }
        // Blokovat lze jen STOJICIHO hrace (`rules_bb2016.txt` r. 540-541).
        if ($target->getState()->canAct() === false) {
            return ['Can only block a standing player'];
        }

        return $errors;
    }

    /**
     * Cíle akce Block (i Multiple Block): sousední stojící soupeři hráče, který akci Block
     * vzít smí. Nabídka odpovídá validaci -- obojí stojí na `canTakeBlockAction()`.
     * OPRAVENO 09.10.2026 (review P186, L2): tahle funkce sloužila i výběru cíle Blitzu po
     * pohybu, proto měla vlastní kopii podmínky Jump Up a zákaz po pohybu
     * (`rules_bb2016.txt` ř. 674-676) v ní chyběl -- web po MOVE v režimu "block" cíle
     * nabídl a server BLOCK odmítl. Cíle rány v Blitzu dává `getBlitzTargets()`.
     *
     * @return list<MatchPlayerDTO>
     */
    public function getBlockTargets(GameState $state, MatchPlayerDTO $player): array
    {
        return $player->canTakeBlockAction() ? $this->adjacentStandingEnemies($state, $player) : [];
    }

    /**
     * Cíle rány v Blitzu z pole, kde hráč právě stojí -- i po pohybu (ř. 347-350: "He may
     * make one block during the move"). Podmínky hráče a týmu jsou tytéž jako ve
     * `validateBlitz` (ř. 351-352: jeden Blitz za kolo).
     *
     * @return list<MatchPlayerDTO>
     */
    public function getBlitzTargets(GameState $state, MatchPlayerDTO $player): array
    {
        $declared = $state->getDeclaredBlitzerId() === $player->getId();   // P210: ohlášený blitz
        if ($player->canDeclareNonBlockAction() === false || ($declared === false && ($player->hasMovedThisTurn()
                || $state->getTeamState($player->getTeamSide())->isBlitzUsedThisTurn()))) {
            return [];   // bez ohlášení: blitz jen na začátku aktivace (P210)
        }

        return $this->adjacentStandingEnemies($state, $player);
    }

    /**
     * P227: pole, ze kterych hrac `$attackerId` po dobehu blitzu na jednotlive cile blokuje -- tatez, ktera
     * vybere `BlitzHandler::resolve` (`BlitzHandler::poleDopadu`). Sousedi-li uz, jeho pole; null = na
     * sousedni pole cile nedojde (blok se pak nekona). Pathfinder bezi jednou pro vsechny cile
     * (review 29.10.: po jednom cili to byl ~10x pomalejsi vypocet, viz `LearningAICoach::buildBlitzAction`).
     *
     * @param list<MatchPlayerDTO> $targets
     * @return array<int, ?Position> podle id cile
     */
    public function blitzLandingSquares(GameState $state, int $attackerId, array $targets): array
    {
        $attacker = $state->getPlayer($attackerId);
        $from = $attacker?->getPosition();
        $moves = null;
        $out = [];
        foreach ($targets as $target) {
            $to = $target->getPosition();
            $out[$target->getId()] = $attacker === null || $from === null || $to === null
                ? null
                : Action\BlitzHandler::poleRany($this->pathfinder, $state, $attacker, $to, $moves);
        }

        return $out;
    }

    /**
     * Blokovat lze jen STOJICIHO hrace (`rules_bb2016.txt` r. 540-541) na sousednim poli.
     *
     * @return list<MatchPlayerDTO>
     */
    private function adjacentStandingEnemies(GameState $state, MatchPlayerDTO $player): array
    {
        $pos = $player->getPosition();
        if ($pos === null) {
            return [];
        }

        $targets = [];
        foreach ($state->getPlayersOnPitch($player->getTeamSide()->opponent()) as $enemy) {
            $enemyPos = $enemy->getPosition();
            if ($enemyPos !== null && $pos->distanceTo($enemyPos) === 1 && $enemy->getState()->canAct()) {
                $targets[] = $enemy;
            }
        }

        return $targets;
    }

    /**
     * @param array<string, mixed> $params
     * @return list<string>
     */
    private function validatePass(GameState $state, array $params): array
    {
        if (isset($params['playerId']) === false) {
            return ['playerId is required'];
        }
        if (isset($params['targetX']) === false || isset($params['targetY']) === false) {
            return ['Target position (targetX, targetY) is required'];
        }

        $playerId = Raw::int($params, 'playerId');
        $player = $state->getPlayer($playerId);

        if ($player === null) {
            return ["Player {$playerId} not found"];
        }

        if ($player->getTeamSide() !== $state->getActiveTeam()) {
            return ['Can only pass with players from the active team'];
        }

        if ($player->canDeclareNonBlockAction() === false) {
            return ['Player cannot act'];
        }

        // Must be carrying the ball
        $ball = $state->getBall();
        if ($ball->isHeld() === false || $ball->getCarrierId() !== $playerId) {
            return ['Player must be carrying the ball to pass'];
        }

        $teamState = $state->getTeamState($player->getTeamSide());
        if ($teamState->isPassUsedThisTurn() === true) {
            return ['Pass already used this turn'];
        }

        $from = $player->getPosition();
        $target = new Position(Raw::int($params, 'targetX'), Raw::int($params, 'targetY'));

        if ($from === null) {
            return ['Player must be on the pitch'];
        }

        if ($target->isOnPitch() === false) {
            return ['Target position is off the pitch'];
        }

        // OPRAVENO 9.11.2026 (P265) — tady stálo jen pravítko, takže Hail Mary Pass (r. 8164-8169: „any square on
        //   the pitch“) člověk nemohl použít, ač ho PassResolver uměl. Teď stejné místo jako handler.
        $chyba = ThrowTarget::posud($state, $player, $from, $target)['chyba'];

        return $chyba === null ? [] : [$chyba];
    }

    /**
     * @param array<string, mixed> $params
     * @return list<string>
     */
    private function validateHandOff(GameState $state, array $params): array
    {
        if (isset($params['playerId']) === false) {
            return ['playerId is required'];
        }
        if (isset($params['targetId']) === false) {
            return ['targetId is required'];
        }

        $playerId = Raw::int($params, 'playerId');
        $targetId = Raw::int($params, 'targetId');

        $player = $state->getPlayer($playerId);
        if ($player === null) {
            return ["Player {$playerId} not found"];
        }

        if ($player->getTeamSide() !== $state->getActiveTeam()) {
            return ['Can only hand-off with players from the active team'];
        }

        if ($player->canDeclareNonBlockAction() === false) {
            return ['Player cannot act'];
        }

        $ball = $state->getBall();
        if ($ball->isHeld() === false || $ball->getCarrierId() !== $playerId) {
            return ['Player must be carrying the ball to hand-off'];
        }

        $target = $state->getPlayer($targetId);
        if ($target === null) {
            return ["Target player {$targetId} not found"];
        }

        if ($target->getTeamSide() !== $player->getTeamSide()) {
            return ['Can only hand-off to a teammate'];
        }

        if ($target->getState()->canAct() === false) {
            return ['Target must be standing'];
        }

        $playerPos = $player->getPosition();
        $targetPos = $target->getPosition();

        if ($playerPos === null || $targetPos === null) {
            return ['Players must be on the pitch'];
        }

        if ($playerPos->distanceTo($targetPos) !== 1) {
            return ['Target must be adjacent for hand-off'];
        }

        return [];
    }

    /**
     * Get valid pass targets for a player (all squares in range).
     *
     * @return list<array{x: int, y: int, range: string}>
     */
    public function getPassTargets(GameState $state, MatchPlayerDTO $player, bool $sHailMary = false): array
    {
        // P265 (9.11.2026): pole mimo pravítko s Hail Mary jen na přání volajícího ($sHailMary) — člověk
        //   (MatchService) vždy, kouči AI přes CoachHeuristics::cileHoduProAi (P266) jen jako poslední akci.
        return ThrowTarget::cile($state, $player, $sHailMary);
    }

    /**
     * Get valid hand-off targets (adjacent standing teammates).
     *
     * @return list<MatchPlayerDTO>
     */
    public function getHandOffTargets(GameState $state, MatchPlayerDTO $player): array
    {
        $pos = $player->getPosition();
        if ($pos === null) {
            return [];
        }

        $targets = [];
        foreach ($state->getTeamPlayers($player->getTeamSide()) as $teammate) {
            if ($teammate->getId() === $player->getId()) {
                continue;
            }
            $teammatePos = $teammate->getPosition();
            if ($teammatePos !== null && $pos->distanceTo($teammatePos) === 1 && $teammate->getState()->canAct()) {
                $targets[] = $teammate;
            }
        }

        return $targets;
    }

    /**
     * @param array<string, mixed> $params
     * @return list<string>
     */
    private function validateThrowTeamMate(GameState $state, array $params): array
    {
        if (isset($params['playerId']) === false) {
            return ['playerId is required'];
        }
        if (isset($params['targetId']) === false) {
            return ['targetId is required'];
        }
        if (isset($params['targetX']) === false || isset($params['targetY']) === false) {
            return ['Target position (targetX, targetY) is required'];
        }

        $playerId = Raw::int($params, 'playerId');
        $targetId = Raw::int($params, 'targetId');

        $player = $state->getPlayer($playerId);
        if ($player === null) {
            return ["Player {$playerId} not found"];
        }
        if ($player->getTeamSide() !== $state->getActiveTeam()) {
            return ['Can only throw with players from the active team'];
        }
        if ($player->canDeclareNonBlockAction() === false) {
            return ['Player cannot act'];
        }
        if ($player->hasSkill(SkillName::ThrowTeamMate) === false) {
            return ['Player must have Throw Team-Mate skill'];
        }

        $target = $state->getPlayer($targetId);
        if ($target === null) {
            return ["Target player {$targetId} not found"];
        }
        if ($target->getTeamSide() !== $player->getTeamSide()) {
            return ['Can only throw a teammate'];
        }
        if ($target->hasSkill(SkillName::RightStuff) === false) {
            return ['Target must have Right Stuff skill'];
        }
        if ($target->getState() !== PlayerState::STANDING) {
            return ['Target must be standing'];
        }

        $playerPos = $player->getPosition();
        $targetPos = $target->getPosition();
        if ($playerPos === null || $targetPos === null) {
            return ['Players must be on the pitch'];
        }
        if ($playerPos->distanceTo($targetPos) !== 1) {
            return ['Target must be adjacent'];
        }

        $teamState = $state->getTeamState($player->getTeamSide());
        if ($teamState->isPassUsedThisTurn() === true) {
            return ['Pass/TTM already used this turn'];
        }

        $landing = new Position(Raw::int($params, 'targetX'), Raw::int($params, 'targetY'));
        // ⛔ OPRAVA 21.09.2026: `rules_bb2016.txt` r. 8608-8609 -- u TTM jen rychlá/krátká (ThrowTarget::ttm).
        if (ThrowTarget::ttm($playerPos, $landing) === null) {
            return ['Throw Team-Mate: only quick or short pass range'];
        }

        return [];
    }

    /**
     * Get valid TTM targets (adjacent teammates with Right Stuff).
     *
     * @return list<MatchPlayerDTO>
     */
    public function getThrowTeamMateTargets(GameState $state, MatchPlayerDTO $player): array
    {
        $pos = $player->getPosition();
        if ($pos === null || $player->canDeclareNonBlockAction() === false || $player->hasSkill(SkillName::ThrowTeamMate) === false) {
            return [];
        }

        $targets = [];
        foreach ($state->getTeamPlayers($player->getTeamSide()) as $teammate) {
            if ($teammate->getId() === $player->getId()) {
                continue;
            }
            $teammatePos = $teammate->getPosition();
            if ($teammatePos !== null
                && $pos->distanceTo($teammatePos) === 1
                && $teammate->getState() === PlayerState::STANDING
                && $teammate->hasSkill(SkillName::RightStuff)
            ) {
                $targets[] = $teammate;
            }
        }

        return $targets;
    }

    /**
     * @return list<string>
     */
    private function validateEndSetup(GameState $state): array
    {
        $errors = [];
        $side = $state->getActiveTeam();
        $playersOnPitch = $state->getPlayersOnPitch($side);

        // ⛔⛔ OPRAVENO 24.09.2026 (balik G) -- tady bylo natvrdo `< 11`, zatimco
        //   `SetupHandler::resolveEndSetup` uz pocital `min(11, dostupni)`. Tym,
        //   ktery po zranenich jedenact hracu NEMA, tak neprosel validaci a
        //   rozestaveni neslo ukoncit. Pravidlo r. 308-309 pocita s obema pripady:
        //   "must set up 11 players, or if they can't field 11 then as many
        //   players as they have in Reserves".
        $availablePlayers = 0;
        foreach ($state->getTeamPlayers($side) as $p) {
            if ($p->isOutNextSetup() === true) {
                continue;
            }
            if ($p->getState() === PlayerState::OFF_PITCH || $p->getState()->isOnPitch()) {
                $availablePlayers++;
            }
        }
        $required = min(self::MAX_PLAYERS_ON_PITCH, $availablePlayers);

        if (count($playersOnPitch) < $required) {
            $errors[] = "Need at least {$required} players on the pitch (have "
                . count($playersOnPitch) . ')';
        }

        // ⭐ A horni mez, ktera do ted chybela uplne.
        if (count($playersOnPitch) > self::MAX_PLAYERS_ON_PITCH) {
            $errors[] = 'Cannot have more than ' . self::MAX_PLAYERS_ON_PITCH
                . ' players on the pitch (have ' . count($playersOnPitch) . ')';
        }

        // Check LOS
        $losX = $side === TeamSide::HOME ? 12 : 13;
        $losCount = 0;
        foreach ($playersOnPitch as $player) {
            $pos = $player->getPosition();
            if ($pos !== null && $pos->getX() === $losX) {
                $losCount++;
            }
        }

        if ($losCount < 3) {
            $errors[] = "Need at least 3 players on Line of Scrimmage (have {$losCount})";
        }

        // Check wide zone limits
        $wideTopCount = 0;
        $wideBottomCount = 0;
        foreach ($playersOnPitch as $player) {
            $pos = $player->getPosition();
            if ($pos === null) {
                continue;
            }
            if ($pos->getY() < 4) {
                $wideTopCount++;
            }
            if ($pos->getY() >= 11) {
                $wideBottomCount++;
            }
        }

        if ($wideTopCount > 2) {
            $errors[] = "Maximum 2 players in each wide zone (have {$wideTopCount} in top)";
        }
        if ($wideBottomCount > 2) {
            $errors[] = "Maximum 2 players in each wide zone (have {$wideBottomCount} in bottom)";
        }

        return $errors;
    }

    /**
     * @param array<string, mixed> $params
     * @return list<string>
     */
    private function validateFoul(GameState $state, array $params): array
    {
        if (isset($params['playerId']) === false) {
            return ['playerId is required'];
        }
        if (isset($params['targetId']) === false) {
            return ['targetId is required'];
        }

        $playerId = Raw::int($params, 'playerId');
        $targetId = Raw::int($params, 'targetId');

        $player = $state->getPlayer($playerId);
        if ($player === null) {
            return ["Player {$playerId} not found"];
        }

        if ($player->getTeamSide() !== $state->getActiveTeam()) {
            return ['Can only foul with players from the active team'];
        }

        if ($player->canDeclareNonBlockAction() === false) {
            return ['Player cannot act'];
        }

        $teamState = $state->getTeamState($player->getTeamSide());
        if ($teamState->isFoulUsedThisTurn() === true) {
            return ['Foul already used this turn'];
        }

        $target = $state->getPlayer($targetId);
        if ($target === null) {
            return ["Target player {$targetId} not found"];
        }

        if ($target->getTeamSide() === $player->getTeamSide()) {
            return ['Cannot foul a friendly player'];
        }

        $targetState = $target->getState();
        if ($targetState !== PlayerState::PRONE && $targetState !== PlayerState::STUNNED) {
            return ['Can only foul prone or stunned players'];
        }

        $playerPos = $player->getPosition();
        $targetPos = $target->getPosition();

        if ($playerPos === null || $targetPos === null) {
            return ['Players must be on the pitch'];
        }

        if ($playerPos->distanceTo($targetPos) !== 1) {
            return ['Target must be adjacent to foul'];
        }

        return [];
    }

    /**
     * Quick check if player can move to at least one square (avoids full pathfinding).
     */
    private function canPlayerMoveAnywhere(GameState $state, MatchPlayerDTO $player): bool
    {
        $pos = $player->getPosition();
        if ($pos === null) {
            return false;
        }

        // PRONE players can always "move" (stand in place)
        if ($player->getState() === PlayerState::PRONE) {
            return true;
        }

        // Check if any adjacent square is empty and on pitch
        for ($dx = -1; $dx <= 1; $dx++) {
            for ($dy = -1; $dy <= 1; $dy++) {
                if ($dx === 0 && $dy === 0) {
                    continue;
                }
                $nx = $pos->getX() + $dx;
                $ny = $pos->getY() + $dy;
                if ($nx < 0 || $nx >= Position::PITCH_WIDTH || $ny < 0 || $ny >= Position::PITCH_HEIGHT) {
                    continue;
                }
                $neighbor = new Position($nx, $ny);
                if ($state->getPlayerAtPosition($neighbor) === null) {
                    return true;
                }
            }
        }

        return false;
    }

    /**
     * Get valid foul targets (adjacent prone/stunned enemies).
     *
     * @return list<MatchPlayerDTO>
     */
    public function getFoulTargets(GameState $state, MatchPlayerDTO $player): array
    {
        $pos = $player->getPosition();
        if ($pos === null || $player->canDeclareNonBlockAction() === false) {
            return [];
        }

        $enemySide = $player->getTeamSide()->opponent();
        $targets = [];

        foreach ($state->getPlayersOnPitch($enemySide) as $enemy) {
            $enemyPos = $enemy->getPosition();
            $enemyState = $enemy->getState();
            if ($enemyPos !== null
                && $pos->distanceTo($enemyPos) === 1
                && ($enemyState === PlayerState::PRONE || $enemyState === PlayerState::STUNNED)
            ) {
                $targets[] = $enemy;
            }
        }

        return $targets;
    }

    /**
     * Get valid Hypnotic Gaze targets (adjacent standing enemies).
     *
     * @return list<MatchPlayerDTO>
     */
    public function getHypnoticGazeTargets(GameState $state, MatchPlayerDTO $player): array
    {
        $pos = $player->getPosition();
        if ($pos === null || $player->canDeclareNonBlockAction() === false || $player->hasSkill(SkillName::HypnoticGaze) === false) {
            return [];
        }

        $enemySide = $player->getTeamSide()->opponent();
        $targets = [];

        foreach ($state->getPlayersOnPitch($enemySide) as $enemy) {
            $enemyPos = $enemy->getPosition();
            if ($enemyPos !== null && $pos->distanceTo($enemyPos) === 1 && $enemy->getState() === PlayerState::STANDING) {
                $targets[] = $enemy;
            }
        }

        return $targets;
    }

    /**
     * @param array<string, mixed> $params
     * @return list<string>
     */
    private function validateBombThrow(GameState $state, array $params): array
    {
        if (isset($params['playerId']) === false) {
            return ['playerId is required'];
        }
        if (isset($params['targetX']) === false || isset($params['targetY']) === false) {
            return ['Target position (targetX, targetY) is required'];
        }

        $playerId = Raw::int($params, 'playerId');
        $player = $state->getPlayer($playerId);

        if ($player === null) {
            return ["Player {$playerId} not found"];
        }
        if ($player->getTeamSide() !== $state->getActiveTeam()) {
            return ['Can only bomb throw with players from the active team'];
        }
        if ($player->canAct() === false) {
            return ['Player cannot act'];
        }
        if ($player->hasSkill(SkillName::Bombardier) === false) {
            return ['Player must have Bombardier skill'];
        }

        // Bomba NESDILI tymovou akci Pass ("does not use the team's Pass Action"),
        //   ale hrac se pred hodem nesmi hnout ani zvednout (`rules_bb2016.txt` r. 7949-7955).
        // OPRAVENO 09.10.2026 (review P186, H1) -- stalo tu `hasMoved()` ("pohyb ukoncen"):
        //   po uhybu / GFI prehozenem v dialogu sel hod bombou i po pohybu.
        if ($player->hasMovedThisTurn() === true) {
            return ['Bombardier may not move before throwing a bomb'];
        }

        $from = $player->getPosition();
        $target = new Position(Raw::int($params, 'targetX'), Raw::int($params, 'targetY'));

        if ($from === null) {
            return ['Player must be on the pitch'];
        }
        if ($target->isOnPitch() === false) {
            return ['Target position is off the pitch'];
        }

        // OPRAVENO 9.11.2026 (P263) — tady stálo jen pravítko (bez vánice a bez Hail Mary, r. 7952-7954).
        $chyba = ThrowTarget::posud($state, $player, $from, $target)['chyba'];

        return $chyba === null ? [] : [$chyba];
    }

    /**
     * STAND_PAT: hrac tymu na tahu se vedome neaktivuje (PHP25). Nabizi ho
     * `getAvailableActions`, takze validace ho musi znat.
     *
     * @param array<string, mixed> $params
     * @return list<string>
     */
    private function validateStandPat(GameState $state, array $params): array
    {
        if (isset($params['playerId']) === false) {
            return ['playerId is required'];
        }
        $playerId = Raw::int($params, 'playerId');
        $player = $state->getPlayer($playerId);
        if ($player === null) {
            return ["Player {$playerId} not found"];
        }
        if ($player->getTeamSide() !== $state->getActiveTeam()) {
            return ['Can only stand pat with players from the active team'];
        }
        if ($player->canStandPat() === false) {
            return ['Player cannot act'];
        }
        return [];
    }

    /**
     * Kdo smí určit kostku čekajícího bloku. `rules_bb2016.txt` ř. 633-634: "The coach of the
     * stronger player picks which block dice is used."
     * OPRAVENO 08.10.2026 (audit parity, nález 5): validace byla prázdná -- `faceIndex` od
     * člověka-útočníka se přijal i tehdy, když vybírá obránce. Vybírá-li strana, kterou vede
     * AI, kostku určí server (`BlockHandler::resolveBlockChoice`) a `faceIndex` se nepřijímá;
     * útočník akcí jen potvrdí hod (a pošle volbu follow-upu).
     *
     * @param array<string, mixed> $params
     * @return list<string>
     */
    private function validateChooseBlockDie(GameState $state, array $params): array
    {
        $pending = $state->getPendingBlock();
        if ($pending === null) {
            return ['No pending block to resolve'];
        }

        if ($state->getPendingBlockChooserSide() === $state->getAiTeam()) {
            return isset($params['faceIndex'])
                ? ["The stronger player's coach picks the block die"]
                : [];
        }

        if (isset($params['faceIndex']) === false) {
            return ['faceIndex is required'];
        }
        $faceIndex = Raw::int($params, 'faceIndex');
        if ($faceIndex < 0 || $faceIndex >= count($pending->getFaces())) {
            return ['Invalid face index'];
        }
        // follow-up volí kouč s kostkou (ř. 608-611); řetězec "false" není ne — jako u Grabu níž
        if (array_key_exists('followUp', $params) && is_bool($params['followUp']) === false) {
            return ['followUp must be a boolean'];
        }

        return [];
    }

    /**
     * P224: odpověď na otázku o Grabu. `use` ne ⇒ běžné odtlačení; `use` ano ⇒ `x`,`y` je jedno
     * z nabízených volných polí vedle obránce (`rules_bb2016.txt` ř. 8149-8150).
     *
     * @param array<string, mixed> $params
     * @return list<string>
     */
    private function validateResolveGrab(GameState $state, array $params): array
    {
        $pending = $state->getPendingGrab();
        if ($pending === null) {
            return ['No pending Grab question'];
        }
        if (is_bool($params['use'] ?? null) === false) {
            return ['use must be a boolean'];
        }
        if (isset($params['followUp']) && is_bool($params['followUp']) === false) {
            return ['followUp must be a boolean'];
        }
        if ($params['use'] === false) {
            return [];
        }
        if (isset($params['x'], $params['y']) === false || is_int($params['x']) === false || is_int($params['y']) === false) {
            return ['x and y are required when using Grab'];
        }
        if ($pending->offers($params['x'], $params['y']) === false) {
            return ['Grab square must be an empty square adjacent to the opponent'];
        }

        return [];
    }

    /**
     * @param array<string, mixed> $params
     * @return list<string>
     */
    private function validateHypnoticGaze(GameState $state, array $params): array
    {
        if (isset($params['playerId']) === false) {
            return ['playerId is required'];
        }
        if (isset($params['targetId']) === false) {
            return ['targetId is required'];
        }

        $playerId = Raw::int($params, 'playerId');
        $targetId = Raw::int($params, 'targetId');

        $player = $state->getPlayer($playerId);
        if ($player === null) {
            return ["Player {$playerId} not found"];
        }
        if ($player->getTeamSide() !== $state->getActiveTeam()) {
            return ['Can only use Hypnotic Gaze with players from the active team'];
        }
        if ($player->canDeclareNonBlockAction() === false) {
            return ['Player cannot act'];
        }
        if ($player->hasSkill(SkillName::HypnoticGaze) === false) {
            return ['Player must have Hypnotic Gaze skill'];
        }

        $target = $state->getPlayer($targetId);
        if ($target === null) {
            return ["Target player {$targetId} not found"];
        }
        if ($target->getTeamSide() === $player->getTeamSide()) {
            return ['Can only gaze at opponents'];
        }
        if ($target->getState() !== PlayerState::STANDING) {
            return ['Target must be standing'];
        }

        $playerPos = $player->getPosition();
        $targetPos = $target->getPosition();

        if ($playerPos === null || $targetPos === null) {
            return ['Players must be on the pitch'];
        }
        if ($playerPos->distanceTo($targetPos) !== 1) {
            return ['Target must be adjacent'];
        }

        return [];
    }

    /**
     * @param array<string, mixed> $params
     * @return list<string>
     */
    private function validateMultipleBlock(GameState $state, array $params): array
    {
        if (isset($params['playerId']) === false) {
            return ['playerId is required'];
        }
        if (isset($params['targetId']) === false) {
            return ['targetId is required'];
        }
        if (isset($params['targetId2']) === false) {
            return ['targetId2 is required'];
        }

        $playerId = Raw::int($params, 'playerId');
        $targetId = Raw::int($params, 'targetId');
        $targetId2 = Raw::int($params, 'targetId2');

        if ($targetId === $targetId2) {
            return ['Cannot block the same player twice'];
        }

        $player = $state->getPlayer($playerId);
        if ($player === null) {
            return ["Player {$playerId} not found"];
        }

        if ($player->getTeamSide() !== $state->getActiveTeam()) {
            return ['Can only block with players from the active team'];
        }

        if ($player->canTakeBlockAction() === false) {
            return ['Player cannot block (already acted, moved this turn or not standing)'];
        }

        if ($player->hasSkill(SkillName::MultipleBlock) === false) {
            return ['Player must have Multiple Block skill'];
        }
        if ($player->hasSkill(SkillName::Chainsaw) === true) {
            return ['Chainsaw cannot be used with Multiple Block'];
        }

        $playerPos = $player->getPosition();
        if ($playerPos === null) {
            return ['Player must be on the pitch'];
        }

        // Validate both targets
        foreach ([$targetId, $targetId2] as $tid) {
            $target = $state->getPlayer($tid);
            if ($target === null) {
                return ["Target player {$tid} not found"];
            }
            if ($target->getTeamSide() === $player->getTeamSide()) {
                return ['Cannot block a friendly player'];
            }
            if ($target->getState()->canAct() === false) {
                return ['Target must be standing'];
            }
            $targetPos = $target->getPosition();
            if ($targetPos === null) {
                return ['Target must be on the pitch'];
            }
            if ($playerPos->distanceTo($targetPos) !== 1) {
                return ['Target must be adjacent to block'];
            }
        }

        return [];
    }

    /**
     * @param array<string, mixed> $params
     * @return list<string>
     */
    private function validateBallAndChain(GameState $state, array $params): array
    {
        if (isset($params['playerId']) === false) {
            return ['playerId is required'];
        }

        $playerId = Raw::int($params, 'playerId');
        $player = $state->getPlayer($playerId);

        if ($player === null) {
            return ["Player {$playerId} not found"];
        }
        if ($player->getTeamSide() !== $state->getActiveTeam()) {
            return ['Can only use Ball & Chain with players from the active team'];
        }
        if ($player->canAct() === false) {
            return ['Player cannot act'];
        }
        if ($player->hasSkill(SkillName::BallAndChain) === false) {
            return ['Player must have Ball & Chain skill'];
        }

        return [];
    }
}
