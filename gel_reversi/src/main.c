#include "game.h"

int main(void)
{
    Game game;

    SetConfigFlags(FLAG_WINDOW_HIGHDPI);
    InitWindow(SCREEN_W, SCREEN_H, "Gel Reversi");
    SetTargetFPS(60);
    SetRandomSeed(0xF11Fu);

    Game_Init(&game);

    while (!WindowShouldClose()) {
        Game_Update(&game);
        Game_Draw(&game);
    }

    CloseWindow();
    return 0;
}
