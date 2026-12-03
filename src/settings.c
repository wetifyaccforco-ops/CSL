/*
 * CSL settings model (see include/ls_settings.h).
 */
#include "ls_settings.h"
#include "ls_logic.h"

#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Windows virtual-key codes used here, as plain numbers. */
enum {
    VK_BACK_ = 0x08, VK_TAB_ = 0x09, VK_RETURN_ = 0x0D, VK_ESCAPE_ = 0x1B, VK_SPACE_ = 0x20,
    VK_PRIOR_ = 0x21, VK_NEXT_ = 0x22, VK_END_ = 0x23, VK_HOME_ = 0x24, VK_LEFT_ = 0x25, VK_UP_ = 0x26,
    VK_RIGHT_ = 0x27, VK_DOWN_ = 0x28, VK_INSERT_ = 0x2D, VK_DELETE_ = 0x2E, VK_F1_ = 0x70, VK_F4_ = 0x73,
    VK_F12_ = 0x7B, VK_F24_ = 0x87, VK_OEM_PLUS_ = 0xBB, VK_OEM_COMMA_ = 0xBC, VK_OEM_MINUS_ = 0xBD,
    VK_OEM_PERIOD_ = 0xBE, VK_OEM_2_ = 0xBF
};

static const struct { unsigned vk; const char *name; } LS_KEYS[] = {
    { VK_SPACE_, "Space" }, { VK_RETURN_, "Enter" }, { VK_ESCAPE_, "Escape" }, { VK_BACK_, "Backspace" },
    { VK_TAB_, "Tab" }, { VK_INSERT_, "Insert" }, { VK_DELETE_, "Delete" }, { VK_HOME_, "Home" }, { VK_END_, "End" },
    { VK_PRIOR_, "PageUp" }, { VK_NEXT_, "PageDown" }, { VK_LEFT_, "Left" }, { VK_RIGHT_, "Right" }, { VK_UP_, "Up" },
    { VK_DOWN_, "Down" }, { VK_OEM_MINUS_, "Minus" }, { VK_OEM_PLUS_, "Equal" }, { VK_OEM_COMMA_, "Comma" },
    { VK_OEM_PERIOD_, "Period" }, { VK_OEM_2_, "Slash" },
};

static const ls_hotkey LS_DEFAULT_KEYS[LS_SC_COUNT] = {
    { LS_MOD_CONTROL | LS_MOD_ALT, VK_SPACE_ },   /* Manual correction */
    { LS_MOD_CONTROL | LS_MOD_ALT, VK_BACK_ },    /* Undo correction */
    { LS_MOD_CONTROL | LS_MOD_ALT, 'I' },         /* Open Dynamic Island */
    { LS_MOD_CONTROL | LS_MOD_ALT, VK_RETURN_ },  /* Accept suggestion */
    { LS_MOD_CONTROL | LS_MOD_ALT, VK_ESCAPE_ },  /* Dismiss suggestion */
    { LS_MOD_CONTROL | LS_MOD_ALT, 'O' },         /* Open settings */
    { LS_MOD_CONTROL | LS_MOD_ALT, 'H' },         /* Toggle island visibility */
};

static const char *LS_SC_KEYS[LS_SC_COUNT] = {
    "shortcut_manual", "shortcut_undo", "shortcut_open_island", "shortcut_accept", "shortcut_dismiss",
    "shortcut_settings", "shortcut_visibility"
};

static const char *LS_SC_NAMES[LS_SC_COUNT] = {
    "Manual correction", "Undo correction", "Open Dynamic Island", "Accept suggestion", "Dismiss suggestion",
    "Open settings", "Toggle island visibility"
};

ls_hotkey ls_settings_default_shortcut(ls_shortcut_action a) {
    ls_hotkey none = { 0, 0 };
    return (a >= 0 && a < LS_SC_COUNT) ? LS_DEFAULT_KEYS[a] : none;
}

const char *ls_shortcut_action_name(ls_shortcut_action a) { return (a >= 0 && a < LS_SC_COUNT) ? LS_SC_NAMES[a] : "?"; }

void ls_settings_defaults(ls_settings *s) {
    memset(s, 0, sizeof *s);
    s->version = LS_SETTINGS_VERSION;
    s->island_visibility = LS_VIS_ALWAYS;
    s->island_last_visible = LS_VIS_ALWAYS;
    s->scale_pct = 100;
    s->idle_opacity = 65;
    s->active_opacity = 97;
    s->theme = LS_THEME_SYSTEM;
    s->position = LS_POS_TOP_CENTER;
    s->activation = LS_ACTIVATE_DELAYED;
    s->hover_delay_ms = 450;
    s->collapse_delay_ms = 250;
    s->click_through = true;
    s->drag_protection = true;
    s->animations = true;
    s->anim_ms = 180;
    s->feedback = true;
    s->lang_feedback = true;            /* on for the ordinary visible indicator */
    s->lang_feedback_hidden = false;    /* strict Suggestions only by default */
    s->hide_fullscreen = true;
    s->quiet = LS_QUIET_OFF;
    s->smart_mode = 0;                  /* a new installation starts with smart correction off */
    s->suggest_delay_ms = 700;
    s->trailing_space = true;
    for (int i = 0; i < LS_SC_COUNT; i++) s->shortcuts[i] = LS_DEFAULT_KEYS[i];
}

/* ---- validation ---- */

static int ls__clamp_step(int *v, int lo, int hi, int step, int def) {
    int old = *v, x = *v;
    if (x < lo || x > hi) {
        /* out of range: the nearest end, so a slightly off value keeps its intent */
        x = x < lo ? lo : hi;
    }
    if (step > 1) x = lo + ((x - lo + step / 2) / step) * step;
    if (x > hi) x = hi;
    (void)def;
    *v = x;
    return x != old;
}

static int ls__enum(int *v, int count, int def) {
    if (*v < 0 || *v >= count) { *v = def; return 1; }
    return 0;
}

int ls_settings_validate(ls_settings *s, bool auto_allowed) {
    int n = 0;
    if (s->version != LS_SETTINGS_VERSION) { s->version = LS_SETTINGS_VERSION; n++; }
    n += ls__enum(&s->island_visibility, LS_VIS_COUNT, LS_VIS_ALWAYS);
    if (s->island_last_visible != LS_VIS_ALWAYS && s->island_last_visible != LS_VIS_SUGGESTIONS) { s->island_last_visible = LS_VIS_ALWAYS; n++; }
    if (s->island_visibility != LS_VIS_HIDDEN && s->island_last_visible != s->island_visibility) {
        s->island_last_visible = s->island_visibility;    /* the visible mode in use is the one a toggle restores */
        n++;
    }
    n += ls__clamp_step(&s->scale_pct, LS_SCALE_MIN, LS_SCALE_MAX, 5, 100);
    n += ls__clamp_step(&s->idle_opacity, LS_IDLE_OPACITY_MIN, 100, 5, 65);
    n += ls__clamp_step(&s->active_opacity, LS_ACTIVE_OPACITY_MIN, 100, 1, 97);
    n += ls__enum(&s->theme, 3, LS_THEME_SYSTEM);
    n += ls__enum(&s->position, 3, LS_POS_TOP_CENTER);
    n += ls__enum(&s->activation, 4, LS_ACTIVATE_DELAYED);
    n += ls__clamp_step(&s->hover_delay_ms, LS_HOVER_DELAY_MIN, LS_HOVER_DELAY_MAX, 50, 450);
    n += ls__clamp_step(&s->collapse_delay_ms, 0, LS_COLLAPSE_DELAY_MAX, 50, 250);
    n += ls__clamp_step(&s->anim_ms, LS_ANIM_MIN, LS_ANIM_MAX, 10, 180);
    n += ls__enum(&s->quiet, 3, LS_QUIET_OFF);
    if (s->quiet != LS_QUIET_UNTIL && s->quiet_until != 0) { s->quiet_until = 0; n++; }
    if (s->quiet == LS_QUIET_UNTIL && s->quiet_until <= 0) { s->quiet = LS_QUIET_OFF; s->quiet_until = 0; n++; }
    n += ls__enum(&s->smart_mode, 3, 0);
    if (s->smart_mode == 2 && !auto_allowed) { s->smart_mode = 1; n++; }   /* locked: never Automatic */
    n += ls__clamp_step(&s->suggest_delay_ms, LS_SUGGEST_DELAY_MIN, LS_SUGGEST_DELAY_MAX, 100, 700);
    /* shortcuts: each valid and unique; otherwise its default, or none when that is taken */
    for (int i = 0; i < LS_SC_COUNT; i++) {
        ls_hotkey k = s->shortcuts[i];
        if (k.vk == 0) continue;                      /* none: allowed only for optional actions, fixed below */
        ls_shortcut_error e = ls_shortcut_check(NULL, (ls_shortcut_action)i, k);   /* duplicates: the first keeps it */
        if (e == LS_SC_OK) {
            bool dup_before = false;
            for (int j = 0; j < i; j++) if (ls_hotkey_equal(s->shortcuts[j], k)) dup_before = true;
            if (!dup_before) continue;
        }
        s->shortcuts[i].vk = 0;
        s->shortcuts[i].mods = 0;
        n++;
    }
    for (int i = 0; i < LS_SC_COUNT; i++) {
        if (s->shortcuts[i].vk != 0) continue;
        /* every action keeps a shortcut: the default when it is free */
        ls_hotkey d = LS_DEFAULT_KEYS[i];
        bool taken = false;
        for (int j = 0; j < LS_SC_COUNT; j++) if (j != i && ls_hotkey_equal(s->shortcuts[j], d)) taken = true;
        if (!taken) { s->shortcuts[i] = d; n++; }
    }
    /* apps: valid, unique, in order */
    int w = 0;
    for (int i = 0; i < s->app_count && i < LS_SET_MAX_APPS; i++) {
        char norm[LS_SET_APP_LEN];
        if (!ls_app_normalize(s->apps[i], norm, sizeof norm)) { n++; continue; }
        bool dup = false;
        for (int j = 0; j < w; j++) if (!strcmp(s->apps[j], norm)) dup = true;
        if (dup) { n++; continue; }
        if (strcmp(norm, s->apps[i])) n++;
        memcpy(s->apps[w++], norm, sizeof norm);
    }
    if (s->app_count > LS_SET_MAX_APPS || s->app_count < 0) n++;
    s->app_count = w;
    for (int i = w; i < LS_SET_MAX_APPS; i++) memset(s->apps[i], 0, LS_SET_APP_LEN);
    return n;
}

/* ---- shortcuts ---- */

bool ls_hotkey_supported_vk(unsigned vk) {
    if ((vk >= 'A' && vk <= 'Z') || (vk >= '0' && vk <= '9')) return true;
    if (vk >= VK_F1_ && vk <= VK_F24_) return true;
    for (size_t i = 0; i < sizeof LS_KEYS / sizeof LS_KEYS[0]; i++) if (LS_KEYS[i].vk == vk) return true;
    return false;
}

ls_shortcut_error ls_shortcut_check(const ls_settings *s, ls_shortcut_action action, ls_hotkey k) {
    if (k.vk == 0) return LS_SC_ERR_EMPTY;
    if (!ls_hotkey_supported_vk(k.vk)) return LS_SC_ERR_UNSUPPORTED;
    if (k.mods & ~(LS_MOD_ALT | LS_MOD_CONTROL | LS_MOD_SHIFT | LS_MOD_WIN)) return LS_SC_ERR_UNSUPPORTED;
    if (k.mods & LS_MOD_WIN) return LS_SC_ERR_WINDOWS_KEY;
    bool f_key = k.vk >= VK_F1_ && k.vk <= VK_F24_;
    /* Ctrl or Alt: bare keys, Shift+key and F-keys alone stay the applications' own */
    if (!(k.mods & (LS_MOD_CONTROL | LS_MOD_ALT))) return LS_SC_ERR_NEEDS_MODIFIER;
    unsigned m = k.mods & (LS_MOD_CONTROL | LS_MOD_ALT | LS_MOD_SHIFT);
    /* system shortcuts */
    if (m == LS_MOD_ALT && (k.vk == VK_TAB_ || k.vk == VK_ESCAPE_ || k.vk == VK_F4_ || k.vk == VK_SPACE_)) return LS_SC_ERR_RESERVED;
    if (m == (LS_MOD_ALT | LS_MOD_SHIFT) && (k.vk == VK_TAB_ || k.vk == VK_ESCAPE_)) return LS_SC_ERR_RESERVED;
    if ((m & LS_MOD_CONTROL) && !(m & LS_MOD_ALT) && k.vk == VK_ESCAPE_) return LS_SC_ERR_RESERVED;   /* Start, Task Manager */
    if ((m & (LS_MOD_CONTROL | LS_MOD_ALT)) == (LS_MOD_CONTROL | LS_MOD_ALT) && k.vk == VK_DELETE_) return LS_SC_ERR_RESERVED;
    if (m == LS_MOD_CONTROL && !f_key) {
        /* Ctrl + letter/digit/editing key is every application's own (copy, save, ...) */
        return LS_SC_ERR_RESERVED;
    }
    if (m == LS_MOD_ALT && ((k.vk >= 'A' && k.vk <= 'Z') || (k.vk >= '0' && k.vk <= '9'))) return LS_SC_ERR_RESERVED;   /* menu access keys */
    if (s) {
        for (int i = 0; i < LS_SC_COUNT; i++)
            if (i != (int)action && ls_hotkey_equal(s->shortcuts[i], k)) return LS_SC_ERR_DUPLICATE;
    }
    return LS_SC_OK;
}

const char *ls_shortcut_error_text(ls_shortcut_error e) {
    switch (e) {
    case LS_SC_OK: return "";
    case LS_SC_ERR_EMPTY: return "Press a key combination.";
    case LS_SC_ERR_NEEDS_MODIFIER: return "Use Ctrl or Alt with the key.";
    case LS_SC_ERR_WINDOWS_KEY: return "Windows key combinations are reserved for Windows.";
    case LS_SC_ERR_RESERVED: return "This combination is reserved by Windows or applications.";
    case LS_SC_ERR_UNSUPPORTED: return "This key cannot be used for a shortcut.";
    case LS_SC_ERR_DUPLICATE: return "Another CSL action already uses this shortcut.";
    }
    return "Invalid shortcut.";
}

char *ls_hotkey_format(ls_hotkey k, char *out, size_t cap) {
    if (!out || cap == 0) return out;
    out[0] = 0;
    if (k.vk == 0) { snprintf(out, cap, "None"); return out; }
    char key[16] = "";
    if ((k.vk >= 'A' && k.vk <= 'Z') || (k.vk >= '0' && k.vk <= '9')) { key[0] = (char)k.vk; key[1] = 0; }
    else if (k.vk >= VK_F1_ && k.vk <= VK_F24_) snprintf(key, sizeof key, "F%u", k.vk - VK_F1_ + 1);
    else {
        for (size_t i = 0; i < sizeof LS_KEYS / sizeof LS_KEYS[0]; i++)
            if (LS_KEYS[i].vk == k.vk) snprintf(key, sizeof key, "%s", LS_KEYS[i].name);
        if (!key[0]) snprintf(key, sizeof key, "0x%02X", k.vk);
    }
    snprintf(out, cap, "%s%s%s%s%s", (k.mods & LS_MOD_CONTROL) ? "Ctrl+" : "", (k.mods & LS_MOD_ALT) ? "Alt+" : "",
             (k.mods & LS_MOD_SHIFT) ? "Shift+" : "", (k.mods & LS_MOD_WIN) ? "Win+" : "", key);
    return out;
}

static bool ls__ieq(const char *a, size_t n, const char *b) {
    if (strlen(b) != n) return false;
    for (size_t i = 0; i < n; i++) if (tolower((unsigned char)a[i]) != tolower((unsigned char)b[i])) return false;
    return true;
}

bool ls_hotkey_parse(const char *text, ls_hotkey *out) {
    ls_hotkey k = { 0, 0 };
    if (!text) return false;
    while (*text == ' ') text++;
    if (ls__ieq(text, strlen(text), "none")) { *out = k; return true; }
    const char *p = text;
    for (;;) {
        const char *e = strchr(p, '+');
        size_t n = e ? (size_t)(e - p) : strlen(p);
        while (n > 0 && p[n - 1] == ' ') n--;
        if (n == 0) return false;
        if (e) {
            if (ls__ieq(p, n, "ctrl")) k.mods |= LS_MOD_CONTROL;
            else if (ls__ieq(p, n, "alt")) k.mods |= LS_MOD_ALT;
            else if (ls__ieq(p, n, "shift")) k.mods |= LS_MOD_SHIFT;
            else if (ls__ieq(p, n, "win")) k.mods |= LS_MOD_WIN;
            else return false;
            p = e + 1;
            while (*p == ' ') p++;
            continue;
        }
        if (n == 1 && isalnum((unsigned char)p[0])) k.vk = (unsigned)toupper((unsigned char)p[0]);
        else if ((p[0] == 'F' || p[0] == 'f') && n >= 2 && n <= 3 && isdigit((unsigned char)p[1])) {
            int f = atoi(p + 1);
            if (f < 1 || f > 24) return false;
            k.vk = (unsigned)(VK_F1_ + f - 1);
        } else {
            for (size_t i = 0; i < sizeof LS_KEYS / sizeof LS_KEYS[0]; i++)
                if (ls__ieq(p, n, LS_KEYS[i].name)) k.vk = LS_KEYS[i].vk;
        }
        if (k.vk == 0) return false;
        break;
    }
    *out = k;
    return true;
}

/* ---- applications ---- */

bool ls_app_normalize(const char *in, char *out, size_t cap) {
    if (!in || !out || cap < 6) return false;
    memset(out, 0, cap);
    while (*in == ' ') in++;
    size_t n = strlen(in);
    while (n > 0 && in[n - 1] == ' ') n--;
    if (n < 5 || n >= cap || n >= LS_SET_APP_LEN) return false;
    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)in[i];
        if (!(isalnum(c) || c == '.' || c == '_' || c == '-' || c == ' ' || c == '+' || c == '(' || c == ')')) return false;
        out[i] = (char)tolower(c);
    }
    out[n] = 0;
    return strcmp(out + n - 4, ".exe") == 0;
}

bool ls_settings_has_app(const ls_settings *s, const char *exe) {
    char norm[LS_SET_APP_LEN];
    if (!ls_app_normalize(exe, norm, sizeof norm)) return false;
    for (int i = 0; i < s->app_count; i++) if (!strcmp(s->apps[i], norm)) return true;
    return false;
}

bool ls_settings_add_app(ls_settings *s, const char *exe) {
    char norm[LS_SET_APP_LEN];
    if (!ls_app_normalize(exe, norm, sizeof norm) || ls_settings_has_app(s, norm) || s->app_count >= LS_SET_MAX_APPS) return false;
    memcpy(s->apps[s->app_count++], norm, sizeof norm);
    return true;
}

bool ls_settings_remove_app(ls_settings *s, const char *exe) {
    char norm[LS_SET_APP_LEN];
    if (!ls_app_normalize(exe, norm, sizeof norm)) return false;
    for (int i = 0; i < s->app_count; i++)
        if (!strcmp(s->apps[i], norm)) {
            memmove(s->apps[i], s->apps[i + 1], (size_t)(s->app_count - i - 1) * LS_SET_APP_LEN);
            s->app_count--;
            memset(s->apps[s->app_count], 0, LS_SET_APP_LEN);
            return true;
        }
    return false;
}

/* ---- island visibility ---- */

int ls_visibility_from_legacy(bool shown) { return shown ? LS_VIS_ALWAYS : LS_VIS_HIDDEN; }

void ls_settings_set_visibility(ls_settings *s, int mode) {
    if (mode < 0 || mode >= LS_VIS_COUNT) return;
    s->island_visibility = mode;
    if (mode != LS_VIS_HIDDEN) s->island_last_visible = mode;
}

void ls_settings_toggle_visibility(ls_settings *s) {
    if (s->island_visibility != LS_VIS_HIDDEN) {
        s->island_last_visible = ls_visibility_restore_target(s->island_visibility);
        s->island_visibility = LS_VIS_HIDDEN;
    } else {
        s->island_visibility = ls_visibility_restore_target(s->island_last_visible);
    }
}

/* ---- quiet mode ---- */

bool ls_quiet_active(const ls_settings *s, int64_t now) {
    if (s->quiet == LS_QUIET_MANUAL) return true;
    return s->quiet == LS_QUIET_UNTIL && now < s->quiet_until;
}

bool ls_quiet_expire(ls_settings *s, int64_t now) {
    if (s->quiet == LS_QUIET_UNTIL && now >= s->quiet_until) { s->quiet = LS_QUIET_OFF; s->quiet_until = 0; return true; }
    return false;
}

/* ---- INI ---- */

typedef struct ls__buf { char *p; size_t cap, len; bool overflow; } ls__buf;

static void ls__put(ls__buf *b, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    size_t room = b->len < b->cap ? b->cap - b->len : 0;
    int n = vsnprintf(b->p + (b->len < b->cap ? b->len : 0), room, fmt, ap);
    va_end(ap);
    if (n < 0 || (size_t)n >= room) b->overflow = true;
    else b->len += (size_t)n;
}

typedef enum { LS_K_INT, LS_K_BOOL, LS_K_I64 } ls__kind;
typedef struct { const char *key; ls__kind kind; size_t off; } ls__field;
#define LS_F(k, t, f) { k, t, offsetof(ls_settings, f) }
static const ls__field LS_FIELDS[] = {
    LS_F("island_visibility", LS_K_INT, island_visibility),
    LS_F("island_last_visible", LS_K_INT, island_last_visible),
    LS_F("scale_percent", LS_K_INT, scale_pct),
    LS_F("idle_opacity", LS_K_INT, idle_opacity),
    LS_F("active_opacity", LS_K_INT, active_opacity),
    LS_F("theme", LS_K_INT, theme),
    LS_F("position", LS_K_INT, position),
    LS_F("activation", LS_K_INT, activation),
    LS_F("activation_delay_ms", LS_K_INT, hover_delay_ms),
    LS_F("collapse_delay_ms", LS_K_INT, collapse_delay_ms),
    LS_F("idle_click_through", LS_K_BOOL, click_through),
    LS_F("drag_protection", LS_K_BOOL, drag_protection),
    LS_F("animations", LS_K_BOOL, animations),
    LS_F("animation_ms", LS_K_INT, anim_ms),
    LS_F("correction_feedback", LS_K_BOOL, feedback),
    LS_F("language_feedback", LS_K_BOOL, lang_feedback),
    LS_F("language_feedback_hidden", LS_K_BOOL, lang_feedback_hidden),
    LS_F("hide_in_fullscreen", LS_K_BOOL, hide_fullscreen),
    LS_F("quiet_mode", LS_K_INT, quiet),
    LS_F("quiet_until", LS_K_I64, quiet_until),
    LS_F("smart_mode", LS_K_INT, smart_mode),
    LS_F("suggestion_delay_ms", LS_K_INT, suggest_delay_ms),
    LS_F("trailing_space", LS_K_BOOL, trailing_space),
};

size_t ls_settings_to_ini(const ls_settings *s, char *out, size_t cap) {
    ls__buf b = { out, cap, 0, false };
    ls__put(&b, "; CSL settings. Edited by CSL; unknown keys are ignored.\r\n[CSL]\r\nversion=%d\r\n", LS_SETTINGS_VERSION);
    for (size_t i = 0; i < sizeof LS_FIELDS / sizeof LS_FIELDS[0]; i++) {
        const char *base = (const char *)s + LS_FIELDS[i].off;
        if (LS_FIELDS[i].kind == LS_K_BOOL) ls__put(&b, "%s=%d\r\n", LS_FIELDS[i].key, *(const bool *)base ? 1 : 0);
        else if (LS_FIELDS[i].kind == LS_K_INT) ls__put(&b, "%s=%d\r\n", LS_FIELDS[i].key, *(const int *)base);
        else ls__put(&b, "%s=%lld\r\n", LS_FIELDS[i].key, (long long)*(const int64_t *)base);
    }
    for (int i = 0; i < LS_SC_COUNT; i++) {
        char k[48];
        ls__put(&b, "%s=%s\r\n", LS_SC_KEYS[i], ls_hotkey_format(s->shortcuts[i], k, sizeof k));
    }
    ls__put(&b, "\r\n[Applications]\r\n");
    for (int i = 0; i < s->app_count && i < LS_SET_MAX_APPS; i++) ls__put(&b, "exclude=%s\r\n", s->apps[i]);
    if (b.overflow) { if (cap) out[0] = 0; return 0; }
    return b.len;
}

static bool ls__parse_int(const char *v, long long *out) {
    char *end;
    if (!*v) return false;
    long long x = strtoll(v, &end, 10);
    while (*end == ' ' || *end == '\t') end++;
    if (*end) return false;
    *out = x;
    return true;
}

ls_ini_result ls_settings_from_ini(ls_settings *s, const char *text, size_t len) {
    ls_ini_result r;
    memset(&r, 0, sizeof r);
    if (!text) return r;
    enum { SEC_NONE, SEC_CSL, SEC_APPS, SEC_OTHER } sec = SEC_NONE;
    bool apps_reset = false, have_section = false, have_version = false;
    bool have_visibility = false, legacy_seen = false, legacy_shown = true;
    size_t i = 0;
    if (len >= 3 && (unsigned char)text[0] == 0xEF && (unsigned char)text[1] == 0xBB && (unsigned char)text[2] == 0xBF) i = 3;
    while (i < len) {
        size_t e = i;
        while (e < len && text[e] != '\n' && text[e] != '\r') e++;
        char line[256];
        size_t n = e - i;
        if (n >= sizeof line) { r.bad_values++; n = 0; }
        memcpy(line, text + i, n);
        line[n] = 0;
        i = e;
        while (i < len && (text[i] == '\n' || text[i] == '\r')) i++;
        char *p = line;
        while (*p == ' ' || *p == '\t') p++;
        size_t pl = strlen(p);
        while (pl > 0 && (p[pl - 1] == ' ' || p[pl - 1] == '\t')) p[--pl] = 0;
        if (!*p || *p == ';' || *p == '#') continue;
        if (*p == '[') {
            if (!strcmp(p, "[CSL]")) { sec = SEC_CSL; have_section = true; }
            else if (!strcmp(p, "[Applications]")) sec = SEC_APPS;
            else sec = SEC_OTHER;
            continue;
        }
        char *eq = strchr(p, '=');
        if (!eq) { r.bad_values++; continue; }
        *eq = 0;
        char *key = p, *val = eq + 1;
        size_t kl = strlen(key);
        while (kl > 0 && key[kl - 1] == ' ') key[--kl] = 0;
        while (*val == ' ') val++;
        if (sec == SEC_APPS) {
            if (strcmp(key, "exclude")) { r.unknown_keys++; continue; }
            if (!apps_reset) { s->app_count = 0; apps_reset = true; }
            if (!ls_settings_add_app(s, val)) r.bad_values++;
            continue;
        }
        if (sec != SEC_CSL) { r.unknown_keys++; continue; }
        long long x;
        if (!strcmp(key, "version")) {
            if (ls__parse_int(val, &x)) { r.version = (int)x; have_version = true; } else r.bad_values++;
            continue;
        }
        if (!strcmp(key, "show_island")) {
            /* version 1: a visible / hidden switch, migrated below */
            if (ls__parse_int(val, &x) && (x == 0 || x == 1)) { legacy_seen = true; legacy_shown = x != 0; }
            else r.bad_values++;
            continue;
        }
        if (!strcmp(key, "island_visibility")) have_visibility = true;
        bool done = false;
        for (size_t f = 0; f < sizeof LS_FIELDS / sizeof LS_FIELDS[0] && !done; f++) {
            if (strcmp(key, LS_FIELDS[f].key)) continue;
            done = true;
            char *base = (char *)s + LS_FIELDS[f].off;
            if (!ls__parse_int(val, &x)) { r.bad_values++; break; }
            if (LS_FIELDS[f].kind == LS_K_BOOL) {
                if (x != 0 && x != 1) { r.bad_values++; break; }
                *(bool *)base = x != 0;
            } else if (LS_FIELDS[f].kind == LS_K_INT) {
                if (x < -1000000 || x > 1000000) { r.bad_values++; break; }
                *(int *)base = (int)x;
            } else {
                *(int64_t *)base = (int64_t)x;
            }
        }
        for (int a = 0; a < LS_SC_COUNT && !done; a++) {
            if (strcmp(key, LS_SC_KEYS[a])) continue;
            done = true;
            ls_hotkey k;
            if (ls_hotkey_parse(val, &k)) s->shortcuts[a] = k;
            else r.bad_values++;
        }
        if (!done) r.unknown_keys++;
    }
    if (legacy_seen && !have_visibility) {
        ls_settings_set_visibility(s, ls_visibility_from_legacy(legacy_shown));
        r.migrated_visibility = true;
    }
    r.recognized = have_section && have_version;
    return r;
}
