import { describe, expect, it } from 'vitest';
import { wireConfirmForms, type ConfirmableForm } from './confirmSubmit';

function form(confirm?: string) {
    const handlers: ((e: { preventDefault(): void }) => void)[] = [];
    const f: ConfirmableForm = {
        dataset: confirm === undefined ? {} : { confirm },
        addEventListener: (_t, h) => { handlers.push(h); },
    };
    const submit = () => {
        let prevented = false;
        for (const h of handlers) h({ preventDefault: () => { prevented = true; } });
        return !prevented;
    };
    return { f, submit };
}

describe('wireConfirmForms', () => {
    it('odešle jen po potvrzení a ptá se textem z data-confirm', () => {
        const a = form('Fire Grim?');
        const asked: string[] = [];
        let answer = false;
        expect(wireConfirmForms([a.f], (m) => { asked.push(m); return answer; })).toBe(1);
        expect(a.submit()).toBe(false);
        answer = true;
        expect(a.submit()).toBe(true);
        expect(asked).toEqual(['Fire Grim?', 'Fire Grim?']);
    });
    it('formulář bez data-confirm nechá být', () => {
        const b = form();
        expect(wireConfirmForms([b.f], () => false)).toBe(0);
        expect(b.submit()).toBe(true);
    });
});
