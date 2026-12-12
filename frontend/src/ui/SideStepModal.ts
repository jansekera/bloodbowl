import type { PendingSideStep } from '../api/types';
import { ChoiceListModal } from './ChoiceListModal';
import { escapeHtml } from './escapeHtml';

/**
 * P312 (uživatel 20.11.2026: „ano“): kouč-člověk odtlačeného hráče se Side Step volí pole (`rules_bb2016.txt`
 * ř. 8474-8478: „his coach may choose to move the player to any adjacent square, not just the three squares shown
 * on the Push Back diagram“), nebo skill nepoužije (běžné odtlačení). Doporučené pole = volba AI.
 */
export class SideStepModal extends ChoiceListModal {
    /** onChoice: { use: true, x, y } nebo { use: false }. */
    show(pending: PendingSideStep, playerName: string, onChoice: (params: Record<string, unknown>) => void): void {
        const choices = pending.squares.map(s => ({
            label: `Side Step to (${s.x}, ${s.y})${s.x === pending.suggested.x && s.y === pending.suggested.y ? ' (suggested)' : ''}`,
            params: { use: true, x: s.x, y: s.y },
        }));
        this.choose(`${escapeHtml(playerName)} is pushed back and has Side Step — choose the square`, choices, 'Standard push', onChoice);
    }
}
