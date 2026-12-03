/*
 * LangSwitch: Windows integration (keyboard, window, appearance, tray).
 */
#ifndef LS_WIN_H
#define LS_WIN_H

#include <windows.h>

#include "ls_logic.h"
#include "ls_ui.h"
#include "ls_correct.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ======================================================================
 * keyboard.c: enumeration, detection, switching, verification
 * ====================================================================== */

typedef struct ls_layout {
    HKL hkl;                        /* the layout's identity; never merged */
    uint32_t klid;                  /* 0x00000409, 0x00050429, ... (0 when unknown) */
    char label[LS_LABEL_MAX];       /* short UTF-8 label: EN, FA, EN-US, EN2 */
    wchar_t name[128];              /* tooltip: "Persian (Iran) - Persian" */
} ls_layout;

typedef struct ls_layout_list {
    int count;
    ls_layout items[LS_MAX_LAYOUTS];
} ls_layout_list;

/* Enabled keyboard layouts for the current user, in GetKeyboardLayoutList order. */
void ls_kb_enumerate(ls_layout_list *out);
/* True when both lists hold the same layouts in the same order. */
bool ls_kb_same_list(const ls_layout_list *a, const ls_layout_list *b);
/* Index of hkl in the list, or -1. */
int ls_kb_index_of(const ls_layout_list *list, HKL hkl);

/* The window whose keyboard layout the user is typing with. */
typedef struct ls_kb_target {
    HWND top;        /* foreground top-level window */
    HWND focus;      /* window with keyboard focus in that thread (may be top) */
    DWORD thread;    /* GUI thread that owns the focus */
    DWORD process;
    HKL hkl;         /* that thread's active layout (0 when unknown) */
    bool valid;
} ls_kb_target;

/* Reads the foreground application's active layout from Windows. */
ls_kb_target ls_kb_query(void);
/* Re-reads the layout of a known thread (0 when the thread is gone). */
HKL ls_kb_thread_layout(DWORD thread);

typedef enum ls_switch_status {
    LS_SWITCH_SENT = 0,       /* request posted; verify before showing it */
    LS_SWITCH_NO_TARGET,      /* no foreground window */
    LS_SWITCH_DENIED,         /* UIPI: the target runs at a higher integrity level */
    LS_SWITCH_FAILED          /* posting failed (window destroyed, queue full) */
} ls_switch_status;

/* Asks `hwnd`'s thread to activate `hkl` with WM_INPUTLANGCHANGEREQUEST. The
 * result of the post is not a result of the switch: verify with
 * ls_kb_thread_layout. */
ls_switch_status ls_kb_request(HWND hwnd, HKL hkl);

/* ======================================================================
 * appearance.c: accent color, light/dark, contrast, motion
 * ====================================================================== */

typedef struct ls_appearance {
    ls_rgb accent;          /* UISettings Accent */
    ls_rgb accent_light2;   /* used for fills in dark mode, as Windows 11 does */
    ls_rgb accent_dark1;    /* used for fills in light mode */
    bool accent_from_winrt; /* false: DWM colorization fallback */
    bool dark;              /* system (taskbar/Start) theme is dark */
    bool high_contrast;
    COLORREF hc_window, hc_text, hc_highlight, hc_highlight_text;
    bool reduced_motion;    /* "Animation effects" off */
} ls_appearance;

bool ls_appearance_init(void);
void ls_appearance_read(ls_appearance *out);
void ls_appearance_shutdown(void);
/* The capsule colors for an appearance. */
ls_palette ls_appearance_palette(const ls_appearance *a);

/* ======================================================================
 * window.c: the layered, non-activating overlay
 * ====================================================================== */

typedef struct ls_overlay {
    HWND hwnd;
    HDC mem_dc;
    HBITMAP dib;
    HGDIOBJ old_bitmap;
    void *bits;               /* BGRA, premultiplied, top-down */
    int w, h;                 /* bitmap size (px) */
    int x, y;                 /* window position (px) */
    HMONITOR monitor;
    UINT dpi;
    bool visible;
    bool tracking_mouse;
    HWND tooltip;
    bool rgn_valid;           /* window region cache */
    float rgn_x, rgn_w, rgn_h, rgn_r;
    bool click_through, click_through_known;
} ls_overlay;

#define LS_OVERLAY_CLASS L"LangSwitch.Overlay"

/* Extended styles the overlay is created with. */
#define LS_OVERLAY_EXSTYLE (WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TOPMOST)

bool ls_overlay_create(ls_overlay *o, HINSTANCE inst, WNDPROC proc, void *user);
void ls_overlay_destroy(ls_overlay *o);
/* Makes the bitmap w x h pixels (keeps it when the size is unchanged). */
bool ls_overlay_resize_bitmap(ls_overlay *o, int w, int h);
/* Pushes the bitmap to the screen at (x, y) with an overall opacity. */
bool ls_overlay_present(ls_overlay *o, int x, int y, BYTE alpha);
void ls_overlay_show(ls_overlay *o, bool show);
/* WS_EX_TRANSPARENT on (idle: input passes to the window underneath) or off. */
void ls_overlay_set_click_through(ls_overlay *o, bool through);
/* Keeps the window above other topmost windows, without activating it. */
void ls_overlay_raise(ls_overlay *o);

/* The monitor the overlay belongs on: the foreground window's, else the primary. */
HMONITOR ls_pick_monitor(HWND foreground);
/* Work area and effective DPI of a monitor. */
bool ls_monitor_info(HMONITOR mon, ls_recti *work, UINT *dpi);

/* Is the foreground window a fullscreen application (ls_fullscreen_detect on
 * its window and monitor geometry, the shell's notification state as a
 * confirming signal)? Any failure reads as "not fullscreen". */
bool ls_fullscreen_foreground(DWORD own_pid);

/* Makes the window region the island's shape (px, window coordinates, from
 * the top edge): square top corners, rounded lower corners, built from
 * ls_island_region_rows so the antialiased edge pixels are never clipped.
 * Unchanged shapes are not re-applied. */
bool ls_overlay_set_region(ls_overlay *o, float x, float w, float h, float radius);

/* Native tooltips with the full layout name, only for segments whose short
 * label is ambiguous (several layouts of one language). offset_x: where the
 * expanded geometry starts in the window (DIP). */
void ls_overlay_set_tooltips(ls_overlay *o, const ls_layout_list *list, const ls_geometry *geo, float offset_x,
                             const bool *ambiguous, float scale);

/* ======================================================================
 * tray.c: notification area icon, menu, startup registration
 * ====================================================================== */

#define LS_WM_TRAY      (WM_APP + 1)
#define LS_WM_SHOW      (WM_APP + 2)   /* another instance asks this one to show */
#define LS_WM_SETTINGS      (WM_APP + 3)  /* open the settings window (also used by the tests) */
#define LS_WM_SETTINGS_PAGE (WM_APP + 4)  /* wParam: page to show (tests: screenshots of every page) */
#define LS_WM_DIAG          (WM_APP + 5)  /* tests: outcome codes of the last correction (never text); wParam: which */

enum {
    LS_CMD_TOGGLE = 1001, LS_CMD_STARTUP = 1002, LS_CMD_EXIT = 1003,
    LS_CMD_SMART_OFF = 1004, LS_CMD_SMART_SUGGEST = 1005, LS_CMD_SMART_AUTO = 1006, LS_CMD_PAUSE_APP = 1007,
    LS_CMD_VIS_ALWAYS = 1008, LS_CMD_VIS_SUGGESTIONS = 1009, LS_CMD_VIS_HIDDEN = 1010   /* + ls_visibility */
};

/* What the tray menu shows. */
typedef struct ls_tray_state {
    bool overlay_visible, startup_enabled;
    int visibility;              /* ls_visibility: the checked Island visibility item */
    int smart_mode;              /* ls_smart_mode */
    bool auto_available;         /* Automatic passed its acceptance gate */
    const wchar_t *app;          /* the application smart correction can be paused for, or NULL */
    bool app_paused;
    const wchar_t *note;         /* e.g. a shortcut that could not be registered, or NULL */
} ls_tray_state;

bool ls_tray_add(HWND owner, HICON icon);
void ls_tray_remove(HWND owner);
/* Shows the menu at the cursor; returns the chosen LS_CMD_* or 0. */
int ls_tray_menu(HWND owner, const ls_tray_state *st);

#define LS_RUN_KEY   L"Software\\Microsoft\\Windows\\CurrentVersion\\Run"
#define LS_RUN_VALUE L"LangSwitch"

/* Startup registration under HKCU\...\Run (current user, no elevation). */
bool ls_startup_enabled(void);
bool ls_startup_set(bool enable);
/* Same, for tests: an explicit value name. */
bool ls_startup_enabled_named(const wchar_t *value_name);
bool ls_startup_set_named(const wchar_t *value_name, bool enable);

/* ======================================================================
 * editor.c: editor capability model and the Win32 edit adapter
 * ====================================================================== */

#define LS_SEL_MAX        4000     /* UTF-16 units of selected text handled */
#define LS_EDIT_MAX       8192     /* UTF-16 units read around a selection (its lines) */
#define LS_CONTEXT_CHARS  256      /* smart correction: characters before the caret */

typedef enum ls_editor_kind { LS_EDITOR_NONE = 0, LS_EDITOR_WIN32_EDIT, LS_EDITOR_UIA } ls_editor_kind;

/* Capability tiers (docs/editor-compatibility.md). Automatic correction stays
 * locked for every tier until the accuracy gate passes. */
typedef enum ls_tier {
    LS_TIER_NONE = 0,
    LS_TIER_A,        /* full: manual, smart observation, exact-range replacement, undo */
    LS_TIER_B,        /* manual correction and Smart Suggestions (no automatic correction) */
    LS_TIER_C,        /* manual correction only (source code, terminals): no observation */
    LS_TIER_D         /* unsupported or protected: nothing read, nothing changed */
} ls_tier;

#define LS_UIA_RID_MAX 16
#define LS_IA2_PATH_MAX 8

/* The coordinates an accessible editor's positions are in, chosen once when
 * it is probed and kept for a whole correction (and its Undo): UI Automation
 * characters as the provider counts them, or IAccessible2 UTF-16 offsets in
 * the object that holds the caret (logical order; see src/ls_ia2.h). */
typedef enum ls_text_api { LS_TEXT_UIA = 0, LS_TEXT_IA2 } ls_text_api;

typedef struct ls_editor {
    ls_editor_kind kind;
    HWND top, focus;
    DWORD pid, tid;
    wchar_t cls[64];
    bool rich, multiline;
    bool editable, readonly, password;
    bool can_get_selection, can_replace, can_verify, can_undo, can_observe;
    ls_tier tier;
    bool code_context;               /* source code or terminal: manual only */
    bool restricted;                 /* elevated or otherwise inaccessible: nothing read */
    const char *type_name;           /* "Win32 Edit", "Chromium web text field", ... (static) */
    /* UI Automation: the focused element's identity (runtime id) and kind */
    int uia_type;                    /* control type id */
    int rid_len;
    int rid[LS_UIA_RID_MAX];
    /* text model: IAccessible2 positions are offsets in the object at `ia2_path`
     * (hyperlink indices from the editor down to the object holding the caret) */
    ls_text_api text_api;
    bool ia2_paragraphs;             /* IAccessible2 paragraph view: a selection across the editor's paragraphs */
    int ia2_depth;
    int ia2_path[LS_IA2_PATH_MAX];
} ls_editor;

typedef struct ls_selection {
    bool valid;
    int start, end, len;             /* character positions (UTF-16 units) */
    wchar_t text[LS_SEL_MAX + 1];
    int line0, line1, base;          /* lines read and the index of line0 */
    wchar_t context[LS_EDIT_MAX];
    int context_len;
} ls_selection;

typedef struct ls_caret_context {
    bool valid;
    int start, caret, len;           /* text = [start, caret) on the caret's line, at most LS_CONTEXT_CHARS units */
    wchar_t text[LS_CONTEXT_CHARS + 1];
    int pos[LS_CONTEXT_CHARS + 1];   /* editor position of text[i] (pos[len] = caret) */
    bool after_caret_is_space;
} ls_caret_context;

typedef enum ls_replace_status {
    LS_REPLACE_OK = 0,           /* replaced and verified */
    LS_REPLACE_UNVERIFIED,       /* sent, but the result could not be confirmed */
    LS_REPLACE_TARGET_CHANGED,   /* window, control, selection or text changed: nothing sent */
    LS_REPLACE_FAILED,           /* nothing to do, or the editor refused */
    LS_REPLACE_UNSUPPORTED
} ls_replace_status;

/* Identifies the focused control of the foreground window and what can be
 * done with it. Returns false when there is no usable foreground control. */
bool ls_editor_probe(ls_editor *e);
/* Is `e` still the foreground, focused, editable control? */
bool ls_editor_same_target(const ls_editor *e);
bool ls_editor_get_selection(const ls_editor *e, ls_selection *sel);
/* Replaces exactly `expect` (re-checked first) with `with` as one undoable edit and verifies it. */
ls_replace_status ls_editor_replace(const ls_editor *e, const ls_selection *expect, const wchar_t *with, int with_len);
bool ls_editor_read_at(const ls_editor *e, int pos, int len, wchar_t *out);
/* Editor positions: UTF-16 units for Win32 edit controls, characters as the
 * provider counts them for UI Automation. The text between two positions
 * (at most cap - 1 units) and the position after `text` written at `pos`. */
bool ls_editor_read_range(const ls_editor *e, int start, int end, wchar_t *out, int cap, int *len);
int ls_editor_advance(const ls_editor *e, int pos, const wchar_t *text, int len);
bool ls_editor_select(const ls_editor *e, int start, int end);
/* Smart correction: the text before the caret on its line (bounded). */
bool ls_editor_caret_context(const ls_editor *e, ls_caret_context *c);

/* ======================================================================
 * uia.c: the UI Automation adapter (browsers and other accessible editors)
 *
 * Every call runs on one dedicated MTA worker thread with a bounded wait; the
 * UI thread never waits on an accessibility provider for longer than the
 * stated timeout, and a request that timed out makes later ones fail fast
 * until the provider answers. Each call re-reads the focused element and
 * compares its runtime id with the editor's, so a stale element is never used.
 * ====================================================================== */

/* Fills the UI Automation part of `e` (top, focus, pid, tid and cls set). */
bool ls_uia_probe(ls_editor *e);
bool ls_uia_get_selection(const ls_editor *e, ls_selection *sel);
bool ls_uia_read(const ls_editor *e, int start, int end, wchar_t *out, int cap, int *len);
bool ls_uia_select(const ls_editor *e, int start, int end);
bool ls_uia_caret_context(const ls_editor *e, ls_caret_context *c);
/* While on, a probe may look again (bounded) at a browser still building its
 * accessibility tree; set around the user's own shortcut only, never around
 * background observation, which must not wait. */
void ls_uia_set_patient(bool on);
ls_replace_status ls_uia_replace(const ls_editor *e, const ls_selection *expect, const wchar_t *with, int with_len);
/* Asks the focused element once without waiting for anything (Chromium turns
 * on its accessibility tree when a client asks). */
void ls_uia_warm(void);
void ls_uia_shutdown(void);
/* Provider latency, for the measurements (no text). */
typedef struct ls_uia_stats { long calls, timeouts, failures, caret_late; double last_ms, max_ms, total_ms; int last_fail, last_extra, probe_exit, ia2_probe, replace_fail, replace_extra; long probe_retries; } ls_uia_stats;
void ls_uia_get_stats(ls_uia_stats *out);

/* Sensitive-field hints in an accessible name, id or description (lower
 * case): password, PIN, one-time code, card number ... */
bool ls_uia_sensitive_hint(const wchar_t *s);
/* Source code and terminal contexts by process name or element description. */
bool ls_uia_code_hint(const wchar_t *exe, const wchar_t *role_text);

/* ======================================================================
 * keyboard.c additions
 * ====================================================================== */

/* KLID of a layout handle as a number (0x00050429), 0 when unknown. */
uint32_t ls_kb_klid(HKL hkl);

/* ======================================================================
 * prefs.c: non-sensitive preferences (HKCU\Software\LangSwitch)
 * ====================================================================== */

typedef enum ls_smart_mode { LS_SMART_OFF = 0, LS_SMART_SUGGEST = 1, LS_SMART_AUTO = 2 } ls_smart_mode;

#define LS_PREFS_KEY L"Software\\LangSwitch"
#define LS_MAX_EXCLUDED 32

typedef struct ls_prefs {
    ls_smart_mode smart;
    int excluded_count;
    wchar_t excluded[LS_MAX_EXCLUDED][64];   /* executable names, lower case */
} ls_prefs;

void ls_prefs_load(ls_prefs *p);
bool ls_prefs_save(const ls_prefs *p);
bool ls_prefs_is_excluded(const ls_prefs *p, const wchar_t *exe);
void ls_prefs_toggle_excluded(ls_prefs *p, const wchar_t *exe);
/* The executable file name (lower case) of a process, "" when unknown. */
void ls_process_exe(DWORD pid, wchar_t *out, int cap);

/* ======================================================================
 * settings_win.c: the settings store and the settings window
 * ====================================================================== */

#include "ls_settings.h"
#include "ls_settings_ui.h"
#include <cui/cui_render.h>

/* Embedded resources (resources/langswitch.rc) */
#define LS_RES_FONT_FIRST  10         /* Vazirmatn Regular, Medium, SemiBold, Bold: 10..13 */
#define LS_RES_ICONS       14         /* Hugeicons subset */
const void *ls_resource_data(int id, DWORD *size);

typedef enum ls_store_origin {
    LS_STORE_NEW = 0,       /* no settings yet: defaults (or the previous version's choices, see migrated) */
    LS_STORE_LOADED,        /* settings.ini read */
    LS_STORE_MALFORMED      /* settings.ini unreadable or not CSL's: defaults, the file is replaced on the next save */
} ls_store_origin;

/* %LOCALAPPDATA%\CSL\settings.ini */
bool ls_store_path(wchar_t *out, size_t cap);
/* Loads and validates (never fails: defaults where anything is missing or
 * wrong). A first run takes the previous version's smart mode and paused
 * applications from HKCU\Software\LangSwitch; a locked Automatic becomes
 * Suggestions. *migrated tells whether that happened, or whether a loaded
 * settings.ini was an older version (version 1 show_island) that the caller
 * should save back in the current format. */
ls_store_origin ls_store_load(ls_settings *s, bool auto_allowed, bool *migrated);
/* Writes the whole file to a temporary file, flushes it and replaces
 * settings.ini in one step (MoveFileEx, write-through), so an interruption
 * leaves either the old or the new file. */
bool ls_store_save(const ls_settings *s);
/* The correction engine's view of the settings. */
void ls_prefs_from_settings(const ls_settings *s, bool smart_active, ls_prefs *p);

typedef void (*ls_settings_info_fn)(ls_settings_info *info, void *user);
typedef void (*ls_settings_result_fn)(const ls_settings_result *r, void *user);

typedef struct ls_settings_window {
    HWND hwnd;
    HINSTANCE inst;
    cui_ctx *ui;
    cui_sw_renderer *sw;
    HDC mem_dc;
    HBITMAP dib;
    HGDIOBJ old_bitmap;
    void *bits;
    int w, h;
    UINT dpi;
    bool tracking, timer, recording;
    LARGE_INTEGER qpf, last;
    ls_settings_state st;
    ls_settings *settings;
    ls_settings_info_fn info_fn;
    ls_settings_result_fn result_fn;
    void *user;
    ls_title_theme title;        /* this window's native title bar theme (applied before it is shown) */
} ls_settings_window;

#define LS_SETTINGS_CLASS L"CSL.Settings"

/* Opens the window, or brings the open one forward (one instance). */
bool ls_settings_window_open(ls_settings_window *w, HINSTANCE inst, ls_settings *s, ls_settings_info_fn info,
                             ls_settings_result_fn result, void *user);
/* Redraws after the settings changed elsewhere (tray, shortcut, reset). */
void ls_settings_window_refresh(ls_settings_window *w);
void ls_settings_window_show_page(ls_settings_window *w, int page);
void ls_settings_window_close(ls_settings_window *w);
static inline bool ls_settings_window_is_open(const ls_settings_window *w) { return w->hwnd != NULL; }

/* ======================================================================
 * fixer.c: correction transactions and Instant Undo
 * ====================================================================== */

typedef enum ls_fix_state {
    LS_FIX_NONE = 0,
    LS_FIX_READY,          /* clear result: apply at once */
    LS_FIX_PREVIEW,        /* show it in the island; apply only on Apply */
    LS_FIX_APPLIED,        /* applied (or tried) once: never again */
    LS_FIX_NOTHING,        /* nothing to correct */
    LS_FIX_DECLINED        /* not eligible: reason says why; nothing touched */
} ls_fix_state;

typedef struct ls_fix {
    ls_fix_state state;
    const char *reason;                     /* short, for the island (never user text) */
    bool smart;
    ls_editor ed;
    ls_selection sel;                       /* manual: the verified selection */
    int span_start, span_end, caret;        /* the span in the editor (editor positions) */
    wchar_t original[LS_SEL_MAX + 1], corrected[LS_SEL_MAX + 1];
    int olen, clen;
    char preview_from[600], preview_to[600];/* bounded UTF-8 previews for the island */
    bool preview_cut;
    ls_lang from, to;
    const ls_keymap *en, *fa;
    HKL target_hkl, previous_hkl;
    ls_confidence confidence;
    ls_replace_status text;                 /* outcome of the replacement */
    uint32_t fingerprint;                   /* smart: identifies the span for dismissal */
    int final_caret;                        /* applied: the collapsed caret after the correction */
    bool separator;                         /* applied: one space was added after the span */
} ls_fix;

/* Manual: the selection of the focused control, to `target` (LS_LANG_NONE:
 * the other language of the selection). */
void ls_fix_manual(ls_fix *f, ls_lang target, const ls_layout_list *list, HKL current);
/* Smart: the wrong-layout segment ending at the caret, if any. */
void ls_fix_smart(ls_fix *f, const ls_prefs *prefs, const ls_layout_list *list, HKL current);
/* Replaces once (re-checking everything) and records the undo step. */
ls_replace_status ls_fix_apply(ls_fix *f);
/* Instant Undo of the last correction; *restore_layout gets the layout to go back to. */
bool ls_fix_undo(HKL *restore_layout, const char **reason);
void ls_fix_forget_undo(void);
/* Adds one separator space after a correction made at a typing boundary (default on). */
void ls_fix_set_trailing_space(bool on);
/* After the layout switch: the caret must still be a collapsed caret at
 * final_caret; a selection of exactly the corrected span is collapsed again. */
void ls_fix_settle_caret(const ls_fix *f);
ls_lang ls_fix_layout_lang(const ls_layout *l);
/* Tests: letter counts and length of the last manual selection (never text). */
int ls_fix_selection_diag(void);

/* ======================================================================
 * Lexicon resource
 * ====================================================================== */

#define LS_LEXICON_RESOURCE 2
/* Maps the embedded lexicon (RCDATA) on first use. */
bool ls_lexicon_load(void);

#ifdef __cplusplus
}
#endif

#endif /* LS_WIN_H */
