/*
 * CSL settings: one validated preference model, its defaults, its versioned
 * INI form and shortcut validation. Pure C99, no Windows dependency (shortcut
 * keys use Windows virtual-key numbers and MOD_* bits as plain values), so
 * every rule here is unit tested on all platforms.
 *
 * Stored: appearance, interaction, correction and shortcut choices and the
 * application exclusion list (executable names). Never stored: typed or
 * selected text, candidates, clipboard, undo data or anything an editor shows.
 */
#ifndef LS_SETTINGS_H
#define LS_SETTINGS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* 2: island_visibility (three modes) replaces show_island; language change
 * feedback and fullscreen awareness. A version 1 file is migrated on load. */
#define LS_SETTINGS_VERSION 2

/* RegisterHotKey modifier bits (same values as MOD_ALT, MOD_CONTROL, MOD_SHIFT, MOD_WIN) */
#define LS_MOD_ALT     0x1u
#define LS_MOD_CONTROL 0x2u
#define LS_MOD_SHIFT   0x4u
#define LS_MOD_WIN     0x8u

typedef enum ls_shortcut_action {
    LS_SC_MANUAL = 0,        /* Manual correction */
    LS_SC_UNDO,              /* Undo correction */
    LS_SC_OPEN_ISLAND,       /* Open Dynamic Island */
    LS_SC_ACCEPT,            /* Accept suggestion (registered only while one is shown) */
    LS_SC_DISMISS,           /* Dismiss suggestion (likewise) */
    LS_SC_SETTINGS,          /* Open settings */
    LS_SC_VISIBILITY,        /* Toggle island visibility */
    LS_SC_COUNT
} ls_shortcut_action;

typedef struct ls_hotkey { unsigned mods, vk; } ls_hotkey;   /* vk 0: none */

typedef enum ls_theme { LS_THEME_SYSTEM = 0, LS_THEME_LIGHT, LS_THEME_DARK } ls_theme;
typedef enum ls_quiet { LS_QUIET_OFF = 0, LS_QUIET_UNTIL, LS_QUIET_MANUAL } ls_quiet;

#define LS_SET_MAX_APPS 32
#define LS_SET_APP_LEN  64

typedef struct ls_settings {
    int version;
    /* General */
    int island_visibility;    /* ls_visibility: Always visible, Suggestions only, Hidden */
    int island_last_visible;  /* the visible mode a toggle restores from Hidden (Always or Suggestions only) */
    /* Appearance */
    int scale_pct;            /* 75..150, step 5 */
    int idle_opacity;         /* 35..100, step 5 */
    int active_opacity;       /* 65..100 */
    int theme;                /* ls_theme */
    int position;             /* ls_position (0 top center, 1 top left, 2 top right) */
    /* Behavior */
    int activation;           /* ls_activation */
    int hover_delay_ms;       /* 200..1500, step 50 */
    int collapse_delay_ms;    /* 0..1000, step 50 */
    bool click_through;
    bool drag_protection;
    bool animations;
    int anim_ms;              /* 100..400, step 10 */
    bool feedback;            /* correction feedback */
    bool lang_feedback;       /* Language change feedback */
    bool lang_feedback_hidden;/* Briefly show language changes when the indicator is hidden (Suggestions only) */
    bool hide_fullscreen;     /* Hide in fullscreen */
    int quiet;                /* ls_quiet */
    int64_t quiet_until;      /* unix seconds, LS_QUIET_UNTIL only */
    /* Correction */
    int smart_mode;           /* 0 off, 1 suggestions, 2 automatic (only while its gate passes) */
    int suggest_delay_ms;     /* 300..2000, step 100 */
    bool trailing_space;
    /* Shortcuts */
    ls_hotkey shortcuts[LS_SC_COUNT];
    /* Applications: executable names, lower case, UTF-8 */
    int app_count;
    char apps[LS_SET_MAX_APPS][LS_SET_APP_LEN];
} ls_settings;

/* Ranges, used by validation and the settings UI alike. */
#define LS_SCALE_MIN 75
#define LS_SCALE_MAX 150
#define LS_IDLE_OPACITY_MIN 35
#define LS_ACTIVE_OPACITY_MIN 65
#define LS_HOVER_DELAY_MIN 200
#define LS_HOVER_DELAY_MAX 1500
#define LS_COLLAPSE_DELAY_MAX 1000
#define LS_ANIM_MIN 100
#define LS_ANIM_MAX 400
#define LS_SUGGEST_DELAY_MIN 300
#define LS_SUGGEST_DELAY_MAX 2000

/* One clearly defined default configuration (a new installation). */
void ls_settings_defaults(ls_settings *s);
ls_hotkey ls_settings_default_shortcut(ls_shortcut_action a);

/* Brings every value into range (snapped to its step), every enum to a known
 * value, Automatic down to Suggestions when !auto_allowed, invalid or duplicate
 * shortcuts back to their defaults (or none when the default is taken), and
 * the app list to valid unique names. Returns the number of values changed. */
int ls_settings_validate(ls_settings *s, bool auto_allowed);

/* INI text: "[CSL]" with key=value lines, then "[Applications]" with app=
 * lines. Returns the bytes written (without the terminator), or 0 when it
 * does not fit. */
size_t ls_settings_to_ini(const ls_settings *s, char *out, size_t cap);

typedef struct ls_ini_result {
    bool recognized;     /* a CSL settings file (has the [CSL] section and a version) */
    int version;         /* as written */
    int unknown_keys;    /* kept out, not an error (forward compatible) */
    int bad_values;      /* unparsable values: their defaults stay */
    bool migrated_visibility; /* a version 1 show_island became island_visibility */
} ls_ini_result;

/* Reads INI text over the defaults (call ls_settings_defaults first), then
 * the caller validates. Malformed lines are skipped; nothing here fails. */
ls_ini_result ls_settings_from_ini(ls_settings *s, const char *text, size_t len);

/* ---- shortcuts ---- */

typedef enum ls_shortcut_error {
    LS_SC_OK = 0,
    LS_SC_ERR_EMPTY,          /* no key */
    LS_SC_ERR_NEEDS_MODIFIER, /* needs Ctrl or Alt (typing keys stay typing keys) */
    LS_SC_ERR_WINDOWS_KEY,    /* Windows-key combinations belong to Windows */
    LS_SC_ERR_RESERVED,       /* a system shortcut (Alt+Tab, Alt+F4, Ctrl+Esc, Ctrl+Alt+Del, ...) */
    LS_SC_ERR_UNSUPPORTED,    /* a key CSL does not offer */
    LS_SC_ERR_DUPLICATE       /* another CSL action uses it */
} ls_shortcut_error;

/* Can `k` be used for `action` given the other actions in `s`? */
ls_shortcut_error ls_shortcut_check(const ls_settings *s, ls_shortcut_action action, ls_hotkey k);
const char *ls_shortcut_error_text(ls_shortcut_error e);
const char *ls_shortcut_action_name(ls_shortcut_action a);
/* "Ctrl+Alt+Space"; "None" for vk 0. Returns out. */
char *ls_hotkey_format(ls_hotkey k, char *out, size_t cap);
/* The inverse of ls_hotkey_format (case-insensitive); false when invalid. */
bool ls_hotkey_parse(const char *text, ls_hotkey *out);
bool ls_hotkey_supported_vk(unsigned vk);
static inline bool ls_hotkey_equal(ls_hotkey a, ls_hotkey b) { return a.mods == b.mods && a.vk == b.vk; }

/* ---- applications ---- */

/* Lower-cased executable name ("notepad.exe"): letters, digits and ._- +()
 * only, ends in .exe, no path. false when not a valid name. */
bool ls_app_normalize(const char *in, char *out, size_t cap);
bool ls_settings_has_app(const ls_settings *s, const char *exe);
bool ls_settings_add_app(ls_settings *s, const char *exe);
bool ls_settings_remove_app(ls_settings *s, const char *exe);

/* ---- island visibility ---- */

/* Hidden <-> the last visible mode (tray click, visibility shortcut). The
 * preferred visible mode is never lost by hiding. */
void ls_settings_toggle_visibility(ls_settings *s);
/* Sets a mode chosen explicitly (settings page, tray menu); a visible mode
 * also becomes the one a toggle restores. */
void ls_settings_set_visibility(ls_settings *s, int mode);
/* The version 1 boolean as a mode: shown -> Always visible, hidden -> Hidden. */
int ls_visibility_from_legacy(bool shown);

/* ---- quiet mode ---- */

/* Smart suggestions paused at `now` (unix seconds)? An expired timed pause
 * turns itself off (returns true when it changed s). */
bool ls_quiet_active(const ls_settings *s, int64_t now);
bool ls_quiet_expire(ls_settings *s, int64_t now);

#ifdef __cplusplus
}
#endif

#endif /* LS_SETTINGS_H */
