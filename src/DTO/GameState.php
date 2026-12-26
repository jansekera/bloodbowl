<?php

declare(strict_types=1);

namespace App\DTO;

use App\Enum\GamePhase;
use App\ValueObject\Raw;
use App\Enum\PlayerState;
use App\Enum\SkillName;
use App\Enum\TeamSide;
use App\Enum\Weather;
use App\ValueObject\Position;
use App\DTO\PendingBlockDTO;
use App\DTO\PendingRerollDTO;

final class GameState
{
    /**
     * @param array<int, MatchPlayerDTO> $players keyed by match player id
     */
    public function __construct(
        private readonly int $matchId,
        private int $half,
        private GamePhase $phase,
        private TeamSide $activeTeam,
        private TeamStateDTO $homeTeam,
        private TeamStateDTO $awayTeam,
        private array $players,
        private BallState $ball,
        private ?TeamSide $kickingTeam,
        private ?TeamSide $aiTeam = null,
        private Weather $weather = Weather::NICE,
        private ?PendingBlockDTO $pendingBlock = null,
        private ?PendingRerollDTO $pendingReroll = null,
        // P301 (11.11.2026): hrac, jehoz aktivace prave probiha -- „a player must finish his Action before another
        //   player can take one“ (`rules_bb2016.txt` r. 423-429). Nastavi ji akce hrace, uzavre akce jineho hrace
        //   nebo konec kola (`ActionResolver::resolveAkce`). Nahrazuje tri odvozovani: pokracovani blitzu po rane
        //   (P81), uzavirani ohlaseneho blitzu (P210) a smycku P297 pres `movedThisTurn`.
        private ?int $activePlayerId = null,
        // P210 (16.10.2026): aktivni hrac OHLASIL blitz a jeste nedal ranu (`rules_bb2016.txt` r. 346-349: cil se
        //   pri ohlaseni nerika, rana kdykoli behem pohybu). P305 (16.11.2026): vlastnost aktivace, ne samostatny
        //   hrac -- propadne s ni (akce jineho hrace, konec kola); dřív pole `declaredBlitzerId` ručně mazané
        //   na třech místech vedle `activePlayerId`.
        private bool $blitzDeclared = false,
        // P206 (b), 16.10.2026: čekající volba kouče o lékárníkovi po akci (viz PendingApothecaryDTO).
        private ?PendingApothecaryDTO $pendingApothecary = null,
        // P224, 21.10.2026: čekající otázka kouče, jestli útočník použije Grab (viz PendingGrabDTO).
        private ?PendingGrabDTO $pendingGrab = null,
        // P226, 21.10.2026: čekající otázka kouče, jestli jeho hráč použije Stand Firm (viz PendingStandFirmDTO).
        private ?PendingStandFirmDTO $pendingStandFirm = null,
        // 30.10.2026: čekající otázka kouče, jestli jeho hráč použije Diving Catch (viz PendingDivingCatchDTO).
        private ?PendingDivingCatchDTO $pendingDivingCatch = null,
        // P272, 10.11.2026: čekající otázka kouče, kam jeho hráč hodí chycenou bombu (viz PendingBombRethrowDTO).
        private ?PendingBombRethrowDTO $pendingBombRethrow = null,
        // P291, 10.11.2026: rozhodčí vylučuje hráče kouče-člověka — úplatek / protest? (viz PendingRefereeDTO)
        private ?PendingRefereeDTO $pendingReferee = null,
        // P308, 20.11.2026: AI blokuje hráče kouče-člověka a kostku vybírá obránce (viz PendingBlockDieDTO).
        private ?PendingBlockDieDTO $pendingBlockDie = null,
        // P309, 20.11.2026: útočník kouče-člověka s Juggernautem hodil v blitzu Both Down — brát jako Pushed? (viz PendingJuggernautDTO)
        private ?PendingJuggernautDTO $pendingJuggernaut = null,
        // P310, 24.11.2026: útočník kouče-člověka smí použít Piling On (viz PendingPilingOnDTO).
        private ?PendingPilingOnDTO $pendingPilingOn = null,
        // P312, 24.11.2026: Wrestle a pole Side Step jako volba kouče-člověka (viz PendingWrestleDTO, PendingSideStepDTO).
        private ?PendingWrestleDTO $pendingWrestle = null,
        private ?PendingSideStepDTO $pendingSideStep = null,
        // P358, 12.12.2026: Blitz! (ř. 1334-1341) — míč je ve vzduchu, kopající hrají bonusové kolo; tady je místo,
        //   kam míč po kole dopadne (C++ `kickoffBallInAir` + `kickoffLanding`). Jinak null.
        private ?Position $kickoffLanding = null,
        // 12.12.2026: volba kouče z nabídky — Kick-Off Return, Pass Block, natočení Ball & Chain (viz PendingVolbaDTO).
        private ?PendingVolbaDTO $pendingVolba = null,
        // P363: hráč s Pass Block srážen ve vlastním tahu (proti Dump-Off) — turnover, „your turn ends as soon as the
        //   results of the pass and the block are resolved“ (ř. 8357-8360); vyřídí `ActionResolver::dohratAkci`.
        private bool $turnoverPoAkci = false,
        // Review M4 (13. 12. 2026): kdo kopal úvodní výkop zápasu — ve druhém poločase kope druhý tým (ř. 1015-1017).
        //   Zapíše ho první výkop (`SetupHandler::resolveEndSetup`); `kickingTeam` se po touchdownu mění (P354).
        private ?TeamSide $uvodniKopajici = null,
    ) {}

    /**
     * @param array<int, MatchPlayerDTO> $players
     */
    public static function create(
        int $matchId,
        TeamStateDTO $homeTeam,
        TeamStateDTO $awayTeam,
        array $players,
        TeamSide $receivingTeam,
    ): self {
        return (new self(
            matchId: $matchId,
            half: 1,
            phase: GamePhase::SETUP,
            activeTeam: $receivingTeam,
            homeTeam: $homeTeam,
            awayTeam: $awayTeam,
            players: $players,
            ball: BallState::offPitch(),
            kickingTeam: $receivingTeam->opponent(),
        ))->zacatekRozestaveni($receivingTeam->opponent());
    }

    /**
     * Začátek rozestavení před výkopem (začátek zápasu, poločas, touchdown) — jediné místo, které určuje, kdo se
     * rozestavuje první. Ř. 314: „The kicking team always sets up first.“ OPRAVENO 13. 12. 2026 (review M4) — na
     * začátku zápasu a o poločase se dřív rozestavoval napřed přijímající, po touchdownu kopající.
     */
    public function zacatekRozestaveni(TeamSide $kopajici): self
    {
        return $this->withPhase(GamePhase::SETUP)->withBall(BallState::offPitch())->withKickingTeam($kopajici)->withActiveTeam($kopajici);
    }

    public function getMatchId(): int
    {
        return $this->matchId;
    }
    public function getHalf(): int
    {
        return $this->half;
    }
    public function getPhase(): GamePhase
    {
        return $this->phase;
    }
    public function getActiveTeam(): TeamSide
    {
        return $this->activeTeam;
    }
    public function getHomeTeam(): TeamStateDTO
    {
        return $this->homeTeam;
    }
    public function getAwayTeam(): TeamStateDTO
    {
        return $this->awayTeam;
    }
    public function getBall(): BallState
    {
        return $this->ball;
    }
    public function getKickingTeam(): ?TeamSide
    {
        return $this->kickingTeam;
    }
    public function getAiTeam(): ?TeamSide
    {
        return $this->aiTeam;
    }
    public function getWeather(): Weather
    {
        return $this->weather;
    }
    public function getPendingBlock(): ?PendingBlockDTO
    {
        return $this->pendingBlock;
    }
    public function getPendingReroll(): ?PendingRerollDTO
    {
        return $this->pendingReroll;
    }

    /**
     * Strana, jejíž trenér vybírá kostku čekajícího bloku. `rules_bb2016.txt` ř. 633-634:
     * "The coach of the stronger player picks which block dice is used."
     */
    public function getPendingBlockChooserSide(): ?TeamSide
    {
        if ($this->pendingBlock === null) {
            return null;
        }
        $chooserId = $this->pendingBlock->isAttackerChooses()
            ? $this->pendingBlock->getAttackerId()
            : $this->pendingBlock->getDefenderId();

        return $this->requirePlayer($chooserId)->getTeamSide();
    }

    public function getTeamState(TeamSide $side): TeamStateDTO
    {
        return $side === TeamSide::HOME ? $this->homeTeam : $this->awayTeam;
    }

    /**
     * Leader (`rules_bb2016.txt` ř. 8264-8266): „the Leader re-roll may only be used so long as at least one player with
     * the Leader skill is on the pitch - even if they are Prone or Stunned!“ Parita s C++ `leaderOnPitch`.
     */
    public function leaderOnPitch(TeamSide $side): bool
    {
        foreach ($this->getPlayersOnPitch($side) as $p) {
            if ($p->hasSkill(SkillName::Leader) === true) {
                return true;
            }
        }
        return false;
    }

    /** Týmové přehozy, které teď jdou použít: běžné + Leader přehoz s Leaderem na hřišti. Parita s C++ `usableTeamRerolls`. */
    public function usableTeamRerolls(TeamSide $side): int
    {
        $tym = $this->getTeamState($side);
        return $tym->getRerolls() + ($tym->getLeaderRerolls() > 0 && $this->leaderOnPitch($side) === true ? $tym->getLeaderRerolls() : 0);
    }

    /** Smí tým teď použít týmový přehoz (jednou za kolo, ř. 929-931)? Parita s C++ `canUseTeamReroll`. */
    public function canUseTeamReroll(TeamSide $side): bool
    {
        return $this->getTeamState($side)->isRerollUsedThisTurn() === false && $this->usableTeamRerolls($side) > 0;
    }

    /**
     * Spotřebuje týmový přehoz — Leader přehoz PRVNÍ, smí-li se použít (uživatel 25. 12. 2026: „leader rr se vypotřebuje
     * první pokud je možnost“ — ať nepropadne, až Leader z hřiště odejde). Parita s C++ `consumeTeamReroll`.
     */
    public function withTeamRerollConsumed(TeamSide $side): self
    {
        return $this->withTeamState($side, $this->getTeamState($side)->withRerollUsed($this->leaderOnPitch($side)));
    }

    /**
     * @return array<int, MatchPlayerDTO>
     */
    public function getPlayers(): array
    {
        return $this->players;
    }

    /** Hrac, ktery ve stavu byt MUSI -- jinak je to chyba volajiciho, ne stav hry. */
    /**
     * Hráč z parametrů akce — neexistující id je neplatný požadavek (InvalidArgumentException ⇒ API 400).
     * R37 (8.12.2026): dřív patnáctkrát `getPlayer` + `=== null` + throw v obsluhách akcí.
     */
    public function actionPlayer(int $id): MatchPlayerDTO
    {
        return $this->getPlayer($id) ?? throw new \InvalidArgumentException('Player not found');
    }

    public function requirePlayer(int $id): MatchPlayerDTO
    {
        return $this->getPlayer($id) ?? throw new \LogicException("Player {$id} is not in the game state");
    }

    public function requirePendingReroll(): PendingRerollDTO
    {
        return $this->pendingReroll ?? throw new \LogicException('No pending reroll');
    }

    public function requirePendingBlock(): PendingBlockDTO
    {
        return $this->pendingBlock ?? throw new \LogicException('No pending block');
    }

    public function getPlayer(int $id): ?MatchPlayerDTO
    {
        return $this->players[$id] ?? null;
    }

    /**
     * Drzi mic nekdo z tohoto tymu?
     *
     * ⭐ SLOUCENO 11.09.2026. Tenhle predikat existoval jako
     *   `PassResolver::ballCaughtByTeam` (spravne) a JESTE JEDNOU inline
     *   v `HandOffHandler` (pridano tyz den pri oprave PHP11). Dve kopie
     *   jednoho vzorce uz tenhle projekt kously trikrat -- naposledy
     *   `pathFailProb` v enginu (`496f5a03`). Proto jedno misto hned,
     *   ne az se rozejdou.
     *
     * ⛔ Na tomhle predikatu stoji bod 2 katalogu turnoveru
     *   (`rules_bb2016.txt` r. 371-373): mic, ktery skoncil u NASEHO hrace,
     *   kolo neukoncuje.
     */
    public function isBallHeldBy(TeamSide $side): bool
    {
        $ball = $this->getBall();
        if ($ball->isHeld() === false) {
            return false;
        }
        $carrierId = $ball->getCarrierId();
        if ($carrierId === null) {
            return false;
        }
        $carrier = $this->getPlayer($carrierId);

        return $carrier !== null && $carrier->getTeamSide() === $side;
    }

    public function getPlayerAtPosition(Position $pos): ?MatchPlayerDTO
    {
        foreach ($this->players as $player) {
            $playerPos = $player->getPosition();
            if ($playerPos !== null && $playerPos->equals($pos)) {
                return $player;
            }
        }
        return null;
    }

    /**
     * @return list<MatchPlayerDTO>
     */
    public function getTeamPlayers(TeamSide $side): array
    {
        return array_values(array_filter(
            $this->players,
            fn(MatchPlayerDTO $p) => $p->getTeamSide() === $side,
        ));
    }

    /**
     * @return list<MatchPlayerDTO>
     */
    public function getPlayersOnPitch(TeamSide $side): array
    {
        return array_values(array_filter(
            $this->players,
            fn(MatchPlayerDTO $p) => $p->getTeamSide() === $side && $p->getState()->isOnPitch(),
        ));
    }

    /**
     * Je hráč strany `$side` nejvýš `$r` polí od `$c` (jen stojící, když `$jenStojici`)? Review 9.11. (L10): dřív kopie
     * v BombThrowHandler a CoachHeuristics; C++ helpers.cpp sideHasPlayerWithin.
     */
    public function maHraceDo(TeamSide $side, Position $c, int $r, bool $jenStojici): bool
    {
        foreach ($this->getPlayersOnPitch($side) as $p) {
            $pos = $p->getPosition();
            if ($pos !== null && $pos->distanceTo($c) <= $r && ($jenStojici === false || $p->getState() === PlayerState::STANDING)) {
                return true;
            }
        }
        return false;
    }

    // --- Wither methods ---

    public function withPhase(GamePhase $phase): self
    {
        $clone = clone $this;
        $clone->phase = $phase;
        return $clone;
    }

    public function withActiveTeam(TeamSide $side): self
    {
        $clone = clone $this;
        $clone->activeTeam = $side;
        return $clone;
    }

    public function withHalf(int $half): self
    {
        $clone = clone $this;
        $clone->half = $half;
        return $clone;
    }

    public function withBall(BallState $ball): self
    {
        $clone = clone $this;
        $clone->ball = $ball;
        return $clone;
    }

    public function withPlayer(MatchPlayerDTO $player): self
    {
        $clone = clone $this;
        $clone->players[$player->getId()] = $player;
        return $clone;
    }

    public function withHomeTeam(TeamStateDTO $team): self
    {
        $clone = clone $this;
        $clone->homeTeam = $team;
        return $clone;
    }

    public function withAwayTeam(TeamStateDTO $team): self
    {
        $clone = clone $this;
        $clone->awayTeam = $team;
        return $clone;
    }

    public function withTeamState(TeamSide $side, TeamStateDTO $team): self
    {
        return $side === TeamSide::HOME
            ? $this->withHomeTeam($team)
            : $this->withAwayTeam($team);
    }

    public function getActivePlayerId(): ?int
    {
        return $this->activePlayerId;
    }

    public function withActivePlayer(?int $playerId): self
    {
        $clone = clone $this;
        if ($playerId !== $this->activePlayerId) {
            $clone->blitzDeclared = false;   // P305: ohlášený blitz patří k aktivaci, která právě skončila
        }
        $clone->activePlayerId = $playerId;
        return $clone;
    }

    /**
     * Hráč, jehož pohyb je otevřený (smí táhnout dál) — pro web. Je to aktivní hráč, který stojí, pohyb neukončil
     * (`hasMoved`) a už začal: pohnul se (dílčí krok kouče P296, přehozený úhyb / GFI / skok), nebo jednal (rána
     * v blitzu, po které smí dojít — P81). Každá koncová akce i propadlá kontrola před akcí nastaví `hasMoved`.
     */
    public function openMovePlayerId(): ?int
    {
        $hrac = $this->activePlayerId !== null ? $this->getPlayer($this->activePlayerId) : null;
        if ($hrac === null || $hrac->getState() !== PlayerState::STANDING || $hrac->hasMoved()) {
            return null;
        }

        return $hrac->hasMovedThisTurn() || $hrac->hasActed() ? $hrac->getId() : null;
    }

    public function getPendingApothecary(): ?PendingApothecaryDTO
    {
        return $this->pendingApothecary;
    }

    public function withPendingApothecary(?PendingApothecaryDTO $pending): self
    {
        $clone = clone $this;
        $clone->pendingApothecary = $pending;
        return $clone;
    }

    public function getPendingGrab(): ?PendingGrabDTO
    {
        return $this->pendingGrab;
    }

    public function withPendingGrab(?PendingGrabDTO $pending): self
    {
        $clone = clone $this;
        $clone->pendingGrab = $pending;
        return $clone;
    }

    public function getPendingStandFirm(): ?PendingStandFirmDTO
    {
        return $this->pendingStandFirm;
    }

    public function withPendingStandFirm(?PendingStandFirmDTO $pending): self
    {
        $clone = clone $this;
        $clone->pendingStandFirm = $pending;
        return $clone;
    }

    public function getPendingDivingCatch(): ?PendingDivingCatchDTO
    {
        return $this->pendingDivingCatch;
    }

    public function withPendingDivingCatch(?PendingDivingCatchDTO $pending): self
    {
        $clone = clone $this;
        $clone->pendingDivingCatch = $pending;
        return $clone;
    }

    public function getPendingBombRethrow(): ?PendingBombRethrowDTO
    {
        return $this->pendingBombRethrow;
    }

    public function withPendingBombRethrow(?PendingBombRethrowDTO $pending): self
    {
        $clone = clone $this;
        $clone->pendingBombRethrow = $pending;
        return $clone;
    }

    public function getPendingBlockDie(): ?PendingBlockDieDTO
    {
        return $this->pendingBlockDie;
    }

    public function withPendingBlockDie(?PendingBlockDieDTO $pending): self
    {
        $clone = clone $this;
        $clone->pendingBlockDie = $pending;
        return $clone;
    }

    public function getPendingReferee(): ?PendingRefereeDTO
    {
        return $this->pendingReferee;
    }

    public function withPendingReferee(?PendingRefereeDTO $pending): self
    {
        $clone = clone $this;
        $clone->pendingReferee = $pending;
        return $clone;
    }

    public function getPendingJuggernaut(): ?PendingJuggernautDTO
    {
        return $this->pendingJuggernaut;
    }

    public function withPendingJuggernaut(?PendingJuggernautDTO $pending): self
    {
        $clone = clone $this;
        $clone->pendingJuggernaut = $pending;
        return $clone;
    }

    public function getPendingWrestle(): ?PendingWrestleDTO
    {
        return $this->pendingWrestle;
    }

    public function withPendingWrestle(?PendingWrestleDTO $pending): self
    {
        $clone = clone $this;
        $clone->pendingWrestle = $pending;
        return $clone;
    }

    /**
     * Přehrání čekající otázky kouči (akce, hody, odpovědi a stav před akcí), nebo null. Review 12. 12. 2026 (M1): po
     * odpovědi rozhoduje o ukazatelích kol původní akce a stav před ní, ne snímek otázky.
     */
    public function cekajiciPrehrani(): ?ReplayContext
    {
        return ($this->pendingDivingCatch ?? $this->pendingBombRethrow ?? $this->pendingReferee ?? $this->pendingBlockDie
            ?? $this->pendingJuggernaut ?? $this->pendingPilingOn ?? $this->pendingWrestle ?? $this->pendingSideStep
            ?? $this->pendingVolba ?? $this->pendingReroll)?->getReplay();
    }

    public function getPendingVolba(): ?PendingVolbaDTO
    {
        return $this->pendingVolba;
    }

    public function withPendingVolba(?PendingVolbaDTO $pending): self
    {
        $clone = clone $this;
        $clone->pendingVolba = $pending;
        return $clone;
    }

    public function isTurnoverPoAkci(): bool
    {
        return $this->turnoverPoAkci;
    }

    public function withTurnoverPoAkci(bool $turnover): self
    {
        $clone = clone $this;
        $clone->turnoverPoAkci = $turnover;
        return $clone;
    }

    public function getUvodniKopajici(): ?TeamSide
    {
        return $this->uvodniKopajici;
    }

    public function withUvodniKopajici(TeamSide $kopajici): self
    {
        $clone = clone $this;
        $clone->uvodniKopajici = $kopajici;
        return $clone;
    }

    public function getKickoffLanding(): ?Position
    {
        return $this->kickoffLanding;
    }

    public function withKickoffLanding(?Position $landing): self
    {
        $clone = clone $this;
        $clone->kickoffLanding = $landing;
        return $clone;
    }

    public function getPendingSideStep(): ?PendingSideStepDTO
    {
        return $this->pendingSideStep;
    }

    public function withPendingSideStep(?PendingSideStepDTO $pending): self
    {
        $clone = clone $this;
        $clone->pendingSideStep = $pending;
        return $clone;
    }

    public function getPendingPilingOn(): ?PendingPilingOnDTO
    {
        return $this->pendingPilingOn;
    }

    public function withPendingPilingOn(?PendingPilingOnDTO $pending): self
    {
        $clone = clone $this;
        $clone->pendingPilingOn = $pending;
        return $clone;
    }

    /**
     * Čeká otázka, po jejíž odpovědi se přerušená akce přehraje (Diving Catch, kam hodit bombu, rozhodčí u faulu,
     * kostka bloku obránce-člověka v tahu AI — P308, Juggernaut — P309), přehoz hodu (P292), nebo rozhodčí na konci
     * drive (P291)? Žádná jiná akce ani tah AI do odpovědi.
     */
    public function hasPendingReplayQuestion(): bool
    {
        return $this->pendingDivingCatch !== null || $this->pendingBombRethrow !== null || $this->pendingReferee !== null
            || $this->pendingBlockDie !== null
            || $this->pendingJuggernaut !== null   // P309
            || $this->pendingPilingOn !== null     // P310
            || $this->pendingWrestle !== null || $this->pendingSideStep !== null   // P312
            || $this->pendingVolba !== null   // 12.12.2026: volba z nabídky (Kick-Off Return, Pass Block, Ball & Chain)
            || $this->pendingReroll !== null;   // P292/P294: přehoz hodu (i v tahu soupeře), vždy přehráním
    }

    public function getDeclaredBlitzerId(): ?int
    {
        return $this->blitzDeclared ? $this->activePlayerId : null;
    }

    /** Ohlášení blitzu otevře aktivaci toho hráče (P305); null = blitz se dohrál (rána padla). */
    public function withDeclaredBlitzer(?int $playerId): self
    {
        $clone = $playerId === null ? clone $this : $this->withActivePlayer($playerId);
        $clone->blitzDeclared = $playerId !== null;
        return $clone;
    }

    public function withKickingTeam(?TeamSide $kickingTeam): self
    {
        $clone = clone $this;
        $clone->kickingTeam = $kickingTeam;
        return $clone;
    }

    public function withAiTeam(?TeamSide $aiTeam): self
    {
        $clone = clone $this;
        $clone->aiTeam = $aiTeam;
        return $clone;
    }

    public function withWeather(Weather $weather): self
    {
        $clone = clone $this;
        $clone->weather = $weather;
        return $clone;
    }

    public function withPendingBlock(?PendingBlockDTO $pendingBlock): self
    {
        $clone = clone $this;
        $clone->pendingBlock = $pendingBlock;
        return $clone;
    }

    public function withPendingReroll(?PendingRerollDTO $pendingReroll): self
    {
        $clone = clone $this;
        $clone->pendingReroll = $pendingReroll;
        return $clone;
    }

    /**
     * Reset all players' hasMoved/hasActed for a new turn.
     */
    public function resetPlayersForNewTurn(TeamSide $side): self
    {
        $clone = clone $this;
        $clone->activePlayerId = null;              // P301: aktivace (i ohlášený blitz) končí s kolem
        $clone->blitzDeclared = false;
        foreach ($clone->players as $id => $player) {
            // ⛔ OPRAVA 18.09.2026: `rules_bb2016.txt` r. 8381 -- Pro "once per
            //   turn" plati pro KAZDE kolo, i souperovo (Pro jde pouzit i mimo
            //   vlastni kolo, napr. pri chytani). Nuloval se jen tym na tahu, takze
            //   Pro pouzity ve vlastnim kole blokoval hrace i cele nasledujici
            //   souperovo kolo.
            if ($player->getTeamSide() !== $side) {
                $clone->players[$id] = $player->withProUsedThisTurn(false);
                continue;
            }
            // ⛔⛔ OPRAVA 11.09.2026 (PHP15b + PHP15d): tenhle reset
            //   MAZAL DVA STAVY, ktere pravidla nechavaji pretrvat.
            //   (1) `lostTacklezones` z BoneHead / Really Stupid --
            //       r. 7985-7986: „until he manages to roll a 2 or better
            //       at the start of a future Action **or the drive ends**".
            //       Otupení tedy vydrzelo presne jedno kolo a zmizelo samo.
            //       ⇒ Drzi se v `bigGuyStupefied` a odtud se kazde kolo
            //       ZNOVU NASAZUJE (tataz konstrukce jako C++
            //       `game_state.cpp:71-72`).
            //   (2) `movementRemaining` u ZAKORENENEHO hrace -- r. 8575:
            //       „his MA is considered 0 until a drive ends". Bez teto
            //       vyjimky by se Treeman po jednom kole zase rozesel.
            //       ⛔ Tuhle druhou vadu jsem si sem PRIVEDL SAM dnesni
            //       opravou Take Root; nasla ji az kontrola tohohle mista.
            $clone->players[$id] = $player
                ->withHasMoved(false)
                ->withMovedThisTurn(false)
                ->withHasActed(false)
                ->withMovementRemaining(
                    $player->isRooted() ? 0 : $player->getStats()->getMovement(),
                )
                ->withLostTacklezones($player->isBigGuyStupefied())
                ->withProUsedThisTurn(false)
                ->withSureFeetUsedThisTurn(false)
                ->withLeapUsedThisTurn(false)   // P277: Leap 1× za kolo (ř. 8277)
                // ⭐ 21.09.2026: r. 960-962 -- Dodge je "once per turn", tedy
                //   za VLASTNI kolo (uhyba se jen ve svem kole).
                ->withDodgeUsedThisTurn(false)
                // ⭐ 21.09.2026: r. 7991 -- Break Tackle "may only be used once per turn"
                ->withBreakTackleUsedThisTurn(false)
                // OPRAVENO 08.10.2026 (audit parity, nález 1) -- tady se omráčený rovnou
                //   otáčel na PRONE, tedy na ZAČÁTKU kola svého týmu: hned v něm vstal a hrál
                //   a omráčení se nelišilo od sražení. Pravidla ř. 703-707: "turned face up
                //   at the END of their team's next turn". Otáčí `turnStunnedFaceUp()` na
                //   konci kola; tady se jen maže příznak, aby hráč omráčený v soupeřově kole
                //   (nebo v dřívějším vlastním) na konci tohohle kola vstal.
                ->withStunnedThisTurn(false);
        }
        return $clone;
    }

    /**
     * Konec kola týmu `$side`: jeho omráčení hráči se otáčejí lícem nahoru (`rules_bb2016.txt`
     * ř. 703-707: "All face-down players are turned face up at the end of their team's next
     * turn, even if a turnover takes place. Note that a player may not turn face up on the
     * turn they are Stunned."). Vzor: C++ `turn_handler.cpp:22-26`.
     */
    public function turnStunnedFaceUp(TeamSide $side): self
    {
        $clone = clone $this;
        foreach ($clone->players as $id => $player) {
            if ($player->getTeamSide() === $side
                && $player->getState() === PlayerState::STUNNED
                && $player->isStunnedThisTurn() === false) {
                $clone->players[$id] = $player->withState(PlayerState::PRONE);
            }
        }

        return $clone;
    }

    /**
     * P306 E1 (18.11.2026): stav pro klienta — bez `replay` u čekajících otázek. Přehrání (stav před akcí, padlé hody,
     * odpovědi) potřebuje jen server a drží ho uložený stav (`toArray`); klient z něj nic nečte a s `base` šel celý
     * stav hry podruhé.
     *
     * @return array<string, mixed>
     */
    public function toClientArray(): array
    {
        return $this->toArray(sPrehranim: false);   // review P306: bez serializace `replay` (a v něm celého stavu)
    }

    /**
     * Klient navíc dostane `leaderRerollUsable` (Leader na hřišti, ř. 8264-8266), aby ukázal Leader přehoz jako nepoužitelný.
     * Je odvozený, do uloženého stavu nejde (`fromArray` ho nečte).
     * @return array<string, mixed>
     */
    private function tymProZapis(TeamSide $side, bool $sPrehranim): array
    {
        $tym = $this->getTeamState($side)->toArray();
        if ($sPrehranim === false) {
            $tym['leaderRerollUsable'] = $this->leaderOnPitch($side);
        }
        return $tym;
    }

    /**
     * @param bool $sPrehranim false = stav pro klienta (`toClientArray`)
     * @return array<string, mixed>
     */
    public function toArray(bool $sPrehranim = true): array
    {
        $playersArray = [];
        foreach ($this->players as $player) {
            $playersArray[] = $player->toArray();
        }

        return [
            'matchId' => $this->matchId,
            'half' => $this->half,
            'phase' => $this->phase->value,
            'activeTeam' => $this->activeTeam->value,
            'homeTeam' => $this->tymProZapis(TeamSide::HOME, $sPrehranim),
            'awayTeam' => $this->tymProZapis(TeamSide::AWAY, $sPrehranim),
            'players' => $playersArray,
            'ball' => $this->ball->toArray(),
            'kickingTeam' => $this->kickingTeam?->value,
            'aiTeam' => $this->aiTeam?->value,
            'weather' => $this->weather->value,
            'pendingBlock' => $this->pendingBlock?->toArray(),
            'pendingReroll' => $this->pendingReroll?->toArray($sPrehranim),
            'activePlayerId' => $this->activePlayerId,
            'openMovePlayerId' => $this->openMovePlayerId(),   // jen pro web (odvozené, `fromArray` ho nečte)
            'declaredBlitzerId' => $this->getDeclaredBlitzerId(),
            'pendingApothecary' => $this->pendingApothecary?->toArray(),
            'pendingGrab' => $this->pendingGrab?->toArray(),
            'pendingStandFirm' => $this->pendingStandFirm?->toArray(),
            'pendingDivingCatch' => $this->pendingDivingCatch?->toArray($sPrehranim),
            'pendingBombRethrow' => $this->pendingBombRethrow?->toArray($sPrehranim),
            'pendingReferee' => $this->pendingReferee?->toArray($sPrehranim),
            'pendingBlockDie' => $this->pendingBlockDie?->toArray($sPrehranim),
            'pendingJuggernaut' => $this->pendingJuggernaut?->toArray($sPrehranim),
            'pendingPilingOn' => $this->pendingPilingOn?->toArray($sPrehranim),
            'pendingWrestle' => $this->pendingWrestle?->toArray($sPrehranim),
            'pendingSideStep' => $this->pendingSideStep?->toArray($sPrehranim),
            'kickoffLanding' => $this->kickoffLanding?->toArray(),
            'pendingVolba' => $this->pendingVolba?->toArray($sPrehranim),
            'turnoverPoAkci' => $this->turnoverPoAkci,
            'uvodniKopajici' => $this->uvodniKopajici?->value,
        ];
    }

    /**
     * @param array<string, mixed> $data
     */
    public static function fromArray(array $data): self
    {
        $players = [];
        foreach (Raw::arr($data, 'players') as $playerData) {
            $player = MatchPlayerDTO::fromArray(Raw::toMap($playerData, 'players[]'));
            $players[$player->getId()] = $player;
        }

        return new self(
            matchId: Raw::int($data, 'matchId'),
            half: Raw::int($data, 'half'),
            phase: GamePhase::from(Raw::string($data, 'phase')),
            activeTeam: TeamSide::from(Raw::string($data, 'activeTeam')),
            homeTeam: TeamStateDTO::fromArray(Raw::map($data, 'homeTeam')),
            awayTeam: TeamStateDTO::fromArray(Raw::map($data, 'awayTeam')),
            players: $players,
            ball: BallState::fromArray(Raw::map($data, 'ball')),
            kickingTeam: isset($data['kickingTeam']) ? TeamSide::from(Raw::string($data, 'kickingTeam')) : null,
            aiTeam: isset($data['aiTeam']) ? TeamSide::from(Raw::string($data, 'aiTeam')) : null,
            weather: Weather::from(Raw::stringOr($data, 'weather', 'nice')),
            pendingBlock: isset($data['pendingBlock']) ? PendingBlockDTO::fromArray(Raw::map($data, 'pendingBlock')) : null,
            pendingReroll: isset($data['pendingReroll']) ? PendingRerollDTO::fromArray(Raw::map($data, 'pendingReroll')) : null,
            activePlayerId: Raw::nullableInt($data, 'activePlayerId'),
            blitzDeclared: isset($data['declaredBlitzerId'], $data['activePlayerId']) && Raw::int($data, 'declaredBlitzerId') === Raw::int($data, 'activePlayerId'),
            pendingApothecary: isset($data['pendingApothecary']) ? PendingApothecaryDTO::fromArray(Raw::map($data, 'pendingApothecary')) : null,
            pendingGrab: isset($data['pendingGrab']) ? PendingGrabDTO::fromArray(Raw::map($data, 'pendingGrab')) : null,
            pendingStandFirm: isset($data['pendingStandFirm']) ? PendingStandFirmDTO::fromArray(Raw::map($data, 'pendingStandFirm')) : null,
            pendingDivingCatch: isset($data['pendingDivingCatch']) ? PendingDivingCatchDTO::fromArray(Raw::map($data, 'pendingDivingCatch')) : null,
            pendingBombRethrow: isset($data['pendingBombRethrow']) ? PendingBombRethrowDTO::fromArray(Raw::map($data, 'pendingBombRethrow')) : null,
            pendingReferee: isset($data['pendingReferee']) ? PendingRefereeDTO::fromArray(Raw::map($data, 'pendingReferee')) : null,
            pendingBlockDie: isset($data['pendingBlockDie']) ? PendingBlockDieDTO::fromArray(Raw::map($data, 'pendingBlockDie')) : null,
            pendingJuggernaut: isset($data['pendingJuggernaut']) ? PendingJuggernautDTO::fromArray(Raw::map($data, 'pendingJuggernaut')) : null,
            pendingPilingOn: isset($data['pendingPilingOn']) ? PendingPilingOnDTO::fromArray(Raw::map($data, 'pendingPilingOn')) : null,
            pendingWrestle: isset($data['pendingWrestle']) ? PendingWrestleDTO::fromArray(Raw::map($data, 'pendingWrestle')) : null,
            pendingSideStep: isset($data['pendingSideStep']) ? PendingSideStepDTO::fromArray(Raw::map($data, 'pendingSideStep')) : null,
            kickoffLanding: isset($data['kickoffLanding'])
                ? new Position(Raw::int(Raw::map($data, 'kickoffLanding'), 'x'), Raw::int(Raw::map($data, 'kickoffLanding'), 'y'))
                : null,
            pendingVolba: isset($data['pendingVolba']) ? PendingVolbaDTO::fromArray(Raw::map($data, 'pendingVolba')) : null,
            turnoverPoAkci: ($data['turnoverPoAkci'] ?? false) === true,
            uvodniKopajici: isset($data['uvodniKopajici']) ? TeamSide::from(Raw::string($data, 'uvodniKopajici')) : null,
        );
    }
}
