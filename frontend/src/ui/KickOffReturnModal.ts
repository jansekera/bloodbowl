import type { PendingKickOffReturn } from '../api/types';
import { ChoiceListModal } from './ChoiceListModal';

/**
 * Kick-Off Return jako volba kouče přijímajících (uživatel 12. 12. 2026 „2 ano“). `rules_bb2016.txt` ř. 8249-8256:
 * hráč mimo lajnu a soupeřovy zóny „may use this skill … move up to 3 squares … Only one player may use this skill
 * each kick-off“. Možnost = hráč a pole; doporučená = volba AI; „Do not use“ = nikdo se nepohne.
 */
export class KickOffReturnModal extends ChoiceListModal {
    /** onChoice: { use: true, playerId, x, y } nebo { use: false }. */
    show(pending: PendingKickOffReturn, nameOf: (id: number) => string, onChoice: (params: Record<string, unknown>) => void): void {
        const s = pending.suggested;
        const choices = pending.options.map(o => ({
            label: `${nameOf(o.playerId)} to (${o.x}, ${o.y})${s?.playerId === o.playerId && s.x === o.x && s.y === o.y ? ' (suggested)' : ''}`,
            params: { use: true, playerId: o.playerId, x: o.x, y: o.y },
        }));
        this.choose('Kick-Off Return — move one player up to 3 squares before the ball lands', choices, 'Do not use', onChoice);
    }
}
