/*
 * LangSwitch: keyboard layouts.
 *
 *  - Enumeration: GetKeyboardLayoutList, in the order Windows returns it. Each
 *    HKL stays a distinct entry; labels come from ls_make_labels.
 *  - Detection: the foreground window's focused GUI thread, read with
 *    GetForegroundWindow, GetGUIThreadInfo, GetWindowThreadProcessId and
 *    GetKeyboardLayout. Never the switcher's own thread.
 *  - Switching: WM_INPUTLANGCHANGEREQUEST posted to the target window. The
 *    target's DefWindowProc activates the layout in its own thread. The caller
 *    verifies the result by reading the thread's layout again.
 *
 * Nothing here hooks the keyboard, injects code, simulates keystrokes or
 * writes the registry.
 */
#include "ls_win.h"

#include <stdio.h>
#include <string.h>

/* ---- names ---- */

static void ls__ascii(const wchar_t *src, char *dst, size_t cap) {
    size_t i = 0;
    for (; src[i] && i + 1 < cap; i++) dst[i] = (src[i] < 128) ? (char)src[i] : '?';
    dst[i] = 0;
}

/* The KLID ("00000429", "00010409", "E0200411") of an HKL, used to find its name. */
static bool ls__klid(HKL hkl, wchar_t klid[KL_NAMELENGTH]) {
    WORD hi = HIWORD((ULONG_PTR)hkl);
    if ((hi & 0xF000) == 0xF000) {
        /* "Layout Id" variant: find the KLID whose Layout Id matches */
        WORD id = hi & 0x0FFF;
        HKEY root;
        if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\Keyboard Layouts", 0,
                          KEY_READ, &root) != ERROR_SUCCESS)
            return false;
        bool found = false;
        wchar_t sub[KL_NAMELENGTH + 8];
        for (DWORD i = 0; !found; i++) {
            DWORD n = (DWORD)(sizeof sub / sizeof sub[0]);
            if (RegEnumKeyExW(root, i, sub, &n, NULL, NULL, NULL, NULL) != ERROR_SUCCESS) break;
            wchar_t val[16];
            DWORD bytes = sizeof val;
            if (RegGetValueW(root, sub, L"Layout Id", RRF_RT_REG_SZ, NULL, val, &bytes) == ERROR_SUCCESS &&
                wcstoul(val, NULL, 16) == id && wcslen(sub) == KL_NAMELENGTH - 1) {
                wcscpy(klid, sub);
                found = true;
            }
        }
        RegCloseKey(root);
        return found;
    }
    if ((hi & 0xF000) == 0xE000)
        swprintf(klid, KL_NAMELENGTH, L"%08X", (unsigned)(ULONG_PTR)hkl);   /* IME */
    else
        swprintf(klid, KL_NAMELENGTH, L"%08X", (unsigned)hi);
    return true;
}

uint32_t ls_kb_klid(HKL hkl) {
    wchar_t klid[KL_NAMELENGTH];
    if (!ls__klid(hkl, klid)) return 0;
    return (uint32_t)wcstoul(klid, NULL, 16);
}

static void ls__layout_name(HKL hkl, wchar_t *out, size_t cap) {
    out[0] = 0;
    wchar_t klid[KL_NAMELENGTH];
    if (!ls__klid(hkl, klid)) return;
    wchar_t path[96];
    swprintf(path, 96, L"SYSTEM\\CurrentControlSet\\Control\\Keyboard Layouts\\%s", klid);
    HKEY key;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, path, 0, KEY_READ, &key) != ERROR_SUCCESS) return;
    DWORD bytes = (DWORD)(cap * sizeof(wchar_t));
    if (RegLoadMUIStringW(key, L"Layout Display Name", out, bytes, NULL, 0, NULL) != ERROR_SUCCESS) {
        bytes = (DWORD)(cap * sizeof(wchar_t));
        if (RegGetValueW(key, NULL, L"Layout Text", RRF_RT_REG_SZ, NULL, out, &bytes) != ERROR_SUCCESS) out[0] = 0;
    }
    RegCloseKey(key);
}

static void ls__describe(HKL hkl, ls_layout_info *info, wchar_t *name, size_t name_cap) {
    memset(info, 0, sizeof *info);
    info->layout_id = (uint32_t)(ULONG_PTR)hkl;
    LANGID lang = LOWORD((ULONG_PTR)hkl);
    wchar_t locale[LOCALE_NAME_MAX_LENGTH] = L"";
    wchar_t buf[96] = L"";
    name[0] = 0;
    if (LCIDToLocaleName(MAKELCID(lang, SORT_DEFAULT), locale, LOCALE_NAME_MAX_LENGTH, 0) > 0) {
        if (GetLocaleInfoEx(locale, LOCALE_SISO639LANGNAME, buf, 96) > 0) ls__ascii(buf, info->lang, sizeof info->lang);
        if (GetLocaleInfoEx(locale, LOCALE_SISO3166CTRYNAME, buf, 96) > 0) ls__ascii(buf, info->region, sizeof info->region);
        GetLocaleInfoEx(locale, LOCALE_SLOCALIZEDDISPLAYNAME, name, (int)name_cap);
    }
    wchar_t layout[96];
    ls__layout_name(hkl, layout, 96);
    if (layout[0]) {
        size_t n = wcslen(name);
        if (n && n + 4 < name_cap) { wcscat(name, L" - "); n += 3; }
        wcsncat(name, layout, name_cap - n - 1);
    }
    if (!name[0]) swprintf(name, name_cap, L"Keyboard layout %08X", (unsigned)(ULONG_PTR)hkl);
}

/* ---- enumeration ---- */

void ls_kb_enumerate(ls_layout_list *out) {
    memset(out, 0, sizeof *out);
    HKL hkls[LS_MAX_LAYOUTS * 4];
    int n = GetKeyboardLayoutList((int)(sizeof hkls / sizeof hkls[0]), hkls);
    if (n <= 0) return;
    if (n > LS_MAX_LAYOUTS) n = LS_MAX_LAYOUTS;
    ls_layout_info info[LS_MAX_LAYOUTS];
    char labels[LS_MAX_LAYOUTS][LS_LABEL_MAX];
    for (int i = 0; i < n; i++) {
        out->items[i].hkl = hkls[i];
        out->items[i].klid = ls_kb_klid(hkls[i]);
        ls__describe(hkls[i], &info[i], out->items[i].name, sizeof out->items[i].name / sizeof(wchar_t));
    }
    ls_make_labels(info, n, labels);
    for (int i = 0; i < n; i++) memcpy(out->items[i].label, labels[i], LS_LABEL_MAX);
    out->count = n;
}

bool ls_kb_same_list(const ls_layout_list *a, const ls_layout_list *b) {
    if (a->count != b->count) return false;
    for (int i = 0; i < a->count; i++)
        if (a->items[i].hkl != b->items[i].hkl) return false;
    return true;
}

int ls_kb_index_of(const ls_layout_list *list, HKL hkl) {
    if (!hkl) return -1;
    for (int i = 0; i < list->count; i++)
        if (list->items[i].hkl == hkl) return i;
    return -1;
}

/* ---- detection ---- */

typedef struct { HWND found; } ls__core_search;

static BOOL CALLBACK ls__find_core_window(HWND hwnd, LPARAM lp) {
    wchar_t cls[64];
    if (GetClassNameW(hwnd, cls, 64) && wcscmp(cls, L"Windows.UI.Core.CoreWindow") == 0) {
        ((ls__core_search *)lp)->found = hwnd;
        return FALSE;
    }
    return TRUE;
}

ls_kb_target ls_kb_query(void) {
    ls_kb_target t;
    memset(&t, 0, sizeof t);
    HWND fg = GetForegroundWindow();
    if (!fg || !IsWindow(fg)) return t;
    t.top = fg;
    t.focus = fg;
    t.thread = GetWindowThreadProcessId(fg, &t.process);
    if (!t.thread) return t;

    /* The thread that owns keyboard focus may differ from the top-level window's
     * (dialogs, embedded child windows). Ask the foreground thread. */
    GUITHREADINFO gti;
    memset(&gti, 0, sizeof gti);
    gti.cbSize = sizeof gti;
    if (GetGUIThreadInfo(t.thread, &gti) && gti.hwndFocus && IsWindow(gti.hwndFocus)) {
        DWORD pid = 0;
        DWORD tid = GetWindowThreadProcessId(gti.hwndFocus, &pid);
        if (tid) { t.focus = gti.hwndFocus; t.thread = tid; t.process = pid; }
    } else {
        /* Store and other UWP apps: input goes to a CoreWindow inside the frame. */
        wchar_t cls[64];
        if (GetClassNameW(fg, cls, 64) && wcscmp(cls, L"ApplicationFrameWindow") == 0) {
            ls__core_search s = { NULL };
            EnumChildWindows(fg, ls__find_core_window, (LPARAM)&s);
            if (s.found) {
                DWORD pid = 0;
                DWORD tid = GetWindowThreadProcessId(s.found, &pid);
                if (tid) { t.focus = s.found; t.thread = tid; t.process = pid; }
            }
        }
    }
    t.hkl = GetKeyboardLayout(t.thread);
    t.valid = t.hkl != NULL;
    return t;
}

HKL ls_kb_thread_layout(DWORD thread) {
    return thread ? GetKeyboardLayout(thread) : NULL;
}

/* ---- switching ---- */

ls_switch_status ls_kb_request(HWND hwnd, HKL hkl) {
    if (!hwnd || !IsWindow(hwnd)) return LS_SWITCH_NO_TARGET;
    SetLastError(ERROR_SUCCESS);
    if (PostMessageW(hwnd, WM_INPUTLANGCHANGEREQUEST, 0, (LPARAM)hkl)) return LS_SWITCH_SENT;
    return GetLastError() == ERROR_ACCESS_DENIED ? LS_SWITCH_DENIED : LS_SWITCH_FAILED;
}
