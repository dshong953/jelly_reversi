#include "game.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void IconFillCircleHalf(Image *img, int cx, int cy, int r, Color c, int left_half)
{
    int x, y;
    for (y = cy - r; y <= cy + r; y++) {
        for (x = cx - r; x <= cx + r; x++) {
            int dx = x - cx;
            int dy = y - cy;
            if (dx * dx + dy * dy > r * r) continue;
            if ((left_half && x < cx) || (!left_half && x >= cx))
                ImageDrawPixel(img, x, y, c);
        }
    }
}

static void IconDrawRing(Image *img, int cx, int cy, int r, int thick, Color c)
{
    int x, y;
    int r0 = r - thick;
    if (r0 < 1) r0 = 1;
    for (y = cy - r; y <= cy + r; y++) {
        for (x = cx - r; x <= cx + r; x++) {
            int dx = x - cx;
            int dy = y - cy;
            int d2 = dx * dx + dy * dy;
            if (d2 <= r * r && d2 >= r0 * r0)
                ImageDrawPixel(img, x, y, c);
        }
    }
}

static void IconDrawJellyEye(Image *img, int ex, int ey, int rad)
{
    int dx, dy;
    int hx = ex - rad;
    int hy = ey - rad;
    Color pupil = { 20, 20, 24, 255 };

    for (dy = -rad; dy <= rad; dy++) {
        for (dx = -rad; dx <= rad; dx++) {
            if (dx * dx + dy * dy <= rad * rad)
                ImageDrawPixel(img, ex + dx, ey + dy, pupil);
        }
    }
    if (rad >= 3) {
        ImageDrawPixel(img, ex - 1, ey - 2, WHITE);
        ImageDrawPixel(img, ex, ey - 2, WHITE);
        ImageDrawPixel(img, ex - 1, ey - 1, WHITE);
        ImageDrawPixel(img, ex, ey - 1, WHITE);
    } else if (rad >= 2) {
        ImageDrawPixel(img, hx + 1, hy + 1, WHITE);
        ImageDrawPixel(img, hx + 2, hy + 1, WHITE);
        ImageDrawPixel(img, hx + 1, hy + 2, WHITE);
    } else {
        ImageDrawPixel(img, hx + 1, hy, WHITE);
        ImageDrawPixel(img, hx + 1, hy + 1, WHITE);
    }
}

static Image MakeAppIconImage(int size)
{
    Image img = GenImageColor(size, size, BLANK);
    int cx = size / 2;
    int cy = size / 2;
    int r = size * 27 / 64;
    int eye_dx = (r + 2) / 2;
    int eye_y = cy - r / 4;
    int eye_rad = size >= 32 ? 3 : 2;
    Color teal = { 72, 180, 168, 255 };
    Color pink = { 244, 114, 182, 255 };
    Color edge = { 28, 48, 36, 255 };

    if (r < 4) r = 4;
    if (eye_dx < 2) eye_dx = 2;
    IconFillCircleHalf(&img, cx, cy, r, teal, 1);
    IconFillCircleHalf(&img, cx, cy, r, pink, 0);
    IconDrawRing(&img, cx, cy, r, 1, edge);
    IconDrawJellyEye(&img, cx - eye_dx, eye_y, eye_rad);
    IconDrawJellyEye(&img, cx + eye_dx, eye_y, eye_rad);
    return img;
}

void Game_SetWindowIcon(void)
{
    Image icons[2];
    icons[0] = MakeAppIconImage(32);
    icons[1] = MakeAppIconImage(16);
    SetWindowIcons(icons, 2);
    UnloadImage(icons[0]);
    UnloadImage(icons[1]);
}

#ifdef ICON_GEN_MAIN
static void WriteIco(const char *path, const Image *img)
{
    FILE *f;
    unsigned char *and_mask;
    int w = img->width;
    int h = img->height;
    int xor_size = w * h * 4;
    int and_row = ((w + 31) / 32) * 4;
    int and_size = and_row * h;
    int dib_size = 40 + xor_size + and_size;
    int offset = 6 + 16;
    int x, y;
    unsigned char bih[40];

    f = fopen(path, "wb");
    if (!f) return;

    fputc(0, f); fputc(0, f);
    fputc(1, f); fputc(0, f);
    fputc(1, f); fputc(0, f);

    fputc((unsigned char)w, f);
    fputc((unsigned char)h, f);
    fputc(0, f);
    fputc(0, f);
    fputc(1, f); fputc(0, f);
    fputc(32, f); fputc(0, f);
    fwrite(&dib_size, 4, 1, f);
    fwrite(&offset, 4, 1, f);

    memset(bih, 0, sizeof(bih));
    bih[0] = 40;
    *(int *)(bih + 4) = w;
    *(int *)(bih + 8) = h * 2;
    *(short *)(bih + 12) = 1;
    *(short *)(bih + 14) = 32;
  fwrite(bih, 1, 40, f);

    for (y = h - 1; y >= 0; y--) {
        for (x = 0; x < w; x++) {
            Color c = GetImageColor(*img, x, y);
            unsigned char px[4] = { c.b, c.g, c.r, c.a };
            fwrite(px, 1, 4, f);
        }
    }

    and_mask = (unsigned char *)calloc((size_t)and_size, 1);
    if (and_mask) {
        for (y = 0; y < h; y++) {
            for (x = 0; x < w; x++) {
                Color c = GetImageColor(*img, x, y);
                if (c.a < 128) {
                    int row = h - 1 - y;
                    and_mask[row * and_row + x / 8] |= (unsigned char)(0x80 >> (x & 7));
                }
            }
        }
        fwrite(and_mask, 1, (size_t)and_size, f);
        free(and_mask);
    }
    fclose(f);
}

int main(int argc, char **argv)
{
    Image img;
    const char *out = (argc > 1) ? argv[1] : "build/app_icon.ico";
    img = MakeAppIconImage(32);
    WriteIco(out, &img);
    UnloadImage(img);
    return 0;
}
#endif
