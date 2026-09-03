#include "game.h"
#include "audio.h"

int main(void)
{
    Game game;

    Game_InitTaskbarAppId();
    SetConfigFlags(FLAG_WINDOW_RESIZABLE);
    /* InitWindow must run before monitor queries (GLFW init). */
    InitWindow(DESIGN_W, DESIGN_H, "Jelly Reversi");
    Game_SetWindowIcon();
    Game_ApplyWindowLayout();
    SetWindowMinSize(DESIGN_W, DESIGN_H);
    SetTargetFPS(60);
    SetRandomSeed(0xF11Fu);

    InitAudioDevice();
    Audio_Init();

    Game_FrameInit();
    Game_Init(&game);
    /* Second apply: first post-build launch often needs a refresh after the
     * window has fully registered with the shell. */
    Game_SetWindowIcon();
    Game_ApplyWindowLayout();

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
