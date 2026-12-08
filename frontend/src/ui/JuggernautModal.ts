import { escapeHtml } from './escapeHtml';
import { YesNoModal } from './YesNoModal';

/**
 * P309 (uživatel 20.11.2026): kouč-člověk volí, jestli jeho blitzující hráč s Juggernautem vezme Both Down jako
 * Pushed (`rules_bb2016.txt` ř. 8191-8195: „he may choose to treat a 'Both Down' result as if a 'Pushed' result has
 * been rolled instead“). Ne ⇒ Both Down platí (Block drží na nohou; Wrestle obránce Juggernaut v blitzu ruší).
 */
export class JuggernautModal extends YesNoModal {
    /** onChoice: { use: true } = brát jako Pushed, { use: false } = Both Down platí. */
    show(playerName: string, defenderName: string, onChoice: (params: Record<string, unknown>) => void): void {
        this.ask({
            titleHtml: `${escapeHtml(playerName)} has Juggernaut — Both Down against ${escapeHtml(defenderName)}. Treat it as Pushed?`,
            textHtml: `Pushed: ${escapeHtml(defenderName)} is pushed back, nobody falls. Both Down: each player without Block is knocked down (${escapeHtml(defenderName)} may not use Wrestle against a Juggernaut on a Blitz).`,
            yes: 'Pushed',
            no: 'Both Down',
        }, onChoice);
    }
}
