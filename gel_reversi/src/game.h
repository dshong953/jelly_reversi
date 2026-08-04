#ifndef GEL_REVERSI_GAME_H
#define GEL_REVERSI_GAME_H

#include "raylib.h"

/* Phase 1: layout + othello only (summon/battle/items = phase 2+) */

#define SCREEN_W 480
#define SCREEN_H 800
#define BOARD_N 8
#define MAX_FLIPS 64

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

typedef struct {
    int r, c;
    Cell from;
    Cell to;
    float delay;
    float t; /* 0..1 play progress after delay */
    int applied;
} FlipAnim;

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
    int pending_resolve;   /* after hold: switch turn / AI / end */
    Cell mover_side;       /* who just moved */
    int player_is_teal;    /* 1 = player teal / AI pink, 0 = opposite */
    Difficulty difficulty;
} Game;

void Game_Init(Game *g);
void Game_Update(Game *g);
void Game_Draw(Game *g);

#endif
