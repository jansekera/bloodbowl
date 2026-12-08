import type { PendingStandFirm } from '../api/types';
import { YesNoModal } from './YesNoModal';
import { escapeHtml } from './escapeHtml';

/**
 * P226 (21.10.2026): kouč-člověk volí, jestli jeho hráč použije Stand Firm (`rules_bb2016.txt`
 * ř. 8510-8516: „may choose to not be pushed back as the result of a block“). Ptá se i v tahu
 * soupeře (tah AI na odpověď čeká), u hráče v řetězovém odtlačení, u Ball & Chain i Multiple Block.
 * Review P226: dialog ukáže stranu kostky (Pushed vs Knock-down, ř. 8511-8513) a pole, kam by
 * hráč bez Stand Firm šel; review P226 (LOW 1, 4): že pole může změnit Grab útočníka a že závisí na
 * Stand Firm hráčů v řetězu, kteří ještě neodpověděli.
 */
export class StandFirmModal extends YesNoModal {
    /** onChoice: { use: true } = zůstane stát, { use: false } = nechá se odtlačit. */
    show(
        pending: PendingStandFirm,
        playerName: string,
        attackerName: string,
        playerPos: { x: number; y: number } | null,
        dependsOnNames: string[],
        onChoice: (params: Record<string, unknown>) => void,
    ): void {
        const chain = pending.playerId !== pending.defenderId ? ' (chain push)' : '';
        const target = pending.pushTo === null
            ? 'into the crowd'
            : (playerPos?.x === pending.pushTo.x && playerPos.y === pending.pushTo.y)
                ? 'nowhere (the push is blocked)'
                : `to (${pending.pushTo.x}, ${pending.pushTo.y})`;
        // B&C na ležícího není blok (bez kostky) — „'s block“ by tu lhalo.
        const what = pending.face === null ? 'Ball & Chain push of a prone player' : `block, die: ${pending.face}`;
        const notes = [
            pending.grabPossible ? 'The attacker may still choose another square with Grab.' : '',
            dependsOnNames.length > 0 ? `The square depends on Stand Firm of ${dependsOnNames.join(', ')} (not asked yet).` : '',
        ].filter(n => n !== '').map(n => ' ' + escapeHtml(n)).join('');
        this.ask({
            titleHtml: `${escapeHtml(playerName)} has Stand Firm — ${escapeHtml(attackerName)}'s ${escapeHtml(what)}${chain}. Use Stand Firm?`,
            textHtml: `Without Stand Firm he is pushed ${escapeHtml(target)}.${notes}`,
            yes: 'Stand Firm (stay)',
            no: 'Be pushed back',
        }, onChoice);
    }
}
