import { DialogModal } from './DialogModal';
import { escapeHtml } from './escapeHtml';

/** Jedna možnost dialogu: popisek tlačítka a parametry odpovědi serveru. */
export interface Choice {
    label: string;
    params: Record<string, unknown>;
}

/**
 * Společná kostra dialogů „vyber jednu z možností, nebo nepoužij“ (Side Step, Kick-Off Return; 12. 12. 2026, DRY).
 * Odpověď = `params` zvolené možnosti, nebo `{ use: false }`.
 */
export abstract class ChoiceListModal extends DialogModal {
    /** `decline` null = „nepoužít“ se nenabízí (např. natočení Ball & Chain). */
    protected choose(titleHtml: string, choices: Choice[], decline: string | null, onChoice: (params: Record<string, unknown>) => void): void {
        const buttons = choices
            .map((c, i) => `<button class="reroll-modal__btn reroll-modal__btn--team" data-i="${i}">${escapeHtml(c.label)}</button>`)
            .join('');
        const ne = decline === null ? '' : `<button class="reroll-modal__btn reroll-modal__btn--decline" data-use="0">${escapeHtml(decline)}</button>`;
        this.open(`
                <div class="reroll-modal__title">${titleHtml}</div>
                <div class="reroll-modal__buttons">${buttons}${ne}</div>
        `, btn => {
            const i = btn.dataset.i;
            onChoice(i === undefined ? { use: false } : choices[Number(i)].params);
        });
    }
}
