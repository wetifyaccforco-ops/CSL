/*
 * CSL: the settings store (%LOCALAPPDATA%\CSL\settings.ini) and the settings
 * window host (see include/ls_win.h).
 *
 * The window is an ordinary activating top-level window on the same thread
 * and message loop as the island: no second process, no second thread, no
 * modal loop. It has its own CUI context and software renderer (created when
 * it opens, destroyed when it closes, so a closed window costs nothing), the
 * same embedded fonts and icons, and draws only when something changed or an
 * animation runs. The island stays in its non-activating window.
 */
#include "ls_win.h"

#include <cui/cui_render.h>

#include <dwmapi.h>
#include <shlobj.h>
#include <stdio.h>
#include <string.h>
#include <wchar.h>

/* ---------------------------------------------------------------------- */
/* resources                                                              */

const void *ls_resource_data(int id, DWORD *size) {
    HRSRC r = FindResourceW(NULL, MAKEINTRESOURCEW(id), MAKEINTRESOURCEW(10) /* RT_RCDATA */);
    HGLOBAL h = r ? LoadResource(NULL, r) : NULL;
    *size = r ? SizeofResource(NULL, r) : 0;
    return h ? LockResource(h) : NULL;
}

/* ---------------------------------------------------------------------- */
/* store                                                                  */

bool ls_store_path(wchar_t *out, size_t cap) {
    PWSTR base = NULL;
    if (FAILED(SHGetKnownFolderPath(&FOLDERID_LocalAppData, KF_FLAG_DEFAULT, NULL, &base)) || !base) return false;
    int n = swprintf(out, cap, L"%ls\\CSL\\settings.ini", base);
    CoTaskMemFree(base);
    return n > 0 && (size_t)n < cap;
}

static bool ls__store_dir(wchar_t *dir, size_t cap) {
    if (!ls_store_path(dir, cap)) return false;
    wchar_t *slash = wcsrchr(dir, L'\\');
    if (!slash) return false;
    *slash = 0;
    return true;
}

/* The previous version's choices (HKCU\Software\LangSwitch), first run only. */
static bool ls__migrate(ls_settings *s) {
    bool any = false;
    DWORD v = 0, bytes = sizeof v;
    if (RegGetValueW(HKEY_CURRENT_USER, LS_PREFS_KEY, L"SmartMode", RRF_RT_REG_DWORD, NULL, &v, &bytes) == ERROR_SUCCESS && v <= 2) {
        s->smart_mode = (int)v;          /* validation turns a locked Automatic into Suggestions */
        any = true;
    }
    wchar_t buf[LS_MAX_EXCLUDED * 64 + 2];
    memset(buf, 0, sizeof buf);
    bytes = sizeof buf - 2 * sizeof(wchar_t);
    if (RegGetValueW(HKEY_CURRENT_USER, LS_PREFS_KEY, L"PausedApps", RRF_RT_REG_MULTI_SZ, NULL, buf, &bytes) == ERROR_SUCCESS) {
        for (const wchar_t *p = buf; *p; p += wcslen(p) + 1) {
            char u[LS_SET_APP_LEN];
            if (WideCharToMultiByte(CP_UTF8, 0, p, -1, u, (int)sizeof u, NULL, NULL) > 0 && ls_settings_add_app(s, u)) any = true;
        }
    }
    return any;
}

ls_store_origin ls_store_load(ls_settings *s, bool auto_allowed, bool *migrated) {
    ls_settings_defaults(s);
    if (migrated) *migrated = false;
    wchar_t path[MAX_PATH * 2];
    if (!ls_store_path(path, MAX_PATH * 2)) { ls_settings_validate(s, auto_allowed); return LS_STORE_NEW; }
    HANDLE f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE) {
        bool m = ls__migrate(s);
        if (migrated) *migrated = m;
        ls_settings_validate(s, auto_allowed);
        return LS_STORE_NEW;
    }
    LARGE_INTEGER size;
    ls_store_origin origin = LS_STORE_MALFORMED;
    if (GetFileSizeEx(f, &size) && size.QuadPart > 0 && size.QuadPart < 64 * 1024) {
        char *text = HeapAlloc(GetProcessHeap(), 0, (SIZE_T)size.QuadPart + 1);
        DWORD got = 0;
        if (text && ReadFile(f, text, (DWORD)size.QuadPart, &got, NULL) && got == (DWORD)size.QuadPart) {
            text[got] = 0;
            ls_ini_result r = ls_settings_from_ini(s, text, got);
            if (r.recognized) {
                origin = LS_STORE_LOADED;
                /* an older file (version 1 show_island) is rewritten in the current format */
                if (migrated && (r.migrated_visibility || r.version < LS_SETTINGS_VERSION)) *migrated = true;
            } else {
                ls_settings_defaults(s);
            }
        }
        if (text) HeapFree(GetProcessHeap(), 0, text);
    }
    CloseHandle(f);
    ls_settings_validate(s, auto_allowed);
    return origin;
}

bool ls_store_save(const ls_settings *s) {
    char text[8192];
    size_t n = ls_settings_to_ini(s, text, sizeof text);
    if (n == 0) return false;
    wchar_t dir[MAX_PATH * 2], path[MAX_PATH * 2], tmp[MAX_PATH * 2];
    if (!ls__store_dir(dir, MAX_PATH * 2) || !ls_store_path(path, MAX_PATH * 2)) return false;
    if (!CreateDirectoryW(dir, NULL) && GetLastError() != ERROR_ALREADY_EXISTS) return false;
    swprintf(tmp, MAX_PATH * 2, L"%ls.tmp", path);
    HANDLE f = CreateFileW(tmp, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE) return false;
    DWORD wrote = 0;
    bool ok = WriteFile(f, text, (DWORD)n, &wrote, NULL) && wrote == (DWORD)n && FlushFileBuffers(f);
    CloseHandle(f);
    if (ok) ok = MoveFileExW(tmp, path, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
    if (!ok) DeleteFileW(tmp);
    return ok;
}

void ls_prefs_from_settings(const ls_settings *s, bool smart_active, ls_prefs *p) {
    memset(p, 0, sizeof *p);
    p->smart = smart_active ? (ls_smart_mode)s->smart_mode : LS_SMART_OFF;
    for (int i = 0; i < s->app_count && p->excluded_count < LS_MAX_EXCLUDED; i++)
        if (MultiByteToWideChar(CP_UTF8, 0, s->apps[i], -1, p->excluded[p->excluded_count], 64) > 0) p->excluded_count++;
}

/* ---------------------------------------------------------------------- */
/* window                                                                 */

static cui_key ls__key(WPARAM vk) {
    if (vk >= 'A' && vk <= 'Z') return (cui_key)(CUI_KEY_A + (int)(vk - 'A'));
    if (vk >= '0' && vk <= '9') return (cui_key)(CUI_KEY_0 + (int)(vk - '0'));
    if (vk >= VK_F1 && vk <= VK_F12) return (cui_key)(CUI_KEY_F1 + (int)(vk - VK_F1));
    switch (vk) {
    case VK_TAB: return CUI_KEY_TAB;
    case VK_RETURN: return CUI_KEY_ENTER;
    case VK_ESCAPE: return CUI_KEY_ESCAPE;
    case VK_BACK: return CUI_KEY_BACKSPACE;
    case VK_DELETE: return CUI_KEY_DELETE;
    case VK_SPACE: return CUI_KEY_SPACE;
    case VK_LEFT: return CUI_KEY_LEFT;
    case VK_RIGHT: return CUI_KEY_RIGHT;
    case VK_UP: return CUI_KEY_UP;
    case VK_DOWN: return CUI_KEY_DOWN;
    case VK_HOME: return CUI_KEY_HOME;
    case VK_END: return CUI_KEY_END;
    case VK_PRIOR: return CUI_KEY_PAGE_UP;
    case VK_NEXT: return CUI_KEY_PAGE_DOWN;
    case VK_OEM_MINUS: return CUI_KEY_MINUS;
    case VK_OEM_PLUS: return CUI_KEY_EQUAL;
    case VK_OEM_COMMA: return CUI_KEY_COMMA;
    case VK_OEM_PERIOD: return CUI_KEY_PERIOD;
    case VK_OEM_2: return CUI_KEY_SLASH;
    }
    return CUI_KEY_NONE;
}

static int ls__mods(void) {
    int m = 0;
    if (GetKeyState(VK_SHIFT) & 0x8000) m |= CUI_MOD_SHIFT;
    if (GetKeyState(VK_CONTROL) & 0x8000) m |= CUI_MOD_CTRL;
    if (GetKeyState(VK_MENU) & 0x8000) m |= CUI_MOD_ALT;
    if ((GetKeyState(VK_LWIN) | GetKeyState(VK_RWIN)) & 0x8000) m |= CUI_MOD_SUPER;
    return m;
}

static float ls__s(const ls_settings_window *w) { return w->dpi ? (float)w->dpi / 96.0f : 1.0f; }

static void ls__free_bitmap(ls_settings_window *w) {
    if (w->mem_dc) {
        if (w->old_bitmap) SelectObject(w->mem_dc, w->old_bitmap);
        DeleteDC(w->mem_dc);
    }
    if (w->dib) DeleteObject(w->dib);
    w->mem_dc = NULL; w->dib = NULL; w->old_bitmap = NULL; w->bits = NULL; w->w = w->h = 0;
}

static bool ls__ensure_bitmap(ls_settings_window *w, int pw, int ph) {
    if (w->dib && pw == w->w && ph == w->h) return true;
    if (!w->mem_dc) {
        HDC screen = GetDC(NULL);
        w->mem_dc = CreateCompatibleDC(screen);
        ReleaseDC(NULL, screen);
        if (!w->mem_dc) return false;
    }
    BITMAPINFO bi;
    memset(&bi, 0, sizeof bi);
    bi.bmiHeader.biSize = sizeof bi.bmiHeader;
    bi.bmiHeader.biWidth = pw;
    bi.bmiHeader.biHeight = -ph;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    void *bits = NULL;
    HBITMAP dib = CreateDIBSection(w->mem_dc, &bi, DIB_RGB_COLORS, &bits, NULL, 0);
    if (!dib || !bits) return false;
    HGDIOBJ prev = SelectObject(w->mem_dc, dib);
    if (!w->old_bitmap) w->old_bitmap = prev;
    if (w->dib) DeleteObject(w->dib);
    w->dib = dib; w->bits = bits; w->w = pw; w->h = ph;
    return true;
}

/* The native title bar follows the settings window's effective theme. It is
 * set on each new window before its first visible frame (see
 * ls_settings_window_open), and again only when the theme changes. Windows 10
 * before 20H1 knows the attribute as 19. A visible window repaints its frame. */
static void ls__dark_title(ls_settings_window *w, bool dark) {
    BOOL v = dark ? TRUE : FALSE;
    if (FAILED(DwmSetWindowAttribute(w->hwnd, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &v, sizeof v)))
        DwmSetWindowAttribute(w->hwnd, 19, &v, sizeof v);
    if (IsWindowVisible(w->hwnd))
        SetWindowPos(w->hwnd, NULL, 0, 0, 0, 0, SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
}

static void ls__title_theme(ls_settings_window *w, bool dark) {
    if (w->hwnd && ls_title_theme_needs_apply(&w->title, dark)) ls__dark_title(w, dark);
}

static void ls__render(ls_settings_window *w) {
    if (!w->hwnd || !w->ui) return;
    RECT rc;
    GetClientRect(w->hwnd, &rc);
    int pw = rc.right - rc.left, ph = rc.bottom - rc.top;
    if (pw <= 0 || ph <= 0) return;
    float s = ls__s(w);
    ls_settings_info info;
    memset(&info, 0, sizeof info);
    w->info_fn(&info, w->user);
    ls__title_theme(w, info.dark);   /* per window: a reopened window gets it again */
    ls_settings_apply_theme(w->ui, &info);
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    float dt = w->last.QuadPart ? (float)((double)(now.QuadPart - w->last.QuadPart) / (double)w->qpf.QuadPart) : 0.0f;
    if (dt > 0.1f) dt = 0.1f;
    w->last = now;
    cui_set_viewport(w->ui, (float)pw / s, (float)ph / s, s);
    cui_begin_frame(w->ui, dt);
    ls_settings_result res;
    ls_settings_frame(w->ui, &info, &w->st, w->settings, &res);
    cui_end_frame(w->ui);
    const cui_draw_data *dd = cui_get_draw_data(w->ui);
    if (ls__ensure_bitmap(w, dd->width_px, dd->height_px)) {
        cui_sw_render(w->sw, dd, w->bits, w->w, w->h, w->w * 4, CUI_SW_BGRA);
        HDC dc = GetDC(w->hwnd);
        BitBlt(dc, 0, 0, w->w, w->h, w->mem_dc, 0, 0, SRCCOPY);
        ReleaseDC(w->hwnd, dc);
    }
    switch (cui_get_cursor(w->ui)) {
    case CUI_CURSOR_HAND: SetCursor(LoadCursorW(NULL, (LPCWSTR)IDC_HAND)); break;
    case CUI_CURSOR_TEXT: SetCursor(LoadCursorW(NULL, (LPCWSTR)IDC_IBEAM)); break;
    default: break;
    }
    bool more = cui_needs_redraw(w->ui) || cui_next_wakeup(w->ui) >= 0.0f;
    if (more) {
        float wake = cui_next_wakeup(w->ui);
        UINT ms = cui_needs_redraw(w->ui) || wake < 0 ? 15u : (UINT)(wake * 1000.0f) + 1u;
        SetTimer(w->hwnd, 1, ms < 15 ? 15 : ms, NULL);
        w->timer = true;
    } else if (w->timer) {
        KillTimer(w->hwnd, 1);
        w->timer = false;
    }
    w->recording = res.recording;
    w->result_fn(&res, w->user);
}

static LRESULT CALLBACK ls__settings_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    ls_settings_window *w = (ls_settings_window *)GetWindowLongPtrW(hwnd, GWLP_USERDATA);
    if (msg == WM_NCCREATE) {
        CREATESTRUCTW *cs = (CREATESTRUCTW *)lp;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)cs->lpCreateParams);
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
    if (!w || !w->ui) return DefWindowProcW(hwnd, msg, wp, lp);
    float s = ls__s(w);
    switch (msg) {
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(hwnd, &ps);
        if (w->mem_dc && w->dib) BitBlt(dc, 0, 0, w->w, w->h, w->mem_dc, 0, 0, SRCCOPY);
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_ERASEBKGND:
        return 1;
    case WM_SIZE:
        if (wp != SIZE_MINIMIZED) ls__render(w);
        return 0;
    case WM_GETMINMAXINFO: {
        MINMAXINFO *mm = (MINMAXINFO *)lp;
        UINT dpi = w->dpi ? w->dpi : 96;
        RECT r = { 0, 0, MulDiv((int)LS_SETTINGS_MIN_W, (int)dpi, 96), MulDiv((int)LS_SETTINGS_MIN_H, (int)dpi, 96) };
        AdjustWindowRectExForDpi(&r, WS_OVERLAPPEDWINDOW, FALSE, 0, dpi);
        mm->ptMinTrackSize.x = r.right - r.left;
        mm->ptMinTrackSize.y = r.bottom - r.top;
        return 0;
    }
    case WM_DPICHANGED: {
        w->dpi = HIWORD(wp);
        const RECT *r = (const RECT *)lp;
        SetWindowPos(hwnd, NULL, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
        ls__render(w);
        return 0;
    }
    case WM_TIMER:
        if (wp == 1) ls__render(w);
        return 0;
    case WM_MOUSEMOVE:
        if (!w->tracking) {
            TRACKMOUSEEVENT tme = { sizeof tme, TME_LEAVE, hwnd, 0 };
            if (TrackMouseEvent(&tme)) w->tracking = true;
        }
        cui_input_mouse_move(w->ui, (float)(short)LOWORD(lp) / s, (float)(short)HIWORD(lp) / s);
        ls__render(w);
        return 0;
    case WM_MOUSELEAVE:
        w->tracking = false;
        cui_input_mouse_leave(w->ui);
        ls__render(w);
        return 0;
    case WM_LBUTTONDOWN: case WM_LBUTTONUP: case WM_RBUTTONDOWN: case WM_RBUTTONUP: case WM_MBUTTONDOWN: case WM_MBUTTONUP:
    case WM_LBUTTONDBLCLK: {
        bool down = msg == WM_LBUTTONDOWN || msg == WM_RBUTTONDOWN || msg == WM_MBUTTONDOWN || msg == WM_LBUTTONDBLCLK;
        cui_mouse_button b = (msg == WM_RBUTTONDOWN || msg == WM_RBUTTONUP) ? CUI_MOUSE_RIGHT
                           : (msg == WM_MBUTTONDOWN || msg == WM_MBUTTONUP) ? CUI_MOUSE_MIDDLE : CUI_MOUSE_LEFT;
        if (down) SetCapture(hwnd); else ReleaseCapture();
        cui_input_mouse_move(w->ui, (float)(short)LOWORD(lp) / s, (float)(short)HIWORD(lp) / s);
        cui_input_mouse_button(w->ui, b, down);
        ls__render(w);
        return 0;
    }
    case WM_MOUSEWHEEL:
        cui_input_scroll(w->ui, 0, (float)GET_WHEEL_DELTA_WPARAM(wp) / (float)WHEEL_DELTA);
        ls__render(w);
        return 0;
    case WM_KEYDOWN: case WM_SYSKEYDOWN: case WM_KEYUP: case WM_SYSKEYUP: {
        bool down = msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN;
        cui_key k = ls__key(wp);
        bool alt_f4 = (msg == WM_SYSKEYDOWN && wp == VK_F4);
        if (k != CUI_KEY_NONE && !alt_f4) {
            cui_input_key(w->ui, k, down, ls__mods());
            ls__render(w);
        }
        /* while a shortcut is being recorded, Alt combinations are keys, not menu commands */
        if ((msg == WM_SYSKEYDOWN || msg == WM_SYSKEYUP) && (w->recording || k != CUI_KEY_NONE) && !alt_f4) return 0;
        break;
    }
    case WM_SYSCHAR:
        if (w->recording) return 0;
        break;
    case WM_CHAR: {
        wchar_t c = (wchar_t)wp;
        static wchar_t high;
        if (c >= 0xD800 && c <= 0xDBFF) { high = c; return 0; }
        wchar_t buf[3] = { 0 };
        if (c >= 0xDC00 && c <= 0xDFFF && high) { buf[0] = high; buf[1] = c; high = 0; }
        else if (c >= 0x20 && c != 0x7F) buf[0] = c;
        else return 0;
        char u[8];
        if (WideCharToMultiByte(CP_UTF8, 0, buf, -1, u, (int)sizeof u, NULL, NULL) > 0) { cui_input_text(w->ui, u); ls__render(w); }
        return 0;
    }
    case WM_SETFOCUS:
    case WM_KILLFOCUS:
        cui_input_focus(w->ui, msg == WM_SETFOCUS);
        ls__render(w);
        return 0;
    case WM_SETCURSOR:
        if (LOWORD(lp) == HTCLIENT) {
            cui_cursor c = cui_get_cursor(w->ui);
            SetCursor(LoadCursorW(NULL, c == CUI_CURSOR_HAND ? (LPCWSTR)IDC_HAND : c == CUI_CURSOR_TEXT ? (LPCWSTR)IDC_IBEAM : (LPCWSTR)IDC_ARROW));
            return TRUE;
        }
        break;
    case WM_CLOSE:
        DestroyWindow(hwnd);                   /* closes the window only; CSL keeps running */
        return 0;
    case WM_DESTROY: {
        ls_settings_result r;
        memset(&r, 0, sizeof r);
        r.shortcut_action = -1;
        r.quiet_request = -1;
        w->recording = false;
        if (w->timer) KillTimer(hwnd, 1);
        w->timer = false;
        cui_destroy(w->ui);
        cui_sw_destroy(w->sw);
        w->ui = NULL; w->sw = NULL;
        ls__free_bitmap(w);
        w->hwnd = NULL;
        w->result_fn(&r, w->user);             /* recording ended: global shortcuts come back */
        return 0;
    }
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

static bool ls__load_fonts(cui_ctx *ui) {
    cui_font f[LS_TYPE_COUNT];
    for (int i = 0; i < LS_TYPE_COUNT; i++) {
        DWORD n = 0;
        const void *d = ls_resource_data(LS_RES_FONT_FIRST + i, &n);
        if (!d || !n || (f[i] = cui_font_load_memory(ui, d, n, false)) < 0) return false;
    }
    DWORD n = 0;
    const void *d = ls_resource_data(LS_RES_ICONS, &n);
    cui_font icons = d ? cui_font_load_memory(ui, d, n, false) : -1;
    if (icons < 0) return false;
    cui_font_set_role(ui, CUI_FONT_BODY, f[LS_TYPE_BODY]);
    cui_font_set_role(ui, CUI_FONT_MEDIUM, f[LS_TYPE_CONTROL]);
    cui_font_set_role(ui, CUI_FONT_DISPLAY, f[LS_TYPE_HEADING]);
    cui_font_set_role(ui, CUI_FONT_MONO, f[LS_TYPE_BODY]);
    cui_font_set_role(ui, CUI_FONT_ICONS, icons);
    return true;
}

bool ls_settings_window_open(ls_settings_window *w, HINSTANCE inst, ls_settings *s, ls_settings_info_fn info,
                             ls_settings_result_fn result, void *user) {
    if (w->hwnd) {
        if (IsIconic(w->hwnd)) ShowWindow(w->hwnd, SW_RESTORE);
        SetForegroundWindow(w->hwnd);
        return true;
    }
    int page = w->st.inited ? w->st.page : 0;
    memset(w, 0, sizeof *w);
    w->inst = inst;
    w->settings = s;
    w->info_fn = info;
    w->result_fn = result;
    w->user = user;
    ls_settings_state_init(&w->st);
    w->st.page = page;
    QueryPerformanceFrequency(&w->qpf);
    w->sw = cui_sw_create();
    if (!w->sw) return false;
    cui_sw_set_threads(w->sw, 1);
    w->ui = cui_create(&(cui_ctx_desc){ .renderer = cui_sw_iface(w->sw), .no_default_fonts = true });
    if (!w->ui || !ls__load_fonts(w->ui)) {
        if (w->ui) cui_destroy(w->ui);
        cui_sw_destroy(w->sw);
        memset(w, 0, sizeof *w);
        return false;
    }
    WNDCLASSEXW wc;
    memset(&wc, 0, sizeof wc);
    wc.cbSize = sizeof wc;
    wc.style = CS_DBLCLKS;
    wc.lpfnWndProc = ls__settings_proc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_ARROW);
    wc.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(1));
    wc.lpszClassName = LS_SETTINGS_CLASS;
    if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return false;
    /* size for the monitor the pointer is on, centered in its work area */
    POINT pt;
    GetCursorPos(&pt);
    HMONITOR mon = MonitorFromPoint(pt, MONITOR_DEFAULTTOPRIMARY);
    ls_recti work;
    UINT dpi = 96;
    ls_monitor_info(mon, &work, &dpi);
    w->dpi = dpi;
    RECT r = { 0, 0, MulDiv((int)LS_SETTINGS_W_DIP, (int)dpi, 96), MulDiv((int)LS_SETTINGS_H_DIP, (int)dpi, 96) };
    AdjustWindowRectExForDpi(&r, WS_OVERLAPPEDWINDOW, FALSE, 0, dpi);
    int ww = r.right - r.left, wh = r.bottom - r.top;
    int x = work.left + ((work.right - work.left) - ww) / 2, y = work.top + ((work.bottom - work.top) - wh) / 2;
    if (x < work.left) x = work.left;
    if (y < work.top) y = work.top;
    w->hwnd = CreateWindowExW(0, LS_SETTINGS_CLASS, L"CSL Settings", WS_OVERLAPPEDWINDOW, x, y, ww, wh, NULL, NULL, inst, w);
    if (!w->hwnd) {
        cui_destroy(w->ui);
        cui_sw_destroy(w->sw);
        memset(w, 0, sizeof *w);
        return false;
    }
    {
        /* the title bar theme before anything can show the window */
        ls_settings_info ti;
        memset(&ti, 0, sizeof ti);
        w->info_fn(&ti, w->user);
        ls__title_theme(w, ti.dark);
    }
    UINT real = GetDpiForWindow(w->hwnd);
    if (real && real != dpi) {
        w->dpi = real;
        RECT r2 = { 0, 0, MulDiv((int)LS_SETTINGS_W_DIP, (int)real, 96), MulDiv((int)LS_SETTINGS_H_DIP, (int)real, 96) };
        AdjustWindowRectExForDpi(&r2, WS_OVERLAPPEDWINDOW, FALSE, 0, real);
        SetWindowPos(w->hwnd, NULL, 0, 0, r2.right - r2.left, r2.bottom - r2.top, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    }
    ls__render(w);
    ShowWindow(w->hwnd, SW_SHOWNORMAL);
    SetForegroundWindow(w->hwnd);
    return true;
}

void ls_settings_window_refresh(ls_settings_window *w) {
    if (w->hwnd) ls__render(w);
}

void ls_settings_window_show_page(ls_settings_window *w, int page) {
    if (page < 0 || page >= LS_PAGE_COUNT) return;
    w->st.page = page;
    if (w->hwnd) ls__render(w);
}

void ls_settings_window_close(ls_settings_window *w) {
    if (w->hwnd) DestroyWindow(w->hwnd);
}
