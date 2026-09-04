#ifndef JELLY_REVERSI_TUTORIAL_FONT_H
#define JELLY_REVERSI_TUTORIAL_FONT_H

#include "raylib.h"

void TutorialFont_Init(void);
void TutorialFont_Shutdown(void);
int TutorialFont_Ready(void);
void TutorialFont_Draw(const char *text, int x, int y, int size, Color color);
void TutorialFont_DrawTitle(const char *text, int x, int y, int size, Color color);
int TutorialFont_Measure(const char *text, int size);
int TutorialFont_DrawWrapped(const char *text, int x, int y, int max_w, int size, int line_gap, Color color);

#endif
