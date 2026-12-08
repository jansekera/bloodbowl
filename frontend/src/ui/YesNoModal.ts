/**
 * R37 (8.12.2026, duplicity): společná kostra dialogů „ano / ne“ (Wrestle, Juggernaut, Piling On, Stand Firm,
 * Diving Catch) — dřív pětkrát tentýž HTML, zapojení tlačítek i skrytí. Volající dodá už escapovaný text.
 */
export interface YesNoContent {
    titleHtml: string;
    textHtml: string;
    extraHtml?: string;
    yes: string;
    no: string;
}

export abstract class YesNoModal {
    protected container: HTMLElement;

    constructor(parent: HTMLElement) {
        this.container = document.createElement('div');
        this.container.className = 'reroll-modal';
        this.container.style.display = 'none';
        parent.appendChild(this.container);
    }

    /** onChoice: { use: true } = ano, { use: false } = ne. */
    protected ask(c: YesNoContent, onChoice: (params: Record<string, unknown>) => void): void {
        this.container.innerHTML = `
            <div class="reroll-modal__backdrop"></div>
            <div class="reroll-modal__content">
                <div class="reroll-modal__title">${c.titleHtml}</div>
                <div class="reroll-modal__text">${c.textHtml}</div>
                ${c.extraHtml ?? ''}
                <div class="reroll-modal__buttons">
                    <button class="reroll-modal__btn reroll-modal__btn--team" data-use="1">${c.yes}</button>
                    <button class="reroll-modal__btn reroll-modal__btn--decline" data-use="0">${c.no}</button>
                </div>
            </div>
        `;
        this.container.style.display = '';
        this.container.querySelectorAll('.reroll-modal__btn').forEach(btn => {
            btn.addEventListener('click', () => {
                const use = (btn as HTMLElement).dataset.use === '1';
                this.hide();
                onChoice({ use });
            });
        });
    }

    hide(): void {
        this.container.style.display = 'none';
        this.container.innerHTML = '';
    }
}
