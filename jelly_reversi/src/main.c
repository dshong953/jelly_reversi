#include "game.h"

int main(void)
{
    Game game;

    SetConfigFlags(FLAG_WINDOW_RESIZABLE);
    InitWindow(SCREEN_W * WINDOW_SCALE_DEFAULT, SCREEN_H * WINDOW_SCALE_DEFAULT, "Jelly Reversi");
    Game_SetWindowIcon();
    SetWindowMinSize(SCREEN_W, SCREEN_H);
    SetTargetFPS(60);
    SetRandomSeed(0xF11Fu);

    Game_FrameInit();
    Game_Init(&game);

    while (!WindowShouldClose()) {
        Game_Update(&game);
        Game_FrameBegin();
        Game_Draw(&game);
        Game_FrameEnd();
    }

    Game_FrameShutdown();
    CloseWindow();
    return 0;
}
