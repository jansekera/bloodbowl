<?php

declare(strict_types=1);

namespace App\Enum;

/**
 * Strany kostky bloku (`rules_bb2016.txt` ř. 511-533, výsledky bloku): pět výsledků, „Pushed“ na dvou stranách; šestka je „Defender Down“.
 * P339 (10. 12. 2026): odstraněn případ `POW`, který se nikdy nehodil (`BlockHandler::rollBlockDie` dává za 6
 * `DEFENDER_DOWN`) a v 8 větvích jen opakoval `DEFENDER_DOWN` — mutační testy ho našly jako ekvivalentní mutanty.
 */
enum BlockDiceFace: string
{
    case ATTACKER_DOWN = 'attacker_down';
    case BOTH_DOWN = 'both_down';
    case PUSHED = 'pushed';
    case DEFENDER_STUMBLES = 'defender_stumbles';
    case DEFENDER_DOWN = 'defender_down';
}
