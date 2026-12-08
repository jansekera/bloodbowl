import type { GameEvent, MatchPlayer } from '../api/types';

// Text banneru touchdownu se jménem střelce.
// OPRAVENO 8. 12. 2026 (R18, typovaný ESLint: `data.playerName` je `unknown`) — banner četl `data.playerName`, server ale
//   posílá `playerId` a `teamName` (src/DTO/GameEvent.php::touchdown) ⇒ jméno střelce se nikdy nezobrazilo.
export function touchdownBannerText(events: GameEvent[], players: MatchPlayer[]): string {
    const scorerId = events.find(e => e.type === 'touchdown')?.data.playerId;
    const scorer = typeof scorerId === 'number' ? players.find(p => p.id === scorerId)?.name : undefined;
    return scorer ? `TOUCHDOWN! ${scorer}` : 'TOUCHDOWN!';
}
