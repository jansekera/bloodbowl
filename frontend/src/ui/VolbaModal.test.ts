import { describe, it, expect, vi, beforeEach, afterEach } from 'vitest';
import { VolbaModal } from './VolbaModal';

/** Kick-Off Return kouče (12. 12. 2026; `rules_bb2016.txt` ř. 8249-8256 „may use“): hráč a pole, nebo nepoužít. */
type Handler = () => void;

function mockElement() {
    let html = '';
    const handlers: Handler[] = [];
    const el = {
        className: '',
        style: { display: '' },
        textContent: '',
        get innerHTML() { return html || el.textContent; },
        set innerHTML(v: string) {
            html = v;
            handlers.length = 0;
        },
        appendChild: vi.fn(),
        querySelectorAll(selector: string) {
            if (selector !== '.reroll-modal__btn') return [];
            return [...html.matchAll(/<button class="reroll-modal__btn[^"]*"([^>]*)>/g)].map(m => {
                const dataset: Record<string, string> = {};
                for (const a of m[1].matchAll(/data-(\w+)="([^"]*)"/g)) dataset[a[1]] = a[2];
                return { dataset, addEventListener: (_e: string, h: Handler) => handlers.push(h) };
            });
        },
        click(index: number) { handlers[index]?.(); },
        buttonCount() { return handlers.length; },
    };
    return el;
}

const pending = {
    druh: 'kick_off_return' as const,
    options: [{ playerId: 50, x: 5, y: 4 }, { playerId: 50, x: 6, y: 6 }, { playerId: 51, x: 2, y: 2 }],
    suggested: { playerId: 50, x: 6, y: 6 },
    canDecline: true,
};
const nameOf = (id: number) => (id === 50 ? 'Gutter Runner' : 'Thrower');

describe('VolbaModal', () => {
    let modalEl: ReturnType<typeof mockElement>;

    beforeEach(() => {
        modalEl = mockElement();
        vi.stubGlobal('document', { createElement: () => modalEl });
    });
    afterEach(() => vi.unstubAllGlobals());

    it('offers every player and square plus "do not use" and marks the suggestion', () => {
        new VolbaModal(mockElement() as unknown as HTMLElement).show(pending, nameOf, vi.fn());
        expect(modalEl.buttonCount()).toBe(4);
        expect(modalEl.innerHTML).toContain('Gutter Runner to (5, 4)');
        expect(modalEl.innerHTML).toContain('Gutter Runner to (6, 6) (suggested)');
        expect(modalEl.innerHTML).toContain('Thrower to (2, 2)');
        expect(modalEl.innerHTML).not.toContain('(5, 4) (suggested)');
        expect(modalEl.innerHTML).toContain('Do not use');
    });

    it('sends the chosen player and square', () => {
        const onChoice = vi.fn();
        new VolbaModal(mockElement() as unknown as HTMLElement).show(pending, nameOf, onChoice);
        modalEl.click(2);
        expect(onChoice).toHaveBeenCalledWith({ use: true, playerId: 51, x: 2, y: 2 });
    });

    it('sends use=false for "do not use"', () => {
        const onChoice = vi.fn();
        new VolbaModal(mockElement() as unknown as HTMLElement).show({ ...pending, suggested: null }, nameOf, onChoice);
        expect(modalEl.innerHTML).not.toContain('(suggested)');
        modalEl.click(3);
        expect(onChoice).toHaveBeenCalledWith({ use: false });
    });

    it('Ball & Chain: four template directions, no "do not use"', () => {
        const onChoice = vi.fn();
        const smer = {
            druh: 'bnc_smer' as const,
            options: [{ playerId: 7, dx: 1, dy: 0 }, { playerId: 7, dx: -1, dy: 0 }, { playerId: 7, dx: 0, dy: 1 }, { playerId: 7, dx: 0, dy: -1 }],
            suggested: { playerId: 7, dx: 0, dy: 1 },
            canDecline: false,
        };
        new VolbaModal(mockElement() as unknown as HTMLElement).show(smer, nameOf, onChoice);
        expect(modalEl.buttonCount()).toBe(4);
        expect(modalEl.innerHTML).toContain('Template facing the bottom sideline (suggested)');
        expect(modalEl.innerHTML).not.toContain('Do not use');
        modalEl.click(1);
        expect(onChoice).toHaveBeenCalledWith({ use: true, playerId: 7, dx: -1, dy: 0 });
    });

    it('Touchback: players by name, no "do not use"', () => {
        const onChoice = vi.fn();
        const tb = { druh: 'touchback' as const, options: [{ playerId: 51 }, { playerId: 50 }], suggested: { playerId: 51 }, canDecline: false };
        new VolbaModal(mockElement() as unknown as HTMLElement).show(tb, nameOf, onChoice);
        expect(modalEl.buttonCount()).toBe(2);
        expect(modalEl.innerHTML).toContain('Thrower (suggested)');
        expect(modalEl.innerHTML).toContain('Gutter Runner');
        expect(modalEl.innerHTML).not.toContain('Do not use');
        modalEl.click(1);
        expect(onChoice).toHaveBeenCalledWith({ use: true, playerId: 50 });
    });

    it('Shadowing: the player by name plus "do not use"', () => {
        const onChoice = vi.fn();
        const st = { druh: 'shadowing' as const, options: [{ playerId: 50 }], suggested: { playerId: 50 }, canDecline: true };
        new VolbaModal(mockElement() as unknown as HTMLElement).show(st, nameOf, onChoice);
        expect(modalEl.buttonCount()).toBe(2);
        expect(modalEl.innerHTML).toContain('Shadowing');
        expect(modalEl.innerHTML).toContain('Gutter Runner (suggested)');
        modalEl.click(1);
        expect(onChoice).toHaveBeenCalledWith({ use: false });
    });

    it('Kick: halve or full scatter, with both landing squares', () => {
        const onChoice = vi.fn();
        const k = { druh: 'kick' as const, options: [{ playerId: 7, pul: 1, x: 9, y: 7 }, { playerId: 7, pul: 0, x: 12, y: 7 }], suggested: { playerId: 7, pul: 1, x: 9, y: 7 }, canDecline: false };
        new VolbaModal(mockElement() as unknown as HTMLElement).show(k, nameOf, onChoice);
        expect(modalEl.buttonCount()).toBe(2);
        expect(modalEl.innerHTML).toContain('Halve the scatter: ball lands on (9, 7) (suggested)');
        expect(modalEl.innerHTML).toContain('Full scatter: ball lands on (12, 7)');
        modalEl.click(1);
        expect(onChoice).toHaveBeenCalledWith({ use: true, playerId: 7, pul: 0, x: 12, y: 7 });
    });

    it('Ball & Chain GFI: go or stop', () => {
        const onChoice = vi.fn();
        const gfi = { druh: 'bnc_gfi' as const, options: [{ playerId: 51 }], suggested: null, canDecline: true };
        new VolbaModal(mockElement() as unknown as HTMLElement).show(gfi, nameOf, onChoice);
        expect(modalEl.buttonCount()).toBe(2);
        expect(modalEl.innerHTML).toContain('Thrower: Go For It');
        expect(modalEl.innerHTML).not.toContain('(suggested)');
        modalEl.click(0);
        expect(onChoice).toHaveBeenCalledWith({ use: true, playerId: 51 });
    });

    it('Diving Tackle: the player by name plus "do not use"', () => {
        const onChoice = vi.fn();
        const dt = { druh: 'diving_tackle' as const, options: [{ playerId: 50 }], suggested: { playerId: 50 }, canDecline: true };
        new VolbaModal(mockElement() as unknown as HTMLElement).show(dt, nameOf, onChoice);
        expect(modalEl.buttonCount()).toBe(2);
        expect(modalEl.innerHTML).toContain('Diving Tackle');
        expect(modalEl.innerHTML).toContain('Gutter Runner (suggested)');
        modalEl.click(1);
        expect(onChoice).toHaveBeenCalledWith({ use: false });
    });
});
