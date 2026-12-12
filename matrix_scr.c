/* Matrix Rain — écran de veille Windows natif (Win32 + OpenGL 1.1)
 * Rendu procédural : net à toute résolution, aucune déformation quel que soit le ratio.
 * Compilation : x86_64-w64-mingw32-gcc -O2 -mwindows -municode matrix_scr.c -o MatrixRain.scr -lopengl32 -lgdi32
 * Arguments standards : /s (plein écran), /p <hwnd> (aperçu), /c (configuration)
 */
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#include <windows.h>
#include <GL/gl.h>
#include <math.h>
#include <stdlib.h>
#include <wchar.h>

#ifndef GL_CLAMP_TO_EDGE
#define GL_CLAMP_TO_EDGE 0x812F
#endif

static const wchar_t GLYPHS[] =
    L"\x30A2\x30A4\x30A6\x30A8\x30AA\x30AB\x30AD\x30B1\x30B3\x30B5\x30B7\x30B9\x30BB\x30BD\x30BF\x30C4\x30C6"
    L"\x30CA\x30CB\x30CC\x30CD\x30CF\x30D2\x30DB\x30DE\x30DF\x30E0\x30E1\x30E2\x30E4\x30E6\x30E9\x30EA\x30EF\x30F2\x30F3"
    L"012345789Z:\x30FB\"=*+-<>|\x65E5\x6587\x5347\x5144";
#define NG ((int)(sizeof(GLYPHS) / sizeof(wchar_t)) - 1)
#define TILES_PER_ROW 16
#define MAX_DROPS 8

typedef struct { float y, speed, level, plateau, fade; } Drop;
typedef struct { int n; Drop d[MAX_DROPS]; } Column;

/* Paramètres mesurés sur la vidéo d'origine (1080p / 25 im/s) */
#define COL_RATIO   0.8f    /* pas des colonnes = 0,8 x pas vertical (16 px / 20 px) */
#define ROWS_REF    54      /* ~54 rangées sur le plus petit côté de l'écran */
#define BASE_SPAWN  0.055f  /* départs / s / colonne hors salve */
#define BURST_SPAWN 0.5f    /* départs / s / colonne pendant une salve */
#define MUTATE      0.07f   /* changements de glyphe / s / cellule */

static HWND g_hwnd;
static HDC g_hdc;
static HGLRC g_rc;
static int g_preview = 0, g_W, g_H, g_cell, g_colW, g_cols, g_rows;
static int g_tile, g_pad, g_atlasW, g_atlasH;
static GLuint g_texMain, g_texGlow;
static unsigned short *g_ch;
static double *g_t;
static float *g_lv, *g_pl, *g_fd;
static Column *g_col;
static double g_sim = 0, g_burstStart = 1, g_burstEnd = 2;
static POINT g_mouse0;
static int g_mouseInit = 0, g_quit = 0;
static unsigned int g_rng = 2463534242u;

static unsigned int xr(void) { g_rng ^= g_rng << 13; g_rng ^= g_rng >> 17; g_rng ^= g_rng << 5; return g_rng; }
static float rnd(float a, float b) { return a + (b - a) * (xr() & 0xFFFFFF) / 16777216.0f; }
static int pick(void) { return (int)(xr() % NG); }

static double now_s(void) {
    static LARGE_INTEGER f = {0};
    LARGE_INTEGER c;
    if (!f.QuadPart) QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&c);
    return (double)c.QuadPart / (double)f.QuadPart;
}

static int pot(int v) { int p = 1; while (p < v) p <<= 1; return p; }

static HFONT make_font(int px) {
    static const wchar_t *faces[] = { L"MS Gothic", L"Yu Gothic UI", L"Meiryo", L"Noto Sans CJK JP", L"MS UI Gothic" };
    HDC dc = CreateCompatibleDC(NULL);
    for (int i = 0; i < (int)(sizeof(faces) / sizeof(faces[0])); i++) {
        HFONT f = CreateFontW(-px, 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET, OUT_TT_PRECIS,
                              CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, FIXED_PITCH | FF_MODERN, faces[i]);
        HGDIOBJ old = SelectObject(dc, f);
        wchar_t got[64] = {0};
        GetTextFaceW(dc, 64, got);
        SelectObject(dc, old);
        if (_wcsicmp(got, faces[i]) == 0) { DeleteDC(dc); return f; }
        DeleteObject(f);
    }
    DeleteDC(dc);
    return CreateFontW(-px, 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET, OUT_TT_PRECIS,
                       CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, FIXED_PITCH | FF_MODERN, L"MS Gothic");
}

static void box_blur(unsigned char *a, int w, int h, int r) {
    unsigned char *tmp = (unsigned char *)malloc((size_t)w * h);
    for (int pass = 0; pass < 3; pass++) {
        for (int y = 0; y < h; y++) {           /* horizontal */
            int acc = 0; unsigned char *row = a + (size_t)y * w, *out = tmp + (size_t)y * w;
            for (int x = -r; x <= r; x++) acc += row[x < 0 ? 0 : (x >= w ? w - 1 : x)];
            for (int x = 0; x < w; x++) {
                out[x] = (unsigned char)(acc / (2 * r + 1));
                int xa = x + r + 1, xs = x - r;
                acc += row[xa >= w ? w - 1 : xa] - row[xs < 0 ? 0 : xs];
            }
        }
        for (int x = 0; x < w; x++) {           /* vertical */
            int acc = 0;
            for (int y = -r; y <= r; y++) acc += tmp[(size_t)(y < 0 ? 0 : (y >= h ? h - 1 : y)) * w + x];
            for (int y = 0; y < h; y++) {
                a[(size_t)y * w + x] = (unsigned char)(acc / (2 * r + 1));
                int ya = y + r + 1, ys = y - r;
                acc += tmp[(size_t)(ya >= h ? h - 1 : ya) * w + x] - tmp[(size_t)(ys < 0 ? 0 : ys) * w + x];
            }
        }
    }
    free(tmp);
}

static GLuint upload_alpha(const unsigned char *a, int w, int h, float gain) {
    unsigned char *rgba = (unsigned char *)malloc((size_t)w * h * 4);
    for (size_t i = 0; i < (size_t)w * h; i++) {
        int v = (int)(a[i] * gain); if (v > 255) v = 255;
        rgba[i * 4 + 0] = rgba[i * 4 + 1] = rgba[i * 4 + 2] = 255;
        rgba[i * 4 + 3] = (unsigned char)v;
    }
    GLuint t;
    glGenTextures(1, &t);
    glBindTexture(GL_TEXTURE_2D, t);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
    free(rgba);
    return t;
}

static void build_atlas(void) {
    int em = (int)(g_cell * 0.95f + 0.5f);
    g_pad = (int)ceilf(g_cell * 0.4f);
    g_tile = g_cell + 2 * g_pad;
    int rowsT = (NG + TILES_PER_ROW - 1) / TILES_PER_ROW;
    g_atlasW = pot(g_tile * TILES_PER_ROW);
    g_atlasH = pot(g_tile * rowsT);

    BITMAPINFO bi = {0};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = g_atlasW;
    bi.bmiHeader.biHeight = -g_atlasH;     /* top-down */
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    void *bits = NULL;
    HDC dc = CreateCompatibleDC(NULL);
    HBITMAP bmp = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, NULL, 0);
    HGDIOBJ ob = SelectObject(dc, bmp);
    HFONT font = make_font(em);
    HGDIOBJ of = SelectObject(dc, font);
    memset(bits, 0, (size_t)g_atlasW * g_atlasH * 4);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, RGB(255, 255, 255));
    TEXTMETRICW tm; GetTextMetricsW(dc, &tm);
    for (int i = 0; i < NG; i++) {
        SIZE sz; GetTextExtentPoint32W(dc, &GLYPHS[i], 1, &sz);
        int tx = (i % TILES_PER_ROW) * g_tile, ty = (i / TILES_PER_ROW) * g_tile;
        TextOutW(dc, tx + (g_tile - sz.cx) / 2, ty + (g_tile - tm.tmHeight) / 2, &GLYPHS[i], 1);
    }
    GdiFlush();
    unsigned char *alpha = (unsigned char *)malloc((size_t)g_atlasW * g_atlasH);
    const unsigned char *px = (const unsigned char *)bits;
    for (size_t i = 0; i < (size_t)g_atlasW * g_atlasH; i++) {
        int m = px[i * 4]; if (px[i * 4 + 1] > m) m = px[i * 4 + 1]; if (px[i * 4 + 2] > m) m = px[i * 4 + 2];
        alpha[i] = (unsigned char)m;
    }
    SelectObject(dc, of); DeleteObject(font);
    SelectObject(dc, ob); DeleteObject(bmp); DeleteDC(dc);

    g_texMain = upload_alpha(alpha, g_atlasW, g_atlasH, 1.0f);
    int r = g_cell / 6; if (r < 2) r = 2;
    box_blur(alpha, g_atlasW, g_atlasH, r);
    g_texGlow = upload_alpha(alpha, g_atlasW, g_atlasH, 2.5f);
    free(alpha);
}

static void new_drop(Drop *d, int initial) {
    int dim = rnd(0, 1) < 0.16f;
    d->y = initial ? rnd(-g_rows * 0.2f, (float)g_rows) : -rnd(0.0f, 1.5f);
    d->speed = (rnd(0, 1) < 0.1f) ? rnd(8.0f, 11.0f) : rnd(13.5f, 15.5f);   /* rangées / s */
    d->level = dim ? rnd(0.18f, 0.36f) : rnd(0.46f, 0.70f);                 /* luminosité du corps */
    d->plateau = rnd(1.6f, 2.9f);                                            /* s avant extinction */
    d->fade = rnd(0.6f, 1.2f);                                               /* durée d'extinction */
}

static void sim_step(float dt) {
    g_sim += dt;
    if (g_sim > g_burstEnd + 0.01 && g_sim > g_burstStart) {               /* salve suivante */
        g_burstStart = g_burstEnd + rnd(4.5f, 7.5f);
        g_burstEnd = g_burstStart + rnd(0.9f, 1.6f);
    }
    float rate = (g_sim >= g_burstStart && g_sim <= g_burstEnd) ? BURST_SPAWN : BASE_SPAWN;
    for (int x = 0; x < g_cols; x++) {
        Column *c = &g_col[x];
        for (int k = c->n - 1; k >= 0; k--) {
            Drop *d = &c->d[k];
            int oldRow = (int)floorf(d->y);
            d->y += d->speed * dt;
            int newRow = (int)floorf(d->y);
            for (int r = oldRow + 1 < 0 ? 0 : oldRow + 1; r <= newRow && r < g_rows; r++) {
                int i = r * g_cols + x;
                g_ch[i] = (unsigned short)pick(); g_t[i] = g_sim;
                g_lv[i] = d->level; g_pl[i] = d->plateau; g_fd[i] = d->fade;
            }
            if (d->y > g_rows + 1) { for (int j = k; j < c->n - 1; j++) c->d[j] = c->d[j + 1]; c->n--; }
        }
        if (c->n < MAX_DROPS && (c->n == 0 || c->d[c->n - 1].y > 8.0f) && rnd(0, 1) < rate * dt) {
            new_drop(&c->d[c->n], 0); c->n++;
        }
    }
    float mut = g_cols * g_rows * dt * MUTATE;
    while (mut > 0) { if (mut >= 1 || rnd(0, 1) < mut) g_ch[xr() % (unsigned)(g_cols * g_rows)] = (unsigned short)pick(); mut -= 1; }
}

static void setup_scene(void) {
    /* Taille liée au plus petit côté de l'écran : mêmes proportions partout, sans étirement */
    int pw = GetSystemMetrics(SM_CXSCREEN), ph = GetSystemMetrics(SM_CYSCREEN);
    int ref = g_preview ? (g_W < g_H ? g_W : g_H) : (pw < ph ? pw : ph);
    g_cell = ref / ROWS_REF; if (g_cell < (g_preview ? 4 : 10)) g_cell = g_preview ? 4 : 10;
    g_colW = (int)(g_cell * COL_RATIO + 0.5f); if (g_colW < 3) g_colW = 3;
    g_cols = (g_W + g_colW - 1) / g_colW;
    g_rows = (g_H + g_cell - 1) / g_cell + 1;
    size_t n = (size_t)g_cols * g_rows;
    g_ch = (unsigned short *)malloc(sizeof(unsigned short) * n);
    g_t = (double *)malloc(sizeof(double) * n);
    g_lv = (float *)calloc(n, sizeof(float));
    g_pl = (float *)calloc(n, sizeof(float));
    g_fd = (float *)malloc(sizeof(float) * n);
    g_col = (Column *)calloc(g_cols, sizeof(Column));
    for (size_t i = 0; i < n; i++) { g_ch[i] = (unsigned short)pick(); g_t[i] = -1e9; g_fd[i] = 1; }
    build_atlas();
    for (int k = 0; k < 300; k++) sim_step(1.0f / 30.0f);   /* préchauffage : 10 s simulées */
}

static void quad(int glyph, float cx, float cy, float alpha, float r, float g, float b) {
    float u0 = (float)((glyph % TILES_PER_ROW) * g_tile) / g_atlasW;
    float v0 = (float)((glyph / TILES_PER_ROW) * g_tile) / g_atlasH;
    float u1 = u0 + (float)g_tile / g_atlasW, v1 = v0 + (float)g_tile / g_atlasH;
    float hw = g_tile * 0.74f * 0.5f, hh = g_tile * 0.5f;    /* glyphe condensé */
    glColor4f(r, g, b, alpha);
    /* miroir horizontal : u inversé */
    glTexCoord2f(u1, v0); glVertex2f(cx - hw, cy - hh);
    glTexCoord2f(u0, v0); glVertex2f(cx + hw, cy - hh);
    glTexCoord2f(u0, v1); glVertex2f(cx + hw, cy + hh);
    glTexCoord2f(u1, v1); glVertex2f(cx - hw, cy + hh);
}

static void step_and_draw(float dt) {
    sim_step(dt);
    glClear(GL_COLOR_BUFFER_BIT);
    for (int pass = 0; pass < 2; pass++) {
        glBindTexture(GL_TEXTURE_2D, pass == 0 ? g_texMain : g_texGlow);
        glBegin(GL_QUADS);
        for (int x = 0; x < g_cols; x++) {
            float cx = x * g_colW + g_colW * 0.5f;
            for (int r = 0; r < g_rows; r++) {
                int i = r * g_cols + x;
                float age = (float)(g_sim - g_t[i]);
                float lv = g_lv[i], b;
                if (age < g_pl[i]) b = lv * (1.0f + 0.5f * expf(-age * 3.0f));   /* plus vif derrière la tête */
                else {
                    float f = (age - g_pl[i]) / g_fd[i];
                    if (f >= 1.0f) continue;
                    b = lv * powf(1.0f - f, 1.4f);
                }
                b *= 0.88f;                      /* calibrage GDI vs vidéo d'origine */
                if (b < 0.035f) continue;
                float wl = lv * 1.8f; if (wl > 1) wl = 1;
                float white = expf(-age * 10.0f) * wl;
                float cy = r * g_cell + g_cell * 0.5f;
                if (pass == 0) {
                    quad(g_ch[i], cx, cy, b > 1 ? 1 : b, 0.30f, 1.0f, 0.376f);
                    if (white > 0.03f) quad(g_ch[i], cx, cy, white, 0.91f, 1.0f, 0.93f);
                } else {
                    if (white > 0.03f) quad(g_ch[i], cx, cy, white * 0.45f, 0.75f, 1.0f, 0.81f);
                    else if (b > 0.3f) quad(g_ch[i], cx, cy, (b - 0.3f) * 0.5f, 0.235f, 1.0f, 0.353f);
                }
            }
        }
        glEnd();
    }
    SwapBuffers(g_hdc);
}

static void init_gl(void) {
    PIXELFORMATDESCRIPTOR pfd = {0};
    pfd.nSize = sizeof(pfd); pfd.nVersion = 1;
    pfd.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
    pfd.iPixelType = PFD_TYPE_RGBA; pfd.cColorBits = 32; pfd.iLayerType = PFD_MAIN_PLANE;
    g_hdc = GetDC(g_hwnd);
    SetPixelFormat(g_hdc, ChoosePixelFormat(g_hdc, &pfd), &pfd);
    g_rc = wglCreateContext(g_hdc);
    wglMakeCurrent(g_hdc, g_rc);
    typedef BOOL(WINAPI * PFNSWAP)(int);
    PFNSWAP swap = (PFNSWAP)wglGetProcAddress("wglSwapIntervalEXT");
    if (swap) swap(1);
    glViewport(0, 0, g_W, g_H);
    glMatrixMode(GL_PROJECTION); glLoadIdentity();
    glOrtho(0, g_W, g_H, 0, -1, 1);
    glMatrixMode(GL_MODELVIEW); glLoadIdentity();
    glClearColor(0, 0, 0, 1);
    glEnable(GL_TEXTURE_2D);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE);   /* additif : halo lumineux */
}

static LRESULT CALLBACK wndproc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (!g_preview) {
        switch (m) {
        case WM_MOUSEMOVE: {
            POINT p; GetCursorPos(&p);
            if (!g_mouseInit) { g_mouse0 = p; g_mouseInit = 1; }
            else if (abs(p.x - g_mouse0.x) > 6 || abs(p.y - g_mouse0.y) > 6) g_quit = 1;
            return 0;
        }
        case WM_KEYDOWN: case WM_SYSKEYDOWN: case WM_LBUTTONDOWN: case WM_RBUTTONDOWN:
        case WM_MBUTTONDOWN: case WM_MOUSEWHEEL:
            g_quit = 1; return 0;
        case WM_ACTIVATEAPP: if (!w) g_quit = 1; break;
        case WM_SETCURSOR: SetCursor(NULL); return TRUE;
        }
    }
    switch (m) {
    case WM_CLOSE: g_quit = 1; return 0;
    case WM_DESTROY: g_quit = 1; return 0;
    case WM_ERASEBKGND: return 1;
    }
    return DefWindowProcW(h, m, w, l);
}

static void set_dpi_aware(void) {
    HMODULE u = GetModuleHandleW(L"user32.dll");
    typedef BOOL(WINAPI * PFNCTX)(HANDLE);
    PFNCTX f = u ? (PFNCTX)GetProcAddress(u, "SetProcessDpiAwarenessContext") : NULL;
    if (f && f((HANDLE)-4)) return;          /* PER_MONITOR_AWARE_V2 */
    SetProcessDPIAware();
}

int WINAPI wWinMain(HINSTANCE hi, HINSTANCE hp, PWSTR cmd, int show) {
    (void)hp; (void)show;
    wchar_t mode = L'c';
    HWND parent = NULL;
    const wchar_t *p = cmd;
    while (*p == L' ' || *p == L'"') p++;
    if (*p == L'/' || *p == L'-') {
        mode = (wchar_t)towlower(p[1]);
        p += 2;
        while (*p == L' ' || *p == L':') p++;
        if (*p) parent = (HWND)(INT_PTR)_wtoi64(p);
    }
    if (mode == L'c') {
        MessageBoxW(NULL, L"Matrix Rain\n\nRendu procédural, net à toute résolution et sur tout format d'écran.\nAucune option à régler.",
                    L"Matrix Rain", MB_OK | MB_ICONINFORMATION);
        return 0;
    }
    if (mode == L'a') return 0;              /* changement de mot de passe : non géré */
    set_dpi_aware();
    g_rng ^= (unsigned int)GetTickCount() * 2654435761u;

    WNDCLASSW wc = {0};
    wc.style = CS_OWNDC;
    wc.lpfnWndProc = wndproc;
    wc.hInstance = hi;
    wc.lpszClassName = L"MatrixRainScr";
    RegisterClassW(&wc);

    if (mode == L'p' && parent) {
        RECT rc; GetClientRect(parent, &rc);
        g_preview = 1; g_W = rc.right; g_H = rc.bottom;
        g_hwnd = CreateWindowExW(0, wc.lpszClassName, L"", WS_CHILD | WS_VISIBLE, 0, 0, g_W, g_H, parent, NULL, hi, NULL);
    } else {
        int vx = GetSystemMetrics(SM_XVIRTUALSCREEN), vy = GetSystemMetrics(SM_YVIRTUALSCREEN);
        g_W = GetSystemMetrics(SM_CXVIRTUALSCREEN); g_H = GetSystemMetrics(SM_CYVIRTUALSCREEN);
        g_hwnd = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW, wc.lpszClassName, L"Matrix Rain", WS_POPUP | WS_VISIBLE,
                                 vx, vy, g_W, g_H, NULL, NULL, hi, NULL);
        ShowCursor(FALSE);
        GetCursorPos(&g_mouse0); g_mouseInit = 1;   /* référence = position au lancement */
        SetForegroundWindow(g_hwnd);
        SetFocus(g_hwnd);
    }
    if (!g_hwnd || g_W <= 0 || g_H <= 0) return 1;
    init_gl();
    setup_scene();

    double prev = now_s(), start = prev;
    MSG msg;
    while (!g_quit) {
        while (PeekMessageW(&msg, NULL, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) g_quit = 1;
            TranslateMessage(&msg); DispatchMessageW(&msg);
        }
        if (g_preview && !IsWindow(parent)) break;
        if (!g_preview && now_s() - start > 1.0) {      /* toute frappe clavier, même sans focus */
            POINT cp; GetCursorPos(&cp);                 /* mouvement de souris, même sans message */
            if (abs(cp.x - g_mouse0.x) > 6 || abs(cp.y - g_mouse0.y) > 6) g_quit = 1;
            for (int vk = 0x01; vk <= 0xFE; vk++)
                if ((GetAsyncKeyState(vk) & 0x8000)) { g_quit = 1; break; }
        }
        if (g_quit) break;
        double t = now_s();
        float dt = (float)(t - prev); if (dt > 0.1f) dt = 0.1f;
        if (dt < 1.0f / 120.0f) { Sleep(1); continue; }   /* plafond si VSync indisponible */
        prev = t;
        step_and_draw(dt);
    }
    wglMakeCurrent(NULL, NULL);
    wglDeleteContext(g_rc);
    ReleaseDC(g_hwnd, g_hdc);
    DestroyWindow(g_hwnd);
    return 0;
}
