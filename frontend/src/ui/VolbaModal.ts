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
};

/**
 * Volba kouče z nabídky (12. 12. 2026; server `PendingVolbaDTO`): Kick-Off Return (ř. 8249-8256), Pass Block
 * (ř. 8338-8360), natočení Ball & Chain (ř. 7810-7812). Doporučená možnost = volba AI.
 */
export class VolbaModal extends ChoiceListModal {
    /** onChoice: { use: true, ...možnost } nebo { use: false }. */
    show(pending: PendingVolba, nameOf: (id: number) => string, onChoice: (params: Record<string, unknown>) => void): void {
        const s = pending.suggested;
        const stejna = (o: Record<string, number>) => s !== null && Object.keys(o).every(k => o[k] === s[k]);
        const choices = pending.options.map(o => ({
            label: (pending.druh === 'bnc_smer'
                ? SMERY[`${o.dx},${o.dy}`] ?? `(${o.dx}, ${o.dy})`
                : `${nameOf(o.playerId)} to (${o.x}, ${o.y})`) + (stejna(o) ? ' (suggested)' : ''),
            params: { use: true, ...o },
        }));
        this.choose(NADPISY[pending.druh], choices, pending.canDecline ? 'Do not use' : null, onChoice);
    }
}
