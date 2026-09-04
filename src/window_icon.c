#include "game.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
#define COBJMACROS
#define Rectangle Win32Rectangle
#define CloseWindow Win32CloseWindow
#define ShowCursor Win32ShowCursor
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shobjidl.h>
#include <shlobj.h>
#undef Rectangle
#undef CloseWindow
#undef ShowCursor
#endif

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
    IconDrawRing(&img, cx, cy, r, 2, edge);
    IconDrawJellyEye(&img, cx - eye_dx, eye_y, eye_rad);
    IconDrawJellyEye(&img, cx + eye_dx, eye_y, eye_rad);
    ImageFormat(&img, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);
    return img;
}

#if defined(_WIN32)
static HICON CreateHIconFromImage(Image img)
{
    BITMAPV5HEADER bi;
    HDC dc;
    HBITMAP color;
    HBITMAP mask;
    ICONINFO ii;
    HICON handle;
    unsigned char *target = NULL;
    unsigned char *source;
    unsigned char *mask_bits;
    int i;
    int n;
    int mask_stride;

    if (img.data == NULL || img.width <= 0 || img.height <= 0)
        return NULL;

    ZeroMemory(&bi, sizeof(bi));
    bi.bV5Size = sizeof(bi);
    bi.bV5Width = img.width;
    bi.bV5Height = -img.height;
    bi.bV5Planes = 1;
    bi.bV5BitCount = 32;
    bi.bV5Compression = BI_BITFIELDS;
    bi.bV5RedMask = 0x00ff0000;
    bi.bV5GreenMask = 0x0000ff00;
    bi.bV5BlueMask = 0x000000ff;
    bi.bV5AlphaMask = 0xff000000;

    dc = GetDC(NULL);
    color = CreateDIBSection(dc, (BITMAPINFO *)&bi, DIB_RGB_COLORS, (void **)&target, NULL, 0);
    ReleaseDC(NULL, dc);
    if (!color || !target)
        return NULL;

    source = (unsigned char *)img.data;
    n = img.width * img.height;
    for (i = 0; i < n; i++) {
        target[0] = source[2];
        target[1] = source[1];
        target[2] = source[0];
        target[3] = source[3];
        target += 4;
        source += 4;
    }

    /* Monochrome AND mask: 1 = transparent. Must be initialized (GLFW leaves it garbage). */
    mask_stride = ((img.width + 15) / 16) * 2;
    mask_bits = (unsigned char *)calloc((size_t)mask_stride * (size_t)img.height, 1);
    if (!mask_bits) {
        DeleteObject(color);
        return NULL;
    }
    source = (unsigned char *)img.data;
    for (i = 0; i < n; i++) {
        int x = i % img.width;
        int y = i / img.width;
        unsigned char a = source[i * 4 + 3];
        if (a < 128) {
            int byte_index = y * mask_stride + x / 8;
            mask_bits[byte_index] |= (unsigned char)(0x80 >> (x & 7));
        }
    }
    mask = CreateBitmap(img.width, img.height, 1, 1, mask_bits);
    free(mask_bits);
    if (!mask) {
        DeleteObject(color);
        return NULL;
    }

    ZeroMemory(&ii, sizeof(ii));
    ii.fIcon = TRUE;
    ii.hbmMask = mask;
    ii.hbmColor = color;
    handle = CreateIconIndirect(&ii);
    DeleteObject(color);
    DeleteObject(mask);
    return handle;
}
#endif

void Game_InitTaskbarAppId(void)
{
#if defined(_WIN32)
    /* Must run before InitWindow so the taskbar binds to this identity + EXE icon. */
    SetCurrentProcessExplicitAppUserModelID(L"JellyReversi.App.1");
#endif
}

int Game_MonitorForLaunch(void)
{
    int fallback = GetCurrentMonitor();
    int n = GetMonitorCount();

    if (fallback < 0)
        fallback = 0;

#if defined(_WIN32)
    {
        POINT pt;
        MONITORINFO mi;
        HMONITOR hmon;
        int i;
        int best = fallback;
        int best_dist = 0x7fffffff;

        if (!GetCursorPos(&pt))
            return fallback;
        hmon = MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST);
        mi.cbSize = sizeof(mi);
        if (!hmon || !GetMonitorInfo(hmon, &mi))
            return fallback;
        for (i = 0; i < n; i++) {
            Vector2 origin = GetMonitorPosition(i);
            int dx = (int)origin.x - (int)mi.rcMonitor.left;
            int dy = (int)origin.y - (int)mi.rcMonitor.top;
            int dist = dx * dx + dy * dy;

            if (dist < best_dist) {
                best_dist = dist;
                best = i;
            }
        }
        return best;
    }
#else
    (void)n;
    return fallback;
#endif
}

#if defined(_WIN32)
static void RefreshTaskbarButton(HWND hwnd)
{
    WCHAR path[MAX_PATH];

    if (!hwnd) return;

    /* After a rebuild the shell may keep a blank first-show snapshot.
     * Hide/show forces it to re-query the window icon without COM deps. */
    ShowWindow(hwnd, SW_HIDE);
    ShowWindow(hwnd, SW_SHOW);

    if (GetModuleFileNameW(NULL, path, MAX_PATH) > 0)
        SHChangeNotify(SHCNE_UPDATEITEM, SHCNF_PATHW | SHCNF_FLUSHNOWAIT, path, NULL);
}
#endif

void Game_SetWindowIcon(void)
{
#if defined(_WIN32)
    HWND hwnd = (HWND)GetWindowHandle();
    int cx = GetSystemMetrics(SM_CXICON);
    int cy = GetSystemMetrics(SM_CYICON);
    int csx = GetSystemMetrics(SM_CXSMICON);
    int csy = GetSystemMetrics(SM_CYSMICON);
    Image big_img;
    Image small_img;
    HICON big;
    HICON small;

    /* Do not call raylib SetWindowIcons on Win32: GLFW overwrites WM_SETICON
     * with icons that often fail on the taskbar while the title bar still works. */

    if (cx < 1) cx = 32;
    if (cy < 1) cy = 32;
    if (csx < 1) csx = 16;
    if (csy < 1) csy = 16;

  /* Same raster as build/app_icon.ico (MakeAppIconImage). Taskbar uses the ICO
   * embedded in the exe; title bar uses these HICONs. */
    big_img = MakeAppIconImage(cx > cy ? cx : cy);
    small_img = MakeAppIconImage(csx > csy ? csx : csy);
    big = CreateHIconFromImage(big_img);
    small = CreateHIconFromImage(small_img);
    UnloadImage(big_img);
    UnloadImage(small_img);

    if (hwnd) {
        LONG_PTR ex;

        if (big) {
            SendMessageW(hwnd, WM_SETICON, ICON_BIG, (LPARAM)big);
            SetClassLongPtrW(hwnd, GCLP_HICON, (LONG_PTR)big);
        }
        if (small) {
            SendMessageW(hwnd, WM_SETICON, ICON_SMALL, (LPARAM)small);
            SetClassLongPtrW(hwnd, GCLP_HICONSM, (LONG_PTR)small);
        }

        ex = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
        SetWindowLongPtrW(hwnd, GWL_EXSTYLE, ex | WS_EX_APPWINDOW);
        SetWindowPos(hwnd, NULL, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_FRAMECHANGED);
        RefreshTaskbarButton(hwnd);
    }
#else
    {
        Image icons[3];
        icons[0] = MakeAppIconImage(48);
        icons[1] = MakeAppIconImage(32);
        icons[2] = MakeAppIconImage(16);
        SetWindowIcons(icons, 3);
        UnloadImage(icons[0]);
        UnloadImage(icons[1]);
        UnloadImage(icons[2]);
    }
#endif
}

static Texture2D g_app_icon_tex;
static int g_app_icon_tex_ready = 0;

void Game_DrawAppIcon(int cx, int cy, int size)
{
    Rectangle src, dst;

    if (size < 8) size = 8;
    if (!g_app_icon_tex_ready) {
        Image img = MakeAppIconImage(32);
        g_app_icon_tex = LoadTextureFromImage(img);
        UnloadImage(img);
        g_app_icon_tex_ready = 1;
    }
    if (g_app_icon_tex.id == 0) return;

    src = (Rectangle){ 0, 0, (float)g_app_icon_tex.width, (float)g_app_icon_tex.height };
    dst = (Rectangle){
        (float)(cx - size / 2),
        (float)(cy - size / 2),
        (float)size,
        (float)size
    };
    DrawTexturePro(g_app_icon_tex, src, dst, (Vector2){ 0, 0 }, 0.0f, WHITE);
}

void Game_UnloadAppIcon(void)
{
    if (g_app_icon_tex_ready) {
        UnloadTexture(g_app_icon_tex);
        g_app_icon_tex = (Texture2D){ 0 };
        g_app_icon_tex_ready = 0;
    }
}

#ifdef ICON_GEN_MAIN
static int IcoDib32PayloadSize(int w, int h)
{
    int mask_stride = ((w + 31) / 32) * 4;
    return 40 + w * h * 4 + mask_stride * h;
}

static int WriteIcoDib32Image(FILE *f, const Image *img)
{
    BITMAPINFOHEADER bih;
    int w = img->width;
    int h = img->height;
    int mask_stride = ((w + 31) / 32) * 4;
    unsigned char *mask;
    int x;
    int y;

    memset(&bih, 0, sizeof(bih));
    bih.biSize = (DWORD)sizeof(bih);
    bih.biWidth = w;
    bih.biHeight = h * 2;
    bih.biPlanes = 1;
    bih.biBitCount = 32;
    bih.biCompression = BI_RGB;
    bih.biSizeImage = (DWORD)(w * h * 4);
    fwrite(&bih, sizeof(bih), 1, f);

    for (y = h - 1; y >= 0; y--) {
        for (x = 0; x < w; x++) {
            Color c = GetImageColor(*img, x, y);
            unsigned char px[4] = { c.b, c.g, c.r, c.a };
            fwrite(px, 4, 1, f);
        }
    }

    mask = (unsigned char *)calloc((size_t)mask_stride * (size_t)h, 1);
    if (!mask)
        return 0;
    for (y = 0; y < h; y++) {
        for (x = 0; x < w; x++) {
            Color c = GetImageColor(*img, x, y);
            if (c.a < 128) {
                int row = h - 1 - y;
                mask[row * mask_stride + x / 8] |= (unsigned char)(0x80 >> (x & 7));
            }
        }
    }
    fwrite(mask, (size_t)mask_stride * (size_t)h, 1, f);
    free(mask);
    return IcoDib32PayloadSize(w, h);
}

static void WriteIcoDibMulti(const char *path, Image *imgs, int count)
{
    FILE *f;
    int i;
    int offset;
    int *payload_sizes;

    payload_sizes = (int *)calloc((size_t)count, sizeof(int));
    if (!payload_sizes)
        return;

    for (i = 0; i < count; i++)
        payload_sizes[i] = IcoDib32PayloadSize(imgs[i].width, imgs[i].height);

    offset = 6 + 16 * count;
    f = fopen(path, "wb");
    if (!f) {
        free(payload_sizes);
        return;
    }

    fputc(0, f); fputc(0, f);
    fputc(1, f); fputc(0, f);
    fputc((unsigned char)count, f); fputc(0, f);

    for (i = 0; i < count; i++) {
        int w = imgs[i].width;
        int h = imgs[i].height;
        int size = payload_sizes[i];
        fputc(w >= 256 ? 0 : (unsigned char)w, f);
        fputc(h >= 256 ? 0 : (unsigned char)h, f);
        fputc(0, f);
        fputc(0, f);
        fputc(1, f); fputc(0, f);
        fputc(32, f); fputc(0, f);
        fwrite(&size, 4, 1, f);
        fwrite(&offset, 4, 1, f);
        offset += size;
    }

    for (i = 0; i < count; i++)
        WriteIcoDib32Image(f, &imgs[i]);

    fclose(f);
    free(payload_sizes);
}

int main(int argc, char **argv)
{
    static const int sizes[] = { 16, 32, 48, 64, 128 };
    Image imgs[(int)(sizeof(sizes) / sizeof(sizes[0]))];
    const char *out = (argc > 1) ? argv[1] : "build/app_icon.ico";
    int i;
    int count = (int)(sizeof(sizes) / sizeof(sizes[0]));

    for (i = 0; i < count; i++)
        imgs[i] = MakeAppIconImage(sizes[i]);
    WriteIcoDibMulti(out, imgs, count);
    for (i = 0; i < count; i++)
        UnloadImage(imgs[i]);
    return 0;
}
#endif
