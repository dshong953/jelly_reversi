#include "game.h"
#include "audio.h"

int main(void)
{
    Game game;
    int win_w, win_h;

    Game_InitTaskbarAppId();
    Game_DefaultWindowSize(&win_w, &win_h);
    SetConfigFlags(FLAG_WINDOW_RESIZABLE);
    InitWindow(win_w, win_h, "Jelly Reversi");
    Game_SetWindowIcon();
    Game_CenterWindow(win_w, win_h);
    SetWindowMinSize(SCREEN_W, SCREEN_H);
    SetTargetFPS(60);
    SetRandomSeed(0xF11Fu);

    InitAudioDevice();
    Audio_Init();

    Game_FrameInit();
    Game_Init(&game);
    /* Second apply: first post-build launch often needs a refresh after the
     * window has fully registered with the shell. */
    Game_SetWindowIcon();
    Game_CenterWindow(win_w, win_h);

    while (!WindowShouldClose()) {
        Game_Update(&game);
        Game_FrameBegin();
        Game_Draw(&game);
        Game_FrameEnd();
    }

    Game_FrameShutdown();
    Audio_Shutdown();
    CloseAudioDevice();
    CloseWindow();
    return 0;
}
