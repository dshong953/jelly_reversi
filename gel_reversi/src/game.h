#ifndef GEL_REVERSI_GAME_H
#define GEL_REVERSI_GAME_H

#include "raylib.h"

/* Phase 2: othello + summon/merge + combat rounds (items = phase 3) */

#define SCREEN_W 480
#define SCREEN_H 800
#define BOARD_N 8
#define MAX_FLIPS 64
#define LANE_N 8
#define UNIT_LV_MAX 6

#define UI_TOPBAR_H 40
#define UI_BATTLE_H 260
#define UI_TOOLBAR_H 44
#define BOARD_PX 400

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
    COMBAT_IDLE = 0,
    COMBAT_ATTACK, /* current attacker lunges */
    COMBAT_HIT,    /* current target takes hit */
    COMBAT_DEATH   /* target death pop */
} CombatPhase;

typedef enum {
    COMBAT_NEXT_NONE = 0,
    COMBAT_NEXT_ADVANCE,   /* after round: turn / pass / residual */
    COMBAT_NEXT_RESIDUAL   /* schedule another residual round */
} CombatNext;

typedef struct {
    int r, c;
    Cell from;
    Cell to;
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
    int alive;
    int level;     /* 1..6 */
    int hp;
    int max_hp;
    int atk;
    int spawn_seq; /* lower = earlier; tie-break for targeting */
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
    int do_summon;          /* 1 = apply pending_lv before combat */
    int residual_combat;    /* board over: keep fighting */
    float combat_timer;     /* delay between residual rounds */
    int player_units;
    int enemy_units;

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
} Game;

void Game_Init(Game *g);
void Game_Update(Game *g);
void Game_Draw(Game *g);

#endif
