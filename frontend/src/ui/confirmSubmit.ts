// R34 (8.12.2026): potvrzení odeslání formuláře z atributu data-confirm — dřív inline onsubmit, který CSP script-src 'self'
//   zakazuje. Formulář s data-confirm se odešle jen po potvrzení.
export interface ConfirmableForm {
    dataset: DOMStringMap;
    addEventListener(type: 'submit', listener: (e: { preventDefault(): void }) => void): void;
}

export function wireConfirmForms(forms: Iterable<ConfirmableForm>, ask: (message: string) => boolean): number {
    let n = 0;
    for (const form of forms) {
        const message = form.dataset.confirm;
        if (message === undefined) continue;
        form.addEventListener('submit', (e) => {
            if (!ask(message)) e.preventDefault();
        });
        n++;
    }
    return n;
}
