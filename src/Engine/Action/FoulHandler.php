<?php

declare(strict_types=1);

namespace App\Engine\Action;

use App\DTO\ActionResult;
use App\ValueObject\Raw;
use App\DTO\BallState;
use App\DTO\GameEvent;
use App\DTO\GameState;
use App\Enum\PlayerState;
use App\Enum\SkillName;
use App\Engine\RefereeCall;
use App\Engine\Coach;
use App\Engine\BallResolver;
use App\Engine\DiceRollerInterface;
use App\Engine\InjuryResolver;
use App\Engine\StrengthCalculator;

final class FoulHandler implements ActionHandlerInterface
{
    public function __construct(
        private readonly DiceRollerInterface $dice,
        private readonly InjuryResolver $injuryResolver,
        private readonly BallResolver $ballResolver,
        private readonly StrengthCalculator $strengthCalculator = new StrengthCalculator(),
        // P294 review nález 5: kouč-člověk (strany + odpovědi z přehrání) z ActionResolveru; výchozí = nikdo (testy)
        private readonly Coach $coach = new Coach(),
    ) {}

    /**
     * @param array<string, mixed> $params
     */
    public function resolve(GameState $state, array $params): ActionResult
    {
        $attackerId = Raw::int($params, 'playerId');
        $targetId = Raw::int($params, 'targetId');

        $attacker = $state->getPlayer($attackerId);
        $defender = $state->getPlayer($targetId);

        if ($attacker === null || $defender === null) {
            throw new \InvalidArgumentException('Player not found');
        }

        $attackerPos = $attacker->getPosition();
        $defenderPos = $defender->getPosition();

        if ($attackerPos === null || $defenderPos === null) {
            throw new \InvalidArgumentException('Players must be on pitch');
        }

        if ($attackerPos->distanceTo($defenderPos) !== 1) {
            throw new \InvalidArgumentException('Players must be adjacent to foul');
        }

        // Mark foul used for this turn
        $activeSide = $attacker->getTeamSide();
        $teamState = $state->getTeamState($activeSide);
        $state = $state->withTeamState($activeSide, $teamState->withFoulUsed());

        // Mark attacker as acted
        $state = $state->withPlayer($attacker->withHasActed(true)->withHasMoved(true));

        $events = [];

        // Faul pilou (`rules_bb2016.txt` r. 8006-8008): nejdriv hod na zpetny raz;
        //   na 1 pila zasahne NOSITELE (+3 za vlastni pilu prida resolver) a obet
        //   zustane netknuta. Jinak faul s +3 k brneni.
        $maPilu = $attacker->hasSkill(SkillName::Chainsaw);
        if ($maPilu === true) {
            $events[] = GameEvent::chainsaw($attackerId, $targetId);
            if ($this->dice->rollD6() === 1) {
                $events[] = GameEvent::chainsawKickback($attackerId);
                $injResult = $this->injuryResolver->resolve($state->requirePlayer($attackerId), $this->dice);
                $state = $state->withPlayer($injResult['player']);
                $events = array_merge($events, $injResult['events']);
                if ($injResult['player']->getState()->canAct() === false) {
                    [$state, $events] = $this->ballResolver->handleBallOnPlayerDown($state, $injResult['player'], $events);
                    return ActionResult::turnover($state, $events);
                }
                return ActionResult::success($state, $events);
            }
        }

        // Roll 2xD6 individually for doubles detection
        $die1 = $this->dice->rollD6();
        $die2 = $this->dice->rollD6();
        // ⛔⛔ OPRAVENO 16.09.2026 -- tady byl pausalni `+1` ("prone bonus"), ktery
        //   `rules_bb2016.txt` nezna. Modifikatorem hodu na brneni jsou ASISTENCE
        //   (r. 1843-1850): +1 za kazdeho spoluhrace vedle OBETI, -1 za kazdeho soupere
        //   vedle FAULUJICIHO; nesmi stat v zone soupere, musi mit zony a stat.
        //   Guard se u faulu pouzit nesmi (r. 8161).
        $asistence = $this->strengthCalculator->countFoulAssists($state, $attacker, $defender);
        $modifier = $asistence + ($maPilu ? InjuryResolver::CHAINSAW_ARMOUR_BONUS : 0);

        // ⛔ OPRAVA 21.09.2026: `rules_bb2016.txt` r. 8045-8049 -- "Add 1 to any
        //   Armour roll **or** Injury roll made by a player with this skill when
        //   they make a Foul ... Note that you may **only modify one** of the
        //   dice rolls." Do ted se +1 davalo VZDY na brneni, i kdyz brneni
        //   prorazilo samo -- tim se bonus zahodil.
        //   ⭐ Doktrina uzivatele "vol nejlepsi vysledek" (15.09.): bonus jde na
        //   brneni jen tehdy, kdyz o nem rozhodne; jinak si ho schovame na
        //   zraneni. Rozhodnout se smi az po hodu na brneni -- pravidla nerikaji,
        //   ze se volba hlasi predem.
        $armourValue = $defender->getStats()->getArmour();
        $maDirtyPlayer = $attacker->hasSkill(SkillName::DirtyPlayer);

        $bezBonusu = $die1 + $die2 + $modifier;
        $bonusNaBrneni = $maDirtyPlayer && $bezBonusu <= $armourValue && ($bezBonusu + 1) > $armourValue;
        if ($bonusNaBrneni === true) {
            $modifier++;
        }

        $total = $die1 + $die2 + $modifier;
        $armourBroken = $total > $armourValue;

        // Kdyz se bonus na brneni nepouzil a hod na zraneni bude, patri tam.
        $bonusNaZraneni = ($maDirtyPlayer && $bonusNaBrneni === false) ? 1 : 0;

        $events[] = GameEvent::foulAttempt($attackerId, $targetId, $die1, $die2, $armourValue, $armourBroken, $modifier);

        // Handle armor broken -> injury roll (no Mighty Blow for fouls)
        $dubletNaZraneni = false;
        if ($armourBroken === true) {
            $hasStakes = $attacker->hasSkill(SkillName::Stakes);
            $hasNurglesRot = $attacker->hasSkill(SkillName::NurglesRot);
            $injResult = $this->injuryResolver->resolveInjuryOnly($defender, $this->dice, $bonusNaZraneni, $hasStakes, $hasNurglesRot);
            $defender = $injResult['player'];
            $state = $state->withPlayer($defender);
            $events = array_merge($events, $injResult['events']);
            $dubletNaZraneni = $injResult['dice'][0] === $injResult['dice'][1];
        }

        // ⛔ OPRAVA 21.09.2026: `rules_bb2016.txt` r. 1877-1878 -- "if the Armour
        //   **and/or Injury** roll is a doubles (i.e., two 1s, or two 2s, etc),
        //   the referee has spotted the foul". Do ted se dublet cetl JEN na
        //   brneni, protoze `resolveInjury` vracel pouhy soucet 2D6.
        // OPRAVENO 19.11.2026 (audit parity 08.10., nález 20; C++ foul_handler.cpp totéž) -- Sneaky Git tu
        //   chránil VŽDY. Ř. 8484-8486: „not ejected for rolling doubles on the Armour roll UNLESS THE ARMOUR
        //   ROLL WAS SUCCESSFUL“ ⇒ chrání jen dublet na brnění, které vydrželo; dublet na zranění skill
        //   nezmiňuje (běžné vyloučení ř. 1877-1878) a zranění se hází jen po proraženém brnění.
        $vyloucen = false;
        if (($die1 === $die2 || $dubletNaZraneni) && ($attacker->hasSkill(SkillName::SneakyGit) === false || $armourBroken)) {
            // P287 (10.11.2026): úplatek / Argue the call (RefereeCall, parita s C++ refereeSendOff). Úplatek ⇒ zůstává
            //   a bez turnoveru; protest 6 ⇒ do rezerv, turnover zůstává (ř. 1100-1101).
            // P291: kouče-člověka se rozhodčí zeptá (jen když je co volit; P294 krok 6 přímo v `sendOff`); bez odpovědi
            //   se akce přeruší
            $strana = $attacker->getTeamSide();
            $vyrok = RefereeCall::sendOff($state, $attackerId, $strana, true, $this->dice, $events, kouc: $this->coach);
            $state = $vyrok['state'];
            $vyloucen = $vyrok['outcome'] !== RefereeCall::CANCELLED;
            $doRezerv = $vyrok['outcome'] === RefereeCall::RESERVES;
            if ($vyloucen && $doRezerv === false) {
                $events[] = GameEvent::playerEjected($attackerId);
            }

            // Get fresh attacker from state
            $freshAttacker = $vyloucen ? $state->getPlayer($attackerId) : null;
            if ($freshAttacker !== null) {
                $ejectedPos = $freshAttacker->getPosition();
                $nesl = $state->getBall()->getCarrierId() === $attackerId;

                // OPRAVENO 14.10.2026 (P199, převod C++ P192 review (1)) -- míč se odrážel, když
                //   vyloučený ještě stál na poli: vrátil-li se odrazem zpět, chytil ho a odnesl ze
                //   hřiště. Ř. 1882-1884 + 678-681: hráč je pryč, pak se jeho míč odrazí.
                $state = $state->withPlayer(
                    $freshAttacker->withState($doRezerv ? PlayerState::OFF_PITCH : PlayerState::EJECTED)->withPosition(null),
                );
                if ($nesl && $ejectedPos !== null) {
                    $state = $state->withBall(BallState::onGround($ejectedPos));
                    $bounceResult = $this->ballResolver->resolveBounce($state, $ejectedPos);
                    $events = array_merge($events, $bounceResult['events']);
                    $state = $bounceResult['state'];
                }
            }
        }

        // ⛔ OPRAVENO 16.09.2026 -- vylouceni faulujiciho JE turnover.
        //   r. 1879-1881: "the player taking the Foul Action is sent off ... In addition,
        //   his team suffers a turnover and their turn ends immediately."
        if ($vyloucen === true) {
            return ActionResult::turnover($state->withTurnoverPending(true), $events);
        }

        return ActionResult::success($state, $events);
    }
}
