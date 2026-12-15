import { ApiClient } from './api/client';
import type { ActionResult, AvailableAction, BlockTarget, FoulTarget, HandOffTarget, MoveTarget, PassTarget, Position } from './api/types';
import { PitchRenderer } from './canvas/PitchRenderer';
import { GameStateManager } from './state/GameStateManager';
import { AnimationQueue } from './animation/AnimationQueue';
import { Tooltip } from './ui/Tooltip';
import { ScoreBoard } from './ui/ScoreBoard';
import { ActionPanel } from './ui/ActionPanel';
import { GameLog } from './ui/GameLog';
import { ReservesPanel } from './ui/ReservesPanel';
import { ReplayControls } from './ui/ReplayControls';
import { MatchSummary, buildSummaryData } from './ui/MatchSummary';
import { PhaseBanner } from './ui/PhaseBanner';
import { Toast } from './ui/Toast';
import { LevelUpModal } from './ui/LevelUpModal';
import { DugoutPanel } from './ui/DugoutPanel';
import { PlayerCard } from './ui/PlayerCard';
import { BlockDiceModal } from './ui/BlockDiceModal';
import { RerollModal } from './ui/RerollModal';
import { ApothecaryModal } from './ui/ApothecaryModal';
import { GrabModal } from './ui/GrabModal';
import { StandFirmModal } from './ui/StandFirmModal';
import { DivingCatchModal } from './ui/DivingCatchModal';
import { JuggernautModal } from './ui/JuggernautModal';
import { PilingOnModal } from './ui/PilingOnModal';
import { WrestleModal } from './ui/WrestleModal';
import { SideStepModal } from './ui/SideStepModal';
import { VolbaModal } from './ui/VolbaModal';
import { RefereeModal } from './ui/RefereeModal';
import { answerQuestion } from './ui/answerQuestion';
import { MovePlanBar, type MovePlanChoice } from './ui/MovePlanBar';
import { touchdownBannerText } from './ui/touchdownBanner';
import { clickTarget, describePlan, nextStep, planAfterStep, planTarget, type MovePlan } from './state/MovePlan';

const api = new ApiClient();

// R18 (8.12.2026): prvek stránky musí existovat — chybějící hodí srozumitelnou chybu hned (dřív `!` a pád až při použití)
function requireElement(selector: string): HTMLElement {
    const el = document.querySelector<HTMLElement>(selector);
    if (!el) throw new Error(`Na stránce chybí ${selector}`);
    return el;
}

// R18: async obsluha události / zpětné volání — chyba se zaloguje, nezmizí jako neošetřený promise
function run<A extends unknown[]>(fn: (...args: A) => Promise<void>): (...args: A) => void {
    return (...args: A) => { fn(...args).catch((err: unknown) => { console.error(err); }); };
}

// Get matchId from the DOM
const container = requireElement('.match-container');
const matchId = parseInt(container.dataset.matchId ?? '0', 10);

if (!matchId) {
    throw new Error('No match ID found');
}

// Initialize components
const canvas = document.getElementById('pitch-canvas') as HTMLCanvasElement;
const renderer = new PitchRenderer(canvas, 32);
const stateManager = new GameStateManager();

const scoreboardEl = requireElement('#scoreboard');
const scoreboard = new ScoreBoard(scoreboardEl);

const logEl = requireElement('#game-log');
const gameLog = new GameLog(logEl);

const actionPanelEl = requireElement('#action-panel');
const actionPanel = new ActionPanel(actionPanelEl, run(handlePanelAction));

const reservesPanelEl = requireElement('#reserves-panel');
const reservesPanel = new ReservesPanel(reservesPanelEl, handleReservesSelect);

reservesPanel.setOnFormation(run(async (formation: string) => {
    if (isProcessing) return;
    isProcessing = true;
    try {
        const result = await api.submitAction(matchId, 'auto_setup', { formation });
        stateManager.setGameState(result.state);
        gameLog.addEvents(result.events);
    } catch (err) {
        console.error(err);
        toast.error('Formation setup failed');
    } finally {
        isProcessing = false;
    }
}));

const replayControlsEl = requireElement('#replay-controls');
const replayControls = new ReplayControls(replayControlsEl);

const dugoutPanelEl = requireElement('#dugout-panel');
const dugoutPanel = new DugoutPanel(dugoutPanelEl);

const playerCard = new PlayerCard(actionPanelEl);

const tooltipEl = requireElement('#tooltip');
const tooltipHost = tooltipEl.parentElement;
if (!tooltipHost) throw new Error('Na stránce chybí rodič #tooltip');
const tooltip = new Tooltip(tooltipHost);

const matchSummary = new MatchSummary(container);
const phaseBanner = new PhaseBanner(container);
const toast = new Toast(container);

const levelUpEl = document.createElement('div');
container.appendChild(levelUpEl);
const levelUpModal = new LevelUpModal(levelUpEl);

const blockDiceModal = new BlockDiceModal(container);
const rerollModal = new RerollModal(container);
const apothecaryModal = new ApothecaryModal(container);
const grabModal = new GrabModal(container);
const standFirmModal = new StandFirmModal(container);
const divingCatchModal = new DivingCatchModal(container);
const juggernautModal = new JuggernautModal(container);
const pilingOnModal = new PilingOnModal(container);
const wrestleModal = new WrestleModal(container);
const sideStepModal = new SideStepModal(container);
const volbaModal = new VolbaModal(container);
const refereeModal = new RefereeModal(container);

// Animation queue
const animationQueue = new AnimationQueue(
    () => { renderFrame(); },
    (pos: Position) => renderer.geometry.gridToPixel(pos),
);
renderer.setAnimationState(animationQueue.state);

/** Trasa pohybu: naplánovaná (P296, drží se i bez myši), jinak ta pod myší — v pohybu i v Blitzu. */
function drawPathOverlay(sel: ReturnType<typeof stateManager.getSelection>): void {
    // review P296: trasa jen v pohybu a v Blitzu — jinde by klik znamenal přihrávku / faul, ne pohyb
    if (!sel.selectedPlayerId || moveTargets.length === 0 || (sel.mode !== 'move' && sel.mode !== 'blitz')) return;
    const hovered = sel.hoveredCell;
    const planned = planTarget(movePlan, moveTargets);
    const target = planned ?? (hovered ? moveTargets.find(t => t.x === hovered.x && t.y === hovered.y) : undefined);
    if (!target?.path?.length) return;
    const state = stateManager.getGameState();
    if (!state) return;
    const player = state.players.find(p => p.id === sel.selectedPlayerId);
    if (!player?.position) return;
    renderer.drawMovePath(player.position, target.path);
    if (planned) {
        renderer.drawSelectedTarget(target);
    }
}

/** Režimy, ve kterých se kreslí cíle hodu z `passTargets` (přihrávka, bomba, hod chycené bomby — P272). */
function isThrowMode(mode: string | null): boolean {
    return mode === 'pass' || mode === 'bomb' || mode === 'bomb_rethrow' || mode === 'kick_target';
}

/** P272: u hodu chycené bomby zakroužkovat pole, které by zvolil engine. */
function drawBombSuggestion(state: import('./api/types').GameState): void {
    const suggested = state.pendingBombRethrow?.suggested;
    if (actionPanel.getSelectedMode() === 'bomb_rethrow' && suggested) {
        renderer.drawSelectedTarget(suggested);
    }
    // P376: u výkopu zakroužkovat pole, které by zvolil engine
    const kick = state.pendingVolba?.druh === 'kick_target' ? state.pendingVolba.suggested : null;
    if (actionPanel.getSelectedMode() === 'kick_target' && kick) {
        renderer.drawSelectedTarget({ x: kick.x, y: kick.y });
    }
}

/** P294 krok 5b (uživatel 17.11.: „je dobře označit správně situaci, která chce reroll“): u čekajícího přehozu pohybu
 *  šipka z pole hráče na pole, kam hází (úhyb, GFI, skok), a zvýraznění toho pole. */
function drawRerollSituation(state: import('./api/types').GameState): void {
    const pending = state.pendingReroll;
    if (pending?.category === 'ball') {
        renderer.drawSelectedTarget({ x: pending.targetX, y: pending.targetY });   // P294 krok 5d: pole s míčem
        return;
    }
    if (pending?.category !== 'move') return;
    const player = state.players.find(p => p.id === pending.playerId);
    const to = { x: pending.targetX, y: pending.targetY };
    if (player?.position && (player.position.x !== to.x || player.position.y !== to.y)) {
        renderer.drawMovePath(player.position, [{ ...to, dodge: pending.rollType === 'dodge', gfi: pending.rollType !== 'dodge' && pending.rollType !== 'leap' }]);
    }
    renderer.drawSelectedTarget(to);
}

function renderFrame(): void {
    const state = stateManager.getGameState();
    if (!state) return;
    const sel = stateManager.getSelection();

    // Use risk highlights for move mode, regular highlights for others
    const useRisk = sel.mode === 'move' && moveTargets.length > 0;
    renderer.render(
        state.players,
        state.ball,
        useRisk ? [] : sel.validTargets,
        sel.selectedPlayerId,
        sel.hoveredCell,
    );
    if (useRisk) {
        renderer.drawRiskHighlights(moveTargets);
    }
    drawPathOverlay(sel);
    if (state.phase === 'setup') {
        renderer.drawSetupZone(state.activeTeam);
    }
    drawRerollSituation(state);
    // Block/blitz target highlights
    const currentMode = actionPanel.getSelectedMode();
    if ((currentMode === 'block' || currentMode === 'blitz') && blockTargets.length > 0) {
        renderer.drawBlockTargets(blockTargets);
    }
    // Pass target highlights (P272: i bomba a hod chycené bomby)
    if (isThrowMode(currentMode) && passTargets.length > 0) {
        renderer.drawPassTargets(passTargets);
        drawBombSuggestion(state);
    }
    // Handoff target highlights
    if (currentMode === 'handoff' && handoffTargets.length > 0) {
        renderer.drawHandoffTargets(handoffTargets);
    }
    // Foul target highlights
    if (currentMode === 'foul' && foulTargets.length > 0) {
        renderer.drawFoulTargets(foulTargets);
    }
    if (state.ball.isHeld && state.ball.carrierId) {
        const carrier = state.players.find(p => p.id === state.ball.carrierId);
        if (carrier?.position) {
            renderer.drawBallOnPlayer(carrier.position);
        }
    }
    if (state.kickoffLanding) {
        renderer.drawKickoffLanding(state.kickoffLanding);
    }
    // Draw selected-target indicator for multiple block first target
    if (sel.firstTargetId !== null) {
        const firstTarget = state.players.find(p => p.id === sel.firstTargetId);
        if (firstTarget?.position) {
            renderer.drawSelectedTarget(firstTarget.position);
        }
    }
}

let lastPhase = '';

/** Process action result: play animations then update state */
async function handleActionResult(result: ActionResult): Promise<void> {
    await animationQueue.playEvents(result.events);
    gameLog.addEvents(result.events);

    // Phase banners
    const newPhase = result.state.phase;
    if (newPhase !== lastPhase) {
        if (newPhase === 'half_time') {
            await phaseBanner.show('HALF TIME', 1500);
        } else if (newPhase === 'touchdown') {
            await phaseBanner.show(touchdownBannerText(result.events, result.state.players), 1500);
        } else if (newPhase === 'game_over') {
            matchSummary.show(buildSummaryData(result.state));
        }
        lastPhase = newPhase;
    }

    stateManager.setGameState(result.state);

    // 30.10.2026: Diving Catch má přednost před vším — stav je okamžik otázky uprostřed akce (může nést
    //   i jiné čekající volby); po odpovědi ji server přehraje. I uprostřed tahu AI.
    if (result.state.pendingDivingCatch) {
        showDivingCatchModal(result.state);
        return;
    }
    // P309: Juggernaut v blitzu — Both Down brát jako Pushed? Stejně přednostně (stav nese i volbu kostky).
    if (result.state.pendingJuggernaut) {
        showJuggernautModal(result.state);
        return;
    }
    // P310: Piling On — stejně přednostně
    if (result.state.pendingPilingOn) {
        showPilingOnModal(result.state);
        return;
    }
    // P312: Wrestle a Side Step — stejně přednostně (i v tahu AI, když blokuje hráče kouče)
    if (result.state.pendingWrestle) {
        showWrestleModal(result.state);
        return;
    }
    if (result.state.pendingVolba) {
        showVolbaModal(result.state);
        return;
    }
    if (result.state.pendingSideStep) {
        showSideStepModal(result.state);
        return;
    }
    // P272: kam hodit chycenou bombu — stejně přednostně (i uprostřed tahu AI)
    if (result.state.pendingBombRethrow) {
        enterBombRethrow(result.state);
        return;
    }
    // P291: rozhodčí vylučuje hráče kouče — úplatek / protest (i po TD soupeře před setupem)
    if (result.state.pendingReferee) {
        showRefereeModal(result.state);
        return;
    }
    // P308/P319/P320: kostku bloku volí kouč-člověk (ř. 633-634) — i uprostřed tahu AI, přednostně
    if (result.state.pendingBlockDie) {
        showBlockDieQuestion(result.state);
        return;
    }

    // Show block dice modal if there's a pending block (P224: ne, když kouč už kostku zvolil a čeká Grab)
    if (result.state.pendingBlock && !result.state.pendingGrab && !result.state.pendingStandFirm
        && result.state.aiTeam !== result.state.activeTeam) {
        showBlockDiceModal(result.state);
    }

    // Show reroll modal if there's a pending reroll
    if (result.state.pendingReroll) {   // P294: otázku na přehoz server klade jen kouči-člověku
        showRerollModal(result.state);
    }

    // P224: Grab — kostka bloku je zvolená, kouč volí odtlačení
    if (result.state.pendingGrab) {
        showGrabModal(result.state);
    }

    // P226: Stand Firm — ptá se kouče bránícího hráče, i uprostřed tahu AI (server tah AI zastavil)
    // review P226: s lékárníkem naráz ⇒ napřed lékárník (server jinou odpověď nepřijme), Stand Firm po něm
    if (result.state.pendingStandFirm && !result.state.pendingApothecary) {
        showStandFirmModal(result.state);
    }

    // P206 (b): lékárník — ptá se kouče-člověka i uprostřed tahu AI (server tah AI zastavil)
    if (result.state.pendingApothecary) {
        showApothecaryModal(result.state);
    }
}

/** P272: hráč kouče chytil bombu ⇒ zvýraznit legální pole hodu; klik na pole odešle odpověď (canvas click). */
function enterBombRethrow(state: import('./api/types').GameState): void {
    const pending = state.pendingBombRethrow;
    if (!pending) return;
    actionPanel.setSelectedMode('bomb_rethrow');
    stateManager.clearSelection();
    clearAllTargets();
    passTargets = pending.targets;
    stateManager.selectPlayer(pending.playerId);
    stateManager.setValidTargets('pass', passTargets.map(t => ({ x: t.x, y: t.y })));
    const name = state.players.find(p => p.id === pending.playerId)?.name ?? `#${pending.playerId}`;
    toast.info(`${name} caught the bomb — click a square to throw it on`);
    stateManager.setGameState(state); // re-render s cíli
}

/** P376 (ř. 261-264): kouč kopajících klikne na pole v půlce soupeře, kam míč umístí (zakroužkované = volba AI). */
function enterKickTarget(state: import('./api/types').GameState): void {
    const pending = state.pendingVolba;
    if (pending?.druh !== 'kick_target') return;
    actionPanel.setSelectedMode('kick_target');
    stateManager.clearSelection();
    clearAllTargets();
    passTargets = pending.options.map(o => ({ x: o.x, y: o.y, range: 'quick' }));
    stateManager.setValidTargets('pass', passTargets.map(t => ({ x: t.x, y: t.y })));
    toast.info('Kick-off: click the square in the opponent\'s half where you place the ball');
    stateManager.setGameState(state); // re-render s cíli
}

async function submitBombRethrow(targetX: number, targetY: number): Promise<void> {
    isProcessing = true;
    try {
        await answerQuestion(
            () => api.submitAction(matchId, 'resolve_bomb_rethrow', { targetX, targetY }),
            async result => {
                clearAllTargets();
                actionPanel.setSelectedMode(null);
                stateManager.clearSelection();
                await handleActionResult(result);
            },
            err => {
                console.error(err);
                toast.error('Bomb throw failed');
                const state = stateManager.getGameState();
                if (state) enterBombRethrow(state); // server odpověď nepřijal ⇒ otázka stále čeká
            },
        );
    } catch (err) {
        console.error(err);   // review P308 (7): chyba zpracování přijaté odpovědi — otázku znovu neukazovat
    } finally {
        isProcessing = false;
    }
}

/**
 * Odpověď na otázku kouči. Review P308 (7): dialog se znovu ukáže jen když server odpověď nepřijal; chyba až při
 * zpracování přijatého výsledku otázku znovu neukazuje (na serveru už nečeká).
 */
async function answerCoachQuestion(action: string, params: Record<string, unknown>, failure: string, reshow: () => void): Promise<void> {
    isProcessing = true;
    try {
        await answerQuestion(
            () => api.submitAction(matchId, action, params),
            async result => {
                await handleActionResult(result);
                clearAllTargets();
                actionPanel.setSelectedMode(null);
            },
            err => {
                console.error(err);
                toast.error(failure);
                reshow();
            },
        );
    } catch (err) {
        console.error(err);
    } finally {
        isProcessing = false;
    }
}

async function submitBomb(playerId: number, targetX: number, targetY: number): Promise<void> {
    isProcessing = true;
    try {
        const result = await api.submitAction(matchId, 'bomb_throw', { playerId, targetX, targetY });
        clearAllTargets();
        actionPanel.setSelectedMode(null);
        await handleActionResult(result);
    } catch (err) {
        console.error(err);
        toast.error('Bomb throw failed');
    } finally {
        isProcessing = false;
    }
}

function showJuggernautModal(state: import('./api/types').GameState): void {
    const pending = state.pendingJuggernaut;
    if (!pending) return;
    const nameOf = (id: number) => state.players.find(p => p.id === id)?.name ?? `#${id}`;
    juggernautModal.show(nameOf(pending.playerId), nameOf(pending.defenderId), run(async (params: Record<string, unknown>) => {
        await answerCoachQuestion('resolve_juggernaut', params, 'Juggernaut choice failed', () => { showJuggernautModal(state); });
    }));
}

function showPilingOnModal(state: import('./api/types').GameState): void {
    const pending = state.pendingPilingOn;
    if (!pending) return;
    const nameOf = (id: number) => state.players.find(p => p.id === id)?.name ?? `#${id}`;
    pilingOnModal.show(nameOf(pending.playerId), nameOf(pending.defenderId), pending.armour, run(async (params: Record<string, unknown>) => {
        await answerCoachQuestion('resolve_piling_on', params, 'Piling On choice failed', () => { showPilingOnModal(state); });
    }));
}

function showWrestleModal(state: import('./api/types').GameState): void {
    const pending = state.pendingWrestle;
    if (!pending) return;
    const nameOf = (id: number) => state.players.find(p => p.id === id)?.name ?? `#${id}`;
    wrestleModal.show(nameOf(pending.playerId), nameOf(pending.opponentId), run(async (params: Record<string, unknown>) => {
        await answerCoachQuestion('resolve_wrestle', params, 'Wrestle choice failed', () => { showWrestleModal(state); });
    }));
}

function showSideStepModal(state: import('./api/types').GameState): void {
    const pending = state.pendingSideStep;
    if (!pending) return;
    const name = state.players.find(p => p.id === pending.playerId)?.name ?? `#${pending.playerId}`;
    sideStepModal.show(pending, name, run(async (params: Record<string, unknown>) => {
        await answerCoachQuestion('resolve_side_step', params, 'Side Step choice failed', () => { showSideStepModal(state); });
    }));
}

function showVolbaModal(state: import('./api/types').GameState): void {
    const pending = state.pendingVolba;
    if (!pending) return;
    if (pending.druh === 'kick_target') {   // P376: pole výkopu se volí kliknutím na hřiště, ne v okně
        enterKickTarget(state);
        return;
    }
    const nameOf = (id: number) => state.players.find(p => p.id === id)?.name ?? `#${id}`;
    volbaModal.show(pending, nameOf, run(async (params: Record<string, unknown>) => {
        await answerCoachQuestion('resolve_volba', params, 'Choice failed', () => { showVolbaModal(state); });
    }));
}

function showDivingCatchModal(state: import('./api/types').GameState): void {
    const pending = state.pendingDivingCatch;
    if (!pending) return;
    const nameOf = (id: number) => state.players.find(p => p.id === id)?.name ?? `#${id}`;
    const attempting = pending.attemptingId !== null ? nameOf(pending.attemptingId) : null;
    divingCatchModal.show(pending, nameOf(pending.playerId), attempting, run(async (params: Record<string, unknown>) => {
        await answerCoachQuestion('resolve_diving_catch', params, 'Diving Catch choice failed', () => { showDivingCatchModal(state); });
    }));
}

function showRefereeModal(state: import('./api/types').GameState): void {
    const pending = state.pendingReferee;
    if (!pending) return;
    const name = state.players.find(p => p.id === pending.playerId)?.name ?? `#${pending.playerId}`;
    refereeModal.show(pending, name, run(async params => {
        await answerCoachQuestion('resolve_referee', params, 'Referee choice failed', () => { showRefereeModal(state); });
    }));
}

function showStandFirmModal(state: import('./api/types').GameState): void {
    const pending = state.pendingStandFirm;
    if (!pending) return;
    const nameOf = (id: number) => state.players.find(p => p.id === id)?.name ?? `#${id}`;
    const playerPos = state.players.find(p => p.id === pending.playerId)?.position ?? null;
    const dependsOn = (pending.pushToDependsOn ?? []).map(nameOf);
    standFirmModal.show(pending, nameOf(pending.playerId), nameOf(pending.attackerId), playerPos, dependsOn, run(async (params: Record<string, unknown>) => {
        await answerCoachQuestion('resolve_stand_firm', params, 'Stand Firm choice failed', () => { showStandFirmModal(state); });
    }));
}

function showGrabModal(state: import('./api/types').GameState): void {
    const pending = state.pendingGrab;
    if (!pending) return;
    const nameOf = (id: number) => state.players.find(p => p.id === id)?.name ?? `#${id}`;
    const dieFace = state.pendingBlock?.faces[pending.faceIndex] ?? '?';   // P366b: i blok Ball & Chain je čekající blok
    grabModal.show(pending, nameOf(pending.attackerId), nameOf(pending.defenderId), dieFace, run(async (params: Record<string, unknown>) => {
        await answerCoachQuestion('resolve_grab', params, 'Grab choice failed', () => { showGrabModal(state); });
    }));
}

function showApothecaryModal(state: import('./api/types').GameState): void {
    const pending = state.pendingApothecary;
    if (!pending) return;
    const nameOf = (id: number) => state.players.find(p => p.id === id)?.name ?? `#${id}`;
    apothecaryModal.show(pending, nameOf, run(async (params: Record<string, unknown>) => {
        isProcessing = true;
        try {
            const result = await api.submitAction(matchId, 'resolve_apothecary', params);
            await handleActionResult(result);
            clearAllTargets();
            actionPanel.setSelectedMode(null);
        } catch (err) {
            console.error(err);
            toast.error('Apothecary choice failed');
        } finally {
            isProcessing = false;
        }
    }));
}

function showBlockDiceModal(state: import('./api/types').GameState): void {
    const pending = state.pendingBlock;
    if (!pending) return;

    const attacker = state.players.find(p => p.id === pending.attackerId);
    const defender = state.players.find(p => p.id === pending.defenderId);
    const attackerName = attacker?.name ?? `#${pending.attackerId}`;
    const defenderName = defender?.name ?? `#${pending.defenderId}`;

    // BB2016 r. 633-634: kostku vybira trener silnejsiho hrace. Je-li to souper vedeny AI,
    // server volbu utocnika neprijme -- posila se jen potvrzeni hodu a follow-up.
    const chooser = pending.attackerChooses ? attacker : defender;
    const opponentPicks = state.aiTeam != null && chooser?.teamSide === state.aiTeam;

    blockDiceModal.show(
        pending,
        attackerName,
        defenderName,
        run(async (faceIndex: number | null, followUp: boolean) => {
            isProcessing = true;
            try {
                const result = await api.submitAction(
                    matchId,
                    'choose_block_die',
                    faceIndex === null ? { followUp } : { faceIndex, followUp },
                );
                await handleActionResult(result);
                clearAllTargets();
                actionPanel.setSelectedMode(null);
            } catch (err) {
                console.error(err);
                toast.error('Block choice failed');
            } finally {
                isProcessing = false;
            }
        }),
        run(async (type: string) => {
            isProcessing = true;
            try {
                const result = await api.submitAction(matchId, 'reroll_block', { type });
                await handleActionResult(result);
            } catch (err) {
                console.error(err);
                toast.error('Reroll failed');
            } finally {
                isProcessing = false;
            }
        }),
        opponentPicks,
    );
}

/** P308/P319/P320: kouč-člověk volí kostku bloku (ř. 633-634); po odpovědi server akci přehraje (a tah AI dohraje). */
function showBlockDieQuestion(state: import('./api/types').GameState): void {
    const pending = state.pendingBlockDie;
    if (!pending) return;
    const nameOf = (id: number) => state.players.find(p => p.id === id)?.name ?? `#${id}`;
    blockDiceModal.showCoachPick(pending, nameOf(pending.attackerId), nameOf(pending.defenderId), run(async (faceIndex: number) => {
        await answerCoachQuestion('resolve_block_die', { faceIndex }, 'Block die choice failed', () => { showBlockDieQuestion(state); });
    }));
}

function showRerollModal(state: import('./api/types').GameState): void {
    const pending = state.pendingReroll;
    if (!pending) return;

    const player = state.players.find(p => p.id === pending.playerId);
    const playerName = player?.name ?? `#${pending.playerId}`;

    rerollModal.show(
        pending,
        playerName,
        player?.position ?? null,
        run(async (choice: string) => {
            isProcessing = true;
            try {
                const plan = movePlan;
                const blitz = actionPanel.getSelectedMode() === 'blitz';
                const result = await api.submitAction(matchId, 'resolve_reroll', { choice });
                await handleActionResult(result);
                clearAllTargets();
                actionPanel.setSelectedMode(null);
                // P296: přehozený úhyb / GFI nechá pohyb otevřený — kouč táhne dál (plán trasy zůstává)
                movePlan = plan;
                await resumeMovePlan(blitz ? 'blitz' : 'move');
            } catch (err) {
                console.error(err);
                toast.error('Reroll failed');
            } finally {
                isProcessing = false;
            }
        }),
    );
}

let moveTargets: MoveTarget[] = [];
let blockTargets: BlockTarget[] = [];
let passTargets: PassTarget[] = [];
let handoffTargets: HandOffTarget[] = [];
let foulTargets: FoulTarget[] = [];
let setupSelectedPlayerId: number | null = null;
/** P296: naplánovaná trasa pohybu (první klik na cíl), kterou kouč proběhne celou nebo po krocích */
let movePlan: MovePlan | null = null;
const movePlanBar = new MovePlanBar(container);
let isProcessing = false;

// Skip animations on click during animation
canvas.addEventListener('dblclick', () => {
    if (animationQueue.isAnimating) {
        animationQueue.skip();
    }
});

// State change handler
stateManager.onChange(() => {
    const state = stateManager.getGameState();
    if (!state) return;
    const sel = stateManager.getSelection();
    renderFrame();   // simplify P296: dřív tu byla celá kopie renderFrame (každá změna překryvu dvakrát)

    scoreboard.update(state);
    actionPanel.update(state, stateManager.isPlayerTurn());
    reservesPanel.update(state, stateManager.isPlayerTurn());
    dugoutPanel.update(state);

    // Player card: show when a player is selected
    if (sel.selectedPlayerId) {
        const selected = state.players.find(p => p.id === sel.selectedPlayerId);
        if (selected) {
            playerCard.show(selected);
        } else {
            playerCard.hide();
        }
    } else {
        playerCard.hide();
    }
});

// Canvas mouse events
canvas.addEventListener('click', run(async (e: MouseEvent) => {
    if (isProcessing) return;

    const state = stateManager.getGameState();
    if (!state) return;

    const rect = canvas.getBoundingClientRect();
    const x = e.clientX - rect.left;
    const y = e.clientY - rect.top;
    const gridPos = renderer.geometry.pixelToGrid(x, y);
    if (!gridPos) return;

    const sel = stateManager.getSelection();
    const mode = actionPanel.getSelectedMode();

    // P376: čeká otázka, kam kopnout — jiný klik nic nedělá (server jinou akci nepřijme)
    if (state.pendingVolba?.druh === 'kick_target') {
        if (state.pendingVolba.options.some(o => o.x === gridPos.x && o.y === gridPos.y)) {
            await answerCoachQuestion('resolve_volba', { use: true, x: gridPos.x, y: gridPos.y }, 'Kick-off failed', () => { enterKickTarget(state); });
        }
        return;
    }
    // P272: čeká otázka, kam hodit chycenou bombu — jiný klik nic nedělá (server jinou akci nepřijme)
    if (state.pendingBombRethrow) {
        if (state.pendingBombRethrow.targets.some(t => t.x === gridPos.x && t.y === gridPos.y)) {
            await submitBombRethrow(gridPos.x, gridPos.y);
        }
        return;
    }

    // Setup mode: click pitch to place selected player
    if (state.phase === 'setup' && setupSelectedPlayerId !== null && stateManager.isPlayerTurn()) {
        await submitSetupPlayer(setupSelectedPlayerId, gridPos.x, gridPos.y);
        return;
    }

    // Multiple Block mode: two-target selection
    if (mode === 'multiple_block') {
        if (sel.selectedPlayerId) {
            const target = blockTargets.find(t => t.x === gridPos.x && t.y === gridPos.y);
            if (target) {
                if (sel.firstTargetId === null) {
                    // First target selected — store it and show remaining targets
                    const remaining = blockTargets.filter(t => t.playerId !== target.playerId);
                    stateManager.setFirstTarget(
                        target.playerId,
                        remaining.map(t => ({ x: t.x, y: t.y })),
                    );
                    actionPanel.setFirstTargetSelected(true);
                    actionPanel.update(state, stateManager.isPlayerTurn());
                    return;
                } else {
                    // Second target selected — submit
                    await submitMultipleBlock(sel.selectedPlayerId, sel.firstTargetId, target.playerId);
                    return;
                }
            }
        }

        // Select a player for multiple block
        const player = stateManager.getPlayerAtPosition(gridPos);
        if (player?.teamSide === state.activeTeam && stateManager.isPlayerTurn()) {
            // P304: komu server Multiple Block nabízí (i ležícímu s Jump Up, P303) — dřív jen stojícímu
            const cile = api.getBlockTargets(matchId, player.id, 'block');   // P305: souběžně s nabídkou
            cile.catch(() => undefined);
            if ((await offeredTo(player.id)).has('multiple_block')) {
                stateManager.selectPlayer(player.id);
                try {
                    blockTargets = await cile;
                    if (blockTargets.length >= 2) {
                        stateManager.setValidTargets(
                            'multiple_block',
                            blockTargets.map(t => ({ x: t.x, y: t.y })),
                        );
                    } else {
                        blockTargets = [];
                        toast.error('Need 2+ adjacent enemies for Multiple Block');
                    }
                } catch {
                    blockTargets = [];
                }
            }
        }
        return;
    }

    // Block/Blitz mode: clicking an enemy player submits block/blitz
    if (mode === 'block' || mode === 'blitz') {
        if (sel.selectedPlayerId) {
            const target = blockTargets.find(t => t.x === gridPos.x && t.y === gridPos.y);
            if (target) {
                await submitBlock(sel.selectedPlayerId, target.playerId, mode);
                return;
            }
            // P210 (16.10.2026): v Blitzu se běží kamkoli (ř. 346-349) -- klik na pole pohybu blitz
            // ohlásí (bez cíle) a hráč doběhne; rána pak z nového pole.
            if (mode === 'blitz' && moveTargets.some(t => t.x === gridPos.x && t.y === gridPos.y)) {
                await onMoveTargetClick(sel.selectedPlayerId, gridPos, 'blitz');
                return;
            }
        }

        // Select a player for block/blitz
        const player = stateManager.getPlayerAtPosition(gridPos);
        if (player?.teamSide === state.activeTeam && stateManager.isPlayerTurn()) {
            // P304/P305: komu server akci nabízí (blok i ležícímu s Jump Up, P303) — dřív stav a příznaky z klienta.
            //   Nabídka, cíle i pole pohybu Blitzu souběžně.
            const cile = api.getBlockTargets(matchId, player.id, mode).catch(() => [] as BlockTarget[]);
            const pole = mode === 'blitz' ? api.getValidMoves(matchId, player.id).catch(() => [] as MoveTarget[]) : Promise.resolve([] as MoveTarget[]);
            if ((await offeredTo(player.id)).has(mode)) {
                clearMovePlan();
                stateManager.selectPlayer(player.id);
                blockTargets = await cile;
                stateManager.setValidTargets(
                    mode === 'block' ? 'block' : 'blitz',
                    blockTargets.map(t => ({ x: t.x, y: t.y })),
                );
                // P210: blitzující dostane i pole pohybu (ohlašuje se před pohybem; ohlášený běží dál)
                moveTargets = await pole;
            }
        }
        return;
    }

    // Pass mode: select ball carrier then click a target square
    if (mode === 'pass') {
        if (sel.selectedPlayerId) {
            const target = passTargets.find(t => t.x === gridPos.x && t.y === gridPos.y);
            if (target) {
                await submitPass(sel.selectedPlayerId, gridPos.x, gridPos.y);
                return;
            }
        }

        // Select ball carrier for pass
        const player = stateManager.getPlayerAtPosition(gridPos);
        if (player?.teamSide === state.activeTeam && stateManager.isPlayerTurn()) {
            if ((await offeredTo(player.id)).has('pass')) {   // P305: nabídka serveru (dřív stav/míč z klienta)
                stateManager.selectPlayer(player.id);
                try {
                    passTargets = await api.getPassTargets(matchId, player.id);
                    stateManager.setValidTargets(
                        'pass',
                        passTargets.map(t => ({ x: t.x, y: t.y })),
                    );
                } catch {
                    passTargets = [];
                }
            }
        }
        return;
    }

    // P272 Bomb mode: select a Bombardier who has not moved, then click a target square (cíle jako u přihrávky)
    if (mode === 'bomb') {
        if (sel.selectedPlayerId) {
            const target = passTargets.find(t => t.x === gridPos.x && t.y === gridPos.y);
            if (target) {
                await submitBomb(sel.selectedPlayerId, gridPos.x, gridPos.y);
                return;
            }
        }
        const player = stateManager.getPlayerAtPosition(gridPos);
        if (player?.teamSide === state.activeTeam && stateManager.isPlayerTurn()) {
            // P301b: komu server hod bombou nabízí (Bombardier, nejednal, v kole se nehnul — RulesEngine)
            const cile = api.getPassTargets(matchId, player.id);   // P305: souběžně s nabídkou
            cile.catch(() => undefined);
            if ((await offeredTo(player.id)).has('bomb_throw')) {
                stateManager.selectPlayer(player.id);
                try {
                    passTargets = await cile;
                    stateManager.setValidTargets('pass', passTargets.map(t => ({ x: t.x, y: t.y })));
                } catch {
                    passTargets = [];
                }
            }
        }
        return;
    }

    // Hand-off mode: select ball carrier then click adjacent teammate
    if (mode === 'handoff') {
        if (sel.selectedPlayerId) {
            const target = handoffTargets.find(t => t.x === gridPos.x && t.y === gridPos.y);
            if (target) {
                await submitHandOff(sel.selectedPlayerId, target.playerId);
                return;
            }
        }

        // Select ball carrier for hand-off
        const player = stateManager.getPlayerAtPosition(gridPos);
        if (player?.teamSide === state.activeTeam && stateManager.isPlayerTurn()) {
            if ((await offeredTo(player.id)).has('hand_off')) {   // P305: nabídka serveru
                stateManager.selectPlayer(player.id);
                try {
                    handoffTargets = await api.getHandOffTargets(matchId, player.id);
                    stateManager.setValidTargets(
                        'handoff',
                        handoffTargets.map(t => ({ x: t.x, y: t.y })),
                    );
                } catch {
                    handoffTargets = [];
                }
            }
        }
        return;
    }

    // Foul mode: select a standing player then click adjacent prone/stunned enemy
    if (mode === 'foul') {
        if (sel.selectedPlayerId) {
            const target = foulTargets.find(t => t.x === gridPos.x && t.y === gridPos.y);
            if (target) {
                await submitFoul(sel.selectedPlayerId, target.playerId);
                return;
            }
        }

        // Select a player for foul
        const player = stateManager.getPlayerAtPosition(gridPos);
        if (player?.teamSide === state.activeTeam && stateManager.isPlayerTurn()) {
            if ((await offeredTo(player.id)).has('foul')) {   // P305: nabídka serveru
                stateManager.selectPlayer(player.id);
                try {
                    foulTargets = await api.getFoulTargets(matchId, player.id);
                    stateManager.setValidTargets(
                        'foul',
                        foulTargets.map(t => ({ x: t.x, y: t.y })),
                    );
                } catch {
                    foulTargets = [];
                }
            }
        }
        return;
    }

    // Move mode: if we have a selected player and valid targets, try to move
    if (sel.selectedPlayerId && sel.mode === 'move') {
        const isTarget = moveTargets.some(t => t.x === gridPos.x && t.y === gridPos.y);
        if (isTarget) {
            await onMoveTargetClick(sel.selectedPlayerId, gridPos, 'move');
            return;
        }
    }

    // Default: try to select a player for movement
    const player = stateManager.getPlayerAtPosition(gridPos);

    if (player?.teamSide === state.activeTeam && stateManager.isPlayerTurn()) {
        clearMovePlan();
        stateManager.selectPlayer(player.id);

        if ((await offeredTo(player.id)).has('move')) {   // P305: nabídka serveru (dřív stav a hasMoved z klienta)
            try {
                moveTargets = await api.getValidMoves(matchId, player.id);
                stateManager.setValidTargets(
                    'move',
                    moveTargets.map(t => ({ x: t.x, y: t.y })),
                );
            } catch {
                moveTargets = [];
            }
        }
    } else {
        stateManager.clearSelection();
        clearAllTargets();
        stateManager.setGameState(state);
    }
}));

canvas.addEventListener('mousemove', (e: MouseEvent) => {
    const rect = canvas.getBoundingClientRect();
    const x = e.clientX - rect.left;
    const y = e.clientY - rect.top;
    const gridPos = renderer.geometry.pixelToGrid(x, y);

    stateManager.setHoveredCell(gridPos);

    if (gridPos) {
        const player = stateManager.getPlayerAtPosition(gridPos);
        if (player) {
            const gs = stateManager.getGameState();
            const team = gs ? (player.teamSide === 'home' ? gs.homeTeam : gs.awayTeam) : null;
            tooltip.show(player, e.clientX, e.clientY, team?.raceName);
        } else {
            tooltip.hide();
        }
    } else {
        tooltip.hide();
    }
});

canvas.addEventListener('mouseleave', () => {
    tooltip.hide();
    stateManager.setHoveredCell(null);
});

// Drag & drop for setup phase
canvas.addEventListener('dragover', (e: DragEvent) => {
    const state = stateManager.getGameState();
    if (state?.phase !== 'setup' || !stateManager.isPlayerTurn()) return;
    e.preventDefault();
    if (e.dataTransfer) e.dataTransfer.dropEffect = 'move';
});

canvas.addEventListener('drop', run(async (e: DragEvent) => {
    e.preventDefault();
    const state = stateManager.getGameState();
    if (state?.phase !== 'setup' || !stateManager.isPlayerTurn()) return;
    if (isProcessing) return;

    const playerIdStr = e.dataTransfer?.getData('text/plain');
    if (!playerIdStr) return;
    const playerId = parseInt(playerIdStr, 10);
    if (isNaN(playerId)) return;

    const rect = canvas.getBoundingClientRect();
    const x = e.clientX - rect.left;
    const y = e.clientY - rect.top;
    const gridPos = renderer.geometry.pixelToGrid(x, y);
    if (!gridPos) return;

    await submitSetupPlayer(playerId, gridPos.x, gridPos.y);
}));

function clearAllTargets(): void {
    clearMovePlan();
    moveTargets = [];
    blockTargets = [];
    passTargets = [];
    handoffTargets = [];
    foulTargets = [];
}

/** P305: nabídka serveru k danému stavu — stav se nemění na místě, nový přijde jako nový objekt. */
let offerCache: { state: unknown; actions: Promise<AvailableAction[]> } | null = null;

/**
 * P301b: které akce server hráči teď nabízí (`RulesEngine::getAvailableActions`) — pravidla nabídky jen na serveru.
 * P305: jeden dotaz na stav (dřív při každém kliku a kroku plánu).
 */
async function offeredTo(playerId: number): Promise<Set<string>> {
    const state = stateManager.getGameState();
    if (offerCache?.state !== state) {
        offerCache = { state, actions: api.getAvailableActions(matchId) };
    }
    // P304: chyba spojení není „nic nenabízí“ — kouč se o ní dozví (dřív se tiše smazal plán pohybu)
    try {
        const actions = await offerCache.actions;
        return new Set(actions.filter(a => a.playerId === playerId).map(a => a.type));
    } catch {
        offerCache = null;
        toast.error('Could not load available actions');
        return new Set();
    }
}

function clearMovePlan(): void {
    movePlan = null;
    movePlanBar.hide();
}

/**
 * P296: klik na pole pohybu. Napoprvé trasu jen naplánuje a ukáže (lišta Go / Step / Cancel); druhý klik na týž
 * cíl ji proběhne celou.
 */
async function onMoveTargetClick(playerId: number, cell: Position, mode: 'move' | 'blitz'): Promise<void> {
    const click = clickTarget(movePlan, playerId, cell);
    if (click.kind === 'go') {
        await runMovePlan('go', mode);
        return;
    }
    movePlan = click.plan;
    showMovePlanBar(mode);
    stateManager.setHoveredCell(stateManager.getSelection().hoveredCell);   // překreslit s trasou
}

function showMovePlanBar(mode: 'move' | 'blitz'): void {
    const target = planTarget(movePlan, moveTargets);
    const player = movePlan ? stateManager.getPlayerById(movePlan.playerId) : null;
    if (!target || !player) {
        clearMovePlan();
        return;
    }
    movePlanBar.show(player.name, describePlan(target), (choice: MovePlanChoice) => {
        if (isProcessing) return;
        if (choice === 'cancel') {
            clearMovePlan();
            stateManager.setHoveredCell(stateManager.getSelection().hoveredCell);
            return;
        }
        void runMovePlan(choice, mode);
    });
}

/** Celá trasa, nebo jen její první pole (`partial` — server nechá pohyb otevřený a trasu spočítá znovu). */
async function runMovePlan(choice: 'go' | 'step', mode: 'move' | 'blitz'): Promise<void> {
    const plan = movePlan;
    if (!plan) return;
    const kam = choice === 'go' ? plan.target : nextStep(plan, moveTargets);
    if (!kam) {
        clearMovePlan();
        return;
    }
    const partial = choice === 'step';
    movePlanBar.hide();
    if (mode === 'blitz') {
        await submitBlitzMove(plan.playerId, kam.x, kam.y, partial);
    } else {
        await submitMove(plan.playerId, kam.x, kam.y, partial);
    }
    // i po „Go“: přerušil-li trasu dialog přehozu, po něm se k cíli pokračuje
    movePlan = plan;
    await resumeMovePlan(mode);
}

/**
 * P296: po kroku (i po dialogu přehozu úhybu) — je-li pohyb hráče kouče pořád otevřený, znovu ho vybrat, načíst
 * pole pohybu z nového místa a plán ponechat, dokud je cíl dosažitelný. Čeká-li jiná otázka, nic nedělat.
 */
async function resumeMovePlan(mode: 'move' | 'blitz'): Promise<void> {
    const state = stateManager.getGameState();
    const id = state?.openMovePlayerId;
    if (state?.pendingReroll) {
        movePlanBar.hide();   // plán čeká na odpověď v dialogu přehozu (pokračuje se z něj)
        return;
    }
    // P301b: pokračovat jen, když server hráči pohyb (v Blitzu i ránu) nabízí — čeká-li jakákoli otázka, nabízí jen
    //   odpověď na ni (dřív tu byl vlastní seznam čekajících otázek a chyběly v něm Grab a Stand Firm)
    if (!state || id == null || !stateManager.isPlayerTurn()) {
        clearMovePlan();
        return;
    }
    // review P296 + P304: nabídka, pole pohybu i cíle rány naráz (dřív nabídka napřed, pak zbytek — po každém kroku)
    const [offered, moves, blocks] = await Promise.all([
        offeredTo(id),
        api.getValidMoves(matchId, id).catch(() => [] as MoveTarget[]),
        mode === 'blitz' ? api.getBlockTargets(matchId, id, 'blitz').catch(() => [] as BlockTarget[]) : Promise.resolve([] as BlockTarget[]),
    ]);
    if (!(offered.has('move') || (mode === 'blitz' && offered.has('blitz')))) {
        clearMovePlan();
        return;
    }
    stateManager.selectPlayer(id);
    moveTargets = moves;
    if (mode === 'blitz') {
        actionPanel.setSelectedMode('blitz');
        blockTargets = blocks;
        stateManager.setValidTargets('blitz', blockTargets.map(t => ({ x: t.x, y: t.y })));
    } else {
        stateManager.setValidTargets('move', moveTargets.map(t => ({ x: t.x, y: t.y })));
    }
    movePlan = planAfterStep(movePlan, id, moveTargets);
    if (movePlan) {
        showMovePlanBar(mode);
    } else {
        movePlanBar.hide();
    }
}

async function submitMove(playerId: number, x: number, y: number, partial = false): Promise<void> {
    isProcessing = true;
    try {
        const result = await api.submitAction(matchId, 'move', { playerId, x, y, partial });
        await handleActionResult(result);
        clearAllTargets();
    } catch (err) {
        console.error(err);
        toast.error('Move failed');
    } finally {
        isProcessing = false;
    }
}

/** P210: Blitz s volným pohybem -- napřed ohlásit (BLITZ bez cíle), pak doběhnout; cíle rány z nového pole. */
async function submitBlitzMove(playerId: number, x: number, y: number, partial = false): Promise<void> {
    isProcessing = true;
    try {
        if (stateManager.getGameState()?.declaredBlitzerId !== playerId) {
            const declared = await api.submitAction(matchId, 'blitz', { playerId });
            await handleActionResult(declared);
            if (stateManager.getGameState()?.declaredBlitzerId !== playerId) {
                return;   // ohlášení propadlo (Wild Animal, Bone-head …) -- výsledek ukázal handleActionResult
            }
        }
        const result = await api.submitAction(matchId, 'move', { playerId, x, y, partial });
        await handleActionResult(result);
        clearAllTargets();
        stateManager.selectPlayer(playerId);
        blockTargets = await api.getBlockTargets(matchId, playerId, 'blitz');
        stateManager.setValidTargets('blitz', blockTargets.map(t => ({ x: t.x, y: t.y })));
    } catch (err) {
        console.error(err);
        toast.error('Blitz move failed');
    } finally {
        isProcessing = false;
    }
}

async function submitBlock(playerId: number, targetId: number, action: string): Promise<void> {
    isProcessing = true;
    try {
        const result = await api.submitAction(matchId, action, { playerId, targetId });
        await handleActionResult(result);
        clearAllTargets();
        actionPanel.setSelectedMode(null);
    } catch (err) {
        console.error(err);
        toast.error('Block failed');
    } finally {
        isProcessing = false;
    }
}

async function submitMultipleBlock(playerId: number, targetId: number, targetId2: number): Promise<void> {
    isProcessing = true;
    try {
        const result = await api.submitAction(matchId, 'multiple_block', { playerId, targetId, targetId2 });
        await handleActionResult(result);
        clearAllTargets();
        actionPanel.setSelectedMode(null);
    } catch (err) {
        console.error(err);
        toast.error('Multiple Block failed');
    } finally {
        isProcessing = false;
    }
}

async function submitPass(playerId: number, targetX: number, targetY: number): Promise<void> {
    isProcessing = true;
    try {
        const result = await api.submitAction(matchId, 'pass', { playerId, targetX, targetY });
        await handleActionResult(result);
        clearAllTargets();
        actionPanel.setSelectedMode(null);
    } catch (err) {
        console.error(err);
        toast.error('Pass failed');
    } finally {
        isProcessing = false;
    }
}

async function submitHandOff(playerId: number, targetId: number): Promise<void> {
    isProcessing = true;
    try {
        const result = await api.submitAction(matchId, 'hand_off', { playerId, targetId });
        await handleActionResult(result);
        clearAllTargets();
        actionPanel.setSelectedMode(null);
    } catch (err) {
        console.error(err);
        toast.error('Hand-off failed');
    } finally {
        isProcessing = false;
    }
}

async function submitFoul(playerId: number, targetId: number): Promise<void> {
    isProcessing = true;
    try {
        const result = await api.submitAction(matchId, 'foul', { playerId, targetId });
        await handleActionResult(result);
        clearAllTargets();
        actionPanel.setSelectedMode(null);
    } catch (err) {
        console.error(err);
        toast.error('Foul failed');
    } finally {
        isProcessing = false;
    }
}

function handleReservesSelect(playerId: number): void {
    setupSelectedPlayerId = playerId;
    reservesPanel.setSelectedPlayer(playerId);
}

async function submitSetupPlayer(playerId: number, x: number, y: number): Promise<void> {
    isProcessing = true;
    try {
        const result = await api.submitAction(matchId, 'setup_player', { playerId, x, y });
        gameLog.addEvents(result.events);
        stateManager.setGameState(result.state);
        setupSelectedPlayerId = null;
        reservesPanel.setSelectedPlayer(null);
    } catch (err) {
        console.error(err);
        toast.error('Setup failed');
    } finally {
        isProcessing = false;
    }
}


async function handlePanelAction(action: string): Promise<void> {
    // Toggle mode buttons
    const toggleModes: Record<string, string> = {
        toggle_block: 'block',
        toggle_multiple_block: 'multiple_block',
        toggle_blitz: 'blitz',
        toggle_pass: 'pass',
        toggle_handoff: 'handoff',
        toggle_foul: 'foul',
        toggle_bomb: 'bomb',
    };

    if (action in toggleModes) {
        const targetMode = toggleModes[action];
        const current = actionPanel.getSelectedMode();
        actionPanel.setSelectedMode(current === targetMode ? null : targetMode);
        stateManager.clearSelection();
        clearAllTargets();
        const state = stateManager.getGameState();
        if (state) stateManager.setGameState(state); // re-render
        return;
    }

    if (isProcessing) return;
    isProcessing = true;
    try {
        const result = await api.submitAction(matchId, action);
        await handleActionResult(result);
        clearAllTargets();
        actionPanel.setSelectedMode(null);
    } catch (err) {
        console.error(err);
        toast.error('Action failed');
    } finally {
        isProcessing = false;
    }
}

// Keyboard shortcuts
document.addEventListener('keydown', (e: KeyboardEvent) => {
    const state = stateManager.getGameState();
    if (!state) return;

    const key = e.key.toLowerCase();

    // Toggle skill display mode: S (works anytime)
    if (key === 's' && !e.ctrlKey && !e.metaKey) {
        const mode = tooltip.toggleSkillMode();
        toast.info(mode === 'learned' ? 'Skills: learned only' : 'Skills: all');
        return;
    }

    if (isProcessing || animationQueue.isAnimating) return;
    if (!stateManager.isPlayerTurn()) return;

    // End Turn: Space or Enter (only during PLAY phase)
    if ((key === ' ' || key === 'enter') && state.phase === 'play') {
        e.preventDefault();
        run(handlePanelAction)('end_turn');
        return;
    }

    // Cancel selection: Escape
    if (key === 'escape') {
        e.preventDefault();
        stateManager.clearSelection();
        clearAllTargets();
        actionPanel.setSelectedMode(null);
        stateManager.setGameState(state);
        return;
    }

    // Mode toggles (only during PLAY phase)
    if (state.phase !== 'play') return;

    const modeKeys: Record<string, string> = {
        b: 'block',
        m: 'multiple_block',
        z: 'blitz',
        p: 'pass',
        h: 'handoff',
        f: 'foul',
    };

    if (key in modeKeys) {
        e.preventDefault();
        const targetMode = modeKeys[key];
        const current = actionPanel.getSelectedMode();
        actionPanel.setSelectedMode(current === targetMode ? null : targetMode);
        stateManager.clearSelection();
        clearAllTargets();
        stateManager.setGameState(state);
    }
});

// Replay: load all events for finished games
async function initReplay(): Promise<void> {
    try {
        const events = await api.getAllEvents(matchId);
        if (events.length === 0) return;

        replayControlsEl.hidden = false;
        replayControls.setEvents(events);
        replayControls.setOnStep((event) => {
            gameLog.addEvents([event]);
        });
    } catch (err) {
        console.error(err);
        toast.error('Failed to load replay');
    }
}

/** Check for level-ups on game over and show modal for each eligible player */
async function checkLevelUps(): Promise<void> {
    const state = stateManager.getGameState();
    if (state?.phase !== 'game_over') return;

    // Collect unique player IDs from both teams
    const playerIds = state.players
        .filter(p => p.playerId > 0)
        .map(p => p.playerId);

    const uniqueIds = [...new Set(playerIds)];

    for (const playerId of uniqueIds) {
        try {
            const skills = await api.getAvailableSkills(playerId);
            if (!skills.can_advance) continue;
            if (skills.normal.length === 0 && skills.double.length === 0) continue;

            const player = state.players.find(p => p.playerId === playerId);
            const playerName = player?.name ?? `Player #${playerId}`;

            await new Promise<void>((resolve) => {
                levelUpModal.show(
                    playerName,
                    skills,
                    run(async (skillId) => {
                        try {
                            await api.advancePlayer(playerId, skillId);
                            toast.success(`${playerName} learned a new skill!`);
                        } catch {
                            toast.error('Failed to advance player');
                        }
                        resolve();
                    }),
                    () => { resolve(); },
                );
            });
        } catch {
            // Player not eligible, skip silently
        }
    }
}

// Load initial state
async function init(): Promise<void> {
    try {
        const state = await api.getMatchState(matchId);
        stateManager.setGameState(state);

        // 30.10.2026: čekající otázka na Diving Catch i po obnovení stránky — přednost před vším (viz handleActionResult)
        if (state.pendingDivingCatch) {
            showDivingCatchModal(state);
        } else if (state.pendingJuggernaut) {
            showJuggernautModal(state); // P309: i po obnovení stránky
        } else if (state.pendingPilingOn) {
            showPilingOnModal(state); // P310: i po obnovení stránky
        } else if (state.pendingWrestle) {
            showWrestleModal(state); // P312: i po obnovení stránky
        } else if (state.pendingSideStep) {
            showSideStepModal(state); // P312
        } else if (state.pendingVolba) {
            showVolbaModal(state);
        } else if (state.pendingBombRethrow) {
            enterBombRethrow(state); // P272: i po obnovení stránky
        } else if (state.pendingReferee) {
            showRefereeModal(state); // P291: i po obnovení stránky
        } else if (state.pendingBlockDie) {
            showBlockDieQuestion(state); // P308: i po obnovení stránky
        } else {
            // Show block dice modal if there's a pending block on load
            if (state.pendingBlock && !state.pendingGrab && !state.pendingStandFirm && state.aiTeam !== state.activeTeam) {
                showBlockDiceModal(state);
            }
            // P292: čekající přehoz i po obnovení stránky — server jinou akci nepřijme
            if (state.pendingReroll) {
                showRerollModal(state);
            }
            // P224: čekající otázka na Grab i po obnovení stránky — server jinou akci nepřijme
            if (state.pendingGrab) {
                showGrabModal(state);
            }
            // P226: čekající otázka na Stand Firm i po obnovení stránky
            if (state.pendingStandFirm && !state.pendingApothecary) {
                showStandFirmModal(state);
            }
            // review 16.10.: čekající volba o lékárníkovi i po obnovení stránky — server jinou akci nepřijme
            if (state.pendingApothecary) {
                showApothecaryModal(state);
            }
        }

        // Initialize replay controls for finished games
        if (state.phase === 'game_over') {
            run(initReplay)();
            run(checkLevelUps)();
        }
    } catch (err) {
        console.error(err);
        toast.error('Failed to load match state');
    }
}

run(init)();
