#ifndef JELLY_REVERSI_GAME_H
#define JELLY_REVERSI_GAME_H

#include "raylib.h"

#include <stdint.h>

/* Phase 5: othello + summon/merge + combat + items + options + audio */

#define RENDER_SCALE 2
#define S(v) ((v) * (RENDER_SCALE))

#define DESIGN_W 480
#define DESIGN_H 800
#define SCREEN_W (DESIGN_W * RENDER_SCALE)
#define SCREEN_H (DESIGN_H * RENDER_SCALE)
#define BOARD_N 8
#define MAX_FLIPS 64
#define LANE_N 8
#define UNIT_LV_MAX 6
#define MAX_ITEM_MARKS 2

#define UI_TOPBAR_H (40 * RENDER_SCALE)
#define UI_BATTLE_H (260 * RENDER_SCALE)
#define UI_TOOLBAR_H (44 * RENDER_SCALE)
#define BOARD_PX (400 * RENDER_SCALE)

#define SHIELD_AMOUNT 20
#define HEAL_AMOUNT 10
#define POISON_TICK_DMG 6
/* Reversi win bonus: original ATK gap×2×units / shield gap×4, scaled to 2/3 (÷1.5) */
#define BOARD_EDGE_ATK_NUM     4
#define BOARD_EDGE_ATK_DEN     3
#define BOARD_EDGE_ATK_MIN     1   /* stone winner floor when level sum is not behind */
#define BOARD_EDGE_SHIELD_NUM  8
#define BOARD_EDGE_SHIELD_DEN  3
#define ITEM_MARK_CHANCE 12          /* flat % per flip candidate stone */

typedef enum {
    SCENE_TITLE = 0,
    SCENE_GAME,
    SCENE_RESULT
} Scene;

typedef enum {
    CELL_EMPTY = 0,
    CELL_PLAYER = 1,
    CELL_ENEMY = 2
} Cell;

typedef enum {
    RESULT_NONE = 0,
    RESULT_WIN,
    RESULT_LOSE,
    RESULT_DRAW
} MatchResult;

typedef enum {
    DIFF_EASY = 0,
    DIFF_HARD = 1
} Difficulty;

typedef enum {
    SPEED_1X = 0,
    SPEED_2X,
    SPEED_4X
} CombatSpeed;

typedef enum {
    COMBAT_IDLE = 0,
    COMBAT_ATTACK,    /* current attacker lunges */
    COMBAT_HIT,       /* current target takes hit */
    COMBAT_DEATH,     /* target death pop */
    COMBAT_STUN_SKIP  /* stunned unit's turn: blink TURN, no attack */
} CombatPhase;

typedef enum {
    COMBAT_NEXT_NONE = 0,
    COMBAT_NEXT_ADVANCE,   /* after round: turn / pass / residual */
    COMBAT_NEXT_RESIDUAL   /* schedule another residual round */
} CombatNext;

typedef enum {
    ITEM_NONE = 0,
    ITEM_POISON,
    ITEM_STUN,
    ITEM_AOE,
    ITEM_LVUP,
    ITEM_SHIELD,
    ITEM_INVULN,
    ITEM_HEAL,
    ITEM_COUNT
} ItemId;

#define ITEM_MASK_POISON  (1u << 0)
#define ITEM_MASK_STUN    (1u << 1)
#define ITEM_MASK_AOE     (1u << 2)
#define ITEM_MASK_LVUP    (1u << 3)
#define ITEM_MASK_SHIELD  (1u << 4)
#define ITEM_MASK_INVULN  (1u << 5)
#define ITEM_MASK_HEAL    (1u << 6)
/* Attachable combat bits (merge OR). POISON/STUN/AOE clear on attack use. */
#define ITEM_MASK_ATTACH  (ITEM_MASK_POISON | ITEM_MASK_STUN | ITEM_MASK_AOE)

typedef struct {
    int r, c;
    Cell from;
    Cell to;
    int dir; /* flip direction / summon lane 0..7 */
    float delay;
    float t; /* 0..1 play progress after delay */
    int applied;
} FlipAnim;

typedef struct {
    int active;
    float delay;
    float t; /* 0..1 flight progress */
    float x0, y0;
    float x1, y1;
    int level;
    int is_teal;
} SummonFly;

typedef struct {
    int active;
    int r, c;
    int lane; /* 0..7 flip direction */
    ItemId type;
} ItemMark;

typedef struct {
    int alive;
    int level;     /* 1..6 */
    int hp;
    int max_hp;
    int atk;
    int spawn_seq; /* lower = earlier; tie-break for targeting */
    uint8_t items; /* POISON/STUN/AOE: clear on attack use */
    int shield;    /* remaining shield HP */
    int poisoned;  /* poison stack count; tick = stacks * POISON_TICK_DMG */
    int stunned;   /* skip next attack once */
    int invuln;    /* block next damage once (any source) */
} Unit;

typedef struct {
    Cell board[BOARD_N][BOARD_N];
    int legal[BOARD_N][BOARD_N];
    Cell current;
    int board_over;
    MatchResult result;
    Scene scene;
    int hover_r, hover_c;
    int player_stones;
    int enemy_stones;
    int board_moves;       /* completed othello plies; <2 = no item marks (both openers) */

    /* flip / turn-gap animation */
    int animating;
    FlipAnim flips[MAX_FLIPS];
    int flip_count;
    int last_flip_total;
    float popup_timer;
    float hold_timer;      /* pause after flips before next turn */
    int pending_resolve;   /* after hold: summon / combat / switch turn */
    Cell mover_side;       /* who just moved */
    int last_move_r, last_move_c;
    int player_is_teal;    /* 1 = player teal / AI pink, 0 = opposite */
    Difficulty difficulty;

    /* summon fly VFX (board -> battle) */
    SummonFly summon_fly[LANE_N];
    int summon_fly_n;
    int summon_flying;

    /* summon / combat */
    Unit lanes[2][LANE_N]; /* [0]=player [1]=enemy */
    int spawn_counter;
    int pending_lv[LANE_N]; /* dir levels for last move; 0 = none */
    uint8_t pending_item[LANE_N]; /* items picked this move per lane */
    int do_summon;          /* 1 = apply pending_lv before combat */
    int residual_combat;    /* board over: keep fighting */
    int combat_fast_resolve; /* skip combat VFX (virtual residual resolve) */
    float combat_timer;     /* delay between residual rounds */
    int board_edge_stone_wi; /* stone-count winner at board end, -1 tie/none */
    int board_edge_atk;      /* locked ATK bonus for stone winner (0 if none) */
    float board_edge_fx_t;  /* residual VFX elapsed time */
    int player_units;
    int enemy_units;

    /* item marks on board */
    ItemMark item_marks[MAX_ITEM_MARKS];
    int item_mark_n;

    /* sequential combat VFX */
    CombatPhase combat_phase;
    CombatNext combat_next;
    float combat_anim_t;
    int combat_queue_side[LANE_N * 2];
    int combat_queue_lane[LANE_N * 2];
    int combat_queue_n;
    int combat_queue_i;
    int combat_atk_side;
    int combat_atk_lane;
    int combat_tgt_side;
    int combat_tgt_lane;
    int combat_strike_dmg;
    int combat_tgt_hp_before;
    int combat_p_before;
    int combat_e_before;
    int combat_splash_lane[LANE_N];
    int combat_splash_dmg[LANE_N];
    int combat_splash_hp_before[LANE_N];
    int combat_splash_n;
    int combat_blocked; /* primary hit fully blocked by invuln */

    /* unit VFX timers [side][lane] */
    float shield_fx_t[2][LANE_N];
    float lvup_fx_t[2][LANE_N];
    float heal_fx_t[2][LANE_N];
    float poison_tick_fx_t[2][LANE_N];

    /* phase 4: focus target + toolbar options */
    int focus_lane;       /* 0..7, -1 = none */
    CombatSpeed combat_speed;
    int muted;
    int help_open;
    int help_page; /* -1 closed, 0..2 tutorial page */
} Game;

int Game_IsMuted(const Game *g);
float Game_CombatSpeedMul(const Game *g);

void Game_Init(Game *g);
void Game_Update(Game *g);
void Game_Draw(Game *g);
void Game_FrameInit(void);
void Game_FrameShutdown(void);
void Game_FrameBegin(void);
void Game_FrameEnd(void);
void Game_InitTaskbarAppId(void);
int Game_MonitorForLaunch(void);
void Game_DefaultWindowSize(int *out_w, int *out_h);
void Game_ApplyWindowLayout(void);
void Game_CenterWindow(int win_w, int win_h);
void Game_SetWindowIcon(void);
void Game_DrawAppIcon(int cx, int cy, int size);
void Game_UnloadAppIcon(void);

#endif
