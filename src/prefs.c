/*
 * LangSwitch: preferences and the embedded lexicon.
 *
 * Only non-sensitive choices are stored, under HKCU\Software\LangSwitch:
 * the smart correction mode (DWORD SmartMode) and the applications it is
 * paused for (REG_MULTI_SZ PausedApps, executable names). Never any text.
 */
#include "ls_win.h"

#include <string.h>
#include <wchar.h>

void ls_prefs_load(ls_prefs *p) {
    memset(p, 0, sizeof *p);
    DWORD v = 0, bytes = sizeof v;
    if (RegGetValueW(HKEY_CURRENT_USER, LS_PREFS_KEY, L"SmartMode", RRF_RT_REG_DWORD, NULL, &v, &bytes) == ERROR_SUCCESS && v <= LS_SMART_AUTO)
        p->smart = (ls_smart_mode)v;
    wchar_t buf[LS_MAX_EXCLUDED * 64 + 2];
    bytes = sizeof buf - 2 * sizeof(wchar_t);
    memset(buf, 0, sizeof buf);
    if (RegGetValueW(HKEY_CURRENT_USER, LS_PREFS_KEY, L"PausedApps", RRF_RT_REG_MULTI_SZ, NULL, buf, &bytes) == ERROR_SUCCESS) {
        for (const wchar_t *s = buf; *s && p->excluded_count < LS_MAX_EXCLUDED; s += wcslen(s) + 1) {
            if (wcslen(s) < 64) wcscpy(p->excluded[p->excluded_count++], s);
        }
    }
}

bool ls_prefs_save(const ls_prefs *p) {
    HKEY key;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, LS_PREFS_KEY, 0, NULL, 0, KEY_SET_VALUE, NULL, &key, NULL) != ERROR_SUCCESS) return false;
    DWORD v = (DWORD)p->smart;
    bool ok = RegSetValueExW(key, L"SmartMode", 0, REG_DWORD, (const BYTE *)&v, sizeof v) == ERROR_SUCCESS;
    wchar_t buf[LS_MAX_EXCLUDED * 64 + 2];
    size_t o = 0;
    for (int i = 0; i < p->excluded_count; i++) {
        size_t n = wcslen(p->excluded[i]);
        memcpy(buf + o, p->excluded[i], (n + 1) * sizeof(wchar_t));
        o += n + 1;
    }
    buf[o++] = 0;
    if (o == 1) buf[o++] = 0;
    ok &= RegSetValueExW(key, L"PausedApps", 0, REG_MULTI_SZ, (const BYTE *)buf, (DWORD)(o * sizeof(wchar_t))) == ERROR_SUCCESS;
    RegCloseKey(key);
    return ok;
}

bool ls_prefs_is_excluded(const ls_prefs *p, const wchar_t *exe) {
    if (!exe || !exe[0]) return false;
    for (int i = 0; i < p->excluded_count; i++) if (!_wcsicmp(p->excluded[i], exe)) return true;
    return false;
}

void ls_prefs_toggle_excluded(ls_prefs *p, const wchar_t *exe) {
    if (!exe || !exe[0] || wcslen(exe) >= 64) return;
    for (int i = 0; i < p->excluded_count; i++)
        if (!_wcsicmp(p->excluded[i], exe)) {
            memmove(p->excluded[i], p->excluded[i + 1], (size_t)(p->excluded_count - i - 1) * sizeof p->excluded[0]);
            p->excluded_count--;
            return;
        }
    if (p->excluded_count < LS_MAX_EXCLUDED) {
        wcscpy(p->excluded[p->excluded_count], exe);
        _wcslwr(p->excluded[p->excluded_count]);
        p->excluded_count++;
    }
}

void ls_process_exe(DWORD pid, wchar_t *out, int cap) {
    out[0] = 0;
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!h) return;
    wchar_t path[MAX_PATH];
    DWORD n = MAX_PATH;
    if (QueryFullProcessImageNameW(h, 0, path, &n)) {
        const wchar_t *name = wcsrchr(path, L'\\');
        name = name ? name + 1 : path;
        wcsncpy(out, name, (size_t)cap - 1);
        out[cap - 1] = 0;
        _wcslwr(out);
    }
    CloseHandle(h);
}

bool ls_lexicon_load(void) {
    if (ls_lex_ready()) return true;
    HRSRC r = FindResourceW(NULL, MAKEINTRESOURCEW(LS_LEXICON_RESOURCE), MAKEINTRESOURCEW(10) /* RT_RCDATA */);
    if (!r) return false;
    HGLOBAL g = LoadResource(NULL, r);
    const void *data = g ? LockResource(g) : NULL;
    DWORD size = SizeofResource(NULL, r);
    return data && size && ls_lex_init(data, size);   /* mapped image memory: nothing copied */
}
