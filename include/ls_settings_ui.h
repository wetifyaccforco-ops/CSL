/*
 * CSL settings window content, drawn with CUI (no Windows calls), so the real
 * window and the tests render exactly the same pages. The host owns the
 * native window, the preference store and everything that can fail (startup
 * registration, shortcut registration, opening a link); this code only edits
 * the in-memory settings and reports requests.
 */
#ifndef LS_SETTINGS_UI_H
#define LS_SETTINGS_UI_H

#include <cui/cui.h>

#include "ls_settings.h"
#include "ls_ui.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum ls_settings_page {
    LS_PAGE_GENERAL = 0, LS_PAGE_APPEARANCE, LS_PAGE_BEHAVIOR, LS_PAGE_CORRECTION,
    LS_PAGE_SHORTCUTS, LS_PAGE_APPLICATIONS, LS_PAGE_ABOUT, LS_PAGE_COUNT
} ls_settings_page;

/* What the focused editor of the last application supports (its capability
 * tier, docs/editor-compatibility.md). SUPPORTED is full support (Tier A). */
typedef enum ls_app_support {
    LS_APP_UNKNOWN = 0, LS_APP_SUPPORTED, LS_APP_UNSUPPORTED,
    LS_APP_SUGGEST,        /* Tier B: manual correction and Smart Suggestions */
    LS_APP_MANUAL,         /* Tier C: manual correction only (code, terminal) */
    LS_APP_PROTECTED,      /* a password or other sensitive field */
    LS_APP_RESTRICTED      /* elevated or otherwise inaccessible */
} ls_app_support;

/* Facts the host reads from Windows; the page only shows them. */
typedef struct ls_settings_info {
    cui_font fonts[LS_TYPE_COUNT];
    float cap_ratio;
    ls_palette palette;                   /* the island's colors for the selected theme */
    bool dark;                            /* the settings window's own theme */
    bool system_reduced_motion;           /* Windows "Animation effects" off */
    bool startup_enabled;                 /* read back from Windows */
    const char *startup_error;            /* last failure, or NULL */
    int label_count;
    const char *labels[LS_MAX_LAYOUTS];
    int active;
    bool auto_allowed;                    /* Automatic passed its accuracy gate (false today) */
    const char *foreground_app;           /* last application in front of CSL ("notepad.exe"), or NULL */
    ls_app_support foreground_support;
    const char *foreground_editor;        /* the editor type behind that status ("Chromium web editor"), or NULL */
    const char *shortcut_problem[LS_SC_COUNT];   /* registration failure for an action, or NULL */
    const char *quiet_until_text;         /* "14:30" for a timed pause */
    const char *version, *commit, *platform;
} ls_settings_info;

/* What the user did this frame (the host acts, then reports back). */
typedef struct ls_settings_result {
    bool changed;                         /* ordinary settings changed: apply now, save debounced */
    bool startup_request;                 /* Start with Windows was toggled to startup_value */
    bool startup_value;
    bool reset;                           /* confirmed: back to the defaults */
    int shortcut_action;                  /* a recorded, valid shortcut to register, or -1 */
    ls_hotkey shortcut_value;
    bool shortcuts_reset_all;
    int quiet_request;                    /* -1 none, 0 resume, 1 15 minutes, 2 1 hour, 3 until resumed */
    const char *open_url;                 /* an explicit click on a link */
    bool recording;                       /* a shortcut recorder is listening: global shortcuts must pause */
} ls_settings_result;

/* State of the window between frames. */
typedef struct ls_settings_state {
    int page;
    bool confirm_reset;
    cui_key_combo combos[LS_SC_COUNT];
    char shortcut_error[LS_SC_COUNT][96];
    char app_input[LS_SET_APP_LEN];
    char app_error[96];
    ls_island preview_idle, preview_open;
    bool inited;
    int drawn_page;                       /* page of the last frame */
    int settle;                           /* frames still owed after a page change */
} ls_settings_state;

#define LS_SETTINGS_W_DIP   760.0f
#define LS_SETTINGS_H_DIP   560.0f
#define LS_SETTINGS_MIN_W   600.0f
#define LS_SETTINGS_MIN_H   420.0f

void ls_settings_state_init(ls_settings_state *st);
/* Applies the CSL design to a settings CUI context (theme, accent, fonts by role). */
void ls_settings_apply_theme(cui_ctx *ui, const ls_settings_info *info);
/* One frame of the whole window. */
void ls_settings_frame(cui_ctx *ui, const ls_settings_info *info, ls_settings_state *st, ls_settings *s, ls_settings_result *out);
const char *ls_settings_page_name(int page);

/* CUI key combination <-> Windows virtual key / MOD_* (0 when not offered). */
ls_hotkey ls_hotkey_from_combo(cui_key_combo c);
cui_key_combo ls_combo_from_hotkey(ls_hotkey k);

#define LS_REPOSITORY_URL "https://github.com/hassan-anari/CSL"

#ifdef __cplusplus
}
#endif

#endif /* LS_SETTINGS_UI_H */
