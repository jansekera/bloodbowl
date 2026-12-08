import { escapeHtml } from './escapeHtml';
import { YesNoModal } from './YesNoModal';

/**
 * P312 (uživatel 20.11.2026: „ano“): kouč-člověk volí, jestli jeho hráč použije Wrestle (`rules_bb2016.txt`
 * ř. 8670-8676: „may use Wrestle when he blocks or is blocked and a 'Both Down' result … is chosen“). Ano ⇒ oba
 * hráči na zem bez hodu na brnění (turnover jen u nosiče na tahu); ne ⇒ platí Both Down.
 */
export class WrestleModal extends YesNoModal {
    /** onChoice: { use: true } = Wrestle, { use: false } = Both Down platí. */
    show(playerName: string, opponentName: string, onChoice: (params: Record<string, unknown>) => void): void {
        this.ask({
            titleHtml: `${escapeHtml(playerName)} has Wrestle — Both Down against ${escapeHtml(opponentName)}. Use Wrestle?`,
            textHtml: `Wrestle: both players are placed prone, no armour rolls (turnover only if the active player holds the ball). No: Both Down applies — each player without Block is knocked down.`,
            yes: 'Wrestle',
            no: 'Both Down',
        }, onChoice);
    }
}
