/**
 * Společný základ dialogů s otázkou kouči (12. 12. 2026, DRY): kontejner, otevření s tlačítky a skrytí. Dialogy
 * „ano / ne“ (`YesNoModal`) i „vyber jednu z možností, nebo nepoužij“ (`ChoiceListModal`) na něm stojí.
 */
export abstract class DialogModal {
    protected container: HTMLElement;

    constructor(parent: HTMLElement) {
        this.container = document.createElement('div');
        this.container.className = 'reroll-modal';
        this.container.style.display = 'none';
        parent.appendChild(this.container);
    }

    /** Ukáže dialog; klik na tlačítko `.reroll-modal__btn` dialog skryje a předá tlačítko `onButton`. */
    protected open(innerHtml: string, onButton: (button: HTMLElement) => void): void {
        this.container.innerHTML = `
            <div class="reroll-modal__backdrop"></div>
            <div class="reroll-modal__content">${innerHtml}</div>
        `;
        this.container.style.display = '';
        this.container.querySelectorAll('.reroll-modal__btn').forEach(btn => {
            btn.addEventListener('click', () => {
                this.hide();
                onButton(btn as HTMLElement);
            });
        });
    }

    hide(): void {
        this.container.style.display = 'none';
        this.container.innerHTML = '';
    }
}
