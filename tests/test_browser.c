/*
 * Browser compatibility: the real LangSwitch.exe against real Google Chrome
 * and Microsoft Edge processes, with the local editor fixtures in
 * tests/fixtures/editors.html (no network, no account, no automation flags in
 * the browser by default).
 *
 *   test_browser <LangSwitch.exe> <fixtures dir> <evidence dir>
 *
 * The harness drives the desktop the way a user does: it puts the browser
 * window in front, presses CSL's shortcuts, types with SendInput and clicks the
 * island. It reads the result from the fixture page's window title, which the
 * page keeps up to date (text, selection, focus, submits, formatting), so the
 * check is independent of CSL's own accessibility reading. A browser that is
 * not installed, or a desktop that does not allow foreground changes, makes
 * the affected cases NOT RUN, never PASS.
 *
 * The harness never uses UI Automation itself before CSL has acted, so the
 * default runs show what CSL does with a browser as a user starts it. One
 * extra Chrome pass uses --force-renderer-accessibility (a test-only flag; CSL
 * does not need it) for comparison.
 *
 * Results: the compatibility matrix is printed and written to
 * <evidence dir>/browser-compatibility-matrix.md; screenshots (BMP) go to the
 * evidence directory.
 */
#include "ls_win.h"
#include "ls_test.h"

#include <psapi.h>
#include <stdlib.h>

static const wchar_t *g_app, *g_fixdir;
static const char *g_out;
static HKL g_en, g_fa;
static int g_not_run;

#define NOT_RUN(why) do { g_not_run++; SKIP_TEST(why); } while (0)
/* Check accounting: every case has a fixed number of planned checks. A check
 * that cannot be reached because an earlier one failed is counted as
 * blocked (printed with the reason), never silently skipped, so
 * run + blocked is the same on every run of a configuration. */
static int g_blocked;
static void blocked(int n, const char *why) {
    if (n <= 0) return;
    g_blocked += n;
    printf("      blocked: %d check%s not reached (%s failed)\n", n, n == 1 ? "" : "s", why);
}

/* ---------------------------------------------------------------------
 * small helpers (same conventions as test_native.c)
 * --------------------------------------------------------------------- */

static double now_ms(void) {
    static LARGE_INTEGER f;
    LARGE_INTEGER c;
    if (!f.QuadPart) QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&c);
    return (double)c.QuadPart * 1000.0 / (double)f.QuadPart;
}

static void pump(DWORD ms) {
    double end = now_ms() + ms;
    do {
        MSG m;
        while (PeekMessageW(&m, NULL, 0, 0, PM_REMOVE)) { TranslateMessage(&m); DispatchMessageW(&m); }
        Sleep(5);
    } while (now_ms() < end);
}

static void key(WORD vk, bool up) {
    INPUT in;
    memset(&in, 0, sizeof in);
    in.type = INPUT_KEYBOARD;
    in.ki.wVk = vk;
    in.ki.wScan = (WORD)MapVirtualKeyW(vk, MAPVK_VK_TO_VSC);
    if (up) in.ki.dwFlags = KEYEVENTF_KEYUP;
    SendInput(1, &in, sizeof in);
}

static void press(WORD vk) { key(vk, false); key(vk, true); }

static bool make_foreground(HWND w) {
    for (int i = 0; i < 30; i++) {
        if (GetForegroundWindow() == w) return true;
        press(VK_F24);
        if (IsIconic(w)) ShowWindow(w, SW_RESTORE);
        SetForegroundWindow(w);
        pump(60);
    }
    return GetForegroundWindow() == w;
}

static bool wait_layout(DWORD thread, HKL want, double timeout_ms) {
    double t0 = now_ms();
    while (now_ms() - t0 < timeout_ms) {
        if (ls_kb_thread_layout(thread) == want) return true;
        Sleep(2);
    }
    return false;
}

static void send_hotkey(WORD vk) {
    INPUT in[6];
    memset(in, 0, sizeof in);
    WORD keys[3] = { VK_CONTROL, VK_MENU, vk };
    for (int i = 0; i < 3; i++) { in[i].type = INPUT_KEYBOARD; in[i].ki.wVk = keys[i]; }
    for (int i = 0; i < 3; i++) { in[3 + i].type = INPUT_KEYBOARD; in[3 + i].ki.wVk = keys[2 - i]; in[3 + i].ki.dwFlags = KEYEVENTF_KEYUP; }
    SendInput(6, in, sizeof in[0]);
}

/* What a user types: one character at a time (Unicode packets). */
static void type_text(const wchar_t *s) {
    for (; *s; s++) {
        INPUT in[2];
        memset(in, 0, sizeof in);
        in[0].type = in[1].type = INPUT_KEYBOARD;
        in[0].ki.wScan = in[1].ki.wScan = *s;
        in[0].ki.dwFlags = KEYEVENTF_UNICODE;
        in[1].ki.dwFlags = KEYEVENTF_UNICODE | KEYEVENTF_KEYUP;
        SendInput(2, in, sizeof in[0]);
        pump(30);
    }
}

static void click_at(int x, int y) {
    int vx = GetSystemMetrics(SM_XVIRTUALSCREEN), vy = GetSystemMetrics(SM_YVIRTUALSCREEN);
    int vw = GetSystemMetrics(SM_CXVIRTUALSCREEN), vh = GetSystemMetrics(SM_CYVIRTUALSCREEN);
    INPUT in[3];
    memset(in, 0, sizeof in);
    in[0].type = INPUT_MOUSE;
    in[0].mi.dx = (LONG)(((double)(x - vx) + 0.5) * 65535.0 / (double)(vw - 1));
    in[0].mi.dy = (LONG)(((double)(y - vy) + 0.5) * 65535.0 / (double)(vh - 1));
    in[0].mi.dwFlags = MOUSEEVENTF_MOVE | MOUSEEVENTF_ABSOLUTE | MOUSEEVENTF_VIRTUALDESK;
    in[1].type = INPUT_MOUSE; in[1].mi.dwFlags = MOUSEEVENTF_LEFTDOWN;
    in[2].type = INPUT_MOUSE; in[2].mi.dwFlags = MOUSEEVENTF_LEFTUP;
    SendInput(1, &in[0], sizeof in[0]);
    pump(60);
    SendInput(2, &in[1], sizeof in[0]);
}

static void save_screen(const char *name, int x, int y, int w, int h) {
    if (!g_out || w <= 0 || h <= 0) return;
    HDC screen = GetDC(NULL), mem = CreateCompatibleDC(screen);
    BITMAPINFO bi;
    memset(&bi, 0, sizeof bi);
    bi.bmiHeader.biSize = sizeof bi.bmiHeader;
    bi.bmiHeader.biWidth = w; bi.bmiHeader.biHeight = -h;
    bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32; bi.bmiHeader.biCompression = BI_RGB;
    void *bits = NULL;
    HBITMAP dib = CreateDIBSection(mem, &bi, DIB_RGB_COLORS, &bits, NULL, 0);
    if (dib && bits) {
        HGDIOBJ old = SelectObject(mem, dib);
        BitBlt(mem, 0, 0, w, h, screen, x, y, SRCCOPY | CAPTUREBLT);
        GdiFlush();
        char path[MAX_PATH];
        snprintf(path, sizeof path, "%s\\%s.bmp", g_out, name);
        FILE *f = fopen(path, "wb");
        if (f) {
            BITMAPFILEHEADER fh;
            memset(&fh, 0, sizeof fh);
            fh.bfType = 0x4D42;
            fh.bfOffBits = sizeof fh + sizeof bi.bmiHeader;
            fh.bfSize = fh.bfOffBits + (DWORD)(w * h * 4);
            fwrite(&fh, sizeof fh, 1, f);
            fwrite(&bi.bmiHeader, sizeof bi.bmiHeader, 1, f);
            fwrite(bits, 4, (size_t)w * h, f);
            fclose(f);
        }
        SelectObject(mem, old);
    }
    if (dib) DeleteObject(dib);
    DeleteDC(mem);
    ReleaseDC(NULL, screen);
}

/* ---------------------------------------------------------------------
 * the real LangSwitch.exe
 * --------------------------------------------------------------------- */

static PROCESS_INFORMATION g_csl;
static HWND g_ov;
static char g_ini_backup[16384];
static DWORD g_ini_len;
static bool g_ini_had;

static bool ini_read(char *buf, DWORD cap, DWORD *len) {
    wchar_t path[MAX_PATH * 2];
    *len = 0;
    if (!ls_store_path(path, MAX_PATH * 2)) return false;
    HANDLE f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (f == INVALID_HANDLE_VALUE) return false;
    bool ok = ReadFile(f, buf, cap - 1, len, NULL) != 0;
    CloseHandle(f);
    buf[*len] = 0;
    return ok;
}

static bool ini_write_text(const char *text) {
    wchar_t path[MAX_PATH * 2], dir[MAX_PATH * 2];
    if (!ls_store_path(path, MAX_PATH * 2)) return false;
    wcscpy(dir, path);
    *wcsrchr(dir, L'\\') = 0;
    CreateDirectoryW(dir, NULL);
    HANDLE f = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    if (f == INVALID_HANDLE_VALUE) return false;
    DWORD w = 0, n = (DWORD)strlen(text);
    bool ok = WriteFile(f, text, n, &w, NULL) && w == n;
    CloseHandle(f);
    return ok;
}

static HWND find_of(const wchar_t *cls, DWORD pid) {
    HWND w = NULL;
    while ((w = FindWindowExW(NULL, w, cls, NULL)) != NULL) {
        DWORD p = 0;
        GetWindowThreadProcessId(w, &p);
        if (p == pid) return w;
    }
    return NULL;
}

static bool csl_start(void) {
    g_ini_had = ini_read(g_ini_backup, sizeof g_ini_backup, &g_ini_len);
    ls_settings st;
    ls_settings_defaults(&st);
    st.smart_mode = 1;                          /* Suggestions, as the settings window sets it */
    char text[8192];
    ls_settings_to_ini(&st, text, sizeof text);
    ini_write_text(text);
    wchar_t cmd[MAX_PATH * 2];
    swprintf(cmd, MAX_PATH * 2, L"\"%s\"", g_app);
    STARTUPINFOW si = { sizeof si };
    if (!CreateProcessW(g_app, cmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &g_csl)) return false;
    CloseHandle(g_csl.hThread);
    g_csl.hThread = NULL;
    for (int i = 0; i < 500 && !(g_ov && IsWindowVisible(g_ov)); i++) { g_ov = find_of(LS_OVERLAY_CLASS, g_csl.dwProcessId); pump(10); }
    return g_ov != NULL;
}

static void csl_stop(void) {
    if (g_csl.hProcess) {
        HWND tray = find_of(L"LangSwitch.Tray", g_csl.dwProcessId);
        if (tray) PostMessageW(tray, WM_CLOSE, 0, 0);
        if (WaitForSingleObject(g_csl.hProcess, 5000) != WAIT_OBJECT_0) TerminateProcess(g_csl.hProcess, 1);
        CloseHandle(g_csl.hProcess);
        g_csl.hProcess = NULL;
    }
    wchar_t path[MAX_PATH * 2];
    if (ls_store_path(path, MAX_PATH * 2)) {
        if (g_ini_had) ini_write_text(g_ini_backup);
        else DeleteFileW(path);
    }
}

/* The island as Windows hit tests it (its region), in screen coordinates. */
static bool island_box(RECT *screen) {
    RECT wr, box;
    if (!g_ov || !GetWindowRect(g_ov, &wr) || GetWindowRgnBox(g_ov, &box) == ERROR) return false;
    screen->left = wr.left + box.left; screen->right = wr.left + box.right;
    screen->top = wr.top + box.top; screen->bottom = wr.top + box.bottom;
    return true;
}

static bool suggestion_shown(void) {
    RECT b;
    return IsWindowVisible(g_ov) && island_box(&b) && b.bottom - b.top > 60;
}

static double cpu_ms(HANDLE p) {
    FILETIME c, e, k, u;
    if (!GetProcessTimes(p, &c, &e, &k, &u)) return 0;
    return ((double)(((ULONGLONG)k.dwHighDateTime << 32) | k.dwLowDateTime) + (double)(((ULONGLONG)u.dwHighDateTime << 32) | u.dwLowDateTime)) / 10000.0;
}

/* ---------------------------------------------------------------------
 * browsers
 * --------------------------------------------------------------------- */

typedef struct browser {
    const char *name;          /* "Chrome", "Edge" */
    const wchar_t *exe_name;   /* App Paths key */
    wchar_t exe[MAX_PATH];
    bool forced;               /* --force-renderer-accessibility (test-only) */
    wchar_t profile[MAX_PATH];
    PROCESS_INFORMATION pi;    /* the first (browser) process */
    bool found;
    bool electron;             /* an Electron app window: exe <fixtures>/electron_main.js <url> */
    bool gecko;                /* Firefox: -profile/-new-window instead of Chromium's flags */
    bool app;                  /* a desktop fixture program (Qt, WinForms, WPF): exe runs args + fixture arguments */
    wchar_t args[2 * MAX_PATH];
    const char *why_missing;   /* when not found */
} browser;

static bool app_path(const wchar_t *name, wchar_t *out) {
    wchar_t key[256];
    swprintf(key, 256, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\App Paths\\%s", name);
    DWORD cb = MAX_PATH * sizeof(wchar_t);
    if (RegGetValueW(HKEY_LOCAL_MACHINE, key, NULL, RRF_RT_REG_SZ, NULL, out, &cb) == ERROR_SUCCESS &&
        GetFileAttributesW(out) != INVALID_FILE_ATTRIBUTES)
        return true;
    cb = MAX_PATH * sizeof(wchar_t);
    if (RegGetValueW(HKEY_CURRENT_USER, key, NULL, RRF_RT_REG_SZ, NULL, out, &cb) == ERROR_SUCCESS &&
        GetFileAttributesW(out) != INVALID_FILE_ATTRIBUTES)
        return true;
    static const wchar_t *const fallback[] = {
        L"C:\\Program Files\\Google\\Chrome\\Application\\chrome.exe",
        L"C:\\Program Files (x86)\\Google\\Chrome\\Application\\chrome.exe",
        L"C:\\Program Files (x86)\\Microsoft\\Edge\\Application\\msedge.exe",
        L"C:\\Program Files\\Microsoft\\Edge\\Application\\msedge.exe", NULL };
    for (int i = 0; fallback[i]; i++)
        if (wcsstr(fallback[i], name) && GetFileAttributesW(fallback[i]) != INVALID_FILE_ATTRIBUTES) { wcscpy(out, fallback[i]); return true; }
    return false;
}

static void url_escape(const wchar_t *in, wchar_t *out, int cap) {
    int o = 0;
    char u8[1024];
    int n = WideCharToMultiByte(CP_UTF8, 0, in, -1, u8, (int)sizeof u8, NULL, NULL);
    for (int i = 0; i < n - 1 && o < cap - 4; i++) {
        unsigned char c = (unsigned char)u8[i];
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.')
            out[o++] = (wchar_t)c;
        else o += swprintf(out + o, (size_t)(cap - o), L"%%%02X", c);
    }
    out[o] = 0;
}

static int g_tag;

/* desktop fixture processes, ended at the end of each pass */
static HANDLE g_apps[512];
static int g_app_count;
static void app_track(HANDLE p) { if (g_app_count < 512) g_apps[g_app_count++] = p; else CloseHandle(p); }
static void app_end_all(void) {
    for (int i = 0; i < g_app_count; i++) {
        if (WaitForSingleObject(g_apps[i], 2000) != WAIT_OBJECT_0) TerminateProcess(g_apps[i], 0);
        CloseHandle(g_apps[i]);
    }
    g_app_count = 0;
}

/* Opens the fixture in an app window of the browser; returns its window. */
static HWND open_fixture(browser *b, const char *kind, const wchar_t *text, int s, int e, int *tag_out) {
    int tag = ++g_tag;
    *tag_out = tag;
    static wchar_t v[1024], url[4096], cmd[8192];
    wchar_t k[64];
    url_escape(text, v, 1024);
    MultiByteToWideChar(CP_UTF8, 0, kind, -1, k, 64);
    if (b->app) {
        /* the text starts with "_" so that an empty text survives the command line */
        swprintf(cmd, 8192, L"\"%s\" %s %s %d _%s %d %d", b->exe, b->args, k, tag, v, s, e);
        STARTUPINFOW si = { sizeof si };
        PROCESS_INFORMATION pi;
        if (!CreateProcessW(b->exe, cmd, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi)) return NULL;
        CloseHandle(pi.hThread);
        app_track(pi.hProcess);
        AllowSetForegroundWindow(pi.dwProcessId);
        wchar_t prefix[64];
        swprintf(prefix, 64, L"CSLFX|%d|", tag);
        double t0 = now_ms();
        while (now_ms() - t0 < 30000) {
            HWND w = NULL;
            while ((w = FindWindowExW(NULL, w, NULL, NULL)) != NULL) {
                wchar_t t[64];
                if (GetWindowTextW(w, t, 64) > 0 && !wcsncmp(t, prefix, wcslen(prefix)) && IsWindowVisible(w)) return w;
            }
            if (WaitForSingleObject(pi.hProcess, 0) == WAIT_OBJECT_0) {
                DWORD code = 0;
                GetExitCodeProcess(pi.hProcess, &code);
                printf("    %-9s %-10s the fixture program exited before its window appeared (exit %lu)\n", b->name, kind, (unsigned long)code);
                return NULL;
            }
            pump(50);
        }
        return NULL;
    }
    wchar_t path[MAX_PATH];
    swprintf(path, MAX_PATH, L"%s\\editors.html", g_fixdir);
    for (wchar_t *p = path; *p; p++) if (*p == L'\\') *p = L'/';
    if (s >= 0) swprintf(url, 4096, L"file:///%s?k=%s&t=%d&v=%s&s=%d&e=%d", path, k, tag, v, s, e);
    else swprintf(url, 4096, L"file:///%s?k=%s&t=%d&v=%s", path, k, tag, v);
    if (b->electron)
        swprintf(cmd, 8192, L"\"%s\" \"%s\\electron_main.js\" --user-data-dir=\"%s\" \"%s\"", b->exe, g_fixdir, b->profile, url);
    else if (b->gecko)
        swprintf(cmd, 8192, L"\"%s\" -profile \"%s\" -new-window \"%s\"", b->exe, b->profile, url);
    else swprintf(cmd, 8192,
             L"\"%s\" --user-data-dir=\"%s\" --no-first-run --no-default-browser-check --disable-sync --disable-extensions "
             L"--disable-background-networking --disable-component-update --disable-default-apps --disable-features=Translate,"
             L"OptimizationHints,MediaRouter,AutofillServerCommunication,msEdgeShopping,EdgeCollections --password-store=basic "
             L"--lang=en-US --window-position=40,120 --window-size=1000,560 %s--app=\"%s\"",
             b->exe, b->profile, b->forced ? L"--force-renderer-accessibility " : L"", url);
    STARTUPINFOW si = { sizeof si };
    PROCESS_INFORMATION pi;
    if (!CreateProcessW(b->exe, cmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi)) return NULL;
    CloseHandle(pi.hThread);
    if (b->electron) app_track(pi.hProcess);   /* one Electron process per window */
    else if (!b->pi.hProcess) b->pi = pi;       /* the browser process stays for later windows */
    else CloseHandle(pi.hProcess);
    AllowSetForegroundWindow(ASFW_ANY);
    wchar_t prefix[64];
    swprintf(prefix, 64, L"CSLFX|%d|", tag);
    double t0 = now_ms();
    while (now_ms() - t0 < 30000) {
        HWND w = NULL;
        while ((w = FindWindowExW(NULL, w, NULL, NULL)) != NULL) {
            wchar_t t[64];
            if (GetWindowTextW(w, t, 64) > 0 && !wcsncmp(t, prefix, wcslen(prefix)) && IsWindowVisible(w)) return w;
        }
        pump(50);
    }
    return NULL;
}

static void close_fixture(HWND w) {
    if (w && IsWindow(w)) PostMessageW(w, WM_CLOSE, 0, 0);
    pump(250);
}

static void browser_quit(browser *b) {
    if (b->app) { app_end_all(); return; }
    if (!b->pi.hProcess) return;
    /* close every remaining window of the profile, then the process */
    if (WaitForSingleObject(b->pi.hProcess, 3000) != WAIT_OBJECT_0) TerminateProcess(b->pi.hProcess, 0);
    CloseHandle(b->pi.hProcess);
    memset(&b->pi, 0, sizeof b->pi);
}

/* The fixture's report. */
typedef struct fx_state {
    bool ok;
    int f, sub, in, s, e;
    wchar_t fmt[32], v2[512], v[1024];
} fx_state;

static bool fx_read(HWND w, fx_state *st) {
    memset(st, 0, sizeof *st);
    static wchar_t t[2048];
    if (!IsWindow(w) || GetWindowTextW(w, t, 2048) <= 0) return false;
    {   /* Firefox appends its name to the page title */
        static const wchar_t *const tails[] = { L" \u2014 Mozilla Firefox", L" - Mozilla Firefox", NULL };
        size_t n = wcslen(t);
        for (int i = 0; tails[i]; i++) {
            size_t m = wcslen(tails[i]);
            if (n > m && !wcscmp(t + n - m, tails[i])) { t[n - m] = 0; break; }
        }
    }
    wchar_t *p;
    if (!(p = wcsstr(t, L"|f="))) return false;
    st->f = _wtoi(p + 3);
    if ((p = wcsstr(t, L"|sub="))) st->sub = _wtoi(p + 5);
    if ((p = wcsstr(t, L"|in="))) st->in = _wtoi(p + 4);
    if ((p = wcsstr(t, L"|s="))) { st->s = _wtoi(p + 3); wchar_t *c = wcschr(p + 3, L','); st->e = c ? _wtoi(c + 1) : -1; }
    if ((p = wcsstr(t, L"|fmt="))) { wchar_t *q = wcschr(p + 5, L'|'); size_t n = q ? (size_t)(q - p - 5) : 0; if (n > 31) n = 31; wcsncpy(st->fmt, p + 5, n); st->fmt[n] = 0; }
    if ((p = wcsstr(t, L"|v2="))) { wchar_t *q = wcsstr(p + 4, L"|v="); size_t n = q ? (size_t)(q - p - 4) : 0; if (n > 511) n = 511; wcsncpy(st->v2, p + 4, n); st->v2[n] = 0; }
    if ((p = wcsstr(t, L"|v="))) { wcsncpy(st->v, p + 3, 1023); st->v[1023] = 0; }
    st->ok = true;
    return true;
}

/* The page's encoding of a text: spaces as U+2423, line breaks as U+23CE. */
static void enc(const wchar_t *in, wchar_t *out) {
    for (; *in; in++) *out++ = *in == L' ' || *in == 0x00A0 ? 0x2423 : *in == L'\n' ? 0x23CE : *in;
    *out = 0;
}

static bool wait_value(HWND w, const wchar_t *plain, double timeout, double *ms, fx_state *st) {
    wchar_t want[1024];
    enc(plain, want);
    double t0 = now_ms();
    for (;;) {
        if (fx_read(w, st) && !wcscmp(st->v, want)) { if (ms) *ms = now_ms() - t0; return true; }
        if (now_ms() - t0 > timeout) return false;
        pump(10);
    }
}

static void show(const char *what, const fx_state *st) {
    char v[2048], v2[600];
    WideCharToMultiByte(CP_UTF8, 0, st->v, -1, v, (int)sizeof v, NULL, NULL);
    WideCharToMultiByte(CP_UTF8, 0, st->v2, -1, v2, (int)sizeof v2, NULL, NULL);
    printf("      %s: f=%d sub=%d in=%d s=%d,%d fmt=%ls v2=[%s] v=[%s]\n", what, st->f, st->sub, st->in, st->s, st->e, st->fmt, v2, v);
}

/* What CSL's own adapter sees (diagnostics after a failure only: asking the
 * browser through UI Automation from the harness would change the default
 * behaviour being measured). */
static LRESULT csl_diag(int which) {
    HWND tray = find_of(L"LangSwitch.Tray", g_csl.dwProcessId);
    DWORD_PTR r = (DWORD_PTR)-1;
    if (!tray || !SendMessageTimeoutW(tray, LS_WM_DIAG, (WPARAM)which, 0, SMTO_ABORTIFHUNG, 1000, &r)) return -1;
    return (LRESULT)r;
}

static void diagnose(void) {
    printf("      CSL: uia fail %d (detail %d), replace %d, undo %d, manual %d, uia calls %d, timeouts %d, max %d ms\n",
           (int)csl_diag(0), (int)csl_diag(1), (int)csl_diag(2), (int)csl_diag(3), (int)csl_diag(4), (int)csl_diag(5),
           (int)csl_diag(6), (int)csl_diag(7));
    printf("      CSL: manual probe exit %d, selection letters %d, late carets %d, text model %d\n", (int)csl_diag(8), (int)csl_diag(9), (int)csl_diag(10), (int)csl_diag(12));
    printf("      CSL: replace fail %d (detail %d), probe retries %d\n", (int)csl_diag(13), (int)csl_diag(14), (int)csl_diag(15));
    ls_editor e;
    if (!ls_editor_probe(&e)) { printf("      probe: no foreground control\n"); return; }
    printf("      probe: class %ls kind %d tier %d type '%s' uia type %d editable %d readonly %d password %d restricted %d code %d rid %d\n",
           e.cls, (int)e.kind, (int)e.tier, e.type_name ? e.type_name : "-", e.uia_type, (int)e.editable, (int)e.readonly,
           (int)e.password, (int)e.restricted, (int)e.code_context, e.rid_len);
    if (e.kind == LS_EDITOR_UIA && e.editable) {
        static ls_selection sel;
        bool ok = ls_editor_get_selection(&e, &sel);
        printf("      probe: selection %s %d..%d len %d\n", ok ? "read" : "not read", sel.start, sel.end, sel.len);
        static ls_caret_context cc;
        ok = ls_editor_caret_context(&e, &cc);
        printf("      probe: caret context %s caret %d len %d after-space %d\n", ok ? "read" : "not read", cc.caret, cc.len, (int)cc.after_caret_is_space);
    }
    ls_uia_stats us;
    ls_uia_get_stats(&us);
    printf("      probe: harness UIA calls %ld, timeouts %ld, failures %ld, max %.1f ms\n", us.calls, us.timeouts, us.failures, us.max_ms);
}

/* How the provider maps its character positions onto the fixture's test
 * text: each single-character range [i, i+1) as UTF-16 code units, and the
 * range [0, n). Diagnostics after a failure only; fixture data, never user text. */
static void unit_map(int n) {
    ls_editor e;
    if (!ls_editor_probe(&e) || e.kind != LS_EDITOR_UIA) { printf("      units: no accessible editor\n"); return; }
    static wchar_t buf[256];
    printf("      units:");
    for (int i = 0; i < n && i < 40; i++) {
        int len = 0;
        if (!ls_editor_read_range(&e, i, i + 1, buf, 256, &len)) { printf(" %d:-", i); continue; }
        printf(" %d:", i);
        for (int k = 0; k < len && k < 4; k++) printf("%s%04X", k ? "+" : "", (unsigned)buf[k]);
    }
    printf("\n");
    int len = 0;
    if (ls_editor_read_range(&e, 0, n, buf, 256, &len)) {
        printf("      range 0..%d: %d units:", n, len);
        for (int k = 0; k < len && k < 60; k++) printf(" %04X", (unsigned)buf[k]);
        printf("\n");
    } else printf("      range 0..%d: not read\n", n);
}

/* ---------------------------------------------------------------------
 * the matrix
 * --------------------------------------------------------------------- */

enum { CAP_DETECT, CAP_SWITCH, CAP_MANUAL, CAP_MANUAL_FA_EN, CAP_MULTILINE, CAP_REPLACE, CAP_SURROUND, CAP_FORMAT, CAP_CARET, CAP_UNDO, CAP_LAYOUT,
       CAP_FOCUS, CAP_NO_SUBMIT, CAP_SMART, CAP_AGGREGATED, CAP_ACCEPT, CAP_SECURE, CAP_STALE, CAP_AUTO, CAP_COUNT };
static const char *const CAP_NAMES[CAP_COUNT] = {
    "Layout detection", "Ordinary layout switching", "Manual EN->FA", "Manual FA->EN", "Multi-line", "Exact-range replacement", "Surroundings kept", "Formatting kept",
    "Caret continuation", "Undo", "Layout switched", "Focus kept", "No submit", "Smart observation", "Aggregated suggestion",
    "Suggestion accepted", "Secure refusal", "Stale/race refusal", "Automatic eligibility" };
enum { R_NONE = 0, R_PASS, R_FAIL, R_NOTRUN, R_UNSUP };
static const char *const R_NAMES[] = { "-", "PASS", "FAIL", "NOT RUN", "UNSUPPORTED" };

#define MAX_ROWS 64
typedef struct row { char browser[48]; char kind[24]; int r[CAP_COUNT]; char note[160]; } row;
static row g_rows[MAX_ROWS];
static int g_row_count;

static row *row_of(const char *browser, const char *kind) {
    for (int i = 0; i < g_row_count; i++) if (!strcmp(g_rows[i].browser, browser) && !strcmp(g_rows[i].kind, kind)) return &g_rows[i];
    if (g_row_count >= MAX_ROWS) return &g_rows[MAX_ROWS - 1];
    row *r = &g_rows[g_row_count++];
    memset(r, 0, sizeof *r);
    snprintf(r->browser, sizeof r->browser, "%s", browser);
    snprintf(r->kind, sizeof r->kind, "%s", kind);
    r->r[CAP_AUTO] = R_UNSUP;                    /* Automatic stays locked (Phase 07 gate) */
    return r;
}

static void mark(row *r, int cap, bool ok) {
    int v = ok ? R_PASS : R_FAIL;
    if (r->r[cap] == R_FAIL) return;            /* a failure is never overwritten */
    r->r[cap] = v;
}

static const char *bname(const browser *b) {
    static char n[48];
    snprintf(n, sizeof n, "%s%s", b->name, b->forced ? " (forced a11y)" : "");
    return n;
}

/* ---------------------------------------------------------------------
 * cases
 * --------------------------------------------------------------------- */

static const wchar_t *const FA_SALAM_MAN = L"\u0633\u0644\u0627\u0645 \u0645\u0646";   /* سلام من */
static const wchar_t *const FA_PHRASE =
    L"\u0633\u0644\u0627\u0645 \u0645\u0646 \u062F\u0627\u0631\u0645 \u0641\u0627\u0631\u0633\u06CC \u0645\u06CC\u200C\u0646\u0648\u06CC\u0633\u0645 ";

typedef struct timing { double manual_ms[64]; int manual_n; double apply_ms[64]; int apply_n; } timing;
static timing g_time;

static DWORD browser_thread(HWND w) { return GetWindowThreadProcessId(w, NULL); }

/* The fixture is ready when its window is in front with the English layout
 * and the page or program itself reports its editor focused with the
 * requested selection (a precondition the harness waits for, never a CSL
 * result). Firefox may open a new window with the focus in its own toolbar:
 * the harness then clicks into the page once, as a user would, and presses
 * the page's F7 hook to restore the editor's focus and selection. */
static bool fx_settled(HWND w, int s, int e, double timeout) {
    fx_state st;
    double t0 = now_ms();
    for (;;) {
        if (fx_read(w, &st) && st.f == 1 && (s < 0 || (st.s == s && st.e == e) || (st.s == -1 && st.e == -1))) return true;   /* -1,-1: not exposed */
        if (now_ms() - t0 > timeout) return false;
        pump(20);
    }
}
static bool ready(browser *b, HWND w, const char *kind, int s, int e) {
    if (!w) return false;
    if (!make_foreground(w)) return false;
    pump(300);
    ls_kb_request(w, g_en);
    wait_layout(browser_thread(w), g_en, 1500);
    if (b->gecko) {
        /* Firefox does not announce a focus a page gives its editor by script
         * in a new window to UI Automation (the page document stays the focused
         * element there, and a click on the already focused editor changes
         * nothing): the harness clicks the empty page, then the editor, as a
         * user moving into the field does; the page's F7 hook then restores the
         * initial selection. */
        RECT wr;
        GetWindowRect(w, &wr);
        fx_settled(w, -1, -1, 3000);
        click_at((wr.left + wr.right) / 2, wr.bottom - 40);   /* the empty page: the editor loses the focus */
        pump(250);
        click_at(wr.left + 200, wr.top + 150);                 /* the editor gets it back: a real focus change */
        pump(250);
        press(VK_F7);
    }
    bool ok = fx_settled(w, s, e, 3000);
    if (!ok && b->gecko && GetForegroundWindow() == w) {
        /* a click on the empty page below the editor puts the focus into the
         * page, then F7 has the page focus its editor with the initial selection */
        RECT wr;
        GetWindowRect(w, &wr);
        printf("    %-9s %-10s page not focused in the new window: click into the page, then F7\n", bname(b), kind);
        click_at((wr.left + wr.right) / 2, wr.bottom - 40);
        pump(300);
        press(VK_F7);
        ok = fx_settled(w, s, e, 3000);
    }
    if (!ok) {
        fx_state st;
        fx_read(w, &st);
        wchar_t cls[64] = L"", title[96] = L"";
        HWND fg = GetForegroundWindow();
        if (fg) { GetClassNameW(fg, cls, 64); GetWindowTextW(fg, title, 96); }
        static int shots_left = 2;                  /* evidence: what the window shows */
        if (shots_left > 0) {
            shots_left--;
            RECT wr;
            GetWindowRect(w, &wr);
            char name[64];
            snprintf(name, sizeof name, "not-ready-%s-%s-%d", b->name, kind, 2 - shots_left);
            save_screen(name, wr.left, wr.top, wr.right - wr.left, wr.bottom - wr.top);
        }
        printf("    %-9s %-10s fixture not ready: editor focused %d, selection %d,%d (wanted %d,%d); foreground %s [%ls] '%.40ls'\n",
               bname(b), kind, st.f, st.s, st.e, s, e, fg == w ? "is the fixture" : "is ANOTHER window", cls, title);
    }
    return ok;
}

/* Opens the fixture and brings it to the foreground; one retry with a new
 * window when the first never became ready (a desktop hiccup, not a CSL
 * result). NULL when neither did: the case then fails (it is never reported
 * as not run while its browser or toolkit is installed). */
static HWND open_ready(browser *b, const char *kind, const wchar_t *text, int s, int e, int *tag) {
    for (int attempt = 0; attempt < 2; attempt++) {
        HWND w = open_fixture(b, kind, text, s, e, tag);
        if (ready(b, w, kind, s, e)) return w;
        printf("    %-9s %-10s fixture window did not become ready (attempt %d)\n", bname(b), kind, attempt + 1);
        close_fixture(w);
        pump(500);
    }
    return NULL;
}
#define NOT_READY(planned, cap) do { CHECK(!"fixture window became ready"); \
    blocked((planned) - 1, "fixture window"); r->r[cap] = R_FAIL; return; } while (0)

/* Manual correction of a selection inside larger text, then typing, then Undo. */
static void manual_case(browser *b, const char *kind, bool shots) {
    row *r = row_of(bname(b), kind);
    int tag;
    const wchar_t *text = L"hello sghl lk world";
    HWND w = open_ready(b, kind, text, 6, 13, &tag);
    if (!w) NOT_READY((strstr(kind, "nested") ? 10 : 9), CAP_MANUAL);
    fx_state st;
    fx_read(w, &st);
    bool nested = strstr(kind, "nested") != NULL;
    const wchar_t *pre = nested ? L"Bold " : L"", *post = nested ? L" italic link" : L"";
    wchar_t want[512], typed[512], undone[512];
    swprintf(want, 512, L"%shello %s world%s", pre, FA_SALAM_MAN, post);
    swprintf(typed, 512, L"%shello %sX world%s", pre, FA_SALAM_MAN, post);
    swprintf(undone, 512, L"%shello sghl lkX world%s", pre, post);
    double ms = 0;
    send_hotkey(VK_SPACE);
    bool fixed = wait_value(w, want, 4000, &ms, &st);
    printf("    %-9s %-10s manual: %s (%.0f ms)\n", bname(b), kind, fixed ? "corrected" : "NOT corrected", ms);
    CHECK(fixed);
    if (!fixed) { show("state", &st); diagnose(); }
    else if (g_time.manual_n < 64) g_time.manual_ms[g_time.manual_n++] = ms;
    mark(r, CAP_MANUAL, fixed);
    mark(r, CAP_REPLACE, fixed);
    mark(r, CAP_SURROUND, fixed);
    if (nested) { bool f = fixed && !wcscmp(st.fmt, L"b1i1a1"); CHECK(f); mark(r, CAP_FORMAT, f); }
    pump(150);
    fx_read(w, &st);
    int caret = 6 + (int)wcslen(FA_SALAM_MAN);
    bool caret_ok = fixed && st.s == caret && st.e == caret;
    if (fixed && !caret_ok) show("caret", &st);
    bool layout = fixed && wait_layout(browser_thread(w), g_fa, 1500);
    if (fixed) { CHECK(caret_ok); CHECK(layout); }
    else blocked(2, "manual correction");
    mark(r, CAP_LAYOUT, layout);
    bool focus = GetForegroundWindow() == w && st.f == 1;
    CHECK(focus);
    mark(r, CAP_FOCUS, focus);
    CHECK(st.sub == 0);
    mark(r, CAP_NO_SUBMIT, st.sub == 0);
    if (shots && fixed) {
        RECT wr;
        GetWindowRect(w, &wr);
        save_screen("browser-chrome-manual-input", wr.left, 0, wr.right - wr.left, wr.bottom);
    }
    if (fixed) {
        /* the next keystroke continues after the correction */
        type_text(L"X");
        bool cont = wait_value(w, typed, 2000, NULL, &st);
        if (!cont) show("continuation", &st);
        CHECK(cont);
        mark(r, CAP_CARET, caret_ok && cont);
        if (shots && cont) {
            RECT wr;
            GetWindowRect(w, &wr);
            save_screen("browser-chrome-caret-continuation", wr.left, 0, wr.right - wr.left, wr.bottom);
        }
        /* Instant Undo restores the corrected span, keeps what was typed after it */
        pump(400);
        send_hotkey(VK_BACK);
        bool undo = wait_value(w, undone, 3000, NULL, &st);
        if (!undo) { show("undo", &st); diagnose(); }
        CHECK(undo);
        bool back = undo && wait_layout(browser_thread(w), g_en, 1500);   /* the layout from before the correction */
        if (undo) CHECK(back); else blocked(1, "undo");
        mark(r, CAP_UNDO, undo && back);
        CHECK(st.sub == 0 && GetForegroundWindow() == w);
    } else blocked(4, "manual correction");
    pump(300);
    close_fixture(w);
}

/* Persian-layout text into English, next to Persian text and an English term. */
static void manual_fa_en_case(browser *b, const char *kind, bool shots) {
    row *r = row_of(bname(b), kind);
    int tag;
    const wchar_t *text = L"\u0633\u0644\u0627\u0645 API \u0627\u062B\u0645\u0645\u062E \u0635\u062E\u0642\u0645\u06CC";
    HWND w = open_ready(b, kind, text, 9, 20, &tag);
    if (!w) NOT_READY(3, CAP_MANUAL_FA_EN);
    ls_kb_request(w, g_fa);
    wait_layout(browser_thread(w), g_fa, 1500);
    fx_state st;
    send_hotkey(VK_SPACE);
    /* the selection ends the line: the trailing-space policy adds one space (as in every editor) */
    bool fixed = wait_value(w, L"\u0633\u0644\u0627\u0645 API hello world ", 4000, NULL, &st);
    printf("    %-9s %-10s manual FA->EN (mixed): %s\n", bname(b), kind, fixed ? "corrected" : "NOT corrected");
    if (!fixed) { show("state", &st); diagnose(); }
    CHECK(fixed);
    bool layout = fixed && wait_layout(browser_thread(w), g_en, 1500);
    if (fixed) CHECK(layout); else blocked(1, "FA->EN correction");
    mark(r, CAP_MANUAL_FA_EN, fixed && layout && st.sub == 0);
    if (fixed) {
        /* typing continues after the space, in English */
        pump(150);
        type_text(L"X");
        bool cont = wait_value(w, L"\u0633\u0644\u0627\u0645 API hello world X", 2000, NULL, &st);
        if (!cont) show("continuation", &st);
        CHECK(cont);
        mark(r, CAP_CARET, cont);
    } else blocked(1, "FA->EN correction");
    if (shots && fixed) {
        pump(250);
        RECT wr;
        GetWindowRect(w, &wr);
        save_screen("browser-chrome-mixed-fa-en", wr.left, 0, wr.right - wr.left, wr.bottom);
    }
    close_fixture(w);
}

/* Foreground changes while a case runs (diagnostics after a failure). */
static wchar_t g_fg_log[8][96];
static int g_fg_n;
static void CALLBACK fg_event(HWINEVENTHOOK h, DWORD ev, HWND w, LONG obj, LONG child, DWORD th, DWORD t) {
    (void)h; (void)ev; (void)obj; (void)child; (void)th; (void)t;
    if (g_fg_n >= 8 || !w) return;
    wchar_t cls[48] = L"", title[40] = L"";
    GetClassNameW(w, cls, 48);
    GetWindowTextW(w, title, 40);
    DWORD pid = 0;
    GetWindowThreadProcessId(w, &pid);
    swprintf(g_fg_log[g_fg_n++], 96, L"[%ls] pid %lu '%.24ls'", cls, (unsigned long)pid, title);
}

/* A selection across line breaks: each line corrected, the breaks untouched, Enter never pressed. */
static void multiline_case(browser *b, const char *kind) {
    row *r = row_of(bname(b), kind);
    int tag;
    HWND w = open_ready(b, kind, L"keep\nsghl lk\nnhvl thvsd\nend", 5, 23, &tag);
    if (!w) NOT_READY(2, CAP_MULTILINE);
    fx_state st;
    g_fg_n = 0;
    HWINEVENTHOOK hook = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, NULL, fg_event, 0, 0, WINEVENT_OUTOFCONTEXT);
    send_hotkey(VK_SPACE);
    bool fixed = wait_value(w, L"keep\n\u0633\u0644\u0627\u0645 \u0645\u0646\n\u062F\u0627\u0631\u0645 \u0641\u0627\u0631\u0633\u06CC\nend", 5000, NULL, &st);
    printf("    %-9s %-10s manual multi-line: %s\n", bname(b), kind, fixed ? "corrected" : "NOT corrected");
    if (!fixed) {
        show("state", &st);
        GUITHREADINFO gi;
        memset(&gi, 0, sizeof gi);
        gi.cbSize = sizeof gi;
        wchar_t fc[64] = L"";
        if (GetGUIThreadInfo(browser_thread(w), &gi) && gi.hwndFocus) GetClassNameW(gi.hwndFocus, fc, 64);
        printf("      windows: foreground is the fixture %d, focused child window [%ls] %s\n", GetForegroundWindow() == w, fc,
               gi.hwndFocus == w ? "(the top window)" : "");
        for (int i = 0; i < g_fg_n; i++) printf("      foreground became: %ls\n", g_fg_log[i]);
        diagnose();
    }
    if (hook) UnhookWinEvent(hook);
    CHECK(fixed);
    CHECK(st.sub == 0);
    mark(r, CAP_MULTILINE, fixed && st.sub == 0);
    close_fixture(w);
}

/* Smart Suggestions: type a wrong-layout phrase; one aggregated suggestion; Apply; keep typing. */
static void smart_case(browser *b, const char *kind, const char *shot_pending, const char *shot_after) {
    row *r = row_of(bname(b), kind);
    int tag;
    HWND w = open_ready(b, kind, L"", -1, -1, &tag);
    if (!w) NOT_READY(9, CAP_SMART);
    pump(500);
    fx_state st;
    const wchar_t *typed = L"sghl lk nhvl thvsd ld k,dsl ";
    type_text(typed);
    bool shown = false;
    double t0 = now_ms();
    while (now_ms() - t0 < 3500 && !(shown = suggestion_shown())) pump(20);
    fx_read(w, &st);
    wchar_t typed_enc[256];
    enc(typed, typed_enc);
    bool untouched = !wcscmp(st.v, typed_enc);
    printf("    %-9s %-10s smart: suggestion %s, text %s\n", bname(b), kind, shown ? "shown" : "NOT shown", untouched ? "untouched" : "CHANGED");
    CHECK(untouched);
    CHECK(shown);
    mark(r, CAP_SMART, shown && untouched);
    if (!shown) { show("state", &st); diagnose(); blocked(7, "suggestion shown"); close_fixture(w); return; }
    pump(300);
    RECT box, wr;
    GetWindowRect(w, &wr);
    if (shot_pending) save_screen(shot_pending, wr.left, 0, wr.right - wr.left, wr.bottom);
    island_box(&box);
    double c0 = now_ms();
    click_at(box.right - 34, box.bottom - 26);                 /* Apply */
    double ms = 0;
    bool applied = wait_value(w, FA_PHRASE, 4000, &ms, &st);
    printf("    %-9s %-10s smart: %s (%.0f ms after the click)\n", bname(b), kind, applied ? "applied" : "NOT applied", now_ms() - c0);
    if (!applied) { show("state", &st); diagnose(); }
    else if (g_time.apply_n < 64) g_time.apply_ms[g_time.apply_n++] = now_ms() - c0;
    CHECK(applied);
    mark(r, CAP_AGGREGATED, applied);
    mark(r, CAP_ACCEPT, applied);
    bool focus = GetForegroundWindow() == w && st.f == 1 && st.sub == 0;
    CHECK(focus);
    mark(r, CAP_FOCUS, focus);
    mark(r, CAP_NO_SUBMIT, st.sub == 0);
    if (applied) {
        bool layout = wait_layout(browser_thread(w), g_fa, 1500);
        CHECK(layout);
        mark(r, CAP_LAYOUT, layout);
        if (!layout) { fx_read(w, &st); show("after apply", &st); diagnose(); if (!strcmp(kind, "input") || !strcmp(kind, "pm")) unit_map(28); }
        pump(200);
        type_text(L"X");
        wchar_t cont[256];
        swprintf(cont, 256, L"%sX", FA_PHRASE);
        bool ok = wait_value(w, cont, 2000, NULL, &st);
        if (!ok) show("continuation", &st);
        CHECK(ok);
        mark(r, CAP_CARET, ok);
        if (shot_after) { pump(150); save_screen(shot_after, wr.left, 0, wr.right - wr.left, wr.bottom); }
        if (ok) {
            /* Instant Undo: the phrase as typed comes back, what followed stays */
            pump(400);
            send_hotkey(VK_BACK);
            bool undo = wait_value(w, L"sghl lk nhvl thvsd ld k,dsl X", 3000, NULL, &st);
            if (!undo) { show("undo", &st); diagnose(); }
            CHECK(undo);
            bool back = undo && wait_layout(browser_thread(w), g_en, 1500);
            if (undo) CHECK(back); else blocked(1, "undo");
            mark(r, CAP_UNDO, undo && back);
            CHECK(st.sub == 0 && GetForegroundWindow() == w);
        } else blocked(3, "caret continuation");
    } else blocked(5, "Apply");
    pump(1200);
    close_fixture(w);
}

/* Password, one-time code and read-only fields: nothing read, nothing changed. */
static void secure_case(browser *b, const char *kind) {
    row *r = row_of(bname(b), kind);
    int tag;
    HWND w = open_ready(b, kind, L"sghl lk", 0, 7, &tag);
    if (!w) NOT_READY(1, CAP_SECURE);
    fx_state st;
    send_hotkey(VK_SPACE);
    pump(1500);
    fx_read(w, &st);
    wchar_t want[64];
    enc(L"sghl lk", want);
    bool same = !wcscmp(st.v, want);
    bool fg = GetForegroundWindow() == w;
    bool sugg = false;
    if (strcmp(kind, "readonly") != 0) {
        /* smart: typing more into it shows no suggestion */
        press(VK_END);
        type_text(L" nhvl thvsd ");
        double t0 = now_ms();
        while (now_ms() - t0 < 2000 && !(sugg = suggestion_shown())) pump(20);
    }
    printf("    %-9s %-10s secure: text %s, suggestion %s, foreground %s\n", bname(b), kind, same ? "untouched" : "CHANGED",
           sugg ? "SHOWN" : "none", fg ? "kept" : "LOST");
    CHECK(same && !sugg && fg);
    if (!same || sugg) show("state", &st);
    mark(r, CAP_SECURE, same && !sugg && fg);
    pump(300);
    close_fixture(w);
}

/* A focused element that is not a text field: nothing happens, nothing breaks. */
static void unsupported_case(browser *b) {
    row *r = row_of(bname(b), "button");
    int tag;
    HWND w = open_ready(b, "button", L"x", -1, -1, &tag);
    if (!w) NOT_READY(1, CAP_SECURE);
    fx_state st, st2;
    fx_read(w, &st);
    send_hotkey(VK_SPACE);
    pump(1200);
    fx_read(w, &st2);
    bool ok = !wcscmp(st.v, st2.v) && GetForegroundWindow() == w && IsWindow(w);
    printf("    %-9s %-10s unsupported element: %s\n", bname(b), "button", ok ? "declined safely" : "NOT safe");
    CHECK(ok);
    for (int c = 0; c < CAP_COUNT; c++) if (c != CAP_AUTO) r->r[c] = R_UNSUP;
    r->r[CAP_FOCUS] = ok ? R_PASS : R_FAIL;
    snprintf(r->note, sizeof r->note, "not a text field: shortcut declined, page unchanged");
    close_fixture(w);
}

static void mouse_move_abs(int x, int y) {
    int vx = GetSystemMetrics(SM_XVIRTUALSCREEN), vy = GetSystemMetrics(SM_YVIRTUALSCREEN);
    int vw = GetSystemMetrics(SM_CXVIRTUALSCREEN), vh = GetSystemMetrics(SM_CYVIRTUALSCREEN);
    INPUT in;
    memset(&in, 0, sizeof in);
    in.type = INPUT_MOUSE;
    in.mi.dx = (LONG)(((double)(x - vx) + 0.5) * 65535.0 / (double)(vw - 1));
    in.mi.dy = (LONG)(((double)(y - vy) + 0.5) * 65535.0 / (double)(vh - 1));
    in.mi.dwFlags = MOUSEEVENTF_MOVE | MOUSEEVENTF_ABSOLUTE | MOUSEEVENTF_VIRTUALDESK;
    SendInput(1, &in, sizeof in);
}

static bool overlay_takes_input(void) { return g_ov && (GetWindowLongPtrW(g_ov, GWL_EXSTYLE) & WS_EX_TRANSPARENT) == 0; }

static bool csl_shows(HKL hkl, double timeout) {
    double t0 = now_ms();
    uint32_t want = ls_kb_klid(hkl);
    while (now_ms() - t0 < timeout) {
        if ((uint32_t)csl_diag(11) == want) return true;
        pump(20);
    }
    return false;
}

/* Ordinary language switching with a browser editor in front: the indicator
 * follows the browser's layout, and a click on a layout in the island switches
 * the browser (verified on its input thread) without taking the focus. */
static void switch_case(browser *b, const char *kind) {
    row *r = row_of(bname(b), kind);
    int tag;
    HWND w = open_ready(b, kind, L"", -1, -1, &tag);
    if (!w) NOT_READY(2, CAP_SWITCH);
    DWORD th = browser_thread(w);
    /* 1. detection: a change made outside CSL (as with Alt+Shift) is shown */
    bool det = wait_layout(th, g_en, 1500) && csl_shows(g_en, 1500);
    ls_kb_request(w, g_fa);
    det = det && wait_layout(th, g_fa, 1500) && csl_shows(g_fa, 1500);
    ls_kb_request(w, g_en);
    det = det && wait_layout(th, g_en, 1500) && csl_shows(g_en, 1500);
    printf("    %-9s %-10s layout detection (external EN -> FA -> EN shown by the indicator): %s\n", bname(b), kind, det ? "yes" : "NO");
    CHECK(det);
    mark(r, CAP_DETECT, det);
    /* 2. switching from the island: dwell to open it, click FA */
    RECT box;
    bool sw = false;
    if (island_box(&box)) {
        float sc = (float)GetDpiForWindow(g_ov) / 96.0f;
        int cx = (box.left + box.right) / 2, cy = box.top + (box.bottom - box.top) / 2;
        mouse_move_abs(cx, cy);
        double t0 = now_ms();
        while (now_ms() - t0 < 2500 && !overlay_takes_input()) pump(10);
        pump(400);
        ls_layout_list l;
        ls_kb_enumerate(&l);
        int fa = ls_kb_index_of(&l, g_fa);
        if (overlay_takes_input() && fa >= 0 && island_box(&box)) {
            int seg_x = box.left + ls_dip_to_px(7 + 77 * (float)fa + 4 * (float)fa + 38, sc), seg_y = box.top + ls_dip_to_px(23, sc);
            click_at(seg_x, seg_y);
            double ms = 0, c0 = now_ms();
            sw = wait_layout(th, g_fa, 1500);
            ms = now_ms() - c0;
            printf("    %-9s %-10s click on FA in the island: browser thread layout %s in %.0f ms\n", bname(b), kind, sw ? "FA" : "NOT switched", ms);
        } else {
            printf("    %-9s %-10s the island did not open on dwell (takes input %d, fa index %d)\n", bname(b), kind, (int)overlay_takes_input(), fa);
        }
        mouse_move_abs(box.left - 300, 700);
        pump(400);
    }
    fx_state st;
    fx_read(w, &st);
    bool kept = GetForegroundWindow() == w && st.f == 1 && st.sub == 0;
    /* the user keeps typing without clicking: a physical key gives a Persian letter */
    bool typed = false;
    if (sw && kept) {
        press('A');
        typed = wait_value(w, L"\u0634", 1500, NULL, &st);
        if (!typed) show("typed after the switch", &st);
    }
    printf("    %-9s %-10s ordinary switch: %s, focus %s, typing %s\n", bname(b), kind, sw ? "verified" : "FAILED", kept ? "kept" : "LOST",
           typed ? "Persian" : "NOT Persian");
    CHECK(sw && kept && typed);
    mark(r, CAP_SWITCH, sw && kept && typed);
    mark(r, CAP_FOCUS, kept);
    close_fixture(w);
}

/* A pending suggestion must never be applied after the text, the element or the focus changed. */
static void race_case(browser *b, const char *kind, WORD hook, const char *what) {
    row *r = row_of(bname(b), kind);
    int tag;
    HWND w = open_ready(b, kind, L"", -1, -1, &tag);
    if (!w) NOT_READY(2, CAP_STALE);
    pump(500);
    type_text(L"sghl lk nhvl ");
    bool shown = false;
    double t0 = now_ms();
    while (now_ms() - t0 < 3500 && !(shown = suggestion_shown())) pump(20);
    if (!shown) {
        printf("    %-9s %-10s race (%s): no suggestion to race with\n", bname(b), kind, what);
        CHECK(shown);
        blocked(1, "suggestion shown");
        mark(r, CAP_STALE, false);
        close_fixture(w);
        return;
    }
    RECT box;
    island_box(&box);
    fx_state before, after;
    fx_state start;
    fx_read(w, &start);
    press(hook);                                    /* the page changes under the suggestion */
    /* the change is on the page before Apply is clicked (the title lags the DOM) */
    double c0 = now_ms();
    do { pump(10); fx_read(w, &before); }
    while (hook == VK_F9 && now_ms() - c0 < 1000 && !wcscmp(before.v, start.v));
    if (hook != VK_F9) pump(80);
    fx_read(w, &before);
    click_at(box.right - 34, box.bottom - 26);       /* Apply at once */
    pump(1500);
    fx_read(w, &after);
    bool unchanged = !wcscmp(before.v, after.v) && !wcscmp(before.v2, after.v2);
    /* the stale suggestion must not have been written anywhere */
    bool no_fa = !wcschr(after.v, 0x0633) && !wcschr(after.v2, 0x0633);
    printf("    %-9s %-10s race (%s): %s\n", bname(b), kind, what, unchanged && no_fa ? "nothing applied" : "APPLIED to changed text");
    if (!unchanged || !no_fa) { show("before", &before); show("after", &after); }
    CHECK(unchanged && no_fa);
    CHECK(after.sub == 0);
    mark(r, CAP_STALE, unchanged && no_fa && after.sub == 0);
    pump(600);
    close_fixture(w);
}

/* ---------------------------------------------------------------------
 * suites
 * --------------------------------------------------------------------- */

static const char *const MANUAL_KINDS[] = { "input", "search", "textarea", "react", "ce", "ce_multi", "ce_nested", "pm", "lexical", "slate", "quill", "iframe", NULL };
static const char *const SMART_KINDS[] = { "input", "search", "textarea", "react", "ce", "ce_multi", "pm", "lexical", "slate", "quill", "iframe", NULL };

static void run_browser(browser *b, bool full) {
    printf("\n  == %s: %ls%s ==\n", b->name, b->exe, b->forced ? " --force-renderer-accessibility (test-only)" : " (default flags)");
    bool chrome_shots = full && !strcmp(b->name, "Chrome") && !b->forced;
    DWORD h0 = 0, h1 = 0;
    GetProcessHandleCount(g_csl.hProcess, &h0);
    double cpu0 = cpu_ms(g_csl.hProcess), w0 = now_ms();
    if (full) {
        for (int i = 0; MANUAL_KINDS[i]; i++) manual_case(b, MANUAL_KINDS[i], chrome_shots && !strcmp(MANUAL_KINDS[i], "input"));
        manual_fa_en_case(b, "textarea", chrome_shots);
        manual_fa_en_case(b, "pm", false);
        multiline_case(b, "textarea");
        multiline_case(b, "ce_multi");
        multiline_case(b, "pm");
        for (int i = 0; SMART_KINDS[i]; i++) {
            const char *k = SMART_KINDS[i];
            smart_case(b, k, chrome_shots && !strcmp(k, "textarea") ? "browser-chrome-smart-textarea-pending" : NULL,
                       chrome_shots && !strcmp(k, "pm") ? "browser-chrome-composer-aggregated-applied" : NULL);
        }
        secure_case(b, "password");
        secure_case(b, "otp");
        secure_case(b, "readonly");
        unsupported_case(b);
        race_case(b, "textarea", VK_F9, "text changed");
        race_case(b, "pm", VK_F9, "text changed");
        race_case(b, "textarea", VK_F10, "editor rebuilt");
        race_case(b, "pm", VK_F10, "editor rebuilt");
        race_case(b, "two", VK_F8, "focus moved");
        switch_case(b, "textarea");
        switch_case(b, "pm");
    } else {
        manual_case(b, "input", false);
        manual_case(b, "pm", false);
        smart_case(b, "textarea", NULL, NULL);
        smart_case(b, "pm", NULL, NULL);
    }
    double cpu1 = cpu_ms(g_csl.hProcess), w1 = now_ms();
    GetProcessHandleCount(g_csl.hProcess, &h1);
    PROCESS_MEMORY_COUNTERS_EX pmc;
    memset(&pmc, 0, sizeof pmc);
    pmc.cb = sizeof pmc;
    GetProcessMemoryInfo(g_csl.hProcess, (PROCESS_MEMORY_COUNTERS *)&pmc, sizeof pmc);
    printf("    CSL during the %s pass: %.0f ms CPU over %.1f s, handles %lu -> %lu, working set %.2f MB, private %.2f MB\n",
           b->name, cpu1 - cpu0, (w1 - w0) / 1000.0, h0, h1, pmc.WorkingSetSize / 1048576.0, pmc.PrivateUsage / 1048576.0);
}

/* Desktop editors: the same cases, with the kinds each toolkit has. */
typedef struct desk_kinds {
    const char *manual[6], *fa_en[3], *multi[3], *smart[5], *secure[3], *text_race, *rebuild_race, *sw;
} desk_kinds;
static void run_desktop(browser *b, const desk_kinds *k) {
    printf("\n  == %s: %ls %ls ==\n", b->name, b->exe, b->args);
    for (int i = 0; k->manual[i]; i++) manual_case(b, k->manual[i], false);
    for (int i = 0; k->fa_en[i]; i++) manual_fa_en_case(b, k->fa_en[i], false);
    for (int i = 0; k->multi[i]; i++) multiline_case(b, k->multi[i]);
    for (int i = 0; k->smart[i]; i++) smart_case(b, k->smart[i], NULL, NULL);
    for (int i = 0; k->secure[i]; i++) secure_case(b, k->secure[i]);
    unsupported_case(b);
    race_case(b, k->text_race, VK_F9, "text changed");
    race_case(b, k->rebuild_race, VK_F10, "editor rebuilt");
    race_case(b, "two", VK_F8, "focus moved");
    switch_case(b, k->sw);
    app_end_all();
}

/* Repeated corrections and undos in one editor: CSL's handles stay flat
 * (no per-operation leak of COM objects, events or threads). */
static void steady_state(browser *b) {
    int tag;
    HWND w = open_ready(b, "input", L"hello sghl lk world", 6, 13, &tag);
    if (!w) { CHECK(!"fixture window reached the foreground"); blocked(2 - 1, "fixture window"); return; }
    fx_state st;
    wchar_t want[128];
    swprintf(want, 128, L"hello %s world", FA_SALAM_MAN);
    DWORD h_first = 0, h_last = 0;
    int done = 0;
    for (int i = 0; i < 12; i++) {
        send_hotkey(VK_SPACE);
        if (!wait_value(w, want, 4000, NULL, &st)) break;
        pump(400);
        send_hotkey(VK_BACK);
        if (!wait_value(w, L"hello sghl lk world", 4000, NULL, &st)) break;
        pump(300);
        ls_kb_request(w, g_en);
        wait_layout(browser_thread(w), g_en, 1000);
        key(VK_SHIFT, false);
        for (int k = 0; k < 7; k++) { press(VK_LEFT); pump(20); }
        key(VK_SHIFT, true);
        pump(300);
        done++;
        if (i == 1) GetProcessHandleCount(g_csl.hProcess, &h_first);
    }
    GetProcessHandleCount(g_csl.hProcess, &h_last);
    printf("    %s: %d correction+undo cycles in one editor; CSL handles after cycle 2: %lu, after cycle %d: %lu\n", b->name, done, h_first, done, h_last);
    CHECK(done == 12);
    CHECK(done < 12 || h_last <= h_first + 8);
    close_fixture(w);
}

static void idle_with_browser(browser *b) {
    /* CSL idle with a browser editor in front: observation is event-driven */
    int tag;
    HWND w = open_ready(b, "pm", L"", -1, -1, &tag);
    if (!w) { CHECK(!"fixture window reached the foreground"); blocked(1 - 1, "fixture window"); return; }
    pump(1500);
    double c0 = cpu_ms(g_csl.hProcess), t0 = now_ms();
    Sleep(10000);
    double c1 = cpu_ms(g_csl.hProcess), t1 = now_ms();
    SYSTEM_INFO si;
    GetSystemInfo(&si);
    double pct = (c1 - c0) / (t1 - t0) * 100.0 / (double)si.dwNumberOfProcessors;
    printf("    idle with %s focused in a composer (Smart Suggestions on): %.1f ms CPU over %.1f s = %.4f%% of total CPU\n",
           b->name, c1 - c0, (t1 - t0) / 1000.0, pct);
    CHECK(pct < 0.1);
    /* typing cost: CSL CPU while 40 characters are typed with pauses */
    c0 = cpu_ms(g_csl.hProcess);
    t0 = now_ms();
    for (int i = 0; i < 4; i++) { type_text(L"hello world "); pump(900); }
    c1 = cpu_ms(g_csl.hProcess);
    t1 = now_ms();
    printf("    observation while typing in %s (4 bursts, each followed by a suggestion check): %.1f ms CPU over %.1f s\n",
           b->name, c1 - c0, (t1 - t0) / 1000.0);
    /* the Applications page about the editor just used */
    if (!strcmp(b->name, "Chrome") && !b->forced) {
        HWND tray = find_of(L"LangSwitch.Tray", g_csl.dwProcessId);
        if (tray) {
            PostMessageW(tray, LS_WM_SETTINGS, 0, 0);
            HWND sw = NULL;
            for (int i = 0; i < 200 && !sw; i++) { pump(10); sw = find_of(LS_SETTINGS_CLASS, g_csl.dwProcessId); }
            if (sw) {
                PostMessageW(tray, LS_WM_SETTINGS_PAGE, (WPARAM)LS_PAGE_APPLICATIONS, 0);
                pump(700);
                RECT r;
                GetWindowRect(sw, &r);
                save_screen("settings-applications-chrome", r.left, r.top, r.right - r.left, r.bottom - r.top);
                printf("    Applications page captured after Chrome (settings-applications-chrome.bmp)\n");
                PostMessageW(sw, WM_CLOSE, 0, 0);
                pump(300);
            } else {
                CHECK(!"settings window did not open");
            }
        }
    }
    close_fixture(w);
}

static bool g_desktop, g_firefox_m, g_electron_m, g_realapp_m;
static void write_matrix(void) {
    char path[MAX_PATH];
    FILE *f = NULL;
    if (g_out) { snprintf(path, sizeof path, "%s\\%s-compatibility-matrix.md", g_out, g_realapp_m ? "application" : g_desktop ? "desktop" : g_firefox_m ? "firefox" : g_electron_m ? "electron" : "browser"); f = fopen(path, "wb"); }
    if (g_realapp_m) printf("\n  Application compatibility matrix (the real applications, installed unmodified on the CI runner)\n");
    else if (g_desktop) printf("\n  Desktop compatibility matrix (representative fixtures; real applications such as Telegram Desktop are NOT RUN here)\n");
    else printf("\n  Browser compatibility matrix (local fixtures; real authenticated sites are NOT RUN here)\n");
    if (f && g_realapp_m) {
        fprintf(f, "# Application compatibility matrix (automated, real applications)\n\n");
        fprintf(f, "The official, unmodified applications on the CI runner, driven with real keystrokes and the real LangSwitch.exe; "
                   "the text is read back through the application's own Select All + Copy, independent of CSL. Telegram Desktop runs signed in to "
                   "a Telegram test-environment account (no personal account; see tests/fixtures/telegram_login.ps1) in Saved Messages. "
                   "A result here holds for the version and editor listed, not for other editors in the same application.\n\n");
        fprintf(f, "| Application | Editor |");
    } else if (f && g_desktop) {
        fprintf(f, "# Desktop compatibility matrix (automated, representative fixtures)\n\n");
        fprintf(f, "Real Qt 6 (PySide6), Windows Forms and WPF controls in their own processes on the CI runner (tests/fixtures/qt_editors.py, "
                   "tests/fixtures/dotnet_editors.ps1), the real LangSwitch.exe. A fixture result is a result for that toolkit's standard control, "
                   "not for a particular application built on it (Telegram Desktop, ...): those are NOT RUN here.\n\n");
        fprintf(f, "| Toolkit | Editor |");
    } else if (f) {
        fprintf(f, "# Browser compatibility matrix (automated, local fixtures)\n\n");
        fprintf(f, "Real browser processes on the CI runner (Chrome and Edge, or Firefox in its own pass), tests/fixtures/editors.html, the real LangSwitch.exe. "
                   "A fixture result is not a result for a real website (ChatGPT, Gmail, ...): those are NOT RUN here.\n\n");
        fprintf(f, "| Browser | Editor |");
    }
    if (f) {
        for (int c = 0; c < CAP_COUNT; c++) fprintf(f, " %s |", CAP_NAMES[c]);
        fprintf(f, " Note |\n|---|---|");
        for (int c = 0; c < CAP_COUNT; c++) fprintf(f, "---|");
        fprintf(f, "---|\n");
    }
    for (int i = 0; i < g_row_count; i++) {
        row *r = &g_rows[i];
        printf("    %-24s %-10s", r->browser, r->kind);
        for (int c = 0; c < CAP_COUNT; c++) if (r->r[c]) printf(" %s=%s;", CAP_NAMES[c], R_NAMES[r->r[c]]);
        printf("\n");
        if (f) {
            fprintf(f, "| %s | %s |", r->browser, r->kind);
            for (int c = 0; c < CAP_COUNT; c++) fprintf(f, " %s |", R_NAMES[r->r[c]]);
            fprintf(f, " %s |\n", r->note);
        }
    }
    if (f) {
        fprintf(f, "\n`-` = not exercised for this editor in this pass. Automatic correction is UNSUPPORTED everywhere until the Phase 07 accuracy gate.\n");
        fclose(f);
    }
}

static void print_latency(void) {
    if (g_time.manual_n) {
        double sum = 0, mx = 0;
        for (int i = 0; i < g_time.manual_n; i++) { sum += g_time.manual_ms[i]; if (g_time.manual_ms[i] > mx) mx = g_time.manual_ms[i]; }
        printf("\n  manual correction latency (shortcut -> text verified in the editor): mean %.0f ms, max %.0f ms over %d corrections\n",
               sum / g_time.manual_n, mx, g_time.manual_n);
    }
    if (g_time.apply_n) {
        double sum = 0, mx = 0;
        for (int i = 0; i < g_time.apply_n; i++) { sum += g_time.apply_ms[i]; if (g_time.apply_ms[i] > mx) mx = g_time.apply_ms[i]; }
        printf("  suggestion apply latency (click -> text verified in the editor): mean %.0f ms, max %.0f ms over %d\n",
               sum / g_time.apply_n, mx, g_time.apply_n);
    }
}

/* Runs a program and returns its exit code (-1 when it could not start or took longer than timeout_ms). */
static long run_wait(const wchar_t *exe, wchar_t *cmd, DWORD timeout_ms) {
    STARTUPINFOW si = { sizeof si };
    PROCESS_INFORMATION pi;
    if (!CreateProcessW(exe, cmd, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi)) return -1;
    CloseHandle(pi.hThread);
    DWORD code = (DWORD)-1;
    if (WaitForSingleObject(pi.hProcess, timeout_ms) == WAIT_OBJECT_0) GetExitCodeProcess(pi.hProcess, &code);
    else TerminateProcess(pi.hProcess, 1);
    CloseHandle(pi.hProcess);
    return (long)code;
}

static bool g_firefox;

/* Firefox (Gecko): the same browser cases in a fresh profile with first-run
 * screens, telemetry and updates off. */
static int firefox_main(void) {
    static browser ff;
    memset(&ff, 0, sizeof ff);
    ff.name = "Firefox";
    ff.gecko = true;
    ff.found = app_path(L"firefox.exe", ff.exe);
    if (!ff.found) {
        static const wchar_t *const fb[] = { L"C:\\Program Files\\Mozilla Firefox\\firefox.exe", L"C:\\Program Files (x86)\\Mozilla Firefox\\firefox.exe", NULL };
        for (int i = 0; fb[i] && !ff.found; i++) if (GetFileAttributesW(fb[i]) != INVALID_FILE_ATTRIBUTES) { wcscpy(ff.exe, fb[i]); ff.found = true; }
    }
    printf("Firefox: %ls\n", ff.found ? ff.exe : L"(not installed)");
    if (!ff.found) { NOT_RUN("Mozilla Firefox is not installed"); printf("\n%d not run\n", g_not_run); return 77; }
    wchar_t tmp[MAX_PATH];
    GetTempPathW(MAX_PATH, tmp);
    swprintf(ff.profile, MAX_PATH, L"%scsl-fx-firefox", tmp);
    CreateDirectoryW(ff.profile, NULL);
    {
        wchar_t uj[MAX_PATH];
        swprintf(uj, MAX_PATH, L"%s\\user.js", ff.profile);
        FILE *f = _wfopen(uj, L"wb");
        if (f) {
            static const char *const prefs[] = {
                "browser.shell.checkDefaultBrowser\", false", "browser.aboutwelcome.enabled\", false",
                "browser.startup.homepage_override.mstone\", \"ignore\"", "startup.homepage_welcome_url\", \"\"",
                "startup.homepage_welcome_url.additional\", \"\"", "browser.startup.firstrunSkipsHomepage\", true",
                "datareporting.policy.dataSubmissionEnabled\", false", "datareporting.healthreport.uploadEnabled\", false",
                "toolkit.telemetry.reportingpolicy.firstRun\", false", "app.update.disabledForTesting\", true",
                "browser.tabs.warnOnClose\", false", "browser.warnOnQuit\", false", "browser.sessionstore.resume_from_crash\", false",
                "extensions.autoDisableScopes\", 15", "browser.newtabpage.enabled\", false", "browser.startup.page\", 0",
                "trailhead.firstrun.didSeeAboutWelcome\", true", "browser.uitour.enabled\", false", "app.normandy.enabled\", false",
                "browser.translations.automaticallyPopup\", false",
                /* the first-run "Welcome to Firefox" Terms of Use modal (Firefox's own test profiles set these) */
                "browser.preonboarding.enabled\", false", "termsofuse.bypassNotification\", true",
                "datareporting.policy.dataSubmissionPolicyBypassNotification\", true", NULL };
            for (int i = 0; prefs[i]; i++) fprintf(f, "user_pref(\"%s);\n", prefs[i]);
            fclose(f);
        }
    }
    if (!csl_start()) { fprintf(stderr, "LangSwitch.exe did not start\n"); csl_stop(); return 1; }
    printf("LangSwitch.exe started (Smart Suggestions on)\n");
    pump(800);
    run_browser(&ff, true);
    browser_quit(&ff);
    print_latency();
    write_matrix();
    csl_stop();
    printf("\n%d not run\n", g_not_run);
    printf("check accounting: %d run + %d blocked = %d planned\n", ls_t_run, g_blocked, ls_t_run + g_blocked);
    return TEST_SUMMARY();
}

static bool g_electron;

/* Electron: the browser cases in an Electron BrowserWindow. The Electron
 * runtime comes from the CSL_ELECTRON environment variable (CI installs the
 * npm package for the test only); without it the pass is NOT RUN. */
static int electron_main(void) {
    static browser el;
    memset(&el, 0, sizeof el);
    el.name = "Electron";
    el.electron = true;
    DWORD n = GetEnvironmentVariableW(L"CSL_ELECTRON", el.exe, MAX_PATH);
    el.found = n > 0 && n < MAX_PATH && GetFileAttributesW(el.exe) != INVALID_FILE_ATTRIBUTES;
    printf("Electron: %ls\n", el.found ? el.exe : L"(CSL_ELECTRON not set)");
    if (!el.found) { NOT_RUN("Electron is not installed (CSL_ELECTRON)"); printf("\n%d not run\n", g_not_run); return 77; }
    wchar_t tmp[MAX_PATH];
    GetTempPathW(MAX_PATH, tmp);
    swprintf(el.profile, MAX_PATH, L"%scsl-fx-electron", tmp);
    if (!csl_start()) { fprintf(stderr, "LangSwitch.exe did not start\n"); csl_stop(); return 1; }
    printf("LangSwitch.exe started (Smart Suggestions on)\n");
    pump(800);
    run_browser(&el, true);
    app_end_all();
    print_latency();
    write_matrix();
    csl_stop();
    printf("\n%d not run\n", g_not_run);
    printf("check accounting: %d run + %d blocked = %d planned\n", ls_t_run, g_blocked, ls_t_run + g_blocked);
    return TEST_SUMMARY();
}

static int desktop_main(void) {
    static browser qt, wf, wpf;
    memset(&qt, 0, sizeof qt); memset(&wf, 0, sizeof wf); memset(&wpf, 0, sizeof wpf);
    qt.name = "Qt 6"; wf.name = "WinForms"; wpf.name = "WPF";
    qt.app = wf.app = wpf.app = true;
    /* Qt: Python with PySide6 (installed by CI for the fixture only) */
    wchar_t *part = NULL;
    if (SearchPathW(NULL, L"python.exe", NULL, MAX_PATH, qt.exe, &part)) {
        static wchar_t cmd[MAX_PATH + 128];
        swprintf(cmd, MAX_PATH + 128, L"\"%s\" -c \"import PySide6.QtWidgets\"", qt.exe);
        long rc = run_wait(qt.exe, cmd, 60000);
        qt.found = rc == 0;
        if (!qt.found) qt.why_missing = "PySide6 (Qt for Python) is not installed";
    } else qt.why_missing = "Python is not installed";
    swprintf(qt.args, 2 * MAX_PATH, L"\"%s\\qt_editors.py\"", g_fixdir);
    /* Windows Forms and WPF: Windows PowerShell (STA) with the .NET Framework */
    wchar_t sys[MAX_PATH];
    GetSystemDirectoryW(sys, MAX_PATH);
    swprintf(wf.exe, MAX_PATH, L"%s\\WindowsPowerShell\\v1.0\\powershell.exe", sys);
    wf.found = wpf.found = GetFileAttributesW(wf.exe) != INVALID_FILE_ATTRIBUTES;
    if (wf.found) {
        /* CSL treats powershell.exe as a console/code context (manual correction
         * only), as it should for a real PowerShell window. The fixture's WPF and
         * Windows Forms windows are ordinary application windows, so they are
         * hosted by a copy of the same program under a neutral name. */
        wchar_t tmp[MAX_PATH], dir[MAX_PATH], host[MAX_PATH], cmd[MAX_PATH + 64];
        GetTempPathW(MAX_PATH, tmp);
        swprintf(dir, MAX_PATH, L"%scsl-dotnet-fixture", tmp);
        CreateDirectoryW(dir, NULL);
        swprintf(host, MAX_PATH, L"%s\\csl_dotnet_fixture.exe", dir);
        if (CopyFileW(wf.exe, host, FALSE)) {
            swprintf(cmd, MAX_PATH + 64, L"\"%s\" -NoProfile -Command exit 7", host);
            if (run_wait(host, cmd, 60000) == 7) wcscpy(wf.exe, host);
        }
        if (wcscmp(wf.exe, host)) printf("note: the .NET fixtures run in powershell.exe itself (the neutral host copy did not start); "
                                         "CSL then applies its console/code-context rule to them\n");
    }
    wcscpy(wpf.exe, wf.exe);
    if (!wf.found) wf.why_missing = wpf.why_missing = "Windows PowerShell is not available";
    swprintf(wf.args, 2 * MAX_PATH, L"-NoProfile -ExecutionPolicy Bypass -STA -File \"%s\\dotnet_editors.ps1\" winforms", g_fixdir);
    swprintf(wpf.args, 2 * MAX_PATH, L"-NoProfile -ExecutionPolicy Bypass -STA -File \"%s\\dotnet_editors.ps1\" wpf", g_fixdir);
    printf("Qt 6: %ls\nWinForms/WPF: %ls\n", qt.found ? qt.exe : L"(not available)", wf.found ? wf.exe : L"(not available)");

    if (!csl_start()) { fprintf(stderr, "LangSwitch.exe did not start\n"); csl_stop(); return 1; }
    printf("LangSwitch.exe started (Smart Suggestions on)\n");
    pump(800);
    static const desk_kinds QT = { { "line", "composer", "plain", "nested", NULL }, { "line", "composer", NULL }, { "composer", "plain", NULL },
                                   { "line", "composer", "plain", NULL }, { "password", "readonly", NULL }, "line", "composer", "composer" };
    static const desk_kinds DOTNET = { { "line", "multi", "rich", NULL }, { "line", "rich", NULL }, { "multi", "rich", NULL },
                                       { "line", "multi", "rich", NULL }, { "password", "readonly", NULL }, "line", "rich", "multi" };
    browser *all[3] = { &qt, &wf, &wpf };
    for (int i = 0; i < 3; i++) {
        browser *b = all[i];
        if (b->found) run_desktop(b, i == 0 ? &QT : &DOTNET);
        else {
            printf("\n  == %s: NOT RUN (%s) ==\n", b->name, b->why_missing);
            NOT_RUN(b->why_missing);
            row_of(b->name, "all")->r[CAP_MANUAL] = R_NOTRUN;
        }
    }
    print_latency();
    write_matrix();
    csl_stop();
    printf("\n%d not run\n", g_not_run);
    printf("check accounting: %d run + %d blocked = %d planned\n", ls_t_run, g_blocked, ls_t_run + g_blocked);
    return TEST_SUMMARY();
}

/* ---------------------------------------------------------------------
 * real applications (CTest `application`): Telegram Desktop, VS Code,
 * Notepad, installed unmodified. The text is read back with the
 * application's own Select All + Copy (CF_UNICODETEXT), never through CSL.
 * The selection the harness makes with the arrow keys is checked the same
 * way (Copy of the selection) before CSL is asked, so a case never runs on
 * a selection the harness did not verify.
 * --------------------------------------------------------------------- */

typedef struct rapp {
    const char *name, *kind;   /* "Telegram Desktop 7.5.0", "composer" */
    HWND w;
    bool code_ctx;             /* CSL's console/code-context rule applies: manual correction only, no suggestions */
    bool multiline;            /* Shift+Enter makes a line break */
} rapp;

static void combo(WORD mod, WORD vk) { key(mod, false); press(vk); key(mod, true); pump(40); }
static void repeat_key(WORD vk, int n, bool shift) {
    if (shift) key(VK_SHIFT, false);
    for (int i = 0; i < n; i++) { press(vk); pump(25); }
    if (shift) key(VK_SHIFT, true);
    pump(80);
}

/* Copy (Ctrl+C) of the current selection, or of everything with all = true. */
static bool ra_copy(rapp *a, bool all, wchar_t *out, int cap) {
    out[0] = 0;
    if (!make_foreground(a->w)) return false;
    DWORD seq = GetClipboardSequenceNumber();
    if (all) combo(VK_CONTROL, 'A');
    combo(VK_CONTROL, 'C');
    double t0 = now_ms();
    while (GetClipboardSequenceNumber() == seq && now_ms() - t0 < 1500) pump(20);
    if (GetClipboardSequenceNumber() == seq) return true;     /* nothing selected: nothing copied */
    bool ok = false;
    for (int i = 0; i < 20 && !ok; i++) { ok = OpenClipboard(NULL) != 0; if (!ok) pump(25); }
    if (!ok) return false;
    HANDLE h = GetClipboardData(CF_UNICODETEXT);
    const wchar_t *src = h ? (const wchar_t *)GlobalLock(h) : NULL;
    int n = 0;
    if (src) {
        for (const wchar_t *s = src; *s && n < cap - 1; s++) if (*s != L'\r') out[n++] = *s;
        GlobalUnlock(h);
    }
    out[n] = 0;
    CloseClipboard();
    return src != NULL;
}

static void ra_print(const char *what, const wchar_t *v) {
    printf("      %s: \"", what);
    for (const wchar_t *s = v; *s; s++) {
        if (*s == L'\n') printf("\\n");
        else if (*s < 0x80) printf("%c", (char)*s);
        else printf("\\u%04X", (unsigned)*s);
    }
    printf("\"\n");
}

static bool ra_text_is(rapp *a, const wchar_t *want, const char *what) {
    wchar_t v[1024];
    bool ok = ra_copy(a, true, v, 1024) && !wcscmp(v, want);
    if (!ok) { ra_print(what, v); ra_print("expected", want); }
    return ok;
}

/* empty editor, English layout, keyboard focus in the editor */
static bool ra_clear(rapp *a) {
    if (!make_foreground(a->w)) return false;
    combo(VK_CONTROL, 'A');
    press(VK_DELETE);
    pump(200);
    ls_kb_request(a->w, g_en);
    wait_layout(browser_thread(a->w), g_en, 1500);
    wchar_t v[64];
    return ra_copy(a, true, v, 64) && v[0] == 0;
}

/* Selects `len` characters that end `back` characters before the end of the
 * single-line text, and checks with Copy that exactly `want` is selected.
 * Arrow keys move visually in a right-to-left paragraph, so the other
 * direction is tried when the first selects the wrong text. */
static bool ra_select_tail(rapp *a, int back, int len, const wchar_t *want) {
    for (int attempt = 0; attempt < 2; attempt++) {
        WORD toward_start = attempt == 0 ? VK_LEFT : VK_RIGHT;
        press(VK_END);
        pump(60);
        repeat_key(toward_start, back, false);
        repeat_key(toward_start, len, true);
        wchar_t v[256];
        if (ra_copy(a, false, v, 256) && !wcscmp(v, want)) {
            if (attempt) printf("      (selection made with the arrows reversed: right-to-left paragraph)\n");
            return true;
        }
        ra_print(attempt == 0 ? "selection (Left arrows)" : "selection (Right arrows)", v);
    }
    return false;
}

static void ra_screen(rapp *a, const char *name) {
    RECT wr;
    if (GetWindowRect(a->w, &wr)) save_screen(name, wr.left, wr.top, wr.right - wr.left, wr.bottom - wr.top);
}

/* the keystroke reaches the editor and Copy reads it back */
static bool ra_reachable(rapp *a) {
    row *r = row_of(a->name, a->kind);
    bool clear = ra_clear(a);
    type_text(L"probe");
    pump(300);
    bool ok = clear && ra_text_is(a, L"probe", "editor text");
    printf("    %-24s %-9s editor reachable (typed text read back by Copy): %s\n", a->name, a->kind, ok ? "yes" : "NO");
    CHECK(ok);
    if (!ok) { snprintf(r->note, sizeof r->note, "the editor did not take the typed text (harness could not reach it)"); ra_screen(a, "app-unreachable"); }
    return ok;
}

static void ra_manual(rapp *a, const char *shot) {
    row *r = row_of(a->name, a->kind);
    wchar_t want[256], undone[256];
    swprintf(want, 256, L"hello %sX world", FA_SALAM_MAN);
    swprintf(undone, 256, L"hello sghl lkX world");
    bool sel = ra_clear(a);
    type_text(L"hello sghl lk world");
    pump(200);
    sel = sel && ra_select_tail(a, 6, 7, L"sghl lk");
    CHECK(sel);
    if (!sel) { mark(r, CAP_MANUAL, false); blocked(4, "selection"); return; }
    send_hotkey(VK_SPACE);
    bool layout = wait_layout(browser_thread(a->w), g_fa, 3000);
    pump(1500);                               /* the correction lands; the caret is not touched by the harness */
    if (shot) ra_screen(a, shot);
    type_text(L"X");
    pump(400);
    bool ok = ra_text_is(a, want, "after correction + X");
    printf("    %-24s %-9s manual EN->FA: %s, layout %s\n", a->name, a->kind, ok ? "corrected, typing continues after it" : "NOT as expected", layout ? "Persian" : "NOT switched");
    CHECK(ok);
    CHECK(layout);
    mark(r, CAP_MANUAL, ok); mark(r, CAP_REPLACE, ok); mark(r, CAP_SURROUND, ok); mark(r, CAP_CARET, ok); mark(r, CAP_LAYOUT, layout);
    if (!ok) { diagnose(); blocked(2, "manual correction"); return; }
    /* back to where the caret was (after X), then Instant Undo */
    press(VK_END); pump(40);
    repeat_key(VK_LEFT, 6, false);
    pump(300);
    send_hotkey(VK_BACK);
    bool back = wait_layout(browser_thread(a->w), g_en, 3000);
    pump(1200);
    bool undo = ra_text_is(a, undone, "after undo");
    printf("    %-24s %-9s undo: %s, layout %s\n", a->name, a->kind, undo ? "restored" : "NOT restored", back ? "English" : "NOT restored");
    CHECK(undo);
    CHECK(back);
    mark(r, CAP_UNDO, undo && back);
    mark(r, CAP_FOCUS, GetForegroundWindow() == a->w);
}

static void ra_fa_en(rapp *a) {
    row *r = row_of(a->name, a->kind);
    bool sel = ra_clear(a);
    ls_kb_request(a->w, g_fa);
    wait_layout(browser_thread(a->w), g_fa, 1500);
    type_text(L"\u0633\u0644\u0627\u0645 API \u0627\u062B\u0645\u0645\u062E \u0635\u062E\u0642\u0645\u06CC");
    pump(200);
    sel = sel && ra_select_tail(a, 0, 11, L"\u0627\u062B\u0645\u0645\u062E \u0635\u062E\u0642\u0645\u06CC");
    CHECK(sel);
    if (!sel) { mark(r, CAP_MANUAL_FA_EN, false); blocked(2, "selection"); return; }
    send_hotkey(VK_SPACE);
    bool layout = wait_layout(browser_thread(a->w), g_en, 3000);
    pump(1500);
    type_text(L"X");
    pump(400);
    /* the selection ends the line: the trailing-space policy adds one space */
    bool ok = ra_text_is(a, L"\u0633\u0644\u0627\u0645 API hello world X", "after FA->EN + X");
    printf("    %-24s %-9s manual FA->EN (mixed): %s, layout %s\n", a->name, a->kind, ok ? "corrected, typing continues" : "NOT as expected", layout ? "English" : "NOT switched");
    CHECK(ok);
    CHECK(layout);
    mark(r, CAP_MANUAL_FA_EN, ok && layout);
    mark(r, CAP_CARET, ok);
    if (!ok) diagnose();
}

static void ra_multiline(rapp *a) {
    row *r = row_of(a->name, a->kind);
    bool sel = ra_clear(a);
    static const wchar_t *const lines[] = { L"keep", L"sghl lk", L"nhvl thvsd", L"end" };
    for (int i = 0; i < 4; i++) {
        if (i) { key(VK_SHIFT, false); press(VK_RETURN); key(VK_SHIFT, true); pump(150); }
        type_text(lines[i]);
    }
    pump(200);
    /* lines 2 and 3: Ctrl+Home, Down, then Shift+End, Shift+Down, Shift+End */
    combo(VK_CONTROL, VK_HOME);
    press(VK_DOWN); pump(60);
    press(VK_HOME); pump(60);
    key(VK_SHIFT, false); press(VK_DOWN); pump(40); press(VK_END); key(VK_SHIFT, true);
    pump(150);
    wchar_t v[256];
    sel = sel && ra_copy(a, false, v, 256) && !wcscmp(v, L"sghl lk\nnhvl thvsd");
    if (!sel) ra_print("selection", v);
    CHECK(sel);
    if (!sel) { mark(r, CAP_MULTILINE, false); blocked(2, "selection"); return; }
    send_hotkey(VK_SPACE);
    pump(2500);
    bool ok = ra_text_is(a, L"keep\n\u0633\u0644\u0627\u0645 \u0645\u0646\n\u062F\u0627\u0631\u0645 \u0641\u0627\u0631\u0633\u06CC\nend", "after multi-line");
    printf("    %-24s %-9s manual multi-line: %s\n", a->name, a->kind, ok ? "corrected, line breaks kept, nothing sent" : "NOT as expected");
    CHECK(ok);
    wchar_t all[256];
    bool kept = ra_copy(a, true, all, 256) && all[0] != 0;      /* still in the editor: nothing was sent */
    CHECK(kept);
    mark(r, CAP_MULTILINE, ok);
    mark(r, CAP_NO_SUBMIT, kept);
    if (!ok) diagnose();
}

static void ra_smart(rapp *a, const char *shot) {
    row *r = row_of(a->name, a->kind);
    bool clear = ra_clear(a);
    CHECK(clear);
    if (!clear) { blocked(a->code_ctx ? 2 : 4, "empty editor"); return; }
    pump(500);
    const wchar_t *typed = L"sghl lk nhvl thvsd ld k,dsl ";
    type_text(typed);
    bool shown = false;
    double t0 = now_ms();
    while (now_ms() - t0 < 3500 && !(shown = suggestion_shown())) pump(20);
    if (a->code_ctx) {
        /* code context: CSL offers no suggestion and leaves the text as typed */
        pump(1000);
        bool untouched = ra_text_is(a, typed, "text");
        printf("    %-24s %-9s smart: suggestion %s (code context: none expected), text %s\n", a->name, a->kind,
               shown ? "SHOWN" : "not shown", untouched ? "untouched" : "CHANGED");
        CHECK(!shown);
        CHECK(untouched);
        r->r[CAP_SMART] = R_UNSUP;
        snprintf(r->note, sizeof r->note, "code context: manual correction only, no suggestions (by design)");
        return;
    }
    printf("    %-24s %-9s smart: suggestion %s\n", a->name, a->kind, shown ? "shown" : "NOT shown");
    CHECK(shown);
    mark(r, CAP_SMART, shown);
    if (!shown) { diagnose(); bool untouched = ra_text_is(a, typed, "text"); CHECK(untouched); blocked(2, "suggestion shown"); return; }
    pump(300);
    if (shot) ra_screen(a, shot);
    RECT box;
    island_box(&box);
    click_at(box.right - 34, box.bottom - 26);                 /* Apply */
    bool layout = wait_layout(browser_thread(a->w), g_fa, 3000);
    pump(1500);
    if (!make_foreground(a->w)) printf("      the application lost the foreground after Apply\n");
    type_text(L"X");
    pump(400);
    wchar_t want[256];
    swprintf(want, 256, L"%sX", FA_PHRASE);
    bool ok = ra_text_is(a, want, "after Apply + X");
    printf("    %-24s %-9s smart: %s, layout %s\n", a->name, a->kind, ok ? "applied, typing continues" : "NOT as expected", layout ? "Persian" : "NOT switched");
    CHECK(ok);
    CHECK(layout);
    mark(r, CAP_AGGREGATED, ok); mark(r, CAP_ACCEPT, ok); mark(r, CAP_CARET, ok); mark(r, CAP_LAYOUT, layout);
    if (!ok) { diagnose(); blocked(1, "Apply"); return; }
    press(VK_END);
    pump(300);
    send_hotkey(VK_BACK);
    wait_layout(browser_thread(a->w), g_en, 3000);
    pump(1200);
    bool undo = ra_text_is(a, L"sghl lk nhvl thvsd ld k,dsl X", "after undo");
    printf("    %-24s %-9s smart undo: %s\n", a->name, a->kind, undo ? "restored" : "NOT restored");
    CHECK(undo);
    mark(r, CAP_UNDO, undo);
}

static void ra_run(rapp *a, const char *shot_prefix) {
    printf("\n  == %s (%s) ==\n", a->name, a->kind);
    /* planned: manual 5, FA->EN 3, multi-line 3, smart 5 (code context: 3) */
    if (!ra_reachable(a)) {
        blocked(5 + 3 + (a->multiline ? 3 : 0) + (a->code_ctx ? 3 : 5), "editor reachable");
        row_of(a->name, a->kind)->r[CAP_MANUAL] = R_FAIL;
        diagnose();
        return;
    }
    char s1[64], s2[64];
    snprintf(s1, sizeof s1, "%s-manual", shot_prefix);
    snprintf(s2, sizeof s2, "%s-suggestion", shot_prefix);
    ra_manual(a, s1);
    ra_fa_en(a);
    if (a->multiline) ra_multiline(a);
    ra_smart(a, a->code_ctx ? NULL : s2);
    ra_clear(a);
    type_text(L"probe");
    pump(300);
    printf("    the editor as CSL's probe sees it:\n");
    diagnose();
    ra_clear(a);
}

static HWND top_of(DWORD pid, double timeout) {
    double t0 = now_ms();
    HWND best = NULL;
    while (!best && now_ms() - t0 < timeout) {
        long area = 0;
        for (HWND w = GetTopWindow(NULL); w; w = GetWindow(w, GW_HWNDNEXT)) {
            DWORD p = 0;
            GetWindowThreadProcessId(w, &p);
            RECT rc;
            if (p == pid && IsWindowVisible(w) && GetWindowRect(w, &rc)) {
                long ar = (long)(rc.right - rc.left) * (rc.bottom - rc.top);
                if (ar > area) { area = ar; best = w; }
            }
        }
        if (!best) pump(250);
    }
    return best;
}

static bool launch(const wchar_t *exe, wchar_t *cmd, PROCESS_INFORMATION *pi) {
    STARTUPINFOW si = { sizeof si };
    if (!CreateProcessW(exe, cmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, pi)) return false;
    CloseHandle(pi->hThread);
    return true;
}

static void kill_tree_name(const wchar_t *image) {
    wchar_t sys[MAX_PATH], exe[MAX_PATH], cmd[MAX_PATH + 96];
    GetSystemDirectoryW(sys, MAX_PATH);
    swprintf(exe, MAX_PATH, L"%s\\taskkill.exe", sys);
    swprintf(cmd, MAX_PATH + 96, L"\"%s\" /F /T /IM %s", exe, image);
    run_wait(exe, cmd, 15000);
}

static void print_file(const wchar_t *path) {
    FILE *f = _wfopen(path, L"rb");
    if (!f) return;
    char line[1024];
    while (fgets(line, sizeof line, f)) printf("      | %s", line);
    fclose(f);
}

static int realapp_main(void) {
    wchar_t tmp[MAX_PATH], outw[MAX_PATH];
    GetTempPathW(MAX_PATH, tmp);
    MultiByteToWideChar(CP_UTF8, 0, g_out, -1, outw, MAX_PATH);
    CreateDirectoryW(outw, NULL);

    /* Telegram Desktop: signed in to a test-environment account before CSL starts */
    wchar_t tg[MAX_PATH];
    DWORD n = GetEnvironmentVariableW(L"CSL_TELEGRAM", tg, MAX_PATH);
    bool tg_found = n > 0 && n < MAX_PATH && GetFileAttributesW(tg) != INVALID_FILE_ATTRIBUTES;
    HWND tg_w = NULL;
    char tg_why[400] = "Telegram Desktop is not installed (CSL_TELEGRAM)";
    printf("Telegram Desktop: %ls\n", tg_found ? tg : L"(CSL_TELEGRAM not set)");
    if (tg_found) {
        wchar_t sys[MAX_PATH], ps[MAX_PATH], status[MAX_PATH], work[MAX_PATH];
        static wchar_t cmd[4 * MAX_PATH + 256];
        GetSystemDirectoryW(sys, MAX_PATH);
        swprintf(ps, MAX_PATH, L"%s\\WindowsPowerShell\\v1.0\\powershell.exe", sys);
        swprintf(status, MAX_PATH, L"%scsl-telegram-status.txt", tmp);
        swprintf(work, MAX_PATH, L"%scsl-telegram-data", tmp);
        DeleteFileW(status);
        swprintf(cmd, 4 * MAX_PATH + 256, L"\"%s\" -NoProfile -ExecutionPolicy Bypass -STA -File \"%s\\telegram_login.ps1\" \"%s\" \"%s\" \"%s\" \"%s\"",
                 ps, g_fixdir, tg, work, outw, status);
        STARTUPINFOW si = { sizeof si };
        PROCESS_INFORMATION pi;
        if (CreateProcessW(ps, cmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi)) {
            CloseHandle(pi.hThread);
            if (WaitForSingleObject(pi.hProcess, 300000) != WAIT_OBJECT_0) TerminateProcess(pi.hProcess, 1);
            CloseHandle(pi.hProcess);
        }
        char line[512] = "";
        FILE *f = _wfopen(status, L"rb");
        if (f) { if (!fgets(line, sizeof line, f)) line[0] = 0; fclose(f); }
        unsigned long pid = 0;
        long long hw = 0;
        if (sscanf(line, "READY %lu %lld", &pid, &hw) == 2 && pid != 0 && IsWindow((HWND)(INT_PTR)hw)) tg_w = (HWND)(INT_PTR)hw;
        else snprintf(tg_why, sizeof tg_why, "Telegram Desktop: %s", line[0] ? line : "the sign-in script gave no status");
        wchar_t lg[MAX_PATH];
        swprintf(lg, MAX_PATH, L"%s\\telegram-login.log", outw);
        printf("  Telegram sign-in log:\n");
        print_file(lg);
    }

    if (!csl_start()) { fprintf(stderr, "LangSwitch.exe did not start\n"); csl_stop(); return 1; }
    printf("LangSwitch.exe started (Smart Suggestions on)\n");
    pump(800);

    if (tg_w) {
        rapp a = { "Telegram Desktop", "composer", NULL, false, true };
        a.w = tg_w;
        ra_run(&a, "app-telegram");
    } else {
        printf("\n  == Telegram Desktop: NOT RUN (%s) ==\n", tg_why);
        NOT_RUN(tg_why);
        row *r = row_of("Telegram Desktop", "composer");
        r->r[CAP_MANUAL] = R_NOTRUN;
        snprintf(r->note, sizeof r->note, "%.150s", tg_why);
    }
    if (tg_found) kill_tree_name(L"Telegram.exe");

    /* VS Code: an untitled-like plain text file in the editor (code context) */
    wchar_t code[MAX_PATH];
    n = GetEnvironmentVariableW(L"CSL_VSCODE", code, MAX_PATH);
    bool code_found = n > 0 && n < MAX_PATH && GetFileAttributesW(code) != INVALID_FILE_ATTRIBUTES;
    printf("\nVS Code: %ls\n", code_found ? code : L"(CSL_VSCODE not set)");
    if (code_found) {
        wchar_t data[MAX_PATH], ext[MAX_PATH], dir[MAX_PATH], file[MAX_PATH], set[MAX_PATH];
        static wchar_t cmd[6 * MAX_PATH];
        swprintf(data, MAX_PATH, L"%scsl-vscode-data", tmp);
        swprintf(ext, MAX_PATH, L"%scsl-vscode-ext", tmp);
        swprintf(dir, MAX_PATH, L"%scsl-vscode-files", tmp);
        CreateDirectoryW(data, NULL); CreateDirectoryW(ext, NULL); CreateDirectoryW(dir, NULL);
        swprintf(set, MAX_PATH, L"%s\\User", data);
        CreateDirectoryW(set, NULL);
        wcscat(set, L"\\settings.json");
        FILE *f = _wfopen(set, L"wb");
        if (f) {
            /* no completion popups or auto-closing that would add text of their own */
            fputs("{\"editor.quickSuggestions\":{\"other\":\"off\",\"comments\":\"off\",\"strings\":\"off\"},\"editor.wordBasedSuggestions\":\"off\","
                  "\"editor.suggestOnTriggerCharacters\":false,\"editor.acceptSuggestionOnEnter\":\"off\",\"editor.autoClosingBrackets\":\"never\","
                  "\"editor.autoClosingQuotes\":\"never\",\"workbench.startupEditor\":\"none\",\"telemetry.telemetryLevel\":\"off\","
                  "\"update.mode\":\"none\",\"security.workspace.trust.enabled\":false,\"workbench.tips.enabled\":false,"
                  "\"editor.unicodeHighlight.ambiguousCharacters\":false,\"editor.unicodeHighlight.invisibleCharacters\":false,"
                  /* Copy with nothing selected copies nothing (by default VS Code copies the whole line) */
                  "\"editor.emptySelectionClipboard\":false,"
                  /* Monaco gives its text to UI Automation only in screen reader mode; with the default
                     (auto) the editor exposes an empty text, and CSL refuses (run 47214600785) */
                  "\"editor.accessibilitySupport\":\"on\",\"workbench.secondarySideBar.defaultVisibility\":\"hidden\",\"chat.disableAIFeatures\":true}", f);
            fclose(f);
        }
        swprintf(file, MAX_PATH, L"%s\\note.txt", dir);
        f = _wfopen(file, L"wb");
        if (f) fclose(f);
        swprintf(cmd, 6 * MAX_PATH, L"\"%s\" --user-data-dir \"%s\" --extensions-dir \"%s\" --disable-extensions --skip-release-notes "
                 L"--skip-welcome --disable-workspace-trust --new-window \"%s\"", code, data, ext, file);
        PROCESS_INFORMATION pi;
        HWND w = NULL;
        if (launch(code, cmd, &pi)) {
            pump(12000);
            w = top_of(pi.dwProcessId, 30000);
            CloseHandle(pi.hProcess);
        }
        if (w) {
            make_foreground(w);
            pump(1000);
            rapp a = { "VS Code 1.106.3", "editor", NULL, true, true };
            a.w = w;
            ra_run(&a, "app-vscode");
        } else { printf("  VS Code showed no window\n"); CHECK(w != NULL); }
        kill_tree_name(L"Code.exe");
    } else { NOT_RUN("VS Code is not installed (CSL_VSCODE)"); row_of("VS Code", "editor")->r[CAP_MANUAL] = R_NOTRUN; }

    /* Notepad (Windows Server 2022: the classic Win32 Edit control) */
    {
        wchar_t win[MAX_PATH], np[MAX_PATH];
        static wchar_t cmd[MAX_PATH + 8];
        if (!GetWindowsDirectoryW(win, MAX_PATH)) wcscpy(win, L"C:\\Windows");
        swprintf(np, MAX_PATH, L"%s\\notepad.exe", win);
        swprintf(cmd, MAX_PATH + 8, L"\"%s\"", np);
        PROCESS_INFORMATION pi;
        HWND w = NULL;
        if (GetFileAttributesW(np) != INVALID_FILE_ATTRIBUTES && launch(np, cmd, &pi)) {
            w = top_of(pi.dwProcessId, 15000);
            pump(800);
            if (w) { rapp a = { "Notepad", "Edit", NULL, false, true }; a.w = w; ra_run(&a, "app-notepad"); }
            else { printf("  Notepad showed no window\n"); CHECK(w != NULL); }
            TerminateProcess(pi.hProcess, 0);
            CloseHandle(pi.hProcess);
        } else { NOT_RUN("Notepad is not available"); row_of("Notepad", "Edit")->r[CAP_MANUAL] = R_NOTRUN; }
    }

    write_matrix();
    csl_stop();
    printf("\n%d not run\n", g_not_run);
    printf("check accounting: %d run + %d blocked = %d planned\n", ls_t_run, g_blocked, ls_t_run + g_blocked);
    return TEST_SUMMARY();
}

int wmain(int argc, wchar_t **argv) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    static char out[MAX_PATH];
    if (argc < 4) { fprintf(stderr, "usage: test_browser <LangSwitch.exe> <fixtures dir> <evidence dir> [desktop|firefox|electron|application]\n"); return 2; }
    g_desktop = argc > 4 && !wcscmp(argv[4], L"desktop");
    g_firefox = g_firefox_m = argc > 4 && !wcscmp(argv[4], L"firefox");
    g_electron = g_electron_m = argc > 4 && !wcscmp(argv[4], L"electron");
    g_realapp_m = argc > 4 && !wcscmp(argv[4], L"application");
    g_app = argv[1];
    g_fixdir = argv[2];
    WideCharToMultiByte(CP_UTF8, 0, argv[3], -1, out, MAX_PATH, NULL, NULL);
    g_out = out;
    g_en = LoadKeyboardLayoutW(L"00000409", KLF_NOTELLSHELL);
    g_fa = LoadKeyboardLayoutW(L"00000429", KLF_NOTELLSHELL);
    if (!g_en || !g_fa) { fprintf(stderr, "cannot load the test keyboard layouts\n"); return 77; }

    if (g_realapp_m) return realapp_main();
    if (g_desktop) return desktop_main();
    if (g_firefox) return firefox_main();
    if (g_electron) return electron_main();

    browser chrome = { "Chrome", L"chrome.exe" }, edge = { "Edge", L"msedge.exe" }, chrome_forced = { "Chrome", L"chrome.exe" };
    chrome.found = app_path(L"chrome.exe", chrome.exe);
    edge.found = app_path(L"msedge.exe", edge.exe);
    chrome_forced = chrome;
    chrome_forced.forced = true;
    wchar_t tmp[MAX_PATH];
    GetTempPathW(MAX_PATH, tmp);
    swprintf(chrome.profile, MAX_PATH, L"%scsl-fx-chrome", tmp);
    swprintf(chrome_forced.profile, MAX_PATH, L"%scsl-fx-chrome-a11y", tmp);
    swprintf(edge.profile, MAX_PATH, L"%scsl-fx-edge", tmp);
    printf("Chrome: %ls\nEdge: %ls\n", chrome.found ? chrome.exe : L"(not installed)", edge.found ? edge.exe : L"(not installed)");

    if (!csl_start()) { fprintf(stderr, "LangSwitch.exe did not start\n"); csl_stop(); return 1; }
    printf("LangSwitch.exe started (Smart Suggestions on)\n");
    pump(800);

    if (chrome.found) {
        run_browser(&chrome, true); idle_with_browser(&chrome); steady_state(&chrome); browser_quit(&chrome);
        pump(2000);
        DWORD h = 0;
        GetProcessHandleCount(g_csl.hProcess, &h);
        printf("    CSL handles after Chrome quit: %lu\n", h);
    }
    else { NOT_RUN("Google Chrome is not installed"); row_of("Chrome", "all")->r[CAP_MANUAL] = R_NOTRUN; }
    if (edge.found) {
        run_browser(&edge, true); idle_with_browser(&edge); steady_state(&edge); browser_quit(&edge);
        pump(2000);
        DWORD h = 0;
        GetProcessHandleCount(g_csl.hProcess, &h);
        printf("    CSL handles after Edge quit: %lu\n", h);
    }
    else { NOT_RUN("Microsoft Edge is not installed"); row_of("Edge", "all")->r[CAP_MANUAL] = R_NOTRUN; }
    if (chrome_forced.found) { run_browser(&chrome_forced, false); browser_quit(&chrome_forced); }

    if (g_time.manual_n) {
        double sum = 0, mx = 0;
        for (int i = 0; i < g_time.manual_n; i++) { sum += g_time.manual_ms[i]; if (g_time.manual_ms[i] > mx) mx = g_time.manual_ms[i]; }
        printf("\n  manual correction latency (shortcut -> text verified on the page): mean %.0f ms, max %.0f ms over %d corrections\n",
               sum / g_time.manual_n, mx, g_time.manual_n);
    }
    if (g_time.apply_n) {
        double sum = 0, mx = 0;
        for (int i = 0; i < g_time.apply_n; i++) { sum += g_time.apply_ms[i]; if (g_time.apply_ms[i] > mx) mx = g_time.apply_ms[i]; }
        printf("  suggestion apply latency (click -> text verified on the page): mean %.0f ms, max %.0f ms over %d\n",
               sum / g_time.apply_n, mx, g_time.apply_n);
    }
    write_matrix();
    csl_stop();
    printf("\n%d not run\n", g_not_run);
    /* planned = run + blocked: equal on every run with the same browsers installed */
    printf("check accounting: %d run + %d blocked = %d planned\n", ls_t_run, g_blocked, ls_t_run + g_blocked);
    return TEST_SUMMARY();
}
