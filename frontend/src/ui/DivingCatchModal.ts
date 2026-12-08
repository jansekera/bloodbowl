import type { PendingDivingCatch } from '../api/types';
import { YesNoModal } from './YesNoModal';
import { escapeHtml } from './escapeHtml';

/**
 * 30.10.2026 (uživatel): kouč-člověk volí, jestli jeho hráč použije Diving Catch (`rules_bb2016.txt`
 * ř. 8065-8071: „can attempt to catch any pass, kick off or crowd throw-in … that would land in an
 * empty square in one of his tackle zones as if it had landed in his own square“). Ptá se i v tahu
 * soupeře (tah AI na odpověď čeká). Ne ⇒ míč dopadne normálně a odrazí se.
 * Varianta B (30.10.2026): víc kandidátů ⇒ otázka na každého; dialog řekne, kolik dalších hráčů dopad
 * stihne a kdo už skáče — dva a víc pokusů se ruší (ř. 8069-8071 „neither can use it“).
 */
export class DivingCatchModal extends YesNoModal {
    /**
     * onChoice: { use: true } = skočí a chytá ze svého pole, { use: false } = míč dopadne normálně.
     * attemptingName: hráč, který už skáče (null = nikdo).
     */
    show(
        pending: PendingDivingCatch,
        playerName: string,
        attemptingName: string | null,
        onChoice: (params: Record<string, unknown>) => void,
    ): void {
        const at = `(${pending.landing.x}, ${pending.landing.y})`;
        const others = pending.otherCandidates > 0
            ? `<div class="reroll-modal__text">${pending.otherCandidates} other player${pending.otherCandidates > 1 ? 's' : ''} with Diving Catch can reach ${at} too. If two or more try, they get in each other's way and nobody catches.</div>`
            : '';
        const already = attemptingName !== null
            ? `<div class="reroll-modal__text">${escapeHtml(attemptingName)} is already diving for it — if you dive too, nobody catches.</div>`
            : '';
        this.ask({
            titleHtml: `${escapeHtml(playerName)} has Diving Catch — the ball is landing on ${at}, next to him. Use Diving Catch?`,
            textHtml: `Yes: he tries to catch it from his own square (a failed catch bounces from there). No: the ball lands on ${at} and bounces.`,
            extraHtml: `${others}${already}`,
            yes: 'Diving Catch',
            no: 'Let it land',
        }, onChoice);
    }
}
