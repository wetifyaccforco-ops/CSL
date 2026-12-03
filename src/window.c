/*
 * LangSwitch: the overlay window.
 *
 * A WS_POPUP window with WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE |
 * WS_EX_TOPMOST. CUI's software renderer draws premultiplied BGRA into a DIB
 * section and UpdateLayeredWindow composites it with per-pixel alpha, so the
 * rounded corners are truly transparent and the desktop shows through the
 * island. The window region follows the island's shape every frame
 * (ls_overlay_set_region), so the transparent parts never take the mouse.
 * The overall idle/hover opacity is the BLENDFUNCTION's SourceConstantAlpha,
 * so a fade never moves or resizes the window.
 *
 *  - Never activated: WS_EX_NOACTIVATE plus MA_NOACTIVATE for WM_MOUSEACTIVATE
 *    (in main.c), shown with SW_SHOWNOACTIVATE and positioned with
 *    SWP_NOACTIVATE. Clicking it leaves the foreground window and its keyboard
 *    focus untouched.
 *  - No taskbar button and no Alt+Tab entry: WS_EX_TOOLWINDOW, no owner.
 *  - Per-monitor DPI: sizes come from the monitor's effective DPI.
 */
#include "ls_win.h"

#include <commctrl.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <shellscalingapi.h>
#include <string.h>

bool ls_overlay_create(ls_overlay *o, HINSTANCE inst, WNDPROC proc, void *user) {
    memset(o, 0, sizeof *o);
    WNDCLASSEXW wc;
    memset(&wc, 0, sizeof wc);
    wc.cbSize = sizeof wc;
    wc.lpfnWndProc = proc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_ARROW);
    wc.lpszClassName = LS_OVERLAY_CLASS;
    if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return false;
    o->hwnd = CreateWindowExW(LS_OVERLAY_EXSTYLE | WS_EX_TRANSPARENT, LS_OVERLAY_CLASS, L"LangSwitch", WS_POPUP,
                              0, 0, 1, 1, NULL, NULL, inst, user);
    if (!o->hwnd) return false;
    o->click_through = o->click_through_known = true;
    HDC screen = GetDC(NULL);
    o->mem_dc = CreateCompatibleDC(screen);
    ReleaseDC(NULL, screen);
    if (!o->mem_dc) return false;

    o->tooltip = CreateWindowExW(WS_EX_TOPMOST | WS_EX_NOACTIVATE | WS_EX_TRANSPARENT, TOOLTIPS_CLASSW, NULL,
                                 WS_POPUP | TTS_NOPREFIX | TTS_ALWAYSTIP, CW_USEDEFAULT, CW_USEDEFAULT,
                                 CW_USEDEFAULT, CW_USEDEFAULT, o->hwnd, NULL, inst, NULL);
    return true;
}

/* Idle: WS_EX_TRANSPARENT, so every click and drag over the island goes to the
 * window underneath, natively and exactly once (nothing is intercepted or
 * replayed). Open: the window takes input, within its region only. */
void ls_overlay_set_click_through(ls_overlay *o, bool through) {
    if (!o->hwnd || (o->click_through_known && o->click_through == through)) return;
    LONG_PTR ex = GetWindowLongPtrW(o->hwnd, GWL_EXSTYLE);
    LONG_PTR want = through ? (ex | WS_EX_TRANSPARENT) : (ex & ~(LONG_PTR)WS_EX_TRANSPARENT);
    if (want != ex) SetWindowLongPtrW(o->hwnd, GWL_EXSTYLE, want);
    o->click_through = through;
    o->click_through_known = true;
}

void ls_overlay_destroy(ls_overlay *o) {
    if (o->tooltip) { DestroyWindow(o->tooltip); o->tooltip = NULL; }
    if (o->mem_dc) {
        if (o->old_bitmap) SelectObject(o->mem_dc, o->old_bitmap);
        DeleteDC(o->mem_dc);
        o->mem_dc = NULL;
    }
    if (o->dib) { DeleteObject(o->dib); o->dib = NULL; }
    if (o->hwnd) { DestroyWindow(o->hwnd); o->hwnd = NULL; }
    o->bits = NULL;
}

bool ls_overlay_resize_bitmap(ls_overlay *o, int w, int h) {
    if (w <= 0 || h <= 0) return false;
    if (o->dib && w == o->w && h == o->h) return true;
    BITMAPINFO bi;
    memset(&bi, 0, sizeof bi);
    bi.bmiHeader.biSize = sizeof bi.bmiHeader;
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = -h;            /* top-down, like CUI's buffer */
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    void *bits = NULL;
    HBITMAP dib = CreateDIBSection(o->mem_dc, &bi, DIB_RGB_COLORS, &bits, NULL, 0);
    if (!dib || !bits) return false;
    HGDIOBJ prev = SelectObject(o->mem_dc, dib);
    if (!o->old_bitmap) o->old_bitmap = prev;
    if (o->dib) DeleteObject(o->dib);
    o->dib = dib;
    o->bits = bits;
    o->w = w;
    o->h = h;
    return true;
}

bool ls_overlay_present(ls_overlay *o, int x, int y, BYTE alpha) {
    if (!o->hwnd || !o->dib) return false;
    GdiFlush();
    POINT dst = { x, y }, src = { 0, 0 };
    SIZE size = { o->w, o->h };
    BLENDFUNCTION bf = { AC_SRC_OVER, 0, alpha, AC_SRC_ALPHA };
    HDC screen = GetDC(NULL);
    BOOL ok = UpdateLayeredWindow(o->hwnd, screen, &dst, &size, o->mem_dc, &src, 0, &bf, ULW_ALPHA);
    ReleaseDC(NULL, screen);
    if (ok) { o->x = x; o->y = y; }
    return ok != 0;
}

void ls_overlay_show(ls_overlay *o, bool show) {
    if (!o->hwnd) return;
    if (show) {
        ShowWindow(o->hwnd, SW_SHOWNOACTIVATE);
        ls_overlay_raise(o);
    } else {
        ShowWindow(o->hwnd, SW_HIDE);
    }
    o->visible = show;
}

void ls_overlay_raise(ls_overlay *o) {
    if (o->hwnd && o->visible)
        SetWindowPos(o->hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
}

HMONITOR ls_pick_monitor(HWND foreground) {
    if (foreground && IsWindow(foreground)) {
        wchar_t cls[32];
        /* The desktop and the taskbar belong to no particular monitor: keep the primary. */
        bool shell = GetClassNameW(foreground, cls, 32) &&
                     (!wcscmp(cls, L"Progman") || !wcscmp(cls, L"WorkerW"));
        if (!shell) return MonitorFromWindow(foreground, MONITOR_DEFAULTTOPRIMARY);
    }
    POINT origin = { 0, 0 };
    return MonitorFromPoint(origin, MONITOR_DEFAULTTOPRIMARY);
}

bool ls_monitor_info(HMONITOR mon, ls_recti *work, UINT *dpi) {
    MONITORINFO mi;
    memset(&mi, 0, sizeof mi);
    mi.cbSize = sizeof mi;
    if (!mon || !GetMonitorInfoW(mon, &mi)) return false;
    work->left = mi.rcWork.left; work->top = mi.rcWork.top;
    work->right = mi.rcWork.right; work->bottom = mi.rcWork.bottom;
    UINT dx = 96, dy = 96;
    if (FAILED(GetDpiForMonitor(mon, MDT_EFFECTIVE_DPI, &dx, &dy))) dx = 96;
    *dpi = dx ? dx : 96;
    return true;
}

bool ls_overlay_set_region(ls_overlay *o, float x, float w, float h, float radius) {
    if (!o->hwnd) return false;
    if (o->rgn_valid && o->rgn_x == x && o->rgn_w == w && o->rgn_h == h && o->rgn_r == radius) return true;
    /* The region is built from pixel rows that contain every pixel the
     * antialiased shape touches (plus one pixel of margin). A region that
     * follows the shape exactly (CreateRoundRectRgn) is binary: it cuts the
     * partially covered edge pixels away, which is what made the curved edge
     * of the compact indicator look jagged. The margin pixels the region now
     * keeps carry the renderer's fractional alpha (or none), and the layered
     * window composites them with per-pixel alpha. */
    static int x0[LS_REGION_MAX_ROWS], x1[LS_REGION_MAX_ROWS];
    int rows = ls_island_region_rows(x, w, h, radius, LS_REGION_MAX_ROWS, x0, x1);
    if (rows <= 0) return false;
    static BYTE buf[sizeof(RGNDATAHEADER) + sizeof(RECT) * LS_REGION_MAX_ROWS];
    RGNDATA *rd = (RGNDATA *)buf;
    RECT *rc = (RECT *)rd->Buffer;
    int n = 0;
    RECT bound = { 0x7fffffff, 0x7fffffff, -0x7fffffff, -0x7fffffff };
    for (int y = 0; y < rows; y++) {
        if (x1[y] <= x0[y]) continue;
        rc[n].left = x0[y]; rc[n].right = x1[y]; rc[n].top = y; rc[n].bottom = y + 1;
        if (rc[n].left < bound.left) bound.left = rc[n].left;
        if (rc[n].right > bound.right) bound.right = rc[n].right;
        if (y < bound.top) bound.top = y;
        if (y + 1 > bound.bottom) bound.bottom = y + 1;
        n++;
    }
    if (n == 0) return false;
    memset(&rd->rdh, 0, sizeof rd->rdh);
    rd->rdh.dwSize = sizeof(RGNDATAHEADER);
    rd->rdh.iType = RDH_RECTANGLES;
    rd->rdh.nCount = (DWORD)n;
    rd->rdh.nRgnSize = (DWORD)(sizeof(RECT) * (size_t)n);
    rd->rdh.rcBound = bound;
    HRGN rgn = ExtCreateRegion(NULL, (DWORD)(sizeof(RGNDATAHEADER) + sizeof(RECT) * (size_t)n), rd);
    if (!rgn) return false;
    if (!SetWindowRgn(o->hwnd, rgn, FALSE)) { DeleteObject(rgn); return false; }   /* the system owns it on success */
    o->rgn_valid = true;
    o->rgn_x = x; o->rgn_w = w; o->rgn_h = h; o->rgn_r = radius;
    return true;
}

void ls_overlay_set_tooltips(ls_overlay *o, const ls_layout_list *list, const ls_geometry *geo, float offset_x,
                             const bool *ambiguous, float scale) {
    if (!o->tooltip) return;
    /* remove the old tools */
    for (UINT id = 1; id <= LS_MAX_LAYOUTS; id++) {
        TOOLINFOW ti;
        memset(&ti, 0, sizeof ti);
        ti.cbSize = sizeof ti;
        ti.hwnd = o->hwnd;
        ti.uId = id;
        SendMessageW(o->tooltip, TTM_DELTOOLW, 0, (LPARAM)&ti);
    }
    for (int i = 0; i < geo->count && i < list->count; i++) {
        if (!ambiguous || !ambiguous[i]) continue;   /* EN, FA: the label says it all */
        TOOLINFOW ti;
        memset(&ti, 0, sizeof ti);
        ti.cbSize = sizeof ti;
        ti.uFlags = TTF_SUBCLASS;
        ti.hwnd = o->hwnd;
        ti.uId = (UINT_PTR)(i + 1);
        ls_rectf s = geo->segments[i];
        ti.rect.left = (LONG)((offset_x + s.x) * scale);
        ti.rect.top = 0;
        ti.rect.right = (LONG)((offset_x + s.x + s.w) * scale + 0.5f);
        ti.rect.bottom = (LONG)(geo->height * scale + 0.5f);
        ti.lpszText = (LPWSTR)list->items[i].name;
        SendMessageW(o->tooltip, TTM_ADDTOOLW, 0, (LPARAM)&ti);
    }
}

/* ---- fullscreen awareness ---- */

bool ls_fullscreen_foreground(DWORD own_pid) {
    ls_fullscreen_probe p;
    memset(&p, 0, sizeof p);
    HWND fg = GetForegroundWindow();
    if (!fg || !IsWindow(fg)) return false;
    DWORD pid = 0;
    GetWindowThreadProcessId(fg, &pid);
    p.own = pid == own_pid;
    wchar_t cls[64];
    if (GetClassNameW(fg, cls, 64))
        p.shell = !wcscmp(cls, L"Progman") || !wcscmp(cls, L"WorkerW") || !wcscmp(cls, L"Shell_TrayWnd") ||
                  !wcscmp(cls, L"Shell_SecondaryTrayWnd");
    BOOL cloaked = FALSE;
    if (FAILED(DwmGetWindowAttribute(fg, DWMWA_CLOAKED, &cloaked, sizeof cloaked))) cloaked = FALSE;
    p.cloaked = !IsWindowVisible(fg) || IsIconic(fg) || cloaked;
    RECT wr;
    if (!GetWindowRect(fg, &wr)) return false;
    HMONITOR mon = MonitorFromWindow(fg, MONITOR_DEFAULTTONULL);
    MONITORINFO mi;
    memset(&mi, 0, sizeof mi);
    mi.cbSize = sizeof mi;
    if (!mon || !GetMonitorInfoW(mon, &mi)) return false;
    p.has_window = true;
    p.window = (ls_recti){ wr.left, wr.top, wr.right, wr.bottom };
    p.monitor = (ls_recti){ mi.rcMonitor.left, mi.rcMonitor.top, mi.rcMonitor.right, mi.rcMonitor.bottom };
    p.work = (ls_recti){ mi.rcWork.left, mi.rcWork.top, mi.rcWork.right, mi.rcWork.bottom };
    p.maximized = IsZoomed(fg) != 0;
    p.caption = (GetWindowLongPtrW(fg, GWL_STYLE) & WS_CAPTION) == WS_CAPTION;
    /* the shell is asked only when the geometry alone is not conclusive */
    bool covers = wr.left <= mi.rcMonitor.left && wr.top <= mi.rcMonitor.top && wr.right >= mi.rcMonitor.right &&
                  wr.bottom >= mi.rcMonitor.bottom;
    if (covers && (p.maximized || p.caption)) {
        QUERY_USER_NOTIFICATION_STATE q = QUNS_ACCEPTS_NOTIFICATIONS;
        if (SUCCEEDED(SHQueryUserNotificationState(&q))) p.shell_state = (int)q;
    }
    return ls_fullscreen_detect(&p);
}
