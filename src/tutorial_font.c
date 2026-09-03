#include "tutorial_font.h"

#include <string.h>

#include "tutorial_font_codepoints.inc"
#include "tutorial_font_data.inc"

static Font g_tutorial_font = { 0 };
static int g_tutorial_font_ready = 0;
static const int TUTORIAL_FONT_LOAD_SIZE = 56;

static const char *TUTORIAL_FONT_PATHS[] = {
    "C:\\Windows\\Fonts\\malgunbd.ttf",
    "C:\\Windows\\Fonts\\malgun.ttf",
    NULL
};

static int IsBreakChar(unsigned char c)
{
    return c == ' ' || c == '\n';
}

static void TutorialFontLoadFromFile(const char *path)
{
    g_tutorial_font = LoadFontEx(path, TUTORIAL_FONT_LOAD_SIZE, (int *)TUTORIAL_FONT_CODEPOINTS, TUTORIAL_FONT_CODEPOINT_COUNT);
    if (g_tutorial_font.texture.id != 0)
        SetTextureFilter(g_tutorial_font.texture, TEXTURE_FILTER_POINT);
}

static void TutorialFontLoadEmbedded(void)
{
    g_tutorial_font = LoadFontFromMemory(".ttf", TUTORIAL_FONT_DATA, (int)TUTORIAL_FONT_DATA_SIZE, TUTORIAL_FONT_LOAD_SIZE,
                                       (int *)TUTORIAL_FONT_CODEPOINTS, TUTORIAL_FONT_CODEPOINT_COUNT);
    if (g_tutorial_font.texture.id != 0)
        SetTextureFilter(g_tutorial_font.texture, TEXTURE_FILTER_POINT);
}

void TutorialFont_Init(void)
{
    int i;

    if (g_tutorial_font_ready)
        return;

    for (i = 0; TUTORIAL_FONT_PATHS[i]; i++) {
        if (!FileExists(TUTORIAL_FONT_PATHS[i]))
            continue;
        TutorialFontLoadFromFile(TUTORIAL_FONT_PATHS[i]);
        if (g_tutorial_font.texture.id != 0) {
            g_tutorial_font_ready = 1;
            return;
        }
    }

    TutorialFontLoadEmbedded();
    if (g_tutorial_font.texture.id != 0)
        g_tutorial_font_ready = 1;
}

void TutorialFont_Shutdown(void)
{
    if (!g_tutorial_font_ready)
        return;
    UnloadFont(g_tutorial_font);
    g_tutorial_font = (Font){ 0 };
    g_tutorial_font_ready = 0;
}

int TutorialFont_Ready(void)
{
    return g_tutorial_font_ready;
}

void TutorialFont_Draw(const char *text, int x, int y, int size, Color color)
{
    float fs = (float)size;
    Vector2 pos = { (float)x, (float)y };

    if (!text || !g_tutorial_font_ready)
        return;
    DrawTextEx(g_tutorial_font, text, (Vector2){ pos.x + 1.0f, pos.y + 1.0f }, fs, 1.0f, Fade(BLACK, 0.65f));
    DrawTextEx(g_tutorial_font, text, pos, fs, 1.0f, color);
}

int TutorialFont_Measure(const char *text, int size)
{
    Vector2 dim;

    if (!text || !g_tutorial_font_ready)
        return 0;
    dim = MeasureTextEx(g_tutorial_font, text, (float)size, 1.0f);
    return (int)(dim.x + 0.5f);
}

int TutorialFont_DrawWrapped(const char *text, int x, int y, int max_w, int size, int line_gap, Color color)
{
    char line[256];
    const char *p;
    int line_y = y;
    int lines = 0;

    if (!text || !g_tutorial_font_ready || max_w <= 0)
        return 0;

    p = text;
    while (*p) {
        const char *line_start = p;
        const char *line_end = p;
        const char *last_break = NULL;
        int len = 0;

        while (*p && *p != '\n') {
            int adv = 1;
            if ((unsigned char)*p >= 0x80) {
                if ((unsigned char)*p >= 0xE0)
                    adv = 3;
                else if ((unsigned char)*p >= 0xC0)
                    adv = 2;
            }
            line_end = p + adv;
            len = (int)(line_end - line_start);
            if (len >= (int)sizeof(line) - 1)
                break;
            memcpy(line, line_start, (size_t)len);
            line[len] = 0;
            if (TutorialFont_Measure(line, size) > max_w && last_break) {
                line_end = last_break;
                len = (int)(line_end - line_start);
                break;
            }
            if (IsBreakChar((unsigned char)*p))
                last_break = p;
            p += adv;
        }

        if (len >= (int)sizeof(line))
            len = (int)sizeof(line) - 1;
        memcpy(line, line_start, (size_t)len);
        line[len] = 0;
        TutorialFont_Draw(line, x, line_y, size, color);
        line_y += size + line_gap;
        lines++;

        if (*p == '\n') {
            p++;
            continue;
        }
        if (line_end > line_start)
            p = (*line_end == ' ') ? line_end + 1 : line_end;
        else if (*p)
            p++;
    }
    return lines;
}
