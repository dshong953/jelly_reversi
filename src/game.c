#include "game.h"
#include "audio.h"
#include "tutorial_font.h"
#include "tutorial_text.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

static const int DR[8] = { -1, -1, 0, 1, 1, 1, 0, -1 };
static const int DC[8] = { 0, 1, 1, 1, 0, -1, -1, -1 };

static const float FLIP_DUR = 0.22f;
static const float FLIP_STAGGER = 0.07f;
static const float TURN_HOLD = 0.45f;
static const float POPUP_DUR = 1.15f;
static const float POPUP_FADE_DUR = 0.22f;
static const float COMBAT_GAP = 0.55f;
static const float COMBAT_ATK_DUR = 0.42f;
static const float COMBAT_HIT_DUR = 0.50f;
static const float COMBAT_DEATH_DUR = 0.58f;
static const float SUMMON_FLY_DUR = 0.48f;
static const float SUMMON_FLY_STAGGER = 0.05f;
static const float SHIELD_FX_DUR = 0.85f;
static const float LVUP_FX_DUR = 1.0f;
static const float HEAL_FX_DUR = 0.75f;
static const float POISON_TICK_FX_DUR = 0.70f;
static const int LAYOUT_SOFT_CAP = 4; /* beyond this, allow tighter / overlap */

/* Dev: number keys 1-7 grant items to first alive player unit. Set 0 before release. */
#ifndef DEBUG_ITEMS
#define DEBUG_ITEMS 0
#endif
#ifndef DEBUG_SKIP_RESULT
#define DEBUG_SKIP_RESULT 0   /* Dev: 0 key jumps to result. Set 0 before release. */
#endif

enum {
    JELLY_COLOR_NORMAL = 0,
    JELLY_COLOR_POISON = 1,
    JELLY_COLOR_GOLD = 2
};

static void BeginSummonFly(Game *g);
static int UpdateSummonFly(Game *g);
static void DrawSummonFlies(const Game *g);
static void UnitDisplayPos(int side_idx, int order, int count, int *out_x, int *out_y);
static void LayoutByLevelCenterOut(const int *levels, const int *seqs, int n, int *out_slot);
static void RefreshItemMarks(Game *g);
static void CollectItemPickup(Game *g, int r, int c, int flip_dir);
static int ApplyDamage(Unit *u, int dmg);
static void TickUnitFx(Game *g, float dt);
static void TickBoardEdgeFx(Game *g, float dt);
static void DrawReversiWinBonusVfx(const Game *g);
static void DrawReversiWinBonusBanner(const Game *g);
static void SetUnitStats(Unit *u, int level);
static void ReseedGameRng(void);
static void ShuffleInts(int *arr, int n);
static void CalcLv6MergeGain(int hp, int max_hp, int incoming_lv, int *hp_gain, int *shield_gain);
static void DrawItemPictogram(ItemId type, int cx, int cy, float s, float alpha);
static void DrawMuteIcon(int cx, int cy, int muted);
static void DrawFocusReticle(int cx, int cy, int hw, int hh);
static void DrawBoardFrame(int ox, int oy);
static int BuildSideLayout(const Game *g, int side_idx, int *out_lane);
static int EnemyLaneAtPoint(const Game *g, int mx, int my);
static void TryFocusTargetInput(Game *g, Vector2 m);
static void HandleToolbarInput(Game *g, Vector2 m);
static void HelpSetPage(Game *g, int page);
static void HelpOverlayHandleInput(Game *g, Vector2 m);
static void DrawHelpOverlay(const Game *g);
static Rectangle TitleMuteRect(void);
static void ToggleGameMute(Game *g);
static void DrawToolbarBtn(int x, int y, int w, const char *label, int enabled, int battle_skip);
static void JellyDrawExtents(int level, float scale_mul, int *half_w, int *half_h);

static int JellyShowsPoisonTint(const Game *g, int side_idx, int lane, uint8_t items)
{
    int i;

    if (!(items & ITEM_MASK_POISON))
        return 0;
    if (g->combat_queue_n <= 0)
        return 1;
    /* Keep purple tint through the lunge; hide once the strike leaves COMBAT_ATTACK */
    if (g->combat_phase == COMBAT_ATTACK &&
        g->combat_atk_side == side_idx && g->combat_atk_lane == lane)
        return 1;
    for (i = 0; i < g->combat_queue_i; i++) {
        if (g->combat_queue_side[i] == side_idx && g->combat_queue_lane[i] == lane)
            return 0;
    }
    return 1;
}

static int JellyBodyColorMode(const Game *g, int side_idx, int lane, int invuln, uint8_t items)
{
    if (invuln)
        return JELLY_COLOR_GOLD;
    if (JellyShowsPoisonTint(g, side_idx, lane, items))
        return JELLY_COLOR_POISON;
    return JELLY_COLOR_NORMAL;
}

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
static const Color COL_GOLD_BODY = { 236, 190, 64, 255 };
static const Color COL_GOLD_HI   = { 255, 236, 150, 255 };
static const Color COL_GOLD_SH   = { 160, 110, 28, 255 };
static const Color COL_POISON_TX = { 180, 80, 220, 255 };
static const Color COL_POISON_BODY = { 178, 88, 218, 255 };
static const Color COL_POISON_HI = { 210, 145, 238, 255 };
static const Color COL_POISON_SH = { 140, 68, 188, 255 };
static const Color COL_HEAL_TX   = { 80, 220, 120, 255 };
static const Color COL_TITLE_DIFF_ON  = { 48, 88, 66, 255 };
static const Color COL_TITLE_DIFF_OFF = { 20, 36, 28, 255 };
static const Color COL_TITLE_DIFF_EDGE = { 62, 108, 72, 255 };
static const Color COL_TITLE_DIFF_EDGE_ON = { 88, 140, 98, 255 };
static const Color COL_TITLE_START    = { 196, 142, 32, 255 };
static const Color COL_TITLE_START_EDGE = { 255, 220, 70, 255 };
static const Color COL_DIFF_HARD_TX = { 255, 150, 130, 255 };

static Color DifficultyTextColor(int difficulty)
{
    if (difficulty == DIFF_HARD)
        return COL_DIFF_HARD_TX;
    return Fade(COL_ACCENT, 0.92f);
}

static void DrawShieldBubbleBehind(int cx, int cy, float alpha, int ox, int oy,
                                   int level, float scale_mul)
{
    Color fill = Fade((Color){ 170, 225, 255, 255 }, 0.38f * alpha);
    Color ring_o = Fade((Color){ 100, 195, 255, 255 }, 0.50f * alpha);
    Color ring_i = Fade((Color){ 230, 250, 255, 255 }, 0.42f * alpha);
    int hw, hh;
    int by;
    int rx, ry;

    (void)level;
    /* Fixed LV6 size for every unit; height matches jelly top..foot exactly. */
    JellyDrawExtents(6, scale_mul, &hw, &hh);
    by = cy + oy - hh + S(10);
    rx = hw + S(3);
    ry = hh;

    DrawEllipse(cx + ox, by, rx, ry, fill);
    DrawEllipseLines(cx + ox, by, rx + S(2), ry + S(2), ring_o);
    DrawEllipseLines(cx + ox, by, rx - S(2), ry - S(1), ring_i);
    DrawEllipseLines(cx + ox, by, rx - S(5), ry - S(4), Fade(ring_o, 0.55f * alpha));
}

static void DrawJellyItemIconsOverlay(int cx, int cy, int level, float alpha, int ox, int oy,
                                      uint8_t items)
{
    if (alpha <= 0.2f)
        return;

    if ((items & ITEM_MASK_AOE) || (items & ITEM_MASK_STUN)) {
        int by = cy + oy - S(30) - level * S(2) + 1;
        float bob = sinf((float)GetTime() * 5.0f) * (float)S(2);
        int has_aoe = (items & ITEM_MASK_AOE) != 0;
        int has_stun = (items & ITEM_MASK_STUN) != 0;
        int split = (has_aoe && has_stun) ? S(10) : 0;
        if (has_aoe)
            DrawItemPictogram(ITEM_AOE, cx + ox + split, by + (int)bob, 0.9f, alpha);
        if (has_stun)
            DrawItemPictogram(ITEM_STUN, cx + ox - split, by + (int)bob, 0.85f, alpha);
    }

    if (items & ITEM_MASK_HEAL) {
        char msg[8];
        sprintf(msg, "+%d", HEAL_AMOUNT);
        DrawText(msg, cx + ox + S(18), cy + oy - S(8), S(12), Fade(COL_HEAL_TX, 0.85f * alpha));
    }
}

/* Classic Othello square weights: corners high, X/C squares low (AI only). */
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

static int TeamLevelSum(const Game *g, int si)
{
    int sum = 0;
    int lane;

    for (lane = 0; lane < LANE_N; lane++) {
        const Unit *u = &g->lanes[si][lane];
        if (u->alive)
            sum += u->level;
    }
    return sum;
}

static int ReversiWinBonusAtk(const Game *g, int si)
{
    if (!g->residual_combat || g->board_edge_stone_wi < 0 || si != g->board_edge_stone_wi)
        return 0;
    return g->board_edge_atk;
}

static int ReversiWinBonusActiveSide(const Game *g)
{
    if (!g->residual_combat || g->board_edge_stone_wi < 0)
        return -1;
    return g->board_edge_stone_wi;
}

static int TeamAtkBonus(const Game *g, int si)
{
    if (!g->residual_combat || si < 0 || si > 1)
        return 0;
    return ReversiWinBonusAtk(g, si);
}

static int EffectiveAtk(const Game *g, int si, const Unit *u)
{
    if (!u)
        return 0;
    return u->atk + TeamAtkBonus(g, si);
}

static void InitReversiWinBonus(Game *g)
{
    int wi, gap, unit_weight, my_units, opp_units, lane, shield_each;

    g->board_edge_stone_wi = -1;
    g->board_edge_atk = 0;
    g->board_edge_fx_t = 0.0f;

    CountStones(g);
    if (g->player_stones > g->enemy_stones)
        g->board_edge_stone_wi = 0;
    else if (g->enemy_stones > g->player_stones)
        g->board_edge_stone_wi = 1;

    wi = g->board_edge_stone_wi;
    if (wi < 0)
        return;

    gap = TeamLevelSum(g, 1 - wi) - TeamLevelSum(g, wi);
    if (gap < 0)
        gap = 0;
    my_units = (wi == 0) ? g->player_units : g->enemy_units;
    opp_units = (wi == 0) ? g->enemy_units : g->player_units;
    unit_weight = opp_units - my_units;
    if (unit_weight < 1)
        unit_weight = 1;

    g->board_edge_atk = gap * unit_weight * BOARD_EDGE_ATK_NUM / BOARD_EDGE_ATK_DEN;
    if (g->board_edge_atk < BOARD_EDGE_ATK_MIN)
        g->board_edge_atk = BOARD_EDGE_ATK_MIN;

    shield_each = gap * BOARD_EDGE_SHIELD_NUM / BOARD_EDGE_SHIELD_DEN;
    if (shield_each > 0) {
        for (lane = 0; lane < LANE_N; lane++) {
            Unit *u = &g->lanes[wi][lane];
            if (!u->alive)
                continue;
            u->shield += shield_each;
            g->shield_fx_t[wi][lane] = SHIELD_FX_DUR;
        }
    }

    Audio_Play(SFX_FANFARE);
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
    memset(g->pending_item, 0, sizeof(g->pending_item));
    g->item_mark_n = 0;
    memset(g->item_marks, 0, sizeof(g->item_marks));
    memset(g->shield_fx_t, 0, sizeof(g->shield_fx_t));
    memset(g->lvup_fx_t, 0, sizeof(g->lvup_fx_t));
    memset(g->heal_fx_t, 0, sizeof(g->heal_fx_t));
    memset(g->poison_tick_fx_t, 0, sizeof(g->poison_tick_fx_t));
    g->do_summon = 0;
    g->residual_combat = 0;
    g->combat_fast_resolve = 0;
    g->combat_timer = 0;
    g->board_edge_stone_wi = -1;
    g->board_edge_atk = 0;
    g->board_edge_fx_t = 0.0f;
    g->combat_phase = COMBAT_IDLE;
    g->combat_next = COMBAT_NEXT_NONE;
    g->combat_anim_t = 0;
    g->combat_queue_n = 0;
    g->combat_queue_i = 0;
    g->combat_atk_side = g->combat_atk_lane = -1;
    g->combat_tgt_side = g->combat_tgt_lane = -1;
    g->combat_strike_dmg = 0;
    g->combat_tgt_hp_before = 0;
    g->combat_splash_n = 0;
    g->combat_blocked = 0;
    g->focus_lane = -1;
}

static unsigned ItemTypeToMask(ItemId type)
{
    switch (type) {
    case ITEM_POISON: return ITEM_MASK_POISON;
    case ITEM_STUN:   return ITEM_MASK_STUN;
    case ITEM_AOE:    return ITEM_MASK_AOE;
    case ITEM_LVUP:   return ITEM_MASK_LVUP;
    case ITEM_SHIELD: return ITEM_MASK_SHIELD;
    case ITEM_INVULN: return ITEM_MASK_INVULN;
    case ITEM_HEAL:   return ITEM_MASK_HEAL;
    default: return 0;
    }
}

/* Returns actual HP lost (0 if fully blocked / shielded). */
static int ApplyDamage(Unit *u, int dmg)
{
    int absorbed;
    if (!u || !u->alive || dmg <= 0) return 0;
    if (u->invuln) {
        u->invuln = 0;
        return 0;
    }
    if (u->shield > 0) {
        absorbed = dmg < u->shield ? dmg : u->shield;
        u->shield -= absorbed;
        dmg -= absorbed;
        if (u->shield < 0) u->shield = 0;
    }
    if (dmg <= 0) return 0;
    u->hp -= dmg;
    return dmg;
}

static void ApplyHeal(Unit *u, int amount)
{
    if (!u || !u->alive || amount <= 0) return;
    u->hp += amount;
    if (u->hp > u->max_hp) u->hp = u->max_hp;
}

enum {
    ITEM_SPAWN_COMMON = 0,
    ITEM_SPAWN_UNCOMMON = 1,
    ITEM_SPAWN_RARE = 2
};

static int ItemSpawnTier(ItemId id)
{
    switch (id) {
    case ITEM_POISON:
    case ITEM_STUN:
    case ITEM_SHIELD:
        return ITEM_SPAWN_COMMON;
    case ITEM_AOE:
    case ITEM_HEAL:
        return ITEM_SPAWN_UNCOMMON;
    case ITEM_INVULN:
    case ITEM_LVUP:
        return ITEM_SPAWN_RARE;
    default:
        return ITEM_SPAWN_COMMON;
    }
}

static int ItemSpawnWeight(ItemId id)
{
    switch (id) {
    case ITEM_POISON: return 22;
    case ITEM_STUN:   return 22;
    case ITEM_SHIELD: return 18;
    case ITEM_AOE:    return 14;
    case ITEM_HEAL:   return 22;
    case ITEM_INVULN: return 8;
    case ITEM_LVUP:   return 10;
    default:          return 0;
    }
}

static int MaxFlipsInLane(const Game *g, Cell side, int lane)
{
    int r, c, best = 0;
    for (r = 0; r < BOARD_N; r++) {
        for (c = 0; c < BOARD_N; c++) {
            int flips;
            if (!IsLegalMove(g->board, r, c, side)) continue;
            flips = CountFlipsDir(g->board, r, c, lane, side);
            if (flips > best) best = flips;
        }
    }
    return best;
}

static int LaneLvupViable(const Game *g, Cell side, int lane)
{
    int si = SideIndex(side);
    const Unit *u = &g->lanes[si][lane];
    int max_flip = MaxFlipsInLane(g, side, lane);
    int without, incoming, with;

    if (max_flip <= 0) return 0;
    if (max_flip > UNIT_LV_MAX) max_flip = UNIT_LV_MAX;

    if (u->alive) {
        if (u->level >= UNIT_LV_MAX) return 0;
        without = u->level + max_flip;
        if (without > UNIT_LV_MAX) without = UNIT_LV_MAX;
        incoming = max_flip + 1;
        if (incoming > UNIT_LV_MAX) incoming = UNIT_LV_MAX;
        with = u->level + incoming;
        if (with > UNIT_LV_MAX) with = UNIT_LV_MAX;
        return with > without;
    }
    return max_flip < UNIT_LV_MAX;
}

static ItemId RollItemTypeForLane(const Game *g, Cell side, int lane, unsigned exclude_mask)
{
    ItemId ids[ITEM_COUNT];
    int weights[ITEM_COUNT];
    int n = 0;
    int total = 0;
    int roll, acc, i;
    int si = SideIndex(side);
    const Unit *u = &g->lanes[si][lane];

#define ADD_ITEM(id) do { \
        unsigned bit = ItemTypeToMask(id); \
        if (bit && (exclude_mask & bit)) break; \
        ids[n] = (id); \
        weights[n] = ItemSpawnWeight(id); \
        total += weights[n]; \
        n++; \
    } while (0)

    ADD_ITEM(ITEM_POISON);
    ADD_ITEM(ITEM_STUN);
    ADD_ITEM(ITEM_SHIELD);
    ADD_ITEM(ITEM_AOE);
    if (u->alive) ADD_ITEM(ITEM_HEAL);
    ADD_ITEM(ITEM_INVULN);
    if (LaneLvupViable(g, side, lane)) ADD_ITEM(ITEM_LVUP);

#undef ADD_ITEM

    if (n <= 0 || total <= 0) return ITEM_NONE;
    roll = GetRandomValue(1, total);
    acc = 0;
    for (i = 0; i < n; i++) {
        acc += weights[i];
        if (roll <= acc) return ids[i];
    }
    return ids[n - 1];
}

static void ReseedGameRng(void)
{
    static unsigned int game_seq = 0;
    unsigned int seed = (unsigned int)time(NULL);

    game_seq++;
    seed ^= game_seq * 2654435761u;
    seed ^= (unsigned int)((uintptr_t)&seed);
    seed ^= (unsigned int)(GetTime() * 1000000.0);
    SetRandomSeed(seed);
}

static void ShuffleInts(int *arr, int n)
{
    int i;
    for (i = n - 1; i > 0; i--) {
        int j = GetRandomValue(0, i);
        int tmp = arr[i];
        arr[i] = arr[j];
        arr[j] = tmp;
    }
}

typedef struct {
    int r, c;
} MarkCand;

static int CollectLaneCandidates(const Game *g, Cell side, int lane, MarkCand *out, int max_n)
{
    int r, c, n = 0;
    /* Only stones that can be flipped in this direction (not empty placement cells). */
    for (r = 0; r < BOARD_N; r++) {
        for (c = 0; c < BOARD_N; c++) {
            int flips, k, nr, nc;
            if (!IsLegalMove(g->board, r, c, side)) continue;
            flips = CountFlipsDir(g->board, r, c, lane, side);
            if (flips <= 0) continue;
            nr = r + DR[lane];
            nc = c + DC[lane];
            for (k = 0; k < flips; k++) {
                if (n < max_n) {
                    out[n].r = nr;
                    out[n].c = nc;
                    n++;
                }
                nr += DR[lane];
                nc += DC[lane];
            }
        }
    }
    return n;
}

static void RefreshItemMarks(Game *g)
{
    Cell side = g->current;
    MarkCand chosen[LANE_N];
    ItemId types[LANE_N];
    int lanes_ok[LANE_N];
    int lane_order[LANE_N];
    int n_ok = 0;
    int lane, li, i, j;
    unsigned used_types = 0;

    g->item_mark_n = 0;
    memset(g->item_marks, 0, sizeof(g->item_marks));
    if (g->board_over || g->residual_combat) return;
    if (g->board_moves < 2) return;

    for (lane = 0; lane < LANE_N; lane++)
        lane_order[lane] = lane;
    ShuffleInts(lane_order, LANE_N);

    for (li = 0; li < LANE_N; li++) {
        MarkCand cands[64];
        int cn;
        MarkCand pick;
        ItemId type;
        unsigned lane_exclude;

        lane = lane_order[li];

        /* Skip lanes with no flips this turn */
        if (MaxFlipsInLane(g, side, lane) <= 0) continue;

        cn = CollectLaneCandidates(g, side, lane, cands, 64);
        if (cn <= 0) continue;
        pick = cands[GetRandomValue(0, cn - 1)];
        if (GetRandomValue(1, 100) > ITEM_MARK_CHANCE) continue;
        /* No duplicate item types among marks this refresh (one line / board). */
        lane_exclude = used_types;
        {
            const Unit *u = &g->lanes[SideIndex(side)][lane];
            if (u->alive)
                lane_exclude |= (unsigned)(u->items & ITEM_MASK_ATTACH);
        }
        type = RollItemTypeForLane(g, side, lane, lane_exclude);
        if (type == ITEM_NONE) continue;
        chosen[n_ok] = pick;
        types[n_ok] = type;
        lanes_ok[n_ok] = lane;
        used_types |= ItemTypeToMask(type);
        n_ok++;
    }

    /* Cap at 2: drop lowest item-tier marks first (Common before Rare) */
    while (n_ok > MAX_ITEM_MARKS) {
        int min_tier = 999;
        int tie_n = 0;
        int tie_idx[LANE_N];
        int rm;
        int tier_i;

        for (i = 0; i < n_ok; i++) {
            tier_i = ItemSpawnTier(types[i]);
            if (tier_i < min_tier)
                min_tier = tier_i;
        }
        for (i = 0; i < n_ok; i++) {
            if (ItemSpawnTier(types[i]) == min_tier)
                tie_idx[tie_n++] = i;
        }
        rm = tie_idx[GetRandomValue(0, tie_n - 1)];
        for (j = rm; j < n_ok - 1; j++) {
            chosen[j] = chosen[j + 1];
            types[j] = types[j + 1];
            lanes_ok[j] = lanes_ok[j + 1];
        }
        n_ok--;
    }

    for (i = 0; i < n_ok; i++) {
        ItemMark *m;
        int dup = 0;
        int k;
        /* One mark per board cell (same stone must not bind two spawn lanes) */
        for (k = 0; k < g->item_mark_n; k++) {
            if (g->item_marks[k].active &&
                g->item_marks[k].r == chosen[i].r &&
                g->item_marks[k].c == chosen[i].c) {
                dup = 1;
                break;
            }
        }
        if (dup) continue;
        m = &g->item_marks[g->item_mark_n++];
        m->active = 1;
        m->r = chosen[i].r;
        m->c = chosen[i].c;
        m->lane = lanes_ok[i];
        m->type = types[i];
    }
}

/* flip_dir: direction that flipped this stone (-1 = placement cell / unknown).
 * Items always attach to the summon lane that actually flipped the mark.
 * Same item type never stacks twice on one lane from one pickup. */
static void CollectItemPickup(Game *g, int r, int c, int flip_dir)
{
    int i;
    for (i = 0; i < g->item_mark_n; i++) {
        ItemMark *m = &g->item_marks[i];
        int dest;
        unsigned bit;
        if (!m->active) continue;
        if (m->r != r || m->c != c) continue;
        dest = flip_dir;
        if (dest < 0 || dest >= LANE_N) dest = m->lane;
        bit = ItemTypeToMask(m->type);
        if (dest >= 0 && dest < LANE_N && bit != 0) {
            int si = SideIndex(g->mover_side);
            const Unit *u = &g->lanes[si][dest];
            unsigned already = g->pending_item[dest];
            if (u->alive)
                already |= (unsigned)(u->items & ITEM_MASK_ATTACH);
            if (!(already & bit))
                g->pending_item[dest] |= (uint8_t)bit;
        }
        m->active = 0;
    }
}

static void PreviewHoverPickup(const Game *g, int r, int c, Cell side, uint8_t out_item[LANE_N])
{
    int d, k, i;
    int si = SideIndex(side);

    memset(out_item, 0, LANE_N * sizeof(uint8_t));

    for (i = 0; i < g->item_mark_n; i++) {
        const ItemMark *m = &g->item_marks[i];
        int dest;
        unsigned bit, already;
        if (!m->active) continue;
        if (m->r != r || m->c != c) continue;
        dest = m->lane;
        bit = ItemTypeToMask(m->type);
        if (dest < 0 || dest >= LANE_N || bit == 0) continue;
        already = out_item[dest];
        if (g->lanes[si][dest].alive)
            already |= (unsigned)(g->lanes[si][dest].items & ITEM_MASK_ATTACH);
        if (!(already & bit))
            out_item[dest] |= (uint8_t)bit;
    }

    for (d = 0; d < LANE_N; d++) {
        int flips = CountFlipsDir(g->board, r, c, d, side);
        int nr = r + DR[d];
        int nc = c + DC[d];
        if (flips <= 0) continue;
        for (k = 0; k < flips; k++) {
            for (i = 0; i < g->item_mark_n; i++) {
                const ItemMark *m = &g->item_marks[i];
                unsigned bit, already;
                if (!m->active) continue;
                if (m->r != nr || m->c != nc) continue;
                bit = ItemTypeToMask(m->type);
                if (bit == 0) continue;
                already = out_item[d];
                if (g->lanes[si][d].alive)
                    already |= (unsigned)(g->lanes[si][d].items & ITEM_MASK_ATTACH);
                if (!(already & bit))
                    out_item[d] |= (uint8_t)bit;
            }
            nr += DR[d];
            nc += DC[d];
        }
    }

    for (d = 0; d < LANE_N; d++) {
        if ((out_item[d] & ITEM_MASK_HEAL) && !g->lanes[si][d].alive)
            out_item[d] &= (uint8_t)~ITEM_MASK_HEAL;
    }
}

static void TickUnitFx(Game *g, float dt)
{
    int s, lane;
    for (s = 0; s < 2; s++) {
        for (lane = 0; lane < LANE_N; lane++) {
            if (g->shield_fx_t[s][lane] > 0) {
                g->shield_fx_t[s][lane] -= dt;
                if (g->shield_fx_t[s][lane] < 0) g->shield_fx_t[s][lane] = 0;
            }
            if (g->lvup_fx_t[s][lane] > 0) {
                g->lvup_fx_t[s][lane] -= dt;
                if (g->lvup_fx_t[s][lane] < 0) g->lvup_fx_t[s][lane] = 0;
            }
            if (g->heal_fx_t[s][lane] > 0) {
                g->heal_fx_t[s][lane] -= dt;
                if (g->heal_fx_t[s][lane] < 0) g->heal_fx_t[s][lane] = 0;
            }
            if (g->poison_tick_fx_t[s][lane] > 0) {
                g->poison_tick_fx_t[s][lane] -= dt;
                if (g->poison_tick_fx_t[s][lane] < 0) g->poison_tick_fx_t[s][lane] = 0;
            }
        }
    }
}

static void ApplyLaneItems(Game *g, int si, int lane, uint8_t mask, int merge_heal_fx)
{
    Unit *u = &g->lanes[si][lane];
    uint8_t applied;
    if (!u->alive || mask == 0) return;

    applied = (uint8_t)(mask & (ITEM_MASK_SHIELD | ITEM_MASK_HEAL | ITEM_MASK_INVULN |
                                 ITEM_MASK_POISON | ITEM_MASK_STUN | ITEM_MASK_AOE));

    if (mask & ITEM_MASK_SHIELD) {
        u->shield = SHIELD_AMOUNT;
        g->shield_fx_t[si][lane] = SHIELD_FX_DUR;
    }
    if (mask & ITEM_MASK_HEAL) {
        if (merge_heal_fx) {
            ApplyHeal(u, HEAL_AMOUNT);
            g->heal_fx_t[si][lane] = HEAL_FX_DUR;
        } else {
            applied = (uint8_t)(applied & (uint8_t)~ITEM_MASK_HEAL);
        }
    }
    if (mask & ITEM_MASK_INVULN)
        u->invuln = 1;
    if (mask & ITEM_MASK_POISON)
        u->items |= ITEM_MASK_POISON;
    if (mask & ITEM_MASK_STUN)
        u->items |= ITEM_MASK_STUN;
    if (mask & ITEM_MASK_AOE)
        u->items |= ITEM_MASK_AOE;

    if (applied && !g->combat_fast_resolve)
        Audio_Play(SFX_ITEM_APPLY);
}

#if DEBUG_ITEMS
/* First alive player unit by spawn order; -1 if none. */
static int DebugFirstPlayerLane(const Game *g)
{
    int best = -1;
    int best_seq = 0;
    int lane;
    for (lane = 0; lane < LANE_N; lane++) {
        const Unit *u = &g->lanes[0][lane];
        if (!u->alive) continue;
        if (best < 0 || u->spawn_seq < best_seq) {
            best = lane;
            best_seq = u->spawn_seq;
        }
    }
    return best;
}

static void DebugSpawnMarkOnStone(Game *g, ItemId type, int prefer_lane)
{
    MarkCand cands[64];
    int cn = 0;
    int lane = prefer_lane;
    int pick_i, i;
    ItemMark *slot = NULL;
    Cell side = g->current;

    if (lane >= 0 && lane < LANE_N)
        cn = CollectLaneCandidates(g, side, lane, cands, 64);
    if (cn <= 0) {
        for (lane = 0; lane < LANE_N; lane++) {
            if (MaxFlipsInLane(g, side, lane) <= 0) continue;
            cn = CollectLaneCandidates(g, side, lane, cands, 64);
            if (cn > 0) break;
        }
    }
    if (cn <= 0) {
        /* Fallback: any occupied stone so hotkey icon is always visible */
        int r, c;
        cn = 0;
        lane = (prefer_lane >= 0) ? prefer_lane : 0;
        for (r = 0; r < BOARD_N && cn < 64; r++) {
            for (c = 0; c < BOARD_N && cn < 64; c++) {
                if (g->board[r][c] == CELL_EMPTY) continue;
                cands[cn].r = r;
                cands[cn].c = c;
                cn++;
            }
        }
    }
    if (cn <= 0) return;

    /* Prefer a stone that does not already have an active mark */
    pick_i = GetRandomValue(0, cn - 1);
    for (i = 0; i < cn; i++) {
        int idx = (pick_i + i) % cn;
        int taken = 0;
        int mi;
        for (mi = 0; mi < g->item_mark_n; mi++) {
            if (g->item_marks[mi].active &&
                g->item_marks[mi].r == cands[idx].r &&
                g->item_marks[mi].c == cands[idx].c) {
                taken = 1;
                break;
            }
        }
        if (!taken) {
            pick_i = idx;
            break;
        }
    }

    for (i = 0; i < g->item_mark_n; i++) {
        if (!g->item_marks[i].active) {
            slot = &g->item_marks[i];
            break;
        }
    }
    if (!slot) {
        if (g->item_mark_n < MAX_ITEM_MARKS) {
            slot = &g->item_marks[g->item_mark_n++];
        } else {
            slot = &g->item_marks[0]; /* overwrite oldest */
        }
    }

    slot->active = 1;
    slot->r = cands[pick_i].r;
    slot->c = cands[pick_i].c;
    slot->lane = lane;
    slot->type = type;
}

static void DebugGrantItem(Game *g, ItemId type)
{
    int lane = DebugFirstPlayerLane(g);
    Unit *u;
    if (lane < 0) return;
    u = &g->lanes[0][lane];

    switch (type) {
    case ITEM_POISON:
        ApplyLaneItems(g, 0, lane, ITEM_MASK_POISON, 0);
        break;
    case ITEM_STUN:
        ApplyLaneItems(g, 0, lane, ITEM_MASK_STUN, 0);
        break;
    case ITEM_AOE:
        ApplyLaneItems(g, 0, lane, ITEM_MASK_AOE, 0);
        break;
    case ITEM_LVUP:
        if (u->level < UNIT_LV_MAX) {
            int dmg = u->max_hp - u->hp;
            SetUnitStats(u, u->level + 1);
            u->hp = u->max_hp - dmg;
            if (u->hp < 1) u->hp = 1;
            g->lvup_fx_t[0][lane] = LVUP_FX_DUR;
            Audio_Play(SFX_ITEM_APPLY);
        }
        break;
    case ITEM_SHIELD:
        ApplyLaneItems(g, 0, lane, ITEM_MASK_SHIELD, 0);
        break;
    case ITEM_INVULN:
        ApplyLaneItems(g, 0, lane, ITEM_MASK_INVULN, 0);
        break;
    case ITEM_HEAL:
        ApplyLaneItems(g, 0, lane, ITEM_MASK_HEAL, 0);
        break;
    default:
        break;
    }
    DebugSpawnMarkOnStone(g, type, lane);
    CountUnits(g);
}

static void DebugHandleItemHotkeys(Game *g)
{
    if (g->scene != SCENE_GAME) return;
    if (g->animating || g->combat_phase != COMBAT_IDLE) return;
    if (IsKeyPressed(KEY_ONE))   DebugGrantItem(g, ITEM_POISON);
    if (IsKeyPressed(KEY_TWO))   DebugGrantItem(g, ITEM_STUN);
    if (IsKeyPressed(KEY_THREE)) DebugGrantItem(g, ITEM_AOE);
    if (IsKeyPressed(KEY_FOUR))  DebugGrantItem(g, ITEM_LVUP);
    if (IsKeyPressed(KEY_FIVE))  DebugGrantItem(g, ITEM_SHIELD);
    if (IsKeyPressed(KEY_SIX))   DebugGrantItem(g, ITEM_INVULN);
    if (IsKeyPressed(KEY_SEVEN)) DebugGrantItem(g, ITEM_HEAL);
}
#endif

static void PlayResultStinger(Game *g)
{
    CountStones(g);
    if (g->result == RESULT_LOSE) {
        Audio_Play(SFX_RESULT_LOSE);
        return;
    }
    if (g->enemy_stones > g->player_stones) {
        Audio_Play(SFX_RESULT_FANFARE_FLAT);
        return;
    }
    if (g->result == RESULT_WIN)
        Audio_Play(SFX_RESULT_FANFARE);
    else
        Audio_Play(SFX_RESULT_FANFARE_FLAT);
}

#if DEBUG_SKIP_RESULT
static void DebugSkipToResult(Game *g)
{
    if (g->scene != SCENE_GAME) return;
    g->board_over = 1;
    g->residual_combat = 0;
    g->animating = 0;
    g->combat_phase = COMBAT_IDLE;
    HelpSetPage(g, -1);
    CountUnits(g);
    if (g->player_units > g->enemy_units)
        g->result = RESULT_WIN;
    else if (g->enemy_units > g->player_units)
        g->result = RESULT_LOSE;
    else
        g->result = RESULT_DRAW;
    g->scene = SCENE_RESULT;
    PlayResultStinger(g);
}

static void DebugHandleSkipResultHotkey(Game *g)
{
    if (g->scene != SCENE_GAME) return;
    if (IsKeyPressed(KEY_ZERO))
        DebugSkipToResult(g);
}

static void DebugSkipToWinBonus(Game *g);
static void DebugHandleWinBonusHotkey(Game *g)
{
    if (g->scene != SCENE_GAME) return;
    if (IsKeyPressed(KEY_MINUS) || IsKeyPressed(KEY_KP_SUBTRACT))
        DebugSkipToWinBonus(g);
}
#endif

static void SetUnitStats(Unit *u, int level)
{
    if (level < 1) level = 1;
    if (level > UNIT_LV_MAX) level = UNIT_LV_MAX;
    u->level = level;
    u->max_hp = UNIT_HP[level];
    u->atk = UNIT_ATK[level];
}

static void CalcLv6MergeGain(int hp, int max_hp, int incoming_lv, int *hp_gain, int *shield_gain)
{
    int heal, new_hp;

    if (incoming_lv < 1) {
        *hp_gain = 0;
        *shield_gain = 0;
        return;
    }
    if (incoming_lv > UNIT_LV_MAX) incoming_lv = UNIT_LV_MAX;
    heal = UNIT_HP[incoming_lv];
    new_hp = hp + heal;
    if (new_hp > max_hp) {
        *hp_gain = max_hp - hp;
        *shield_gain = new_hp - max_hp;
    } else {
        *hp_gain = heal;
        *shield_gain = 0;
    }
}

static void SummonOrMerge(Game *g, Cell side, int lane, int level)
{
    Unit *u;
    int si = SideIndex(side);
    uint8_t mask = g->pending_item[lane];
    int old_shield = 0;
    int old_invuln = 0;
    int old_stunned = 0;
    int old_poisoned = 0;
    uint8_t old_items = 0;
    int had_unit = 0;
    int absorb_shield = 0;

    if (level < 1 && mask == 0) return;
    if (level < 1) level = 0;

    u = &g->lanes[si][lane];

    /* LVUP applies to incoming summon level before merge */
    if ((mask & ITEM_MASK_LVUP) && level > 0) {
        level += 1;
        if (level > UNIT_LV_MAX) level = UNIT_LV_MAX;
    }
    if (u->alive) {
        had_unit = 1;
        old_shield = u->shield;
        old_invuln = u->invuln;
        old_stunned = u->stunned;
        old_poisoned = u->poisoned;
        old_items = u->items;

        if (u->level >= UNIT_LV_MAX) {
            if (level > 0) {
                int hp_gain, shield_gain;
                CalcLv6MergeGain(u->hp, u->max_hp, level, &hp_gain, &shield_gain);
                u->hp += hp_gain;
                absorb_shield = shield_gain;
            }
        } else if (level > 0) {
            int damage = u->max_hp - u->hp;
            int new_lv = u->level + level;
            if (new_lv > UNIT_LV_MAX) new_lv = UNIT_LV_MAX;
            SetUnitStats(u, new_lv);
            u->hp = u->max_hp - damage;
            if (u->hp < 1) u->hp = 1;
        }
    } else if (level > 0) {
        memset(u, 0, sizeof(*u));
        u->alive = 1;
        SetUnitStats(u, level);
        u->hp = u->max_hp;
        u->spawn_seq = g->spawn_counter++;
    } else if (mask == 0) {
        return;
    } else {
        /* Item with no flips on this lane and no unit: nowhere to attach */
        return;
    }

    if (mask & ITEM_MASK_LVUP) {
        g->lvup_fx_t[si][lane] = LVUP_FX_DUR;
        /* LVUP-only: ApplyLaneItems ignores LVUP bit, so play apply SFX here */
        if (!(mask & (ITEM_MASK_SHIELD | ITEM_MASK_HEAL | ITEM_MASK_INVULN | ITEM_MASK_ATTACH)) &&
            !g->combat_fast_resolve)
            Audio_Play(SFX_ITEM_APPLY);
    }

    /* Merge item inheritance */
    if (had_unit) {
        u->items = (uint8_t)(old_items | (mask & ITEM_MASK_ATTACH));
        u->shield = old_shield;
        u->invuln = old_invuln;
        u->stunned = old_stunned;
        u->poisoned = old_poisoned;
    }
    ApplyLaneItems(g, si, lane, mask, had_unit);
    if (had_unit && (mask & ITEM_MASK_SHIELD)) {
        /* ApplyLaneItems sets shield to 20; keep max with prior */
        if (old_shield > u->shield) u->shield = old_shield;
    }
    if (had_unit && old_invuln)
        u->invuln = 1;
    if (absorb_shield > 0) {
        u->shield += absorb_shield;
        g->shield_fx_t[si][lane] = SHIELD_FX_DUR;
    }
}

static void ApplySummon(Game *g, Cell side)
{
    int d;
    for (d = 0; d < LANE_N; d++) {
        if (g->pending_lv[d] > 0 || g->pending_item[d] != 0)
            SummonOrMerge(g, side, d, g->pending_lv[d]);
    }
    memset(g->pending_lv, 0, sizeof(g->pending_lv));
    memset(g->pending_item, 0, sizeof(g->pending_item));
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
        PlayResultStinger(g);
        return 1;
    }
    if (g->enemy_units > 0 && g->player_units == 0) {
        g->result = RESULT_LOSE;
        g->scene = SCENE_RESULT;
        g->residual_combat = 0;
        g->animating = 0;
        PlayResultStinger(g);
        return 1;
    }
    if (g->player_units == 0 && g->enemy_units == 0) {
        g->result = RESULT_DRAW;
        g->scene = SCENE_RESULT;
        g->residual_combat = 0;
        g->animating = 0;
        PlayResultStinger(g);
        return 1;
    }
    return 0;
}

static Unit *PickTarget(Game *g, Cell attacker_side, const Unit *atk)
{
    int si = SideIndex(Opponent(attacker_side));
    Unit *best = NULL;
    int lane;
    int high_hp_prio = atk && atk->alive &&
        ((atk->items & ITEM_MASK_POISON) || (atk->items & ITEM_MASK_STUN));

    if (attacker_side == CELL_PLAYER && g->focus_lane >= 0 && g->focus_lane < LANE_N) {
        Unit *f = &g->lanes[si][g->focus_lane];
        if (f->alive && f->hp > 0)
            return f;
    }

    for (lane = 0; lane < LANE_N; lane++) {
        Unit *u = &g->lanes[si][lane];
        if (!u->alive || u->hp <= 0) continue;
        if (!best) {
            best = u;
            continue;
        }
        if (high_hp_prio) {
            if (u->hp > best->hp ||
                (u->hp == best->hp && u->spawn_seq < best->spawn_seq))
                best = u;
        } else {
            if (u->hp < best->hp ||
                (u->hp == best->hp && u->spawn_seq < best->spawn_seq))
                best = u;
        }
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
    if (u->alive && u->hp <= 0) {
        memset(u, 0, sizeof(*u));
        /* Focus targets enemy lanes; clear so a later summon on this lane is not focused */
        if (side == 1 && g->focus_lane == lane)
            g->focus_lane = -1;
    }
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
    int s, lane;

    /* Poison tick at round end */
    for (s = 0; s < 2; s++) {
        for (lane = 0; lane < LANE_N; lane++) {
            Unit *u = &g->lanes[s][lane];
            if (!u->alive) continue;
            if (u->poisoned > 0) {
                int before_inv = u->invuln;
                int tick_dmg = u->poisoned * POISON_TICK_DMG;
                ApplyDamage(u, tick_dmg);
                if (!before_inv) {
                    g->poison_tick_fx_t[s][lane] = POISON_TICK_FX_DUR;
                    Audio_Play(SFX_POISON_TICK);
                }
                if (u->hp <= 0)
                    CullDeadUnit(g, s, lane);
            }
        }
    }

    g->combat_phase = COMBAT_IDLE;
    g->combat_next = COMBAT_NEXT_NONE;
    g->combat_anim_t = 0;
    g->combat_queue_n = 0;
    g->combat_queue_i = 0;
    g->combat_atk_side = g->combat_atk_lane = -1;
    g->combat_tgt_side = g->combat_tgt_lane = -1;
    g->combat_splash_n = 0;
    g->combat_blocked = 0;

    if (CombatWipeoutCheck(g)) return;

    if (next == COMBAT_NEXT_ADVANCE)
        AdvanceTurnAfterCombat(g);
    else if (next == COMBAT_NEXT_RESIDUAL) {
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

        if (atk->stunned) {
            g->combat_atk_side = si;
            g->combat_atk_lane = lane;
            g->combat_tgt_side = -1;
            g->combat_tgt_lane = -1;
            g->combat_strike_dmg = 0;
            g->combat_splash_n = 0;
            g->combat_blocked = 0;
            g->combat_anim_t = 0;
            g->combat_phase = COMBAT_STUN_SKIP;
            if (!g->combat_fast_resolve)
                Audio_Play(SFX_POISON_TICK);
            return 1;
        }

        tgt = PickTarget(g, side, atk);
        if (!tgt) continue;

        tsi = SideIndex(Opponent(side));
        tl = (int)(tgt - &g->lanes[tsi][0]);
        if (tl < 0 || tl >= LANE_N) continue;

        g->combat_atk_side = si;
        g->combat_atk_lane = lane;
        g->combat_tgt_side = tsi;
        g->combat_tgt_lane = tl;
        g->combat_strike_dmg = EffectiveAtk(g, si, atk);
        g->combat_tgt_hp_before = tgt->hp;
        g->combat_splash_n = 0;
        g->combat_blocked = 0;
        g->combat_anim_t = 0;
        g->combat_phase = COMBAT_ATTACK;
        if (!g->combat_fast_resolve)
            Audio_Play(SFX_ATTACK);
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
    g->combat_splash_n = 0;
    g->combat_blocked = 0;

    AppendSideAttackers(g, g->mover_side);

    if (g->combat_queue_n == 0) {
        /* Still run poison / item expiry via FinishCombatRound path */
        g->combat_phase = COMBAT_IDLE;
        FinishCombatRound(g);
        return;
    }

    BeginNextStrike(g);
}

static void ResolveStrikeHit(Game *g)
{
    Unit *atk = &g->lanes[g->combat_atk_side][g->combat_atk_lane];
    Unit *tgt = &g->lanes[g->combat_tgt_side][g->combat_tgt_lane];
    int tsi = g->combat_tgt_side;
    int tl = g->combat_tgt_lane;
    int dealt;
    int had_invuln;

    g->combat_splash_n = 0;
    g->combat_blocked = 0;

    if (!tgt->alive) return;

    had_invuln = tgt->invuln;
    dealt = ApplyDamage(tgt, g->combat_strike_dmg);
    if (had_invuln && dealt == 0 && tgt->invuln == 0)
        g->combat_blocked = 1;

    if (atk->alive) {
        int use_stun = (atk->items & ITEM_MASK_STUN) != 0;
        int use_poison = (atk->items & ITEM_MASK_POISON) != 0;
        int use_aoe = (atk->items & ITEM_MASK_AOE) != 0;

        if (use_poison)
            tgt->poisoned += 1;
        if (use_stun)
            tgt->stunned = 1;
        if (use_aoe) {
            int al;
            int eff_atk = EffectiveAtk(g, g->combat_atk_side, atk);
            int splash = eff_atk / 2;
            if (splash < 1) splash = 1;
            /* Splash every other alive enemy (primary already took full ATK) */
            for (al = 0; al < LANE_N; al++) {
                Unit *su;
                int before;
                if (al == tl) continue;
                su = &g->lanes[tsi][al];
                if (!su->alive || su->hp <= 0) continue;
                if (use_stun)
                    su->stunned = 1;
                before = su->hp;
                ApplyDamage(su, splash);
                if (g->combat_splash_n < LANE_N) {
                    g->combat_splash_lane[g->combat_splash_n] = al;
                    g->combat_splash_dmg[g->combat_splash_n] = splash;
                    g->combat_splash_hp_before[g->combat_splash_n] = before;
                    g->combat_splash_n++;
                }
                if (su->hp <= 0)
                    CullDeadUnit(g, tsi, al);
            }
            /* Bomb consumed when the AOE attack resolves */
            atk->items = (uint8_t)(atk->items & (unsigned)~ITEM_MASK_AOE);
        }
        if (use_stun)
            atk->items = (uint8_t)(atk->items & (unsigned)~ITEM_MASK_STUN);
        if (use_poison)
            atk->items = (uint8_t)(atk->items & (unsigned)~ITEM_MASK_POISON);

        if ((use_stun || use_poison || use_aoe) && !g->combat_fast_resolve)
            Audio_Play(SFX_ITEM_USE);
    }
}

static void AdvanceCombatPhase(Game *g)
{
    if (g->combat_phase == COMBAT_ATTACK) {
        ResolveStrikeHit(g);
        g->combat_phase = COMBAT_HIT;
        g->combat_anim_t = 0;
        if (!g->combat_fast_resolve)
            Audio_Play(SFX_HIT);
        return;
    }

    if (g->combat_phase == COMBAT_HIT) {
        Unit *tgt = &g->lanes[g->combat_tgt_side][g->combat_tgt_lane];
        if (tgt->alive && tgt->hp <= 0) {
            g->combat_phase = COMBAT_DEATH;
            g->combat_anim_t = 0;
            if (!g->combat_fast_resolve)
                Audio_Play(SFX_DEATH);
        } else {
            BeginNextStrike(g);
        }
        return;
    }

    if (g->combat_phase == COMBAT_DEATH) {
        CullDeadUnit(g, g->combat_tgt_side, g->combat_tgt_lane);
        if (CombatWipeoutCheck(g)) {
            g->combat_phase = COMBAT_IDLE;
            g->combat_next = COMBAT_NEXT_NONE;
            return;
        }
        BeginNextStrike(g);
        g->combat_anim_t = 0;
        return;
    }

    if (g->combat_phase == COMBAT_STUN_SKIP) {
        if (g->combat_atk_side >= 0 && g->combat_atk_lane >= 0) {
            Unit *atk = &g->lanes[g->combat_atk_side][g->combat_atk_lane];
            if (atk->alive)
                atk->stunned = 0;
        }
        BeginNextStrike(g);
        g->combat_anim_t = 0;
    }
}

static void RunVirtualResidualCombat(Game *g)
{
    int safety = 400;

    if (!g->residual_combat || g->scene != SCENE_GAME) return;

    g->combat_fast_resolve = 1;
    g->combat_timer = 0;

    while (safety-- > 0 && g->scene == SCENE_GAME && g->residual_combat) {
        if (g->combat_phase == COMBAT_IDLE) {
            StartCombatRound(g, COMBAT_NEXT_RESIDUAL);
            if (g->scene != SCENE_GAME) break;
            if (g->combat_phase == COMBAT_IDLE) continue;
        }
        while (g->combat_phase != COMBAT_IDLE && g->scene == SCENE_GAME && safety-- > 0)
            AdvanceCombatPhase(g);
    }

    g->combat_fast_resolve = 0;
    g->residual_combat = 0;
    if (g->scene == SCENE_GAME)
        TryEndByWipeout(g);
}

static void UpdateCombatAnim(Game *g)
{
    float dt = GetFrameTime() * Game_CombatSpeedMul(g);
    if (g->combat_phase == COMBAT_IDLE) return;

    if (g->combat_fast_resolve) {
        AdvanceCombatPhase(g);
        return;
    }

    g->combat_anim_t += dt;

    if (g->combat_phase == COMBAT_ATTACK) {
        if (g->combat_anim_t >= COMBAT_ATK_DUR)
            AdvanceCombatPhase(g);
        return;
    }

    if (g->combat_phase == COMBAT_HIT) {
        if (g->combat_anim_t >= COMBAT_HIT_DUR)
            AdvanceCombatPhase(g);
        return;
    }

    if (g->combat_phase == COMBAT_DEATH) {
        if (g->combat_anim_t >= COMBAT_DEATH_DUR)
            AdvanceCombatPhase(g);
        return;
    }

    if (g->combat_phase == COMBAT_STUN_SKIP) {
        if (g->combat_anim_t >= COMBAT_ATK_DUR + COMBAT_HIT_DUR)
            AdvanceCombatPhase(g);
    }
}

static void BeginResidualCombat(Game *g)
{
    g->board_over = 1;
    g->animating = 0;
    CountUnits(g);
    g->item_mark_n = 0;
    memset(g->item_marks, 0, sizeof(g->item_marks));
    InitReversiWinBonus(g);
    if (TryEndByWipeout(g)) return;
    g->residual_combat = 1;
    g->combat_timer = COMBAT_GAP;
    memset(g->legal, 0, sizeof(g->legal));
}

#if DEBUG_SKIP_RESULT
static void DebugEnsureBothTeamsAlive(Game *g)
{
    CountUnits(g);
    if (g->player_units > 0 && g->enemy_units > 0)
        return;
    if (g->player_units == 0) {
        Unit *p = &g->lanes[0][3];
        SetUnitStats(p, 3);
        p->hp = p->max_hp;
        p->alive = 1;
    }
    if (g->enemy_units == 0) {
        Unit *e = &g->lanes[1][3];
        SetUnitStats(e, 3);
        e->hp = e->max_hp;
        e->alive = 1;
    }
    CountUnits(g);
}

static void DebugForcePlayerStoneWin(Game *g)
{
    int r, c;

    for (r = 0; r < BOARD_N; r++) {
        for (c = 0; c < BOARD_N; c++)
            g->board[r][c] = CELL_EMPTY;
    }
    g->board[3][3] = CELL_PLAYER;
    g->board[3][4] = CELL_PLAYER;
    g->board[4][4] = CELL_PLAYER;
    g->board[4][3] = CELL_ENEMY;
    CountStones(g);
}

static void DebugSkipToWinBonus(Game *g)
{
    if (g->scene != SCENE_GAME) return;

    g->animating = 0;
    g->combat_phase = COMBAT_IDLE;
    g->combat_queue_n = 0;
    g->flip_count = 0;
    HelpSetPage(g, -1);
    DebugEnsureBothTeamsAlive(g);
    DebugForcePlayerStoneWin(g);
    BeginResidualCombat(g);
}
#endif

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
    g->board_moves++;
    RefreshItemMarks(g);
    return 0;
}

static void ResolveMoveOrPass(Game *g, int with_summon)
{
    if (with_summon)
        ApplySummon(g, g->mover_side);
    else {
        memset(g->pending_lv, 0, sizeof(g->pending_lv));
        memset(g->pending_item, 0, sizeof(g->pending_item));
    }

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
    memset(g->pending_item, 0, sizeof(g->pending_item));
    g->do_summon = 1;

    CollectItemPickup(g, r, c, -1);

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
            g->flips[g->flip_count].dir = d;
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
                Audio_PlayFlip();
                CollectItemPickup(g, f->r, f->c, f->dir);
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

    g->hold_timer -= GetFrameTime() * Game_CombatSpeedMul(g);
    if (g->hold_timer <= 0) ResolveAfterAnim(g);
}

static void PlaceStone(Game *g, int r, int c)
{
    Cell side = g->current;
    if (g->animating || g->residual_combat || g->combat_phase != COMBAT_IDLE) return;
    if (!IsLegalMove(g->board, r, c, side)) return;
    Audio_Play(SFX_PLACE);
    BeginFlipSequence(g, r, c, side);
    /* clear legal highlights while animating */
    memset(g->legal, 0, sizeof(g->legal));
}

/* Classic Othello square weights declared near top (POS_WEIGHT). */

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

static int ScoreAiMoveEasy(Game *g, int r, int c)
{
    int d, flips = 0, score, i;
    for (d = 0; d < 8; d++) flips += CountFlipsDir(g->board, r, c, d, CELL_ENEMY);
    score = flips * 10;
    if ((r == 0 || r == 7) && (c == 0 || c == 7)) score += 100;
    if ((r == 1 || r == 6) && (c == 1 || c == 6)) score -= 35;
    if ((r == 0 || r == 7) && (c == 1 || c == 6)) score -= 18;
    if ((r == 1 || r == 6) && (c == 0 || c == 7)) score -= 18;

    for (i = 0; i < g->item_mark_n; i++) {
        ItemMark *m = &g->item_marks[i];
        int d, nr, nc, k, flips_d;
        if (!m->active) continue;
        if (m->r == r && m->c == c) {
            score += 40;
            continue;
        }
        /* Any direction that flips this marked stone counts as pickup */
        for (d = 0; d < 8; d++) {
            flips_d = CountFlipsDir(g->board, r, c, d, CELL_ENEMY);
            nr = r + DR[d];
            nc = c + DC[d];
            for (k = 0; k < flips_d; k++) {
                if (nr == m->r && nc == m->c) {
                    score += 35;
                    d = 8; /* break outer */
                    break;
                }
                nr += DR[d];
                nc += DC[d];
            }
        }
    }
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
                s = ScoreAiMoveEasy(g, r, c);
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
                int bonus = 0;
                int mi;
                if (!IsLegalMove(g->board, r, c, CELL_ENEMY)) continue;
                for (mi = 0; mi < g->item_mark_n; mi++) {
                    ItemMark *m = &g->item_marks[mi];
                    int d, nr, nc, k, flips_d;
                    if (!m->active) continue;
                    if (m->r == r && m->c == c) {
                        bonus += 50;
                        continue;
                    }
                    for (d = 0; d < 8; d++) {
                        flips_d = CountFlipsDir(g->board, r, c, d, CELL_ENEMY);
                        nr = r + DR[d];
                        nc = c + DC[d];
                        for (k = 0; k < flips_d; k++) {
                            if (nr == m->r && nc == m->c) {
                                bonus += 45;
                                d = 8;
                                break;
                            }
                            nr += DR[d];
                            nc += DC[d];
                        }
                    }
                }
                moves_r[n] = r;
                moves_c[n] = c;
                moves_ord[n] = POS_WEIGHT[r][c] + bonus;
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

static void ReturnToTitleScreen(Game *g)
{
    HelpSetPage(g, -1);
    g->scene = SCENE_TITLE;
    g->combat_speed = SPEED_1X;
}

static void ResetBoard(Game *g)
{
    ReseedGameRng();
    memset(g->board, 0, sizeof(g->board));
    g->board[3][3] = CELL_ENEMY;
    g->board[3][4] = CELL_PLAYER;
    g->board[4][3] = CELL_PLAYER;
    g->board[4][4] = CELL_ENEMY;
    g->current = CELL_PLAYER;
    g->board_over = 0;
    g->board_moves = 0;
    g->result = RESULT_NONE;
    g->hover_r = g->hover_c = -1;
    ClearAnim(g);
    ClearLanes(g);
    g->last_flip_total = 0;
    g->popup_timer = 0;
    RecomputeLegal(g);
    CountStones(g);
    RefreshItemMarks(g);
}

static RenderTexture2D g_frame_rt;
static int g_frame_rt_ready = 0;

static struct {
    float scale;
    float ox;
    float oy;
} g_vp;

static int g_layout_monitor = -1;

static void UpdateViewport(void)
{
    int sw = GetScreenWidth();
    int sh = GetScreenHeight();
    float scale_x = (float)sw / (float)SCREEN_W;
    float scale_y = (float)sh / (float)SCREEN_H;
    float scale = scale_x < scale_y ? scale_x : scale_y;
    int iscale;

    /* Integer upscale keeps pixel-art jellies crisp on large monitors. */
    iscale = (int)scale;
    if (iscale >= 1)
        scale = (float)iscale;

    g_vp.scale = scale;
    g_vp.ox = (sw - SCREEN_W * scale) * 0.5f;
    g_vp.oy = (sh - SCREEN_H * scale) * 0.5f;
}

static int LayoutMonitorIndex(void)
{
    int n;

    if (g_layout_monitor >= 0)
        return g_layout_monitor;
    n = GetMonitorCount();
    g_layout_monitor = Game_MonitorForLaunch();
    if (n < 1)
        n = 1;
    if (g_layout_monitor < 0 || g_layout_monitor >= n)
        g_layout_monitor = 0;
    return g_layout_monitor;
}

void Game_DefaultWindowSize(int *out_w, int *out_h)
{
    int mon = LayoutMonitorIndex();
    int mw = GetMonitorWidth(mon);
    int mh = GetMonitorHeight(mon);
    const float height_frac = 0.90f;
    float scale;
    int ww, wh;

    if (mw <= 0)
        mw = DESIGN_W;
    if (mh <= 0)
        mh = DESIGN_H;

    scale = (float)mh * height_frac / (float)DESIGN_H;
    if (scale < 1.0f)
        scale = 1.0f;
    wh = (int)(DESIGN_H * scale + 0.5f);
    ww = (int)(DESIGN_W * scale + 0.5f);
    if (ww > mw) {
        scale = (float)mw / (float)DESIGN_W;
        ww = (int)(DESIGN_W * scale + 0.5f);
        wh = (int)(DESIGN_H * scale + 0.5f);
    }
    if (ww < DESIGN_W)
        ww = DESIGN_W;
    if (wh < DESIGN_H)
        wh = DESIGN_H;
    if (out_w)
        *out_w = ww;
    if (out_h)
        *out_h = wh;
}

void Game_ApplyWindowLayout(void)
{
    int ww, wh;

    Game_DefaultWindowSize(&ww, &wh);
    SetWindowSize(ww, wh);
    Game_CenterWindow(ww, wh);
}

void Game_CenterWindow(int win_w, int win_h)
{
    int mon = LayoutMonitorIndex();
    Vector2 origin = GetMonitorPosition(mon);
    int mw = GetMonitorWidth(mon);
    int mh = GetMonitorHeight(mon);
    int px, py;

    if (mw <= 0)
        mw = win_w;
    if (mh <= 0)
        mh = win_h;

    px = (int)origin.x + mw / 2 - win_w / 2;
    py = (int)origin.y + mh / 2 - win_h / 2;

    if (px < (int)origin.x)
        px = (int)origin.x;
    if (py < (int)origin.y)
        py = (int)origin.y;
    SetWindowPosition(px, py);
}

static Vector2 GameMousePos(void)
{
    Vector2 m = GetMousePosition();
    m.x = (m.x - g_vp.ox) / g_vp.scale;
    m.y = (m.y - g_vp.oy) / g_vp.scale;
    return m;
}

void Game_FrameInit(void)
{
    g_frame_rt = LoadRenderTexture(SCREEN_W, SCREEN_H);
    g_frame_rt_ready = 1;
    SetTextureFilter(g_frame_rt.texture, TEXTURE_FILTER_POINT);
    TutorialFont_Init();
    UpdateViewport();
}

static void BackdropShutdown(void);

void Game_FrameShutdown(void)
{
    TutorialFont_Shutdown();
    Game_UnloadAppIcon();
    BackdropShutdown();
    if (g_frame_rt_ready) {
        UnloadRenderTexture(g_frame_rt);
        g_frame_rt_ready = 0;
    }
}

void Game_FrameBegin(void)
{
    UpdateViewport();
    BeginTextureMode(g_frame_rt);
}

void Game_FrameEnd(void)
{
    float dw = SCREEN_W * g_vp.scale;
    float dh = SCREEN_H * g_vp.scale;
    float frac = g_vp.scale - floorf(g_vp.scale);
    int smooth = (g_vp.scale < 0.999f) || (frac > 0.02f && frac < 0.98f);

    EndTextureMode();
    BeginDrawing();
    ClearBackground(BLACK);
    /* Nearest for integer scale; bilinear only when forced to fractional shrink. */
    SetTextureFilter(g_frame_rt.texture,
                     smooth ? TEXTURE_FILTER_BILINEAR : TEXTURE_FILTER_POINT);
    DrawTexturePro(
        g_frame_rt.texture,
        (Rectangle){ 0, 0, (float)SCREEN_W, -(float)SCREEN_H },
        (Rectangle){ g_vp.ox, g_vp.oy, dw, dh },
        (Vector2){ 0, 0 },
        0.0f,
        WHITE);
    EndDrawing();
}

void Game_Init(Game *g)
{
    memset(g, 0, sizeof(*g));
    g->scene = SCENE_TITLE;
    g->player_is_teal = 1;
    g->difficulty = DIFF_EASY;
    g->focus_lane = -1;
    g->combat_speed = SPEED_1X;
    g->help_page = -1;
    ResetBoard(g);
    Audio_SetMuted(g->muted);
}

int Game_IsMuted(const Game *g)
{
    return g && g->muted;
}

float Game_CombatSpeedMul(const Game *g)
{
    if (!g) return 1.0f;
    switch (g->combat_speed) {
    case SPEED_2X: return 2.0f;
    case SPEED_4X: return 4.0f;
    default:       return 1.0f;
    }
}

static int BoardOriginX(void)
{
    return (SCREEN_W - BOARD_PX) / 2;
}

static int BoardOriginY(void)
{
    return UI_TOPBAR_H + UI_BATTLE_H + UI_TOOLBAR_H + S(8);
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
    int i, step = S(4), gap = S(3);
    for (i = 0; i < w; i += step + gap) {
        int len = step;
        if (i + len > w) len = w - i;
        DrawRectangle(x + i, y, len, S(2), col);
        DrawRectangle(x + i, y + h - S(2), len, S(2), col);
    }
    for (i = 0; i < h; i += step + gap) {
        int len = step;
        if (i + len > h) len = h - i;
        DrawRectangle(x, y + i, S(2), len, col);
        DrawRectangle(x + w - S(2), y + i, S(2), len, col);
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
    int inset = S(2);
    int hi_r;
    if (sx < 0.08f) sx = 0.08f;
    rw = (int)(radius * sx);
    rh = radius;
    if (rw < 1) rw = 1;
    DrawEllipse(cx + S(1), cy + S(2), rw, rh, Fade(BLACK, 0.35f));
    DrawEllipse(cx, cy, rw, rh, sh);
    DrawEllipse(cx, cy, rw > inset ? rw - inset : rw, rh > inset ? rh - inset : rh, body);
    if (rw > S(4)) {
        DrawEllipse(cx - rw / 3, cy - rh / 3, rw / 3, rh / 3, Fade(hi, 0.9f));
        hi_r = S(2);
        if (hi_r < 1) hi_r = 1;
        DrawCircle(cx - rw / 4, cy - rh / 4, hi_r, WHITE);
    }
}

static void DrawStone(int cx, int cy, int radius, int is_teal)
{
    DrawStoneScaled(cx, cy, radius, is_teal, 1.0f);
}

static void DrawToolbarSetupBadge(const Game *g)
{
    const char *diff = (g->difficulty == DIFF_HARD) ? "HARD" : "EASY";
    const int fs = S(14);
    const int stone_r = S(9);
    const int gap = S(6);
    /* Left-align with board wood frame outer edge. */
    int x = BoardOriginX() - S(14);
    int mid_y = UI_TOPBAR_H + UI_BATTLE_H + S(22);
    int stone_cx = x + stone_r;

    DrawStone(stone_cx, mid_y, stone_r, g->player_is_teal);
    DrawText(diff, stone_cx + stone_r + gap, mid_y - fs / 2 + 1, fs, DifficultyTextColor(g->difficulty));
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

static unsigned BgHash(int x, int y, int seed)
{
    unsigned h = (unsigned)x * 374761393u + (unsigned)y * 668265263u + (unsigned)seed * 982451653u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}

static void DrawSpikyGrassBlade(int x, int base_y, int h, int lean, Color blade, Color tip_col)
{
    int w = S(3) + h / 3;
    int tip_x = x + lean;
    int tip_y = base_y - h;
    Vector2 tip = { (float)tip_x, (float)tip_y };
    Vector2 bl = { (float)(x - w), (float)base_y };
    Vector2 br = { (float)(x + w), (float)base_y };
    Vector2 ctr = { (float)x, (float)base_y };
    DrawTriangle(tip, bl, ctr, blade);
    DrawTriangle(tip, br, ctr, MixRGB(blade, tip_col, 0.45f));
}

static void DrawGrassTuft(int base_x, int base_y, int seed, Color blade, Color blade_lt, Color sun)
{
    int b, n = 2 + (int)(BgHash(base_x, base_y, seed) % 2);
    (void)sun;
    for (b = 0; b < n; b++) {
        unsigned h = BgHash(base_x, base_y, seed + b * 59);
        int bh = S(10) + (int)((h >> 4) % (unsigned)S(12));
        int lean = (((int)(h % 9)) - 4) * RENDER_SCALE;
        int ox = (b - n / 2) * S(3) + (int)((h >> 8) % 3) - 1;
        Color c = ((h >> 16) & 1) ? blade_lt : blade;
        DrawSpikyGrassBlade(base_x + ox, base_y, bh, lean, c, blade_lt);
    }
}

static void DrawDirtPath(int y, int h)
{
    int x, py;
    Color deep = { 68, 40, 22, 255 };
    Color mid = { 118, 76, 42, 255 };
    Color lit = { 162, 112, 62, 255 };
    Color tan = { 188, 140, 82, 255 };
    Color shadow = { 42, 26, 14, 255 };

    for (py = 0; py < h; py++) {
        float ty = (float)py / (float)(h > 1 ? h - 1 : 1);
        for (x = 0; x < SCREEN_W; x++) {
            float hx = (float)x / (float)SCREEN_W;
            float band_a = sinf(hx * 6.2831853f * 0.55f + ty * 1.4f) * 0.5f + 0.5f;
            float band_b = sinf(hx * 6.2831853f * 0.9f + (float)py * 0.06f + 0.9f) * 0.5f + 0.5f;
            float band_c = sinf(hx * 6.2831853f * 0.28f + (float)py * 0.04f + 2.0f) * 0.5f + 0.5f;
            float band_d = sinf(hx * 6.2831853f * 1.2f + ty * 2.6f + 1.3f) * 0.5f + 0.5f;
            Color base = MixRGB(deep, mid, band_c * 0.42f + ty * 0.10f);
            float top_sh = ty < 0.14f ? (0.14f - ty) / 0.14f * 0.32f : 0.0f;
            float bot_sh = ty > 0.86f ? (ty - 0.86f) / 0.14f * 0.28f : 0.0f;
            base = MixRGB(base, lit, band_a * 0.34f);
            base = MixRGB(base, tan, band_b * 0.26f);
            base = MixRGB(base, mid, band_d * 0.14f);
            {
                float center = 1.0f - fabsf(hx - 0.5f) * 1.4f;
                if (center < 0.0f) center = 0.0f;
                base = MixRGB(base, tan, center * 0.16f * (1.0f - ty * 0.3f));
            }
            base = MixRGB(base, shadow, top_sh);
            base = MixRGB(base, deep, bot_sh);
            DrawPixel(x, y + py, base);
        }
    }
}

static void DrawForegroundGrass(int path_bot)
{
    int x, row;
    Color blade = { 46, 102, 48, 255 };
    Color blade_lt = { 64, 124, 56, 255 };
    Color blade_sun = { 82, 140, 62, 255 };
    int fy = path_bot + S(8);
    int band_h = UI_BATTLE_H - path_bot;

    for (x = 0; x < SCREEN_W; x++) {
        for (row = 0; row < band_h; row++) {
            float t = (float)row / (float)(band_h > 1 ? band_h - 1 : 1);
            Color c = MixRGB(blade_lt, blade, t * 0.45f);
            if (t > 0.55f) c = MixRGB(c, blade, (t - 0.55f) / 0.45f * 0.35f);
            DrawPixel(x, path_bot + row, c);
        }
    }
    for (x = 0; x < SCREEN_W; ) {
        unsigned h = BgHash(x, fy, 3200);
        int gap = S(6 + (int)(h % 7));
        DrawGrassTuft(x, fy, (int)(h >> 8), blade, blade_lt, blade_sun);
        x += gap;
    }
    for (x = S(8); x < SCREEN_W; x += S(20 + (BgHash(x, fy + S(5), 3300) % 8))) {
        unsigned h = BgHash(x, fy + S(5), 3400);
        DrawGrassTuft(x, fy + S(2), (int)(h >> 4), blade_lt, blade, blade_sun);
    }
}

static void DrawUpperGrassBand(int path_y)
{
    int x, row;
    Color grass = { 54, 108, 52, 255 };
    Color grass_dk = { 40, 88, 44, 255 };
    Color grass_lt = { 70, 128, 60, 255 };
    Color grass_sun = { 88, 146, 66, 255 };

    for (x = 0; x < SCREEN_W; x++) {
        for (row = 0; row < S(20); row++) {
            float t = (float)row / (float)(S(20) - 1);
            Color c = MixRGB(grass_lt, grass, t * 0.55f);
            if (row > S(10)) c = MixRGB(c, grass_dk, ((float)row - (float)S(10)) / (float)(S(20) - S(10) - 1) * 0.2f);
            DrawPixel(x, path_y - row, c);
        }
    }
    for (x = 0; x < SCREEN_W; ) {
        unsigned h = BgHash(x, path_y, 2400);
        int gap = S(7 + (int)(h % 8));
        DrawGrassTuft(x, path_y, (int)(h >> 8), grass, grass_lt, grass_sun);
        x += gap;
    }
}

static RenderTexture2D g_bg_rt;
static int g_bg_ready = 0;
static Texture2D g_tree_bg_tex;
static int g_tree_bg_ready = 0;

#include "tree_background_png.inc"

static const char *TREE_BG_REL[] = {
    "doc/tree_background.png",
    "../doc/tree_background.png",
    "../../doc/tree_background.png",
    "tree_background.png",
    NULL
};

static int TreePixelLum(Color c)
{
    return (int)c.r + (int)c.g + (int)c.b;
}

static int ShouldRemoveTreeOutline(const Color *src, int w, int h, int x, int y)
{
    Color p = src[y * w + x];
    int lum, n = 0, avg = 0, k;
    static const int dx[8] = { 0, 1, 0, -1, 1, 1, -1, -1 };
    static const int dy[8] = { -1, 0, 1, 0, -1, 1, 1, -1 };

    if (p.a < 200)
        return 0;
    lum = TreePixelLum(p);
    for (k = 0; k < 8; k++) {
        int nx = x + dx[k];
        int ny = y + dy[k];
        Color nbr;
        int nl;
        if (nx < 0 || ny < 0 || nx >= w || ny >= h)
            continue;
        nbr = src[ny * w + nx];
        if (nbr.a < 200)
            continue;
        nl = TreePixelLum(nbr);
        avg += nl;
        n++;
    }
    if (n < 3)
        return 0;
    avg /= n;
    if (lum < 120)
        return 1;
    if (lum < 155 && avg - lum >= 16)
        return 1;
    if (lum < 175 && (int)p.g < (int)p.r + 40 && (int)p.b < (int)p.g + 30 && avg - lum >= 20)
        return 1;
    return 0;
}

/* Lower shrub band: softer green strokes and brown sprout outlines. */
static int ShouldRemoveBushOutline(const Color *src, int w, int h, int x, int y)
{
    Color p = src[y * w + x];
    int lum, n = 0, avg = 0, k;
    static const int dx[8] = { 0, 1, 0, -1, 1, 1, -1, -1 };
    static const int dy[8] = { -1, 0, 1, 0, -1, 1, 1, -1 };

    if (ShouldRemoveTreeOutline(src, w, h, x, y))
        return 1;

    if (p.a < 200)
        return 0;
    lum = TreePixelLum(p);
    for (k = 0; k < 8; k++) {
        int nx = x + dx[k];
        int ny = y + dy[k];
        Color nbr;
        int nl;
        if (nx < 0 || ny < 0 || nx >= w || ny >= h)
            continue;
        nbr = src[ny * w + nx];
        if (nbr.a < 200)
            continue;
        nl = TreePixelLum(nbr);
        avg += nl;
        n++;
    }
    if (n < 3)
        return 0;
    avg /= n;
    if (lum < 210 && avg - lum >= 8)
        return 1;
    if (lum < 250 && (int)p.g >= (int)p.r - 8 && (int)p.g >= (int)p.b - 8 && avg - lum >= 10)
        return 1;
    if (lum < 120 && (int)p.r >= (int)p.g - 30)
        return 1;
    return 0;
}

static void ImageSoftenOutlinesPass(Image *img, int bush_mode, int y_start, int pass_count)
{
    int w = img->width;
    int h = img->height;
    int x, y, pass;
    Color *src;
    Color *dst;
    size_t n;

    if (!img->data || w < 3 || h < 3 || pass_count <= 0)
        return;
    if (y_start < 1)
        y_start = 1;
    if (y_start > h - 2)
        return;

    n = (size_t)w * (size_t)h;
    src = (Color *)img->data;
    dst = (Color *)MemAlloc(n * sizeof(Color));
    if (!dst)
        return;

    for (pass = 0; pass < pass_count; pass++) {
        memcpy(dst, src, n * sizeof(Color));
        for (y = y_start; y < h - 1; y++) {
            for (x = 1; x < w - 1; x++) {
                size_t i = (size_t)y * (size_t)w + (size_t)x;
                int k, count = 0;
                float r = 0.0f, g = 0.0f, b = 0.0f;
                static const int dx[8] = { 0, 1, 0, -1, 1, 1, -1, -1 };
                static const int dy[8] = { -1, 0, 1, 0, -1, 1, 1, -1 };
                int remove = bush_mode
                    ? ShouldRemoveBushOutline(src, w, h, x, y)
                    : ShouldRemoveTreeOutline(src, w, h, x, y);
                int (*is_outline)(const Color *, int, int, int, int) = bush_mode
                    ? ShouldRemoveBushOutline
                    : ShouldRemoveTreeOutline;

                if (!remove)
                    continue;
                for (k = 0; k < 8; k++) {
                    int nx = x + dx[k];
                    int ny = y + dy[k];
                    Color nbr = src[(size_t)ny * (size_t)w + (size_t)nx];
                    if (is_outline(src, w, h, nx, ny) || nbr.a < 200)
                        continue;
                    r += (float)nbr.r;
                    g += (float)nbr.g;
                    b += (float)nbr.b;
                    count++;
                }
                if (count >= 2) {
                    dst[i].r = (unsigned char)(r / (float)count + 0.5f);
                    dst[i].g = (unsigned char)(g / (float)count + 0.5f);
                    dst[i].b = (unsigned char)(b / (float)count + 0.5f);
                    dst[i].a = src[i].a;
                }
            }
        }
        memcpy(src, dst, n * sizeof(Color));
    }
    MemFree(dst);
}

static void ImageSoftenTreeOutlines(Image *img)
{
    int bush_y;

    if (!img->data || img->width < 3 || img->height < 3)
        return;

    ImageSoftenOutlinesPass(img, 0, 1, 5);
    bush_y = img->height * 52 / 100;
    ImageSoftenOutlinesPass(img, 1, bush_y, 4);
}

static int LoadTreeBackgroundFromImage(Image img)
{
    if (img.data == NULL)
        return 0;
    if (img.width > 2400) {
        int nw = 2116;
        int nh = (int)((float)img.height * (float)nw / (float)img.width + 0.5f);
        ImageResize(&img, nw, nh);
    }
    ImageSoftenTreeOutlines(&img);
    ImageColorTint(&img, (Color){ 190, 215, 165, 255 });
    ImageColorBrightness(&img, -6);
    g_tree_bg_tex = LoadTextureFromImage(img);
    UnloadImage(img);
    if (g_tree_bg_tex.id == 0)
        return 0;
    SetTextureFilter(g_tree_bg_tex, TEXTURE_FILTER_BILINEAR);
    g_tree_bg_ready = 1;
    return 1;
}

static int LoadTreeBackgroundFromPath(const char *path)
{
    Image img;

    if (path == NULL || path[0] == '\0')
        return 0;
    if (!FileExists(path))
        return 0;
    img = LoadImage(path);
    return LoadTreeBackgroundFromImage(img);
}

static int LoadTreeBackgroundEmbedded(void)
{
    Image img;

    if (TREE_BG_PNG_SIZE <= 0)
        return 0;
    img = LoadImageFromMemory(".png", TREE_BG_PNG_DATA, TREE_BG_PNG_SIZE);
    return LoadTreeBackgroundFromImage(img);
}

static int EnsureTreeBackgroundTexture(void)
{
    const char *app;
    const char *cwd;
    int i;

    if (g_tree_bg_ready)
        return g_tree_bg_tex.id != 0;

    if (LoadTreeBackgroundEmbedded())
        return 1;

    app = GetApplicationDirectory();
    cwd = GetWorkingDirectory();
    if (app == NULL)
        app = "";
    if (cwd == NULL)
        cwd = "";

    for (i = 0; TREE_BG_REL[i]; i++) {
        if (LoadTreeBackgroundFromPath(TREE_BG_REL[i]))
            return 1;
        if (app[0] != '\0' && LoadTreeBackgroundFromPath(TextFormat("%s%s", app, TREE_BG_REL[i])))
            return 1;
        if (cwd[0] != '\0' && LoadTreeBackgroundFromPath(TextFormat("%s/%s", cwd, TREE_BG_REL[i])))
            return 1;
    }
    g_tree_bg_ready = 1;
    return 0;
}

static void DrawTreeBackgroundImage(int path_y)
{
    float draw_h;

    if (!EnsureTreeBackgroundTexture()) return;
    draw_h = (float)g_tree_bg_tex.height * (float)SCREEN_W / (float)g_tree_bg_tex.width;
    if (draw_h > (float)(path_y - S(18))) draw_h = (float)(path_y - S(18));
    DrawTexturePro(
        g_tree_bg_tex,
        (Rectangle){ 0.0f, 0.0f, (float)g_tree_bg_tex.width, (float)g_tree_bg_tex.height },
        (Rectangle){ 0.0f, 0.0f, (float)SCREEN_W, draw_h },
        (Vector2){ 0.0f, 0.0f },
        0.0f,
        WHITE);
}

static void EnsureBackdropCached(void)
{
    /* Keep dirt path band fixed: layout / unit placement depend on these. */
    const int path_y = S(130);
    const int path_h = S(95);

    if (g_bg_ready) return;
    g_bg_rt = LoadRenderTexture(SCREEN_W, UI_BATTLE_H);
    BeginTextureMode(g_bg_rt);
    ClearBackground((Color){ 56, 108, 52, 255 });

    DrawTreeBackgroundImage(path_y);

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

static void BackdropShutdown(void)
{
    if (g_tree_bg_ready && g_tree_bg_tex.id != 0) {
        UnloadTexture(g_tree_bg_tex);
        g_tree_bg_tex = (Texture2D){ 0 };
    }
    g_tree_bg_ready = 0;
    if (g_bg_ready) {
        UnloadRenderTexture(g_bg_rt);
        g_bg_rt = (RenderTexture2D){ 0 };
        g_bg_ready = 0;
    }
}

static void DrawUnitHudAt(int cx, int cy, int hp, int max_hp, int level, int is_teal, float alpha,
                          int shield, int poisoned)
{
    char lv[8];
    char hp_s[16];
    int bar_w = S(52);
    int bar_h = 6;
    int bar_x = cx - bar_w / 2;
    int bar_y = cy + S(22);
    float ratio;
    int fill_w;
    Color fill = is_teal ? COL_TEAM_P : COL_TEAM_E;

    sprintf(lv, "Lv%d", level);
    DrawText(lv, cx - MeasureText(lv, S(10)) / 2, bar_y - S(11), S(10), Fade(COL_ACCENT, alpha));

    ratio = (max_hp > 0) ? (float)hp / (float)max_hp : 0;
    if (ratio < 0) ratio = 0;
    if (ratio > 1) ratio = 1;
    fill_w = (int)(bar_w * ratio);
    DrawRectangle(bar_x, bar_y, bar_w, bar_h, Fade(BLACK, 0.5f * alpha));
    DrawRectangle(bar_x, bar_y, fill_w, bar_h, Fade(fill, alpha));
    /* Poisoned: purple chunk on trailing HP (= next tick damage) */
    if (poisoned > 0 && hp > 0 && fill_w > 0) {
        int poison_hp = poisoned * POISON_TICK_DMG;
        int pw;
        if (poison_hp > hp) poison_hp = hp;
        pw = (int)((float)bar_w * ((float)poison_hp / (float)max_hp) + 0.5f);
        if (pw < 2) pw = 2;
        if (pw > fill_w) pw = fill_w;
        DrawRectangle(bar_x + fill_w - pw, bar_y, pw, bar_h, Fade(COL_POISON_TX, alpha));
    }
    DrawRectangleLinesEx((Rectangle){ (float)bar_x, (float)bar_y, (float)bar_w, (float)bar_h }, 1,
                         Fade(BLACK, 0.9f * alpha));
    sprintf(hp_s, "%d/%d", hp < 0 ? 0 : hp, max_hp);
    DrawText(hp_s, cx - MeasureText(hp_s, S(10)) / 2, bar_y + S(8), S(10), Fade(WHITE, 0.9f * alpha));

    if (shield > 0) {
        char sh[16];
        sprintf(sh, "%d", shield);
        DrawText(sh, cx - MeasureText(sh, S(10)) / 2, bar_y + S(18), S(10),
                 Fade((Color){ 120, 200, 255, 255 }, alpha));
    }
}

/* Board / UI item pictograms (not drawn on top of jellies). */
static void FillTri2(Vector2 a, Vector2 b, Vector2 c, Color col)
{
    DrawTriangle(a, b, c, col);
    DrawTriangle(a, c, b, col);
}

/* Heater shield: flat top, vertical sides, then taper to bottom tip. */
static void DrawHeaterOutline(int cx, int cy, float sc, float aspect_y, Vector2 out[5])
{
    float hw = 0.46f * sc;
    float half_h = 0.50f * sc * aspect_y;
    float top_y = cy - half_h;
    float shoulder_y = cy + 0.06f * sc * aspect_y;
    float tip_y = cy + half_h;

    out[0] = (Vector2){ cx - hw, top_y };       /* top-left */
    out[1] = (Vector2){ cx + hw, top_y };       /* top-right */
    out[2] = (Vector2){ cx + hw, shoulder_y };  /* right shoulder */
    out[3] = (Vector2){ cx, tip_y };            /* bottom tip */
    out[4] = (Vector2){ cx - hw, shoulder_y };  /* left shoulder */
}

static void DrawItemPictogram(ItemId type, int cx, int cy, float s, float alpha)
{
    Color a = Fade(COL_ACCENT, alpha);

    s *= (float)RENDER_SCALE;

    switch (type) {
    case ITEM_POISON: { /* purple bubble */
        Color bub = Fade(COL_POISON_TX, alpha);
        DrawCircle(cx, cy, (int)(7 * s), bub);
        DrawCircle(cx - (int)(2 * s), cy - (int)(2 * s), (int)(2 * s), Fade(WHITE, 0.55f * alpha));
        DrawCircleLines(cx, cy, (int)(7 * s), Fade(WHITE, 0.35f * alpha));
        break;
    }
    case ITEM_STUN: { /* yellow 5-point star */
        float r0 = 8.5f * s;
        float r1 = 3.6f * s;
        Vector2 tip[5];
        Vector2 dent[5];
        Vector2 ctr = { (float)cx, (float)cy };
        int k;
        for (k = 0; k < 5; k++) {
            float a0 = -1.5707963f + (float)k * 1.2566371f;
            float a1 = a0 + 0.6283185f;
            tip[k] = (Vector2){ cx + cosf(a0) * r0, cy + sinf(a0) * r0 };
            dent[k] = (Vector2){ cx + cosf(a1) * r1, cy + sinf(a1) * r1 };
        }
        for (k = 0; k < 5; k++) {
            FillTri2(ctr, tip[k], dent[k], a);
            FillTri2(ctr, dent[k], tip[(k + 1) % 5], a);
        }
        DrawCircle(cx, cy, (int)(2.5f * s), a);
        break;
    }
    case ITEM_AOE: { /* bomb: round body + plug + fuse; one thin rim on body only */
        Color body = Fade((Color){ 40, 40, 48, 255 }, alpha);
        Color cap = Fade((Color){ 90, 70, 50, 255 }, alpha);
        Color fuse = Fade((Color){ 255, 160, 60, 255 }, alpha);
        Color spark = Fade(COL_ACCENT, alpha);
        int by = cy + (int)(1 * s);
        int br = (int)(6 * s);

        DrawCircle(cx, by, br, body);
        DrawCircle(cx - (int)(2 * s), by - (int)(2 * s), (int)(1.8f * s),
                   Fade(WHITE, 0.20f * alpha));
        DrawCircleLines(cx, by, br + 1, Fade(fuse, 0.80f * alpha));

        DrawRectangle(cx - (int)(2 * s), cy - (int)(5 * s), (int)(4 * s), (int)(3 * s), cap);

        DrawLineEx((Vector2){ (float)cx, (float)(cy - 5 * s) },
                   (Vector2){ (float)(cx + 4 * s), (float)(cy - 9 * s) }, 1.5f * s, fuse);
        DrawCircle(cx + (int)(4 * s), cy - (int)(9 * s), (int)(2 * s), spark);
        break;
    }
    case ITEM_LVUP: { /* +1 in circle */
        DrawCircle(cx, cy, (int)(8 * s), Fade((Color){ 40, 90, 60, 255 }, alpha));
        DrawCircleLines(cx, cy, (int)(8 * s), a);
        DrawText("+1", cx - MeasureText("+1", (int)(10 * s)) / 2, cy - (int)(5 * s),
                 (int)(10 * s), a);
        break;
    }
    case ITEM_SHIELD: { /* round soap bubble (matches jelly shield language) */
        Color fill = Fade((Color){ 170, 225, 255, 255 }, 0.40f * alpha);
        Color ring_o = Fade((Color){ 100, 195, 255, 255 }, alpha);
        Color ring_i = Fade((Color){ 230, 250, 255, 255 }, alpha);
        int r = (int)(8.5f * s);
        DrawCircle(cx, cy, r, fill);
        DrawCircleLines(cx, cy, r, ring_o);
        DrawCircleLines(cx, cy, r - 2, ring_i);
        DrawCircleLines(cx, cy, r - 4, Fade(ring_o, 0.6f * alpha));
        DrawCircle(cx - (int)(3.0f * s), cy - (int)(3.0f * s), (int)(2.4f * s),
                   Fade(WHITE, 0.95f * alpha));
        break;
    }
    case ITEM_INVULN: { /* 5-gon heater: cream|gold split; centered with 1px top/bottom pad */
        Color rim = Fade((Color){ 70, 42, 8, 255 }, 0.70f * alpha);
        Color cream = Fade((Color){ 255, 246, 214, 255 }, alpha);
        Color gold = Fade((Color){ 230, 170, 40, 255 }, alpha);
        const float aspect_y = 1.10f;
        const float nudge_k = 0.16f;
        float max_ext = 8.5f * s - 1.0f; /* peer icon radius, 1px top+bottom margin */
        float half_h;
        float sc;
        float rim_w = 0.90f * s;
        int draw_cy;
        Vector2 po[5];
        Vector2 pi[5];
        Vector2 ctr;
        Vector2 mid_top;
        Vector2 mid_bot;
        int k;
        if (max_ext < 5.0f * s)
            max_ext = 5.0f * s;
        half_h = max_ext / (1.0f + nudge_k);
        sc = (half_h * 2.0f) / aspect_y;
        if (rim_w < 0.75f) rim_w = 0.75f;
        draw_cy = cy + (int)(half_h * nudge_k + 0.5f);
        ctr = (Vector2){ (float)cx, (float)draw_cy };
        DrawHeaterOutline(cx, draw_cy, sc, aspect_y, po);
        DrawHeaterOutline(cx, draw_cy, sc - rim_w, aspect_y, pi);
        for (k = 0; k < 5; k++)
            FillTri2(ctr, po[k], po[(k + 1) % 5], rim);
        mid_top = (Vector2){ (float)cx, pi[0].y };
        mid_bot = pi[3];
        FillTri2(mid_top, pi[0], pi[4], cream);
        FillTri2(mid_top, pi[4], mid_bot, cream);
        FillTri2(mid_top, pi[1], pi[2], gold);
        FillTri2(mid_top, pi[2], mid_bot, gold);
        DrawLineEx(mid_top, mid_bot, rim_w, rim);
        break;
    }
    case ITEM_HEAL: { /* green cross */
        Color gcol = Fade(COL_HEAL_TX, alpha);
        int t = (int)(3 * s);
        int arm = (int)(7 * s);
        DrawRectangle(cx - t / 2, cy - arm, t, arm * 2, gcol);
        DrawRectangle(cx - arm, cy - t / 2, arm * 2, t, gcol);
        break;
    }
    default:
        DrawCircle(cx, cy, (int)(6 * s), a);
        break;
    }
}

/* Dirt path in battle RT: y=130 h=95 → keep jelly centers on the road. */
static const int DIRT_PATH_Y = S(130);
static const int DIRT_PATH_H = S(95);
static const int TEAM_GAP_FROM_CENTER = S(58);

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
        x0 = (float)S(34);
        x1 = (float)SCREEN_W * 0.5f - (float)TEAM_GAP_FROM_CENTER;
    } else {
        x0 = (float)SCREEN_W - (float)S(34);
        x1 = (float)SCREEN_W * 0.5f + (float)TEAM_GAP_FROM_CENTER;
    }

    /* 4 units: 2x2 (order L->R already center-out / spawn sorted) */
    if (count == 4) {
        col = order % 2;
        row = order / 2; /* 0 = back/top, 1 = front/bottom */
        t = 0.28f + (float)col * 0.44f;
        *out_x = (int)(x0 + t * (x1 - x0));
        if (row == 0)
            *out_y = path0 - S(6);   /* back row higher */
        else
            *out_y = path1 - S(20);  /* front on path */
        return;
    }

    t = (count <= 1) ? 0.5f : (float)order / (float)(count - 1);
    *out_x = (int)(x0 + t * (x1 - x0));
    *out_y = mid_y;

    if (count > LAYOUT_SOFT_CAP) {
        if (order & 1)
            *out_y = path0 - S(6);
        else
            *out_y = path1 - S(20);
    }
}

static void TeamPlacementRect(int side_idx, Rectangle *out)
{
    int path0 = UI_TOPBAR_H + DIRT_PATH_Y;
    int path1 = path0 + DIRT_PATH_H;

    if (side_idx == 0) {
        out->x = (float)S(34);
        out->width = (float)SCREEN_W * 0.5f - (float)TEAM_GAP_FROM_CENTER - (float)S(34);
    } else {
        out->x = (float)SCREEN_W * 0.5f + (float)TEAM_GAP_FROM_CENTER;
        out->width = (float)SCREEN_W - (float)S(34) - out->x;
    }
    out->y = (float)(path0 - S(24));
    out->height = (float)(path1 + S(8) - (path0 - S(24)));
}

static Color TeamColorForSide(const Game *g, int side_idx)
{
    int is_teal = (side_idx == 0) ? g->player_is_teal : !g->player_is_teal;
    return is_teal ? COL_TEAM_P : COL_TEAM_E;
}

static Color TeamHiColorForSide(const Game *g, int side_idx)
{
    int is_teal = (side_idx == 0) ? g->player_is_teal : !g->player_is_teal;
    return is_teal ? COL_TEAM_P_HI : COL_TEAM_E_HI;
}

static void TickBoardEdgeFx(Game *g, float dt)
{
    if (!g->residual_combat || ReversiWinBonusActiveSide(g) < 0)
        return;
    g->board_edge_fx_t += dt;
}

static unsigned BoardEdgeHash(unsigned i, int salt)
{
    return i * 1103515245u + (unsigned)salt * 12345u + 67890u;
}

static void DrawReversiWinBonusVfx(const Game *g)
{
    Rectangle rc;
    Color team, hi;
    float t, pulse;
    int i, bx, by, wi;
    const int beam_n = 7;
    const int part_n = 20;

    wi = ReversiWinBonusActiveSide(g);
    if (!g->residual_combat || wi < 0)
        return;

    TeamPlacementRect(wi, &rc);
    team = TeamColorForSide(g, wi);
    hi = TeamHiColorForSide(g, wi);
    t = g->board_edge_fx_t;
    pulse = 0.55f + 0.45f * sinf(t * 4.5f);
    bx = (int)(rc.x + rc.width * 0.5f);
    by = (int)(rc.y + rc.height - 8.0f);

    for (i = 0; i < 3; i++) {
        float ring_t = 0.85f - (float)i * 0.2f;
        int rx = (int)(rc.width * 0.22f * ring_t);
        int ry = 10 + i * 3;
        DrawEllipse((float)bx, (float)by, (float)rx, (float)ry, Fade(team, 0.18f * pulse));
        DrawEllipseLines((float)bx, (float)by, (float)rx, (float)ry, Fade(hi, 0.35f * pulse));
    }

    for (i = 0; i < beam_n; i++) {
        float phase = (float)i * 1.7f;
        float scroll = fmodf(t * 120.0f + phase * 40.0f, rc.height + 60.0f);
        int bx2 = (int)(rc.x + rc.width * (0.12f + 0.76f * (float)i / (float)(beam_n - 1)));
        int beam_h = (int)(rc.height * 0.55f + 20.0f * sinf(t * 2.0f + phase));
        int beam_y = (int)(rc.y + rc.height - scroll);
        int bw = 4 + (i % 2);

        DrawRectangle(bx2 - bw / 2, beam_y, bw, beam_h, Fade(team, 0.12f));
        DrawRectangle(bx2 - 1, beam_y, 2, beam_h, Fade(hi, 0.45f * pulse));
    }

    for (i = 0; i < part_n; i++) {
        unsigned h = BoardEdgeHash(i, 77);
        float life = fmodf(t * (0.35f + (float)(h % 100) * 0.008f) +
                           (float)(h % 1000) * 0.001f, 1.0f);
        int px = (int)(rc.x + rc.width * ((float)(h % 1000) / 1000.0f));
        int py = (int)(rc.y + rc.height - life * (rc.height + 30.0f));
        int rad = 2 + (int)((h >> 4) % 3);
        float a = (1.0f - life) * 0.75f;

        if (life < 0.15f)
            a = life / 0.15f * 0.75f;
        DrawCircle((float)px, (float)py, (float)rad, Fade(hi, a));
    }
}

static void DrawReversiWinBonusBanner(const Game *g)
{
    Rectangle rc;
    Color team;
    char line2[32];
    const char *line1 = "REVERSI WIN BONUS!";
    float alpha;
    int wi, fs1 = S(15), fs2 = S(12), bonus;
    int x1, x2, y;

    wi = ReversiWinBonusActiveSide(g);
    if (!g->residual_combat || wi < 0)
        return;

    bonus = ReversiWinBonusAtk(g, wi);
    alpha = 0.45f + 0.55f * (0.5f + 0.5f * sinf(g->board_edge_fx_t * 2.5f));

    TeamPlacementRect(wi, &rc);
    team = TeamColorForSide(g, wi);
    sprintf(line2, "+%d ATK", bonus);
    y = (int)rc.y - S(32);
    x1 = (int)(rc.x + rc.width * 0.5f - (float)MeasureText(line1, fs1) * 0.5f);
    x2 = (int)(rc.x + rc.width * 0.5f - (float)MeasureText(line2, fs2) * 0.5f);

    DrawText(line1, x1 + 1, y + 1, fs1, Fade(BLACK, 0.5f * alpha));
    DrawText(line1, x1, y, fs1, Fade(team, alpha));
    DrawText(line2, x2 + 1, y + fs1 + 3, fs2, Fade(BLACK, 0.5f * alpha));
    DrawText(line2, x2, y + fs1 + 2, fs2, Fade(WHITE, alpha));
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

    if (g->summon_fly_n > 0) {
        g->summon_flying = 1;
        Audio_Play(SFX_SUMMON);
    }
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
            DrawCircleLines((int)sf->x1, (int)sf->y1, (int)((float)S(12) + pop * (float)S(18)),
                            Fade(COL_ACCENT, 1.0f - pop));
        }
    }
}

#include "jelly_sprites.inc"

static void JellyDrawExtents(int level, float scale_mul, int *half_w, int *half_h)
{
    int lv = level < 1 ? 1 : (level > 6 ? 6 : level);
    float s = scale_mul;
    int cell;
    int dw, dh;

    if (s < 0.35f) s = 0.35f;
    s *= (float)RENDER_SCALE;
    cell = (int)(s + 0.5f);
    if (cell < 1) cell = 1;
    dw = JELLY_PX_W[lv] * cell;
    dh = JELLY_PX_H[lv] * cell;
    if (half_w) *half_w = dw / 2;
    if (half_h) *half_h = dh / 2;
}

enum {
    JELLY_PX_EMPTY = 0,
    JELLY_PX_OUT = 1,
    JELLY_PX_BODY = 2,
    JELLY_PX_SHADE = 3,
    JELLY_PX_HI = 4,
    JELLY_PX_EYE = 5,
    JELLY_PX_GOLD = 6,
    JELLY_PX_GDK = 7,
    JELLY_PX_WHITE = 8
};

/* Pixel-art jelly from embedded maps (matches jelly_evolution_native).
 * flip_x: enemy side faces inward (toward center).
 * color_mode: NORMAL / POISON (pre-attack tint) / GOLD (invuln). */
static void DrawJellyScaled(int cx, int cy, int level, int is_teal, float alpha, float scale_mul,
                            int flip_x, int color_mode)
{
    int lv = level < 1 ? 1 : (level > 6 ? 6 : level);
    int sw = JELLY_PX_W[lv];
    int sh = JELLY_PX_H[lv];
    const unsigned char *map = JELLY_PX_MAP[lv];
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

    if (color_mode == JELLY_COLOR_GOLD) {
        body = COL_GOLD_BODY;
        hi = COL_GOLD_HI;
        shc = COL_GOLD_SH;
        outline = (Color){ 70, 48, 12, 255 };
    } else if (color_mode == JELLY_COLOR_POISON) {
        body = COL_POISON_BODY;
        hi = COL_POISON_HI;
        shc = COL_POISON_SH;
        outline = (Color){ 95, 48, 125, 255 };
    }

    if (s < 0.35f) s = 0.35f;
    s *= (float)RENDER_SCALE;
    {
        int cell = (int)(s + 0.5f);
        if (cell < 1) cell = 1;
        s = (float)cell;
        dw = sw * cell;
        dh = sh * cell;
    }
    ox = cx - dw / 2;
    /* Foot-align: all levels share the same baseline under cy. */
    oy = cy - dh + S(10);

    pal[JELLY_PX_EMPTY] = BLANK;
    pal[JELLY_PX_OUT] = outline;
    pal[JELLY_PX_BODY] = body;
    pal[JELLY_PX_SHADE] = shc;
    pal[JELLY_PX_HI] = hi;
    pal[JELLY_PX_EYE] = (Color){ 20, 20, 24, 255 };
    pal[JELLY_PX_GOLD] = gold;
    pal[JELLY_PX_GDK] = gold_dk;
    pal[JELLY_PX_WHITE] = WHITE;

    DrawEllipse(cx, oy + dh - 1, dw / 2 + 2, 3 + lv / 3, Fade(BLACK, 0.30f * alpha));

    /* 1px outline into empty neighbors (skips baked thick OUT ring on LV4–6). */
    for (y = 0; y < sh; y++) {
        for (x = 0; x < sw; x++) {
            int sx = flip_x ? (sw - 1 - x) : x;
            unsigned char c = map[y * sw + sx];
            int d;
            if (c == JELLY_PX_EMPTY || c == JELLY_PX_OUT) continue;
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
                    if (nc == JELLY_PX_EMPTY || nc == JELLY_PX_OUT) need = 1;
                }
                if (!need) continue;
                px = ox + (int)(nx * s);
                py = oy + (int)(ny * s);
                pw = (int)s;
                ph = (int)s;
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
            if (c == JELLY_PX_EMPTY || c == JELLY_PX_OUT) continue;
            px = ox + (int)(x * s);
            py = oy + (int)(y * s);
            pw = (int)s;
            ph = (int)s;
            if (pw < 1) pw = 1;
            if (ph < 1) ph = 1;
            col = pal[c];
            col.a = (unsigned char)(255.0f * alpha);
            DrawRectangle(px, py, pw, ph, col);
        }
    }
}

static void DrawFocusReticle(int cx, int cy, int hw, int hh)
{
    Color fc = { 255, 70, 70, 255 };
    Color fc2 = Fade((Color){ 255, 160, 60, 255 }, 0.85f);
    int bx = cx - hw - 8;
    int by = cy - hh - 10;
    int bw = hw * 2 + 16;
    int bh = hh * 2 + 16;
    int arm = 10;
    int gap = 5;
    int t = 2;

    DrawRectangle(bx, by, arm, t, fc);
    DrawRectangle(bx, by, t, arm, fc);
    DrawRectangle(bx + bw - arm, by, arm, t, fc);
    DrawRectangle(bx + bw - t, by, t, arm, fc);
    DrawRectangle(bx, by + bh - t, arm, t, fc);
    DrawRectangle(bx, by + bh - arm, t, arm, fc);
    DrawRectangle(bx + bw - arm, by + bh - t, arm, t, fc);
    DrawRectangle(bx + bw - t, by + bh - arm, t, arm, fc);
    DrawRectangle(cx - gap - 8, cy - 1, 8, 2, fc2);
    DrawRectangle(cx + gap, cy - 1, 8, 2, fc2);
    DrawRectangle(cx - 1, cy - gap - 8, 2, 8, fc2);
    DrawRectangle(cx - 1, cy + gap, 2, 8, fc2);
    DrawRectangle(cx - 2, cy - 2, 4, 4, fc);
}

static void DrawBattleSide(const Game *g, int side_idx, int is_teal, const int ghost_lv[LANE_N],
                           const uint8_t ghost_item[LANE_N])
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
            uint8_t mask = ghost_item ? ghost_item[lane] : 0;
            int disp_lv = lv;
            int disp_shield = 0;
            int color_mode;
            float ghost_alpha = 0.4f;

            if (mask & ITEM_MASK_LVUP) {
                if (disp_lv > 0) {
                    disp_lv += 1;
                    if (disp_lv > UNIT_LV_MAX) disp_lv = UNIT_LV_MAX;
                }
            }
            if (mask & ITEM_MASK_SHIELD)
                disp_shield = SHIELD_AMOUNT;
            color_mode = JellyBodyColorMode(g, side_idx, lane, (mask & ITEM_MASK_INVULN) != 0,
                                            (uint8_t)(mask & ITEM_MASK_ATTACH));
            if (mask & ITEM_MASK_LVUP) {
                float pulse = 0.5f + 0.5f * sinf((float)GetTime() * 10.0f);
                scale_mul = 1.0f + 0.08f * pulse;
            }

            if (disp_shield > 0)
                DrawShieldBubbleBehind(cx, cy, ghost_alpha, 0, 0, disp_lv, 1.0f);
            DrawJellyScaled(cx, cy, disp_lv, is_teal, ghost_alpha, scale_mul, side_idx != 0,
                            color_mode);
            DrawJellyItemIconsOverlay(cx, cy, disp_lv, ghost_alpha, 0, 0,
                                      (uint8_t)(mask & (uint8_t)~ITEM_MASK_HEAL));
            DrawUnitHudAt(cx, cy, UNIT_HP[disp_lv], UNIT_HP[disp_lv], disp_lv, is_teal,
                          0.45f, disp_shield, 0);
            DrawRectangleLinesEx((Rectangle){ (float)(cx - S(28)), (float)(cy - S(28)), S(56), S(56) }, 1,
                                 Fade(COL_ACCENT, 0.55f));
            continue;
        }

        {
            const Unit *u = &g->lanes[side_idx][lane];
            int draw_hp = u->hp;
            int is_atk = (g->combat_atk_side == side_idx && g->combat_atk_lane == lane);
            int is_tgt = (g->combat_tgt_side == side_idx && g->combat_tgt_lane == lane);
            int is_splash = 0;
            int color_mode = JELLY_COLOR_NORMAL;
            int is_stun_skip = (g->combat_phase == COMBAT_STUN_SKIP && is_atk);
            uint8_t disp_items = u->items;
            int disp_invuln = u->invuln;
            int disp_shield = u->shield;
            int disp_lvup = (g->lvup_fx_t[side_idx][lane] > 0);
            uint8_t overlay_items;
            int si = 0;

            if (ghost_item && ghost_item[lane]) {
                uint8_t mask = ghost_item[lane];
                disp_items = (uint8_t)(disp_items | (mask & ITEM_MASK_ATTACH));
                if (mask & ITEM_MASK_INVULN) disp_invuln = 1;
                if (mask & ITEM_MASK_SHIELD && disp_shield < SHIELD_AMOUNT)
                    disp_shield = SHIELD_AMOUNT;
                if (mask & ITEM_MASK_LVUP) disp_lvup = 1;
            }

            if (g->combat_phase == COMBAT_HIT || g->combat_phase == COMBAT_DEATH) {
                for (si = 0; si < g->combat_splash_n; si++) {
                    if (g->combat_tgt_side == side_idx && g->combat_splash_lane[si] == lane) {
                        is_splash = 1;
                        break;
                    }
                }
            }

            color_mode = JellyBodyColorMode(g, side_idx, lane, disp_invuln, disp_items);

            if (disp_lvup) {
                float pulse = g->lvup_fx_t[side_idx][lane] > 0
                    ? 0.5f + 0.5f * sinf(g->lvup_fx_t[side_idx][lane] * 10.0f)
                    : 0.5f + 0.5f * sinf((float)GetTime() * 10.0f);
                scale_mul = 1.0f + 0.08f * pulse;
            }

            if (g->combat_phase == COMBAT_ATTACK && is_atk) {
                float t = g->combat_anim_t / COMBAT_ATK_DUR;
                if (t > 1.0f) t = 1.0f;
                ox = (int)(toward * 28.0f * sinf(t * 3.14159265f));
            } else if ((g->combat_phase == COMBAT_HIT || g->combat_phase == COMBAT_DEATH) &&
                       (is_tgt || is_splash)) {
                float t = g->combat_anim_t /
                          (g->combat_phase == COMBAT_DEATH && is_tgt ? COMBAT_DEATH_DUR
                                                                     : COMBAT_HIT_DUR);
                int fx_hw, fx_hh;
                if (t > 1.0f) t = 1.0f;
                JellyDrawExtents(u->level, scale_mul, &fx_hw, &fx_hh);
                ox = (int)(-toward * (4.0f + fx_hw * 0.22f) * sinf(t * 3.14159265f * 3.0f));
                oy = (int)(-(2.0f + fx_hh * 0.12f) * sinf(t * 3.14159265f * 2.0f));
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
                oy -= (int)(t * (float)S(22));
            }

            if (disp_shield > 0)
                DrawShieldBubbleBehind(cx, cy, alpha, ox, oy, u->level, scale_mul);
            DrawJellyScaled(cx + ox, cy + oy, u->level, is_teal, alpha, scale_mul, side_idx != 0,
                            color_mode);

            if (side_idx == 1 && lane == g->focus_lane && u->alive) {
                int ring_hw, ring_hh;
                JellyDrawExtents(u->level, scale_mul, &ring_hw, &ring_hh);
                DrawFocusReticle(cx + ox, cy + oy, ring_hw, ring_hh);
            }

            overlay_items = disp_items;
            if (ghost_item && ghost_item[lane] && ghost_lv && ghost_lv[lane] > 0)
                overlay_items = (uint8_t)(overlay_items | (ghost_item[lane] & ITEM_MASK_HEAL));

            DrawJellyItemIconsOverlay(cx, cy, u->level, alpha, ox, oy, overlay_items);

            /* AOE attack: mark all other enemies during lunge */
            if (g->combat_phase == COMBAT_ATTACK && g->combat_atk_side >= 0) {
                const Unit *atk_u = &g->lanes[g->combat_atk_side][g->combat_atk_lane];
                if ((atk_u->items & ITEM_MASK_AOE) &&
                    side_idx == g->combat_tgt_side && u->alive &&
                    lane != g->combat_tgt_lane) {
                    float pulse = 0.45f + 0.35f * sinf(g->combat_anim_t * 14.0f);
                    DrawCircleLines(cx + ox, cy + oy, 26, Fade((Color){ 255, 140, 40, 255 }, pulse));
                    DrawCircleLines(cx + ox, cy + oy, 20, Fade((Color){ 255, 200, 80, 255 }, pulse));
                    DrawText("AOE", cx + ox - MeasureText("AOE", S(10)) / 2, cy + oy + S(22), S(10),
                             Fade((Color){ 255, 180, 60, 255 }, pulse));
                }
            }

            if (u->stunned || is_stun_skip) {
                float t = (float)GetTime();
                int k;
                int fx_hw, fx_hh;
                int jelly_top;
                int head_y;
                float orbit_r;

                JellyDrawExtents(u->level, scale_mul, &fx_hw, &fx_hh);
                /* Match DrawJellyScaled foot align: top = cy - dh + S(10). */
                jelly_top = cy + oy - fx_hh * 2 + S(10);
                head_y = jelly_top - S(6);
                orbit_r = (float)(S(5) + fx_hw / 5);
                if (orbit_r < 10.0f)
                    orbit_r = 10.0f;
                for (k = 0; k < 3; k++) {
                    float ang = t * 3.0f + (float)k * 2.094f;
                    int sx = cx + ox + (int)(cosf(ang) * orbit_r);
                    int sy = head_y + (int)(sinf(ang) * (orbit_r * 0.28f));
                    DrawCircle(sx, sy, 3, Fade(COL_ACCENT, alpha));
                    DrawCircle(sx, sy, 1, Fade(WHITE, alpha));
                }
            }

            /* Stunned unit's turn: blink outline + STUN label (no lunge) */
            if (is_stun_skip) {
                float blink = 0.4f + 0.6f * fabsf(sinf((float)GetTime() * 4.2f));
                int fx_hw, fx_hh;
                int jelly_top;
                int label_y;

                JellyDrawExtents(u->level, scale_mul, &fx_hw, &fx_hh);
                jelly_top = cy + oy - fx_hh * 2 + S(10);
                label_y = jelly_top - S(24);
                DrawCircleLines(cx + ox, cy + oy, fx_hw + S(8), Fade(COL_ACCENT, blink * alpha));
                DrawCircleLines(cx + ox, cy + oy, fx_hw + S(12), Fade(COL_ACCENT, blink * 0.7f * alpha));
                DrawText("STUN", cx + ox - MeasureText("STUN", S(12)) / 2, label_y, S(12),
                         Fade(COL_ACCENT, blink * alpha));
            }

            if (g->combat_phase == COMBAT_HIT && (is_tgt || is_splash)) {
                float flash = 1.0f - (g->combat_anim_t / COMBAT_HIT_DUR);
                int fx_hw, fx_hh, hit_rx, hit_ry;
                if (flash < 0) flash = 0;
                JellyDrawExtents(u->level, scale_mul, &fx_hw, &fx_hh);
                hit_rx = fx_hw + 4;
                hit_ry = fx_hh + 3;
                if (is_splash) {
                    float blast = flash;
                    DrawCircle(cx + ox, cy + oy,
                               (int)(fx_hw + 6 + (1.0f - blast) * fx_hw * 0.55f),
                               Fade((Color){ 255, 120, 40, 255 }, 0.55f * blast));
                    DrawCircleLines(cx + ox, cy + oy,
                                    (int)(fx_hw + 12 + (1.0f - blast) * fx_hw * 0.65f),
                                    Fade((Color){ 255, 200, 80, 255 }, blast));
                    DrawEllipse(cx + ox, cy + oy, hit_rx, hit_ry,
                                Fade((Color){ 255, 100, 40, 255 }, 0.4f * flash));
                } else {
                    DrawEllipse(cx + ox, cy + oy, hit_rx, hit_ry,
                                Fade((Color){ 255, 80, 80, 255 }, 0.5f * flash));
                }
            }

            if (g->combat_phase == COMBAT_DEATH && is_tgt) {
                float t = g->combat_anim_t / COMBAT_DEATH_DUR;
                int fx_hw, fx_hh;
                int k;
                if (t > 1.0f) t = 1.0f;
                JellyDrawExtents(u->level, scale_mul, &fx_hw, &fx_hh);
                for (k = 0; k < 6; k++) {
                    float ang = (float)k * 1.047f + t * 2.0f;
                    int px = cx + ox + (int)(cosf(ang) * (fx_hw * 0.45f + t * fx_hw * 1.15f));
                    int py = cy + oy + (int)(sinf(ang) * (fx_hh * 0.40f + t * fx_hh * 0.95f));
                    DrawCircle(px, py, 2 + u->level / 3 - (int)(t * 2.0f),
                               Fade((Color){ 255, 200, 120, 255 }, 1.0f - t));
                }
            }

            if (alpha > 0.15f)
                DrawUnitHudAt(cx + ox, cy + oy, draw_hp, u->max_hp, u->level, is_teal, alpha,
                              disp_shield, u->poisoned);

            if (g->combat_phase == COMBAT_HIT && is_tgt) {
                char dmg[12];
                float rise = g->combat_anim_t / COMBAT_HIT_DUR;
                int fx_hw, fx_hh;
                int dmg_font = 10 + u->level;
                if (dmg_font > 18) dmg_font = 18;
                JellyDrawExtents(u->level, scale_mul, &fx_hw, &fx_hh);
                if (g->combat_blocked)
                    sprintf(dmg, "0");
                else
                    sprintf(dmg, "-%d", g->combat_strike_dmg);
                DrawText(dmg, cx + ox + fx_hw - 2, cy + oy - fx_hh - S(4) - (int)(rise * (S(10) + u->level)),
                         dmg_font, Fade((Color){ 255, 90, 90, 255 }, 1.0f - rise * 0.35f));
            }
            if (g->combat_phase == COMBAT_HIT && is_splash) {
                char dmg[16];
                float rise = g->combat_anim_t / COMBAT_HIT_DUR;
                int fx_hw, fx_hh;
                int sd = 0;
                int si2;
                int splash_font = 12 + u->level;
                if (splash_font > 20) splash_font = 20;
                JellyDrawExtents(u->level, scale_mul, &fx_hw, &fx_hh);
                for (si2 = 0; si2 < g->combat_splash_n; si2++) {
                    if (g->combat_splash_lane[si2] == lane) {
                        sd = g->combat_splash_dmg[si2];
                        break;
                    }
                }
                sprintf(dmg, "-%d", sd);
                DrawText(dmg, cx + ox - MeasureText(dmg, splash_font) / 2,
                         cy + oy - fx_hh - 6 - (int)(rise * (S(12) + u->level)), splash_font,
                         Fade((Color){ 255, 160, 40, 255 }, 1.0f - rise * 0.25f));
            }

            if (g->poison_tick_fx_t[side_idx][lane] > 0) {
                char msg[16];
                float t = 1.0f - g->poison_tick_fx_t[side_idx][lane] / POISON_TICK_FX_DUR;
                int tick_dmg = u->poisoned * POISON_TICK_DMG;
                sprintf(msg, "-%d", tick_dmg);
                DrawText(msg, cx + S(18), cy - S(8) - (int)(t * S(18)), S(12),
                         Fade(COL_POISON_TX, 1.0f - t * 0.4f));
            }
            if (g->heal_fx_t[side_idx][lane] > 0) {
                char msg[8];
                float t = 1.0f - g->heal_fx_t[side_idx][lane] / HEAL_FX_DUR;
                sprintf(msg, "+%d", HEAL_AMOUNT);
                DrawText(msg, cx + S(18), cy - S(8) - (int)(t * S(18)), S(12),
                         Fade(COL_HEAL_TX, 1.0f - t * 0.4f));
            }

            if (ghost_lv && ghost_lv[lane] > 0) {
                char m[24];
                Color col = COL_ACCENT;
                if (u->level >= UNIT_LV_MAX) {
                    int hp_gain, shield_gain;
                    CalcLv6MergeGain(u->hp, u->max_hp, ghost_lv[lane], &hp_gain, &shield_gain);
                    if (shield_gain > 0) {
                        sprintf(m, "+%d", shield_gain);
                        col = (Color){ 120, 200, 255, 255 };
                    } else if (hp_gain > 0) {
                        sprintf(m, "+%d HP", hp_gain);
                        col = COL_HEAL_TX;
                    } else {
                        m[0] = '\0';
                    }
                } else {
                    sprintf(m, "+%d", ghost_lv[lane]);
                }
                if (m[0])
                    DrawText(m, cx + S(26), cy - S(12), S(14), col);
            }
        }
    }
}

static void DrawBattle(Game *g)
{
    int ghost_p[LANE_N];
    int ghost_e[LANE_N];
    uint8_t ghost_item_p[LANE_N];
    int d;
    int p_teal = g->player_is_teal;

    DrawGroundBackdrop();
    DrawReversiWinBonusVfx(g);
    memset(ghost_p, 0, sizeof(ghost_p));
    memset(ghost_e, 0, sizeof(ghost_e));
    memset(ghost_item_p, 0, sizeof(ghost_item_p));

    if (!g->animating && g->combat_phase == COMBAT_IDLE && !g->residual_combat && !g->board_over &&
        g->current == CELL_PLAYER && g->hover_r >= 0 &&
        g->legal[g->hover_r][g->hover_c]) {
        for (d = 0; d < LANE_N; d++) {
            int flips = CountFlipsDir(g->board, g->hover_r, g->hover_c, d, CELL_PLAYER);
            if (flips > UNIT_LV_MAX) flips = UNIT_LV_MAX;
            ghost_p[d] = flips;
        }
        PreviewHoverPickup(g, g->hover_r, g->hover_c, CELL_PLAYER, ghost_item_p);
    }

    DrawBattleSide(g, 0, p_teal, ghost_p, ghost_item_p);
    DrawBattleSide(g, 1, !p_teal, ghost_e, NULL);
    DrawReversiWinBonusBanner(g);

    if (g->combat_phase == COMBAT_ATTACK) {
        DrawText("ATK", SCREEN_W / 2 - MeasureText("ATK", S(16)) / 2,
                 UI_TOPBAR_H + S(8), S(16), COL_ACCENT);
    } else if (g->combat_phase == COMBAT_STUN_SKIP) {
        float blink = 0.45f + 0.55f * fabsf(sinf((float)GetTime() * 4.2f));
        DrawText("STUN", SCREEN_W / 2 - MeasureText("STUN", S(16)) / 2,
                 UI_TOPBAR_H + S(8), S(16), Fade(COL_ACCENT, blink));
    } else if (g->combat_phase == COMBAT_HIT) {
        DrawText("HIT", SCREEN_W / 2 - MeasureText("HIT", S(16)) / 2,
                 UI_TOPBAR_H + S(8), S(16), (Color){ 255, 120, 120, 255 });
    } else if (g->combat_phase == COMBAT_DEATH) {
        DrawText("KO", SCREEN_W / 2 - MeasureText("KO", S(16)) / 2,
                 UI_TOPBAR_H + S(8), S(16), (Color){ 255, 200, 80, 255 });
    } else if (g->residual_combat) {
        DrawText("BATTLE!", SCREEN_W / 2 - MeasureText("BATTLE!", S(18)) / 2,
                 UI_TOPBAR_H + UI_BATTLE_H / 2 - S(8), S(18), COL_ACCENT);
    }
}

static int ToolbarBtnY(void)
{
    return UI_TOPBAR_H + UI_BATTLE_H + S(6);
}

typedef enum {
    TB_PASS_SKIP = 0,
    TB_SPEED,
    TB_MUTE,
    TB_HELP
} ToolbarBtn;

static Rectangle ToolbarBtnRect(ToolbarBtn btn)
{
    int y = ToolbarBtnY();
    switch (btn) {
    case TB_PASS_SKIP: {
        /* Right-align with board wood frame outer edge. */
        int frame = S(14);
        int btn_w = S(64);
        int right = BoardOriginX() + BOARD_PX + frame;
        return (Rectangle){
            (float)(right - btn_w),
            (float)y,
            (float)btn_w, (float)S(32)
        };
    }
    case TB_SPEED:     return (Rectangle){ (float)(SCREEN_W / 2 - S(70)), (float)y, (float)S(40), (float)S(32) };
    case TB_MUTE:      return (Rectangle){ (float)(SCREEN_W / 2 - S(20)), (float)y, (float)S(40), (float)S(32) };
    case TB_HELP:      return (Rectangle){ (float)(SCREEN_W / 2 + S(30)), (float)y, (float)S(40), (float)S(32) };
    default:           return (Rectangle){ 0, 0, 0, 0 };
    }
}

static int ToolbarBtnHit(ToolbarBtn btn, int mx, int my)
{
    return CheckCollisionPointRec((Vector2){ (float)mx, (float)my }, ToolbarBtnRect(btn));
}

static int ToolbarSkipHit(int mx, int my)
{
    return ToolbarBtnHit(TB_PASS_SKIP, mx, my);
}

static const char *SpeedLabel(CombatSpeed speed)
{
    switch (speed) {
    case SPEED_2X: return "x2";
    case SPEED_4X: return "x4";
    default:       return "x1";
    }
}

enum {
    MUTE_PX_EMPTY = 0,
    MUTE_PX_OUT = 1,
    MUTE_PX_GOLD = 2,
    MUTE_PX_X = 3
};

#define MUTE_ICON_W 14
#define MUTE_ICON_H 9

/* 3x5 speaker body + right cone; right side is X (muted) or waves (unmuted). */
static const unsigned char MUTE_ICON_MAP[MUTE_ICON_H * MUTE_ICON_W] = {
    0,0,0,0,0,1,1,0, 0,0, 0,0,0,0,
    0,0,0,0,1,2,1,0, 0,0, 0,0,0,0,
    1,1,1,1,2,2,1,0, 3,0, 0,0,3,0,
    1,2,2,2,2,2,1,0, 0,3, 0,3,0,0,
    1,2,2,2,2,2,1,0, 0,0, 3,0,0,0,
    1,2,2,2,2,2,1,0, 0,3, 0,3,0,0,
    1,1,1,1,2,2,1,0, 3,0, 0,0,3,0,
    0,0,0,0,1,2,1,0, 0,0, 0,0,0,0,
    0,0,0,0,0,1,1,0, 0,0, 0,0,0,0,
};

/* Sound-on: two simple ) wave lines (1px left of previous). */
static const signed char MUTE_WAVE_PX[][2] = {
    {8, 2}, {8, 6},
    {9, 3}, {9, 4}, {9, 5},
    {11, 1}, {11, 7},
    {12, 2}, {12, 3}, {12, 4}, {12, 5}, {12, 6},
};

/* muted=1: speaker+X, muted=0: speaker+waves */
static void DrawMuteIcon(int cx, int cy, int muted)
{
    const int psz = 3;
    Color outline = { 20, 20, 22, 255 };
    Color gold = { 250, 220, 60, 255 };
    int ox = cx - (MUTE_ICON_W * psz) / 2;
    int oy = cy - (MUTE_ICON_H * psz) / 2;
    int x, y, idx, i;
    Color col;

    for (y = 0; y < MUTE_ICON_H; y++) {
        for (x = 0; x < MUTE_ICON_W; x++) {
            idx = y * MUTE_ICON_W + x;
            switch (MUTE_ICON_MAP[idx]) {
            case MUTE_PX_OUT:  col = outline; break;
            case MUTE_PX_GOLD: col = gold; break;
            case MUTE_PX_X:    if (!muted) continue; col = gold; break;
            default: continue;
            }
            DrawRectangle(ox + x * psz, oy + y * psz, psz, psz, col);
        }
    }
    if (!muted) {
        for (i = 0; i < (int)(sizeof(MUTE_WAVE_PX) / sizeof(MUTE_WAVE_PX[0])); i++) {
            DrawRectangle(ox + MUTE_WAVE_PX[i][0] * psz,
                          oy + MUTE_WAVE_PX[i][1] * psz,
                          psz, psz, gold);
        }
    }
}

static int BuildSideLayout(const Game *g, int side_idx, int *out_lane)
{
    int ent_lane[LANE_N];
    int ent_lv[LANE_N];
    int ent_seq[LANE_N];
    int slot[LANE_N];
    int n = 0;
    int i, lane;

    for (lane = 0; lane < LANE_N; lane++) {
        if (!g->lanes[side_idx][lane].alive) continue;
        ent_lane[n] = lane;
        ent_lv[n] = g->lanes[side_idx][lane].level;
        ent_seq[n] = g->lanes[side_idx][lane].spawn_seq;
        n++;
    }
    if (n <= 0) return 0;
    LayoutByLevelCenterOut(ent_lv, ent_seq, n, slot);
    for (i = 0; i < n; i++)
        out_lane[i] = ent_lane[slot[i]];
    return n;
}

static int EnemyLaneAtPoint(const Game *g, int mx, int my)
{
    int lanes[LANE_N];
    int n, i;

    if (mx < 0 || my < UI_TOPBAR_H || my >= UI_TOPBAR_H + UI_BATTLE_H)
        return -1;
    n = BuildSideLayout(g, 1, lanes);
    for (i = 0; i < n; i++) {
        int lane = lanes[i];
        int cx, cy, hw, hh;
        const Unit *u = &g->lanes[1][lane];
        UnitDisplayPos(1, i, n, &cx, &cy);
        JellyDrawExtents(u->level, 1.0f, &hw, &hh);
        if (mx >= cx - hw - 4 && mx <= cx + hw + 4 &&
            my >= cy - hh - 8 && my <= cy + hh + 12)
            return lane;
    }
    return -1;
}

static void TryFocusTargetInput(Game *g, Vector2 m)
{
    int lane;
    if (g->scene != SCENE_GAME || g->help_open) return;
    if (!IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) return;
    lane = EnemyLaneAtPoint(g, (int)m.x, (int)m.y);
    if (lane < 0) return;
    if (g->focus_lane == lane)
        g->focus_lane = -1;
    else
        g->focus_lane = lane;
    Audio_Play(SFX_FOCUS);
}

static void HandleToolbarInput(Game *g, Vector2 m)
{
    int mx = (int)m.x;
    int my = (int)m.y;
    int can_pass;

    if (g->scene != SCENE_GAME || !IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) return;

    if (ToolbarBtnHit(TB_HELP, mx, my)) {
        Audio_Play(SFX_CLICK);
        if (g->help_page < 0)
            HelpSetPage(g, 0);
        return;
    }
    if (g->help_open) return;

    if (ToolbarBtnHit(TB_SPEED, mx, my)) {
        Audio_Play(SFX_CLICK);
        g->combat_speed = (CombatSpeed)((g->combat_speed + 1) % 3);
        return;
    }
    if (ToolbarBtnHit(TB_MUTE, mx, my)) {
        ToggleGameMute(g);
        return;
    }
    if (g->residual_combat && ToolbarBtnHit(TB_PASS_SKIP, mx, my)) {
        Audio_Play(SFX_CLICK);
        RunVirtualResidualCombat(g);
        return;
    }
    can_pass = !g->animating && g->combat_phase == COMBAT_IDLE && !g->residual_combat &&
               g->current == CELL_PLAYER && !g->board_over;
    if (can_pass && ToolbarBtnHit(TB_PASS_SKIP, mx, my)) {
        Audio_Play(SFX_CLICK);
        PlayerSkipTurn(g);
    }
}

static void HelpSetPage(Game *g, int page)
{
    g->help_page = page;
    g->help_open = (page >= 0) ? 1 : 0;
}

typedef struct {
    Rectangle panel;
    Rectangle nav_bar;
    Rectangle btn_prev;
    Rectangle btn_next;
    Rectangle btn_close;
    int show_prev;
    int next_is_close;
    int page_text_y;
    int page_text_fs;
} HelpOverlayLayout;

#define HELP_PAGE_COUNT 3
#define HELP_PANEL_H (float)(680 * RENDER_SCALE)
#define HELP_NAV_BTN_H (float)S(40)
#define HELP_NAV_BTN_W (float)S(40)
#define HELP_FS_TITLE S(26)
#define HELP_FS_BODY S(19)
#define HELP_FS_BODY_GAP S(8)
#define HELP_FS_ITEM S(18)
#define HELP_FS_ITEM_GAP S(5)
#define HELP_FS_ITEM_ROW S(30)
#define HELP_FS_NAV S(20)
#define HELP_FS_CLOSE S(21)
#define HELP_FS_ARROW_BTN S(26)
#define HELP_FS_CAP S(16)

#define HELP_CLOSE_BTN_SZ (float)S(36)
/* Same inset for close (top/right) and nav arrows (left/right/bottom). */
#define HELP_EDGE_INSET (float)S(16)
#define HELP_TITLE_Y (UI_TOPBAR_H + S(14))
/* Content starts below the top-right close button. */
#define HELP_CONTENT_Y (UI_TOPBAR_H + S(8) + (int)HELP_EDGE_INSET + (int)HELP_CLOSE_BTN_SZ + S(10))

static HelpOverlayLayout HelpOverlayLayoutGet(int page)
{
    HelpOverlayLayout L;
    float btn_y;
    float close_w = 68.0f;

    L.panel = (Rectangle){ (float)S(24), (float)(UI_TOPBAR_H + S(8)), (float)S(432), HELP_PANEL_H };
    L.btn_close = (Rectangle){
        L.panel.x + L.panel.width - HELP_EDGE_INSET - HELP_CLOSE_BTN_SZ,
        L.panel.y + HELP_EDGE_INSET,
        HELP_CLOSE_BTN_SZ, HELP_CLOSE_BTN_SZ
    };
    btn_y = L.panel.y + L.panel.height - HELP_EDGE_INSET - HELP_NAV_BTN_H;
    L.nav_bar = (Rectangle){ L.panel.x, btn_y, L.panel.width, HELP_NAV_BTN_H };
    L.page_text_fs = HELP_FS_NAV;
    L.page_text_y = (int)(btn_y + (HELP_NAV_BTN_H - (float)L.page_text_fs) * 0.5f);
    L.show_prev = (page > 0) ? 1 : 0;
    L.next_is_close = (page >= HELP_PAGE_COUNT - 1) ? 1 : 0;
    L.btn_prev = (Rectangle){ L.panel.x + HELP_EDGE_INSET, btn_y, HELP_NAV_BTN_W, HELP_NAV_BTN_H };
    if (L.next_is_close && TutorialFont_Ready())
        close_w = (float)TutorialFont_Measure(TUT_BTN_CLOSE, HELP_FS_CLOSE) + (float)S(20);
    if (L.next_is_close)
        L.btn_next = (Rectangle){
            L.panel.x + L.panel.width - HELP_EDGE_INSET - close_w, btn_y, close_w, HELP_NAV_BTN_H
        };
    else
        L.btn_next = (Rectangle){
            L.panel.x + L.panel.width - HELP_EDGE_INSET - HELP_NAV_BTN_W, btn_y,
            HELP_NAV_BTN_W, HELP_NAV_BTN_H
        };
    return L;
}

static void DrawHelpCloseBtn(Rectangle r)
{
    float pad = (float)S(8);
    float thick = (float)S(2);

    DrawRectangle((int)r.x, (int)r.y, (int)r.width, (int)r.height, Fade(BLACK, 0.35f));
    DrawRectangleLinesEx(r, (float)S(2), Fade(WHITE, 0.45f));
    DrawLineEx((Vector2){ r.x + pad, r.y + pad },
               (Vector2){ r.x + r.width - pad, r.y + r.height - pad }, thick, WHITE);
    DrawLineEx((Vector2){ r.x + r.width - pad, r.y + pad },
               (Vector2){ r.x + pad, r.y + r.height - pad }, thick, WHITE);
}

static void DrawHelpArrowBtn(Rectangle r, int point_right)
{
    const char *label = point_right ? TUT_ARROW_RIGHT : TUT_ARROW_LEFT;
    int fs = HELP_FS_ARROW_BTN;
    int tw;

    DrawRectangle((int)r.x, (int)r.y, (int)r.width, (int)r.height, (Color){ 40, 90, 55, 255 });
    DrawRectangleLinesEx(r, 2, COL_LEAF);
    tw = TutorialFont_Measure(label, fs);
    TutorialFont_Draw(label, (int)r.x + ((int)r.width - tw) / 2, (int)r.y + ((int)r.height - fs) / 2, fs,
                      COL_ACCENT);
}

static void DrawKoMenuBtn(Rectangle r, const char *label)
{
    int fs = HELP_FS_CLOSE;
    int tw;

    DrawRectangle((int)r.x, (int)r.y, (int)r.width, (int)r.height, (Color){ 40, 90, 55, 255 });
    DrawRectangleLinesEx(r, 2, COL_LEAF);
    tw = TutorialFont_Measure(label, fs);
    TutorialFont_Draw(label, (int)r.x + ((int)r.width - tw) / 2, (int)r.y + ((int)r.height - fs) / 2, fs,
                      WHITE);
}

static void DrawHelpPanelChrome(int page)
{
    HelpOverlayLayout L = HelpOverlayLayoutGet(page);
    char page_s[16];
    int page_w;

    DrawRectangle(0, 0, SCREEN_W, SCREEN_H, Fade(BLACK, 0.65f));
    DrawRectangle((int)L.panel.x, (int)L.panel.y, (int)L.panel.width, (int)L.panel.height,
                  (Color){ 18, 34, 26, 245 });
    DrawRectangleLinesEx(L.panel, 2, COL_LEAF);
    DrawHelpCloseBtn(L.btn_close);

    if (L.show_prev)
        DrawHelpArrowBtn(L.btn_prev, 0);
    if (L.next_is_close)
        DrawKoMenuBtn(L.btn_next, TUT_BTN_CLOSE);
    else
        DrawHelpArrowBtn(L.btn_next, 1);

    snprintf(page_s, sizeof(page_s), "%d / %d", page + 1, HELP_PAGE_COUNT);
    page_w = TutorialFont_Measure(page_s, L.page_text_fs);
    TutorialFont_Draw(page_s, (int)(L.panel.x + (L.panel.width - (float)page_w) * 0.5f), L.page_text_y,
                      L.page_text_fs, COL_ACCENT);
}

#define HELP_RULE_BLOCK_H S(170)
#define HELP_RULE_BLOCK_GAP S(12)
#define HELP_RULE_BLOCK_STEP (HELP_RULE_BLOCK_H + HELP_RULE_BLOCK_GAP)
#define HELP_RULE_ILLUST_W S(128)
#define HELP_RULE_ILLUST_X0 S(36)
#define HELP_RULE_ILLUST_CX (HELP_RULE_ILLUST_X0 + HELP_RULE_ILLUST_W / 2)
#define HELP_RULE_ILLUST_PAD S(4)
#define HELP_RULE_ILLUST_BODY_H (HELP_RULE_BLOCK_H - 8)
#define HELP_RULE_TEXT_X S(176)
#define HELP_RULE_TEXT_W S(248)
#define HELP_ITEM_LIST_X S(48)
#define HELP_ITEM_LIST_W S(384)
#define HELP_ILLUST_INSET S(3)
#define HELP_ILLUST_IW (HELP_RULE_ILLUST_W - HELP_ILLUST_INSET * 2)
#define HELP_ILLUST_IH (HELP_RULE_ILLUST_BODY_H - HELP_ILLUST_INSET * 2)
#define HELP_P3_X S(48)
#define HELP_P3_W S(384)
#define HELP_P3_CELL_W (HELP_P3_W / 3)
#define HELP_P3_CELL_ILLUST_H S(92)
#define HELP_P2_TEAM_OFFSET S(38)

static int HelpIllustBoxCx(void)
{
    return HELP_RULE_ILLUST_X0 + HELP_RULE_ILLUST_W / 2;
}

static int HelpIllustBoxCy(int block_y)
{
    return block_y + HELP_RULE_ILLUST_BODY_H / 2;
}

static void HelpIllustCenterDelta(int block_y, int left, int top, int right, int bottom, int *dx, int *dy)
{
    *dx = HelpIllustBoxCx() - (left + right) / 2;
    *dy = HelpIllustBoxCy(block_y) - (top + bottom) / 2;
}

static void HelpIllustBboxExpand(int *left, int *top, int *right, int *bottom,
                               int nl, int nt, int nr, int nb)
{
    if (nl < *left) *left = nl;
    if (nt < *top) *top = nt;
    if (nr > *right) *right = nr;
    if (nb > *bottom) *bottom = nb;
}

static void DrawTutorialMiniCell(int x, int y, int cs, int dark, int has_stone, int is_teal, int accent_ring)
{
    Color cell = dark ? COL_CELL_B : COL_CELL_A;

    DrawRectangle(x + S(1), y + S(1), cs - S(2), cs - S(2), cell);
    if (has_stone)
        DrawStone(x + cs / 2, y + cs / 2, cs / 2 - S(2), is_teal);
    if (accent_ring)
        DrawRectangleLinesEx((Rectangle){ (float)x + 0.5f, (float)y + 0.5f, (float)cs - 1.0f, (float)cs - 1.0f },
                             (float)S(2), COL_ACCENT);
}

static void DrawTutorialArrow(int x0, int y0, int x1, int y1, Color col, float thick)
{
    float dx = (float)(x1 - x0);
    float dy = (float)(y1 - y0);
    float len = sqrtf(dx * dx + dy * dy);
    float ux;
    float uy;
    Vector2 tip;
    Vector2 left;
    Vector2 right;
    float head;
    float wing;

    thick *= (float)RENDER_SCALE;
    head = thick * 3.2f;
    wing = thick * 1.8f;

    if (len < 1.0f)
        return;
    ux = dx / len;
    uy = dy / len;
    DrawLineEx((Vector2){ (float)x0, (float)y0 },
               (Vector2){ (float)x1 - ux * head * 0.55f, (float)y1 - uy * head * 0.55f },
               thick, col);
    tip = (Vector2){ (float)x1, (float)y1 };
    left = (Vector2){ tip.x - ux * head - uy * wing, tip.y - uy * head + ux * wing };
    right = (Vector2){ tip.x - ux * head + uy * wing, tip.y - uy * head - ux * wing };
    DrawTriangle(tip, left, right, col);
}

static void DrawTutorialLaneRow(int x, int y, int lv, int is_teal, int hp_pct, int focus)
{
    const float scale = 0.68f;
    int bar_w = S(40);
    int fill_w = bar_w * hp_pct / S(100);
    int bar_y = y + S(15);

    if (focus)
        DrawFocusReticle(x, y, S(13), S(11));
    DrawJellyScaled(x, y, lv, is_teal, 1.0f, scale, 0, JELLY_COLOR_NORMAL);
    DrawRectangle(x - bar_w / 2, bar_y, bar_w, S(4), Fade(BLACK, 0.45f));
    DrawRectangle(x - bar_w / 2, bar_y, fill_w, S(4), is_teal ? COL_TEAM_P : COL_TEAM_E);
    DrawRectangleLinesEx((Rectangle){ (float)(x - bar_w / 2), (float)bar_y, (float)bar_w, (float)S(4) },
                         1, Fade(BLACK, 0.9f));
}

static void DrawTutorialCrossMark(int cx, int cy, float half, Color col)
{
    float thick = (float)S(2);

    DrawLineEx((Vector2){ cx - half, cy - half }, (Vector2){ cx + half, cy + half }, thick, col);
    DrawLineEx((Vector2){ cx - half, cy + half }, (Vector2){ cx + half, cy - half }, thick, col);
}

static void DrawTutorialStunDots(int cx, int head_y, float alpha)
{
    int k;

    for (k = 0; k < 3; k++) {
        float ang = -1.5707963f + (float)k * 2.0943951f;
        int sx = cx + (int)(cosf(ang) * (float)S(5));
        int sy = head_y + (int)(sinf(ang) * (float)S(2));

        DrawCircle(sx, sy, S(2), Fade(COL_ACCENT, alpha));
        DrawCircle(sx, sy, S(1), Fade(WHITE, alpha * 0.85f));
    }
}

static void DrawTutorialBonusMock(int x, int y)
{
    const int fs_title = S(12);
    const int fs_atk = S(11);
    int x1 = x - TutorialFont_Measure(TUT_BONUS_TITLE, fs_title) / 2;
    int x2 = x - TutorialFont_Measure(TUT_BONUS_ATK, fs_atk) / 2;

    TutorialFont_Draw(TUT_BONUS_TITLE, x1, y, fs_title, COL_TEAM_P);
    TutorialFont_Draw(TUT_BONUS_ATK, x2, y + S(16), fs_atk, WHITE);
}

static const char *HelpRuleStripNumber(const char *text, int *out_num)
{
    if (text && text[0] >= '1' && text[0] <= '9' && text[1] == '.' && text[2] == ' ') {
        if (out_num)
            *out_num = text[0] - '0';
        return text + 3;
    }
    if (out_num)
        *out_num = 0;
    return text ? text : "";
}

static void DrawHelpNumberBadge(int cx, int cy, int num)
{
    char buf[4];
    int fs = HELP_FS_BODY;
    int r = S(11);
    int tw;

    sprintf(buf, "%d", num);
    DrawCircle(cx, cy, r, (Color){ 40, 90, 55, 255 });
    DrawCircleLines(cx, cy, r, COL_LEAF);
    tw = TutorialFont_Measure(buf, fs);
    TutorialFont_Draw(buf, cx - tw / 2, cy - fs / 2, fs, COL_ACCENT);
}

static void DrawHelpRuleBlock(int y, const char *text, void (*draw_illust)(int))
{
    const int card_x = S(32);
    const int card_w = S(416);
    const int card_pad = S(2);
    int num = 0;
    const char *body;
    int badge_cx;
    int badge_cy;
    int text_x;
    int text_w;

    body = HelpRuleStripNumber(text, &num);
    DrawRectangle(card_x, y - card_pad, card_w, HELP_RULE_ILLUST_BODY_H + card_pad * 2,
                  Fade(BLACK, 0.22f));
    DrawRectangleLinesEx(
        (Rectangle){ (float)card_x, (float)(y - card_pad), (float)card_w,
                     (float)(HELP_RULE_ILLUST_BODY_H + card_pad * 2) },
        1, Fade(COL_LEAF, 0.28f));

    DrawRectangle(HELP_RULE_ILLUST_X0, y, HELP_RULE_ILLUST_W, HELP_RULE_ILLUST_BODY_H,
                  Fade(BLACK, 0.18f));
    DrawRectangleLinesEx((Rectangle){ (float)HELP_RULE_ILLUST_X0, (float)y, (float)HELP_RULE_ILLUST_W,
                                      (float)HELP_RULE_ILLUST_BODY_H },
                         1, Fade(COL_LEAF, 0.35f));
    if (draw_illust) {
        BeginScissorMode(HELP_RULE_ILLUST_X0, y, HELP_RULE_ILLUST_W, HELP_RULE_ILLUST_BODY_H);
        draw_illust(y);
        EndScissorMode();
    }

    badge_cx = HELP_RULE_TEXT_X + S(11);
    badge_cy = y + S(8) + HELP_FS_BODY / 2;
    text_x = HELP_RULE_TEXT_X;
    text_w = HELP_RULE_TEXT_W;
    if (num > 0) {
        DrawHelpNumberBadge(badge_cx, badge_cy, num);
        text_x = HELP_RULE_TEXT_X + S(28);
        text_w = HELP_RULE_TEXT_W - S(28);
    }
    TutorialFont_DrawWrapped(body, text_x, y + S(8), text_w, HELP_FS_BODY, HELP_FS_BODY_GAP, WHITE);
}

static void DrawTutorialIllustP1_1(int block_y)
{
    const int cs = HELP_ILLUST_IW / 5;
    const int content_h = cs + S(10) + S(22);
    const int oy = block_y + (HELP_RULE_ILLUST_BODY_H - content_h) / 2;
    const int ox = HelpIllustBoxCx() - (5 * cs) / 2;
    const int row2y = oy + cs + S(10);
    const float jelly_scale = 0.84f;
    const int jelly_lv = 3;
    int jelly_cell = (int)(jelly_scale * (float)RENDER_SCALE + 0.5f);
    int jelly_foot;
    int jelly_mid_y;
    int jelly_dh;
    int i;
    static const int dark[5] = { 1, 0, 1, 0, 1 };
    static const int teal[5] = { 1, 0, 0, 0, 1 };
    static const int stone[5] = { 1, 1, 1, 1, 1 };

    if (jelly_cell < 1)
        jelly_cell = 1;
    jelly_dh = JELLY_PX_H[jelly_lv] * jelly_cell;
    jelly_foot = row2y + S(8);
    jelly_mid_y = jelly_foot - jelly_dh / 2 + S(10);

    for (i = 0; i < 5; i++) {
        int cx = ox + i * cs;
        int accent = (i == 4);
        int flip = (i >= 1 && i <= 3);

        DrawTutorialMiniCell(cx, oy, cs, dark[i], stone[i], teal[i], accent);
        if (flip)
            DrawRectangleLinesEx((Rectangle){ (float)cx + 1.0f, (float)oy + 1.0f, (float)cs - 2.0f, (float)cs - 2.0f },
                                 (float)S(2), Fade(COL_LEAF, 0.85f));
    }
    DrawTutorialArrow(HelpIllustBoxCx() - S(24), jelly_mid_y, HelpIllustBoxCx() - S(4), jelly_mid_y, COL_ACCENT,
                      2.6f);
    DrawJellyScaled(HelpIllustBoxCx() + S(16), jelly_foot, jelly_lv, 1, 1.0f, jelly_scale, 0,
                    JELLY_COLOR_NORMAL);
    TutorialFont_Draw(TUT_ILLUST_LV, HelpIllustBoxCx() - S(10), jelly_foot + S(14), HELP_FS_CAP, COL_ACCENT);
}

static void DrawTutorialIllustP1_2(int block_y)
{
    const float dir_scale = 0.42f;
    const int lv = 2;
    const int dh = (int)(JELLY_PX_H[lv] * dir_scale * (float)RENDER_SCALE + 0.5f);
    const int dw = (int)(JELLY_PX_W[lv] * dir_scale * (float)RENDER_SCALE + 0.5f);
    const int jelly_gap = S(4);
    const int side_margin = jelly_gap + dw / 2 + S(2);
    const int cs = (HELP_RULE_ILLUST_W - 2 * side_margin - S(8)) / 5;
    const int board_h = 5 * cs;
    int ox = -2 * cs - cs / 2;
    int oy = -2 * cs - cs / 2;
    int cx = 0;
    int cy = 0;
    int up_y = oy - jelly_gap - S(10);
    int down_y = oy + board_h + jelly_gap + dh - S(10);
    int lx = ox - jelly_gap - dw / 2;
    int rx = ox + board_h + jelly_gap + dw / 2;
    int left = ox;
    int top = up_y - dh + S(10);
    int right = ox + board_h;
    int bottom = down_y + S(10);
    int dx, dy;
    static const struct {
        int r, c, accent, flip, is_teal;
    } cells[] = {
        { 0, 2, 0, 0, 1 },
        { 1, 2, 0, 1, 0 },
        { 2, 0, 0, 0, 1 },
        { 2, 1, 0, 1, 0 },
        { 2, 2, 1, 0, 1 },
        { 2, 3, 0, 1, 0 },
        { 2, 4, 0, 0, 1 },
        { 3, 2, 0, 1, 0 },
        { 4, 2, 0, 0, 1 },
    };
    int i;

    HelpIllustBboxExpand(&left, &top, &right, &bottom, lx - dw / 2, cy - dh + S(10), rx + dw / 2, cy + S(10));
    HelpIllustCenterDelta(block_y, left, top, right, bottom, &dx, &dy);
    cx += dx;
    cy += dy;
    ox += dx;
    oy += dy;
    up_y += dy;
    down_y += dy;
    lx += dx;
    rx += dx;

    for (i = 0; i < (int)(sizeof(cells) / sizeof(cells[0])); i++) {
        int x = ox + cells[i].c * cs;
        int yy = oy + cells[i].r * cs;
        int dark = ((cells[i].r + cells[i].c) & 1) ? 1 : 0;

        DrawTutorialMiniCell(x, yy, cs, dark, 1, cells[i].is_teal, cells[i].accent);
        if (cells[i].flip)
            DrawRectangleLinesEx((Rectangle){ (float)x + 1.0f, (float)yy + 1.0f, (float)cs - 2.0f, (float)cs - 2.0f },
                                 (float)S(2), Fade(COL_LEAF, 0.55f));
    }

    DrawTutorialArrow(cx, cy, cx, up_y + S(2), COL_ACCENT, 2.0f);
    DrawTutorialArrow(cx, cy, cx, down_y - S(2), COL_ACCENT, 2.0f);
    DrawTutorialArrow(cx, cy, lx + S(2), cy, COL_ACCENT, 2.0f);
    DrawTutorialArrow(cx, cy, rx - S(2), cy, COL_ACCENT, 2.0f);
    DrawJellyScaled(cx, up_y, lv, 1, 1.0f, dir_scale, 0, JELLY_COLOR_NORMAL);
    DrawJellyScaled(cx, down_y, lv, 1, 1.0f, dir_scale, 0, JELLY_COLOR_NORMAL);
    DrawJellyScaled(lx, cy, lv, 1, 1.0f, dir_scale, 0, JELLY_COLOR_NORMAL);
    DrawJellyScaled(rx, cy, lv, 1, 1.0f, dir_scale, 0, JELLY_COLOR_NORMAL);
}

static void DrawTutorialIllustP1_3(int block_y)
{
    const float max_scale = 0.88f;
    const float scales[3] = { 0.78f, 0.82f, max_scale };
    const int levels[3] = { 2, 3, 5 };
    const int jx[3] = { -S(50), -S(10), S(34) };
    const int sym_fs = S(16);
    int foot_cy = 0;
    int cx = 0;
    int sym_y = foot_cy - (int)(JELLY_PX_H[5] * max_scale * 0.5f + 0.5f) + S(5) - sym_fs / 2 + S(8);
    int cap_w = TutorialFont_Measure(TUT_CAP_MERGE, HELP_FS_CAP);
    int left = 9999;
    int top = 9999;
    int right = -9999;
    int bottom = -9999;
    int dx, dy;
    int i;

    for (i = 0; i < 3; i++) {
        int jcx = cx + jx[i];
        int dh = (int)(JELLY_PX_H[levels[i]] * scales[i] * (float)RENDER_SCALE + 0.5f);
        int hw = (int)(JELLY_PX_W[levels[i]] * scales[i] * (float)RENDER_SCALE + 0.5f) / 2;

        HelpIllustBboxExpand(&left, &top, &right, &bottom,
                             jcx - hw, foot_cy - dh + S(10), jcx + hw, foot_cy + S(10));
    }
    HelpIllustBboxExpand(&left, &top, &right, &bottom,
                         cx - S(30) - MeasureText("+", sym_fs) / 2, sym_y,
                         cx - S(30) + MeasureText("+", sym_fs) / 2, sym_y + sym_fs);
    HelpIllustBboxExpand(&left, &top, &right, &bottom,
                         cx + S(12) - MeasureText("=", sym_fs) / 2, sym_y,
                         cx + S(12) + MeasureText("=", sym_fs) / 2, sym_y + sym_fs);
    HelpIllustCenterDelta(block_y, left, top, right, bottom, &dx, &dy);

    cx += dx;
    foot_cy += dy;
    sym_y += dy;

    DrawJellyScaled(cx - S(50), foot_cy, 2, 1, 1.0f, scales[0], 0, JELLY_COLOR_NORMAL);
    DrawText("+", cx - S(30) - MeasureText("+", sym_fs) / 2, sym_y, sym_fs, COL_ACCENT);
    DrawJellyScaled(cx - S(10), foot_cy, 3, 1, 1.0f, scales[1], 0, JELLY_COLOR_NORMAL);
    DrawText("=", cx + S(12) - MeasureText("=", sym_fs) / 2, sym_y, sym_fs, COL_ACCENT);
    DrawJellyScaled(cx + S(34), foot_cy, 5, 1, 1.0f, scales[2], 0, JELLY_COLOR_NORMAL);
    TutorialFont_Draw(TUT_CAP_MERGE, HelpIllustBoxCx() - cap_w / 2,
                      block_y + HELP_RULE_ILLUST_BODY_H - S(18), HELP_FS_CAP, COL_ACCENT);
}

static void DrawTutorialIllustP2_1(int block_y)
{
    int cy = HelpIllustBoxCy(block_y);
    int mid_x = HelpIllustBoxCx();
    int lx = mid_x - HELP_P2_TEAM_OFFSET;
    int rx = mid_x + HELP_P2_TEAM_OFFSET;

    DrawTutorialLaneRow(lx, cy - S(16), 2, 1, 90, 0);
    DrawTutorialLaneRow(lx, cy + S(16), 1, 1, 100, 0);
    TutorialFont_Draw(TUT_ILLUST_VS, mid_x - TutorialFont_Measure(TUT_ILLUST_VS, HELP_FS_CAP) / 2,
                      cy - S(4), HELP_FS_CAP, COL_ACCENT);
    DrawTutorialLaneRow(rx, cy - S(16), 2, 0, 70, 0);
    DrawTutorialLaneRow(rx, cy + S(16), 1, 0, 55, 0);
    DrawTutorialArrow(mid_x, cy + S(16), mid_x, cy + S(30), COL_ACCENT, 2.2f);
    TutorialFont_Draw(TUT_ILLUST_ATK, mid_x - TutorialFont_Measure(TUT_ILLUST_ATK, HELP_FS_CAP) / 2,
                      cy + S(32), HELP_FS_CAP, COL_ACCENT);
}

static void DrawTutorialIllustP2_2(int block_y)
{
    int cy = HelpIllustBoxCy(block_y);
    int mid_x = HelpIllustBoxCx();
    int lx = mid_x - HELP_P2_TEAM_OFFSET;
    int rx = mid_x + HELP_P2_TEAM_OFFSET;
    int cap_x = mid_x - TutorialFont_Measure(TUT_CAP_FOCUS, HELP_FS_CAP) / 2;

    DrawTutorialLaneRow(lx, cy - S(18), 2, 0, 35, 0);
    DrawTutorialLaneRow(lx, cy + S(18), 3, 0, 80, 0);
    DrawTutorialLaneRow(rx, cy, 2, 0, 25, 1);
    TutorialFont_Draw(TUT_CAP_FOCUS, cap_x, block_y + HELP_RULE_ILLUST_BODY_H - S(18), HELP_FS_CAP, COL_ACCENT);
}

static void DrawTutorialIllustP2_3(int block_y)
{
    const float dead_scale = 0.58f;
    int cx = HelpIllustBoxCx();
    int foot_cy = HelpIllustBoxCy(block_y) + S(8);
    int ally_x = cx - S(34);
    int dead_x = cx + S(22);
    int dead_dh = (int)(JELLY_PX_H[2] * dead_scale * (float)RENDER_SCALE + 0.5f);
    int mark_cy = foot_cy - dead_dh / 2 + S(5);

    DrawTutorialBonusMock(cx, block_y + S(8));
    DrawJellyScaled(ally_x, foot_cy, 3, 1, 1.0f, 0.82f, 0, JELLY_COLOR_NORMAL);
    DrawJellyScaled(dead_x, foot_cy, 2, 0, 0.52f, dead_scale, 0, JELLY_COLOR_NORMAL);
    DrawTutorialCrossMark(dead_x, mark_cy, (float)S(8), Fade(COL_TEAM_E, 0.9f));
}

static void DrawTutorialMiniHpBar(int cx, int cy, int hp, int max_hp, int poisoned, int shield, float alpha)
{
    int bar_w = S(38);
    int bar_h = S(4);
    int bar_x = cx - bar_w / 2;
    int fill_w;
    float ratio;
    Color fill = COL_TEAM_P;

    if (max_hp < 1)
        max_hp = 1;
    if (hp < 0)
        hp = 0;
    ratio = (float)hp / (float)max_hp;
    fill_w = (int)(bar_w * ratio + 0.5f);
    DrawRectangle(bar_x, cy, bar_w, bar_h, Fade(BLACK, 0.5f * alpha));
    DrawRectangle(bar_x, cy, fill_w, bar_h, Fade(fill, alpha));
    if (poisoned > 0 && hp > 0 && fill_w > 0) {
        int poison_hp = poisoned * POISON_TICK_DMG;
        int pw;
        if (poison_hp > hp)
            poison_hp = hp;
        pw = (int)((float)bar_w * ((float)poison_hp / (float)max_hp) + 0.5f);
        if (pw < S(2))
            pw = S(2);
        if (pw > fill_w)
            pw = fill_w;
        DrawRectangle(bar_x + fill_w - pw, cy, pw, bar_h, Fade(COL_POISON_TX, alpha));
    }
    DrawRectangleLinesEx((Rectangle){ (float)bar_x, (float)cy, (float)bar_w, (float)bar_h }, 1,
                         Fade(BLACK, 0.9f * alpha));
    if (shield > 0) {
        char sh[8];
        sprintf(sh, "%d", shield);
        DrawText(sh, cx - MeasureText(sh, S(8)) / 2, cy + S(5), S(8),
                 Fade((Color){ 120, 200, 255, 255 }, alpha));
    }
}

static void DrawTutorialMiniShieldBubble(int cx, int cy, float alpha)
{
    Color fill = Fade((Color){ 170, 225, 255, 255 }, 0.34f * alpha);
    Color ring = Fade((Color){ 100, 195, 255, 255 }, 0.48f * alpha);

    DrawEllipse(cx, cy - S(2), S(18), S(13), fill);
    DrawEllipseLines(cx, cy - S(2), S(19), S(14), ring);
}

static void DrawTutorialP3CellFrame(int x, int y, int w, int h)
{
    DrawRectangle(x, y, w, h, Fade(BLACK, 0.18f));
    DrawRectangleLinesEx((Rectangle){ (float)x, (float)y, (float)w, (float)h }, 1.0f, Fade(COL_LEAF, 0.35f));
}

static void DrawTutorialP3CellPoison(int x, int y, int w, int h)
{
    int cx = x + w / 2;
    int cy = y + h / 2 + S(2);

    DrawJellyScaled(cx, cy, 2, 1, 1.0f, 0.58f, 0, JELLY_COLOR_POISON);
    DrawTutorialMiniHpBar(cx, cy + S(14), S(12), S(16), 1, 0, 1.0f);
}

static void DrawTutorialP3CellStun(int x, int y, int w, int h)
{
    const float jelly_scale = 0.54f;
    int cy = y + h / 2 + S(2);
    int lx = x + w / 4;
    int rx = x + w * 3 / 4;
    int jdh = (int)(JELLY_PX_H[2] * jelly_scale * (float)RENDER_SCALE + 0.5f);
    int stun_head_y = cy - jdh - S(12);

    DrawJellyScaled(lx, cy, 2, 1, 1.0f, jelly_scale, 0, JELLY_COLOR_NORMAL);
    DrawItemPictogram(ITEM_STUN, lx, cy - S(16), 0.72f, 1.0f);
    DrawTutorialArrow(lx + S(16), cy, rx - S(16), cy, COL_ACCENT, 2.0f);
    DrawJellyScaled(rx, cy, 2, 0, 1.0f, jelly_scale, 1, JELLY_COLOR_NORMAL);
    DrawTutorialStunDots(rx, stun_head_y, 1.0f);
}

static void DrawTutorialP3CellShield(int x, int y, int w, int h)
{
    int cx = x + w / 2;
    int cy = y + h / 2 + S(2);

    DrawTutorialMiniShieldBubble(cx, cy, 0.85f);
    DrawJellyScaled(cx, cy, 2, 1, 1.0f, 0.58f, 0, JELLY_COLOR_NORMAL);
    DrawTutorialMiniHpBar(cx, cy + S(14), S(14), S(18), 0, 20, 1.0f);
}

static void DrawHelpItemRow(int x, int y, int text_w, ItemId type, const char *label)
{
    DrawItemPictogram(type, x, y + S(6), 0.96f, 1.0f);
    TutorialFont_DrawWrapped(label, x + S(24), y, text_w, HELP_FS_ITEM, HELP_FS_ITEM_GAP, WHITE);
}

static void DrawHelpItemList(int y)
{
    const int x = HELP_ITEM_LIST_X;
    const int text_w = HELP_ITEM_LIST_W - S(22);
    const int row_h = HELP_FS_ITEM_ROW;

    DrawHelpItemRow(x, y, text_w, ITEM_POISON, TUT_ITEM0);
    DrawHelpItemRow(x, y + row_h, text_w, ITEM_STUN, TUT_ITEM1);
    DrawHelpItemRow(x, y + row_h * 2, text_w, ITEM_AOE, TUT_ITEM2);
    DrawHelpItemRow(x, y + row_h * 3, text_w, ITEM_LVUP, TUT_ITEM3);
    DrawHelpItemRow(x, y + row_h * 4, text_w, ITEM_SHIELD, TUT_ITEM4);
    DrawHelpItemRow(x, y + row_h * 5, text_w, ITEM_INVULN, TUT_ITEM5);
    DrawHelpItemRow(x, y + row_h * 6, text_w, ITEM_HEAL, TUT_ITEM6);
}

static void DrawHelpPage0(void)
{
    int y0 = HELP_CONTENT_Y;

    TutorialFont_DrawTitle(TUT_TITLE1, S(48), HELP_TITLE_Y, HELP_FS_TITLE, COL_ACCENT);
    DrawHelpRuleBlock(y0, TUT_P1_1, DrawTutorialIllustP1_1);
    DrawHelpRuleBlock(y0 + HELP_RULE_BLOCK_STEP, TUT_P1_2, DrawTutorialIllustP1_2);
    DrawHelpRuleBlock(y0 + HELP_RULE_BLOCK_STEP * 2, TUT_P1_3, DrawTutorialIllustP1_3);
}

static void DrawHelpPage1(void)
{
    int y0 = HELP_CONTENT_Y;

    TutorialFont_DrawTitle(TUT_TITLE2, S(48), HELP_TITLE_Y, HELP_FS_TITLE, COL_ACCENT);
    DrawHelpRuleBlock(y0, TUT_P2_1, DrawTutorialIllustP2_1);
    DrawHelpRuleBlock(y0 + HELP_RULE_BLOCK_STEP, TUT_P2_2, DrawTutorialIllustP2_2);
    DrawHelpRuleBlock(y0 + HELP_RULE_BLOCK_STEP * 2, TUT_P2_3, DrawTutorialIllustP2_3);
}

static void DrawHelpPage2(void)
{
    int y0 = HELP_CONTENT_Y;
    int intro_lines;
    int grid_y;
    int list_y;
    int i;

    TutorialFont_DrawTitle(TUT_TITLE3, HELP_P3_X, HELP_TITLE_Y, HELP_FS_TITLE, COL_ACCENT);
    intro_lines = TutorialFont_DrawWrapped(TUT_P3_INTRO, HELP_P3_X, y0, HELP_P3_W, HELP_FS_BODY,
                                           HELP_FS_BODY_GAP, WHITE);
    grid_y = y0 + intro_lines * (HELP_FS_BODY + HELP_FS_BODY_GAP) + S(8);

    for (i = 0; i < 3; i++) {
        int cx = HELP_P3_X + i * HELP_P3_CELL_W;

        DrawTutorialP3CellFrame(cx, grid_y, HELP_P3_CELL_W, HELP_P3_CELL_ILLUST_H);
        BeginScissorMode(cx, grid_y, HELP_P3_CELL_W, HELP_P3_CELL_ILLUST_H);
        if (i == 0)
            DrawTutorialP3CellPoison(cx, grid_y, HELP_P3_CELL_W, HELP_P3_CELL_ILLUST_H);
        else if (i == 1)
            DrawTutorialP3CellStun(cx, grid_y, HELP_P3_CELL_W, HELP_P3_CELL_ILLUST_H);
        else
            DrawTutorialP3CellShield(cx, grid_y, HELP_P3_CELL_W, HELP_P3_CELL_ILLUST_H);
        EndScissorMode();
    }

    list_y = grid_y + HELP_P3_CELL_ILLUST_H + S(8);
    DrawHelpItemList(list_y);
}

static void DrawHelpOverlay(const Game *g)
{
    int page = g->help_page;

    if (page < 0 || page >= HELP_PAGE_COUNT)
        return;

    DrawHelpPanelChrome(page);
    if (!TutorialFont_Ready())
        return;

    if (page == 0)
        DrawHelpPage0();
    else if (page == 1)
        DrawHelpPage1();
    else
        DrawHelpPage2();
}

static void HelpOverlayHandleInput(Game *g, Vector2 m)
{
    HelpOverlayLayout L;

    if (!IsMouseButtonPressed(MOUSE_BUTTON_LEFT))
        return;
    if (g->help_page < 0 || g->help_page >= HELP_PAGE_COUNT)
        return;

    L = HelpOverlayLayoutGet(g->help_page);
    if (CheckCollisionPointRec(m, L.btn_close)) {
        Audio_Play(SFX_CLICK);
        HelpSetPage(g, -1);
        return;
    }
    if (L.show_prev && CheckCollisionPointRec(m, L.btn_prev)) {
        Audio_Play(SFX_CLICK);
        HelpSetPage(g, g->help_page - 1);
        return;
    }
    if (CheckCollisionPointRec(m, L.btn_next)) {
        Audio_Play(SFX_CLICK);
        if (L.next_is_close)
            HelpSetPage(g, -1);
        else
            HelpSetPage(g, g->help_page + 1);
    }
}

typedef struct {
    int teal_x, pink_x, stone_y, stone_r;
    int easy_x, hard_x, diff_y, diff_w, diff_h;
    int start_x, start_y, start_w, start_h;
} TitleSetupLayout;

static TitleSetupLayout TitleSetupLayoutGet(void)
{
    TitleSetupLayout L;
    int zone_y = UI_TOPBAR_H + UI_BATTLE_H + UI_TOOLBAR_H;
    const int setup_drop = S(34);

    L.stone_y = zone_y + S(36) + setup_drop;
    L.teal_x = S(130);
    L.pink_x = S(350);
    L.stone_r = S(38);
    L.diff_y = zone_y + S(118) + setup_drop;
    L.diff_w = S(120);
    L.diff_h = S(36);
    L.easy_x = S(100);
    L.hard_x = S(260);
    L.start_x = SCREEN_W / 2 - S(70);
    L.start_y = zone_y + S(188) + setup_drop;
    L.start_w = S(140);
    L.start_h = S(40);
    return L;
}

static Rectangle TitleMuteRect(void)
{
    return (Rectangle){ (float)(SCREEN_W - S(52)), (float)ToolbarBtnY(), (float)S(40), (float)S(32) };
}

static Rectangle TitleHelpRect(void)
{
    return (Rectangle){ (float)(SCREEN_W - S(96)), (float)ToolbarBtnY(), (float)S(40), (float)S(32) };
}

static void ToggleGameMute(Game *g)
{
    if (!g->muted)
        Audio_Play(SFX_CLICK);
    g->muted = !g->muted;
    Audio_SetMuted(g->muted);
    if (!g->muted)
        Audio_Play(SFX_CLICK);
}

static void DrawTitleToolbarHints(const Game *g)
{
    const char *msg = "Choose your Color and Difficulty";
    int ty = UI_TOPBAR_H + UI_BATTLE_H + (UI_TOOLBAR_H - S(14)) / 2;
    Rectangle mute_r = TitleMuteRect();

    DrawText(msg, SCREEN_W / 2 - MeasureText(msg, S(14)) / 2, ty, S(14), Fade(COL_ACCENT, 0.92f));
    {
        Rectangle help_r = TitleHelpRect();
        DrawToolbarBtn((int)help_r.x, ToolbarBtnY(), (int)help_r.width, "?", 1, 1);
    }
    DrawToolbarBtn((int)mute_r.x, ToolbarBtnY(), (int)mute_r.width, NULL, 1, 0);
    DrawMuteIcon((int)(mute_r.x + mute_r.width / 2), (int)(mute_r.y + mute_r.height / 2), g->muted);
}

static void DrawTitleBattleHero(const Game *g)
{
    static const struct { int x, lv, teal, flip, phase, freq; } jellies[] = {
        {  S(36), 2, 1, 0, 0.0f, 5.4f },
        {  S(76), 4, 1, 0, 1.0f, 5.9f },
        { S(116), 6, 1, 0, 2.1f, 6.3f },
        { S(156), 4, 1, 0, 3.2f, 5.6f },
        { S(196), 2, 1, 0, 4.3f, 6.1f },
        { S(284), 2, 0, 1, 0.7f, 5.7f },
        { S(324), 4, 0, 1, 1.8f, 6.0f },
        { S(364), 6, 0, 1, 2.9f, 5.5f },
        { S(404), 4, 0, 1, 4.0f, 6.2f },
        { S(444), 2, 0, 1, 5.1f, 5.8f },
    };
    const char *title = "JELLY REVERSI";
    int title_w = MeasureText(title, S(46));
    int jelly_y = UI_TOPBAR_H + S(176);
    float now = (float)GetTime();
    int player_teal = g->player_is_teal;
    int i;

    DrawText(title, SCREEN_W / 2 - title_w / 2, UI_TOPBAR_H + S(18), S(46), COL_ACCENT);
    for (i = 0; i < (int)(sizeof(jellies) / sizeof(jellies[0])); i++) {
        int oy = 0;
        if (jellies[i].teal == player_teal) {
            float bob = fabsf(sinf(now * jellies[i].freq + jellies[i].phase));
            oy = -(int)(bob * (float)S(14));
        }
        DrawJellyScaled(jellies[i].x, jelly_y + oy, jellies[i].lv, jellies[i].teal, 1.0f, 1.0f,
                        jellies[i].flip, JELLY_COLOR_NORMAL);
    }
}

static void DrawSelectionRing(int cx, int cy, int stone_r)
{
    DrawRing((Vector2){ (float)cx, (float)cy },
             (float)(stone_r + S(6)), (float)(stone_r + S(10)),
             0.0f, 360.0f, 64, COL_ACCENT);
}

static void DrawTitleSetupMenu(const Game *g)
{
    TitleSetupLayout L = TitleSetupLayoutGet();
    int easy_on = (g->difficulty == DIFF_EASY);
    int hard_on = (g->difficulty == DIFF_HARD);

    DrawStone(L.teal_x, L.stone_y, S(34), 1);
    DrawStone(L.pink_x, L.stone_y, S(34), 0);
    if (g->player_is_teal) {
        DrawSelectionRing(L.teal_x, L.stone_y, S(34));
        DrawText("YOU", L.teal_x - MeasureText("YOU", S(16)) / 2, L.stone_y + S(52), S(16), COL_ACCENT);
        DrawText("AI", L.pink_x - MeasureText("AI", S(16)) / 2, L.stone_y + S(52), S(16), Fade(WHITE, 0.7f));
    } else {
        DrawSelectionRing(L.pink_x, L.stone_y, S(34));
        DrawText("AI", L.teal_x - MeasureText("AI", S(16)) / 2, L.stone_y + S(52), S(16), Fade(WHITE, 0.7f));
        DrawText("YOU", L.pink_x - MeasureText("YOU", S(16)) / 2, L.stone_y + S(52), S(16), COL_ACCENT);
    }

    DrawRectangle(L.easy_x, L.diff_y, L.diff_w, L.diff_h,
                  easy_on ? COL_TITLE_DIFF_ON : COL_TITLE_DIFF_OFF);
    DrawRectangleLinesEx((Rectangle){ (float)L.easy_x, (float)L.diff_y, (float)L.diff_w, (float)L.diff_h },
                         2, easy_on ? COL_TITLE_DIFF_EDGE_ON : Fade(COL_TITLE_DIFF_EDGE, 0.55f));
    DrawText("EASY", L.easy_x + (L.diff_w - MeasureText("EASY", S(18))) / 2, L.diff_y + S(9), S(18),
             easy_on ? DifficultyTextColor(DIFF_EASY) : Fade(WHITE, 0.75f));
    DrawRectangle(L.hard_x, L.diff_y, L.diff_w, L.diff_h,
                  hard_on ? COL_TITLE_DIFF_ON : COL_TITLE_DIFF_OFF);
    DrawRectangleLinesEx((Rectangle){ (float)L.hard_x, (float)L.diff_y, (float)L.diff_w, (float)L.diff_h },
                         2, hard_on ? COL_TITLE_DIFF_EDGE_ON : Fade(COL_TITLE_DIFF_EDGE, 0.55f));
    DrawText("HARD", L.hard_x + (L.diff_w - MeasureText("HARD", S(18))) / 2, L.diff_y + S(9), S(18),
             hard_on ? DifficultyTextColor(DIFF_HARD) : Fade(WHITE, 0.75f));

    DrawRectangle(L.start_x, L.start_y, L.start_w, L.start_h, COL_TITLE_START);
    DrawRectangleLinesEx((Rectangle){ (float)L.start_x, (float)L.start_y, (float)L.start_w, (float)L.start_h },
                         2, COL_TITLE_START_EDGE);
    DrawText("START", L.start_x + (L.start_w - MeasureText("START", S(20))) / 2, L.start_y + S(10), S(20),
             (Color){ 40, 28, 8, 255 });
}

static int TitleHandlePointer(Game *g, int mx, int my)
{
    TitleSetupLayout L = TitleSetupLayoutGet();
    int dx, dy;

    if (!IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) return 0;
    dx = mx - L.teal_x;
    dy = my - L.stone_y;
    if (dx * dx + dy * dy <= L.stone_r * L.stone_r) {
        Audio_Play(SFX_CLICK);
        g->player_is_teal = 1;
        return 1;
    }
    dx = mx - L.pink_x;
    dy = my - L.stone_y;
    if (dx * dx + dy * dy <= L.stone_r * L.stone_r) {
        Audio_Play(SFX_CLICK);
        g->player_is_teal = 0;
        return 1;
    }
    if (mx >= L.easy_x && mx < L.easy_x + L.diff_w && my >= L.diff_y && my < L.diff_y + L.diff_h) {
        Audio_Play(SFX_CLICK);
        g->difficulty = DIFF_EASY;
        return 1;
    }
    if (mx >= L.hard_x && mx < L.hard_x + L.diff_w && my >= L.diff_y && my < L.diff_y + L.diff_h) {
        Audio_Play(SFX_CLICK);
        g->difficulty = DIFF_HARD;
        return 1;
    }
    if (mx >= L.start_x && mx < L.start_x + L.start_w &&
        my >= L.start_y && my < L.start_y + L.start_h) {
        Audio_Play(SFX_START);
        ResetBoard(g);
        g->scene = SCENE_GAME;
        return 1;
    }
    return 0;
}

static void TryResidualSkipInput(Game *g, Vector2 m)
{
    if (!g->residual_combat || g->scene != SCENE_GAME) return;
    if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && ToolbarSkipHit((int)m.x, (int)m.y))
        RunVirtualResidualCombat(g);
}

static void ResultBtnRects(Rectangle *main_btn, Rectangle *restart_btn)
{
    const int main_w = S(120), restart_w = S(120), h = S(40), gap = S(16);
    const int y = 440;
    int total = main_w + gap + restart_w;
    int main_x = SCREEN_W / 2 - total / 2;

    *main_btn = (Rectangle){ (float)main_x, (float)y, (float)main_w, (float)h };
    *restart_btn = (Rectangle){ (float)(main_x + main_w + gap), (float)y, (float)restart_w, (float)h };
}

static void DrawMenuBtn(Rectangle r, const char *label)
{
    int fs = S(16);
    int tw = MeasureText(label, fs);

    DrawRectangle((int)r.x, (int)r.y, (int)r.width, (int)r.height, (Color){ 40, 90, 55, 255 });
    DrawRectangleLinesEx(r, 2, COL_LEAF);
    DrawText(label, (int)r.x + ((int)r.width - tw) / 2, (int)r.y + ((int)r.height - fs) / 2, fs, WHITE);
}

static void DrawResultStatLine(const char *label, int y, int fs,
                               int p_val, int e_val, Color pc, Color ec)
{
    char ps[12], es[12];
    const char *sep = " : ";
    int x, w, lw, pw, sw, ew;

    sprintf(ps, "%d", p_val);
    sprintf(es, "%d", e_val);
    lw = MeasureText(label, fs);
    pw = MeasureText(ps, fs);
    sw = MeasureText(sep, fs);
    ew = MeasureText(es, fs);
    w = lw + pw + sw + ew;
    x = SCREEN_W / 2 - w / 2;
    DrawText(label, x, y, fs, WHITE);
    x += lw;
    DrawText(ps, x, y, fs, pc);
    x += pw;
    DrawText(sep, x, y, fs, WHITE);
    x += sw;
    DrawText(es, x, y, fs, ec);
}

static void DrawToolbarBtn(int x, int y, int w, const char *label, int enabled, int battle_skip)
{
    Color fill, edge, text;

    if (!enabled) {
        fill = (Color){ 20, 36, 28, 255 };
        edge = Fade(COL_LEAF, 0.35f);
        text = Fade(COL_ACCENT, 0.35f);
    } else if (battle_skip) {
        fill = (Color){ 56, 22, 28, 255 };
        edge = (Color){ 190, 72, 72, 255 };
        text = (Color){ 255, 130, 120, 255 };
    } else {
        fill = (Color){ 24, 48, 34, 255 };
        edge = COL_LEAF;
        text = COL_ACCENT;
    }
    DrawRectangle(x, y, w, S(32), fill);
    DrawRectangleLinesEx((Rectangle){ (float)x, (float)y, (float)w, S(32) }, 2, edge);
    if (label && label[0])
        DrawText(label, x + (w - MeasureText(label, S(14))) / 2, y + S(9), S(14), text);
}

static void DrawBoardFrame(int ox, int oy)
{
    int frame = S(14);
    int x = ox - frame;
    int y = oy - frame;
    int w = BOARD_PX + frame * 2;
    int h = BOARD_PX + frame * 2;
    Color rim = (Color){ 28, 70, 45, 255 };

    DrawRectangle(x + S(3), y + S(4), w, h, Fade(BLACK, 0.35f));
    DrawRectangle(x, y, w, h, COL_WOOD_DK);
    DrawRectangle(x + S(3), y + S(3), w - S(6), h - S(6), COL_WOOD);
    DrawRectangle(ox - 2, oy - 2, BOARD_PX + 4, BOARD_PX + 4, rim);
    DrawLeaf(x + S(8), y + S(8), S(-40), COL_LEAF);
    DrawLeaf(x + S(18), y + 4, S(10), COL_LEAF_DK);
    DrawLeaf(x + w - S(10), y + S(10), S(200), COL_LEAF);
    DrawLeaf(x + S(10), y + h - S(8), S(80), COL_LEAF);
    DrawLeaf(x + w - S(14), y + h - S(10), S(140), COL_LEAF_DK);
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
            int rad = cs / 2 - S(5);
            Color cell = ((r + c) & 1) ? COL_CELL_A : COL_CELL_B;
            FlipAnim *fa;
            DrawRectangle(x + 1, y + 1, cs - 2, cs - 2, cell);

            if (!g->animating && g->scene == SCENE_GAME && !g->board_over &&
                g->current == CELL_PLAYER && g->legal[r][c]) {
                DrawDashedRect(x + S(4), y + S(4), cs - S(8), cs - S(8), COL_ACCENT);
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

    /* Item marks: pictogram only (not letters / not on jellies) */
    {
        int mi;
        for (mi = 0; mi < g->item_mark_n; mi++) {
            ItemMark *m = &g->item_marks[mi];
            int cx, cy;
            if (!m->active) continue;
            cx = ox + m->c * cs + cs / 2;
            cy = oy + m->r * cs + cs / 2;
            DrawCircle(cx, cy, S(11), Fade(BLACK, 0.35f));
            DrawItemPictogram(m->type, cx, cy, 1.15f, 1.0f);
        }
    }

    for (c = 0; c < BOARD_N; c++) {
        char buf[2] = { cols[c], 0 };
        DrawText(buf, ox + c * cs + cs / 2 - S(4), oy - S(12), S(10), Fade(WHITE, 0.7f));
    }
    for (r = 0; r < BOARD_N; r++) {
        char buf[4];
        sprintf(buf, "%d", r + 1);
        DrawText(buf, ox - S(10), oy + r * cs + cs / 2 - S(5), S(10), Fade(WHITE, 0.7f));
    }

    /* flip count popup: hold clearly, then quick fade (above toolbar, full-width bg) */
    if (g->popup_timer > 0 && g->last_flip_total > 0) {
        char msg[32];
        float a;
        int px = SCREEN_W / 2;
        int py = UI_TOPBAR_H + UI_BATTLE_H - S(20);
        const int fs = S(14);
        int tw;

        if (g->popup_timer > POPUP_FADE_DUR)
            a = 1.0f;
        else {
            a = g->popup_timer / POPUP_FADE_DUR;
            py -= (int)((1.0f - a) * 6.0f);
        }
        sprintf(msg, "+%d FLIP", g->last_flip_total);
        tw = MeasureText(msg, fs);
        DrawRectangle(px - tw / 2 - 8, py - 2, tw + S(16), fs + 6, Fade(BLACK, 0.55f * a));
        DrawText(msg, px - tw / 2, py, fs, Fade(COL_ACCENT, a));
    }
}

void Game_Update(Game *g)
{
    Vector2 m;
    int r, c;

    UpdateViewport();
    m = GameMousePos();
    Audio_Update();

    if (g->scene == SCENE_GAME)
        TickUnitFx(g, GetFrameTime());

    if (g->scene == SCENE_GAME && g->popup_timer > 0)
        g->popup_timer -= GetFrameTime();

    if (g->scene == SCENE_GAME)
        TickBoardEdgeFx(g, GetFrameTime());

#if DEBUG_ITEMS
    DebugHandleItemHotkeys(g);
#endif
#if DEBUG_SKIP_RESULT
    DebugHandleSkipResultHotkey(g);
    DebugHandleWinBonusHotkey(g);
#endif

    if (g->scene == SCENE_GAME && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
        int mx = (int)m.x;
        int my = (int)m.y;
        int title_w = MeasureText("JELLY REVERSI", S(16));
        /* Top-left title → return to main */
        if (my >= 0 && my < UI_TOPBAR_H && mx >= S(8) && mx < S(38) + title_w + S(4)) {
            Audio_Play(SFX_CLICK);
            ReturnToTitleScreen(g);
            return;
        }
    }

    if (g->scene == SCENE_GAME) {
        HandleToolbarInput(g, m);
        if (g->help_open) {
            HelpOverlayHandleInput(g, m);
            if (g->combat_phase != COMBAT_IDLE)
                UpdateCombatAnim(g);
            else if (g->residual_combat) {
                g->combat_timer -= GetFrameTime() * Game_CombatSpeedMul(g);
                if (g->combat_timer <= 0)
                    StartCombatRound(g, COMBAT_NEXT_RESIDUAL);
            }
            return;
        }
        TryFocusTargetInput(g, m);
    }

    if (g->scene == SCENE_TITLE) {
        int mx = (int)m.x, my = (int)m.y;
        if (g->help_open) {
            HelpOverlayHandleInput(g, m);
            return;
        }
        if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
            if (CheckCollisionPointRec(m, TitleHelpRect())) {
                Audio_Play(SFX_CLICK);
                HelpSetPage(g, 0);
                return;
            }
            if (CheckCollisionPointRec(m, TitleMuteRect())) {
                ToggleGameMute(g);
                return;
            }
        }
        TitleHandlePointer(g, mx, my);
        return;
    }

    if (g->scene == SCENE_RESULT) {
        Rectangle main_btn, restart_btn;
        ResultBtnRects(&main_btn, &restart_btn);

        if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
            if (CheckCollisionPointRec(m, main_btn)) {
                Audio_Play(SFX_CLICK);
                ReturnToTitleScreen(g);
            } else if (CheckCollisionPointRec(m, restart_btn)) {
                Audio_Play(SFX_START);
                ResetBoard(g);
                g->scene = SCENE_GAME;
            }
        }
        return;
    }

    if (g->animating) {
        UpdateFlipAnim(g);
        return;
    }

    TryResidualSkipInput(g, m);
    if (g->scene != SCENE_GAME) return;

    if (g->combat_phase != COMBAT_IDLE) {
        UpdateCombatAnim(g);
        return;
    }

    if (g->residual_combat) {
        g->combat_timer -= GetFrameTime() * Game_CombatSpeedMul(g);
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
        int mx = (int)m.x;
        int my = (int)m.y;

        if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
            if (CellAt(mx, my, &r, &c) && g->legal[r][c])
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
    ClearBackground(COL_BG);

    if (g->scene == SCENE_TITLE) {
        DrawGroundBackdrop();
        DrawRectangle(0, 0, SCREEN_W, UI_TOPBAR_H, COL_TOPBAR);
        DrawTitleBattleHero(g);
        DrawRectangle(0, UI_TOPBAR_H + UI_BATTLE_H, SCREEN_W, UI_TOOLBAR_H, COL_TOOLBAR);
        DrawTitleToolbarHints(g);
        DrawRectangle(0, UI_TOPBAR_H + UI_BATTLE_H + UI_TOOLBAR_H, SCREEN_W,
                      SCREEN_H - (UI_TOPBAR_H + UI_BATTLE_H + UI_TOOLBAR_H),
                      Fade(COL_TOPBAR, 0.45f));
        DrawTitleSetupMenu(g);
        if (g->help_open)
            DrawHelpOverlay(g);
        return;
    }

    if (g->scene == SCENE_RESULT) {
        const char *msg = "DRAW";
        Color col = COL_ACCENT;
        Color pc = g->player_is_teal ? COL_TEAM_P : COL_TEAM_E;
        Color ec = g->player_is_teal ? COL_TEAM_E : COL_TEAM_P;

        CountUnits(g);
        CountStones(g);
        if (g->result == RESULT_WIN) { msg = "YOU WIN"; col = pc; }
        if (g->result == RESULT_LOSE) { msg = "YOU LOSE"; col = ec; }
        DrawGroundBackdrop();
        DrawRectangle(0, 0, SCREEN_W, SCREEN_H, Fade(BLACK, 0.65f));
        DrawText(msg, SCREEN_W / 2 - MeasureText(msg, S(40)) / 2, S(280), S(40), col);
        DrawResultStatLine("Units ", S(340), S(18), g->player_units, g->enemy_units, pc, ec);
        DrawResultStatLine("Reversi ", S(372), S(18), g->player_stones, g->enemy_stones, pc, ec);
        {
            const char *diff = (g->difficulty == DIFF_HARD) ? "HARD" : "EASY";
            const char *label = "Difficulty ";
            const int dfs = S(16);
            int lw = MeasureText(label, dfs);
            int dw = MeasureText(diff, dfs);
            int dx = SCREEN_W / 2 - (lw + dw) / 2;

            DrawText(label, dx, S(404), dfs, Fade(WHITE, 0.82f));
            DrawText(diff, dx + lw, S(404), dfs, DifficultyTextColor(g->difficulty));
        }
        {
            Rectangle main_btn, restart_btn;
            ResultBtnRects(&main_btn, &restart_btn);
            DrawMenuBtn(main_btn, "MAIN");
            DrawMenuBtn(restart_btn, "RESTART");
        }
        return;
    }

    DrawRectangle(0, 0, SCREEN_W, UI_TOPBAR_H, COL_TOPBAR);
    Game_DrawAppIcon(S(20), UI_TOPBAR_H / 2, S(32));
    DrawText("JELLY REVERSI", S(38), S(12), S(16), WHITE);
    {
        const char *turn;
        Color tc;
        if (g->combat_phase == COMBAT_ATTACK) {
            turn = "ATTACK!";
            tc = COL_ACCENT;
        } else if (g->combat_phase == COMBAT_STUN_SKIP) {
            turn = "STUN...";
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
        DrawText(turn, SCREEN_W / 2 - MeasureText(turn, S(18)) / 2, S(11), S(18), tc);
    }
    {
        char left[8];
        char right[8];
        Color pc = g->player_is_teal ? COL_TEAM_P : COL_TEAM_E;
        Color ec = g->player_is_teal ? COL_TEAM_E : COL_TEAM_P;
        int lx, rx, cx;
        CountUnits(g);
        sprintf(left, "%d", g->player_stones);
        sprintf(right, "%d", g->enemy_stones);
        lx = MeasureText(left, S(16));
        rx = MeasureText(right, S(16));
        cx = MeasureText(" : ", S(16));
        DrawText(left, SCREEN_W - S(8) - lx - cx - rx, S(12), S(16), pc);
        DrawText(" : ", SCREEN_W - S(8) - cx - rx, S(12), S(16), WHITE);
        DrawText(right, SCREEN_W - S(8) - rx, S(12), S(16), ec);
    }

    DrawBattle(g);

    DrawRectangle(0, UI_TOPBAR_H + UI_BATTLE_H, SCREEN_W, UI_TOOLBAR_H, COL_TOOLBAR);
    {
        Rectangle speed_r = ToolbarBtnRect(TB_SPEED);
        Rectangle mute_r = ToolbarBtnRect(TB_MUTE);
        Rectangle help_r = ToolbarBtnRect(TB_HELP);
        DrawToolbarSetupBadge(g);
        DrawToolbarBtn((int)speed_r.x, (int)speed_r.y, (int)speed_r.width, SpeedLabel(g->combat_speed), 1, 0);
        DrawToolbarBtn((int)mute_r.x, (int)mute_r.y, (int)mute_r.width, NULL, 1, 0);
        DrawMuteIcon((int)(mute_r.x + mute_r.width / 2), (int)(mute_r.y + mute_r.height / 2), g->muted);
        DrawToolbarBtn((int)help_r.x, (int)help_r.y, (int)help_r.width, "?", 1, 0);
    }

    DrawBoard(g);
    DrawSummonFlies(g);
    {
        int can_pass = !g->animating && g->combat_phase == COMBAT_IDLE && !g->residual_combat &&
                       g->current == CELL_PLAYER && !g->board_over;
        int show_battle_skip = g->residual_combat && g->scene == SCENE_GAME;
        Rectangle pass_r = ToolbarBtnRect(TB_PASS_SKIP);
        if (show_battle_skip)
            DrawToolbarBtn((int)pass_r.x, (int)pass_r.y, (int)pass_r.width, "SKIP", 1, 1);
        else
            DrawToolbarBtn((int)pass_r.x, (int)pass_r.y, (int)pass_r.width, "PASS", can_pass, 0);
    }

    if (g->help_open)
        DrawHelpOverlay(g);
}
