import type { PendingVolba } from '../api/types';
import { ChoiceListModal } from './ChoiceListModal';

/** Popisky směrů šablony Ball & Chain (ř. 7810-7812: „facing up or down the pitch or towards either sideline“). */
const SMERY: Record<string, string> = {
    '1,0': 'Template facing the right end zone',
    '-1,0': 'Template facing the left end zone',
    '0,-1': 'Template facing the top sideline',
    '0,1': 'Template facing the bottom sideline',
};

const NADPISY: Record<PendingVolba['druh'], string> = {
    kick_off_return: 'Kick-Off Return — move one player up to 3 squares before the ball lands',
    pass_block: 'Pass Block — move up to 3 squares before the pass',
    bnc_smer: 'Ball & Chain — choose where the throw-in template faces for the next square',
    touchback: 'Touchback — give the ball to one of your players',
    diving_tackle: 'Diving Tackle — the dodge fails with −2; your player goes prone in the square the dodger left',
    bnc_gfi: 'Ball & Chain — Go For It? (2+; on a fail he falls: injury roll and turnover)',
    shadowing: 'Shadowing succeeded — move into the square the opponent left?',
    shadowing_kdo: 'Shadowing — which player tries to follow (only one may)?',
    dodge_blok: 'Defender Stumbles — use Dodge (only pushed, not knocked down)?',
    break_tackle: 'Break Tackle — the dodge roll fails on Agility but passes on Strength: use it now (once per turn)?',
    kick: 'Kick — halve the kick-off scatter?',
    dump_off: 'Dump-Off — quick pass before the block: to whom?',
    kick_target: 'Kick-off — click the square in the opponent\'s half where you place the ball',
    animosity: 'Animosity — rolled a 1: he refuses to give the ball to a team-mate of another race. Give it to one of his own race instead?',
};

/** Popisek možnosti: směr šablony, jen hráč (touchback), nebo hráč a pole. */
function popisek(druh: PendingVolba['druh'], o: Record<string, number>, nameOf: (id: number) => string): string {
    if (druh === 'bnc_smer') return SMERY[`${o.dx},${o.dy}`] ?? `(${o.dx}, ${o.dy})`;
    if (druh === 'bnc_gfi') return `${nameOf(o.playerId)}: Go For It`;
    if (druh === 'kick') return `${o.pul === 1 ? 'Halve the scatter' : 'Full scatter'}: ball lands on (${o.x}, ${o.y})`;
    if (druh === 'touchback' || druh === 'diving_tackle' || druh === 'shadowing' || druh === 'shadowing_kdo' || druh === 'dodge_blok' || druh === 'break_tackle' || druh === 'dump_off' || druh === 'animosity') return nameOf(o.playerId);
    return `${nameOf(o.playerId)} to (${o.x}, ${o.y})`;
}

/**
 * Volba kouče z nabídky (12. 12. 2026; server `PendingVolbaDTO`): Kick-Off Return (ř. 8249-8256), Pass Block
 * (ř. 8338-8360), natočení Ball & Chain (ř. 7810-7812), touchback (ř. 280-282), Diving Tackle (ř. 8072-8085), GFI Ball & Chain (ř. 7817-7819; 14. 12.). Doporučená možnost = volba AI.
 */
export class VolbaModal extends ChoiceListModal {
    /** onChoice: { use: true, ...možnost } nebo { use: false }. */
    show(pending: PendingVolba, nameOf: (id: number) => string, onChoice: (params: Record<string, unknown>) => void): void {
        const s = pending.suggested;
        const stejna = (o: Record<string, number>) => s !== null && Object.keys(o).every(k => o[k] === s[k]);
        const choices = pending.options.map(o => ({
            label: popisek(pending.druh, o, nameOf) + (stejna(o) ? ' (suggested)' : ''),
            params: { use: true, ...o },
        }));
        this.choose(NADPISY[pending.druh], choices, pending.canDecline ? 'Do not use' : null, onChoice);
    }
}
