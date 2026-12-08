<?php

declare(strict_types=1);

namespace App\Engine;

use App\DTO\GameState;
use App\DTO\MatchPlayerDTO;
use App\Enum\SkillName;
use App\Enum\TeamSide;
use App\ValueObject\Position;

final class TacklezoneCalculator
{
    /**
     * Count enemy tackle zones on a given position.
     */
    /**
     * @param int|null $exceptPlayerId hráč, který se do počtu NEPOČÍTÁ.
     *   ⭐ Kvůli Hypnotic Gaze: `rules_bb2016.txt` r. 8183-8185 chce „-1 for
     *   each opposing tackle zone … **other than the victim's**". Do 11.09.
     *   měl handler vlastní kopii téhle smyčky; výjimka patří sem, aby byl
     *   ten průchod jen jeden.
     */
    public function countTacklezones(
        GameState $state,
        Position $position,
        TeamSide $friendlySide,
        ?int $exceptPlayerId = null,
    ): int {
        $count = 0;
        $enemySide = $friendlySide->opponent();

        foreach ($state->getPlayersOnPitch($enemySide) as $enemy) {
            if ($exceptPlayerId !== null && $enemy->getId() === $exceptPlayerId) {
                continue;
            }
            if ($enemy->getState()->exertsTacklezone() === false) {
                continue;
            }
            if ($enemy->hasLostTacklezones() === true) {
                continue;
            }

            $enemyPos = $enemy->getPosition();
            if ($enemyPos !== null && $position->distanceTo($enemyPos) === 1) {
                $count++;
            }
        }

        return $count;
    }

    /**
     * Check if a player is in any enemy tackle zone.
     */
    public function isInTacklezone(GameState $state, MatchPlayerDTO $player): bool
    {
        $pos = $player->getPosition();
        if ($pos === null) {
            return false;
        }

        return $this->countTacklezones($state, $pos, $player->getTeamSide()) > 0;
    }

    /**
     * Get all enemy players exerting tackle zones on a position.
     *
     * @return list<MatchPlayerDTO>
     */
    public function getMarkingPlayers(GameState $state, Position $position, TeamSide $friendlySide): array
    {
        $markers = [];
        $enemySide = $friendlySide->opponent();

        foreach ($state->getPlayersOnPitch($enemySide) as $enemy) {
            if ($enemy->getState()->exertsTacklezone() === false) {
                continue;
            }
            if ($enemy->hasLostTacklezones() === true) {
                continue;
            }

            $enemyPos = $enemy->getPosition();
            if ($enemyPos !== null && $position->distanceTo($enemyPos) === 1) {
                $markers[] = $enemy;
            }
        }

        return $markers;
    }

    /**
     * Count Disturbing Presence enemies within 3 squares.
     */
    public function countDisturbingPresence(GameState $state, Position $position, TeamSide $friendlySide): int
    {
        $count = 0;
        $enemySide = $friendlySide->opponent();

        foreach ($state->getPlayersOnPitch($enemySide) as $enemy) {
            if ($enemy->hasSkill(SkillName::DisturbingPresence) === false) {
                continue;
            }
            // ⛔ OPRAVENO 15.09.2026 -- tady byl `canAct()`, tedy jen STANDING.
            //   r. 8057-8058: "even if the Disturbing Presence player is Prone or
            //   Stunned". `getPlayersOnPitch()` uz vraci STANDING/PRONE/STUNNED,
            //   KO a zranene ne -- a to je presne mnozina, ktera se ma pocitat.
            $enemyPos = $enemy->getPosition();
            if ($enemyPos !== null && $position->distanceTo($enemyPos) <= 3) {
                $count++;
            }
        }

        return $count;
    }

    /**
     * Calculate dodge target number (2+ to 6+).
     * Formula: 7 - agility + modifiers (tackle zones at destination - 1)
     * Minimum 2+, maximum 6+.
     *
     * @param Position|null $source Source position (for Prehensile Tail calculation)
     */
    public function calculateDodgeTarget(GameState $state, MatchPlayerDTO $player, Position $destination, ?Position $source = null): int
    {
        // ⛔ OPRAVA 21.09.2026: `rules_bb2016.txt` r. 7988-7991 -- "The player
        //   **may** use his Strength instead of his Agility when making a Dodge
        //   roll. ... This skill may only be used **once per turn**."
        //   Do ted se sila brala VZDY (i kdyz byla nizsi nez obratnost) a bez
        //   jakehokoli limitu.
        //   ⭐ "May" + doktrina "vol nejlepsi vysledek" ⇒ sila se pouzije jen
        //   tehdy, kdyz je VYSSI nez obratnost.
        $agility = $player->getStats()->getAgility();
        if ($this->breakTackleAvailable($player) === true) {
            $agility = $player->getStats()->getStrength();
        }

        $tzAtDest = $this->countTacklezones($state, $destination, $player->getTeamSide());

        // ⛔⛔ OPRAVA 14.09.2026 -- CHYBEL BONUS ZA DODGE NA VOLNE POLE.
        //   `rules_bb2016.txt` r. 503-505: k hodu se pricita "+1 Making a Dodge
        //   roll" a odecita "-1 per opposing tackle zone on the square that the
        //   player is dodging to". Cil je tedy `(7-AG) - 1 + TZ`.
        //   Puvodni zapis `(7-AG) + max(0, TZ-1)` delal tyz bonus jako "prvni
        //   TZ zadarmo" -- coz je TOTEZ pro TZ >= 1, ale pro TZ == 0 o jedno
        //   HORSI: pravidla davaji AG4 cil `2+`, engine daval `3+`.
        //   ⇒ Lisi se JEN utek na uplne volne pole, a to je prave ten pripad,
        //   ktery rozhoduje, jestli nosic unikne z obklicení.
        $target = 7 - $agility - 1 + $tzAtDest;

        // Prehensile Tail: +1 for each enemy with the skill at the source position
        if ($source !== null) {
            $enemySide = $player->getTeamSide()->opponent();
            foreach ($state->getPlayersOnPitch($enemySide) as $enemy) {
                if ($enemy->hasSkill(SkillName::PrehensileTail) === false) {
                    continue;
                }
                if ($enemy->hasLostTacklezones() || $enemy->getState()->exertsTacklezone() === false) {
                    continue;
                }
                $enemyPos = $enemy->getPosition();
                if ($enemyPos !== null && $source->distanceTo($enemyPos) === 1) {
                    $target++;
                }
            }

            // Diving Tackle: +2 from one adjacent enemy at source with the skill
            foreach ($state->getPlayersOnPitch($enemySide) as $enemy) {
                if ($enemy->hasSkill(SkillName::DivingTackle) === false) {
                    continue;
                }
                if ($enemy->hasLostTacklezones() || $enemy->getState()->exertsTacklezone() === false) {
                    continue;
                }
                $enemyPos = $enemy->getPosition();
                if ($enemyPos !== null && $source->distanceTo($enemyPos) === 1) {
                    $target += 2;
                    break; // only one DT per dodge
                }
            }
        }

        // ⛔⛔ ODEBRANO 14.09.2026 -- SKILL `Dodge` SE POCITAL DVAKRAT.
        //   Pravidla (`rules_bb2016.txt` r. 8086-8092) davaji Dodgi
        //   RE-ROLL, ne modifikator: "is allowed to re-roll the D6 if he
        //   fails to dodge... may only re-roll ONE failed Dodge roll PER TURN".
        //   Ten re-roll engine UZ MA a ma ho spravne -- `MoveHandler.php:250`,
        //   vcetne zruseni sousednim `Tackle`. Zdejsi `-1` k cili byla tedy
        //   DRUHA porce tehoz skillu: hrac s Dodge dostaval lehci hod A JESTE
        //   opakovani. A skutecny hod bere cil odsud (`$step->getDodgeTarget()`),
        //   takze to nebyl jen odhad v pathfinderu.
        //   ⇒ Zustava jen re-roll. Tackle tim znovu znamena to, co ma:
        //   rusi Dodgi jedinou vyhodu, misto aby mu nechaval tichy bonus.

        // ⛔⛔ OPRAVA 14.09.2026 -- STUNTY MA ZONY IGNOROVAT, NE ODECITAT 1.
        //   `rules_bb2016.txt` r. 8525-8533: hrac se Stunty "may IGNORE ANY
        //   enemy tackle zones ON THE SQUARE HE IS MOVING TO when he makes
        //   a Dodge roll (i.e., they always end up with a +1 Dodge roll
        //   modifier)".
        //   ⇒ Neni to dalsi `-1`, je to VYNULOVANI penalizace za zony.
        //   Pri PRAVE JEDNE zone vyjde obojí stejne -- proto to tak dlouho
        //   nikdo nevidel -- ale pri trech uz ne: pravidla davaji porad
        //   (7-AG)-1, engine daval (7-AG)-1+3-1.
        // OPRAVENO 9.11.2026 (T5.23, živé od goblinů TV1500; parita s C++) — chyběla výjimka r. 8538-8539:
        //   „Stunties that are armed with a Secret Weapon are not allowed to ignore enemy tackle zones“.
        // P321 — Swoop (ř. 8561-8564): „When a player with both the Swoop and Stunty skills dodges, they do not ignore any
        //   modifiers for enemy tackle zones on the square they are moving to“.
        if ($player->hasSkill(SkillName::Stunty) && $player->hasSkill(SkillName::SecretWeapon) === false
            && $player->hasSkill(SkillName::Swoop) === false) {
            $target -= $tzAtDest;
        }

        // Titchy: -1 dodge target (easier dodge, stacks with Stunty)
        if ($player->hasSkill(SkillName::Titchy) === true) {
            $target--;
        }

        // Two Heads: -1 dodge target
        if ($player->hasSkill(SkillName::TwoHeads) === true) {
            $target--;
        }

        // Titchy enemies: easier to dodge away from (-1 per Titchy enemy exerting TZ at destination)
        $enemySideForTitchy = $player->getTeamSide()->opponent();
        foreach ($state->getPlayersOnPitch($enemySideForTitchy) as $enemy) {
            if ($enemy->hasSkill(SkillName::Titchy) === false) {
                continue;
            }
            if ($enemy->getState()->exertsTacklezone() === false || $enemy->hasLostTacklezones()) {
                continue;
            }
            $enemyPos = $enemy->getPosition();
            if ($enemyPos !== null && $destination->distanceTo($enemyPos) === 1) {
                $target--;
            }
        }

        // Clamp to 2-6 range
        return max(2, min(6, $target));
    }

    /**
     * Smi si hrac na TENHLE uhyb vzit silu misto obratnosti?
     * r. 7988-7991: jen kdyz ma skill, jeste ho v tomhle kole nepouzil
     * a sila je opravdu vyssi nez obratnost ("may" = volba).
     */
    public function breakTackleAvailable(MatchPlayerDTO $player): bool
    {
        return $player->hasSkill(SkillName::BreakTackle)
            && $player->isBreakTackleUsedThisTurn() === false
            && $player->getStats()->getStrength() > $player->getStats()->getAgility();
    }
}
