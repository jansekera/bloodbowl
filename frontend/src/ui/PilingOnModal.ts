import { escapeHtml } from './escapeHtml';
import { YesNoModal } from './YesNoModal';

/**
 * P310 (uživatel 24.11.2026: „3 ano“): kouč-člověk volí, jestli jeho hráč použije Piling On (`rules_bb2016.txt`
 * ř. 8361-8371: „You can use a team re-roll to re-roll the Armour roll or Injury roll. Then the Piling On player is
 * Placed Prone in their own square“). `armour` = brnění vydrželo (přehodí se brnění), jinak padlo Stunned (zranění).
 */
export class PilingOnModal extends YesNoModal {
    /** onChoice: { use: true } = použít (týmový přehoz, hráč si lehne), { use: false } = ne. */
    show(playerName: string, defenderName: string, armour: boolean, onChoice: (params: Record<string, unknown>) => void): void {
        const roll = armour ? 'Armour roll (armour held)' : 'Injury roll (only Stunned)';
        this.ask({
            titleHtml: `${escapeHtml(playerName)} has Piling On — re-roll the ${roll} against ${escapeHtml(defenderName)}?`,
            textHtml: `Costs a team re-roll (Loner: 1-3 the re-roll is lost and the player stays standing). ${escapeHtml(playerName)} is then placed prone — no armour roll, no turnover unless carrying the ball.`,
            yes: 'Pile On',
            no: 'No',
        }, onChoice);
    }
}
