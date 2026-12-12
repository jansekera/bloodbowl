<?php

declare(strict_types=1);

namespace App\Enum;

enum ActionType: string
{
    case MOVE = 'move';
    case BLOCK = 'block';
    case BLITZ = 'blitz';
    case PASS = 'pass';
    case HAND_OFF = 'hand_off';
    case FOUL = 'foul';
    case THROW_TEAM_MATE = 'throw_team_mate';
    case BOMB_THROW = 'bomb_throw';
    case HYPNOTIC_GAZE = 'hypnotic_gaze';
    case BALL_AND_CHAIN = 'ball_and_chain';
    case MULTIPLE_BLOCK = 'multiple_block';
    // ⭐ NOVE 11.09.2026 (PHP25): "nic nedelat" -- hrac se VEDOME neaktivuje.
    //   Uzivatel: klec ceka na miste a nosic udela posledni krok az v poslednim
    //   tahu; prednim hracum klece je spravny tah ZADNY tah. Do dneska to kouc
    //   neumel rict jinak nez koncem kola pro CELY tym.
    // ⛔⛔ A pro big guye to znamena VIC nez uspory pohybu: kdyz se hrac
    //   neaktivuje, NEHAZI SE mu kontrola pred akci (Bone Head / Really Stupid
    //   / Wild Animal / Bloodlust / Take Root). Proto je STAND_PAT v
    //   `ActionResolver::resolve` z te kontroly VYSLOVNE vyjmuty.
    case STAND_PAT = 'stand_pat';
    case END_TURN = 'end_turn';
    case SETUP_PLAYER = 'setup_player';
    case END_SETUP = 'end_setup';
    case CHOOSE_BLOCK_DIE = 'choose_block_die';
    case REROLL_BLOCK = 'reroll_block';
    case AUTO_SETUP = 'auto_setup';
    case RESOLVE_REROLL = 'resolve_reroll';
    case RESOLVE_APOTHECARY = 'resolve_apothecary';   // P206 (b): volba kouče o lékárníkovi
    case RESOLVE_GRAB = 'resolve_grab';               // P224: odpověď kouče, zda útočník použije Grab
    case RESOLVE_STAND_FIRM = 'resolve_stand_firm';   // P226: odpověď kouče, zda jeho hráč použije Stand Firm
    case RESOLVE_DIVING_CATCH = 'resolve_diving_catch'; // 30.10.2026: odpověď kouče, zda jeho hráč použije Diving Catch
    case RESOLVE_BOMB_RETHROW = 'resolve_bomb_rethrow'; // P272: odpověď kouče, kam jeho hráč hodí chycenou bombu
    case RESOLVE_REFEREE = 'resolve_referee'; // P291: úplatek / protest, když rozhodčí vylučuje hráče kouče-člověka
    case RESOLVE_BLOCK_DIE = 'resolve_block_die'; // P308: kostka bloku, kterou v tahu AI vybírá obránce-člověk (ř. 633-634)
    case RESOLVE_JUGGERNAUT = 'resolve_juggernaut'; // P309: Both Down útočníka s Juggernautem v blitzu brát jako Pushed?
    case RESOLVE_PILING_ON = 'resolve_piling_on'; // P310: Piling On — za týmový přehoz přehodit brnění / zranění a lehnout si?
    case RESOLVE_WRESTLE = 'resolve_wrestle'; // P312: Both Down — použije hráč kouče Wrestle?
    case RESOLVE_SIDE_STEP = 'resolve_side_step'; // P312: odtlačený hráč kouče se Side Step — kam (nebo běžně)?
    case RESOLVE_KICK_OFF_RETURN = 'resolve_kick_off_return'; // 12.12.2026: Kick-Off Return kouče přijímajících — kdo a kam?

    public function requiresPlayer(): bool
    {
        return match ($this) {
            self::END_TURN, self::END_SETUP, self::CHOOSE_BLOCK_DIE, self::REROLL_BLOCK, self::AUTO_SETUP, self::RESOLVE_REROLL, self::RESOLVE_APOTHECARY, self::RESOLVE_GRAB, self::RESOLVE_STAND_FIRM, self::RESOLVE_DIVING_CATCH, self::RESOLVE_BOMB_RETHROW, self::RESOLVE_REFEREE, self::RESOLVE_BLOCK_DIE, self::RESOLVE_JUGGERNAUT, self::RESOLVE_PILING_ON, self::RESOLVE_WRESTLE, self::RESOLVE_SIDE_STEP, self::RESOLVE_KICK_OFF_RETURN => false,
            default => true,
        };
    }

    public function isOncePerTurn(): bool
    {
        return match ($this) {
            self::BLITZ, self::PASS, self::FOUL, self::THROW_TEAM_MATE, self::BOMB_THROW, self::HYPNOTIC_GAZE => true,
            default => false,
        };
    }
}
