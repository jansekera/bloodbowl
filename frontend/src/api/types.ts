/** Grid position on the Blood Bowl pitch (26 wide x 15 tall) */
export interface Position {
    x: number;
    y: number;
}

export interface PlayerStats {
    movement: number;
    strength: number;
    agility: number;
    armour: number;
}

export interface SkillInfo {
    id: number;
    name: string;
    category: string;
}

/** A player on the pitch during a match */
export interface MatchPlayer {
    id: number;
    playerId: number;
    name: string;
    number: number;
    positionalName: string;
    stats: PlayerStats;
    skills: string[];
    state: 'standing' | 'prone' | 'stunned' | 'ko' | 'injured' | 'dead' | 'ejected' | 'off_pitch';
    position: Position | null;
    hasMoved: boolean;
    hasActed: boolean;
    movementRemaining: number;
    teamSide: 'home' | 'away';
    lostTacklezones?: boolean;
    proUsedThisTurn?: boolean;
    learnedSkills?: string[];
}

/** Ball state */
export interface BallState {
    position: Position | null;
    isHeld: boolean;
    carrierId: number | null;
}

/** Pending block dice waiting for player choice */
export interface PendingBlock {
    attackerId: number;
    defenderId: number;
    faces: string[];
    attackerChooses: boolean;
    isBlitz: boolean;
    isFrenzy: boolean;
    proAvailable: boolean;
    teamRerollAvailable: boolean;
    rerollUsed: boolean;
}

/** Otázka kouči-člověku na přehoz nepovedeného hodu (pohyb, míč, velcí hráči, hody); P294: vždy přehráním */
export interface PendingReroll {
    rollType: 'dodge' | 'gfi' | 'pickup' | 'catch' | 'leap' | 'leap_gfi' | 'bone_head' | 'really_stupid' | 'wild_animal'
        | 'pass' | 'bomb' | 'ttm' | 'ttm_landing' | 'always_hungry' | 'jump_up' | 'stand_up' | 'animosity';
    playerId: number;
    target: number;
    roll: number;
    proAvailable: boolean;
    teamRerollAvailable: boolean;
    targetX: number;
    targetY: number;
    /** Pro neprošel: týmový přehoz už jen hodu Pro (ř. 8385-8387) */
    proFailed?: boolean;
    /** P306 A7: popisek, kategorie a následek odmítnutí posílá server (`App\Enum\RollType`) */
    label: string;
    category: 'move' | 'ball' | 'big_guy' | 'throw';
    consequence: string | null;
}

/** P206 (b): čekající volba o lékárníkovi */
export interface PendingApothecary {
    offers: { playerId: number; kind: 'ko' | 'casualty'; result: string | null; x: number | null; y: number | null; regeneration: boolean }[];
    turnover: boolean;
    stage: 'offer' | 'choose';
    chosenPlayerId: number | null;
    options: string[];
}

/** P224: čekající otázka, jestli útočník použije Grab (volná pole vedle obránce) */
export interface PendingGrab {
    kind: 'block' | 'bnc';
    attackerId: number;
    defenderId: number;
    squares: { x: number; y: number }[];
    /** index zvolené kostky v pendingBlock.faces (i kind 'bnc' = blok Ball & Chain, P366b: follow-up povinný) */
    faceIndex: number;
}

/** P226: čekající otázka, jestli hráč kouče-člověka použije Stand Firm (playerId ≠ defenderId = řetěz) */
export interface PendingStandFirm {
    playerId: number;
    attackerId: number;
    defenderId: number;
    /** 'block' (Block/Blitz), 'bnc' (Ball & Chain), 'mb' (Multiple Block) */
    kind: 'block' | 'bnc' | 'mb';
    /** zvolená strana kostky (Pushed vs Knock-down, ř. 8511-8513); null = B&C odtlačuje ležícího bez bloku */
    face: string | null;
    /** index zvolené kostky v pendingBlock.faces (kind 'block') */
    faceIndex: number;
    /** kam by hráč bez Stand Firm šel; null = do davu */
    pushTo: { x: number; y: number } | null;
    /** útočník-člověk se smí po odpovědi „ne“ Grabem rozhodnout pro jiné pole (pushTo je bez Grabu) */
    grabPossible?: boolean;
    /** hráči v řetězu, kteří ještě neodpověděli -- pushTo závisí na jejich Stand Firm */
    pushToDependsOn?: number[];
}

/**
 * P291: rozhodčí vylučuje hráče kouče-člověka — úplatek / protest? U faulu (`foul`) je stav okamžik otázky (jen
 * k zobrazení) a server akci po odpovědi přehraje; u tajné zbraně na konci drive čekají další hráči ve frontě `queue`.
 */
export interface PendingReferee {
    playerId: number;
    foul: boolean;
    canBribe: boolean;
    canArgue: boolean;
    queue: number[];
}

/**
 * 30.10.2026: kouč-člověk volí, jestli jeho hráč použije Diving Catch (`rules_bb2016.txt` ř. 8065-8071).
 * Stav je okamžik otázky (rozpracovaná akce, jen k zobrazení); po odpovědi ji server přehraje.
 */
export interface PendingDivingCatch {
    playerId: number;
    /** prázdné pole v jeho tackle zóně, kam míč dopadá */
    landing: { x: number; y: number };
    /** varianta B (30.10.2026): počet DALŠÍCH hráčů s Diving Catch v dosahu dopadu */
    otherCandidates: number;
    /** hráč, který už se pokouší (null = nikdo); dva pokusy se ruší (ř. 8069-8071) */
    attemptingId: number | null;
}

/**
 * P272 (10.11.2026): hráč kouče-člověka chytil / zachytil bombu a musí ji hned hodit dál (`rules_bb2016.txt`
 * ř. 7959-7963); kouč volí kam. Stav je okamžik otázky (jen k zobrazení); po odpovědi server akci přehraje.
 */
export interface PendingBombRethrow {
    playerId: number;
    /** legální pole hodu z pole hráče (s pásmem pravítka) */
    targets: PassTarget[];
    /** pole, které by zvolil engine */
    suggested: { x: number; y: number } | null;
}

/**
 * P308: AI blokuje hráče kouče-člověka a kostku vybírá obránce (`rules_bb2016.txt` ř. 633-634: „The coach of the
 * stronger player picks which block dice is used“). Stav je okamžik otázky (jen k zobrazení); po odpovědi
 * (`resolve_block_die`, `faceIndex`) server akci AI přehraje se stejnými kostkami.
 */
export interface PendingBlockDie {
    attackerId: number;
    defenderId: number;
    faces: string[];
    isFrenzy: boolean;
    /** P319/P320: volí útočník-člověk (Multiple Block, Ball & Chain), jinak obránce */
    attackerChooses: boolean;
}

/**
 * P309 (20.11.2026): útočník kouče-člověka s Juggernautem hodil v blitzu Both Down — brát jako Pushed?
 * (`rules_bb2016.txt` ř. 8191-8195 „may choose“). Stav je okamžik otázky; po odpovědi server akci přehraje.
 */
export interface PendingJuggernaut {
    playerId: number;
    defenderId: number;
}

/**
 * P310 (24.11.2026): útočník kouče-člověka smí použít Piling On (`rules_bb2016.txt` ř. 8361-8371) — za týmový přehoz
 * přehodit brnění (`armour`, vydrželo) nebo zranění (padlo Stunned) a lehnout si. Po odpovědi server akci přehraje.
 */
export interface PendingPilingOn {
    playerId: number;
    defenderId: number;
    armour: boolean;
}

/** P312 (24.11.2026): Both Down, hráč kouče-člověka má Wrestle — použít? (`rules_bb2016.txt` ř. 8670-8676) */
export interface PendingWrestle {
    playerId: number;
    opponentId: number;
}

/** P312: odtlačený hráč kouče-člověka se Side Step — kam (ř. 8474-8478); `suggested` = volba AI. */
export interface PendingSideStep {
    playerId: number;
    squares: { x: number; y: number }[];
    suggested: { x: number; y: number };
}

/**
 * Volba kouče z nabídky (12. 12. 2026, server `PendingVolbaDTO`): `kick_off_return` a `pass_block` = {playerId, x, y},
 * `bnc_smer` = {playerId, dx, dy}, `touchback`, `diving_tackle`, `bnc_gfi`, `shadowing`, `shadowing_kdo` = {playerId} (14. 12.). `suggested` = volba AI (null = AI by nepoužila); `canDecline` = smí „nepoužít“.
 */
export interface PendingVolba {
    druh: 'kick_off_return' | 'pass_block' | 'bnc_smer' | 'touchback' | 'diving_tackle' | 'bnc_gfi' | 'shadowing' | 'shadowing_kdo' | 'dodge_blok' | 'break_tackle' | 'kick' | 'dump_off' | 'kick_target' | 'animosity';
    options: Record<string, number>[];
    suggested: Record<string, number> | null;
    canDecline: boolean;
}

/** Full game state sent from the server */
export interface GameState {
    matchId: number;
    half: number;
    activeTeam: 'home' | 'away';
    phase: 'coin_toss' | 'setup' | 'kickoff' | 'play' | 'touchdown' | 'half_time' | 'game_over';
    homeTeam: TeamState;
    awayTeam: TeamState;
    players: MatchPlayer[];
    ball: BallState;
    kickingTeam: 'home' | 'away' | null;
    aiTeam: 'home' | 'away' | null;
    weather: string;
    pendingBlock?: PendingBlock | null;
    pendingReroll?: PendingReroll | null;
    /** P210: hráč, který ohlásil Blitz a ještě nedal ránu (chodí kamkoli, pak jedna rána). */
    declaredBlitzerId?: number | null;
    /** P296: hráč, jehož pohyb je otevřený (po ráně v Blitzu, po kroku kouče, po přehozeném úhybu) — smí táhnout dál. Server `GameState::openMovePlayerId`. */
    openMovePlayerId?: number | null;
    pendingApothecary?: PendingApothecary | null;
    pendingGrab?: PendingGrab | null;
    pendingStandFirm?: PendingStandFirm | null;
    pendingDivingCatch?: PendingDivingCatch | null;
    pendingBombRethrow?: PendingBombRethrow | null;
    pendingReferee?: PendingReferee | null;
    pendingBlockDie?: PendingBlockDie | null;
    pendingJuggernaut?: PendingJuggernaut | null;
    pendingPilingOn?: PendingPilingOn | null;
    pendingWrestle?: PendingWrestle | null;
    pendingSideStep?: PendingSideStep | null;
    /** P358: Blitz! — míč je ve vzduchu (kopající hrají bonusové kolo), dopadne sem po jeho konci. Server `GameState::kickoffLanding`. */
    kickoffLanding?: Position | null;
    pendingVolba?: PendingVolba | null;
}

export interface TeamState {
    teamId: number;
    name: string;
    raceName: string;
    side: 'home' | 'away';
    score: number;
    rerolls: number;
    /** Leader přehoz (0/1) vedený zvlášť — jde použít jen s Leaderem na hřišti (rules ř. 8264-8266). */
    leaderRerolls?: number;
    /** Server (`GameState::toClientArray`): je Leader na hřišti, takže Leader přehoz jde použít. */
    leaderRerollUsable?: boolean;
    rerollUsedThisTurn: boolean;
    turnNumber: number;
    blitzUsedThisTurn: boolean;
    passUsedThisTurn: boolean;
    foulUsedThisTurn: boolean;
}

/** Single step in a movement path */
export interface PathStep {
    x: number;
    y: number;
    dodge: boolean;
    gfi: boolean;
    dodgeTarget?: number;
    /** Skok (Leap): hod na AG, stojí 2 pole (P389). API je posílá vždy; chybí jen u kroku, který si frontend
     *  staví sám pro kreslení (`drawRerollSituation`). */
    leap?: boolean;
    /** Pole pohybu od začátku tohoto pohybu po tento krok včetně (skok = 2), bez polí za vstání (P389) */
    cost?: number;
}

/** Move target with risk info */
export interface MoveTarget {
    x: number;
    y: number;
    dodges: number;
    gfis: number;
    path?: PathStep[];
    successChance?: number;
}

/** Action result from submitting an action */
export interface ActionResult {
    success: boolean;
    turnover: boolean;
    events: GameEvent[];
    state: GameState;
}

/** Game event from the event log */
export interface GameEvent {
    type: string;
    description: string;
    data: Record<string, unknown>;
}

/** Block target info */
export interface BlockTarget {
    playerId: number;
    name: string;
    x: number;
    y: number;
    diceCount: number;
    attackerChooses: boolean;
}

/** Available action for the UI */
export interface AvailableAction {
    type: string;
    playerId?: number;
}

/** Pass target with range info */
export interface PassTarget {
    x: number;
    y: number;
    range: string;
}

/** Foul target info */
export interface FoulTarget {
    playerId: number;
    name: string;
    x: number;
    y: number;
}

/** Hand-off target info */
export interface HandOffTarget {
    playerId: number;
    name: string;
    x: number;
    y: number;
}

/** Available skills for player advancement */
export interface AvailableSkills {
    normal: SkillInfo[];
    double: SkillInfo[];
    can_advance: boolean;
}

/** Team info from the API */
export interface Team {
    id: number;
    name: string;
    race_name: string;
    treasury: number;
    rerolls: number;
    player_count: number;
}

/** Race info from the API */
export interface Race {
    id: number;
    name: string;
    reroll_cost: number;
    has_apothecary: boolean;
    positionals: Positional[];
}

export interface Positional {
    id: number;
    name: string;
    max_count: number;
    cost: number;
    stats: PlayerStats;
    starting_skills: SkillInfo[];
}
