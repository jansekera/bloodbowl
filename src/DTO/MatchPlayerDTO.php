<?php

declare(strict_types=1);

namespace App\DTO;

use App\Enum\PlayerState;
use App\ValueObject\Raw;
use App\Enum\SkillName;
use App\Enum\TeamSide;
use App\ValueObject\PlayerStats;
use App\ValueObject\Position;

final class MatchPlayerDTO
{
    /** Rasa hvězdy (`raceName`): „Players with Animosity never hate Star Players, regardless of their race“ (FAQ ř. 9285-9290). */
    public const string RASA_HVEZDY = 'Star';

    /**
     * @param list<SkillName> $skills
     * @param list<string> $learnedSkills
     */
    public function __construct(
        private readonly int $id,
        private readonly int $playerId,
        private readonly string $name,
        private readonly int $number,
        private readonly string $positionalName,
        private readonly PlayerStats $stats,
        private readonly array $skills,
        private readonly TeamSide $teamSide,
        private PlayerState $state,
        private ?Position $position,
        private bool $hasMoved,
        private bool $hasActed,
        private int $movementRemaining,
        private bool $usedBlitz,
        // P351 (8.12.2026): hodnota hráče ve zlaťácích (cena pozice + naučené skilly, rules_bb2016.txt ř. 2513-2522)
        //   — bomba podle ní váží zásah (uživatel: „cena pole se měří podle ceny hráče“).
        private int $cost,
        private bool $lostTacklezones = false,
        private bool $proUsedThisTurn = false,
        private bool $rooted = false,
        private bool $bigGuyStupefied = false,
        private readonly ?string $raceName = null,
        private readonly array $learnedSkills = [],
        // ⭐ 18.09.2026: `rules_bb2016.txt` r. 8540-8541 -- Sure Feet 1x za kolo
        private bool $sureFeetUsedThisTurn = false,
        // ⭐ 21.09.2026: `rules_bb2016.txt` r. 960-962 a 8089-8090 -- Dodge prehodi
        //   jen JEDEN neuspesny uhyb za kolo
        private bool $dodgeUsedThisTurn = false,
        // ⭐ 21.09.2026: `rules_bb2016.txt` r. 7988-7991 -- Break Tackle 1x za kolo
        private bool $breakTackleUsedThisTurn = false,
        // ⭐ BALIK G 24.09.2026: `rules_bb2016.txt` r. 1477-1481 (Sweltering Heat)
        //   -- "On a roll of 1 the player collapses and MAY NOT BE SET UP for the
        //   next kick-off." Neni to KO: KO ma navratovy hod, tohle ne. Priznak se
        //   SPOTREBUJE pri nejblizsim rozestaveni, takze vypadne presne jedno.
        private bool $outNextSetup = false,
        private bool $playedThisDrive = false,
        private bool $bloodlustHungry = false,
        // 08.10.2026: `rules_bb2016.txt` ř. 706-707 -- "a player may not turn face up
        //   on the turn they are Stunned"
        private bool $stunnedThisTurn = false,
        // 09.10.2026: `rules_bb2016.txt` ř. 675 -- "you may not move when you take a Block
        //   Action". Hráč se v tomto kole pohnul nebo vstal (`hasMoved` znamená něco jiného:
        //   pohyb je UKONČEN).
        private bool $movedThisTurn = false,
        // P277 (10.11.2026): `rules_bb2016.txt` ř. 8277 -- „A player may only use the Leap skill once per turn“.
        //   Dřív jen v rámci jedné cesty (Pathfinder), tah přerušený přehozem šel skočit znovu.
        private bool $leapUsedThisTurn = false,
    ) {}

    /**
     * @param list<SkillName> $skills
     * @param list<string> $learnedSkills
     */
    public static function create(
        int $id,
        int $playerId,
        string $name,
        int $number,
        string $positionalName,
        PlayerStats $stats,
        array $skills,
        TeamSide $teamSide,
        Position $position,
        int $cost,
        ?string $raceName = null,
        array $learnedSkills = [],
    ): self {
        return new self(
            id: $id,
            playerId: $playerId,
            name: $name,
            number: $number,
            positionalName: $positionalName,
            stats: $stats,
            skills: $skills,
            teamSide: $teamSide,
            state: PlayerState::STANDING,
            position: $position,
            hasMoved: false,
            hasActed: false,
            movementRemaining: $stats->getMovement(),
            usedBlitz: false,
            cost: $cost,
            raceName: $raceName,
            learnedSkills: $learnedSkills,
        );
    }

    public function getId(): int
    {
        return $this->id;
    }
    public function getPlayerId(): int
    {
        return $this->playerId;
    }
    public function getName(): string
    {
        return $this->name;
    }

    /** Hodnota hráče ve zlaťácích (P351). */
    public function getCost(): int
    {
        return $this->cost;
    }
    public function getNumber(): int
    {
        return $this->number;
    }
    public function getPositionalName(): string
    {
        return $this->positionalName;
    }
    public function getStats(): PlayerStats
    {
        return $this->stats;
    }
    /** @return list<SkillName> */
    public function getSkills(): array
    {
        return $this->skills;
    }
    public function getTeamSide(): TeamSide
    {
        return $this->teamSide;
    }
    public function getState(): PlayerState
    {
        return $this->state;
    }
    public function getPosition(): ?Position
    {
        return $this->position;
    }

    /** Pozice hrace, ktery na hristi byt MUSI. */
    public function requirePosition(): Position
    {
        return $this->position ?? throw new \LogicException("Player {$this->getId()} is not on the pitch");
    }
    public function hasMoved(): bool
    {
        return $this->hasMoved;
    }
    public function hasActed(): bool
    {
        return $this->hasActed;
    }
    public function getMovementRemaining(): int
    {
        return $this->movementRemaining;
    }
    public function hasUsedBlitz(): bool
    {
        return $this->usedBlitz;
    }
    public function hasLostTacklezones(): bool
    {
        return $this->lostTacklezones;
    }
    public function isProUsedThisTurn(): bool
    {
        return $this->proUsedThisTurn;
    }
    public function isLeapUsedThisTurn(): bool
    {
        return $this->leapUsedThisTurn;
    }

    public function withLeapUsedThisTurn(bool $used): self
    {
        $clone = clone $this;
        $clone->leapUsedThisTurn = $used;
        return $clone;
    }

    public function isSureFeetUsedThisTurn(): bool
    {
        return $this->sureFeetUsedThisTurn;
    }
    public function isDodgeUsedThisTurn(): bool
    {
        return $this->dodgeUsedThisTurn;
    }
    public function isBreakTackleUsedThisTurn(): bool
    {
        return $this->breakTackleUsedThisTurn;
    }

    /**
     * ⭐ Sweltering Heat (r. 1477-1481): hrac zkolaboval a NESMI byt
     * rozestaven pri nejblizsim vykopu. Vzor: C++ `outNextSetup`
     * (`engine/src/game_simulator.cpp:213-218, 389-393`).
     */
    public function isOutNextSetup(): bool
    {
        return $this->outNextSetup;
    }

    public function withOutNextSetup(bool $out): self
    {
        $clone = clone $this;
        $clone->outNextSetup = $out;

        return $clone;
    }

    /**
     * ⭐ Secret Weapon (r. 8451-8454): po drivu se vylucuje kazdy, kdo v nem
     * HRAL, i kdyz uz na hristi neni. Nastavuje se pri vykopu, maze pri resetu.
     */
    public function isPlayedThisDrive(): bool
    {
        return $this->playedThisDrive;
    }

    /** Blood Lust hozeno 1: na konci akce se musi nakrmit (`rules_bb2016.txt` r. 7925-7947). */
    public function isBloodlustHungry(): bool
    {
        return $this->bloodlustHungry;
    }

    public function withBloodlustHungry(bool $hungry): self
    {
        $clone = clone $this;
        $clone->bloodlustHungry = $hungry;

        return $clone;
    }

    public function withPlayedThisDrive(bool $played): self
    {
        $clone = clone $this;
        $clone->playedThisDrive = $played;

        return $clone;
    }
    public function getRaceName(): ?string
    {
        return $this->raceName;
    }
    /** @return list<string> */
    public function getLearnedSkills(): array
    {
        return $this->learnedSkills;
    }

    public function hasSkill(SkillName $skillName): bool
    {
        return in_array($skillName, $this->skills, true);
    }

    /**
     * Smí hráč dovednost POUŽÍT? P365 (12. 12. 2026): `rules_bb2016.txt` ř. 7832-7834 „A Ball & Chain player may never
     * use the Diving Tackle, Frenzy, Kick-Off Return, Leap, Pass Block or Shadowing skills“ — dřív se nekontrolovalo
     * (Frenzy a Leap se ho netýkají: hraje jen akci Ball & Chain). Jedno místo pro všechna použití.
     */
    public function smiPouzit(SkillName $skillName): bool
    {
        return $this->hasSkill($skillName)
            && ($this->hasSkill(SkillName::BallAndChain) === false || in_array($skillName, self::ZAKAZANE_S_BALL_AND_CHAIN, true) === false)
            && (($this->isRooted() === false && $this->hasLostTacklezones() === false) || in_array($skillName, self::POHYB_NEBO_LEHNUTI, true) === false);
    }

    /** @var list<SkillName> ř. 7832-7834 */
    private const array ZAKAZANE_S_BALL_AND_CHAIN = [
        SkillName::DivingTackle, SkillName::Frenzy, SkillName::KickOffReturn, SkillName::Leap, SkillName::PassBlock, SkillName::Shadowing,
    ];

    /**
     * Review 12. 12. 2026 (M2): dovednosti, kterými se hráč dobrovolně pohne z pole nebo si lehne. Zakořeněný „may not …
     * use any skill that would allow him to move out of his current square or be Placed Prone“ (ř. 8578-8579); po Bone
     * Head / Really Stupid a Hypnotic Gaze „may not … voluntarily move“ (ř. 7984-7986, 8186-8187) — dřív Pass Block,
     * Shadowing i Diving Tackle takového hráče brali.
     *
     * @var list<SkillName>
     */
    private const array POHYB_NEBO_LEHNUTI = [
        SkillName::DivingTackle, SkillName::KickOffReturn, SkillName::Leap, SkillName::PassBlock, SkillName::Shadowing,
    ];

    public function canAct(): bool
    {
        return $this->state->canAct() && $this->hasActed === false;
    }

    /**
     * Smí hráč vzít akci Block (i Multiple Block)? `rules_bb2016.txt` ř. 674-676: "a player
     * who stands up may not take a Block Action, because you may not move when you take a
     * Block Action." Pohyb + rána je Blitz (ř. 347-352), jeden za kolo týmu.
     * OPRAVENO 08.10.2026 (audit parity, nález 2): hlídalo se jen `canAct()`, takže hráč
     * po akci Move ještě blokoval a týmový blitz zůstal nepoužitý. Vzor: C++
     * `rules_engine.cpp:107`.
     * Jump Up (ř. 8200-8204): blok z lehu, hráč se před ním nehýbe.
     * OPRAVENO 09.10.2026 (review P186, H1): zákaz stál na `hasMoved`, což znamená "pohyb
     * je ukončen", ne "hráč se pohnul". Po úhybu / GFI úspěšně přehozeném v dialogu
     * (tehdy `RerollHandler::applySuccess`, od P294 přehrání akce) pohyb ukončen není -- člověk smí táhnout dál --
     * a hráč proto po pohybu ještě blokoval. Zákaz se odvozuje z `movedThisTurn`.
     */
    public function canTakeBlockAction(): bool
    {
        if ($this->movedThisTurn === true) {
            return false;
        }

        return $this->canAct()
            || ($this->state === PlayerState::PRONE && $this->hasActed === false && $this->hasSkill(SkillName::JumpUp));
    }

    /**
     * Smí hráč ohlásit Blitz? Stojící, který nejednal, nebo LEŽÍCÍ, který ještě nejednal -- vstane
     * na začátku akce (`rules_bb2016.txt` ř. 670-676: „The player may take any Action other than a Block Action“;
     * Blitz Block Action není). OPRAVENO 19.11.2026 (P86) -- dřív `canAct()`, tedy jen stojící. Vzor: C++ 38e4fd85.
     * Ball & Chain a týmový limit hlídá `RulesEngine`.
     */
    /**
     * Smí ohlásit akci jinou než Block (Move, Blitz, Pass, Hand-off, Foul, Throw Team-Mate, Hypnotic Gaze)? I ležící:
     * `rules_bb2016.txt` ř. 670-676 „The player may take any Action other than a Block Action“ (vstane na začátku
     * akce, ř. 690-695). P86 (blitz), P316 (24.11.2026, ostatní; dřív `canTakeBlitzAction` jen pro blitz).
     */
    public function canDeclareNonBlockAction(): bool
    {
        return $this->canAct() || ($this->state === PlayerState::PRONE && $this->hasActed === false);
    }

    public function canMove(): bool
    {
        return ($this->state === PlayerState::STANDING || $this->state === PlayerState::PRONE) && $this->hasMoved === false;
    }

    /**
     * STAND_PAT (PHP25): hrac se vedome neaktivuje. Smi kazdy, kdo by mohl jednat
     * nebo se hnout -- i lezici smi zustat lezet.
     */
    public function canStandPat(): bool
    {
        return $this->canAct() || $this->canMove();
    }

    // --- Mutation methods (used by engine) ---

    public function withState(PlayerState $state): self
    {
        $clone = clone $this;
        $clone->state = $state;
        if ($state !== PlayerState::STUNNED) {
            $clone->stunnedThisTurn = false;
        }
        // Zakoreneni konci, jakmile hrac nestoji -- sraženy, polozeny i odneseny
        //   (`rules_bb2016.txt` r. 8575-8576). Vzor: C++ `game_state.cpp:83`.
        if ($state !== PlayerState::STANDING) {
            $clone->rooted = false;
        }
        return $clone;
    }

    /**
     * Drzi pole proti odtlaceni? Vzor: C++ `block_handler.cpp:308` `holdsGround`.
     * - zakoreneny vzdy a proti komukoli ("may not be pushed back for any reason",
     *   r. 8578-8579) -- neni to volba jeho trenera;
     * - Stand Firm jen STOJICI (r. 1824-1825: vlezu funguji jen Extraordinary
     *   skilly) a jen proti souperi -- vlastni trener volne pole rad bere.
     */
    public function holdsGround(TeamSide $blockingSide): bool
    {
        if ($this->rooted === true) {
            return true;
        }

        return $this->state === PlayerState::STANDING
            && $this->hasSkill(SkillName::StandFirm)
            && $this->teamSide !== $blockingSide;
    }

    /**
     * Omráčen výsledkem tabulky zranění v PRÁVĚ BĚŽÍCÍM kole (`rules_bb2016.txt` ř. 703-707):
     * "All face-down players are turned face up at the end of their team's next turn ...
     * a player may not turn face up on the turn they are Stunned." Příznak drží hráče lícem
     * dolů přes konec kola, ve kterém byl omráčen; maže se na začátku kola jeho týmu
     * (`GameState::resetPlayersForNewTurn`). Vzor: C++ `injury.cpp:55`, `turn_handler.cpp:23`.
     */
    public function withStunned(): self
    {
        $clone = $this->withState(PlayerState::STUNNED);
        $clone->stunnedThisTurn = true;

        return $clone;
    }

    public function isStunnedThisTurn(): bool
    {
        return $this->stunnedThisTurn;
    }

    public function withStunnedThisTurn(bool $stunnedThisTurn): self
    {
        $clone = clone $this;
        $clone->stunnedThisTurn = $stunnedThisTurn;

        return $clone;
    }

    /**
     * Hráč se v tomto kole pohnul nebo vstal -- nastavuje KAŽDÝ pohyb od prvního pole
     * (`MoveHandler::resolve`), maže začátek kola jeho týmu
     * (`GameState::resetPlayersForNewTurn`). Na rozdíl od `hasMoved` neříká, že pohyb skončil.
     * Stojí na něm zákazy "may not move": akce Block (`rules_bb2016.txt` ř. 674-676)
     * a hod bombou (ř. 7953-7954).
     */
    public function hasMovedThisTurn(): bool
    {
        return $this->movedThisTurn;
    }

    public function withMovedThisTurn(bool $movedThisTurn): self
    {
        $clone = clone $this;
        $clone->movedThisTurn = $movedThisTurn;

        return $clone;
    }

    public function withPosition(?Position $position): self
    {
        $clone = clone $this;
        $clone->position = $position;
        return $clone;
    }

    public function withHasMoved(bool $hasMoved): self
    {
        $clone = clone $this;
        $clone->hasMoved = $hasMoved;
        return $clone;
    }

    public function withHasActed(bool $hasActed): self
    {
        $clone = clone $this;
        $clone->hasActed = $hasActed;
        return $clone;
    }

    public function withMovementRemaining(int $remaining): self
    {
        $clone = clone $this;
        $clone->movementRemaining = $remaining;
        return $clone;
    }

    public function withUsedBlitz(bool $usedBlitz): self
    {
        $clone = clone $this;
        $clone->usedBlitz = $usedBlitz;
        return $clone;
    }

    public function withLostTacklezones(bool $lost): self
    {
        $clone = clone $this;
        $clone->lostTacklezones = $lost;
        return $clone;
    }

    /**
     * ⛔ DOPLNENO 11.09.2026 (PHP15 b/d): „zakorenení" po neuspesnem hodu
     *   Take Root. `rules_bb2016.txt` r. 8575-8576: „his MA is considered 0
     *   **until a drive ends, or he is Knocked Down or Placed Prone**."
     *   ⇒ Je to STAV, KTERY PRETRVAVA PRES KOLA. PHP ho nedrzelo vubec,
     *   takze Treeman priste zase normalne chodil.
     * ⚠️ C++ ma `player.rooted` (`big_guy_handler.cpp:121`).
     */
    public function isRooted(): bool
    {
        return $this->rooted;
    }

    /**
     * ⛔ DOPLNENO 11.09.2026 (PHP15b): „otupení" po neuspesne kontrole
     *   BoneHead / Really Stupid. `rules_bb2016.txt` r. 7985-7986 (BoneHead)
     *   a r. 8401-8405 (Really Stupid): „The player loses his tackle zones
     *   ... **until he manages to roll a 2 or better at the start of a future
     *   Action or the drive ends**."
     *   ⇒ Stav PRETRVAVA PRES KOLA. PHP `lostTacklezones` kazde kolo MAZALO
     *   (`GameState::resetPlayersForNewTurn`), takze otupení vydrzelo
     *   presne jedno kolo a pak zmizelo samo.
     * ⚠️ C++ ma `bigGuyStupefied` a pri resetu kola dela
     *   `lostTacklezones = bigGuyStupefied` (`game_state.cpp:71-72`),
     *   maze az na konci drivu (`game_simulator.cpp:141,208`).
     */
    public function isBigGuyStupefied(): bool
    {
        return $this->bigGuyStupefied;
    }

    public function withBigGuyStupefied(bool $stupefied): self
    {
        $clone = clone $this;
        $clone->bigGuyStupefied = $stupefied;

        return $clone;
    }

    public function withRooted(bool $rooted): self
    {
        $clone = clone $this;
        $clone->rooted = $rooted;

        return $clone;
    }

    public function withProUsedThisTurn(bool $used): self
    {
        $clone = clone $this;
        $clone->proUsedThisTurn = $used;
        return $clone;
    }

    public function withSureFeetUsedThisTurn(bool $used): self
    {
        $clone = clone $this;
        $clone->sureFeetUsedThisTurn = $used;
        return $clone;
    }

    public function withDodgeUsedThisTurn(bool $used): self
    {
        $clone = clone $this;
        $clone->dodgeUsedThisTurn = $used;
        return $clone;
    }

    public function withBreakTackleUsedThisTurn(bool $used): self
    {
        $clone = clone $this;
        $clone->breakTackleUsedThisTurn = $used;
        return $clone;
    }

    /** P351: hodnota hráče po změně výbavy (CLI soupisky s dokoupenými skilly, developed_rosters.php). */
    public function withCost(int $cost): self
    {
        $clone = clone $this;
        $clone->cost = $cost;
        return $clone;
    }

    /** @param list<SkillName> $skills */
    public function withSkills(array $skills): self
    {
        return new self(
            id: $this->id,
            playerId: $this->playerId,
            name: $this->name,
            number: $this->number,
            positionalName: $this->positionalName,
            stats: $this->stats,
            skills: $skills,
            teamSide: $this->teamSide,
            state: $this->state,
            position: $this->position,
            hasMoved: $this->hasMoved,
            hasActed: $this->hasActed,
            movementRemaining: $this->movementRemaining,
            usedBlitz: $this->usedBlitz,
            cost: $this->cost,
            lostTacklezones: $this->lostTacklezones,
            proUsedThisTurn: $this->proUsedThisTurn,
            rooted: $this->rooted,
            bigGuyStupefied: $this->bigGuyStupefied,
            raceName: $this->raceName,
            learnedSkills: $this->learnedSkills,   // OPRAVENO 8.12.2026 (P351) — dřív se naučené skilly ztratily
            sureFeetUsedThisTurn: $this->sureFeetUsedThisTurn,
            dodgeUsedThisTurn: $this->dodgeUsedThisTurn,
            breakTackleUsedThisTurn: $this->breakTackleUsedThisTurn,
            outNextSetup: $this->outNextSetup,
            playedThisDrive: $this->playedThisDrive,
            bloodlustHungry: $this->bloodlustHungry,
            stunnedThisTurn: $this->stunnedThisTurn,
            movedThisTurn: $this->movedThisTurn,
            leapUsedThisTurn: $this->leapUsedThisTurn,
        );
    }

    /**
     * @return array<string, mixed>
     */
    public function toArray(): array
    {
        return [
            'id' => $this->id,
            'playerId' => $this->playerId,
            'name' => $this->name,
            'number' => $this->number,
            'positionalName' => $this->positionalName,
            'cost' => $this->cost,
            'stats' => $this->stats->toArray(),
            'skills' => array_map(fn(SkillName $s) => $s->value, $this->skills),
            'teamSide' => $this->teamSide->value,
            'state' => $this->state->value,
            'position' => $this->position?->toArray(),
            'hasMoved' => $this->hasMoved,
            'hasActed' => $this->hasActed,
            'movementRemaining' => $this->movementRemaining,
            'lostTacklezones' => $this->lostTacklezones,
            'proUsedThisTurn' => $this->proUsedThisTurn,
            'sureFeetUsedThisTurn' => $this->sureFeetUsedThisTurn,
            'dodgeUsedThisTurn' => $this->dodgeUsedThisTurn,
            'breakTackleUsedThisTurn' => $this->breakTackleUsedThisTurn,
            'outNextSetup' => $this->outNextSetup,
            'playedThisDrive' => $this->playedThisDrive,
            'bloodlustHungry' => $this->bloodlustHungry,
            'stunnedThisTurn' => $this->stunnedThisTurn,
            'leapUsedThisTurn' => $this->leapUsedThisTurn,
            'movedThisTurn' => $this->movedThisTurn,
            'rooted' => $this->rooted,
            'bigGuyStupefied' => $this->bigGuyStupefied,
            'raceName' => $this->raceName,
            'learnedSkills' => $this->learnedSkills,
        ];
    }

    /**
     * @param array<string, mixed> $data
     */
    public static function fromArray(array $data): self
    {
        return new self(
            id: Raw::int($data, 'id'),
            playerId: Raw::int($data, 'playerId'),
            name: Raw::string($data, 'name'),
            number: Raw::int($data, 'number'),
            positionalName: Raw::string($data, 'positionalName'),
            stats: new PlayerStats(
                movement: Raw::int(Raw::arr($data, 'stats'), 'movement'),
                strength: Raw::int(Raw::arr($data, 'stats'), 'strength'),
                agility: Raw::int(Raw::arr($data, 'stats'), 'agility'),
                armour: Raw::int(Raw::arr($data, 'stats'), 'armour'),
            ),
            skills: array_map(SkillName::from(...), Raw::strings($data['skills'] ?? null, 'skills')),
            teamSide: TeamSide::from(Raw::string($data, 'teamSide')),
            state: PlayerState::from(Raw::string($data, 'state')),
            position: isset($data['position']) ? new Position(Raw::int(Raw::arr($data, 'position'), 'x'), Raw::int(Raw::arr($data, 'position'), 'y')) : null,
            hasMoved: (bool) $data['hasMoved'],
            hasActed: (bool) $data['hasActed'],
            movementRemaining: Raw::intOr($data, 'movementRemaining', 0),
            usedBlitz: (bool) ($data['usedBlitz'] ?? false),
            cost: Raw::int($data, 'cost'),
            lostTacklezones: (bool) ($data['lostTacklezones'] ?? false),
            proUsedThisTurn: (bool) ($data['proUsedThisTurn'] ?? false),
            rooted: (bool) ($data['rooted'] ?? false),
            bigGuyStupefied: (bool) ($data['bigGuyStupefied'] ?? false),
            raceName: Raw::nullableString($data, 'raceName'),
            learnedSkills: Raw::strings($data['learnedSkills'] ?? [], 'learnedSkills'),
            sureFeetUsedThisTurn: (bool) ($data['sureFeetUsedThisTurn'] ?? false),
            dodgeUsedThisTurn: (bool) ($data['dodgeUsedThisTurn'] ?? false),
            breakTackleUsedThisTurn: (bool) ($data['breakTackleUsedThisTurn'] ?? false),
            outNextSetup: (bool) ($data['outNextSetup'] ?? false),
            playedThisDrive: (bool) ($data['playedThisDrive'] ?? false),
            bloodlustHungry: (bool) ($data['bloodlustHungry'] ?? false),
            stunnedThisTurn: (bool) ($data['stunnedThisTurn'] ?? false),
            // Stav uložený před 09.10.2026 klíč nemá: tehdy zákaz bloku stál na `hasMoved`,
            //   takže se z něj při načtení odvodí (rozehrané kolo se dohraje po staru).
            movedThisTurn: (bool) ($data['movedThisTurn'] ?? $data['hasMoved']),
            leapUsedThisTurn: (bool) ($data['leapUsedThisTurn'] ?? false),
        );
    }
}
