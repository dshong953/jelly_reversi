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

static const Color COL_BG        = { 18, 32, 24, 255 };
static const Color COL_TOPBAR    = { 28, 48, 36, 255 };
static const Color COL_TOOLBAR   = { 34, 56, 42, 255 };
static const Color COL_ACCENT    = { 255, 220, 70, 255 };
static const Color COL_WOOD      = { 74, 48, 28, 255 };
static const Color COL_WOOD_DK   = { 48, 30, 16, 255 };
static const Color COL_BOARD     = { 36, 92, 58, 255 };
static const Color COL_CELL_A    = { 42, 110, 68, 255 };
static const Color COL_CELL_B    = { 38, 100, 62, 255 };
static const Color COL_TEAM_P    = { 46, 196, 182, 255 };
static const Color COL_TEAM_P_HI = { 160, 245, 235, 255 };
static const Color COL_TEAM_P_SH = { 20, 110, 100, 255 };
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

static void FinishBoard(Game *g)
{
    g->board_over = 1;
    g->animating = 0;
    CountStones(g);
    if (g->player_stones > g->enemy_stones) g->result = RESULT_WIN;
    else if (g->player_stones < g->enemy_stones) g->result = RESULT_LOSE;
    else g->result = RESULT_DRAW;
    g->scene = SCENE_RESULT;
}

static void ClearAnim(Game *g)
{
    g->animating = 0;
    g->flip_count = 0;
    g->hold_timer = 0;
    g->pending_resolve = 0;
}

static void BeginFlipSequence(Game *g, int r, int c, Cell side)
{
    int d;
    float delay = 0.05f;

    ClearAnim(g);
    g->mover_side = side;
    g->board[r][c] = side;
    g->last_flip_total = 0;

    for (d = 0; d < 8; d++) {
        int flips = CountFlipsDir(g->board, r, c, d, side);
        int nr = r + DR[d];
        int nc = c + DC[d];
        int k;
        if (flips <= 0) continue;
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
    g->current = Opponent(g->mover_side);

    if (!HasAnyLegal(g, g->current)) {
        g->current = Opponent(g->current); /* pass */
        if (!HasAnyLegal(g, g->current)) {
            FinishBoard(g);
            return;
        }
    }
    RecomputeLegal(g);
    CountStones(g);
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
            g->hold_timer = TURN_HOLD;
        }
        return;
    }

    g->hold_timer -= dt;
    if (g->hold_timer <= 0) ResolveAfterAnim(g);
}

static void PlaceStone(Game *g, int r, int c)
{
    Cell side = g->current;
    if (g->animating) return;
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

    if (g->board_over || g->scene != SCENE_GAME) return;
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
        else RecomputeLegal(g);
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
    else RecomputeLegal(g);
}

static void PlayerSkipTurn(Game *g)
{
    if (g->board_over || g->scene != SCENE_GAME) return;
    if (g->animating) return;
    if (g->current != CELL_PLAYER) return;

    g->mover_side = CELL_PLAYER;
    g->current = CELL_ENEMY;
    memset(g->legal, 0, sizeof(g->legal));

    if (!HasAnyLegal(g, g->current)) {
        g->current = CELL_PLAYER;
        if (!HasAnyLegal(g, g->current)) {
            FinishBoard(g);
            return;
        }
    }
    RecomputeLegal(g);
    CountStones(g);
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

/* One large canopy mound with a few hand-placed highlight blobs */
static void DrawBigCanopy(int cx, int cy, int rw, int rh, Color dark, Color mid, Color lit)
{
    DrawEllipse(cx, cy, rw, rh, dark);
    DrawEllipse(cx - rw / 5, cy - rh / 5, rw * 3 / 4, rh * 3 / 4, mid);
    DrawEllipse(cx - rw / 3, cy - rh / 3, rw / 3, rh / 4, lit);
    DrawEllipse(cx + rw / 6, cy - rh / 8, rw / 4, rh / 5, MixRGB(mid, lit, 0.4f));
    /* uneven bottom scallops (unique per size, not a row) */
    DrawEllipse(cx - rw / 2, cy + rh / 3, rw / 3, rh / 3, dark);
    DrawEllipse(cx + rw / 3, cy + rh / 4, rw / 4, rh / 3, dark);
    DrawEllipse(cx, cy + rh / 2 - 4, rw / 5, rh / 4, mid);
}

static void DrawGrassTuft(int cx, int cy, int scale, Color a, Color b)
{
    DrawEllipse(cx, cy, 10 * scale / 10, 7 * scale / 10, a);
    DrawEllipse(cx - 6 * scale / 10, cy + 2, 7 * scale / 10, 5 * scale / 10, b);
    DrawEllipse(cx + 5 * scale / 10, cy + 1, 6 * scale / 10, 5 * scale / 10, a);
    DrawRectangle(cx - 2, cy + 4, 3, 2, (Color){ 150, 150, 155, 255 });
}

static void DrawDirtPath(int y, int h)
{
    int x, py;
    Color deep = { 120, 80, 48, 255 };
    Color mid = { 150, 108, 64, 255 };
    Color lit = { 172, 130, 78, 255 };
    /* base fill with soft vertical gradient only — no tiled speckles */
    for (py = 0; py < h; py++) {
        float t = (float)py / (float)(h > 1 ? h - 1 : 1);
        Color row = MixRGB(MixRGB(deep, mid, 0.45f), MixRGB(mid, lit, 0.35f),
                           t < 0.5f ? t * 2.0f : (1.0f - t) * 2.0f);
        /* slight horizontal warmth shift, continuous not tiled */
        for (x = 0; x < SCREEN_W; x++) {
            float hx = (float)x / (float)SCREEN_W;
            float wobble = sinf(hx * 6.283f * 1.5f + (float)py * 0.03f) * 0.08f;
            DrawPixel(x, y + py, MixRGB(row, lit, 0.15f + wobble + hx * 0.05f));
        }
    }
    /* a handful of unique marks, not a pattern */
    DrawEllipse(70, y + h / 2, 18, 6, Fade(deep, 0.35f));
    DrawEllipse(210, y + h / 3, 28, 8, Fade(deep, 0.25f));
    DrawEllipse(340, y + h * 2 / 3, 22, 7, Fade(deep, 0.3f));
    DrawEllipse(420, y + h / 2 + 8, 14, 5, Fade(lit, 0.2f));
    DrawRectangle(95, y + 28, 3, 2, (Color){ 140, 140, 145, 255 });
    DrawRectangle(260, y + 55, 4, 2, (Color){ 135, 135, 140, 255 });
    DrawRectangle(380, y + 40, 3, 3, (Color){ 145, 145, 148, 255 });
}

static RenderTexture2D g_bg_rt;
static int g_bg_ready = 0;

static void EnsureBackdropCached(void)
{
    int path_y = 130;
    int path_h = 95;

    if (g_bg_ready) return;
    g_bg_rt = LoadRenderTexture(SCREEN_W, UI_BATTLE_H);
    BeginTextureMode(g_bg_rt);
    ClearBackground((Color){ 44, 96, 50, 255 });

    /* sky / light clearing — one soft gradient */
    {
        int py;
        for (py = 0; py < 120; py++) {
            Color c = MixRGB((Color){ 198, 180, 110, 255 }, (Color){ 150, 135, 78, 255 },
                             (float)py / 120.0f);
            DrawRectangle(0, py, SCREEN_W, 1, c);
        }
    }

    /* far dark canopy — one wide shape */
    DrawEllipse(SCREEN_W / 2, 8, 280, 36, (Color){ 22, 52, 28, 255 });

    /* three large unique foliage masses (left / center / right) */
    DrawBigCanopy(90, 55, 95, 55,
                  (Color){ 32, 78, 38, 255 },
                  (Color){ 50, 108, 52, 255 },
                  (Color){ 78, 140, 70, 255 });
    DrawBigCanopy(250, 48, 120, 62,
                  (Color){ 28, 70, 34, 255 },
                  (Color){ 48, 104, 50, 255 },
                  (Color){ 72, 136, 68, 255 });
    DrawBigCanopy(410, 58, 100, 50,
                  (Color){ 34, 82, 40, 255 },
                  (Color){ 54, 114, 56, 255 },
                  (Color){ 80, 144, 72, 255 });
    /* one overlapping mid clump for depth */
    DrawBigCanopy(170, 70, 70, 40,
                  (Color){ 40, 92, 44, 255 },
                  (Color){ 60, 122, 58, 255 },
                  (Color){ 88, 150, 78, 255 });

    /* upper grass edge — few large tufts, different sizes */
    DrawGrassTuft(40, path_y - 6, 14, (Color){ 64, 132, 64, 255 }, (Color){ 46, 108, 50, 255 });
    DrawGrassTuft(110, path_y - 4, 11, (Color){ 70, 140, 70, 255 }, (Color){ 50, 112, 52, 255 });
    DrawGrassTuft(190, path_y - 8, 16, (Color){ 58, 128, 60, 255 }, (Color){ 44, 100, 48, 255 });
    DrawGrassTuft(280, path_y - 5, 12, (Color){ 72, 144, 72, 255 }, (Color){ 52, 114, 54, 255 });
    DrawGrassTuft(360, path_y - 7, 15, (Color){ 62, 134, 62, 255 }, (Color){ 48, 106, 50, 255 });
    DrawGrassTuft(440, path_y - 4, 13, (Color){ 68, 138, 68, 255 }, (Color){ 50, 110, 52, 255 });

    DrawDirtPath(path_y, path_h);

    /* lower grass edge — different placement than top */
    DrawGrassTuft(55, path_y + path_h + 6, 13, (Color){ 60, 130, 60, 255 }, (Color){ 44, 104, 48, 255 });
    DrawGrassTuft(150, path_y + path_h + 4, 15, (Color){ 70, 142, 70, 255 }, (Color){ 52, 116, 54, 255 });
    DrawGrassTuft(240, path_y + path_h + 8, 12, (Color){ 56, 126, 58, 255 }, (Color){ 42, 100, 46, 255 });
    DrawGrassTuft(330, path_y + path_h + 5, 16, (Color){ 66, 136, 66, 255 }, (Color){ 48, 108, 50, 255 });
    DrawGrassTuft(420, path_y + path_h + 7, 14, (Color){ 72, 146, 72, 255 }, (Color){ 54, 118, 56, 255 });

    /* ground fill below */
    DrawRectangle(0, path_y + path_h + 14, SCREEN_W, UI_BATTLE_H - (path_y + path_h + 14),
                  (Color){ 48, 102, 52, 255 });

    DrawRectangle(SCREEN_W / 2 - 100, UI_BATTLE_H / 2 + 36, 200, 20, Fade(BLACK, 0.35f));
    DrawText("BATTLE (Phase 2)", SCREEN_W / 2 - MeasureText("BATTLE (Phase 2)", 14) / 2,
             UI_BATTLE_H / 2 + 40, 14, Fade(WHITE, 0.75f));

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

    if (g->scene == SCENE_GAME && !g->board_over && !g->animating && g->current == CELL_ENEMY)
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
        if (g->result == RESULT_WIN) { msg = "YOU WIN"; col = g->player_is_teal ? COL_TEAM_P : COL_TEAM_E; }
        if (g->result == RESULT_LOSE) { msg = "YOU LOSE"; col = g->player_is_teal ? COL_TEAM_E : COL_TEAM_P; }
        DrawGroundBackdrop();
        DrawRectangle(0, 0, SCREEN_W, SCREEN_H, Fade(BLACK, 0.65f));
        DrawText(msg, SCREEN_W / 2 - MeasureText(msg, 40) / 2, 300, 40, col);
        sprintf(sub, "You %d  :  AI %d", g->player_stones, g->enemy_stones);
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
        if (g->animating) {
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
        sprintf(score, "%d : %d", g->player_stones, g->enemy_stones);
        DrawText(score, SCREEN_W - 8 - MeasureText(score, 16), 12, 16, WHITE);
    }

    DrawGroundBackdrop();

    DrawRectangle(0, UI_TOPBAR_H + UI_BATTLE_H, SCREEN_W, UI_TOOLBAR_H, COL_TOOLBAR);
    {
        int tb_y = UI_TOPBAR_H + UI_BATTLE_H + 6;
        int can_skip = !g->animating && g->current == CELL_PLAYER && !g->board_over;
        DrawToolbarBtn(12, tb_y, 64, "SKIP", can_skip);
        DrawToolbarBtn(SCREEN_W / 2 - 70, tb_y, 40, "x1", 1);
        DrawToolbarBtn(SCREEN_W / 2 - 20, tb_y, 40, "M", 1);
        DrawToolbarBtn(SCREEN_W / 2 + 30, tb_y, 40, "?", 1);
    }

    DrawBoard(g);
    EndDrawing();
}
