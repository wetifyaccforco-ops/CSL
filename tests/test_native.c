/*
 * Native integration tests: real windows, real keyboard layouts, separate
 * processes, the real LangSwitch.exe. No mocked Windows APIs.
 *
 *   test_native [path\to\LangSwitch.exe] [output dir]
 *   test_native --target <title> [--reject]     (child: a window with an edit box)
 *
 * Tests that need an interactive desktop (foreground changes, SendInput) are
 * reported as NOT RUN when the desktop does not allow them, never as passed.
 * Measurements (latency, memory, CPU, startup) are printed as measured.
 */
#include "ls_win.h"
#include "ls_test.h"

#include <cui/cui_render.h>
#include <commctrl.h>
#include <dwmapi.h>
#include <psapi.h>
#include <shellapi.h>
#include <stdlib.h>

#define TARGET_CLASS L"LangSwitch.TestTarget"

/* ======================================================================
 * Child process: a plain window with a focused edit control.
 * ====================================================================== */

static bool g_reject;
static HWND g_edit;
static LONG g_down, g_up, g_drag_moves;     /* --under: input that reached this window */
static LONG g_mdown, g_mup, g_rdown, g_rup, g_dbl;

static LRESULT CALLBACK target_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_LBUTTONDOWN: g_down++; SetCapture(hwnd); return 0;
    case WM_LBUTTONUP: g_up++; ReleaseCapture(); return 0;
    case WM_NCLBUTTONDOWN: g_down++; break;    /* any press that reaches this window counts */
    case WM_NCLBUTTONUP: g_up++; break;
    case WM_MOUSEMOVE: if (wp & MK_LBUTTON) g_drag_moves++; return 0;
    case WM_APP: return g_down;
    case WM_APP + 1: return g_up;
    case WM_APP + 2: return g_drag_moves;
    case WM_APP + 3: g_down = g_up = g_drag_moves = g_mdown = g_mup = g_rdown = g_rup = g_dbl = 0; return 0;
    case WM_MBUTTONDOWN: g_mdown++; return 0;     /* middle click: closes a browser tab */
    case WM_MBUTTONUP: g_mup++; return 0;
    case WM_RBUTTONDOWN: g_rdown++; return 0;
    case WM_RBUTTONUP: g_rup++; return 0;
    case WM_LBUTTONDBLCLK: g_dbl++; g_down++; SetCapture(hwnd); return 0;
    case WM_APP + 4: return g_mdown * 1000 + g_mup;
    case WM_APP + 5: return g_rdown * 1000 + g_rup;
    case WM_APP + 6: return g_dbl;
    case WM_INPUTLANGCHANGEREQUEST:
        if (g_reject) return 0;                  /* refuses every request */
        break;
    case WM_SETFOCUS:
        SetFocus(g_edit);
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

static LRESULT CALLBACK edit_subclass(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR ref) {
    (void)id; (void)ref;
    if (msg == WM_INPUTLANGCHANGEREQUEST && g_reject) return 0;
    return DefSubclassProc(hwnd, msg, wp, lp);
}

static int run_target(const wchar_t *title, const wchar_t *mode) {
    g_reject = mode && !wcscmp(mode, L"--reject");
    DWORD estyle = WS_CHILD | WS_VISIBLE | WS_BORDER | ES_MULTILINE | ES_AUTOVSCROLL | WS_VSCROLL;
    if (mode && !wcscmp(mode, L"--password")) estyle = WS_CHILD | WS_VISIBLE | WS_BORDER | ES_PASSWORD | ES_AUTOHSCROLL;
    if (mode && !wcscmp(mode, L"--readonly")) estyle |= ES_READONLY;
    HINSTANCE inst = GetModuleHandleW(NULL);
    WNDCLASSEXW wc = { sizeof wc };
    wc.lpfnWndProc = target_proc;
    wc.hInstance = inst;
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    wc.lpszClassName = TARGET_CLASS;
    wc.style = CS_DBLCLKS;
    RegisterClassExW(&wc);
    HWND w;
    if (mode && !wcscmp(mode, L"--under")) {
        /* an application window whose clickable top edge lies under the island (like browser tabs) */
        RECT wa;
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
        int ww = 900, x = (wa.left + wa.right - ww) / 2;
        /* no border: the strip under the island is client area, like a browser's tab strip */
        w = CreateWindowExW(0, TARGET_CLASS, title, WS_POPUP | WS_VISIBLE, x, wa.top, ww, 300, NULL, NULL, inst, NULL);
        estyle = WS_CHILD | WS_VISIBLE | WS_BORDER | ES_MULTILINE;
        g_edit = CreateWindowExW(0, L"EDIT", L"", estyle, 20, 160, ww - 40, 120, w, (HMENU)1, inst, NULL);
        SetWindowSubclass(g_edit, edit_subclass, 1, 0);
        ShowWindow(w, SW_SHOW);
        SetForegroundWindow(w);
        SetFocus(g_edit);
        MSG m;
        while (GetMessageW(&m, NULL, 0, 0) > 0) { TranslateMessage(&m); DispatchMessageW(&m); }
        return 0;
    }
    w = CreateWindowExW(0, TARGET_CLASS, title, WS_OVERLAPPEDWINDOW | WS_VISIBLE, 200, 200, 500, 300, NULL, NULL, inst, NULL);
    const wchar_t *cls = L"EDIT";
    if (mode && (!wcscmp(mode, L"--richedit") || !wcscmp(mode, L"--d2d"))) {
        LoadLibraryW(L"msftedit.dll");
        cls = !wcscmp(mode, L"--d2d") ? L"RichEditD2DPT" : L"RICHEDIT50W";
    }
    g_edit = CreateWindowExW(0, cls, L"", estyle, 10, 10, 460, 220, w, (HMENU)1, inst, NULL);
    if (!g_edit) return 3;                       /* the class is not available here */
    SetWindowSubclass(g_edit, edit_subclass, 1, 0);
    ShowWindow(w, SW_SHOW);
    SetForegroundWindow(w);
    SetFocus(g_edit);
    MSG m;
    while (GetMessageW(&m, NULL, 0, 0) > 0) { TranslateMessage(&m); DispatchMessageW(&m); }
    return 0;
}

/* ======================================================================
 * Parent helpers
 * ====================================================================== */

static const char *g_out;
static int g_not_run = 0;

#define NOT_RUN(name, why) do { (void)(name); g_not_run++; SKIP_TEST(why); } while (0)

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

typedef struct child { PROCESS_INFORMATION pi; HWND hwnd; } child;

static bool start_child_mode(child *c, const wchar_t *title, const wchar_t *mode);
static bool start_child(child *c, const wchar_t *title, bool reject) {
    return start_child_mode(c, title, reject ? L"--reject" : NULL);
}

static bool start_child_mode(child *c, const wchar_t *title, const wchar_t *mode) {
    memset(c, 0, sizeof *c);
    wchar_t exe[MAX_PATH], cmd[MAX_PATH * 2];
    GetModuleFileNameW(NULL, exe, MAX_PATH);
    swprintf(cmd, MAX_PATH * 2, L"\"%s\" --target \"%s\" %s", exe, title, mode ? mode : L"");
    STARTUPINFOW si = { sizeof si };
    if (!CreateProcessW(exe, cmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &c->pi)) return false;
    CloseHandle(c->pi.hThread);           /* only the process handle is kept */
    c->pi.hThread = NULL;
    AllowSetForegroundWindow(c->pi.dwProcessId);
    WaitForInputIdle(c->pi.hProcess, 5000);
    for (int i = 0; i < 200 && !c->hwnd; i++) { c->hwnd = FindWindowW(TARGET_CLASS, title); if (!c->hwnd) Sleep(10); }
    return c->hwnd != NULL;
}

static void stop_child(child *c) {
    if (c->hwnd && IsWindow(c->hwnd)) PostMessageW(c->hwnd, WM_CLOSE, 0, 0);
    if (c->pi.hProcess) {
        if (WaitForSingleObject(c->pi.hProcess, 3000) != WAIT_OBJECT_0) TerminateProcess(c->pi.hProcess, 1);
        CloseHandle(c->pi.hProcess);
    }
    memset(c, 0, sizeof *c);
}

/* Puts a window in the foreground the way a user click would. */
static bool make_foreground(HWND w) {
    for (int i = 0; i < 20; i++) {
        if (GetForegroundWindow() == w) return true;
        /* A synthetic key press lets this process move the foreground (documented
         * SetForegroundWindow rule: the last input event came from this process).
         * F24 rather than Alt: a lone Alt would put the target in menu mode. */
        INPUT in[2];
        memset(in, 0, sizeof in);
        in[0].type = INPUT_KEYBOARD; in[0].ki.wVk = VK_F24;
        in[1].type = INPUT_KEYBOARD; in[1].ki.wVk = VK_F24; in[1].ki.dwFlags = KEYEVENTF_KEYUP;
        SendInput(2, in, sizeof in[0]);
        SetForegroundWindow(w);
        pump(50);
    }
    return GetForegroundWindow() == w;
}

static HKL find_loaded(const wchar_t *klid) {
    HKL h = LoadKeyboardLayoutW(klid, KLF_NOTELLSHELL);
    return h;
}

static bool wait_layout(DWORD thread, HKL want, double timeout_ms, double *elapsed) {
    double t0 = now_ms();
    for (;;) {
        if (ls_kb_thread_layout(thread) == want) { if (elapsed) *elapsed = now_ms() - t0; return true; }
        if (now_ms() - t0 > timeout_ms) { if (elapsed) *elapsed = now_ms() - t0; return false; }
        Sleep(1);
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

static UINT type_key(WORD vk) {
    INPUT in[2];
    memset(in, 0, sizeof in);
    WORD scan = (WORD)MapVirtualKeyW(vk, MAPVK_VK_TO_VSC);
    in[0].type = INPUT_KEYBOARD; in[0].ki.wVk = vk; in[0].ki.wScan = scan;
    in[1].type = INPUT_KEYBOARD; in[1].ki.wVk = vk; in[1].ki.wScan = scan; in[1].ki.dwFlags = KEYEVENTF_KEYUP;
    return SendInput(2, in, sizeof in[0]);
}

/* Saves a screen region as a 24-bit BMP (test evidence only; the app never captures the screen). */
static void save_screen(const char *name, int x, int y, int w, int h) {
    if (!g_out) return;
    HDC screen = GetDC(NULL), mem = CreateCompatibleDC(screen);
    BITMAPINFO bi;
    memset(&bi, 0, sizeof bi);
    bi.bmiHeader.biSize = sizeof bi.bmiHeader;
    bi.bmiHeader.biWidth = w; bi.bmiHeader.biHeight = -h;
    bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32; bi.bmiHeader.biCompression = BI_RGB;
    void *bits = NULL;
    HBITMAP dib = CreateDIBSection(mem, &bi, DIB_RGB_COLORS, &bits, NULL, 0);
    if (!dib || !bits) {
        if (dib) DeleteObject(dib);
        DeleteDC(mem);
        ReleaseDC(NULL, screen);
        return;
    }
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
    DeleteObject(dib);
    DeleteDC(mem);
    ReleaseDC(NULL, screen);
}

static COLORREF screen_px(int x, int y) {
    HDC s = GetDC(NULL);
    COLORREF c = GetPixel(s, x, y);
    ReleaseDC(NULL, s);
    return c;
}
static int color_dist(COLORREF a, COLORREF b) {
    return abs((int)GetRValue(a) - GetRValue(b)) + abs((int)GetGValue(a) - GetGValue(b)) + abs((int)GetBValue(a) - GetBValue(b));
}

/* ======================================================================
 * Tests
 * ====================================================================== */

static HKL g_en, g_fa, g_de, g_dvorak;

TEST(enumerate_and_label_layouts) {
    ls_layout_list l;
    ls_kb_enumerate(&l);
    CHECK(l.count >= 3);
    CHECK(ls_kb_index_of(&l, g_fa) >= 0);
    CHECK(ls_kb_index_of(&l, g_de) >= 0);
    int fa = ls_kb_index_of(&l, g_fa);
    if (fa >= 0) { CHECK_STR(l.items[fa].label, "FA"); CHECK(l.items[fa].name[0] != 0); }
    for (int i = 0; i < l.count; i++) {
        printf("    layout %d: %08llX %-6s %ls\n", i, (unsigned long long)(ULONG_PTR)l.items[i].hkl, l.items[i].label, l.items[i].name);
        for (int j = i + 1; j < l.count; j++) CHECK(strcmp(l.items[i].label, l.items[j].label) != 0);
    }
}

TEST(duplicate_language_layouts_stay_distinct) {
    if (!g_dvorak) { NOT_RUN("duplicate_language_layouts_stay_distinct", "US-Dvorak could not be loaded"); return; }
    ls_layout_list l;
    ls_kb_enumerate(&l);
    int a = ls_kb_index_of(&l, g_en), b = ls_kb_index_of(&l, g_dvorak);
    CHECK(a >= 0 && b >= 0 && a != b);
    if (a >= 0 && b >= 0) {
        CHECK(strcmp(l.items[a].label, l.items[b].label) != 0);
        CHECK(wcscmp(l.items[a].name, l.items[b].name) != 0);
        printf("    US: %s (%ls), Dvorak: %s (%ls)\n", l.items[a].label, l.items[a].name, l.items[b].label, l.items[b].name);
    }
}

TEST(dynamic_removal_and_addition) {
    ls_layout_list before, after, again;
    ls_kb_enumerate(&before);
    CHECK(UnloadKeyboardLayout(g_de));
    ls_kb_enumerate(&after);
    CHECK(!ls_kb_same_list(&before, &after));
    CHECK(ls_kb_index_of(&after, g_de) < 0);
    CHECK(after.count == before.count - 1);
    g_de = find_loaded(L"00000407");
    ls_kb_enumerate(&again);
    CHECK(ls_kb_index_of(&again, g_de) >= 0);
    CHECK(again.count == before.count);
}

TEST(invalid_targets_are_refused) {
    HWND w = CreateWindowExW(0, L"STATIC", L"", WS_POPUP, 0, 0, 1, 1, NULL, NULL, NULL, NULL);
    DestroyWindow(w);
    CHECK(ls_kb_request(w, g_fa) == LS_SWITCH_NO_TARGET);
    CHECK(ls_kb_request(NULL, g_fa) == LS_SWITCH_NO_TARGET);
    CHECK(ls_kb_thread_layout(0) == NULL);
}

TEST(switch_foreground_app_and_keep_typing) {
    child c;
    CHECK(start_child(&c, L"LangSwitch target A", false));
    if (!make_foreground(c.hwnd)) { NOT_RUN("switch_foreground_app_and_keep_typing", "no interactive foreground"); stop_child(&c); return; }
    pump(100);
    ls_kb_target t = ls_kb_query();
    /* the child focuses its edit control right after it is shown: wait for that, not for a fixed time */
    for (int i = 0; i < 50 && (!t.valid || t.focus == c.hwnd || !t.focus); i++) { pump(20); t = ls_kb_query(); }
    CHECK(t.valid);
    CHECK(t.top == c.hwnd);
    CHECK(t.process == c.pi.dwProcessId);
    CHECK(t.thread == c.pi.dwThreadId);
    CHECK(t.focus != c.hwnd);                       /* the edit control */
    /* start from English, then ask for Persian */
    ls_kb_request(t.top, g_en);
    CHECK(wait_layout(t.thread, g_en, 1000, NULL));
    double ms = 0;
    CHECK(ls_kb_request(t.top, g_fa) == LS_SWITCH_SENT);
    bool ok = wait_layout(t.thread, g_fa, 1000, &ms);
    CHECK(ok);
    printf("    switch verified in %.1f ms\n", ms);
    CHECK(ms < 200);
    CHECK(GetForegroundWindow() == c.hwnd);
    /* The user keeps typing without clicking: 'A' becomes a Persian letter. */
    pump(100);
    GUITHREADINFO gi = { sizeof gi };
    GetGUIThreadInfo(c.pi.dwThreadId, &gi);
    UINT sent = type_key('A');
    DWORD err = GetLastError();
    pump(300);
    wchar_t text[16] = L"";
    SendMessageTimeoutW(GetDlgItem(c.hwnd, 1), WM_GETTEXT, 16, (LPARAM)text, SMTO_ABORTIFHUNG, 1000, NULL);
    printf("    typed text: U+%04X (SendInput %u, error %lu, focus %p, edit %p, fg %p)\n", (unsigned)text[0], sent, err,
           (void *)gi.hwndFocus, (void *)GetDlgItem(c.hwnd, 1), (void *)GetForegroundWindow());
    CHECK(text[0] == 0x0634);                       /* ARABIC LETTER SHEEN: 'A' on the Persian layout */
    ls_kb_query();
    stop_child(&c);
}

TEST(per_application_layouts_follow_foreground) {
    child a, b;
    CHECK(start_child(&a, L"LangSwitch target B1", false));
    CHECK(start_child(&b, L"LangSwitch target B2", false));
    pump(300);                         /* let B's own activation finish before taking the foreground */
    if (!make_foreground(a.hwnd)) { NOT_RUN("per_application_layouts_follow_foreground", "no interactive foreground"); stop_child(&a); stop_child(&b); return; }
    ls_kb_request(a.hwnd, g_de);
    CHECK(wait_layout(a.pi.dwThreadId, g_de, 1000, NULL));
    make_foreground(a.hwnd);
    ls_kb_target ta0 = ls_kb_query();
    CHECK(ta0.top == a.hwnd);
    CHECK(ta0.hkl == g_de);
    if (make_foreground(b.hwnd)) {
        ls_kb_request(b.hwnd, g_fa);
        wait_layout(b.pi.dwThreadId, g_fa, 1000, NULL);
        ls_kb_target t = ls_kb_query();
        CHECK(t.top == b.hwnd);
        CHECK(t.hkl == g_fa);
        /* Whether A kept German depends on "Let me use a different input method
         * for each app window"; either way detection reads A's own thread. */
        if (make_foreground(a.hwnd)) {
            ls_kb_target ta = ls_kb_query();
            CHECK(ta.top == a.hwnd);
            CHECK(ta.hkl == ls_kb_thread_layout(a.pi.dwThreadId));
            printf("    A shows %08llX after returning (per-app setting decides)\n", (unsigned long long)(ULONG_PTR)ta.hkl);
        }
    }
    stop_child(&a);
    stop_child(&b);
}

TEST(rejected_switch_keeps_real_state) {
    child c;
    CHECK(start_child(&c, L"LangSwitch target R", true));
    if (!make_foreground(c.hwnd)) { NOT_RUN("rejected_switch_keeps_real_state", "no interactive foreground"); stop_child(&c); return; }
    pump(100);
    ls_kb_target t = ls_kb_query();
    HKL before = t.hkl;
    HKL want = before == g_fa ? g_de : g_fa;
    CHECK(ls_kb_request(t.top, want) == LS_SWITCH_SENT);   /* posting succeeds... */
    CHECK(!wait_layout(t.thread, want, 600, NULL));         /* ...the switch does not */
    CHECK(ls_kb_query().hkl == before);                     /* verified state is unchanged */
    stop_child(&c);
}

static bool g_overlay_clicked;
static LRESULT CALLBACK overlay_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_MOUSEACTIVATE) return MA_NOACTIVATE;
    if (msg == WM_LBUTTONDOWN) g_overlay_clicked = true;
    return DefWindowProcW(hwnd, msg, wp, lp);
}

TEST(overlay_window_does_not_take_focus) {
    child c;
    CHECK(start_child(&c, L"LangSwitch target O", false));
    if (!make_foreground(c.hwnd)) { NOT_RUN("overlay_window_does_not_take_focus", "no interactive foreground"); stop_child(&c); return; }
    pump(100);

    /* The real overlay code with the real capsule drawn by CUI. */
    cui_sw_renderer *sw = cui_sw_create();
    cui_ctx *ui = cui_create(&(cui_ctx_desc){ .renderer = cui_sw_iface(sw), .no_default_fonts = true });
    cui_font font = cui_font_load_file(ui, "C:\\Windows\\Fonts\\seguisb.ttf");
    CHECK(font >= 0);
    ls_overlay o;
    CHECK(ls_overlay_create(&o, GetModuleHandleW(NULL), overlay_proc, NULL));
    ls_appearance ap;
    ls_appearance_init();
    ls_appearance_read(&ap);
    printf("    accent %02X%02X%02X (WinRT: %s), dark: %d, high contrast: %d, reduced motion: %d\n",
           ap.accent.r, ap.accent.g, ap.accent.b, ap.accent_from_winrt ? "yes" : "no", ap.dark, ap.high_contrast, ap.reduced_motion);
    CHECK(ap.accent_from_winrt);
    ls_view v;
    memset(&v, 0, sizeof v);
    v.count = 2; v.labels[0] = "EN"; v.labels[1] = "FA"; v.active = 0; v.font = font;
    v.palette = ls_appearance_palette(&ap);
    float cw, ch;
    ls_ui_canvas_size(ui, &v, &cw, &ch);
    ls_island isl;
    ls_island_init(&isl);
    cui_set_viewport(ui, cw, ch, 1.0f);
    cui_begin_frame(ui, 0);
    ls_frame_result fr = ls_ui_frame(ui, &v, &isl, true);
    cui_end_frame(ui);
    const cui_draw_data *dd = cui_get_draw_data(ui);
    CHECK(ls_overlay_resize_bitmap(&o, dd->width_px, dd->height_px));
    cui_sw_render(sw, dd, o.bits, o.w, o.h, o.w * 4, CUI_SW_BGRA);
    CHECK(ls_overlay_set_region(&o, fr.island.x, fr.island.w, fr.island.h, fr.island_radius));
    CHECK(ls_overlay_present(&o, 300, 120, 255));
    ls_overlay_show(&o, true);
    pump(100);

    LONG_PTR ex = GetWindowLongPtrW(o.hwnd, GWL_EXSTYLE);
    CHECK((ex & WS_EX_TOOLWINDOW) != 0);           /* no taskbar button, no Alt+Tab */
    CHECK((ex & WS_EX_NOACTIVATE) != 0);
    CHECK((ex & WS_EX_TOPMOST) != 0);
    CHECK((ex & WS_EX_LAYERED) != 0);
    CHECK((ex & WS_EX_APPWINDOW) == 0);
    CHECK((ex & WS_EX_TRANSPARENT) != 0);           /* created click-through (idle) */
    CHECK(GetWindow(o.hwnd, GW_OWNER) == NULL);
    CHECK(GetForegroundWindow() == c.hwnd);        /* showing it took nothing */
    {
        POINT in0 = { 300 + o.w / 2, 120 + 12 };
        CHECK(WindowFromPoint(in0) != o.hwnd);      /* idle: not hit tested at all */
    }
    ls_overlay_set_click_through(&o, false);       /* opened on purpose: takes input in its region */
    CHECK((GetWindowLongPtrW(o.hwnd, GWL_EXSTYLE) & WS_EX_TRANSPARENT) == 0);

    /* Inside the collapsed island the overlay is hit; the transparent rest of
     * the window (left of the island, its rounded corner) is not. */
    POINT inside = { 300 + o.w / 2, 120 + 12 }, corner = { 300, 120 };
    POINT island_corner = { 300 + (LONG)fr.island.x + 1, 120 + (LONG)fr.island.h - 2 };
    CHECK(WindowFromPoint(island_corner) != o.hwnd);
    CHECK(WindowFromPoint(inside) == o.hwnd);
    CHECK(WindowFromPoint(corner) != o.hwnd);

    GUITHREADINFO before = { sizeof before };
    GetGUIThreadInfo(c.pi.dwThreadId, &before);
    g_overlay_clicked = false;
    click_at(inside.x, inside.y);
    pump(200);
    CHECK(g_overlay_clicked);                       /* the overlay receives the click */
    CHECK(GetForegroundWindow() == c.hwnd);         /* the app keeps the foreground */
    GUITHREADINFO after = { sizeof after };
    GetGUIThreadInfo(c.pi.dwThreadId, &after);
    CHECK(after.hwndFocus == before.hwndFocus);     /* and its keyboard focus */
    CHECK(after.hwndFocus == GetDlgItem(c.hwnd, 1));
    save_screen("native-overlay-test", 280, 100, o.w + 40, o.h + 40);

    ls_overlay_destroy(&o);
    cui_destroy(ui);
    cui_sw_destroy(sw);
    stop_child(&c);
}

TEST(startup_registration_roundtrip) {
    const wchar_t *name = L"LangSwitch.Test";
    ls_startup_set_named(name, false);
    CHECK(!ls_startup_enabled_named(name));
    CHECK(ls_startup_set_named(name, true));
    CHECK(ls_startup_enabled_named(name));
    wchar_t value[MAX_PATH * 2];
    DWORD bytes = sizeof value;
    CHECK(RegGetValueW(HKEY_CURRENT_USER, LS_RUN_KEY, name, RRF_RT_REG_SZ, NULL, value, &bytes) == ERROR_SUCCESS);
    CHECK(value[0] == L'"' && value[wcslen(value) - 1] == L'"');
    CHECK(ls_startup_set_named(name, false));
    CHECK(!ls_startup_enabled_named(name));
    CHECK(RegGetValueW(HKEY_CURRENT_USER, LS_RUN_KEY, name, RRF_RT_REG_SZ, NULL, value, &bytes) != ERROR_SUCCESS);
}

TEST(tray_icon_add_and_remove) {
    if (!FindWindowW(L"Shell_TrayWnd", NULL)) { NOT_RUN("tray_icon_add_and_remove", "no Explorer taskbar"); return; }
    HWND w = CreateWindowExW(WS_EX_TOOLWINDOW, L"STATIC", L"", WS_POPUP, 0, 0, 0, 0, NULL, NULL, NULL, NULL);
    HICON icon = LoadIconW(NULL, (LPCWSTR)IDI_APPLICATION);
    CHECK(ls_tray_add(w, icon));
    CHECK(ls_tray_add(w, icon));      /* second add (as after TaskbarCreated) updates it */
    ls_tray_remove(w);
    NOTIFYICONDATAW nid = { sizeof nid };
    nid.hWnd = w; nid.uID = 1;
    CHECK(!Shell_NotifyIconW(NIM_DELETE, &nid));   /* already gone */
    DestroyWindow(w);
}

/* ---- the real executable ---- */

static const wchar_t *g_app;

static bool launch_app(PROCESS_INFORMATION *pi) {
    wchar_t cmd[MAX_PATH * 2];
    swprintf(cmd, MAX_PATH * 2, L"\"%s\"", g_app);
    STARTUPINFOW si = { sizeof si };
    if (!CreateProcessW(g_app, cmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, pi)) return false;
    CloseHandle(pi->hThread);
    pi->hThread = NULL;
    return true;
}

static HWND find_overlay_of(DWORD pid) {
    HWND w = NULL;
    while ((w = FindWindowExW(NULL, w, LS_OVERLAY_CLASS, NULL)) != NULL) {
        DWORD p = 0;
        GetWindowThreadProcessId(w, &p);
        if (p == pid) return w;
    }
    return NULL;
}

static int idle_edge_check(HWND ov, const char *zoom_name);

TEST(real_app_lifecycle_and_measurements) {
    if (!g_app) { NOT_RUN("real_app_lifecycle_and_measurements", "LangSwitch.exe path not given"); return; }
    child c;
    CHECK(start_child(&c, L"LangSwitch target E", false));
    make_foreground(c.hwnd);
    ls_kb_request(c.hwnd, g_en);
    wait_layout(c.pi.dwThreadId, g_en, 1000, NULL);

    PROCESS_INFORMATION pi;
    memset(&pi, 0, sizeof pi);
    double t0 = now_ms();
    if (!launch_app(&pi)) { CHECK(!"LangSwitch.exe did not start"); stop_child(&c); return; }
    HWND ov = NULL;
    while (now_ms() - t0 < 5000) {
        ov = find_overlay_of(pi.dwProcessId);
        if (ov && IsWindowVisible(ov)) break;
        Sleep(2);
    }
    double startup = now_ms() - t0;
    CHECK(ov && IsWindowVisible(ov));
    printf("    startup to visible overlay: %.0f ms\n", startup);
    if (!ov) { TerminateProcess(pi.hProcess, 1); CloseHandle(pi.hProcess); stop_child(&c); return; }

    LONG_PTR ex = GetWindowLongPtrW(ov, GWL_EXSTYLE);
    CHECK((ex & (WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TOPMOST | WS_EX_LAYERED)) ==
          (WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TOPMOST | WS_EX_LAYERED));
    CHECK(GetForegroundWindow() != ov);
    RECT r;
    GetWindowRect(ov, &r);
    HMONITOR mon = MonitorFromWindow(ov, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi = { sizeof mi };
    GetMonitorInfoW(mon, &mi);
    int mid = (mi.rcWork.left + mi.rcWork.right) / 2;
    printf("    overlay at (%ld,%ld) %ldx%ld, work area center x %d\n", r.left, r.top, r.right - r.left, r.bottom - r.top, mid);
    CHECK(abs((int)((r.left + r.right) / 2) - mid) <= 1);   /* top-center */
    CHECK(r.top == mi.rcWork.top);                          /* attached to the top edge */

    /* second instance exits at once and leaves one overlay */
    PROCESS_INFORMATION pi2;
    memset(&pi2, 0, sizeof pi2);
    CHECK(launch_app(&pi2));
    if (pi2.hProcess) {
    CHECK(WaitForSingleObject(pi2.hProcess, 5000) == WAIT_OBJECT_0);
    DWORD code2 = 1;
    GetExitCodeProcess(pi2.hProcess, &code2);
    CHECK(code2 == 0);
    CloseHandle(pi2.hProcess);
    }
    CHECK(find_overlay_of(pi.dwProcessId) == ov);

    int w = r.right - r.left, h = r.bottom - r.top;
    /* Evidence captures start at the top edge the island hangs from. */
#define SHOT(name) save_screen(name, r.left - 24, r.top, w + 48, h + 16)
    SetCursorPos(mi.rcWork.left + 5, mi.rcWork.bottom - 5);
    pump(1500);
    SHOT("app-idle-en");
    {
        /* the compact indicator's curved edge, as composited on screen: partially
         * covered pixels between the accent and the desktop (antialiasing) */
        int aa = idle_edge_check(ov, "app-idle-en-edge-zoom");
        printf("    idle EN: %d antialiased pixels along the curved edge\n", aa);
        CHECK(aa >= 6);
    }
    /* idle: click-through, so the island is not even hit tested */
    POINT top_mid = { (r.left + r.right) / 2, r.top + 6 };
    CHECK(WindowFromPoint(top_mid) != ov);
    CHECK((GetWindowLongPtrW(ov, GWL_EXSTYLE) & WS_EX_TRANSPARENT) != 0);
    if (GetForegroundWindow() == c.hwnd) {
        /* external change while idle: the island shows FA and stays idle */
        ls_kb_request(c.hwnd, g_fa);
        wait_layout(c.pi.dwThreadId, g_fa, 1000, NULL);
        pump(250);
        SHOT("app-language-change-feedback-fa");   /* inside the 800 ms emphasis */
        CHECK(WindowFromPoint(top_mid) != ov);      /* the emphasis never takes input */
        pump(1000);
        SHOT("app-idle-fa");
        {
            int aa = idle_edge_check(ov, "app-idle-fa-edge-zoom");
            printf("    idle FA: %d antialiased pixels along the curved edge\n", aa);
            CHECK(aa >= 6);
        }
        CHECK(WindowFromPoint(top_mid) != ov);
        ls_kb_request(c.hwnd, g_en);
        wait_layout(c.pi.dwThreadId, g_en, 1000, NULL);
        pump(400);
    }
#undef SHOT

    /* idle cost over 10 seconds, after the pointer left */
    pump(1000);
    FILETIME c0, e0, k0, u0, k1, u1;
    GetProcessTimes(pi.hProcess, &c0, &e0, &k0, &u0);
    double w0 = now_ms();
    Sleep(10000);
    GetProcessTimes(pi.hProcess, &c0, &e0, &k1, &u1);
    double wall = now_ms() - w0;
    ULONGLONG cpu100ns = (((ULONGLONG)k1.dwHighDateTime << 32 | k1.dwLowDateTime) - ((ULONGLONG)k0.dwHighDateTime << 32 | k0.dwLowDateTime)) +
                         (((ULONGLONG)u1.dwHighDateTime << 32 | u1.dwLowDateTime) - ((ULONGLONG)u0.dwHighDateTime << 32 | u0.dwLowDateTime));
    SYSTEM_INFO si;
    GetSystemInfo(&si);
    double cpu_ms = (double)cpu100ns / 10000.0;
    double pct_total = cpu_ms / wall * 100.0 / (double)si.dwNumberOfProcessors;
    PROCESS_MEMORY_COUNTERS_EX pmc;
    memset(&pmc, 0, sizeof pmc);
    pmc.cb = sizeof pmc;
    GetProcessMemoryInfo(pi.hProcess, (PROCESS_MEMORY_COUNTERS *)&pmc, sizeof pmc);
    printf("    idle CPU over %.1f s: %.1f ms CPU = %.4f%% of total CPU (%lu logical processors)\n",
           wall / 1000.0, cpu_ms, pct_total, si.dwNumberOfProcessors);
    printf("    working set: %.2f MB (peak %.2f MB), private: %.2f MB\n", pmc.WorkingSetSize / 1048576.0,
           pmc.PeakWorkingSetSize / 1048576.0, pmc.PrivateUsage / 1048576.0);
    CHECK(pct_total < 0.1);
    CHECK(pmc.WorkingSetSize < 20u * 1024 * 1024);
    DWORD handles = 0;
    GetProcessHandleCount(pi.hProcess, &handles);
    printf("    handles: %lu, GDI objects: %lu, USER objects: %lu\n", handles,
           GetGuiResources(pi.hProcess, GR_GDIOBJECTS), GetGuiResources(pi.hProcess, GR_USEROBJECTS));

    /* graceful shutdown through the tray window (what Exit does) */
    HWND tray = NULL;
    while ((tray = FindWindowExW(NULL, tray, L"LangSwitch.Tray", NULL)) != NULL) {
        DWORD p = 0;
        GetWindowThreadProcessId(tray, &p);
        if (p == pi.dwProcessId) break;
    }
    CHECK(tray != NULL);
    if (tray) PostMessageW(tray, WM_CLOSE, 0, 0);
    CHECK(WaitForSingleObject(pi.hProcess, 5000) == WAIT_OBJECT_0);
    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    CHECK(code == 0);
    CHECK(find_overlay_of(pi.dwProcessId) == NULL);
    if (WaitForSingleObject(pi.hProcess, 0) != WAIT_OBJECT_0) TerminateProcess(pi.hProcess, 1);
    CloseHandle(pi.hProcess);
    stop_child(&c);
}


/* ======================================================================
 * Correction (Phase 02 / 03) on a native edit control in another process
 * ====================================================================== */

static const wchar_t *g_lexicon;

static HWND edit_of(child *c) { return GetDlgItem(c->hwnd, 1); }

static void edit_set(child *c, const wchar_t *text, int s, int e) {
    SendMessageW(edit_of(c), WM_SETTEXT, 0, (LPARAM)text);
    SendMessageW(edit_of(c), EM_SETSEL, (WPARAM)s, (LPARAM)e);
    SendMessageW(edit_of(c), EM_EMPTYUNDOBUFFER, 0, 0);
}

static int edit_get(child *c, wchar_t *buf, int cap) {
    return (int)SendMessageW(edit_of(c), WM_GETTEXT, (WPARAM)cap, (LPARAM)buf);
}

static ls_layout_list g_list;
static ls_fix g_fx;

static bool fix_ready(child *c, const wchar_t *name) {
    if (!start_child(c, name, false)) return false;
    pump(200);
    if (!make_foreground(c->hwnd)) return false;
    ls_kb_enumerate(&g_list);
    return true;
}

TEST(manual_correction_single_word_and_layout) {
    child c;
    if (!fix_ready(&c, L"LangSwitch fix 1")) { NOT_RUN("manual_correction_single_word_and_layout", "no interactive foreground"); stop_child(&c); return; }
    ls_kb_request(c.hwnd, g_en);
    wait_layout(c.pi.dwThreadId, g_en, 1000, NULL);
    edit_set(&c, L"before sghl after", 7, 11);
    double t0 = now_ms();
    ls_fix_manual(&g_fx, LS_LANG_FA, &g_list, g_en);
    double t_engine = now_ms() - t0;
    CHECK(g_fx.state == LS_FIX_READY);
    CHECK(g_fx.ed.kind == LS_EDITOR_WIN32_EDIT && g_fx.ed.editable && !g_fx.ed.password);
    t0 = now_ms();
    ls_replace_status st = ls_fix_apply(&g_fx);
    double t_replace = now_ms() - t0;
    CHECK(st == LS_REPLACE_OK);
    wchar_t buf[256];
    edit_get(&c, buf, 256);
    CHECK(wcscmp(buf, L"before \u0633\u0644\u0627\u0645 after") == 0);       /* only the selection changed */
    printf("    selection read + engine %.1f ms, verified replacement %.1f ms\n", t_engine, t_replace);
    CHECK(t_replace < 200);
    /* the transaction never applies twice */
    CHECK(ls_fix_apply(&g_fx) == LS_REPLACE_FAILED);
    edit_get(&c, buf, 256);
    CHECK(wcscmp(buf, L"before \u0633\u0644\u0627\u0645 after") == 0);
    /* the layout switch is its own, verified outcome */
    CHECK(ls_kb_request(c.hwnd, g_fx.target_hkl) == LS_SWITCH_SENT);
    CHECK(wait_layout(c.pi.dwThreadId, g_fa, 1000, NULL));
    CHECK(GetForegroundWindow() == c.hwnd);
    /* Instant Undo restores the text */
    HKL back = NULL;
    const char *why = "";
    CHECK(ls_fix_undo(&back, &why));
    edit_get(&c, buf, 256);
    CHECK(wcscmp(buf, L"before sghl after") == 0);
    CHECK(back == g_en || back == NULL);
    CHECK(!ls_fix_undo(&back, &why));                   /* one step only */
    stop_child(&c);
}

TEST(manual_correction_multiline_and_mixed) {
    child c;
    if (!fix_ready(&c, L"LangSwitch fix 2")) { NOT_RUN("manual_correction_multiline_and_mixed", "no interactive foreground"); stop_child(&c); return; }
    const wchar_t *text = L"keep this\r\nsghl lk\r\nnhvl thvsd ld k,dsl API\r\nand this";
    int s = 11, e = 11 + 7 + 2 + 23;          /* from "sghl" to the end of "API" */
    edit_set(&c, text, s, e);
    ls_fix_manual(&g_fx, LS_LANG_FA, &g_list, g_en);
    CHECK(g_fx.state == LS_FIX_READY);
    CHECK(g_fx.sel.len == e - s);
    CHECK(ls_fix_apply(&g_fx) == LS_REPLACE_OK);
    wchar_t buf[512];
    edit_get(&c, buf, 512);
    CHECK(wcscmp(buf, L"keep this\r\n\u0633\u0644\u0627\u0645 \u0645\u0646\r\n\u062F\u0627\u0631\u0645 \u0641\u0627\u0631\u0633\u06CC \u0645\u06CC\u200C\u0646\u0648\u06CC\u0633\u0645 API\r\nand this") == 0);
    /* the reverse direction on the same control */
    edit_set(&c, L"x \u0627\u062B\u0645\u0645\u062E \u0635\u062E\u0642\u0645\u06CC y", 2, 13);
    ls_fix_manual(&g_fx, LS_LANG_EN, &g_list, g_fa);
    CHECK(g_fx.state == LS_FIX_READY);
    CHECK(ls_fix_apply(&g_fx) == LS_REPLACE_OK);
    edit_get(&c, buf, 512);
    CHECK(wcscmp(buf, L"x hello world y") == 0);
    stop_child(&c);
}

TEST(manual_correction_refuses_unsafe_states) {
    child c;
    if (!fix_ready(&c, L"LangSwitch fix 3")) { NOT_RUN("manual_correction_refuses_unsafe_states", "no interactive foreground"); stop_child(&c); return; }
    wchar_t buf[256];
    /* empty selection */
    edit_set(&c, L"sghl", 4, 4);
    ls_fix_manual(&g_fx, LS_LANG_FA, &g_list, g_en);
    CHECK(g_fx.state == LS_FIX_NOTHING);
    /* nothing to convert */
    edit_set(&c, L"hello world", 0, 11);
    ls_fix_manual(&g_fx, LS_LANG_FA, &g_list, g_en);
    CHECK(g_fx.state == LS_FIX_NOTHING);
    /* the selection changes before the replacement */
    edit_set(&c, L"sghl lk", 0, 4);
    ls_fix_manual(&g_fx, LS_LANG_FA, &g_list, g_en);
    CHECK(g_fx.state == LS_FIX_READY);
    SendMessageW(edit_of(&c), EM_SETSEL, 0, 7);
    CHECK(ls_fix_apply(&g_fx) == LS_REPLACE_TARGET_CHANGED);
    edit_get(&c, buf, 256);
    CHECK(wcscmp(buf, L"sghl lk") == 0);
    /* the text changes (same selection range) */
    edit_set(&c, L"sghl lk", 0, 4);
    ls_fix_manual(&g_fx, LS_LANG_FA, &g_list, g_en);
    edit_set(&c, L"abcd lk", 0, 4);
    CHECK(ls_fix_apply(&g_fx) == LS_REPLACE_TARGET_CHANGED);
    edit_get(&c, buf, 256);
    CHECK(wcscmp(buf, L"abcd lk") == 0);
    /* focus moves to another application */
    edit_set(&c, L"sghl lk", 0, 7);
    ls_fix_manual(&g_fx, LS_LANG_FA, &g_list, g_en);
    child other;
    CHECK(start_child(&other, L"LangSwitch fix 3b", false));
    pump(200);
    make_foreground(other.hwnd);
    CHECK(ls_fix_apply(&g_fx) == LS_REPLACE_TARGET_CHANGED);
    edit_get(&c, buf, 256);
    CHECK(wcscmp(buf, L"sghl lk") == 0);
    wchar_t ob[64];
    CHECK(edit_get(&other, ob, 64) == 0);                /* nothing pasted elsewhere */
    stop_child(&other);
    stop_child(&c);

    /* password and read-only controls: declined before any text is read */
    child p;
    if (start_child_mode(&p, L"LangSwitch fix pw", L"--password")) {
        pump(200);
        make_foreground(p.hwnd);
        SendMessageW(GetDlgItem(p.hwnd, 1), WM_SETTEXT, 0, (LPARAM)L"sghl");
        SendMessageW(GetDlgItem(p.hwnd, 1), EM_SETSEL, 0, 4);
        ls_fix_manual(&g_fx, LS_LANG_FA, &g_list, g_en);
        CHECK(g_fx.state == LS_FIX_DECLINED && g_fx.ed.password);
        CHECK(g_fx.sel.len == 0 && g_fx.olen == 0);       /* nothing read */
        ls_prefs pr;
        memset(&pr, 0, sizeof pr);
        pr.smart = LS_SMART_SUGGEST;
        ls_fix_smart(&g_fx, &pr, &g_list, g_en);
        CHECK(g_fx.state == LS_FIX_DECLINED);
    }
    stop_child(&p);
    child r;
    if (start_child_mode(&r, L"LangSwitch fix ro", L"--readonly")) {
        pump(200);
        make_foreground(r.hwnd);
        SendMessageW(GetDlgItem(r.hwnd, 1), WM_SETTEXT, 0, (LPARAM)L"sghl");
        SendMessageW(GetDlgItem(r.hwnd, 1), EM_SETSEL, 0, 4);
        ls_fix_manual(&g_fx, LS_LANG_FA, &g_list, g_en);
        CHECK(g_fx.state == LS_FIX_DECLINED && g_fx.ed.readonly);
        wchar_t rb[16];
        SendMessageW(GetDlgItem(r.hwnd, 1), WM_GETTEXT, 16, (LPARAM)rb);   /* GetWindowText does not read other processes' controls */
        CHECK(wcscmp(rb, L"sghl") == 0);
    }
    stop_child(&r);
}

TEST(smart_suggestion_on_native_edit) {
    child c;
    if (!fix_ready(&c, L"LangSwitch smart 1")) { NOT_RUN("smart_suggestion_on_native_edit", "no interactive foreground"); stop_child(&c); return; }
    ls_prefs pr;
    memset(&pr, 0, sizeof pr);
    /* off: nothing observed */
    edit_set(&c, L"sghl lk nhvl thvsd ld k,dsl ", 28, 28);
    ls_fix_smart(&g_fx, &pr, &g_list, g_en);
    CHECK(g_fx.state == LS_FIX_DECLINED && g_fx.olen == 0);
    pr.smart = LS_SMART_SUGGEST;
    double t0 = now_ms();
    ls_fix_smart(&g_fx, &pr, &g_list, g_en);
    printf("    smart evaluation (read caret line + engine) %.1f ms\n", now_ms() - t0);
    CHECK(g_fx.state == LS_FIX_PREVIEW);
    CHECK(g_fx.span_start == 0 && g_fx.olen == 27);      /* one aggregated span */
    CHECK(wcscmp(g_fx.corrected, L"\u0633\u0644\u0627\u0645 \u0645\u0646 \u062F\u0627\u0631\u0645 \u0641\u0627\u0631\u0633\u06CC \u0645\u06CC\u200C\u0646\u0648\u06CC\u0633\u0645") == 0);
    /* suggestion mode never touches the text by itself */
    wchar_t buf[256];
    edit_get(&c, buf, 256);
    CHECK(wcscmp(buf, L"sghl lk nhvl thvsd ld k,dsl ") == 0);
    /* accepted: one replacement, caret back after the space */
    CHECK(ls_fix_apply(&g_fx) == LS_REPLACE_OK);
    edit_get(&c, buf, 256);
    CHECK(wcscmp(buf, L"\u0633\u0644\u0627\u0645 \u0645\u0646 \u062F\u0627\u0631\u0645 \u0641\u0627\u0631\u0633\u06CC \u0645\u06CC\u200C\u0646\u0648\u06CC\u0633\u0645 ") == 0);
    DWORD a = 0, b = 0;
    SendMessageW(edit_of(&c), EM_GETSEL, (WPARAM)&a, (LPARAM)&b);
    CHECK(a == b && a == (DWORD)wcslen(buf));
    /* stale: the text changed after the suggestion was built */
    edit_set(&c, L"hello sghl lk ", 14, 14);
    ls_fix_smart(&g_fx, &pr, &g_list, g_en);
    CHECK(g_fx.state == LS_FIX_PREVIEW);
    edit_set(&c, L"hello sghl xx ", 14, 14);
    CHECK(ls_fix_apply(&g_fx) == LS_REPLACE_TARGET_CHANGED);
    edit_get(&c, buf, 256);
    CHECK(wcscmp(buf, L"hello sghl xx ") == 0);
    /* mid-word: no suggestion while a word is being typed */
    edit_set(&c, L"sghl lk nhvl", 12, 12);
    SendMessageW(edit_of(&c), WM_SETTEXT, 0, (LPARAM)L"sghl lk nhvlx");
    SendMessageW(edit_of(&c), EM_SETSEL, 12, 12);
    ls_fix_smart(&g_fx, &pr, &g_list, g_en);
    CHECK(g_fx.state != LS_FIX_PREVIEW);
    /* correct text: nothing */
    edit_set(&c, L"hello world, this is fine ", 26, 26);
    ls_fix_smart(&g_fx, &pr, &g_list, g_en);
    CHECK(g_fx.state != LS_FIX_PREVIEW);
    /* paused for this application: nothing */
    wchar_t exe[64];
    ls_process_exe(c.pi.dwProcessId, exe, 64);
    ls_prefs_toggle_excluded(&pr, exe);
    edit_set(&c, L"sghl lk ", 8, 8);
    ls_fix_smart(&g_fx, &pr, &g_list, g_en);
    CHECK(g_fx.state == LS_FIX_DECLINED);
    stop_child(&c);
}

static int g_value_events;
static HWND g_watch;
static void CALLBACK watch_proc(HWINEVENTHOOK h, DWORD ev, HWND hwnd, LONG obj, LONG ch, DWORD th, DWORD t) {
    (void)h; (void)obj; (void)ch; (void)th; (void)t;
    if (hwnd == g_watch && (ev == EVENT_OBJECT_VALUECHANGE || (ev == EVENT_OBJECT_LOCATIONCHANGE && obj == OBJID_CARET))) g_value_events++;
}

TEST(edit_typing_produces_win_events) {
    child c;
    if (!fix_ready(&c, L"LangSwitch events")) { NOT_RUN("edit_typing_produces_win_events", "no interactive foreground"); stop_child(&c); return; }
    g_watch = edit_of(&c);
    g_value_events = 0;
    HWINEVENTHOOK hk = SetWinEventHook(EVENT_OBJECT_LOCATIONCHANGE, EVENT_OBJECT_VALUECHANGE, NULL, watch_proc, 0, 0, WINEVENT_OUTOFCONTEXT);
    INPUT in[2];
    memset(in, 0, sizeof in);
    in[0].type = in[1].type = INPUT_KEYBOARD;
    in[0].ki.wScan = in[1].ki.wScan = 's';
    in[0].ki.dwFlags = KEYEVENTF_UNICODE; in[1].ki.dwFlags = KEYEVENTF_UNICODE | KEYEVENTF_KEYUP;
    SendInput(2, in, sizeof in[0]);
    pump(300);
    UnhookWinEvent(hk);
    printf("    %d text/caret events for one typed character\n", g_value_events);
    CHECK(g_value_events > 0);
    stop_child(&c);
}

/* ---- correction through the real LangSwitch.exe ---- */

static void send_hotkey(WORD vk) {
    INPUT in[6];
    memset(in, 0, sizeof in);
    WORD keys[3] = { VK_CONTROL, VK_MENU, vk };
    for (int i = 0; i < 3; i++) { in[i].type = INPUT_KEYBOARD; in[i].ki.wVk = keys[i]; }
    for (int i = 0; i < 3; i++) { in[3 + i].type = INPUT_KEYBOARD; in[3 + i].ki.wVk = keys[2 - i]; in[3 + i].ki.dwFlags = KEYEVENTF_KEYUP; }
    SendInput(6, in, sizeof in[0]);
}

static void type_text(const wchar_t *s) {
    for (; *s; s++) {
        INPUT in[2];
        memset(in, 0, sizeof in);
        in[0].type = in[1].type = INPUT_KEYBOARD;
        in[0].ki.wScan = in[1].ki.wScan = *s;
        in[0].ki.dwFlags = KEYEVENTF_UNICODE; in[1].ki.dwFlags = KEYEVENTF_UNICODE | KEYEVENTF_KEYUP;
        SendInput(2, in, sizeof in[0]);
        pump(25);
    }
}

static bool wait_text(child *c, const wchar_t *want, double timeout, double *ms) {
    double t0 = now_ms();
    wchar_t buf[512];
    while (now_ms() - t0 < timeout) {
        edit_get(c, buf, 512);
        if (!wcscmp(buf, want)) { if (ms) *ms = now_ms() - t0; return true; }
        pump(5);
    }
    return false;
}

/* The island as Windows hit tests it: the window region's bounds, in screen
 * coordinates. The region must lie inside the window (it is what is visible). */
static bool island_box(HWND ov, RECT *screen) {
    RECT wr, box;
    if (!GetWindowRect(ov, &wr) || GetWindowRgnBox(ov, &box) == ERROR) return false;
    if (box.left < 0 || box.top < 0 || box.right > wr.right - wr.left || box.bottom > wr.bottom - wr.top) {
        printf("    region (%ld,%ld)-(%ld,%ld) is not inside the %ldx%ld window\n", box.left, box.top, box.right, box.bottom,
               wr.right - wr.left, wr.bottom - wr.top);
        return false;
    }
    screen->left = wr.left + box.left; screen->right = wr.left + box.right;
    screen->top = wr.top + box.top; screen->bottom = wr.top + box.bottom;
    return true;
}


/* Saves a screen region enlarged `zoom` times (nearest neighbour), so single
 * edge pixels are visible in the evidence. */
static void save_screen_zoom(const char *name, int x, int y, int w, int h, int zoom) {
    if (!g_out || w <= 0 || h <= 0 || zoom < 1) return;
    HDC screen = GetDC(NULL);
    int W = w * zoom, H = h * zoom;
    unsigned char *img = (unsigned char *)malloc((size_t)W * (size_t)H * 4);
    if (!img) { ReleaseDC(NULL, screen); return; }
    for (int yy = 0; yy < h; yy++)
        for (int xx = 0; xx < w; xx++) {
            COLORREF c = GetPixel(screen, x + xx, y + yy);
            for (int dy = 0; dy < zoom; dy++)
                for (int dx = 0; dx < zoom; dx++) {
                    unsigned char *o = img + (((size_t)(yy * zoom + dy) * W) + (size_t)(xx * zoom + dx)) * 4;
                    o[0] = GetBValue(c); o[1] = GetGValue(c); o[2] = GetRValue(c); o[3] = 255;
                }
        }
    ReleaseDC(NULL, screen);
    char path[MAX_PATH];
    snprintf(path, sizeof path, "%s\\%s.bmp", g_out, name);
    FILE *f = fopen(path, "wb");
    if (f) {
        BITMAPFILEHEADER fh;
        BITMAPINFOHEADER bh;
        memset(&fh, 0, sizeof fh);
        memset(&bh, 0, sizeof bh);
        bh.biSize = sizeof bh; bh.biWidth = W; bh.biHeight = -H; bh.biPlanes = 1; bh.biBitCount = 32; bh.biCompression = BI_RGB;
        fh.bfType = 0x4D42;
        fh.bfOffBits = sizeof fh + sizeof bh;
        fh.bfSize = fh.bfOffBits + (DWORD)((size_t)W * H * 4);
        fwrite(&fh, sizeof fh, 1, f);
        fwrite(&bh, sizeof bh, 1, f);
        fwrite(img, 4, (size_t)W * H, f);
        fclose(f);
    }
    free(img);
}

/* Counts the composited pixels along the lower curved edge of the idle
 * indicator whose color lies between the accent fill and the desktop behind
 * it (partial coverage), in the outer quarters of the lower half (clear of the
 * label), and saves an 8x crop of the indicator. */
static int idle_edge_check(HWND ov, const char *zoom_name) {
    RECT box;
    if (!island_box(ov, &box)) return -1;
    int w = box.right - box.left, h = box.bottom - box.top;
    COLORREF fill = screen_px((box.left + box.right) / 2, box.top + 2);
    int n = 0;
    for (int y = box.top + h / 2; y < box.bottom + 1; y++) {
        COLORREF bg_l = screen_px(box.left - 3, y), bg_r = screen_px(box.right + 2, y);
        for (int x = box.left - 1; x <= box.right; x++) {
            bool left = x < box.left + w / 4, right = x >= box.right - w / 4;
            if (!left && !right) continue;
            COLORREF c = screen_px(x, y), bg = left ? bg_l : bg_r;
            if (color_dist(c, fill) > 12 && color_dist(c, bg) > 12 && color_dist(fill, bg) > 40) n++;
        }
    }
    save_screen_zoom(zoom_name, box.left - 4, box.top, w + 8, h + 4, 8);
    return n;
}

/* ---- settings.ini for a test run (%LOCALAPPDATA%\CSL\settings.ini) ---- */

static char g_ini_backup[16384];
static DWORD g_ini_backup_len;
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

static void ini_backup(void) { g_ini_had = ini_read(g_ini_backup, sizeof g_ini_backup, &g_ini_backup_len); }

static void ini_restore(void) {
    wchar_t path[MAX_PATH * 2];
    if (!ls_store_path(path, MAX_PATH * 2)) return;
    if (g_ini_had) ini_write_text(g_ini_backup);
    else DeleteFileW(path);
}

/* Writes a settings file: the defaults with smart correction set as given. */
static void ini_with_smart(int mode) {
    ls_settings st;
    ls_settings_defaults(&st);
    st.smart_mode = mode;
    char text[8192];
    ls_settings_to_ini(&st, text, sizeof text);
    ini_write_text(text);
}

TEST(real_app_correction) {
    if (!g_app) { NOT_RUN("real_app_correction", "LangSwitch.exe path not given"); return; }
    /* Smart correction on (Suggestions), as the settings window would set it; restored afterwards. */
    ini_backup();
    ini_with_smart(1);

    child c;
    CHECK(start_child(&c, L"LangSwitch target C", false));
    pump(200);
    if (!make_foreground(c.hwnd)) { NOT_RUN("real_app_correction", "no interactive foreground"); stop_child(&c); goto restore; }
    ls_kb_request(c.hwnd, g_en);
    wait_layout(c.pi.dwThreadId, g_en, 1000, NULL);
    PROCESS_INFORMATION pi;
    memset(&pi, 0, sizeof pi);
    if (!launch_app(&pi)) { CHECK(!"LangSwitch.exe did not start"); stop_child(&c); goto restore; }
    HWND ov = NULL;
    for (int i = 0; i < 300 && !(ov && IsWindowVisible(ov)); i++) { ov = find_overlay_of(pi.dwProcessId); pump(10); }
    CHECK(ov != NULL);
    make_foreground(c.hwnd);
    RECT r;
    GetWindowRect(ov, &r);
    int w = r.right - r.left;
#define SHOT2(name) save_screen(name, r.left - 100, r.top, w + 200, 170)
    SetCursorPos(r.left - 50, 600);
    pump(500);

    /* manual: Ctrl+Alt+Space on a selection inside larger text */
    edit_set(&c, L"hello sghl lk world", 6, 13);
    double ms = 0;
    send_hotkey(VK_SPACE);
    bool fixed = wait_text(&c, L"hello \u0633\u0644\u0627\u0645 \u0645\u0646 world", 2000, &ms);
    CHECK(fixed);
    printf("    Ctrl+Alt+Space: selection corrected %.0f ms after the shortcut\n", ms);
    CHECK(wait_layout(c.pi.dwThreadId, g_fa, 1500, NULL));
    CHECK(GetForegroundWindow() == c.hwnd);
    pump(250);
    GetWindowRect(ov, &r); w = r.right - r.left;
    SHOT2("app-result-corrected");
    /* Instant Undo */
    pump(1800);
    send_hotkey(VK_BACK);
    CHECK(wait_text(&c, L"hello sghl lk world", 2000, NULL));
    CHECK(wait_layout(c.pi.dwThreadId, g_en, 1500, NULL));
    pump(1800);

    /* smart: type a wrong-layout phrase; one aggregated suggestion appears */
    edit_set(&c, L"", 0, 0);
    ls_kb_request(c.hwnd, g_en);
    wait_layout(c.pi.dwThreadId, g_en, 1000, NULL);
    type_text(L"sghl lk nhvl thvsd ld k,dsl ");
    pump(1500);
    GetWindowRect(ov, &r); w = r.right - r.left;
    SHOT2("app-suggestion-aggregated");
    wchar_t buf[512];
    edit_get(&c, buf, 512);
    CHECK(!wcscmp(buf, L"sghl lk nhvl thvsd ld k,dsl "));     /* suggestion mode: untouched */
    RECT box;
    if (island_box(ov, &box) && box.bottom - box.top > 60) {
        click_at(box.right - 34, box.bottom - 26);                  /* Apply (96 DPI on the runner) */
        CHECK(wait_text(&c, L"\u0633\u0644\u0627\u0645 \u0645\u0646 \u062F\u0627\u0631\u0645 \u0641\u0627\u0631\u0633\u06CC \u0645\u06CC\u200C\u0646\u0648\u06CC\u0633\u0645 ", 2000, &ms));
        printf("    suggestion applied %.0f ms after the click\n", ms);
        CHECK(wait_layout(c.pi.dwThreadId, g_fa, 1500, NULL));
        CHECK(GetForegroundWindow() == c.hwnd);
        pump(300);
        SHOT2("app-after-apply");
    } else {
        CHECK(!"no suggestion surface appeared");
    }
    SetCursorPos(r.left - 50, 600);
    pump(1800);

    /* mixed selection: a preview, then Dismiss leaves the text alone */
    edit_set(&c, L"sghl lk hello", 0, 13);
    send_hotkey(VK_SPACE);
    pump(700);
    GetWindowRect(ov, &r); w = r.right - r.left;
    SHOT2("app-suggestion-mixed");
    if (island_box(ov, &box) && box.bottom - box.top > 60) {
        click_at(box.right - 137, box.bottom - 26);                 /* Dismiss */
        pump(400);
    }
    edit_get(&c, buf, 512);
    CHECK(!wcscmp(buf, L"sghl lk hello"));

    /* Notepad on the runner, if present */
    {
        wchar_t np[MAX_PATH];
        if (!GetWindowsDirectoryW(np, MAX_PATH)) np[0] = 0;
        wcscat(np, L"\\notepad.exe");
        STARTUPINFOW si = { sizeof si };
        PROCESS_INFORMATION npi;
        if (GetFileAttributesW(np) != INVALID_FILE_ATTRIBUTES && CreateProcessW(np, NULL, NULL, NULL, FALSE, 0, NULL, NULL, &si, &npi)) {
            WaitForInputIdle(npi.hProcess, 5000);
            HWND top = NULL, ed = NULL;
            for (int i = 0; i < 200 && !ed; i++) {
                top = FindWindowW(L"Notepad", NULL);
                if (top) { ed = FindWindowExW(top, NULL, L"Edit", NULL); if (!ed) ed = FindWindowExW(top, NULL, L"RichEditD2DPT", NULL); }
                pump(20);
            }
            if (ed && make_foreground(top)) {
                SendMessageW(ed, WM_SETTEXT, 0, (LPARAM)L"Notepad: sghl lk nhvl");
                SendMessageW(ed, EM_SETSEL, 9, 21);
                send_hotkey(VK_SPACE);
                wchar_t nb[128] = L"";
                double t0 = now_ms();
                while (now_ms() - t0 < 2000) { SendMessageW(ed, WM_GETTEXT, 128, (LPARAM)nb); if (wcscmp(nb, L"Notepad: sghl lk nhvl")) break; pump(10); }
                printf("    Notepad (%s): %s\n", ed ? "edit found" : "-", !wcscmp(nb, L"Notepad: \u0633\u0644\u0627\u0645 \u0645\u0646 \u062F\u0627\u0631\u0645 ") ? "corrected" : "not corrected");
                CHECK(!wcscmp(nb, L"Notepad: \u0633\u0644\u0627\u0645 \u0645\u0646 \u062F\u0627\u0631\u0645 "));   /* one separator at the end */
                pump(300);
                GetWindowRect(ov, &r); w = r.right - r.left;
                SHOT2("app-notepad-corrected");
            } else {
                printf("    Notepad: window or edit control not found\n");
            }
            TerminateProcess(npi.hProcess, 0);
            CloseHandle(npi.hProcess); CloseHandle(npi.hThread);
        } else {
            printf("    Notepad: not available on this machine\n");
        }
    }
#undef SHOT2
    {
        PROCESS_MEMORY_COUNTERS_EX pmc;
        memset(&pmc, 0, sizeof pmc);
        pmc.cb = sizeof pmc;
        GetProcessMemoryInfo(pi.hProcess, (PROCESS_MEMORY_COUNTERS *)&pmc, sizeof pmc);
        FILETIME a0, b0, k0, u0, k1, u1;
        GetProcessTimes(pi.hProcess, &a0, &b0, &k0, &u0);
        Sleep(10000);
        GetProcessTimes(pi.hProcess, &a0, &b0, &k1, &u1);
        ULONGLONG cpu = (((ULONGLONG)k1.dwHighDateTime << 32 | k1.dwLowDateTime) - ((ULONGLONG)k0.dwHighDateTime << 32 | k0.dwLowDateTime)) +
                        (((ULONGLONG)u1.dwHighDateTime << 32 | u1.dwLowDateTime) - ((ULONGLONG)u0.dwHighDateTime << 32 | u0.dwLowDateTime));
        SYSTEM_INFO sy;
        GetSystemInfo(&sy);
        printf("    smart mode on, after use: working set %.2f MB (private %.2f MB); idle CPU over 10 s %.1f ms = %.4f%%\n",
               pmc.WorkingSetSize / 1048576.0, pmc.PrivateUsage / 1048576.0, cpu / 10000.0, cpu / 10000.0 / 10000.0 * 100.0 / sy.dwNumberOfProcessors);
        CHECK(pmc.WorkingSetSize < 30u * 1024 * 1024);
    }
    {
        HWND tray = NULL;
        while ((tray = FindWindowExW(NULL, tray, L"LangSwitch.Tray", NULL)) != NULL) {
            DWORD p = 0;
            GetWindowThreadProcessId(tray, &p);
            if (p == pi.dwProcessId) break;
        }
        if (tray) PostMessageW(tray, WM_CLOSE, 0, 0);
        if (WaitForSingleObject(pi.hProcess, 5000) != WAIT_OBJECT_0) TerminateProcess(pi.hProcess, 1);
        CloseHandle(pi.hProcess);
    }
    stop_child(&c);
restore:
    ini_restore();
}


/* ======================================================================
 * Intentional activation and click-through (Phase 04), with real input
 * ====================================================================== */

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

static void mouse_button(bool down) {
    INPUT in;
    memset(&in, 0, sizeof in);
    in.type = INPUT_MOUSE;
    in.mi.dwFlags = down ? MOUSEEVENTF_LEFTDOWN : MOUSEEVENTF_LEFTUP;
    SendInput(1, &in, sizeof in);
}

static void mouse_flags(DWORD flags) {
    INPUT in;
    memset(&in, 0, sizeof in);
    in.type = INPUT_MOUSE;
    in.mi.dwFlags = flags;
    SendInput(1, &in, sizeof in);
}

static LONG under_count(child *c, UINT which) { return (LONG)SendMessageW(c->hwnd, WM_APP + which, 0, 0); }

static bool overlay_takes_input(HWND ov) { return (GetWindowLongPtrW(ov, GWL_EXSTYLE) & WS_EX_TRANSPARENT) == 0; }

static double cpu_ms_of(HANDLE p) {
    FILETIME a, b, k, u;
    GetProcessTimes(p, &a, &b, &k, &u);
    return ((double)(((ULONGLONG)k.dwHighDateTime << 32 | k.dwLowDateTime) + ((ULONGLONG)u.dwHighDateTime << 32 | u.dwLowDateTime))) / 10000.0;
}

TEST(island_click_through_and_intentional_activation) {
    if (!g_app) { NOT_RUN("island_click_through_and_intentional_activation", "LangSwitch.exe path not given"); return; }
    child c;
    if (!start_child_mode(&c, L"LangSwitch under", L"--under")) { CHECK(!"underlying window did not start"); return; }
    pump(200);
    if (!make_foreground(c.hwnd)) { NOT_RUN("island_click_through_and_intentional_activation", "no interactive foreground"); stop_child(&c); return; }
    ls_kb_request(c.hwnd, g_en);
    wait_layout(c.pi.dwThreadId, g_en, 1000, NULL);
    PROCESS_INFORMATION pi;
    memset(&pi, 0, sizeof pi);
    if (!launch_app(&pi)) { CHECK(!"LangSwitch.exe did not start"); stop_child(&c); return; }
    HWND ov = NULL;
    for (int i = 0; i < 300 && !(ov && IsWindowVisible(ov)); i++) { ov = find_overlay_of(pi.dwProcessId); pump(10); }
    CHECK(ov != NULL);
    make_foreground(c.hwnd);
    RECT wr, box;
    GetWindowRect(ov, &wr);
    float s = (float)GetDpiForWindow(ov) / 96.0f;
    mouse_move_abs(wr.left - 200, 700);
    pump(800);
    CHECK(island_box(ov, &box));
    int cx = (box.left + box.right) / 2, cy = box.top + (box.bottom - box.top) / 2;
    RECT ur;
    GetWindowRect(c.hwnd, &ur);
    printf("    overlay window (%ld,%ld) %ldx%ld at %.0f%%; idle island %ldx%ld px at (%ld,%ld); app window (%ld,%ld)-(%ld,%ld)\n",
           wr.left, wr.top, wr.right - wr.left, wr.bottom - wr.top, s * 100, box.right - box.left, box.bottom - box.top,
           box.left, box.top, ur.left, ur.top, ur.right, ur.bottom);
    CHECK(box.top == wr.top);                                    /* hangs from the top edge */
    CHECK(cx >= ur.left && cx < ur.right && cy >= ur.top && cy < ur.bottom);   /* the app really lies under it */
    mouse_move_abs(cx, cy);
    pump(30);
    POINT cur;
    GetCursorPos(&cur);
    CHECK(cur.x == cx && cur.y == cy);                           /* real input lands where intended */
    mouse_move_abs(wr.left - 200, 700);
    pump(300);
    CHECK(abs((int)(box.right - box.left) - ls_dip_to_px(38, s)) <= 2);    /* compact semicircle: 38 x 19 DIP */
    CHECK(abs((int)(box.bottom - box.top) - ls_dip_to_px(19, s)) <= 1);
    CHECK(!overlay_takes_input(ov));
    POINT mid = { cx, cy };
    CHECK(WindowFromPoint(mid) == c.hwnd);                       /* the app underneath is hit */
#define SHOT3(name) save_screen(name, wr.left - 24, wr.top, wr.right - wr.left + 48, 150)

    /* 1. a quick click through the idle island reaches the app, exactly once */
    SendMessageW(c.hwnd, WM_APP + 3, 0, 0);
    click_at(cx, cy);
    pump(150);
    printf("    quick click through the idle island: app got %ld down, %ld up\n", under_count(&c, 0), under_count(&c, 1));
    CHECK(under_count(&c, 0) == 1 && under_count(&c, 1) == 1);
    CHECK(!overlay_takes_input(ov));
    CHECK(GetForegroundWindow() == c.hwnd);
    mouse_move_abs(wr.left - 200, 700);
    pump(300);

    /* 1b. middle click (closes a browser tab), right click and a double click, all through the idle island */
    SendMessageW(c.hwnd, WM_APP + 3, 0, 0);
    mouse_move_abs(cx, cy);
    pump(30);
    mouse_flags(MOUSEEVENTF_MIDDLEDOWN); mouse_flags(MOUSEEVENTF_MIDDLEUP);
    pump(100);
    mouse_flags(MOUSEEVENTF_RIGHTDOWN); mouse_flags(MOUSEEVENTF_RIGHTUP);
    pump(100);
    mouse_flags(MOUSEEVENTF_LEFTDOWN); mouse_flags(MOUSEEVENTF_LEFTUP);
    pump(20);
    mouse_flags(MOUSEEVENTF_LEFTDOWN); mouse_flags(MOUSEEVENTF_LEFTUP);
    pump(200);
    LONG mid_c = under_count(&c, 4), right_c = under_count(&c, 5), dbl_c = under_count(&c, 6);
    printf("    through the idle island: middle %ld down / %ld up, right %ld / %ld, double click %ld, left %ld down / %ld up\n",
           mid_c / 1000, mid_c % 1000, right_c / 1000, right_c % 1000, dbl_c, under_count(&c, 0), under_count(&c, 1));
    CHECK(mid_c == 1001 && right_c == 1001);
    CHECK(dbl_c == 1 && under_count(&c, 0) == 2 && under_count(&c, 1) == 2);
    CHECK(!overlay_takes_input(ov));
    mouse_move_abs(wr.left - 200, 700);
    pump(300);

    /* 2. a drag across the island stays the app's; the island never activates */
    SendMessageW(c.hwnd, WM_APP + 3, 0, 0);
    mouse_move_abs(cx - 60, cy);
    pump(30);
    mouse_button(true);
    bool took = false;
    for (int i = 0; i <= 30; i++) {
        mouse_move_abs(cx - 60 + i * 4, cy);
        pump(30);
        took |= overlay_takes_input(ov);
    }
    pump(600);                                                    /* held over the island, longer than the dwell */
    took |= overlay_takes_input(ov);
    mouse_button(false);
    pump(700);
    took |= overlay_takes_input(ov);
    printf("    drag across the island: app got %ld down, %ld drag moves, %ld up; island took input: %s\n",
           under_count(&c, 0), under_count(&c, 2), under_count(&c, 1), took ? "yes" : "no");
    CHECK(under_count(&c, 0) == 1 && under_count(&c, 1) == 1 && under_count(&c, 2) > 10);
    CHECK(!took);
    mouse_move_abs(wr.left - 200, 700);
    pump(300);

    /* 3. a click during the dwell cancels the activation */
    SendMessageW(c.hwnd, WM_APP + 3, 0, 0);
    mouse_move_abs(cx, cy);
    pump(200);
    click_at(cx, cy);
    pump(900);
    CHECK(under_count(&c, 0) == 1);
    CHECK(!overlay_takes_input(ov));
    mouse_move_abs(wr.left - 200, 700);
    pump(300);

    /* 4. rapid entry and exit never activates */
    for (int i = 0; i < 10; i++) {
        mouse_move_abs(cx, cy); pump(60);
        mouse_move_abs(cx, cy + 200); pump(60);
    }
    pump(300);
    CHECK(!overlay_takes_input(ov));

    /* 5. a deliberate dwell opens it; it then takes its own clicks */
    mouse_move_abs(cx, cy);
    double t0 = now_ms(), opened = -1;
    while (now_ms() - t0 < 2000) { if (overlay_takes_input(ov)) { opened = now_ms() - t0; break; } Sleep(5); }
    printf("    deliberate dwell: island takes input after %.0f ms\n", opened);
    CHECK(opened >= 400 && opened < 800);
    pump(400);
    CHECK(island_box(ov, &box));
    printf("    open island %ldx%ld px\n", box.right - box.left, box.bottom - box.top);
    ls_layout_list ll;
    ls_kb_enumerate(&ll);
    /* every enabled layout plus the settings button (labels fit the 77 DIP minimum) */
    float open_w = LS_PADDING_DIP * 2 + (float)ll.count * (LS_SEGMENT_MIN_DIP + LS_GAP_DIP) + LS_ACTION_DIP;
    printf("    %d layouts: expected open width %.0f DIP\n", ll.count, open_w);
    CHECK(abs((int)(box.right - box.left) - ls_dip_to_px(open_w, s)) <= 3);
    CHECK(abs((int)(box.bottom - box.top) - ls_dip_to_px(46, s)) <= 1);
    CHECK(WindowFromPoint(mid) == ov);
    CHECK(GetForegroundWindow() == c.hwnd);
    SHOT3("app-expanded-en");
    /* the settings button at the end of the row */
    int set_x = box.right - ls_dip_to_px(7 + 16, s), seg_y = box.top + ls_dip_to_px(23, s);
    mouse_move_abs(set_x, seg_y);
    pump(250);
    SHOT3("app-settings-icon");

    /* 6. clicking FA switches the app (exactly one click: CSL's), focus stays */
    SendMessageW(c.hwnd, WM_APP + 3, 0, 0);
    ls_layout_list l;
    ls_kb_enumerate(&l);
    int fa = ls_kb_index_of(&l, g_fa);
    if (fa >= 0) {
        int seg_x = box.left + ls_dip_to_px(7 + 77 * (float)fa + 4 * (float)fa + 38, s);
        click_at(seg_x, seg_y);
        double ms = 0;
        CHECK(wait_layout(c.pi.dwThreadId, g_fa, 1500, &ms));
        printf("    click on FA switched the app in %.0f ms; app got %ld clicks\n", ms, under_count(&c, 0));
        CHECK(under_count(&c, 0) == 0);
        CHECK(GetForegroundWindow() == c.hwnd);
        GUITHREADINFO gi = { sizeof gi };
        GetGUIThreadInfo(c.pi.dwThreadId, &gi);
        CHECK(gi.hwndFocus == GetDlgItem(c.hwnd, 1));
        pump(400);
        SHOT3("app-expanded-fa");
        /* external change while open: shown within the poll */
        COLORREF base = screen_px(seg_x, seg_y);
        ls_kb_request(c.hwnd, g_en);
        double e0 = now_ms(), seen = -1;
        while (now_ms() - e0 < 1500) { if (color_dist(screen_px(seg_x, seg_y), base) > 24) { seen = now_ms() - e0; break; } Sleep(2); }
        printf("    external change visible on the open island after %.0f ms\n", seen);
        CHECK(seen >= 0 && seen < 250);
    }

    /* 7. leaving: input released at once, then it collapses */
    mouse_move_abs(cx, cy + 300);
    double l0 = now_ms(), released = -1, collapsed = -1;
    while (now_ms() - l0 < 2000) {
        if (released < 0 && !overlay_takes_input(ov)) released = now_ms() - l0;
        if (island_box(ov, &box) && box.right - box.left <= ls_dip_to_px(40, s)) { collapsed = now_ms() - l0; break; }
        Sleep(3);
    }
    printf("    after leaving: click-through again after %.0f ms, collapsed after %.0f ms\n", released, collapsed);
    CHECK(released >= 0 && released < 120);
    CHECK(collapsed >= 250 && collapsed < 900);
    CHECK(WindowFromPoint(mid) == c.hwnd);

    /* 8. pointer observation cost: far away, and resting just beside the island */
    pump(500);
    double c0 = cpu_ms_of(pi.hProcess), w0 = now_ms();
    Sleep(10000);
    double far_ms = cpu_ms_of(pi.hProcess) - c0, far_wall = now_ms() - w0;
    mouse_move_abs(box.right + ls_dip_to_px(20, s), box.top + ls_dip_to_px(10, s));
    pump(300);
    c0 = cpu_ms_of(pi.hProcess); w0 = now_ms();
    Sleep(10000);
    double near_ms = cpu_ms_of(pi.hProcess) - c0, near_wall = now_ms() - w0;
    SYSTEM_INFO si;
    GetSystemInfo(&si);
    double far_pct = far_ms / far_wall * 100.0 / si.dwNumberOfProcessors, near_pct = near_ms / near_wall * 100.0 / si.dwNumberOfProcessors;
    printf("    pointer observation: far %.1f ms CPU / 10 s = %.4f%%; resting beside the island %.1f ms CPU / 10 s = %.4f%% of total CPU\n",
           far_ms, far_pct, near_ms, near_pct);
    CHECK(far_pct < 0.1 && near_pct < 0.1);
    CHECK(!overlay_takes_input(ov));
#undef SHOT3

    HWND tray = NULL;
    while ((tray = FindWindowExW(NULL, tray, L"LangSwitch.Tray", NULL)) != NULL) {
        DWORD p = 0;
        GetWindowThreadProcessId(tray, &p);
        if (p == pi.dwProcessId) break;
    }
    if (tray) PostMessageW(tray, WM_CLOSE, 0, 0);
    if (WaitForSingleObject(pi.hProcess, 5000) != WAIT_OBJECT_0) TerminateProcess(pi.hProcess, 1);
    CloseHandle(pi.hProcess);
    stop_child(&c);
}

/* Types ASCII letters and spaces as real key presses, through the target's active layout. */
static void type_keys(const char *s) {
    for (; *s; s++) {
        WORD vk = *s == ' ' ? VK_SPACE : (WORD)(*s >= 'a' && *s <= 'z' ? *s - 'a' + 'A' : *s);
        type_key(vk);
        pump(30);
    }
}

static void show_text(const char *name, const char *what, const wchar_t *w) {
    char u[1024];
    WideCharToMultiByte(CP_UTF8, 0, w, -1, u, sizeof u, NULL, NULL);
    printf("    %-14s %s: [%s]\n", name, what, u);
}

static void sel_of(child *c, int *s, int *e) {
    DWORD a = 0, b = 0;
    SendMessageW(edit_of(c), EM_GETSEL, (WPARAM)&a, (LPARAM)&b);
    *s = (int)a; *e = (int)b;
}

/* After a correction, real typing goes on after the corrected text: nothing is
 * selected and nothing is overwritten. Checked on Edit, RichEdit 5.0 and, when
 * the class exists here, RichEditD2DPT (the control of Windows 11 Notepad). */
static void continuation_in(const wchar_t *mode, const char *name, HWND ov) {
    child c;
    if (!start_child_mode(&c, L"LangSwitch target K", mode)) {
        DWORD code = 0;
        if (c.pi.hProcess) GetExitCodeProcess(c.pi.hProcess, &code);
        printf("    %-14s NOT RUN (the control class could not be created here, exit %lu)\n", name, (unsigned long)code);
        g_not_run++; stop_child(&c); return;
    }
    pump(200);
    if (WaitForSingleObject(c.pi.hProcess, 0) == WAIT_OBJECT_0) {
        printf("    %-14s NOT RUN (the control class could not be created here)\n", name); g_not_run++; stop_child(&c); return;
    }
    if (!make_foreground(c.hwnd)) { printf("    %-14s NOT RUN (no foreground)\n", name); g_not_run++; stop_child(&c); return; }
    {   /* the child focuses its edit control after it is shown: wait for that (bounded), not for a fixed time */
        ls_kb_target t = ls_kb_query();
        for (int i = 0; i < 50 && (!t.valid || t.focus == c.hwnd || !t.focus); i++) { pump(20); t = ls_kb_query(); }
    }
    wchar_t buf[512];
    int s, e;
    {   /* the same transaction in this process, for its reason when it declines */
        ls_kb_enumerate(&g_list);
        edit_set(&c, L"hello sghl", 6, 10);
        ls_fix_manual(&g_fx, LS_LANG_FA, &g_list, g_en);
        printf("    %-14s probe: kind %d editable %d rich %d, state %d, reason %s\n", name, (int)g_fx.ed.kind, (int)g_fx.ed.editable,
               (int)g_fx.ed.rich, (int)g_fx.state, g_fx.reason ? g_fx.reason : "-");
        SecureZeroMemory(&g_fx, sizeof g_fx);
    }
    /* EN -> FA by the shortcut, then Persian typing */
    ls_kb_request(c.hwnd, g_en);
    wait_layout(c.pi.dwThreadId, g_en, 1000, NULL);
    edit_set(&c, L"hello sghl", 6, 10);
    send_hotkey(VK_SPACE);
    bool ok1 = wait_text(&c, L"hello \u0633\u0644\u0627\u0645 ", 2000, NULL) || wait_text(&c, L"hello \u0633\u0644\u0627\u0645", 10, NULL);
    sel_of(&c, &s, &e);
    printf("    %-14s EN->FA: after correction sel %d..%d\n", name, s, e);
    bool lay = wait_layout(c.pi.dwThreadId, g_fa, 1500, NULL);
    pump(150);
    sel_of(&c, &s, &e);
    printf("    %-14s EN->FA: after layout switch sel %d..%d\n", name, s, e);
    type_keys("lk");
    pump(200);
    edit_get(&c, buf, 512);
    bool t1 = !wcscmp(buf, L"hello \u0633\u0644\u0627\u0645 \u0645\u0646");
    printf("    %-14s EN->FA then typing: %s\n", name, t1 ? "appended" : "WRONG");
    show_text(name, "EN->FA text", buf);
    CHECK(ok1 && lay && t1);
    CHECK(GetForegroundWindow() == c.hwnd);
    pump(1600);

    /* FA -> EN by the shortcut, then English typing */
    edit_set(&c, L"\u0627\u062B\u0645\u0645\u062E", 0, 5);
    send_hotkey(VK_SPACE);
    bool ok2 = wait_text(&c, L"hello ", 2000, NULL) || wait_text(&c, L"hello", 10, NULL);
    bool lay2 = wait_layout(c.pi.dwThreadId, g_en, 1500, NULL);
    pump(150);
    type_keys("world");
    pump(200);
    edit_get(&c, buf, 512);
    bool t2 = !wcscmp(buf, L"hello world");
    printf("    %-14s FA->EN then typing: %s\n", name, t2 ? "appended" : "WRONG");
    show_text(name, "FA->EN text", buf);
    CHECK(ok2 && lay2 && t2);
    pump(1600);

    /* mid-sentence: no separator added, unrelated text kept */
    ls_kb_request(c.hwnd, g_en);
    wait_layout(c.pi.dwThreadId, g_en, 1000, NULL);
    edit_set(&c, L"a sghl b", 2, 6);
    send_hotkey(VK_SPACE);
    CHECK(wait_text(&c, L"a \u0633\u0644\u0627\u0645 b", 2000, NULL));
    sel_of(&c, &s, &e);
    CHECK(s == 6 && e == 6);
    pump(1600);

    /* existing trailing space is reused, not doubled */
    ls_kb_request(c.hwnd, g_en);
    wait_layout(c.pi.dwThreadId, g_en, 1000, NULL);
    edit_set(&c, L"sghl ", 0, 4);
    send_hotkey(VK_SPACE);
    CHECK(wait_text(&c, L"\u0633\u0644\u0627\u0645 ", 2000, NULL));
    wait_layout(c.pi.dwThreadId, g_fa, 1500, NULL);
    pump(150);
    type_keys("lk");
    pump(200);
    edit_get(&c, buf, 512);
    CHECK(!wcscmp(buf, L"\u0633\u0644\u0627\u0645 \u0645\u0646"));
    pump(1600);

    /* punctuation boundary: no space before it */
    ls_kb_request(c.hwnd, g_en);
    wait_layout(c.pi.dwThreadId, g_en, 1000, NULL);
    edit_set(&c, L"sghl.", 0, 4);
    send_hotkey(VK_SPACE);
    CHECK(wait_text(&c, L"\u0633\u0644\u0627\u0645.", 2000, NULL));
    pump(1600);

    /* undo removes the inserted separator too */
    ls_kb_request(c.hwnd, g_en);
    wait_layout(c.pi.dwThreadId, g_en, 1000, NULL);
    edit_set(&c, L"x sghl", 2, 6);
    send_hotkey(VK_SPACE);
    CHECK(wait_text(&c, L"x \u0633\u0644\u0627\u0645 ", 2000, NULL));
    pump(1800);
    send_hotkey(VK_BACK);
    CHECK(wait_text(&c, L"x sghl", 2000, NULL));
    pump(1600);

    /* smart suggestion accepted, then Persian typing */
    edit_set(&c, L"", 0, 0);
    ls_kb_request(c.hwnd, g_en);
    wait_layout(c.pi.dwThreadId, g_en, 1000, NULL);
    type_keys("sghl lk ");
    pump(1500);
    RECT box;
    bool t3 = false;
    if (ov && island_box(ov, &box) && box.bottom - box.top > 60) {
        click_at(box.right - 34, box.bottom - 26);                  /* Apply */
        wait_text(&c, L"\u0633\u0644\u0627\u0645 \u0645\u0646 ", 2000, NULL);
        wait_layout(c.pi.dwThreadId, g_fa, 1500, NULL);
        pump(150);
        type_keys("nhvl");
        pump(200);
        edit_get(&c, buf, 512);
        t3 = !wcscmp(buf, L"\u0633\u0644\u0627\u0645 \u0645\u0646 \u062F\u0627\u0631\u0645");
    }
    printf("    %-14s suggestion then typing: %s\n", name, t3 ? "appended" : "WRONG");
    show_text(name, "suggestion text", buf);
    CHECK(t3);
    CHECK(GetForegroundWindow() == c.hwnd);
    stop_child(&c);
    pump(1600);
}

TEST(typing_continues_after_correction) {
    if (!g_app) { NOT_RUN("typing_continues_after_correction", "LangSwitch.exe path not given"); return; }
    ini_backup();
    ini_with_smart(1);
    PROCESS_INFORMATION pi;
    memset(&pi, 0, sizeof pi);
    if (launch_app(&pi)) {
        HWND ov = NULL;
        for (int i = 0; i < 300 && !(ov && IsWindowVisible(ov)); i++) { ov = find_overlay_of(pi.dwProcessId); pump(10); }
        SetCursorPos(50, 600);
        continuation_in(NULL, "Edit", ov);
        continuation_in(L"--richedit", "RICHEDIT50W", ov);
        continuation_in(L"--d2d", "RichEditD2DPT", ov);
        HWND tray = NULL;
        while ((tray = FindWindowExW(NULL, tray, L"LangSwitch.Tray", NULL)) != NULL) {
            DWORD p = 0;
            GetWindowThreadProcessId(tray, &p);
            if (p == pi.dwProcessId) break;
        }
        if (tray) PostMessageW(tray, WM_CLOSE, 0, 0);
        if (WaitForSingleObject(pi.hProcess, 5000) != WAIT_OBJECT_0) TerminateProcess(pi.hProcess, 1);
        CloseHandle(pi.hProcess);
    } else {
        CHECK(!"LangSwitch.exe did not start");
    }
    ini_restore();
}


/* ======================================================================
 * Settings window and persistence (Phase 05), with the real executable
 * ====================================================================== */

static HWND find_settings_of(DWORD pid, int *count) {
    HWND w = NULL, found = NULL;
    int n = 0;
    while ((w = FindWindowExW(NULL, w, LS_SETTINGS_CLASS, NULL)) != NULL) {
        DWORD p = 0;
        GetWindowThreadProcessId(w, &p);
        if (p == pid && IsWindowVisible(w)) { found = w; n++; }
    }
    if (count) *count = n;
    return found;
}

static HWND tray_of(DWORD pid) {
    HWND tray = NULL;
    while ((tray = FindWindowExW(NULL, tray, L"LangSwitch.Tray", NULL)) != NULL) {
        DWORD p = 0;
        GetWindowThreadProcessId(tray, &p);
        if (p == pid) return tray;
    }
    return NULL;
}

static double ws_mb(HANDLE p) {
    PROCESS_MEMORY_COUNTERS pmc;
    memset(&pmc, 0, sizeof pmc);
    pmc.cb = sizeof pmc;
    GetProcessMemoryInfo(p, &pmc, sizeof pmc);
    return (double)pmc.WorkingSetSize / 1048576.0;
}

static void quit_app(PROCESS_INFORMATION *pi) {
    HWND tray = tray_of(pi->dwProcessId);
    if (tray) PostMessageW(tray, WM_CLOSE, 0, 0);
    if (WaitForSingleObject(pi->hProcess, 5000) != WAIT_OBJECT_0) TerminateProcess(pi->hProcess, 1);
    CloseHandle(pi->hProcess);
    pi->hProcess = NULL;
}

static HWND wait_overlay(PROCESS_INFORMATION *pi) {
    HWND ov = NULL;
    for (int i = 0; i < 300 && !(ov && IsWindowVisible(ov)); i++) { ov = find_overlay_of(pi->dwProcessId); pump(10); }
    return ov;
}

TEST(settings_store_first_run_malformed_and_applied) {
    if (!g_app) { NOT_RUN("settings_store_first_run_malformed_and_applied", "LangSwitch.exe path not given"); return; }
    ini_backup();
    wchar_t path[MAX_PATH * 2];
    CHECK(ls_store_path(path, MAX_PATH * 2));
    /* 1. first run: no file, a previous version's locked Automatic in the registry */
    DeleteFileW(path);
    DWORD old = 0, bytes = sizeof old, two = 2;
    bool had_reg = RegGetValueW(HKEY_CURRENT_USER, L"Software\\LangSwitch", L"SmartMode", RRF_RT_REG_DWORD, NULL, &old, &bytes) == ERROR_SUCCESS;
    RegSetKeyValueW(HKEY_CURRENT_USER, L"Software\\LangSwitch", L"SmartMode", REG_DWORD, &two, sizeof two);
    PROCESS_INFORMATION pi;
    memset(&pi, 0, sizeof pi);
    static char text[16384];
    DWORD len = 0;
    if (launch_app(&pi)) {
        CHECK(wait_overlay(&pi) != NULL);
        pump(300);
        CHECK(ini_read(text, sizeof text, &len));
        printf("    first run wrote settings.ini (%lu bytes)\n", len);
        CHECK(strstr(text, "[CSL]") && strstr(text, "version=2"));
        CHECK(strstr(text, "smart_mode=1") != NULL);                 /* migrated, Automatic stays locked */
        CHECK(strstr(text, "smart_mode=2") == NULL);
        CHECK(strstr(text, "shortcut_settings=Ctrl+Alt+O") != NULL);
        /* nothing typed is ever stored: only keys of the schema */
        CHECK(strstr(text, "text") == NULL && strstr(text, "clipboard") == NULL);
        quit_app(&pi);
    } else CHECK(!"LangSwitch.exe did not start");
    if (had_reg) RegSetKeyValueW(HKEY_CURRENT_USER, L"Software\\LangSwitch", L"SmartMode", REG_DWORD, &old, sizeof old);
    else RegDeleteKeyValueW(HKEY_CURRENT_USER, L"Software\\LangSwitch", L"SmartMode");

    /* 2. a malformed file never stops CSL: it starts with defaults and repairs the file */
    CHECK(ini_write_text("\x01\x02 this is not a settings file \xff"));
    if (launch_app(&pi)) {
        HWND ov = wait_overlay(&pi);
        CHECK(ov && IsWindowVisible(ov));
        pump(300);
        CHECK(ini_read(text, sizeof text, &len) && strstr(text, "[CSL]") != NULL);
        quit_app(&pi);
    } else CHECK(!"LangSwitch.exe did not start");

    /* 3. saved preferences apply at startup: 150% scale, top left, out-of-range values clamped */
    ls_settings st;
    ls_settings_defaults(&st);
    st.scale_pct = 150;
    st.position = LS_POS_TOP_LEFT;
    static char ini[8192];
    ls_settings_to_ini(&st, ini, sizeof ini);
    CHECK(ini_write_text(ini));
    if (launch_app(&pi)) {
        HWND ov = wait_overlay(&pi);
        SetCursorPos(50, 700);
        pump(600);
        RECT wr, box;
        GetWindowRect(ov, &wr);
        float s = (float)GetDpiForWindow(ov) / 96.0f;
        CHECK(island_box(ov, &box));
        HMONITOR mon = MonitorFromWindow(ov, MONITOR_DEFAULTTONEAREST);
        MONITORINFO mi = { sizeof mi };
        GetMonitorInfoW(mon, &mi);
        printf("    150%% / top left: island %ldx%ld at x %ld (work area left %ld)\n", box.right - box.left, box.bottom - box.top, box.left, mi.rcWork.left);
        CHECK(abs((int)(box.bottom - box.top) - ls_dip_to_px(19 * 1.5f, s)) <= 1);
        CHECK(abs((int)(box.left - mi.rcWork.left) - ls_dip_to_px(LS_SIDE_MARGIN_DIP, s)) <= 1);
        CHECK(box.top == mi.rcWork.top);
        SetCursorPos(box.left + 10, box.top + 8);
        pump(1200);
        CHECK(island_box(ov, &box));
        save_screen("app-scale-150-top-left", mi.rcWork.left, mi.rcWork.top, (box.right - mi.rcWork.left) + 40, (box.bottom - box.top) + 16);
        SetCursorPos(50, 700);
        pump(600);
        quit_app(&pi);
    } else CHECK(!"LangSwitch.exe did not start");
    ini_restore();
}

TEST(settings_window_from_the_island_and_shortcut) {
    if (!g_app) { NOT_RUN("settings_window_from_the_island_and_shortcut", "LangSwitch.exe path not given"); return; }
    ini_backup();
    ini_with_smart(0);
    child c;
    if (!start_child(&c, L"LangSwitch target S", false)) { CHECK(!"target did not start"); ini_restore(); return; }
    pump(200);
    if (!make_foreground(c.hwnd)) { NOT_RUN("settings_window_from_the_island_and_shortcut", "no interactive foreground"); stop_child(&c); ini_restore(); return; }
    PROCESS_INFORMATION pi;
    memset(&pi, 0, sizeof pi);
    if (!launch_app(&pi)) { CHECK(!"LangSwitch.exe did not start"); stop_child(&c); ini_restore(); return; }
    HWND ov = wait_overlay(&pi);
    make_foreground(c.hwnd);
    SetCursorPos(50, 700);
    pump(800);
    double ws_idle = ws_mb(pi.hProcess);
    RECT box;
    CHECK(island_box(ov, &box));
    float s = (float)GetDpiForWindow(ov) / 96.0f;
    /* 1. hover deliberately, then click the settings button with real input */
    mouse_move_abs((box.left + box.right) / 2, box.top + (box.bottom - box.top) / 2);
    for (int i = 0; i < 200 && !overlay_takes_input(ov); i++) pump(5);
    pump(350);
    CHECK(island_box(ov, &box));
    int bx = box.right - ls_dip_to_px(7 + 16, s), by = box.top + ls_dip_to_px(23, s);
    click_at(bx, by);
    HWND sw = NULL;
    int count = 0;
    for (int i = 0; i < 200 && !sw; i++) { pump(10); sw = find_settings_of(pi.dwProcessId, &count); }
    CHECK(sw != NULL);
    printf("    settings window opened from the island's settings button: %s\n", sw ? "yes" : "no");
    if (sw) {
        pump(300);
        CHECK(count == 1);
        CHECK(GetForegroundWindow() == sw);                         /* an ordinary window: it has the focus */
        LONG_PTR ex = GetWindowLongPtrW(ov, GWL_EXSTYLE);
        CHECK((ex & WS_EX_NOACTIVATE) != 0);                          /* the island itself stays non-activating */
        RECT cr;
        GetClientRect(sw, &cr);
        UINT dpi = GetDpiForWindow(sw);
        printf("    settings client %ldx%ld px at %u DPI\n", cr.right, cr.bottom, dpi);
        CHECK(abs((int)cr.right - MulDiv(760, (int)dpi, 96)) <= 2 && abs((int)cr.bottom - MulDiv(560, (int)dpi, 96)) <= 2);
        wchar_t title[64];
        GetWindowTextW(sw, title, 64);
        CHECK(!wcscmp(title, L"CSL Settings"));
        /* 2. one instance: asking again brings the same window forward */
        HWND tray = tray_of(pi.dwProcessId);
        PostMessageW(tray, LS_WM_SETTINGS, 0, 0);
        pump(300);
        CHECK(find_settings_of(pi.dwProcessId, &count) == sw && count == 1);
        /* 3. every page, captured from the real window */
        static const char *pages[] = { "general", "appearance", "behavior", "correction", "shortcuts", "applications", "about" };
        RECT wr;
        GetWindowRect(sw, &wr);
        for (int p = 0; p < LS_PAGE_COUNT; p++) {
            PostMessageW(tray, LS_WM_SETTINGS_PAGE, (WPARAM)p, 0);
            pump(500);
            char name[64];
            snprintf(name, sizeof name, "settings-page-%s", pages[p]);
            save_screen(name, wr.left, wr.top, wr.right - wr.left, wr.bottom - wr.top);
        }
        double ws_open = ws_mb(pi.hProcess);
        printf("    working set: idle %.2f MB, settings open %.2f MB\n", ws_idle, ws_open);
        CHECK(ws_open < 40.0);
        /* 4. closing settings does not exit CSL */
        PostMessageW(sw, WM_CLOSE, 0, 0);
        pump(400);
        CHECK(!IsWindow(sw));
        CHECK(WaitForSingleObject(pi.hProcess, 0) == WAIT_TIMEOUT);
        CHECK(IsWindowVisible(ov));
        pump(500);
        printf("    working set after closing settings: %.2f MB\n", ws_mb(pi.hProcess));
        /* 5. the Open settings shortcut (real keys) */
        make_foreground(c.hwnd);
        pump(100);
        send_hotkey('O');
        sw = NULL;
        for (int i = 0; i < 200 && !sw; i++) { pump(10); sw = find_settings_of(pi.dwProcessId, NULL); }
        printf("    Ctrl+Alt+O opened settings: %s\n", sw ? "yes" : "no");
        CHECK(sw != NULL);
        if (sw) PostMessageW(sw, WM_CLOSE, 0, 0);
        pump(300);
        /* 6. Ctrl+Alt+H hides and shows the island and the choice persists */
        make_foreground(c.hwnd);
        send_hotkey('H');
        pump(500);
        CHECK(!IsWindowVisible(ov));
        pump(800);                                                    /* debounced save */
        static char text[16384];
        DWORD len = 0;
        CHECK(ini_read(text, sizeof text, &len) && strstr(text, "island_visibility=2") != NULL);
        send_hotkey('H');
        pump(500);
        CHECK(IsWindowVisible(ov));
    }
    quit_app(&pi);
    stop_child(&c);
    ini_restore();
}

/* ---- Phase 05: visibility modes, title bar, fullscreen (real LangSwitch.exe) ---- */

static void ini_with(const ls_settings *st) {
    static char text[8192];
    ls_settings_to_ini(st, text, sizeof text);
    ini_write_text(text);
}

static bool is_shown(HWND w) { return w != NULL && IsWindowVisible(w) != 0; }

static bool wait_visible(HWND w, bool want, DWORD timeout_ms) {
    double t0 = now_ms();
    while (now_ms() - t0 < (double)timeout_ms) { if (is_shown(w) == want) return true; pump(10); }
    return is_shown(w) == want;
}

static HWND overlay_window(PROCESS_INFORMATION *pi) {
    HWND ov = NULL;
    for (int i = 0; i < 300 && !ov; i++) { ov = find_overlay_of(pi->dwProcessId); if (!ov) pump(10); }
    return ov;
}

TEST(visibility_modes_reveal_and_migration) {
    if (!g_app) { NOT_RUN("visibility_modes_reveal_and_migration", "LangSwitch.exe path not given"); return; }
    ini_backup();
    child c;
    if (!start_child(&c, L"LangSwitch target V", false)) { CHECK(!"target did not start"); ini_restore(); return; }
    pump(200);
    if (!make_foreground(c.hwnd)) { NOT_RUN("visibility_modes_reveal_and_migration", "no interactive foreground"); stop_child(&c); ini_restore(); return; }
    SetCursorPos(50, 700);
    PROCESS_INFORMATION pi;
    memset(&pi, 0, sizeof pi);
    /* 1. Suggestions only: no window at all during normal use */
    ls_settings st;
    ls_settings_defaults(&st);
    ls_settings_set_visibility(&st, LS_VIS_SUGGESTIONS);
    ini_with(&st);
    if (launch_app(&pi)) {
        HWND ov = overlay_window(&pi);
        CHECK(ov != NULL);
        pump(1000);
        CHECK(ov && !IsWindowVisible(ov));
        HMONITOR mon = MonitorFromWindow(c.hwnd, MONITOR_DEFAULTTOPRIMARY);
        MONITORINFO mi = { sizeof mi };
        GetMonitorInfoW(mon, &mi);
        POINT top = { (mi.rcWork.left + mi.rcWork.right) / 2, mi.rcWork.top + 5 };
        HWND hit = WindowFromPoint(top);
        printf("    Suggestions only: overlay visible %d, window at the top center is the overlay: %d\n", ov ? IsWindowVisible(ov) : -1, hit == ov);
        CHECK(hit != ov);                                            /* nothing there can take input */
        save_screen("app-suggestions-only-no-indicator", top.x - 150, mi.rcWork.top, 300, 80);
        /* 2. the Open Dynamic Island shortcut reveals it, then the mode returns */
        make_foreground(c.hwnd);
        send_hotkey('I');
        CHECK(wait_visible(ov, true, 1500));
        printf("    Ctrl+Alt+I revealed the island: %s\n", ov && IsWindowVisible(ov) ? "yes" : "no");
        if (ov) {
            pump(400);
            RECT orr;
            GetWindowRect(ov, &orr);
            save_screen("app-suggestions-only-reveal", orr.left - 24, orr.top, orr.right - orr.left + 48, (orr.bottom - orr.top) + 16);
        }
        CHECK(wait_visible(ov, false, (DWORD)(LS_SHORTCUT_GRACE * 1000) + 3000));   /* never pointed at: closes, hides */
        printf("    after the reveal: overlay visible %d\n", ov ? IsWindowVisible(ov) : -1);
        CHECK(GetForegroundWindow() == c.hwnd);
        /* 3. the visibility shortcut: Hidden, then back to Suggestions only (not Always visible) */
        static char text[16384];
        DWORD len = 0;
        send_hotkey('H');
        pump(900);
        CHECK(ini_read(text, sizeof text, &len) && strstr(text, "island_visibility=2") && strstr(text, "island_last_visible=1"));
        send_hotkey('H');
        pump(900);
        CHECK(ini_read(text, sizeof text, &len) && strstr(text, "island_visibility=1"));
        CHECK(ov && !IsWindowVisible(ov));
        /* the General page shows Suggestions only as the chosen mode */
        HWND tray = tray_of(pi.dwProcessId);
        PostMessageW(tray, LS_WM_SETTINGS, 0, 0);
        HWND sw = NULL;
        for (int i = 0; i < 300 && !sw; i++) { sw = find_settings_of(pi.dwProcessId, NULL); if (!sw) pump(10); }
        CHECK(sw != NULL);
        if (sw) {
            PostMessageW(tray, LS_WM_SETTINGS_PAGE, 0, 0);          /* General */
            pump(500);
            RECT swr;
            GetWindowRect(sw, &swr);
            save_screen("settings-general-suggestions-only", swr.left, swr.top, swr.right - swr.left, swr.bottom - swr.top);
            PostMessageW(sw, WM_CLOSE, 0, 0);
            pump(400);
        }
        CHECK(ov && !IsWindowVisible(ov));                           /* settings never brings the indicator back */
        quit_app(&pi);
    } else CHECK(!"LangSwitch.exe did not start");
    /* 3b. Suggestions only with smart suggestions: a suggestion grows from the
     * top edge although the indicator is hidden, and the window goes again */
    ls_settings_defaults(&st);
    ls_settings_set_visibility(&st, LS_VIS_SUGGESTIONS);
    st.smart_mode = 1;
    ini_with(&st);
    make_foreground(c.hwnd);
    ls_kb_request(c.hwnd, g_en);
    wait_layout(c.pi.dwThreadId, g_en, 1000, NULL);
    if (launch_app(&pi)) {
        HWND ov = overlay_window(&pi);
        CHECK(ov != NULL);
        pump(800);
        CHECK(ov && !IsWindowVisible(ov));
        make_foreground(c.hwnd);
        SendMessageW(GetDlgItem(c.hwnd, 1), WM_SETTEXT, 0, (LPARAM)L"");
        type_text(L"sghl lk nhvl thvsd ld k,dsl ");
        bool shown = wait_visible(ov, true, 2500);
        pump(600);
        RECT box = { 0, 0, 0, 0 };
        bool tall = ov && island_box(ov, &box) && box.bottom - box.top > 60;
        printf("    Suggestions only, smart suggestion: window shown %s, surface %s\n", shown ? "yes" : "NO", tall ? "open" : "NOT OPEN");
        CHECK(shown && tall);
        if (ov) {
            RECT orr;
            GetWindowRect(ov, &orr);
            save_screen("app-suggestions-only-suggestion", orr.left - 100, orr.top, orr.right - orr.left + 200, 170);
        }
        wchar_t buf[512];
        SendMessageW(GetDlgItem(c.hwnd, 1), WM_GETTEXT, 512, (LPARAM)buf);
        CHECK(!wcscmp(buf, L"sghl lk nhvl thvsd ld k,dsl "));    /* a suggestion never edits on its own */
        if (tall) {
            click_at(box.right - 137, box.bottom - 26);              /* Dismiss (96 DPI on the runner) */
            bool gone = wait_visible(ov, false, 3000);
            printf("    after Dismiss: window hidden %s\n", gone ? "yes" : "NO");
            CHECK(gone);
        }
        SetCursorPos(50, 700);
        quit_app(&pi);
    } else CHECK(!"LangSwitch.exe did not start");
    /* 4. a version 1 file: show_island=0 becomes Hidden, and the file is rewritten */
    CHECK(ini_write_text("[CSL]\r\nversion=1\r\nshow_island=0\r\n"));
    if (launch_app(&pi)) {
        HWND ov = overlay_window(&pi);
        pump(1000);
        CHECK(ov && !IsWindowVisible(ov));
        static char text[16384];
        DWORD len = 0;
        CHECK(ini_read(text, sizeof text, &len));
        printf("    version 1 show_island=0 migrated: %s\n", strstr(text, "island_visibility=2") ? "island_visibility=2" : "NO");
        CHECK(strstr(text, "island_visibility=2") != NULL && strstr(text, "show_island") == NULL && strstr(text, "version=2") != NULL);
        send_hotkey('H');                                            /* back to Always visible */
        CHECK(wait_visible(ov, true, 1500));
        quit_app(&pi);
    } else CHECK(!"LangSwitch.exe did not start");
    CHECK(ini_write_text("[CSL]\r\nversion=1\r\nshow_island=1\r\n"));
    if (launch_app(&pi)) {
        HWND ov = overlay_window(&pi);
        CHECK(wait_visible(ov, true, 3000));                         /* visible -> Always visible */
        quit_app(&pi);
    } else CHECK(!"LangSwitch.exe did not start");
    stop_child(&c);
    ini_restore();
}

static BOOL title_dark(HWND w) {
    BOOL v = FALSE;
    if (FAILED(DwmGetWindowAttribute(w, 20, &v, sizeof v))) v = -1;
    return v;
}

TEST(settings_title_bar_theme_on_first_open_and_reopen) {
    if (!g_app) { NOT_RUN("settings_title_bar_theme_on_first_open_and_reopen", "LangSwitch.exe path not given"); return; }
    ini_backup();
    int themes[2] = { LS_THEME_DARK, LS_THEME_LIGHT };
    for (int k = 0; k < 2; k++) {
        ls_settings st;
        ls_settings_defaults(&st);
        st.theme = themes[k];
        ini_with(&st);
        PROCESS_INFORMATION pi;
        memset(&pi, 0, sizeof pi);
        if (!launch_app(&pi)) { CHECK(!"LangSwitch.exe did not start"); continue; }
        overlay_window(&pi);
        pump(500);
        HWND tray = tray_of(pi.dwProcessId);
        BOOL want = themes[k] == LS_THEME_DARK;
        for (int open = 0; open < 3; open++) {                       /* first open, then reopened twice */
            PostMessageW(tray, LS_WM_SETTINGS, 0, 0);
            HWND sw = NULL;
            for (int i = 0; i < 300 && !sw; i++) { sw = find_settings_of(pi.dwProcessId, NULL); if (!sw) Sleep(1); }
            BOOL first = sw ? title_dark(sw) : -1;                    /* as soon as the window is visible */
            pump(300);
            BOOL later = sw ? title_dark(sw) : -1;
            printf("    %s theme, open %d: title bar dark = %d when first visible, %d after 300 ms\n",
                   want ? "Dark" : "Light", open + 1, (int)first, (int)later);
            CHECK(sw != NULL);
            CHECK(first == want && later == want);
            if (sw && open == 0 && want) {
                RECT wr;
                GetWindowRect(sw, &wr);
                save_screen("settings-dark-title-bar-first-open", wr.left, wr.top, wr.right - wr.left, 120);
            }
            if (sw) PostMessageW(sw, WM_CLOSE, 0, 0);
            pump(300);
        }
        quit_app(&pi);
    }
    ini_restore();
}

static LRESULT CALLBACK fs_proc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_PAINT) {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        FillRect(dc, &ps.rcPaint, (HBRUSH)GetStockObject(BLACK_BRUSH));
        EndPaint(h, &ps);
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

TEST(fullscreen_hides_and_restores_maximized_does_not) {
    if (!g_app) { NOT_RUN("fullscreen_hides_and_restores_maximized_does_not", "LangSwitch.exe path not given"); return; }
    ini_backup();
    ls_settings st;
    ls_settings_defaults(&st);
    ini_with(&st);
    WNDCLASSEXW wc;
    memset(&wc, 0, sizeof wc);
    wc.cbSize = sizeof wc;
    wc.lpfnWndProc = fs_proc;
    wc.hInstance = GetModuleHandleW(NULL);
    wc.hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_ARROW);
    wc.lpszClassName = L"LangSwitch.TestFullscreen";
    RegisterClassExW(&wc);
    PROCESS_INFORMATION pi;
    memset(&pi, 0, sizeof pi);
    if (!launch_app(&pi)) { CHECK(!"LangSwitch.exe did not start"); ini_restore(); return; }
    HWND ov = overlay_window(&pi);
    SetCursorPos(50, 700);
    CHECK(wait_visible(ov, true, 3000));
    HMONITOR mon = MonitorFromPoint((POINT){ 0, 0 }, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO mi = { sizeof mi };
    GetMonitorInfoW(mon, &mi);
    RECT m = mi.rcMonitor;
    /* 1. an ordinary maximized window: the island stays */
    HWND mx = CreateWindowExW(0, wc.lpszClassName, L"LangSwitch maximized", WS_OVERLAPPEDWINDOW, 100, 100, 600, 400, NULL, NULL, wc.hInstance, NULL);
    ShowWindow(mx, SW_SHOWMAXIMIZED);
    bool fg = make_foreground(mx);
    pump(1500);
    printf("    maximized window in front (foreground %d): overlay visible %d\n", fg, ov ? IsWindowVisible(ov) : -1);
    CHECK(ov && IsWindowVisible(ov));
    /* 2. a borderless window covering the monitor: hidden while it is in front */
    HWND fs = CreateWindowExW(0, wc.lpszClassName, L"LangSwitch fullscreen", WS_POPUP, m.left, m.top, m.right - m.left, m.bottom - m.top,
                              NULL, NULL, wc.hInstance, NULL);
    ShowWindow(fs, SW_SHOW);
    if (!make_foreground(fs)) {
        NOT_RUN("fullscreen_hides_and_restores_maximized_does_not", "no interactive foreground");
    } else {
        double t0 = now_ms();
        bool hidden = wait_visible(ov, false, 3000);
        printf("    fullscreen in front: overlay hidden %s after %.0f ms\n", hidden ? "yes" : "NO", now_ms() - t0);
        CHECK(hidden);
        POINT top = { (m.left + m.right) / 2, m.top + 3 };
        CHECK(WindowFromPoint(top) == fs);                           /* nothing of CSL over the content */
        save_screen("app-fullscreen-suppressed", top.x - 150, m.top, 300, 80);
        /* the saved mode is untouched */
        static char text[16384];
        DWORD len = 0;
        pump(700);
        CHECK(ini_read(text, sizeof text, &len) && strstr(text, "island_visibility=0") != NULL);
        /* 3. fullscreen ends: the island comes back */
        DestroyWindow(fs);
        fs = NULL;
        make_foreground(mx);
        t0 = now_ms();
        bool back = wait_visible(ov, true, 3000);
        printf("    fullscreen ended: overlay back %s after %.0f ms\n", back ? "yes" : "NO", now_ms() - t0);
        CHECK(back);
        pump(300);
        save_screen("app-fullscreen-restored", (m.left + m.right) / 2 - 150, mi.rcWork.top, 300, 80);
    }
    if (fs) DestroyWindow(fs);
    DestroyWindow(mx);
    pump(200);
    quit_app(&pi);
    ini_restore();
}

int wmain(int argc, wchar_t **argv) {
    if (argc >= 3 && wcscmp(argv[1], L"--target") == 0)
        return run_target(argv[2], argc >= 4 ? argv[3] : NULL);
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    static char out[MAX_PATH];
    for (int i = 1; i < argc; i++) {
        if (wcsstr(argv[i], L".exe")) g_app = argv[i];
        else if (wcsstr(argv[i], L".bin")) g_lexicon = argv[i];
        else { WideCharToMultiByte(CP_UTF8, 0, argv[i], -1, out, MAX_PATH, NULL, NULL); g_out = out; }
    }

    /* Test layouts for this session: English (US), Persian, German, US-Dvorak. */
    g_en = find_loaded(L"00000409");
    g_fa = find_loaded(L"00000429");
    g_de = find_loaded(L"00000407");
    g_dvorak = find_loaded(L"00010409");
    printf("loaded layouts: en %p, fa %p, de %p, dvorak %p\n\n", (void *)g_en, (void *)g_fa, (void *)g_de, (void *)g_dvorak);
    if (!g_en || !g_fa || !g_de) { fprintf(stderr, "cannot load the test keyboard layouts\n"); return 77; }

    RUN(enumerate_and_label_layouts);
    RUN(duplicate_language_layouts_stay_distinct);
    RUN(dynamic_removal_and_addition);
    RUN(invalid_targets_are_refused);
    RUN(switch_foreground_app_and_keep_typing);
    RUN(per_application_layouts_follow_foreground);
    RUN(rejected_switch_keeps_real_state);
    RUN(overlay_window_does_not_take_focus);
    RUN(startup_registration_roundtrip);
    RUN(tray_icon_add_and_remove);
    if (g_lexicon) {
        FILE *lf = _wfopen(g_lexicon, L"rb");
        static char *lex;
        long ln = 0;
        if (lf) { fseek(lf, 0, SEEK_END); ln = ftell(lf); fseek(lf, 0, SEEK_SET); lex = malloc((size_t)ln); if (lex && fread(lex, 1, (size_t)ln, lf) != (size_t)ln) ln = 0; fclose(lf); }
        if (!lex || !ls_lex_init(lex, (size_t)ln)) printf("lexicon not loaded\n");
    }
    RUN(manual_correction_single_word_and_layout);
    RUN(manual_correction_multiline_and_mixed);
    RUN(manual_correction_refuses_unsafe_states);
    RUN(smart_suggestion_on_native_edit);
    RUN(edit_typing_produces_win_events);
    RUN(real_app_lifecycle_and_measurements);
    RUN(island_click_through_and_intentional_activation);
    RUN(settings_store_first_run_malformed_and_applied);
    RUN(settings_window_from_the_island_and_shortcut);
    RUN(real_app_correction);
    RUN(typing_continues_after_correction);
    RUN(visibility_modes_reveal_and_migration);
    RUN(settings_title_bar_theme_on_first_open_and_reopen);
    RUN(fullscreen_hides_and_restores_maximized_does_not);
    printf("%-44s NOT RUN (needs an elevated target; see docs)\n", "elevated_target_is_refused_safely");
    g_not_run++;
    printf("\n%d not run\n", g_not_run);
    return TEST_SUMMARY();
}
