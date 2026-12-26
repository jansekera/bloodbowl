import { describe, it, expect } from 'vitest';
import { formatRerolls, getWeatherDisplay } from './ScoreBoard';

describe('getWeatherDisplay', () => {
    it('returns correct label and color for each weather type', () => {
        const heat = getWeatherDisplay('sweltering_heat');
        expect(heat.label).toBe('Sweltering Heat');
        expect(heat.color).toBe('#ff6b35');

        const sunny = getWeatherDisplay('very_sunny');
        expect(sunny.label).toBe('Very Sunny');
        expect(sunny.color).toBe('#ffd700');

        const nice = getWeatherDisplay('nice');
        expect(nice.label).toBe('Nice');
        expect(nice.color).toBe('#4caf50');

        const rain = getWeatherDisplay('pouring_rain');
        expect(rain.label).toBe('Pouring Rain');
        expect(rain.color).toBe('#42a5f5');

        const blizzard = getWeatherDisplay('blizzard');
        expect(blizzard.label).toBe('Blizzard');
        expect(blizzard.color).toBe('#e0e0e0');
    });

    it('returns fallback for unknown weather', () => {
        const unknown = getWeatherDisplay('tornado');
        expect(unknown.label).toBe('tornado');
        expect(unknown.color).toBe('#ccc');
    });
});

describe('formatRerolls', () => {
    it('shows the Leader re-roll separately', () => {
        expect(formatRerolls({ rerolls: 3, leaderRerolls: 1 })).toBe('3 +1 Leader');
        expect(formatRerolls({ rerolls: 0, leaderRerolls: 1 })).toBe('0 +1 Leader');
    });

    it('shows plain re-rolls without a Leader re-roll (also for saved games without the key)', () => {
        expect(formatRerolls({ rerolls: 2, leaderRerolls: 0 })).toBe('2');
        expect(formatRerolls({ rerolls: 2 })).toBe('2');
    });

    it('marks the Leader re-roll unusable when the server says no Leader is on the pitch', () => {
        expect(formatRerolls({ rerolls: 1, leaderRerolls: 1, leaderRerollUsable: false })).toBe('1 +1 Leader (unusable: no Leader on pitch)');
        expect(formatRerolls({ rerolls: 1, leaderRerolls: 1, leaderRerollUsable: true })).toBe('1 +1 Leader');
        expect(formatRerolls({ rerolls: 1, leaderRerolls: 0, leaderRerollUsable: false })).toBe('1');
    });
});
