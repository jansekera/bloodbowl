import { describe, expect, it } from 'vitest';
import type { GameEvent, MatchPlayer } from '../api/types';
import { touchdownBannerText } from './touchdownBanner';

// Událost tak, jak ji posílá server: GameEvent::touchdown($playerId, $teamName) — data { playerId, teamName }
const td: GameEvent = { type: 'touchdown', description: 'TOUCHDOWN! Reavers scores!', data: { playerId: 7, teamName: 'Reavers' } };
const players = [{ id: 7, name: 'Grim Ironjaw' }] as MatchPlayer[];

describe('touchdownBannerText', () => {
    it('ukáže jméno střelce podle playerId ze serveru', () => {
        expect(touchdownBannerText([td], players)).toBe('TOUCHDOWN! Grim Ironjaw');
    });
    it('bez střelce v soupisce jen TOUCHDOWN!', () => {
        expect(touchdownBannerText([td], [])).toBe('TOUCHDOWN!');
        expect(touchdownBannerText([], players)).toBe('TOUCHDOWN!');
    });
});
