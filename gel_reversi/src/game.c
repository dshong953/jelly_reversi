#include "game.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

static const int DR[8] = { -1, -1, 0, 1, 1, 1, 0, -1 };
static const int DC[8] = { 0, 1, 1, 1, 0, -1, -1, -1 };

static const float FLIP_DUR = 0.22f;
static const float FLIP_STAGGER = 0.07f;
static const float TURN_HOLD = 0.45f;
static const float POPUP_DUR = 0.9f;
static const float COMBAT_GAP = 0.55f;
static const float COMBAT_ATK_DUR = 0.42f;
static const float COMBAT_HIT_DUR = 0.50f;
static const float COMBAT_DEATH_DUR = 0.58f;
static const float SUMMON_FLY_DUR = 0.48f;
static const float SUMMON_FLY_STAGGER = 0.05f;
static const int LAYOUT_SOFT_CAP = 4; /* beyond this, allow tighter / overlap */

static void BeginSummonFly(Game *g);
static int UpdateSummonFly(Game *g);
static void DrawSummonFlies(const Game *g);
static void UnitDisplayPos(int side_idx, int order, int count, int *out_x, int *out_y);
static void LayoutByLevelCenterOut(const int *levels, const int *seqs, int n, int *out_slot);

/* Level 1..6 (index 0 unused) */
static const int UNIT_HP[UNIT_LV_MAX + 1]  = { 0, 24, 42, 66, 96, 132, 180 };
static const int UNIT_ATK[UNIT_LV_MAX + 1] = { 0,  2,  4,  6,  8,  11,  14 };

static const Color COL_BG        = { 18, 32, 24, 255 };
static const Color COL_TOPBAR    = { 28, 48, 36, 255 };
static const Color COL_TOOLBAR   = { 34, 56, 42, 255 };
static const Color COL_ACCENT    = { 255, 220, 70, 255 };
static const Color COL_WOOD      = { 74, 48, 28, 255 };
static const Color COL_WOOD_DK   = { 48, 30, 16, 255 };
static const Color COL_BOARD     = { 36, 92, 58, 255 };
static const Color COL_CELL_A    = { 42, 110, 68, 255 };
static const Color COL_CELL_B    = { 38, 100, 62, 255 };
static const Color COL_TEAM_P    = { 72, 180, 168, 255 };
static const Color COL_TEAM_P_HI = { 160, 229, 219, 255 };
static const Color COL_TEAM_P_SH = { 51, 134, 127, 255 };
static const Color COL_TEAM_E    = { 244, 114, 182, 255 };
static const Color COL_TEAM_E_HI = { 255, 200, 230, 255 };
static const Color COL_TEAM_E_SH = { 170, 50, 110, 255 };
static const Color COL_LEAF      = { 90, 180, 90, 255 };
static const Color COL_LEAF_DK   = { 40, 100, 50, 255 };

static int InBoard(int r, int c)
{
    return r >= 0 && r < BOARD_N && c >= 0 && c < BOARD_N;
}

static Cell Opponent(Cell side)
{
    return side == CELL_PLAYER ? CELL_ENEMY : CELL_PLAYER;
}

static int CountFlipsDir(const Cell board[BOARD_N][BOARD_N], int r, int c, int dir, Cell side)
{
    Cell opp = Opponent(side);
    int nr = r + DR[dir];
    int nc = c + DC[dir];
    int count = 0;
    if (!InBoard(nr, nc) || board[nr][nc] != opp) return 0;
    while (InBoard(nr, nc) && board[nr][nc] == opp) {
        count++;
        nr += DR[dir];
        nc += DC[dir];
    }
    if (!InBoard(nr, nc) || board[nr][nc] != side) return 0;
    return count;
}

static int IsLegalMove(const Cell board[BOARD_N][BOARD_N], int r, int c, Cell side)
{
    int d;
    if (!InBoard(r, c) || board[r][c] != CELL_EMPTY) return 0;
    for (d = 0; d < 8; d++) {
        if (CountFlipsDir(board, r, c, d, side) > 0) return 1;
    }
    return 0;
}

static void RecomputeLegal(Game *g)
{
    int r, c;
    for (r = 0; r < BOARD_N; r++)
        for (c = 0; c < BOARD_N; c++)
            g->legal[r][c] = IsLegalMove(g->board, r, c, g->current);
}

static int HasAnyLegal(const Game *g, Cell side)
{
    int r, c;
    for (r = 0; r < BOARD_N; r++)
        for (c = 0; c < BOARD_N; c++)
            if (IsLegalMove(g->board, r, c, side)) return 1;
    return 0;
}

static void CountStones(Game *g)
{
    int r, c;
    g->player_stones = 0;
    g->enemy_stones = 0;
    for (r = 0; r < BOARD_N; r++) {
        for (c = 0; c < BOARD_N; c++) {
            if (g->board[r][c] == CELL_PLAYER) g->player_stones++;
            else if (g->board[r][c] == CELL_ENEMY) g->enemy_stones++;
        }
    }
}

static int SideIndex(Cell side)
{
    return side == CELL_PLAYER ? 0 : 1;
}

static void CountUnits(Game *g)
{
    int lane;
    g->player_units = 0;
    g->enemy_units = 0;
    for (lane = 0; lane < LANE_N; lane++) {
        if (g->lanes[0][lane].alive) g->player_units++;
        if (g->lanes[1][lane].alive) g->enemy_units++;
    }
}

static void ClearLanes(Game *g)
{
    memset(g->lanes, 0, sizeof(g->lanes));
    g->spawn_counter = 0;
    g->player_units = 0;
    g->enemy_units = 0;
    memset(g->pending_lv, 0, sizeof(g->pending_lv));
    g->do_summon = 0;
    g->residual_combat = 0;
    g->combat_timer = 0;
    g->combat_phase = COMBAT_IDLE;
    g->combat_next = COMBAT_NEXT_NONE;
    g->combat_anim_t = 0;
    g->combat_queue_n = 0;
    g->combat_queue_i = 0;
    g->combat_atk_side = g->combat_atk_lane = -1;
    g->combat_tgt_side = g->combat_tgt_lane = -1;
    g->combat_strike_dmg = 0;
    g->combat_tgt_hp_before = 0;
}

static void SetUnitStats(Unit *u, int level)
{
    if (level < 1) level = 1;
    if (level > UNIT_LV_MAX) level = UNIT_LV_MAX;
    u->level = level;
    u->max_hp = UNIT_HP[level];
    u->atk = UNIT_ATK[level];
}

static void SummonOrMerge(Game *g, Cell side, int lane, int level)
{
    Unit *u;
    int si = SideIndex(side);
    if (level < 1) return;
    if (level > UNIT_LV_MAX) level = UNIT_LV_MAX;
    u = &g->lanes[si][lane];
    if (u->alive) {
        /* Already Lv6: absorb incoming as HP; overflow raises max_hp. */
        if (u->level >= UNIT_LV_MAX) {
            int heal = UNIT_HP[level];
            u->hp += heal;
            if (u->hp > u->max_hp)
                u->max_hp = u->hp;
            return;
        }
        {
            int damage = u->max_hp - u->hp;
            int new_lv = u->level + level;
            if (new_lv > UNIT_LV_MAX) new_lv = UNIT_LV_MAX;
            SetUnitStats(u, new_lv);
            u->hp = u->max_hp - damage;
            if (u->hp < 1) u->hp = 1;
        }
    } else {
        memset(u, 0, sizeof(*u));
        u->alive = 1;
        SetUnitStats(u, level);
        u->hp = u->max_hp;
        u->spawn_seq = g->spawn_counter++;
    }
}

static void ApplySummon(Game *g, Cell side)
{
    int d;
    for (d = 0; d < LANE_N; d++) {
        if (g->pending_lv[d] > 0)
            SummonOrMerge(g, side, d, g->pending_lv[d]);
    }
    memset(g->pending_lv, 0, sizeof(g->pending_lv));
    CountUnits(g);
}

/* Returns 1 if match ended (result set). */
static int TryEndByWipeout(Game *g)
{
    CountUnits(g);
    if (g->player_units > 0 && g->enemy_units == 0) {
        g->result = RESULT_WIN;
        g->scene = SCENE_RESULT;
        g->residual_combat = 0;
        g->animating = 0;
        return 1;
    }
    if (g->enemy_units > 0 && g->player_units == 0) {
        g->result = RESULT_LOSE;
        g->scene = SCENE_RESULT;
        g->residual_combat = 0;
        g->animating = 0;
        return 1;
    }
    if (g->player_units == 0 && g->enemy_units == 0) {
        g->result = RESULT_DRAW;
        g->scene = SCENE_RESULT;
        g->residual_combat = 0;
        g->animating = 0;
        return 1;
    }
    return 0;
}

static Unit *PickTarget(Game *g, Cell attacker_side)
{
    int si = SideIndex(Opponent(attacker_side));
    Unit *best = NULL;
    int lane;
    for (lane = 0; lane < LANE_N; lane++) {
        Unit *u = &g->lanes[si][lane];
        if (!u->alive || u->hp <= 0) continue;
        /* Lowest current HP first; tie → earlier spawn */
        if (!best || u->hp < best->hp ||
            (u->hp == best->hp && u->spawn_seq < best->spawn_seq))
            best = u;
    }
    return best;
}

static int AdvanceTurnAfterCombat(Game *g);
static void StartCombatRound(Game *g, CombatNext next);
static int BeginNextStrike(Game *g);

static void AppendSideAttackers(Game *g, Cell side)
{
    int si = SideIndex(side);
    int lanes[LANE_N];
    int n = 0;
    int i, j, lane;

    for (lane = 0; lane < LANE_N; lane++) {
        if (g->lanes[si][lane].alive)
            lanes[n++] = lane;
    }
    for (i = 1; i < n; i++) {
        int key = lanes[i];
        int key_seq = g->lanes[si][key].spawn_seq;
        j = i - 1;
        while (j >= 0 && g->lanes[si][lanes[j]].spawn_seq > key_seq) {
            lanes[j + 1] = lanes[j];
            j--;
        }
        lanes[j + 1] = key;
    }
    for (i = 0; i < n; i++) {
        g->combat_queue_side[g->combat_queue_n] = si;
        g->combat_queue_lane[g->combat_queue_n] = lanes[i];
        g->combat_queue_n++;
    }
}

static void CullDeadUnit(Game *g, int side, int lane)
{
    Unit *u = &g->lanes[side][lane];
    if (u->alive && u->hp <= 0)
        memset(u, 0, sizeof(*u));
}

static int CombatWipeoutCheck(Game *g)
{
    CountUnits(g);
    if (g->board_over || g->residual_combat ||
        (g->combat_p_before > 0 && g->combat_e_before > 0))
        return TryEndByWipeout(g);
    return 0;
}

static void FinishCombatRound(Game *g)
{
    CombatNext next = g->combat_next;

    g->combat_phase = COMBAT_IDLE;
    g->combat_next = COMBAT_NEXT_NONE;
    g->combat_anim_t = 0;
    g->combat_queue_n = 0;
    g->combat_queue_i = 0;
    g->combat_atk_side = g->combat_atk_lane = -1;
    g->combat_tgt_side = g->combat_tgt_lane = -1;

    if (CombatWipeoutCheck(g)) return;

    if (next == COMBAT_NEXT_ADVANCE)
        AdvanceTurnAfterCombat(g);
    else if (next == COMBAT_NEXT_RESIDUAL) {
        /* Alternate attacking team each residual round */
        g->mover_side = Opponent(g->mover_side);
        g->combat_timer = COMBAT_GAP;
    }
}

/* Returns 1 if a strike started, 0 if round finished. */
static int BeginNextStrike(Game *g)
{
    while (g->combat_queue_i < g->combat_queue_n) {
        int si = g->combat_queue_side[g->combat_queue_i];
        int lane = g->combat_queue_lane[g->combat_queue_i];
        Cell side = (si == 0) ? CELL_PLAYER : CELL_ENEMY;
        Unit *atk;
        Unit *tgt;
        int tsi, tl;

        g->combat_queue_i++;
        atk = &g->lanes[si][lane];
        if (!atk->alive || atk->hp <= 0) continue;

        tgt = PickTarget(g, side);
        if (!tgt) continue;

        tsi = SideIndex(Opponent(side));
        tl = (int)(tgt - &g->lanes[tsi][0]);
        if (tl < 0 || tl >= LANE_N) continue;

        g->combat_atk_side = si;
        g->combat_atk_lane = lane;
        g->combat_tgt_side = tsi;
        g->combat_tgt_lane = tl;
        g->combat_strike_dmg = atk->atk;
        g->combat_tgt_hp_before = tgt->hp;
        g->combat_anim_t = 0;
        g->combat_phase = COMBAT_ATTACK;
        return 1;
    }

    FinishCombatRound(g);
    return 0;
}

static void StartCombatRound(Game *g, CombatNext next)
{
    CountUnits(g);
    g->combat_p_before = g->player_units;
    g->combat_e_before = g->enemy_units;
    g->combat_next = next;
    g->combat_anim_t = 0;
    g->combat_queue_n = 0;
    g->combat_queue_i = 0;
    g->combat_atk_side = g->combat_atk_lane = -1;
    g->combat_tgt_side = g->combat_tgt_lane = -1;

    /* Only the turn team (mover_side) attacks this round, by spawn order */
    AppendSideAttackers(g, g->mover_side);

    if (g->combat_queue_n == 0) {
        g->combat_phase = COMBAT_IDLE;
        if (CombatWipeoutCheck(g)) return;
        if (next == COMBAT_NEXT_ADVANCE)
            AdvanceTurnAfterCombat(g);
        else if (next == COMBAT_NEXT_RESIDUAL) {
            g->mover_side = Opponent(g->mover_side);
            g->combat_timer = COMBAT_GAP;
        }
        return;
    }

    BeginNextStrike(g);
}

static void UpdateCombatAnim(Game *g)
{
    float dt = GetFrameTime();
    if (g->combat_phase == COMBAT_IDLE) return;

    g->combat_anim_t += dt;

    if (g->combat_phase == COMBAT_ATTACK) {
        if (g->combat_anim_t >= COMBAT_ATK_DUR) {
            Unit *tgt = &g->lanes[g->combat_tgt_side][g->combat_tgt_lane];
            if (tgt->alive)
                tgt->hp -= g->combat_strike_dmg;
            g->combat_phase = COMBAT_HIT;
            g->combat_anim_t = 0;
        }
        return;
    }

    if (g->combat_phase == COMBAT_HIT) {
        if (g->combat_anim_t >= COMBAT_HIT_DUR) {
            Unit *tgt = &g->lanes[g->combat_tgt_side][g->combat_tgt_lane];
            if (tgt->alive && tgt->hp <= 0) {
                g->combat_phase = COMBAT_DEATH;
                g->combat_anim_t = 0;
            } else {
                BeginNextStrike(g);
            }
        }
        return;
    }

    if (g->combat_phase == COMBAT_DEATH) {
        if (g->combat_anim_t >= COMBAT_DEATH_DUR) {
            CullDeadUnit(g, g->combat_tgt_side, g->combat_tgt_lane);
            if (CombatWipeoutCheck(g)) {
                g->combat_phase = COMBAT_IDLE;
                g->combat_next = COMBAT_NEXT_NONE;
                return;
            }
            BeginNextStrike(g);
        }
    }
}

static void BeginResidualCombat(Game *g)
{
    g->board_over = 1;
    g->animating = 0;
    CountUnits(g);
    if (TryEndByWipeout(g)) return;
    g->residual_combat = 1;
    g->combat_timer = COMBAT_GAP;
    memset(g->legal, 0, sizeof(g->legal));
}

/* After mover combat: switch turn; auto-pass runs one combat then switches again. */
static int AdvanceTurnAfterCombat(Game *g)
{
    if (g->scene != SCENE_GAME) return 1;

    g->current = Opponent(g->mover_side);

    if (!HasAnyLegal(g, g->current)) {
        if (!HasAnyLegal(g, Opponent(g->current))) {
            BeginResidualCombat(g);
            return g->scene != SCENE_GAME;
        }
        /* Only this side has no moves: pass = combat without summon */
        g->mover_side = g->current;
        StartCombatRound(g, COMBAT_NEXT_ADVANCE);
        return 1;
    }

    RecomputeLegal(g);
    CountStones(g);
    return 0;
}

static void ResolveMoveOrPass(Game *g, int with_summon)
{
    if (with_summon)
        ApplySummon(g, g->mover_side);
    else
        memset(g->pending_lv, 0, sizeof(g->pending_lv));

    g->do_summon = 0;
    StartCombatRound(g, COMBAT_NEXT_ADVANCE);
}

static void ClearAnim(Game *g)
{
    g->animating = 0;
    g->flip_count = 0;
    g->hold_timer = 0;
    g->pending_resolve = 0;
    g->summon_flying = 0;
    g->summon_fly_n = 0;
}

static void BeginFlipSequence(Game *g, int r, int c, Cell side)
{
    int d;
    float delay = 0.05f;

    ClearAnim(g);
    g->mover_side = side;
    g->last_move_r = r;
    g->last_move_c = c;
    g->board[r][c] = side;
    g->last_flip_total = 0;
    memset(g->pending_lv, 0, sizeof(g->pending_lv));
    g->do_summon = 1;

    for (d = 0; d < 8; d++) {
        int flips = CountFlipsDir(g->board, r, c, d, side);
        int nr = r + DR[d];
        int nc = c + DC[d];
        int k;
        if (flips <= 0) continue;
        g->pending_lv[d] = flips > UNIT_LV_MAX ? UNIT_LV_MAX : flips;
        for (k = 0; k < flips; k++) {
            if (g->flip_count >= MAX_FLIPS) break;
            g->flips[g->flip_count].r = nr;
            g->flips[g->flip_count].c = nc;
            g->flips[g->flip_count].from = Opponent(side);
            g->flips[g->flip_count].to = side;
            g->flips[g->flip_count].delay = delay;
            g->flips[g->flip_count].t = 0;
            g->flips[g->flip_count].applied = 0;
            g->flip_count++;
            g->last_flip_total++;
            delay += FLIP_STAGGER;
            nr += DR[d];
            nc += DC[d];
        }
    }

    g->animating = 1;
    g->popup_timer = POPUP_DUR;
    g->hold_timer = 0;
    g->pending_resolve = 0;
    CountStones(g); /* placed stone counted; flips not yet on board color until mid-anim */
}

static void ResolveAfterAnim(Game *g)
{
    g->pending_resolve = 0;
    g->animating = 0;
    g->summon_flying = 0;
    ResolveMoveOrPass(g, g->do_summon);
}

static void UpdateFlipAnim(Game *g)
{
    float dt = GetFrameTime();
    int i, all_done = 1;

    if (g->popup_timer > 0) g->popup_timer -= dt;

    if (!g->pending_resolve) {
        for (i = 0; i < g->flip_count; i++) {
            FlipAnim *f = &g->flips[i];
            if (f->delay > 0) {
                f->delay -= dt;
                all_done = 0;
                continue;
            }
            if (f->t < 1.0f) {
                f->t += dt / FLIP_DUR;
                if (f->t > 1.0f) f->t = 1.0f;
                all_done = 0;
            }
            if (!f->applied && f->t >= 0.5f) {
                g->board[f->r][f->c] = f->to;
                f->applied = 1;
                CountStones(g);
            }
        }
        if (all_done) {
            g->pending_resolve = 1;
            BeginSummonFly(g);
            if (g->summon_flying)
                g->hold_timer = 0;
            else
                g->hold_timer = TURN_HOLD;
        }
        return;
    }

    if (g->summon_flying) {
        if (UpdateSummonFly(g))
            return;
        g->summon_flying = 0;
        g->hold_timer = 0.12f;
        return;
    }

    g->hold_timer -= dt;
    if (g->hold_timer <= 0) ResolveAfterAnim(g);
}

static void PlaceStone(Game *g, int r, int c)
{
    Cell side = g->current;
    if (g->animating || g->residual_combat || g->combat_phase != COMBAT_IDLE) return;
    if (!IsLegalMove(g->board, r, c, side)) return;
    BeginFlipSequence(g, r, c, side);
    /* clear legal highlights while animating */
    memset(g->legal, 0, sizeof(g->legal));
}

/* Classic Othello square weights: corners high, X/C squares low. */
static const int POS_WEIGHT[BOARD_N][BOARD_N] = {
    { 120, -20,  20,   5,   5,  20, -20, 120 },
    { -20, -40,  -5,  -5,  -5,  -5, -40, -20 },
    {  20,  -5,  15,   3,   3,  15,  -5,  20 },
    {   5,  -5,   3,   3,   3,   3,  -5,   5 },
    {   5,  -5,   3,   3,   3,   3,  -5,   5 },
    {  20,  -5,  15,   3,   3,  15,  -5,  20 },
    { -20, -40,  -5,  -5,  -5,  -5, -40, -20 },
    { 120, -20,  20,   5,   5,  20, -20, 120 }
};

#define AI_SEARCH_DEPTH 4
#define AI_SCORE_INF 1000000

static void ApplyMoveOnBoard(Cell board[BOARD_N][BOARD_N], int r, int c, Cell side)
{
    int d;
    board[r][c] = side;
    for (d = 0; d < 8; d++) {
        int flips = CountFlipsDir(board, r, c, d, side);
        int nr = r + DR[d];
        int nc = c + DC[d];
        int k;
        for (k = 0; k < flips; k++) {
            board[nr][nc] = side;
            nr += DR[d];
            nc += DC[d];
        }
    }
}

/* Positive = good for AI (CELL_ENEMY). */
static int EvaluateBoard(const Cell board[BOARD_N][BOARD_N])
{
    int r, c;
    int pos = 0;
    int empty = 0;
    int my_stones = 0;
    int opp_stones = 0;
    int my_mob = 0;
    int opp_mob = 0;
    int score;

    for (r = 0; r < BOARD_N; r++) {
        for (c = 0; c < BOARD_N; c++) {
            if (board[r][c] == CELL_ENEMY) {
                pos += POS_WEIGHT[r][c];
                my_stones++;
            } else if (board[r][c] == CELL_PLAYER) {
                pos -= POS_WEIGHT[r][c];
                opp_stones++;
            } else {
                empty++;
                if (IsLegalMove(board, r, c, CELL_ENEMY)) my_mob++;
                if (IsLegalMove(board, r, c, CELL_PLAYER)) opp_mob++;
            }
        }
    }

    if (empty == 0 || (my_mob == 0 && opp_mob == 0)) {
        if (my_stones > opp_stones) return AI_SCORE_INF / 2 + (my_stones - opp_stones) * 100;
        if (my_stones < opp_stones) return -AI_SCORE_INF / 2 + (my_stones - opp_stones) * 100;
        return 0;
    }

    score = pos * 3 + (my_mob - opp_mob) * 12;
    if (empty <= 12) score += (my_stones - opp_stones) * 8;
    return score;
}

static int AlphaBeta(Cell board[BOARD_N][BOARD_N], int depth, int alpha, int beta, Cell side)
{
    int moves_r[64];
    int moves_c[64];
    int moves_ord[64];
    int n = 0;
    int i, j, r, c;
    int best;
    int opp_has = 0;
    Cell opp = Opponent(side);

    for (r = 0; r < BOARD_N; r++) {
        for (c = 0; c < BOARD_N; c++) {
            if (!IsLegalMove(board, r, c, side)) continue;
            moves_r[n] = r;
            moves_c[n] = c;
            moves_ord[n] = (side == CELL_ENEMY) ? POS_WEIGHT[r][c] : -POS_WEIGHT[r][c];
            n++;
        }
    }

    if (n == 0) {
        for (r = 0; r < BOARD_N; r++) {
            for (c = 0; c < BOARD_N; c++) {
                if (IsLegalMove(board, r, c, opp)) {
                    opp_has = 1;
                    break;
                }
            }
            if (opp_has) break;
        }
        if (!opp_has) return EvaluateBoard(board);
        if (depth <= 0) return EvaluateBoard(board);
        return AlphaBeta(board, depth - 1, alpha, beta, opp);
    }

    if (depth <= 0) return EvaluateBoard(board);

    for (i = 1; i < n; i++) {
        int kr = moves_r[i];
        int kc = moves_c[i];
        int ko = moves_ord[i];
        j = i - 1;
        while (j >= 0 && moves_ord[j] < ko) {
            moves_r[j + 1] = moves_r[j];
            moves_c[j + 1] = moves_c[j];
            moves_ord[j + 1] = moves_ord[j];
            j--;
        }
        moves_r[j + 1] = kr;
        moves_c[j + 1] = kc;
        moves_ord[j + 1] = ko;
    }

    if (side == CELL_ENEMY) {
        best = -AI_SCORE_INF;
        for (i = 0; i < n; i++) {
            Cell child[BOARD_N][BOARD_N];
            int v;
            memcpy(child, board, sizeof(child));
            ApplyMoveOnBoard(child, moves_r[i], moves_c[i], side);
            v = AlphaBeta(child, depth - 1, alpha, beta, opp);
            if (v > best) best = v;
            if (best > alpha) alpha = best;
            if (beta <= alpha) break;
        }
        return best;
    }

    best = AI_SCORE_INF;
    for (i = 0; i < n; i++) {
        Cell child[BOARD_N][BOARD_N];
        int v;
        memcpy(child, board, sizeof(child));
        ApplyMoveOnBoard(child, moves_r[i], moves_c[i], side);
        v = AlphaBeta(child, depth - 1, alpha, beta, opp);
        if (v < best) best = v;
        if (best < beta) beta = best;
        if (beta <= alpha) break;
    }
    return best;
}

static int ScoreAiMoveEasy(const Cell board[BOARD_N][BOARD_N], int r, int c)
{
    int d, flips = 0, score;
    for (d = 0; d < 8; d++) flips += CountFlipsDir(board, r, c, d, CELL_ENEMY);
    score = flips * 10;
    if ((r == 0 || r == 7) && (c == 0 || c == 7)) score += 100;
    if ((r == 1 || r == 6) && (c == 1 || c == 6)) score -= 35;
    if ((r == 0 || r == 7) && (c == 1 || c == 6)) score -= 18;
    if ((r == 1 || r == 6) && (c == 0 || c == 7)) score -= 18;
    return score;
}

static void AiMove(Game *g)
{
    int r, c, best_r = -1, best_c = -1, best = -AI_SCORE_INF;

    if (g->board_over || g->residual_combat || g->combat_phase != COMBAT_IDLE || g->scene != SCENE_GAME) return;
    if (g->animating) return;
    if (g->current != CELL_ENEMY) return;

    if (g->difficulty == DIFF_EASY) {
        for (r = 0; r < BOARD_N; r++) {
            for (c = 0; c < BOARD_N; c++) {
                int s;
                if (!IsLegalMove(g->board, r, c, CELL_ENEMY)) continue;
                s = ScoreAiMoveEasy(g->board, r, c);
                if (s > best || (s == best && GetRandomValue(0, 1))) {
                    best = s;
                    best_r = r;
                    best_c = c;
                }
            }
        }
        if (best_r >= 0) PlaceStone(g, best_r, best_c);
        else {
            /* AI pass: combat only */
            g->mover_side = CELL_ENEMY;
            ResolveMoveOrPass(g, 0);
        }
        return;
    }

    {
        int moves_r[64];
        int moves_c[64];
        int moves_ord[64];
        int n = 0;
        int i, j;

        for (r = 0; r < BOARD_N; r++) {
            for (c = 0; c < BOARD_N; c++) {
                if (!IsLegalMove(g->board, r, c, CELL_ENEMY)) continue;
                moves_r[n] = r;
                moves_c[n] = c;
                moves_ord[n] = POS_WEIGHT[r][c];
                n++;
            }
        }

        for (i = 1; i < n; i++) {
            int kr = moves_r[i];
            int kc = moves_c[i];
            int ko = moves_ord[i];
            j = i - 1;
            while (j >= 0 && moves_ord[j] < ko) {
                moves_r[j + 1] = moves_r[j];
                moves_c[j + 1] = moves_c[j];
                moves_ord[j + 1] = moves_ord[j];
                j--;
            }
            moves_r[j + 1] = kr;
            moves_c[j + 1] = kc;
            moves_ord[j + 1] = ko;
        }

        for (i = 0; i < n; i++) {
            Cell child[BOARD_N][BOARD_N];
            int s;
            memcpy(child, g->board, sizeof(child));
            ApplyMoveOnBoard(child, moves_r[i], moves_c[i], CELL_ENEMY);
            s = AlphaBeta(child, AI_SEARCH_DEPTH - 1, -AI_SCORE_INF, AI_SCORE_INF, CELL_PLAYER);
            if (s > best || (s == best && GetRandomValue(0, 1))) {
                best = s;
                best_r = moves_r[i];
                best_c = moves_c[i];
            }
        }
    }

    if (best_r >= 0) PlaceStone(g, best_r, best_c);
    else {
        g->mover_side = CELL_ENEMY;
        ResolveMoveOrPass(g, 0);
    }
}

static void PlayerSkipTurn(Game *g)
{
    if (g->board_over || g->residual_combat || g->combat_phase != COMBAT_IDLE || g->scene != SCENE_GAME) return;
    if (g->animating) return;
    if (g->current != CELL_PLAYER) return;

    g->mover_side = CELL_PLAYER;
    memset(g->legal, 0, sizeof(g->legal));
    ResolveMoveOrPass(g, 0);
}

static void ResetBoard(Game *g)
{
    memset(g->board, 0, sizeof(g->board));
    g->board[3][3] = CELL_ENEMY;
    g->board[3][4] = CELL_PLAYER;
    g->board[4][3] = CELL_PLAYER;
    g->board[4][4] = CELL_ENEMY;
    g->current = CELL_PLAYER;
    g->board_over = 0;
    g->result = RESULT_NONE;
    g->hover_r = g->hover_c = -1;
    ClearAnim(g);
    ClearLanes(g);
    g->last_flip_total = 0;
    g->popup_timer = 0;
    RecomputeLegal(g);
    CountStones(g);
}

void Game_Init(Game *g)
{
    memset(g, 0, sizeof(*g));
    g->scene = SCENE_TITLE;
    g->player_is_teal = 1;
    g->difficulty = DIFF_EASY;
    ResetBoard(g);
}

static int BoardOriginX(void)
{
    return (SCREEN_W - BOARD_PX) / 2;
}

static int BoardOriginY(void)
{
    return UI_TOPBAR_H + UI_BATTLE_H + UI_TOOLBAR_H + 8;
}

static int CellAt(int mx, int my, int *out_r, int *out_c)
{
    int ox = BoardOriginX();
    int oy = BoardOriginY();
    int cs = BOARD_PX / BOARD_N;
    int c, r;
    if (mx < ox || my < oy || mx >= ox + BOARD_PX || my >= oy + BOARD_PX) return 0;
    c = (mx - ox) / cs;
    r = (my - oy) / cs;
    if (!InBoard(r, c)) return 0;
    *out_r = r;
    *out_c = c;
    return 1;
}

static FlipAnim *FindFlip(Game *g, int r, int c)
{
    int i;
    for (i = 0; i < g->flip_count; i++) {
        if (g->flips[i].r == r && g->flips[i].c == c && g->flips[i].t < 1.0f)
            return &g->flips[i];
        if (g->flips[i].r == r && g->flips[i].c == c && !g->flips[i].applied)
            return &g->flips[i];
    }
    for (i = 0; i < g->flip_count; i++) {
        if (g->flips[i].r == r && g->flips[i].c == c) return &g->flips[i];
    }
    return NULL;
}

/* ---- drawing ---- */

static void DrawDashedRect(int x, int y, int w, int h, Color col)
{
    int i, step = 4, gap = 3;
    for (i = 0; i < w; i += step + gap) {
        int len = step;
        if (i + len > w) len = w - i;
        DrawRectangle(x + i, y, len, 2, col);
        DrawRectangle(x + i, y + h - 2, len, 2, col);
    }
    for (i = 0; i < h; i += step + gap) {
        int len = step;
        if (i + len > h) len = h - i;
        DrawRectangle(x, y + i, 2, len, col);
        DrawRectangle(x + w - 2, y + i, 2, len, col);
    }
}

static int CellIsTeal(const Game *g, Cell cell)
{
    if (cell == CELL_PLAYER) return g->player_is_teal;
    if (cell == CELL_ENEMY) return !g->player_is_teal;
    return 1;
}

static void DrawStoneScaled(int cx, int cy, int radius, int is_teal, float scale_x)
{
    Color body = is_teal ? COL_TEAM_P : COL_TEAM_E;
    Color hi = is_teal ? COL_TEAM_P_HI : COL_TEAM_E_HI;
    Color sh = is_teal ? COL_TEAM_P_SH : COL_TEAM_E_SH;
    float sx = scale_x;
    int rw, rh;
    if (sx < 0.08f) sx = 0.08f;
    rw = (int)(radius * sx);
    rh = radius;
    if (rw < 1) rw = 1;
    DrawEllipse(cx + 1, cy + 2, rw, rh, Fade(BLACK, 0.35f));
    DrawEllipse(cx, cy, rw, rh, sh);
    DrawEllipse(cx, cy, rw > 2 ? rw - 2 : rw, rh > 2 ? rh - 2 : rh, body);
    if (rw > 4) {
        DrawEllipse(cx - rw / 3, cy - rh / 3, rw / 3, rh / 3, Fade(hi, 0.9f));
        DrawCircle(cx - rw / 4, cy - rh / 4, 2, WHITE);
    }
}

static void DrawStone(int cx, int cy, int radius, int is_teal)
{
    DrawStoneScaled(cx, cy, radius, is_teal, 1.0f);
}

static void DrawFlippingStone(const Game *g, int cx, int cy, int radius, const FlipAnim *f)
{
    float t = f->t;
    float scale;
    int is_teal;
    if (f->delay > 0) {
        DrawStone(cx, cy, radius, CellIsTeal(g, f->from));
        return;
    }
    if (t < 0.5f) {
        scale = 1.0f - t * 2.0f;
        is_teal = CellIsTeal(g, f->from);
    } else {
        scale = (t - 0.5f) * 2.0f;
        is_teal = CellIsTeal(g, f->to);
    }
    DrawStoneScaled(cx, cy, radius, is_teal, scale);
}

static void DrawLeaf(int x, int y, float ang_deg, Color col)
{
    Vector2 c = { (float)x, (float)y };
    float rad = ang_deg * 0.0174533f;
    Vector2 tip = { c.x + cosf(rad) * 14.0f, c.y + sinf(rad) * 10.0f };
    Vector2 a = { c.x + cosf(rad + 1.2f) * 6.0f, c.y + sinf(rad + 1.2f) * 5.0f };
    Vector2 b = { c.x + cosf(rad - 1.2f) * 6.0f, c.y + sinf(rad - 1.2f) * 5.0f };
    DrawTriangle(tip, a, b, col);
}

static Color MixRGB(Color a, Color b, float t)
{
    if (t < 0) t = 0;
    if (t > 1) t = 1;
    return (Color){
        (unsigned char)(a.r + (b.r - a.r) * t),
        (unsigned char)(a.g + (b.g - a.g) * t),
        (unsigned char)(a.b + (b.b - a.b) * t),
        255
    };
}

/* Forest canopy mound: dark base + mid leaf mass + soft lit edge */
static void DrawBigCanopy(int cx, int cy, int rw, int rh, Color dark, Color mid, Color lit)
{
    DrawEllipse(cx, cy, rw, rh, dark);
    DrawEllipse(cx - rw / 5, cy - rh / 5, rw * 3 / 4, rh * 3 / 4, mid);
    DrawEllipse(cx - rw / 3, cy - rh / 3, rw / 3, rh / 4, lit);
    DrawEllipse(cx + rw / 6, cy - rh / 8, rw / 4, rh / 5, MixRGB(mid, lit, 0.4f));
    DrawEllipse(cx - rw / 2, cy + rh / 3, rw / 3, rh / 3, dark);
    DrawEllipse(cx + rw / 3, cy + rh / 4, rw / 4, rh / 3, dark);
    DrawEllipse(cx, cy + rh / 2 - 4, rw / 5, rh / 4, mid);
}

static void DrawTreeTrunk(int x, int top, int bot, int w, Color col)
{
    int mid = (top + bot) / 2;
    DrawRectangle(x - w / 2, top, w, bot - top, col);
    DrawRectangle(x - w / 2 - 1, mid - 8, w / 3, 10, Fade(col, 0.7f));
    DrawRectangle(x + w / 4, mid + 6, w / 3, 8, Fade(col, 0.55f));
}

/* Leafy plant growing up from the ground (not hanging vines). */
static void DrawGroundPlant(int base_x, int base_y, int h, int lean, Color stem, Color leaf)
{
    int i;
    int tip_x = base_x + lean;
    int tip_y = base_y - h;
    for (i = 0; i <= h; i++) {
        float t = (float)i / (float)(h > 0 ? h : 1);
        int x = base_x + (int)(lean * t);
        int y = base_y - i;
        DrawRectangle(x, y, 2, 1, stem);
    }
    /* paired leaves along the stem */
    for (i = 4; i < h - 2; i += 5) {
        float t = (float)i / (float)h;
        int x = base_x + (int)(lean * t);
        int y = base_y - i;
        int side = (i / 5) & 1 ? 1 : -1;
        int lw = 7 + (i % 3);
        DrawTriangle(
            (Vector2){ (float)x, (float)(y + 2) },
            (Vector2){ (float)(x + side * lw), (float)(y - 3) },
            (Vector2){ (float)(x + side * 2), (float)(y - 5) },
            leaf);
        DrawTriangle(
            (Vector2){ (float)x, (float)(y + 1) },
            (Vector2){ (float)(x + side * (lw - 2)), (float)(y - 1) },
            (Vector2){ (float)(x + side), (float)(y - 3) },
            Fade(leaf, 0.8f));
    }
    DrawEllipse(tip_x + 1, tip_y, 5, 4, leaf);
    DrawEllipse(tip_x - 3, tip_y + 2, 4, 3, Fade(leaf, 0.85f));
    DrawEllipse(tip_x + 4, tip_y + 1, 4, 3, MixRGB(leaf, stem, 0.25f));
}

static void DrawForegroundGrass(int path_bot)
{
    int i;
    Color blade = { 58, 128, 58, 255 };
    Color blade_lt = { 78, 150, 72, 255 };
    int fy = path_bot + 8;

    DrawRectangle(0, path_bot, SCREEN_W, UI_BATTLE_H - path_bot, (Color){ 52, 112, 54, 255 });
    for (i = 0; i < SCREEN_W; i += 4) {
        int h = 6 + ((i * 13) % 8);
        DrawRectangle(i, fy - h, 2, h, ((i / 4) & 1) ? blade : blade_lt);
    }
}

static void DrawDirtPath(int y, int h)
{
    int x, py;
    Color deep = { 92, 58, 32, 255 };
    Color mid = { 140, 96, 54, 255 };
    Color lit = { 178, 132, 78, 255 };
    Color track = { 110, 72, 40, 255 };

    for (py = 0; py < h; py++) {
        float t = (float)py / (float)(h > 1 ? h - 1 : 1);
        Color row = MixRGB(deep, MixRGB(mid, lit, 0.55f),
                           t < 0.45f ? t / 0.45f : (1.0f - (t - 0.45f) / 0.55f));
        for (x = 0; x < SCREEN_W; x++) {
            float hx = (float)x / (float)SCREEN_W;
            float wave = sinf(hx * 6.283f * 2.2f + (float)py * 0.07f) * 0.12f;
            float groove = sinf(hx * 6.283f * 1.1f + 1.2f) * 0.08f;
            float mix = 0.18f + wave + groove;
            if (mix < 0) mix = 0;
            if (mix > 0.55f) mix = 0.55f;
            DrawPixel(x, y + py, MixRGB(row, lit, mix));
        }
    }

    /* worn wheel-track arcs across the road */
    for (x = 0; x < SCREEN_W; x++) {
        float hx = (float)x / (float)SCREEN_W;
        int y1 = y + 22 + (int)(sinf(hx * 6.283f * 1.4f) * 7.0f);
        int y2 = y + 58 + (int)(sinf(hx * 6.283f * 1.25f + 0.8f) * 8.0f);
        DrawPixel(x, y1, Fade(track, 0.45f));
        DrawPixel(x, y1 + 1, Fade(track, 0.25f));
        DrawPixel(x, y2, Fade(track, 0.4f));
        DrawPixel(x, y2 + 1, Fade(lit, 0.2f));
    }
}

static void DrawUpperGrassBand(int path_y)
{
    int x;
    Color grass = { 72, 140, 68, 255 };
    Color grass_dk = { 48, 108, 52, 255 };

    DrawRectangle(0, path_y - 18, SCREEN_W, 18, grass);
    for (x = 0; x < SCREEN_W; x += 7) {
        int h = 4 + ((x * 17) % 5);
        DrawRectangle(x, path_y - 18 - h, 3, h + 2, ((x / 7) & 1) ? grass : grass_dk);
    }
}

static RenderTexture2D g_bg_rt;
static int g_bg_ready = 0;

static void EnsureBackdropCached(void)
{
    /* Keep dirt path band fixed: layout / unit placement depend on these. */
    const int path_y = 130;
    const int path_h = 95;
    Color far_green = { 118, 148, 78, 255 };
    Color mid_sil = { 18, 48, 36, 255 };
    Color bush = { 28, 72, 42, 255 };
    int i;

    if (g_bg_ready) return;
    g_bg_rt = LoadRenderTexture(SCREEN_W, UI_BATTLE_H);
    BeginTextureMode(g_bg_rt);
    ClearBackground((Color){ 36, 78, 44, 255 });

    /* Far pale trunks / canopy haze */
    {
        int py;
        for (py = 0; py < 100; py++) {
            Color c = MixRGB((Color){ 150, 168, 92, 255 }, (Color){ 88, 120, 62, 255 },
                             (float)py / 100.0f);
            DrawRectangle(0, py, SCREEN_W, 1, c);
        }
    }
    for (i = 0; i < 9; i++) {
        int tx = 20 + i * 54 + ((i * 7) % 11);
        DrawRectangle(tx, 35, 10 + (i % 3) * 2, 70, Fade(far_green, 0.55f + (i % 3) * 0.08f));
    }

    /* Dense top canopy silhouettes */
    DrawEllipse(SCREEN_W / 2, -6, 300, 42, (Color){ 10, 28, 18, 255 });
    DrawBigCanopy(70, 28, 90, 42,
                  (Color){ 12, 34, 22, 255 },
                  (Color){ 22, 52, 34, 255 },
                  (Color){ 40, 78, 48, 255 });
    DrawBigCanopy(220, 18, 110, 48,
                  (Color){ 10, 30, 20, 255 },
                  (Color){ 20, 48, 32, 255 },
                  (Color){ 36, 72, 44, 255 });
    DrawBigCanopy(380, 26, 100, 44,
                  (Color){ 14, 36, 24, 255 },
                  (Color){ 24, 54, 36, 255 },
                  (Color){ 42, 80, 50, 255 });

    /* Mid-ground dark trees */
    DrawTreeTrunk(55, 40, 108, 14, mid_sil);
    DrawTreeTrunk(155, 34, 112, 16, mid_sil);
    DrawTreeTrunk(280, 38, 110, 15, mid_sil);
    DrawTreeTrunk(400, 36, 112, 17, mid_sil);
    DrawBigCanopy(55, 48, 70, 40, mid_sil, bush, (Color){ 44, 92, 56, 255 });
    DrawBigCanopy(155, 42, 85, 46, mid_sil, bush, (Color){ 40, 88, 52, 255 });
    DrawBigCanopy(280, 46, 78, 42, mid_sil, bush, (Color){ 46, 96, 58, 255 });
    DrawBigCanopy(400, 44, 88, 48, mid_sil, bush, (Color){ 42, 90, 54, 255 });

    /* Shrub fringe + leafy plants rising from the ground */
    DrawEllipse(40, 112, 36, 16, bush);
    DrawEllipse(120, 108, 42, 18, mid_sil);
    DrawEllipse(210, 114, 38, 15, bush);
    DrawEllipse(300, 110, 44, 17, mid_sil);
    DrawEllipse(390, 112, 40, 16, bush);
    DrawEllipse(460, 114, 34, 14, mid_sil);
    {
        Color stem = { 36, 78, 44, 255 };
        Color leaf_a = { 52, 118, 58, 255 };
        Color leaf_b = { 40, 96, 50, 255 };
        DrawGroundPlant(72, 118, 28, 4, stem, leaf_a);
        DrawGroundPlant(168, 120, 34, -5, stem, leaf_b);
        DrawGroundPlant(248, 117, 24, 3, stem, leaf_a);
        DrawGroundPlant(318, 119, 32, -4, stem, leaf_b);
        DrawGroundPlant(408, 118, 30, 5, stem, leaf_a);
        DrawGroundPlant(452, 120, 22, -3, stem, leaf_b);
    }

    DrawUpperGrassBand(path_y);
    DrawDirtPath(path_y, path_h);
    DrawForegroundGrass(path_y + path_h);

    EndTextureMode();
    g_bg_ready = 1;
}

static void DrawGroundBackdrop(void)
{
    EnsureBackdropCached();
    DrawTextureRec(
        g_bg_rt.texture,
        (Rectangle){ 0, 0, (float)SCREEN_W, (float)-UI_BATTLE_H },
        (Vector2){ 0, (float)UI_TOPBAR_H },
        WHITE);
}

static void DrawUnitHudAt(int cx, int cy, int hp, int max_hp, int level, int is_teal, float alpha)
{
    char lv[8];
    char hp_s[16];
    int bar_w = 52;
    int bar_h = 6;
    int bar_x = cx - bar_w / 2;
    int bar_y = cy + 22;
    float ratio;
    Color fill = is_teal ? COL_TEAM_P : COL_TEAM_E;

    sprintf(lv, "Lv%d", level);
    DrawText(lv, cx - MeasureText(lv, 10) / 2, bar_y - 11, 10, Fade(COL_ACCENT, alpha));

    ratio = (max_hp > 0) ? (float)hp / (float)max_hp : 0;
    if (ratio < 0) ratio = 0;
    if (ratio > 1) ratio = 1;
    DrawRectangle(bar_x, bar_y, bar_w, bar_h, Fade(BLACK, 0.5f * alpha));
    DrawRectangle(bar_x, bar_y, (int)(bar_w * ratio), bar_h, Fade(fill, alpha));
    DrawRectangleLinesEx((Rectangle){ (float)bar_x, (float)bar_y, (float)bar_w, (float)bar_h }, 1,
                         Fade(WHITE, 0.55f * alpha));
    sprintf(hp_s, "%d/%d", hp < 0 ? 0 : hp, max_hp);
    DrawText(hp_s, cx - MeasureText(hp_s, 10) / 2, bar_y + 8, 10, Fade(WHITE, 0.9f * alpha));
}

/* Dirt path in battle RT: y=130 h=95 → keep slime centers on the road. */
static const int DIRT_PATH_Y = 130;
static const int DIRT_PATH_H = 95;
static const int TEAM_GAP_FROM_CENTER = 58; /* clear space between teams */

/* Path band: flat Y on dirt; X by formation order. More gap vs enemy.
 * count==4 → 2x2 grid; count>SOFT_CAP → staggered two rows. */
static void UnitDisplayPos(int side_idx, int order, int count, int *out_x, int *out_y)
{
    int path0 = UI_TOPBAR_H + DIRT_PATH_Y;
    int path1 = path0 + DIRT_PATH_H;
    float t;
    float x0, x1;
    int mid_y = (path0 + path1) / 2;
    int col, row;

    if (count < 1) count = 1;
    if (order < 0) order = 0;
    if (order >= count) order = count - 1;

    if (side_idx == 0) {
        x0 = 34.0f;
        x1 = (float)SCREEN_W * 0.5f - (float)TEAM_GAP_FROM_CENTER;
    } else {
        x0 = (float)SCREEN_W - 34.0f;
        x1 = (float)SCREEN_W * 0.5f + (float)TEAM_GAP_FROM_CENTER;
    }

    /* 4 units: 2x2 (order L->R already center-out / spawn sorted) */
    if (count == 4) {
        col = order % 2;
        row = order / 2; /* 0 = back/top, 1 = front/bottom */
        t = 0.28f + (float)col * 0.44f;
        *out_x = (int)(x0 + t * (x1 - x0));
        if (row == 0)
            *out_y = path0 - 6;   /* back row higher */
        else
            *out_y = path1 - 20;  /* front on path */
        return;
    }

    t = (count <= 1) ? 0.5f : (float)order / (float)(count - 1);
    *out_x = (int)(x0 + t * (x1 - x0));
    *out_y = mid_y;

    if (count > LAYOUT_SOFT_CAP) {
        if (order & 1)
            *out_y = path0 - 6;
        else
            *out_y = path1 - 20;
    }
}

/* Highest level → center, lower toward edges. rank[i]=entry index by level desc.
 * out_slot[visual L->R] = rank index into entries. */
static void LayoutByLevelCenterOut(const int *levels, const int *seqs, int n, int *out_slot)
{
    int rank[LANE_N];
    int fill[LANE_N];
    int i, j, fi, d, mid;
    int same = 1;

    if (n <= 0) return;
    for (i = 1; i < n; i++) {
        if (levels[i] != levels[0]) { same = 0; break; }
    }

    /* Same level → straight line by summon order (left = earlier) */
    if (same) {
        for (i = 0; i < n; i++) rank[i] = i;
        for (i = 1; i < n; i++) {
            int key = rank[i];
            j = i - 1;
            while (j >= 0 && seqs[rank[j]] > seqs[key]) {
                rank[j + 1] = rank[j];
                j--;
            }
            rank[j + 1] = key;
        }
        /* 4 same-level: 2x2 reading order (back L/R, front L/R) */
        if (n == 4) {
            for (i = 0; i < 4; i++)
                out_slot[i] = rank[i];
            return;
        }
        for (i = 0; i < n; i++)
            out_slot[i] = rank[i];
        return;
    }

    for (i = 0; i < n; i++) rank[i] = i;
    for (i = 1; i < n; i++) {
        int key = rank[i];
        j = i - 1;
        while (j >= 0 &&
               (levels[rank[j]] < levels[key] ||
                (levels[rank[j]] == levels[key] && seqs[rank[j]] > seqs[key]))) {
            rank[j + 1] = rank[j];
            j--;
        }
        rank[j + 1] = key;
    }

    /* 4 mixed-level: 2x2 — highest two on front row, lower on back */
    if (n == 4) {
        out_slot[0] = rank[2]; /* back-left */
        out_slot[1] = rank[3]; /* back-right */
        out_slot[2] = rank[0]; /* front-left (highest) */
        out_slot[3] = rank[1]; /* front-right */
        return;
    }

    mid = n / 2;
    fi = 0;
    fill[fi++] = mid;
    for (d = 1; fi < n; d++) {
        if (mid - d >= 0) fill[fi++] = mid - d;
        if (fi < n && mid + d < n) fill[fi++] = mid + d;
    }
    for (i = 0; i < n; i++)
        out_slot[fill[i]] = rank[i];
}

static void BeginSummonFly(Game *g)
{
    int d;
    int side_idx = SideIndex(g->mover_side);
    int is_teal = (g->mover_side == CELL_PLAYER) ? g->player_is_teal : !g->player_is_teal;
    int ox = BoardOriginX();
    int oy = BoardOriginY();
    int cs = BOARD_PX / BOARD_N;
    int ent_lane[LANE_N * 2];
    int ent_lv[LANE_N * 2];
    int ent_seq[LANE_N * 2];
    int slot[LANE_N * 2];
    int n = 0;
    int next_seq = 100000;
    float delay = 0.0f;

    g->summon_fly_n = 0;
    g->summon_flying = 0;
    if (!g->do_summon) return;

    /* Preview formation: alive units + new-summon lanes (merge stays on alive). */
    for (d = 0; d < LANE_N; d++) {
        if (!g->lanes[side_idx][d].alive) continue;
        ent_lane[n] = d;
        ent_lv[n] = g->lanes[side_idx][d].level;
        ent_seq[n] = g->lanes[side_idx][d].spawn_seq;
        n++;
    }
    for (d = 0; d < LANE_N; d++) {
        if (g->pending_lv[d] <= 0) continue;
        if (g->lanes[side_idx][d].alive) continue;
        ent_lane[n] = d;
        ent_lv[n] = g->pending_lv[d];
        ent_seq[n] = next_seq++;
        n++;
    }
    if (n > 0)
        LayoutByLevelCenterOut(ent_lv, ent_seq, n, slot);

    for (d = 0; d < LANE_N; d++) {
        int flips = g->pending_lv[d];
        int er, ec, tx = 0, ty = 0, i, order = 0;
        SummonFly *sf;
        if (flips <= 0) continue;
        er = g->last_move_r + DR[d] * flips;
        ec = g->last_move_c + DC[d] * flips;
        if (!InBoard(er, ec)) {
            er = g->last_move_r + DR[d];
            ec = g->last_move_c + DC[d];
        }
        for (i = 0; i < n; i++) {
            if (ent_lane[slot[i]] == d) {
                order = i;
                break;
            }
        }
        if (n > 0)
            UnitDisplayPos(side_idx, order, n, &tx, &ty);
        else
            UnitDisplayPos(side_idx, 0, 1, &tx, &ty);

        sf = &g->summon_fly[g->summon_fly_n];
        sf->active = 1;
        sf->delay = delay;
        sf->t = 0;
        sf->x0 = (float)(ox + ec * cs + cs / 2);
        sf->y0 = (float)(oy + er * cs + cs / 2);
        sf->x1 = (float)tx;
        sf->y1 = (float)ty;
        sf->level = flips > UNIT_LV_MAX ? UNIT_LV_MAX : flips;
        sf->is_teal = is_teal;
        g->summon_fly_n++;
        delay += SUMMON_FLY_STAGGER;
    }

    if (g->summon_fly_n > 0)
        g->summon_flying = 1;
}

static int UpdateSummonFly(Game *g)
{
    float dt = GetFrameTime();
    int i, any = 0;

    for (i = 0; i < g->summon_fly_n; i++) {
        SummonFly *sf = &g->summon_fly[i];
        if (!sf->active) continue;
        if (sf->delay > 0) {
            sf->delay -= dt;
            any = 1;
            continue;
        }
        if (sf->t < 1.0f) {
            sf->t += dt / SUMMON_FLY_DUR;
            if (sf->t > 1.0f) sf->t = 1.0f;
            any = 1;
        }
    }
    return any;
}

static void DrawSummonFlies(const Game *g)
{
    int i;
    if (!g->summon_flying) return;

    for (i = 0; i < g->summon_fly_n; i++) {
        const SummonFly *sf = &g->summon_fly[i];
        float u, ease, x, y, arc;
        int rad;
        Color body;
        if (!sf->active) continue;
        if (sf->delay > 0) continue;
        u = sf->t;
        ease = u * u * (3.0f - 2.0f * u);
        arc = sinf(u * 3.14159265f) * 55.0f;
        x = sf->x0 + (sf->x1 - sf->x0) * ease;
        y = sf->y0 + (sf->y1 - sf->y0) * ease - arc;
        rad = 6 + sf->level;
        body = sf->is_teal ? COL_TEAM_P : COL_TEAM_E;
        DrawEllipse((int)x + 1, (int)y + 2, rad, rad - 1, Fade(BLACK, 0.3f));
        DrawCircle((int)x, (int)y, rad, body);
        DrawCircle((int)x - rad / 3, (int)y - rad / 3, rad / 3, Fade(WHITE, 0.55f));
        if (u > 0.85f) {
            float pop = (u - 0.85f) / 0.15f;
            DrawCircleLines((int)sf->x1, (int)sf->y1, (int)(12.0f + pop * 18.0f),
                            Fade(COL_ACCENT, 1.0f - pop));
        }
    }
}

#include "slime_sprites.inc"

enum {
    SLIME_PX_EMPTY = 0,
    SLIME_PX_OUT = 1,
    SLIME_PX_BODY = 2,
    SLIME_PX_SHADE = 3,
    SLIME_PX_HI = 4,
    SLIME_PX_EYE = 5,
    SLIME_PX_GOLD = 6,
    SLIME_PX_GDK = 7,
    SLIME_PX_WHITE = 8
};

/* Pixel-art slime from embedded maps (matches slime_evolution_native).
 * flip_x: enemy side faces inward (toward center). */
static void DrawSlimeScaled(int cx, int cy, int level, int is_teal, float alpha, float scale_mul,
                            int flip_x)
{
    int lv = level < 1 ? 1 : (level > 6 ? 6 : level);
    int sw = SLIME_PX_W[lv];
    int sh = SLIME_PX_H[lv];
    const unsigned char *map = SLIME_PX_MAP[lv];
    float s = scale_mul;
    int dw, dh, ox, oy;
    int x, y;
    Color pal[9];
    Color body = is_teal ? COL_TEAM_P : COL_TEAM_E;
    Color hi = is_teal ? COL_TEAM_P_HI : COL_TEAM_E_HI;
    Color shc = is_teal ? COL_TEAM_P_SH : COL_TEAM_E_SH;
    Color outline = is_teal ? (Color){ 26, 41, 31, 255 } : (Color){ 48, 24, 36, 255 };
    Color gold = { 250, 230, 114, 255 };
    Color gold_dk = { 48, 36, 52, 255 };
    const int DX[4] = { -1, 1, 0, 0 };
    const int DY[4] = { 0, 0, -1, 1 };

    if (s < 0.35f) s = 0.35f;
    dw = (int)(sw * s + 0.5f);
    dh = (int)(sh * s + 0.5f);
    if (dw < 1) dw = 1;
    if (dh < 1) dh = 1;
    ox = cx - dw / 2;
    /* Foot-align: all levels share the same baseline under cy. */
    oy = cy - dh + 10;

    pal[SLIME_PX_EMPTY] = BLANK;
    pal[SLIME_PX_OUT] = outline;
    pal[SLIME_PX_BODY] = body;
    pal[SLIME_PX_SHADE] = shc;
    pal[SLIME_PX_HI] = hi;
    pal[SLIME_PX_EYE] = (Color){ 20, 20, 24, 255 };
    pal[SLIME_PX_GOLD] = gold;
    pal[SLIME_PX_GDK] = gold_dk;
    pal[SLIME_PX_WHITE] = WHITE;

    DrawEllipse(cx, oy + dh - 1, dw / 2 + 2, 3 + lv / 3, Fade(BLACK, 0.30f * alpha));

    /* 1px outline into empty neighbors (skips baked thick OUT ring on LV4–6). */
    for (y = 0; y < sh; y++) {
        for (x = 0; x < sw; x++) {
            int sx = flip_x ? (sw - 1 - x) : x;
            unsigned char c = map[y * sw + sx];
            int d;
            if (c == SLIME_PX_EMPTY || c == SLIME_PX_OUT) continue;
            for (d = 0; d < 4; d++) {
                int nx = x + DX[d];
                int ny = y + DY[d];
                int need = 0;
                int px, py, pw, ph;
                if (nx < 0 || ny < 0 || nx >= sw || ny >= sh) {
                    need = 1;
                } else {
                    int nsx = flip_x ? (sw - 1 - nx) : nx;
                    unsigned char nc = map[ny * sw + nsx];
                    if (nc == SLIME_PX_EMPTY || nc == SLIME_PX_OUT) need = 1;
                }
                if (!need) continue;
                px = ox + (int)(nx * s);
                py = oy + (int)(ny * s);
                pw = ox + (int)((nx + 1) * s) - px;
                ph = oy + (int)((ny + 1) * s) - py;
                if (pw < 1) pw = 1;
                if (ph < 1) ph = 1;
                DrawRectangle(px, py, pw, ph, Fade(outline, alpha));
            }
        }
    }

    for (y = 0; y < sh; y++) {
        for (x = 0; x < sw; x++) {
            int sx = flip_x ? (sw - 1 - x) : x;
            unsigned char c = map[y * sw + sx];
            int px, py, pw, ph;
            Color col;
            /* Skip baked outline pixels — thin ring already drawn above. */
            if (c == SLIME_PX_EMPTY || c == SLIME_PX_OUT) continue;
            px = ox + (int)(x * s);
            py = oy + (int)(y * s);
            pw = ox + (int)((x + 1) * s) - px;
            ph = oy + (int)((y + 1) * s) - py;
            if (pw < 1) pw = 1;
            if (ph < 1) ph = 1;
            col = pal[c];
            col.a = (unsigned char)(255.0f * alpha);
            DrawRectangle(px, py, pw, ph, col);
        }
    }
}

static void DrawBattleSide(const Game *g, int side_idx, int is_teal, const int ghost_lv[LANE_N])
{
    /* Entries: alive units + new-summon ghosts (merge ghosts stay on alive). */
    int ent_lane[LANE_N * 2];
    int ent_lv[LANE_N * 2];
    int ent_seq[LANE_N * 2];
    int ent_ghost[LANE_N * 2];
    int n = 0;
    int slot[LANE_N * 2];
    int i, lane;
    int toward = (side_idx == 0) ? 1 : -1;
    int next_ghost_seq = 100000;

    for (lane = 0; lane < LANE_N; lane++) {
        if (!g->lanes[side_idx][lane].alive) continue;
        ent_lane[n] = lane;
        ent_lv[n] = g->lanes[side_idx][lane].level;
        ent_seq[n] = g->lanes[side_idx][lane].spawn_seq;
        ent_ghost[n] = 0;
        n++;
    }
    if (ghost_lv) {
        for (lane = 0; lane < LANE_N; lane++) {
            if (ghost_lv[lane] <= 0) continue;
            if (g->lanes[side_idx][lane].alive) continue; /* merge: +N on unit */
            ent_lane[n] = lane;
            ent_lv[n] = ghost_lv[lane];
            ent_seq[n] = next_ghost_seq++; /* newest → outer when level ties */
            ent_ghost[n] = 1;
            n++;
        }
    }
    if (n <= 0) return;

    LayoutByLevelCenterOut(ent_lv, ent_seq, n, slot);

    for (i = 0; i < n; i++) {
        int ei = slot[i];
        int cx, cy, ox = 0, oy = 0;
        int lv = ent_lv[ei];
        float alpha = 1.0f;
        float scale_mul = 1.0f;

        UnitDisplayPos(side_idx, i, n, &cx, &cy);
        lane = ent_lane[ei];

        if (ent_ghost[ei]) {
            DrawSlimeScaled(cx, cy, lv, is_teal, 0.4f, 1.0f, side_idx != 0);
            DrawUnitHudAt(cx, cy, UNIT_HP[lv], UNIT_HP[lv], lv, is_teal, 0.45f);
            DrawRectangleLinesEx((Rectangle){ (float)(cx - 28), (float)(cy - 28), 56, 56 }, 1,
                                 Fade(COL_ACCENT, 0.55f));
            continue;
        }

        {
            const Unit *u = &g->lanes[side_idx][lane];
            int draw_hp = u->hp;
            int is_atk = (g->combat_atk_side == side_idx && g->combat_atk_lane == lane);
            int is_tgt = (g->combat_tgt_side == side_idx && g->combat_tgt_lane == lane);

            if (g->combat_phase == COMBAT_ATTACK && is_atk) {
                float t = g->combat_anim_t / COMBAT_ATK_DUR;
                if (t > 1.0f) t = 1.0f;
                ox = (int)(toward * 28.0f * sinf(t * 3.14159265f));
            } else if ((g->combat_phase == COMBAT_HIT || g->combat_phase == COMBAT_DEATH) && is_tgt) {
                float t = g->combat_anim_t /
                          (g->combat_phase == COMBAT_DEATH ? COMBAT_DEATH_DUR : COMBAT_HIT_DUR);
                if (t > 1.0f) t = 1.0f;
                ox = (int)(-toward * 8.0f * sinf(t * 3.14159265f * 3.0f));
                oy = (int)(-3.0f * sinf(t * 3.14159265f * 2.0f));
            }

            if (g->combat_phase == COMBAT_ATTACK && is_tgt)
                draw_hp = g->combat_tgt_hp_before;
            else if ((g->combat_phase == COMBAT_HIT || g->combat_phase == COMBAT_DEATH) && is_tgt)
                draw_hp = u->hp < 0 ? 0 : u->hp;

            if (g->combat_phase == COMBAT_DEATH && is_tgt) {
                float t = g->combat_anim_t / COMBAT_DEATH_DUR;
                if (t > 1.0f) t = 1.0f;
                alpha = 1.0f - t;
                scale_mul = 1.0f + t * 0.55f;
                oy -= (int)(t * 22.0f);
            }

            DrawSlimeScaled(cx + ox, cy + oy, u->level, is_teal, alpha, scale_mul, side_idx != 0);

            if (g->combat_phase == COMBAT_HIT && is_tgt) {
                float flash = 1.0f - (g->combat_anim_t / COMBAT_HIT_DUR);
                if (flash < 0) flash = 0;
                DrawEllipse(cx + ox, cy + oy, 22, 17, Fade((Color){ 255, 80, 80, 255 }, 0.5f * flash));
            }

            if (g->combat_phase == COMBAT_DEATH && is_tgt) {
                float t = g->combat_anim_t / COMBAT_DEATH_DUR;
                int k;
                for (k = 0; k < 6; k++) {
                    float ang = (float)k * 1.047f + t * 2.0f;
                    int px = cx + ox + (int)(cosf(ang) * (12.0f + t * 28.0f));
                    int py = cy + oy + (int)(sinf(ang) * (8.0f + t * 20.0f));
                    DrawCircle(px, py, 3 - (int)(t * 2.0f), Fade((Color){ 255, 200, 120, 255 }, 1.0f - t));
                }
            }

            if (alpha > 0.15f)
                DrawUnitHudAt(cx + ox, cy + oy, draw_hp, u->max_hp, u->level, is_teal, alpha);

            if (g->combat_phase == COMBAT_HIT && is_tgt) {
                char dmg[12];
                float rise = g->combat_anim_t / COMBAT_HIT_DUR;
                sprintf(dmg, "-%d", g->combat_strike_dmg);
                DrawText(dmg, cx + ox + 22, cy + oy - 18 - (int)(rise * 16), 14,
                         Fade((Color){ 255, 90, 90, 255 }, 1.0f - rise * 0.35f));
            }

            if (ghost_lv && ghost_lv[lane] > 0) {
                char m[16];
                Color col = COL_ACCENT;
                if (u->level >= UNIT_LV_MAX) {
                    int heal = UNIT_HP[ghost_lv[lane]];
                    sprintf(m, "+%d HP", heal);
                    col = (Color){ 80, 220, 120, 255 };
                } else {
                    sprintf(m, "+%d", ghost_lv[lane]);
                }
                DrawText(m, cx + 26, cy - 12, 14, col);
            }
        }
    }
}

static void DrawBattle(Game *g)
{
    int ghost_p[LANE_N];
    int ghost_e[LANE_N];
    int d;
    int p_teal = g->player_is_teal;

    DrawGroundBackdrop();
    memset(ghost_p, 0, sizeof(ghost_p));
    memset(ghost_e, 0, sizeof(ghost_e));

    if (!g->animating && g->combat_phase == COMBAT_IDLE && !g->residual_combat && !g->board_over &&
        g->current == CELL_PLAYER && g->hover_r >= 0 &&
        g->legal[g->hover_r][g->hover_c]) {
        for (d = 0; d < LANE_N; d++) {
            int flips = CountFlipsDir(g->board, g->hover_r, g->hover_c, d, CELL_PLAYER);
            if (flips > UNIT_LV_MAX) flips = UNIT_LV_MAX;
            ghost_p[d] = flips;
        }
    }

    DrawBattleSide(g, 0, p_teal, ghost_p);
    DrawBattleSide(g, 1, !p_teal, ghost_e);

    if (g->combat_phase == COMBAT_ATTACK) {
        DrawText("ATK", SCREEN_W / 2 - MeasureText("ATK", 16) / 2,
                 UI_TOPBAR_H + 8, 16, COL_ACCENT);
    } else if (g->combat_phase == COMBAT_HIT) {
        DrawText("HIT", SCREEN_W / 2 - MeasureText("HIT", 16) / 2,
                 UI_TOPBAR_H + 8, 16, (Color){ 255, 120, 120, 255 });
    } else if (g->combat_phase == COMBAT_DEATH) {
        DrawText("KO", SCREEN_W / 2 - MeasureText("KO", 16) / 2,
                 UI_TOPBAR_H + 8, 16, (Color){ 255, 200, 80, 255 });
    } else if (g->residual_combat) {
        DrawText("BATTLE!", SCREEN_W / 2 - MeasureText("BATTLE!", 18) / 2,
                 UI_TOPBAR_H + UI_BATTLE_H / 2 - 8, 18, COL_ACCENT);
    }
}

static void DrawToolbarBtn(int x, int y, int w, const char *label, int enabled)
{
    Color fill = enabled ? (Color){ 24, 48, 34, 255 } : (Color){ 20, 36, 28, 255 };
    Color edge = enabled ? COL_LEAF : Fade(COL_LEAF, 0.35f);
    Color text = enabled ? COL_ACCENT : Fade(COL_ACCENT, 0.35f);
    DrawRectangle(x, y, w, 32, fill);
    DrawRectangleLinesEx((Rectangle){ (float)x, (float)y, (float)w, 32 }, 2, edge);
    DrawText(label, x + (w - MeasureText(label, 14)) / 2, y + 9, 14, text);
}

static void DrawBoardFrame(int ox, int oy)
{
    int frame = 14;
    int x = ox - frame;
    int y = oy - frame;
    int w = BOARD_PX + frame * 2;
    int h = BOARD_PX + frame * 2;
    DrawRectangle(x + 3, y + 4, w, h, Fade(BLACK, 0.35f));
    DrawRectangle(x, y, w, h, COL_WOOD_DK);
    DrawRectangle(x + 3, y + 3, w - 6, h - 6, COL_WOOD);
    DrawRectangle(ox - 2, oy - 2, BOARD_PX + 4, BOARD_PX + 4, (Color){ 28, 70, 45, 255 });
    DrawLeaf(x + 8, y + 8, -40, COL_LEAF);
    DrawLeaf(x + 18, y + 4, 10, COL_LEAF_DK);
    DrawLeaf(x + w - 10, y + 10, 200, COL_LEAF);
    DrawLeaf(x + 10, y + h - 8, 80, COL_LEAF);
    DrawLeaf(x + w - 14, y + h - 10, 140, COL_LEAF_DK);
}

static void DrawBoard(Game *g)
{
    int r, c;
    int ox = BoardOriginX();
    int oy = BoardOriginY();
    int cs = BOARD_PX / BOARD_N;
    static const char *cols = "ABCDEFGH";

    DrawBoardFrame(ox, oy);
    DrawRectangle(ox, oy, BOARD_PX, BOARD_PX, COL_BOARD);

    for (r = 0; r < BOARD_N; r++) {
        for (c = 0; c < BOARD_N; c++) {
            int x = ox + c * cs;
            int y = oy + r * cs;
            int cx = x + cs / 2;
            int cy = y + cs / 2;
            int rad = cs / 2 - 5;
            Color cell = ((r + c) & 1) ? COL_CELL_A : COL_CELL_B;
            FlipAnim *fa;
            DrawRectangle(x + 1, y + 1, cs - 2, cs - 2, cell);

            if (!g->animating && g->scene == SCENE_GAME && !g->board_over &&
                g->current == CELL_PLAYER && g->legal[r][c]) {
                DrawDashedRect(x + 4, y + 4, cs - 8, cs - 8, COL_ACCENT);
            }

            fa = g->animating ? FindFlip(g, r, c) : NULL;
            if (fa && (fa->delay > 0 || fa->t < 1.0f || !fa->applied)) {
                DrawFlippingStone(g, cx, cy, rad, fa);
            } else if (g->board[r][c] == CELL_PLAYER) {
                DrawStone(cx, cy, rad, CellIsTeal(g, CELL_PLAYER));
            } else if (g->board[r][c] == CELL_ENEMY) {
                DrawStone(cx, cy, rad, CellIsTeal(g, CELL_ENEMY));
            }

            if (!g->animating && g->hover_r == r && g->hover_c == c && g->legal[r][c] &&
                g->current == CELL_PLAYER) {
                DrawRectangle(x + 1, y + 1, cs - 2, cs - 2, Fade(COL_ACCENT, 0.15f));
            }
        }
    }

    for (c = 0; c < BOARD_N; c++) {
        char buf[2] = { cols[c], 0 };
        DrawText(buf, ox + c * cs + cs / 2 - 4, oy - 12, 10, Fade(WHITE, 0.7f));
    }
    for (r = 0; r < BOARD_N; r++) {
        char buf[4];
        sprintf(buf, "%d", r + 1);
        DrawText(buf, ox - 12, oy + r * cs + cs / 2 - 5, 10, Fade(WHITE, 0.7f));
    }

    /* flip count popup */
    if (g->popup_timer > 0 && g->last_flip_total > 0) {
        char msg[32];
        float a = g->popup_timer / POPUP_DUR;
        int py = oy - 28 - (int)((1.0f - a) * 12);
        sprintf(msg, "+%d FLIP", g->last_flip_total);
        DrawRectangle(ox + BOARD_PX / 2 - 50, py - 2, 100, 22, Fade(BLACK, 0.55f * a));
        DrawText(msg, ox + BOARD_PX / 2 - MeasureText(msg, 18) / 2, py, 18, Fade(COL_ACCENT, a));
    }
}

void Game_Update(Game *g)
{
    Vector2 m = GetMousePosition();
    int r, c;

    if (g->scene == SCENE_TITLE) {
        Vector2 m = GetMousePosition();
        int mx = (int)m.x, my = (int)m.y;
        /* teal stone hitbox */
        int teal_x = 150, pink_x = 330, stone_y = 370, stone_r = 36;
        int easy_x = 100, hard_x = 260, diff_y = 470, diff_w = 120, diff_h = 36;
        int start_x = SCREEN_W / 2 - 70, start_y = 530, start_w = 140, start_h = 40;
        if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
            int dx = mx - teal_x, dy = my - stone_y;
            if (dx * dx + dy * dy <= stone_r * stone_r) g->player_is_teal = 1;
            dx = mx - pink_x; dy = my - stone_y;
            if (dx * dx + dy * dy <= stone_r * stone_r) g->player_is_teal = 0;
            if (mx >= easy_x && mx < easy_x + diff_w && my >= diff_y && my < diff_y + diff_h)
                g->difficulty = DIFF_EASY;
            if (mx >= hard_x && mx < hard_x + diff_w && my >= diff_y && my < diff_y + diff_h)
                g->difficulty = DIFF_HARD;
            if (mx >= start_x && mx < start_x + start_w && my >= start_y && my < start_y + start_h) {
                ResetBoard(g);
                g->scene = SCENE_GAME;
            }
        }
        if (IsKeyPressed(KEY_ENTER) || IsKeyPressed(KEY_SPACE)) {
            ResetBoard(g);
            g->scene = SCENE_GAME;
        }
        if (IsKeyPressed(KEY_LEFT) || IsKeyPressed(KEY_A)) g->player_is_teal = 1;
        if (IsKeyPressed(KEY_RIGHT) || IsKeyPressed(KEY_D)) g->player_is_teal = 0;
        if (IsKeyPressed(KEY_ONE) || IsKeyPressed(KEY_UP)) g->difficulty = DIFF_EASY;
        if (IsKeyPressed(KEY_TWO) || IsKeyPressed(KEY_DOWN)) g->difficulty = DIFF_HARD;
        return;
    }

    if (g->scene == SCENE_RESULT) {
        if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) || IsKeyPressed(KEY_ENTER) || IsKeyPressed(KEY_SPACE)) {
            g->scene = SCENE_TITLE;
        }
        return;
    }

    if (g->animating) {
        UpdateFlipAnim(g);
        return;
    }

    if (g->combat_phase != COMBAT_IDLE) {
        UpdateCombatAnim(g);
        return;
    }

    if (g->residual_combat) {
        g->combat_timer -= GetFrameTime();
        if (g->combat_timer <= 0)
            StartCombatRound(g, COMBAT_NEXT_RESIDUAL);
        return;
    }

    g->hover_r = g->hover_c = -1;
    if (CellAt((int)m.x, (int)m.y, &r, &c)) {
        g->hover_r = r;
        g->hover_c = c;
    }

    if (g->current == CELL_PLAYER && !g->board_over) {
        int skip_x = 12;
        int skip_y = UI_TOPBAR_H + UI_BATTLE_H + 6;
        int skip_w = 64;
        int skip_h = 32;
        int mx = (int)m.x;
        int my = (int)m.y;
        int hit_skip = mx >= skip_x && mx < skip_x + skip_w && my >= skip_y && my < skip_y + skip_h;

        if (IsKeyPressed(KEY_P) || IsKeyPressed(KEY_S))
            PlayerSkipTurn(g);
        else if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
            if (hit_skip)
                PlayerSkipTurn(g);
            else if (CellAt(mx, my, &r, &c) && g->legal[r][c])
                PlaceStone(g, r, c);
        }
    }

    if (g->scene == SCENE_GAME && !g->board_over && !g->animating &&
        g->combat_phase == COMBAT_IDLE && !g->residual_combat &&
        g->current == CELL_ENEMY)
        AiMove(g);
}

void Game_Draw(Game *g)
{
    BeginDrawing();
    ClearBackground(COL_BG);

    if (g->scene == SCENE_TITLE) {
        int teal_x = 150, pink_x = 330, stone_y = 370;
        int easy_x = 100, hard_x = 260, diff_y = 470, diff_w = 120, diff_h = 36;
        int start_x = SCREEN_W / 2 - 70, start_y = 530;
        int easy_on = (g->difficulty == DIFF_EASY);
        int hard_on = (g->difficulty == DIFF_HARD);
        DrawGroundBackdrop();
        DrawRectangle(0, 0, SCREEN_W, SCREEN_H, Fade(COL_TOPBAR, 0.55f));
        DrawText("GEL REVERSI", SCREEN_W / 2 - MeasureText("GEL REVERSI", 36) / 2, 180, 36, COL_ACCENT);
        DrawText("Choose your color", SCREEN_W / 2 - MeasureText("Choose your color", 18) / 2, 230, 18, WHITE);

        DrawStone(teal_x, stone_y, 32, 1);
        DrawStone(pink_x, stone_y, 32, 0);
        if (g->player_is_teal) {
            DrawCircleLines(teal_x, stone_y, 40, COL_ACCENT);
            DrawCircleLines(teal_x, stone_y, 42, COL_ACCENT);
            DrawText("YOU", teal_x - MeasureText("YOU", 16) / 2, stone_y + 48, 16, COL_ACCENT);
            DrawText("AI", pink_x - MeasureText("AI", 16) / 2, stone_y + 48, 16, Fade(WHITE, 0.7f));
        } else {
            DrawCircleLines(pink_x, stone_y, 40, COL_ACCENT);
            DrawCircleLines(pink_x, stone_y, 42, COL_ACCENT);
            DrawText("AI", teal_x - MeasureText("AI", 16) / 2, stone_y + 48, 16, Fade(WHITE, 0.7f));
            DrawText("YOU", pink_x - MeasureText("YOU", 16) / 2, stone_y + 48, 16, COL_ACCENT);
        }

        DrawText("Difficulty", SCREEN_W / 2 - MeasureText("Difficulty", 16) / 2, 440, 16, Fade(WHITE, 0.85f));
        DrawRectangle(easy_x, diff_y, diff_w, diff_h, easy_on ? (Color){ 40, 90, 55, 255 } : (Color){ 24, 48, 34, 255 });
        DrawRectangleLinesEx((Rectangle){ (float)easy_x, (float)diff_y, (float)diff_w, (float)diff_h }, 2,
                             easy_on ? COL_ACCENT : COL_LEAF);
        DrawText("EASY", easy_x + (diff_w - MeasureText("EASY", 18)) / 2, diff_y + 9, 18,
                 easy_on ? COL_ACCENT : WHITE);
        DrawRectangle(hard_x, diff_y, diff_w, diff_h, hard_on ? (Color){ 40, 90, 55, 255 } : (Color){ 24, 48, 34, 255 });
        DrawRectangleLinesEx((Rectangle){ (float)hard_x, (float)diff_y, (float)diff_w, (float)diff_h }, 2,
                             hard_on ? COL_ACCENT : COL_LEAF);
        DrawText("HARD", hard_x + (diff_w - MeasureText("HARD", 18)) / 2, diff_y + 9, 18,
                 hard_on ? COL_ACCENT : WHITE);

        DrawRectangle(start_x, start_y, 140, 40, (Color){ 40, 90, 55, 255 });
        DrawRectangleLinesEx((Rectangle){ (float)start_x, (float)start_y, 140, 40 }, 2, COL_LEAF);
        DrawText("START", start_x + (140 - MeasureText("START", 20)) / 2, start_y + 10, 20, WHITE);
        DrawText("1/2 difficulty  |  Enter to start",
                 SCREEN_W / 2 - MeasureText("1/2 difficulty  |  Enter to start", 12) / 2, 590, 12, Fade(WHITE, 0.65f));
        EndDrawing();
        return;
    }

    if (g->scene == SCENE_RESULT) {
        const char *msg = "DRAW";
        Color col = COL_ACCENT;
        char sub[64];
        CountUnits(g);
        if (g->result == RESULT_WIN) { msg = "YOU WIN"; col = g->player_is_teal ? COL_TEAM_P : COL_TEAM_E; }
        if (g->result == RESULT_LOSE) { msg = "YOU LOSE"; col = g->player_is_teal ? COL_TEAM_E : COL_TEAM_P; }
        DrawGroundBackdrop();
        DrawRectangle(0, 0, SCREEN_W, SCREEN_H, Fade(BLACK, 0.65f));
        DrawText(msg, SCREEN_W / 2 - MeasureText(msg, 40) / 2, 300, 40, col);
        sprintf(sub, "Units you %d  :  AI %d", g->player_units, g->enemy_units);
        DrawText(sub, SCREEN_W / 2 - MeasureText(sub, 18) / 2, 360, 18, WHITE);
        DrawText("Click for title", SCREEN_W / 2 - MeasureText("Click for title", 16) / 2, 420, 16, Fade(WHITE, 0.8f));
        EndDrawing();
        return;
    }

    DrawRectangle(0, 0, SCREEN_W, UI_TOPBAR_H, COL_TOPBAR);
    DrawCircle(18, UI_TOPBAR_H / 2, 8, g->player_is_teal ? COL_TEAM_P : COL_TEAM_E);
    DrawText("GEL REVERSI", 32, 12, 16, WHITE);
    {
        const char *turn;
        Color tc;
        if (g->combat_phase == COMBAT_ATTACK) {
            turn = "ATTACK!";
            tc = COL_ACCENT;
        } else if (g->combat_phase == COMBAT_HIT) {
            turn = "HIT!";
            tc = (Color){ 255, 140, 140, 255 };
        } else if (g->combat_phase == COMBAT_DEATH) {
            turn = "KO!";
            tc = (Color){ 255, 200, 80, 255 };
        } else if (g->residual_combat) {
            turn = "BATTLE...";
            tc = COL_ACCENT;
        } else if (g->animating) {
            turn = (g->mover_side == CELL_PLAYER) ? "FLIP..." : "AI FLIP...";
            tc = COL_ACCENT;
        } else {
            turn = (g->current == CELL_PLAYER) ? "YOUR TURN" : "AI TURN";
            tc = (g->current == CELL_PLAYER) ? COL_ACCENT : (g->player_is_teal ? COL_TEAM_E : COL_TEAM_P);
        }
        DrawText(turn, SCREEN_W / 2 - MeasureText(turn, 18) / 2, 11, 18, tc);
    }
    {
        char score[32];
        CountUnits(g);
        sprintf(score, "%d : %d", g->player_stones, g->enemy_stones);
        DrawText(score, SCREEN_W - 8 - MeasureText(score, 16), 12, 16, WHITE);
    }

    DrawBattle(g);

    DrawRectangle(0, UI_TOPBAR_H + UI_BATTLE_H, SCREEN_W, UI_TOOLBAR_H, COL_TOOLBAR);
    {
        int tb_y = UI_TOPBAR_H + UI_BATTLE_H + 6;
        int can_skip = !g->animating && g->combat_phase == COMBAT_IDLE && !g->residual_combat &&
                       g->current == CELL_PLAYER && !g->board_over;
        DrawToolbarBtn(12, tb_y, 64, "SKIP", can_skip);
        DrawToolbarBtn(SCREEN_W / 2 - 70, tb_y, 40, "x1", 1);
        DrawToolbarBtn(SCREEN_W / 2 - 20, tb_y, 40, "M", 1);
        DrawToolbarBtn(SCREEN_W / 2 + 30, tb_y, 40, "?", 1);
    }

    DrawBoard(g);
    DrawSummonFlies(g);
    EndDrawing();
}
