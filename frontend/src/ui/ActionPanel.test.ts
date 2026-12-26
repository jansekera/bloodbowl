import { describe, it, expect, vi } from 'vitest';
import { ActionPanel } from './ActionPanel';
import type { GameState, MatchPlayer } from '../api/types';

/**
 * P272 (10.11.2026): hod bombou za kouče-člověka. Bomba nesdílí týmovou akci Pass (`rules_bb2016.txt` ř. 7950-7951),
 * tlačítko je tedy jen u týmu s bombardierem a nevypíná ho použitá přihrávka.
 */
function mockContainer() {
    return {
        innerHTML: '',
        classList: { add: vi.fn() },
        querySelectorAll: () => [],
    };
}

function player(id: number, teamSide: 'home' | 'away', skills: string[]): MatchPlayer {
    return {
        id, playerId: id, name: `P${id}`, number: id, positionalName: 'x',
        stats: { movement: 6, strength: 3, agility: 3, armour: 8 },
        skills, state: 'standing', position: { x: 5, y: 5 }, hasMoved: false, hasActed: false,
        movementRemaining: 6, teamSide,
    };
}

function state(players: MatchPlayer[], passUsed = false): GameState {
    const team = (side: 'home' | 'away') => ({
        teamId: 1, name: side, raceName: 'Goblin', side, score: 0, rerolls: 2, turnNumber: 1,
        blitzUsedThisTurn: false, passUsedThisTurn: passUsed, foulUsedThisTurn: false,
    });
    return {
        matchId: 1, half: 1, activeTeam: 'home', phase: 'play',
        homeTeam: team('home'), awayTeam: team('away'), players,
        ball: { position: null, isHeld: false, carrierId: null },
        kickingTeam: null, aiTeam: 'away', weather: 'nice',
    } as unknown as GameState;
}

describe('ActionPanel bomb button', () => {
    it('shows Bomb only when the active team has a Bombardier', () => {
        const c = mockContainer();
        const panel = new ActionPanel(c as unknown as HTMLElement, vi.fn());
        panel.update(state([player(1, 'home', ['Bombardier'])]), true);
        expect(c.innerHTML).toContain('data-action="toggle_bomb"');

        panel.update(state([player(1, 'home', []), player(2, 'away', ['Bombardier'])]), true);
        expect(c.innerHTML).not.toContain('toggle_bomb');
    });

    it('a used Pass action does not disable the bomb', () => {
        const c = mockContainer();
        const panel = new ActionPanel(c as unknown as HTMLElement, vi.fn());
        panel.update(state([player(1, 'home', ['Bombardier'])], true), true);
        expect(c.innerHTML).toMatch(/data-action="toggle_bomb">/);
    });
});

/**
 * Review 3.12.2026 (H1): jméno týmu je vstup uživatele a šlo do innerHTML bez escapování — uložené XSS na veřejné
 * stránce zápasu. Každé místo, kde se jméno zobrazí (konec zápasu: skóre i vítěz; tah: čí je tah).
 */
describe('ActionPanel escapes team names', () => {
    const evil = '<img src=x onerror=alert(1)>';
    function named(phase: string, homeScore: number): GameState {
        const s = state([player(1, 'home', [])]);
        (s as { phase: string }).phase = phase;
        s.homeTeam.name = evil;
        s.awayTeam.name = 'Away';
        s.homeTeam.score = homeScore;
        return s;
    }
    it.each([['game_over', 2], ['game_over', 0], ['play', 0]])('phase %s (home score %i)', (phase, score) => {
        const c = mockContainer();
        const panel = new ActionPanel(c as unknown as HTMLElement, vi.fn());
        panel.update(named(phase, score), true);
        expect(c.innerHTML).not.toContain('<img');
        expect(c.innerHTML).toContain('&lt;img src=x onerror=alert(1)&gt;');
    });
});

/** Leader přehoz (rules ř. 8264-8266): panel kola ukáže, že bez Leadera na hřišti nejde použít (příznak ze serveru). */
describe('ActionPanel rerolls', () => {
    it('shows the Leader re-roll and whether it is usable', () => {
        const c = mockContainer();
        const panel = new ActionPanel(c as unknown as HTMLElement, vi.fn());
        const s = state([player(1, 'home', ['Leader'])]);
        s.homeTeam = { ...s.homeTeam, leaderRerolls: 1, leaderRerollUsable: true };
        panel.update(s, true);
        expect(c.innerHTML).toContain('Rerolls: 2 +1 Leader</span>');

        s.homeTeam = { ...s.homeTeam, leaderRerollUsable: false };
        panel.update(s, true);
        expect(c.innerHTML).toContain('Rerolls: 2 +1 Leader (unusable: no Leader on pitch)</span>');
    });
});
