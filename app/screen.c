// Pictures of the screen, and drawing them on the other side. Windows' own JPEG code is only
// reachable through COM, which Blood can't call.
#define COBJMACROS
#include <windows.h>
#include <wincodec.h>
#include <wincrypt.h>
#include <stdlib.h>
#include <string.h>

typedef unsigned char u8;
typedef unsigned int u32;
#define BLOCK 64

static IWICImagingFactory *wic(void) {
    static IWICImagingFactory *f;
    if (!f) {
        CoInitializeEx(NULL, COINIT_MULTITHREADED);
        if (FAILED(CoCreateInstance(&CLSID_WICImagingFactory, NULL, CLSCTX_INPROC_SERVER, &IID_IWICImagingFactory, (void **)&f))) f = NULL;
    }
    return f;
}

void bloodymirror_dpi(void) { SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2); }

// ---- screens ----
typedef struct { int *out; int n, cap; } Screens;
static BOOL CALLBACK add_screen(HMONITOR m, HDC dc, LPRECT r, LPARAM p) {
    Screens *s = (Screens *)p;
    MONITORINFO mi = { sizeof mi };
    if (s->n >= s->cap || !GetMonitorInfoW(m, &mi)) return TRUE;
    int at = s->n++;
    if (mi.dwFlags & MONITORINFOF_PRIMARY) { memmove(s->out + 4, s->out, at * 16); at = 0; }
    int *o = s->out + at * 4;
    o[0] = mi.rcMonitor.left; o[1] = mi.rcMonitor.top;
    o[2] = mi.rcMonitor.right - mi.rcMonitor.left; o[3] = mi.rcMonitor.bottom - mi.rcMonitor.top;
    return TRUE;
}
// Fills x, y, width, height for each screen, main one first. Returns how many.
int bloodymirror_screens(int *out, int cap) {
    Screens s = { out, 0, cap };
    EnumDisplayMonitors(NULL, NULL, add_screen, (LPARAM)&s);
    return s.n;
}

// ---- taking pictures ----
static struct { HDC dc; HBITMAP bmp; u32 *now, *old; int w, h, x, y, fresh; } g;

static int grab_ready(int w, int h) {
    if (g.dc && g.w == w && g.h == h) return 1;
    if (g.dc) { DeleteDC(g.dc); DeleteObject(g.bmp); free(g.old); memset(&g, 0, sizeof g); }
    BITMAPINFO bi = { { sizeof(BITMAPINFOHEADER), w, -h, 1, 32, BI_RGB } };
    g.dc = CreateCompatibleDC(NULL);
    g.bmp = CreateDIBSection(g.dc, &bi, DIB_RGB_COLORS, (void **)&g.now, NULL, 0);
    g.old = malloc((size_t)w * h * 4);
    if (!g.dc || !g.bmp || !g.old) return 0;
    SelectObject(g.dc, g.bmp);
    g.w = w; g.h = h; g.fresh = 1;
    return 1;
}

static void add_cursor(int x, int y) {
    CURSORINFO ci = { sizeof ci };
    ICONINFO ii;
    if (!GetCursorInfo(&ci) || !(ci.flags & CURSOR_SHOWING) || !GetIconInfo(ci.hCursor, &ii)) return;
    DrawIconEx(g.dc, ci.ptScreenPos.x - x - (int)ii.xHotspot, ci.ptScreenPos.y - y - (int)ii.yHotspot, ci.hCursor, 0, 0, 0, NULL, DI_NORMAL);
    if (ii.hbmMask) DeleteObject(ii.hbmMask);
    if (ii.hbmColor) DeleteObject(ii.hbmColor);
}

static int jpeg(int x, int y, int w, int h, float quality, u8 *out, u32 cap) {
    IWICImagingFactory *f = wic();
    IWICStream *st = NULL; IWICBitmapEncoder *en = NULL; IWICBitmapFrameEncode *fr = NULL; IPropertyBag2 *bag = NULL;
    IWICBitmap *src = NULL;
    int size = -1;
    if (!f) return -1;
    // WIC's JPEG encoder wants 24 bits, so convert here.
    UINT stride = (w * 3 + 3) & ~3u;
    static u8 *rgb; static size_t rgb_cap;
    if (rgb_cap < (size_t)stride * h) { free(rgb); rgb_cap = (size_t)stride * h; rgb = malloc(rgb_cap); if (!rgb) { rgb_cap = 0; return -1; } }
    for (int j = 0; j < h; j++) {
        const u32 *s = g.now + (size_t)(y + j) * g.w + x; u8 *d = rgb + (size_t)j * stride;
        for (int i = 0; i < w; i++, d += 3) { u32 p = s[i]; d[0] = (u8)p; d[1] = (u8)(p >> 8); d[2] = (u8)(p >> 16); }
    }
    PROPBAG2 opt = { 0 }; opt.pstrName = L"ImageQuality";
    VARIANT v; VariantInit(&v); v.vt = VT_R4; v.fltVal = quality;
    GUID fmt = GUID_WICPixelFormat24bppBGR;
    ULARGE_INTEGER end; LARGE_INTEGER zero = { 0 };
    if (SUCCEEDED(IWICImagingFactory_CreateStream(f, &st)) && SUCCEEDED(IWICStream_InitializeFromMemory(st, out, cap))
        && SUCCEEDED(IWICImagingFactory_CreateEncoder(f, &GUID_ContainerFormatJpeg, NULL, &en))
        && SUCCEEDED(IWICBitmapEncoder_Initialize(en, (IStream *)st, WICBitmapEncoderNoCache))
        && SUCCEEDED(IWICBitmapEncoder_CreateNewFrame(en, &fr, &bag))
        && SUCCEEDED(IPropertyBag2_Write(bag, 1, &opt, &v)) && SUCCEEDED(IWICBitmapFrameEncode_Initialize(fr, bag))
        && SUCCEEDED(IWICBitmapFrameEncode_SetSize(fr, w, h)) && SUCCEEDED(IWICBitmapFrameEncode_SetPixelFormat(fr, &fmt))
        && SUCCEEDED(IWICBitmapFrameEncode_WritePixels(fr, h, stride, stride * h, rgb))
        && SUCCEEDED(IWICBitmapFrameEncode_Commit(fr)) && SUCCEEDED(IWICBitmapEncoder_Commit(en))
        && SUCCEEDED(IWICStream_Seek(st, zero, STREAM_SEEK_CUR, &end))) size = (int)end.QuadPart;
    if (src) IWICBitmap_Release(src);
    if (bag) IPropertyBag2_Release(bag);
    if (fr) IWICBitmapFrameEncode_Release(fr);
    if (en) IWICBitmapEncoder_Release(en);
    if (st) IWICStream_Release(st);
    return size;
}

static u8 *p16(u8 *p, int v) { p[0] = (u8)v; p[1] = (u8)(v >> 8); return p + 2; }
static u8 *p32(u8 *p, u32 v) { p = p16(p, v & 0xffff); return p16(p, v >> 16); }

// The changed parts of one screen: width, height, count, then for each part x, y, width, height,
// length and a JPEG. Returns the size, 0 when nothing changed, or -1 when Windows shows nothing
// (locked, or an administrator prompt is open).
int bloodymirror_grab(int x, int y, int w, int h, int quality, int whole, u8 *out, int cap) {
    if (w < 1 || h < 1 || w > 16384 || h > 16384 || !grab_ready(w, h)) return -1;
    HDC screen = GetDC(NULL);
    BOOL ok = screen && BitBlt(g.dc, 0, 0, w, h, screen, x, y, SRCCOPY | CAPTUREBLT);
    if (screen) ReleaseDC(NULL, screen);
    if (!ok) { g.fresh = 1; return -1; }
    add_cursor(x, y);
    GdiFlush();
    if (g.x != x || g.y != y) { g.x = x; g.y = y; g.fresh = 1; }
    if (whole) g.fresh = 1;
    static u8 dirty[256][256];
    int bw = (w + BLOCK - 1) / BLOCK, bh = (h + BLOCK - 1) / BLOCK, count = 0;
    for (int by = 0; by < bh; by++) for (int bx = 0; bx < bw; bx++) {
        int x0 = bx * BLOCK, n = min(BLOCK, w - x0) * 4, y1 = min(h, (by + 1) * BLOCK), d = g.fresh;
        for (int j = by * BLOCK; j < y1 && !d; j++) d = memcmp(g.now + (size_t)j * w + x0, g.old + (size_t)j * w + x0, n) != 0;
        dirty[by][bx] = (u8)d;
    }
    u8 *p = p16(p16(out, w), h), *count_at = p;
    p += 2;
    for (int by = 0; by < bh; by++) for (int bx = 0; bx < bw; bx++) {
        if (!dirty[by][bx]) continue;
        int ex = bx, ey = by + 1;
        while (ex < bw && dirty[by][ex]) ex++;
        for (; ey < bh; ey++) { int all = 1; for (int i = bx; i < ex; i++) all &= dirty[ey][i]; if (!all) break; }
        for (int j = by; j < ey; j++) memset(&dirty[j][bx], 0, ex - bx);
        int rx = bx * BLOCK, ry = by * BLOCK, rw = min(w, ex * BLOCK) - rx, rh = min(h, ey * BLOCK) - ry;
        long long room = (long long)cap - (p - out) - 12;
        int size = room > 1024 ? jpeg(rx, ry, rw, rh, quality / 100.0f, p + 12, (u32)room) : -1;
        if (size < 0) { g.fresh = 1; return -2; }
        p = p32(p16(p16(p16(p16(p, rx), ry), rw), rh), size) + size;
        count++;
    }
    if (!count) return 0;
    p16(count_at, count);
    memcpy(g.old, g.now, (size_t)w * h * 4);
    g.fresh = 0;
    return (int)(p - out);
}

// ---- mouse and keyboard ----
static u8 held[1024], buttons;

static void send_key(int scan, int down) {
    INPUT in = { INPUT_KEYBOARD };
    in.ki.wScan = (WORD)(scan & 0xff);
    in.ki.dwFlags = KEYEVENTF_SCANCODE | (scan & 0x100 ? KEYEVENTF_EXTENDEDKEY : 0) | (down ? 0 : KEYEVENTF_KEYUP);
    SendInput(1, &in, sizeof in);
}
// scan: bits 0-7 the key, bit 8 set for the extended keys (arrows, right Ctrl, ...).
void bloodymirror_key(int scan, int down) {
    if (scan <= 0 || scan > 0x1ff) return;
    held[scan] = (u8)down;
    send_key(scan, down);
}
void bloodymirror_type(const wchar_t *text, int units) {
    for (int i = 0; i < units; i++) {
        INPUT in[2] = { { INPUT_KEYBOARD }, { INPUT_KEYBOARD } };
        in[0].ki.wScan = in[1].ki.wScan = text[i];
        in[0].ki.dwFlags = KEYEVENTF_UNICODE; in[1].ki.dwFlags = KEYEVENTF_UNICODE | KEYEVENTF_KEYUP;
        if (text[i] == '\n') { in[0].ki.wScan = in[1].ki.wScan = 0; in[0].ki.dwFlags = 0; in[0].ki.wVk = in[1].ki.wVk = VK_RETURN; in[1].ki.dwFlags = KEYEVENTF_KEYUP; }
        SendInput(2, in, sizeof in[0]);
    }
}
// Where the pointer goes, in screen pixels.
void bloodymirror_move(int x, int y) {
    int vx = GetSystemMetrics(SM_XVIRTUALSCREEN), vy = GetSystemMetrics(SM_YVIRTUALSCREEN);
    int vw = GetSystemMetrics(SM_CXVIRTUALSCREEN), vh = GetSystemMetrics(SM_CYVIRTUALSCREEN);
    if (vw < 2 || vh < 2) return;
    INPUT in = { INPUT_MOUSE };
    in.mi.dx = (int)(((long long)(x - vx) * 65536 + vw / 2) / vw); in.mi.dy = (int)(((long long)(y - vy) * 65536 + vh / 2) / vh);
    in.mi.dwFlags = MOUSEEVENTF_MOVE | MOUSEEVENTF_ABSOLUTE | MOUSEEVENTF_VIRTUALDESK;
    SendInput(1, &in, sizeof in);
}
// 0 left, 1 middle, 2 right, 3 back, 4 forward: the numbers browsers use.
void bloodymirror_button(int b, int down) {
    static const DWORD flags[] = { MOUSEEVENTF_LEFTDOWN, MOUSEEVENTF_MIDDLEDOWN, MOUSEEVENTF_RIGHTDOWN, MOUSEEVENTF_XDOWN, MOUSEEVENTF_XDOWN };
    if (b < 0 || b > 4) return;
    if (down) buttons |= 1 << b; else buttons &= ~(1 << b);
    INPUT in = { INPUT_MOUSE };
    in.mi.dwFlags = down ? flags[b] : flags[b] << 1; // every "up" flag is the "down" flag times two
    if (b > 2) in.mi.mouseData = b - 2;
    SendInput(1, &in, sizeof in);
}
void bloodymirror_wheel(int dy, int dx) {
    INPUT in = { INPUT_MOUSE };
    if (dy) { in.mi.dwFlags = MOUSEEVENTF_WHEEL; in.mi.mouseData = dy; SendInput(1, &in, sizeof in); }
    if (dx) { in.mi.dwFlags = MOUSEEVENTF_HWHEEL; in.mi.mouseData = dx; SendInput(1, &in, sizeof in); }
}
// Lets go of everything, so a lost connection never leaves a key stuck.
void bloodymirror_let_go(void) {
    for (int i = 1; i < 512; i++) if (held[i]) { held[i] = 0; send_key(i, 0); }
    for (int b = 0; b < 5; b++) if (buttons >> b & 1) bloodymirror_button(b, 0);
}

// ---- showing pictures ----
static struct { HDC dc; HBITMAP bmp; u8 *px; int w, h; } v;

static int view_ready(int w, int h) {
    if (v.dc && v.w == w && v.h == h) return 1;
    if (v.dc) { DeleteDC(v.dc); DeleteObject(v.bmp); memset(&v, 0, sizeof v); }
    BITMAPINFO bi = { { sizeof(BITMAPINFOHEADER), w, -h, 1, 32, BI_RGB } };
    v.dc = CreateCompatibleDC(NULL);
    v.bmp = CreateDIBSection(v.dc, &bi, DIB_RGB_COLORS, (void **)&v.px, NULL, 0);
    if (!v.dc || !v.bmp) return 0;
    SelectObject(v.dc, v.bmp);
    v.w = w; v.h = h;
    return 1;
}
static u32 r16(const u8 *p) { return p[0] | p[1] << 8; }

// Draws what bloodymirror_grab made. Returns 0 if any of it is not as it should be.
int bloodymirror_show(const u8 *in, int len) {
    IWICImagingFactory *f = wic();
    if (!f || len < 6) return 0;
    u32 w = r16(in), h = r16(in + 2), n = r16(in + 4);
    if (!w || !h || w > 16384 || h > 16384 || !view_ready(w, h)) return 0;
    const u8 *p = in + 6, *end = in + len;
    while (n--) {
        if (end - p < 12) return 0;
        u32 x = r16(p), y = r16(p + 2), tw = r16(p + 4), th = r16(p + 6), size = r16(p + 8) | r16(p + 10) << 16;
        p += 12;
        if (size > (size_t)(end - p) || !tw || !th || x + tw > w || y + th > h) return 0;
        IWICStream *st = NULL; IWICBitmapDecoder *de = NULL; IWICBitmapFrameDecode *fr = NULL; IWICFormatConverter *co = NULL;
        UINT jw = 0, jh = 0;
        int ok = SUCCEEDED(IWICImagingFactory_CreateStream(f, &st)) && SUCCEEDED(IWICStream_InitializeFromMemory(st, (BYTE *)p, size))
            && SUCCEEDED(IWICImagingFactory_CreateDecoder(f, &GUID_ContainerFormatJpeg, NULL, &de))
            && SUCCEEDED(IWICBitmapDecoder_Initialize(de, (IStream *)st, WICDecodeMetadataCacheOnDemand)) && SUCCEEDED(IWICBitmapDecoder_GetFrame(de, 0, &fr))
            && SUCCEEDED(IWICBitmapFrameDecode_GetSize(fr, &jw, &jh)) && jw == tw && jh == th
            && SUCCEEDED(IWICImagingFactory_CreateFormatConverter(f, &co))
            && SUCCEEDED(IWICFormatConverter_Initialize(co, (IWICBitmapSource *)fr, &GUID_WICPixelFormat32bppBGR, WICBitmapDitherTypeNone, NULL, 0, WICBitmapPaletteTypeCustom))
            && SUCCEEDED(IWICFormatConverter_CopyPixels(co, NULL, w * 4, (w * (th - 1) + tw) * 4, v.px + ((size_t)y * w + x) * 4));
        if (co) IWICFormatConverter_Release(co);
        if (fr) IWICBitmapFrameDecode_Release(fr);
        if (de) IWICBitmapDecoder_Release(de);
        if (st) IWICStream_Release(st);
        if (!ok) return 0;
        p += size;
    }
    return 1;
}

// The largest area of the window with the picture's shape: x, y, width, height.
static void fit(int cw, int ch, int *o) {
    int w = cw, h = v.w ? (int)((long long)cw * v.h / v.w) : ch;
    if (h > ch) { h = ch; w = (int)((long long)ch * v.w / v.h); }
    o[0] = (cw - w) / 2; o[1] = (ch - h) / 2; o[2] = w; o[3] = h;
}
void bloodymirror_paint(HWND hwnd) {
    PAINTSTRUCT ps; RECT r; int o[4];
    HDC dc = BeginPaint(hwnd, &ps);
    GetClientRect(hwnd, &r);
    HBRUSH black = GetStockObject(BLACK_BRUSH);
    if (!v.dc) FillRect(dc, &r, black);
    else {
        fit(r.right, r.bottom, o);
        SetStretchBltMode(dc, o[2] < v.w ? HALFTONE : COLORONCOLOR);
        SetBrushOrgEx(dc, 0, 0, NULL);
        if (o[2] == v.w && o[3] == v.h) BitBlt(dc, o[0], o[1], v.w, v.h, v.dc, 0, 0, SRCCOPY);
        else StretchBlt(dc, o[0], o[1], o[2], o[3], v.dc, 0, 0, v.w, v.h, SRCCOPY);
        RECT a = { 0, 0, o[0], r.bottom }, b = { o[0] + o[2], 0, r.right, r.bottom }, c = { 0, 0, r.right, o[1] }, d = { 0, o[1] + o[3], r.right, r.bottom };
        FillRect(dc, &a, black); FillRect(dc, &b, black); FillRect(dc, &c, black); FillRect(dc, &d, black);
    }
    EndPaint(hwnd, &ps);
}
// A point in the window as 0..65535 across the picture, x in the low half. -1 when nothing is shown.
long long bloodymirror_point(HWND hwnd, int x, int y) {
    RECT r; int o[4];
    GetClientRect(hwnd, &r);
    if (!v.w) return -1;
    fit(r.right, r.bottom, o);
    if (o[2] < 1 || o[3] < 1) return -1;
    long long px = (long long)(x - o[0]) * 65535 / o[2], py = (long long)(y - o[1]) * 65535 / o[3];
    px = max(0, min(65535, px)); py = max(0, min(65535, py));
    return px | py << 16;
}

// ---- keeping the saved key readable only by this Windows account ----
int bloodymirror_protect(const u8 *in, int len, u8 *out, int cap, int open) {
    DATA_BLOB a = { len, (BYTE *)in }, b = { 0 };
    BOOL ok = open ? CryptUnprotectData(&a, NULL, NULL, NULL, NULL, CRYPTPROTECT_UI_FORBIDDEN, &b)
                   : CryptProtectData(&a, L"BloodyMirror", NULL, NULL, NULL, CRYPTPROTECT_UI_FORBIDDEN, &b);
    int n = ok && (int)b.cbData <= cap ? (int)b.cbData : 0;
    if (n) memcpy(out, b.pbData, n);
    if (b.pbData) { SecureZeroMemory(b.pbData, b.cbData); LocalFree(b.pbData); }
    return n;
}
