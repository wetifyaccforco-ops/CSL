/*
 * LangSwitch: platform-independent logic.
 *
 * Everything in this header is pure C99 with no Windows dependency, so it is
 * unit tested on every platform: label generation for keyboard layouts,
 * capsule geometry, monitor placement, color contrast and the startup
 * command line.
 */
#ifndef LS_LOGIC_H
#define LS_LOGIC_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <wchar.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---- design constants (device independent pixels at 100% interface scale) ----
 *
 * The island hangs from the top edge of the work area. Idle it shows the
 * active language only; opened on purpose it shows every enabled layout and a
 * settings button. Its top corners are square (they touch the screen edge)
 * and its lower corners are fully rounded. The shared visual tokens (type,
 * icons, colors, timing) are in ls_design.h. */

#define LS_TOP_MARGIN_DIP      0.0f   /* attached to the top of the work area */

/* active (expanded): two layouts give 7 + 2 x 77 + 2 x 4 + 32 + 7 = 208 DIP */
#define LS_HEIGHT_DIP         46.0f
#define LS_OUTER_RADIUS_DIP   23.0f   /* lower corners of the container: fully round */
#define LS_INNER_RADIUS_DIP   16.0f   /* segments: fully round */
#define LS_PADDING_DIP         7.0f
#define LS_GAP_DIP             4.0f
#define LS_SEGMENT_MIN_DIP    77.0f
#define LS_SEGMENT_TEXT_PAD   14.0f   /* minimum space on each side of a label */
#define LS_FONT_SIZE_DIP      14.0f
#define LS_ACTION_DIP         32.0f   /* settings button (square, round) */
#define LS_ICON_DIP           18.0f

/* idle (collapsed): the active language only, as a compact semicircle that
 * hangs from the top edge of the work area: a flat top, a round bottom (lower
 * corner radius = height), filled with the Windows accent. Longer labels
 * (EN-US) widen the flat part; the curve never cuts into the label. */
#define LS_COLLAPSED_WIDTH_DIP   38.0f
#define LS_COLLAPSED_HEIGHT_DIP  19.0f
#define LS_COLLAPSED_RADIUS_DIP  19.0f   /* lower corners: a semicircle (2 x radius = width) */
#define LS_COLLAPSED_INSET_DIP    0.0f   /* the accent is the indicator itself: no surrounding capsule */
#define LS_COLLAPSED_TEXT_PAD     2.5f   /* minimum space between the label's cap box and the curve */
#define LS_COLLAPSED_FONT_DIP    11.0f   /* Vazirmatn SemiBold */
#define LS_COLLAPSED_LABEL_Y   0.46f     /* optical center of the label (cap box), fraction of the height
                                          * from the flat top: a little above the box center, toward the
                                          * semicircle's visual mass */
#define LS_COLLAPSED_CAP_RATIO 0.70f     /* cap height / em assumed when the font gives none */
#define LS_COLLAPSED_MIN_FILL  0.55f     /* accent fill opacity at 0% idle opacity: the label stays readable */

/* timing (seconds), defaults of ls_interaction_config */
#define LS_EXPAND_DURATION     0.18f     /* expand / collapse */
#define LS_HOVER_DELAY         0.45f     /* Delayed Hover dwell */
#define LS_COLLAPSE_DELAY      0.25f     /* pointer gone this long before collapsing */
#define LS_SHORTCUT_GRACE      4.0f      /* opened by shortcut: closes if never pointed at */

#define LS_MAX_LAYOUTS        16
#define LS_LABEL_MAX          12      /* bytes, UTF-8, including the terminator */

/* ---- keyboard layout labels ---- */

/* What is known about one enabled layout, in Windows order. */
typedef struct ls_layout_info {
    char lang[4];        /* ISO 639 language code, e.g. "en", "fa" ("" when unknown) */
    char region[4];      /* ISO 3166 region code, e.g. "US", "IR" ("" when unknown) */
    uint32_t layout_id;  /* anything that tells layouts of one language apart (the HKL) */
} ls_layout_info;

/* Writes one short, upper-case label per layout into labels[i].
 *  - a language that appears once gets its language code:          EN, FA, DE
 *  - one language in several regions gets language and region:     EN-US, EN-GB
 *  - several layouts with the same language and region are numbered: EN1, EN2
 * Labels are always distinct for distinct layouts; nothing is merged. */
void ls_make_labels(const ls_layout_info *in, int count, char labels[][LS_LABEL_MAX]);

/* ---- capsule geometry (DIP) ---- */

typedef struct ls_rectf { float x, y, w, h; } ls_rectf;

typedef struct ls_geometry {
    int count;
    float width, height;              /* whole capsule */
    float segment_width;
    ls_rectf segments[LS_MAX_LAYOUTS];
    bool has_action;
    ls_rectf action;                  /* settings button, when has_action */
    float radius, inner_radius;       /* lower corners, segment corners */
} ls_geometry;

/* The expanded island. label_widths: measured width of each label at LS_FONT_SIZE_DIP. Every segment
 * gets the same width: the larger of LS_SEGMENT_MIN_DIP and the widest label
 * plus padding. A count of 0 still gives a small empty capsule. */
void ls_compute_geometry(int count, const float *label_widths, ls_geometry *out);
/* The same at an interface scale (0.75 .. 1.5): every length scaled, label_widths
 * already measured at the scaled font size. `with_action` adds the settings button. */
void ls_compute_geometry_ex(int count, const float *label_widths, float scale, bool with_action, ls_geometry *out);

/* Index of the segment under point (x, y) in DIP, or -1. Points in the gaps
 * and in the outer padding go to the nearest segment, so the whole capsule is
 * a target. Points outside the capsule return -1. */
int ls_hit_segment(const ls_geometry *g, float x, float y);

/* ---- placement on a monitor (physical pixels) ---- */

typedef struct ls_recti { int left, top, right, bottom; } ls_recti;

static inline float ls_scale_for_dpi(unsigned dpi) { return dpi ? (float)dpi / 96.0f : 1.0f; }
/* Rounds a DIP length to whole pixels at a scale, the same way CUI sizes its frame. */
int ls_dip_to_px(float dip, float scale);

/* The collapsed (idle) island for an active label of the given width. */
typedef struct ls_collapsed {
    float width, height, radius;
    ls_rectf pill;          /* accent fill, relative to the island (the whole compact shape) */
    ls_rectf label;         /* box the label's cap height is centered in (center = optical center) */
} ls_collapsed;
/* label_width: measured at LS_COLLAPSED_FONT_DIP x scale; cap_height: the
 * label font's cap height at that size (0: LS_COLLAPSED_CAP_RATIO is assumed).
 * The width is LS_COLLAPSED_WIDTH_DIP, or more when the label's cap box would
 * come closer than LS_COLLAPSED_TEXT_PAD to the round bottom. */
void ls_compute_compact(float label_width, float cap_height, float scale, ls_collapsed *out);
void ls_compute_collapsed(float active_label_width, ls_collapsed *out);
void ls_compute_collapsed_ex(float active_label_width, float scale, ls_collapsed *out);
/* Half the width of the island shape (square top, lower corners `radius`) at
 * depth y below its top edge, for a shape w x h. */
float ls_shape_half_width(float w, float h, float radius, float y);

/* Is (x, y) inside a rectangle whose top corners are square and whose lower
 * corners have `radius`? (the island's shape, and its native window region) */
bool ls_in_island_shape(ls_rectf r, float radius, float x, float y);

/* The island's native window region, as pixel rows (px): row y spans
 * [x0[y], x1[y]). The island is x..x+w wide and h tall from the top edge, with
 * square top corners and lower corners `radius`. Every row covers every pixel
 * the antialiased shape touches plus a one-pixel margin, so edge coverage
 * (fractional alpha) is never clipped by the region; the bounds are the
 * island's rectangle rounded outward. Returns the number of rows (<= max_rows). */
#define LS_REGION_MAX_ROWS 512

/* ---- text positions in UI Automation editors ----
 * UI Automation text ranges move by "characters", which providers such as
 * Chromium count as user-perceived characters (grapheme clusters): a letter
 * with a combining mark, a
 * surrogate pair or an emoji sequence is one. These estimate the same
 * boundaries for UTF-16 text; every use is verified against the editor's own
 * text, so a disagreement fails closed. A zero-width non-joiner is its own
 * character, as Chromium's provider counts it. */
/* Index just past the cluster that starts at i (i < n). */
int ls_u16_cluster_next(const uint16_t *s, int n, int i);
/* Number of clusters in s[0, n). */
int ls_u16_cluster_count(const uint16_t *s, int n);
int ls_island_region_rows(float x, float w, float h, float radius, int max_rows, int *x0, int *x1);

/* ---- font metrics ----
 * Cap height / units per em of a TrueType/OpenType font (OS/2 sCapHeight),
 * 0 when the table is missing. Used to center Latin labels optically: the
 * baseline goes cap_height / 2 below the center. */
float ls_font_cap_ratio(const void *font_data, size_t size);
/* Ascent / units per em (hhea), 0 when missing. */
float ls_font_ascent_ratio(const void *font_data, size_t size);

/* ---- island interaction state machine ----
 *
 * One explicit state per step. The island is always visible but only takes
 * input when opened on purpose; idle, the native window is click-through, so
 * clicks and drags reach the application underneath unchanged. The pointer
 * and mouse button state come from bounded polling by the host (no hooks).
 *
 * Independent concerns stay independent: the keyboard layout and smart mode
 * never open the island; a suggestion or feedback surface overrides the
 * switcher only while it is shown; hit-test ownership never changes while a
 * mouse button is held. */

typedef enum ls_island_state {
    LS_ISLAND_HIDDEN = 0,
    LS_ISLAND_IDLE,              /* active language only, click-through */
    LS_ISLAND_HOVER_PENDING,     /* dwelling; opens after the activation delay */
    LS_ISLAND_EXPANDING,         /* opened, animating, interactive */
    LS_ISLAND_INTERACTIVE,       /* open */
    LS_ISLAND_COLLAPSE_PENDING,  /* pointer left; collapses after the collapse delay */
    LS_ISLAND_COLLAPSING,        /* animating closed, click-through again */
    LS_ISLAND_SUGGESTION,        /* correction suggestion (its own region takes input) */
    LS_ISLAND_FEEDBACK           /* short status, click-through */
} ls_island_state;

typedef enum ls_activation {
    LS_ACTIVATE_INSTANT = 0,     /* Instant Hover */
    LS_ACTIVATE_DELAYED,         /* Delayed Hover (default) */
    LS_ACTIVATE_ALT,             /* Alt + Hover */
    LS_ACTIVATE_SHORTCUT         /* Keyboard Shortcut Only */
} ls_activation;

typedef struct ls_interaction_config {
    ls_activation method;
    float hover_delay;           /* seconds, Delayed Hover */
    float collapse_delay;        /* seconds */
    bool click_through;          /* idle island passes clicks through */
    bool drag_protection;        /* a press during a visit blocks the visit */
} ls_interaction_config;

void ls_interaction_defaults(ls_interaction_config *c);

typedef struct ls_island {
    ls_island_state state;
    bool open;              /* opened on purpose */
    bool by_shortcut;       /* opened by the activation shortcut */
    bool pointed;           /* the pointer has been inside since it opened */
    double opened_at;
    double leave_time;      /* when the pointer left while open; < 0 when inside */
    double dwell_start;     /* hover dwell start; < 0 none */
    bool blocked;           /* this visit was cancelled (press / drag): needs a fresh one */
    bool interactive;       /* last decision: the window takes input */
    bool gesture;           /* a CSL press is in progress (started inside, interactive) */
    bool buttons_prev;
    float progress;         /* expansion as last drawn (kept by the UI) */
    int right_press;        /* segment a right button press started on, or -1 (kept by the UI) */
    int left_press;         /* target a left press started on, or -1 (kept by the UI) */
    float notice_progress;  /* correction surface as last drawn (kept by the UI) */
    float notice_w, notice_h; /* its last size, so it can shrink back smoothly */
} ls_island;

typedef struct ls_island_input {
    double now;             /* seconds */
    bool visible;           /* shown by the user */
    bool pointer_in_idle;   /* pointer inside the idle island's shape */
    bool pointer_in_island; /* pointer inside the island as drawn now */
    bool buttons;           /* any mouse button held */
    bool alt;               /* Alt held (Alt + Hover only) */
    bool open_request;      /* the activation shortcut was pressed */
    bool suggestion;        /* a correction suggestion is shown */
    bool feedback;          /* a feedback status is shown */
    float progress;         /* current expansion as drawn, 0..1 */
    ls_interaction_config cfg;
} ls_island_input;

typedef struct ls_island_output {
    ls_island_state state;
    float target;           /* 0 idle .. 1 open */
    bool interactive;       /* the native window takes input (in its region) */
    float wake_after;       /* seconds until a timed change, or < 0 for none */
} ls_island_output;

void ls_island_init(ls_island *s);
ls_island_output ls_island_step(ls_island *s, const ls_island_input *in);
const char *ls_island_state_name(ls_island_state st);

/* Top-center of the work area, LS_TOP_MARGIN_DIP below its top edge. Works for
 * monitors at negative desktop coordinates. If the capsule is wider than the
 * work area it is aligned to the work area's left edge. */
void ls_place(ls_recti work, int width_px, float scale, int *x, int *y);

typedef enum ls_position { LS_POS_TOP_CENTER = 0, LS_POS_TOP_LEFT, LS_POS_TOP_RIGHT } ls_position;
#define LS_SIDE_MARGIN_DIP 24.0f
/* Places the island's window at the chosen top position of the work area:
 * centered exactly, or LS_SIDE_MARGIN_DIP from the left / right edge (the UI
 * then anchors the island to that side of its canvas, see ls_view.align).
 * Never outside the work area; a window wider than it goes to its left edge. */
void ls_place_ex(ls_recti work, int width_px, float scale, ls_position pos, int *x, int *y);

/* ---- island visibility (Phase 05) ----
 *
 * The user's choice of what the island shows. Independent of the correction
 * mode: Smart Suggestions still need Smart correction on. Temporary reveals
 * (the Open Dynamic Island shortcut, a brief language-change display) and
 * fullscreen suppression never change the saved choice. */
typedef enum ls_visibility {
    LS_VIS_ALWAYS = 0,       /* compact indicator, expanded selector, suggestions (default) */
    LS_VIS_SUGGESTIONS,      /* nothing during normal use; correction surfaces when there is one */
    LS_VIS_HIDDEN,           /* nothing; Smart Suggestions suspended */
    LS_VIS_COUNT
} ls_visibility;

const char *ls_visibility_name(int mode);
/* The visible mode a toggle (tray click, visibility shortcut) goes back to
 * from Hidden: `last` when it is a visible mode, else Always visible. */
ls_visibility ls_visibility_restore_target(int last);

/* What the overlay may do right now, decided from the mode and the moment. */
typedef struct ls_presence_input {
    ls_visibility mode;
    bool fullscreen;         /* a fullscreen application is in front and Hide in fullscreen is on */
    bool notice;             /* a correction surface (suggestion or result) is pending */
    bool reveal;             /* the Open Dynamic Island shortcut revealed the island (until it closes) */
    bool flash;              /* Suggestions only: a brief language-change display is running */
} ls_presence_input;

typedef struct ls_presence {
    bool window;             /* the overlay window is shown at all (else hidden: no region, no input) */
    bool indicator;          /* the ordinary language indicator is drawn */
    bool hover;              /* pointer activation (hover) is possible: pointer polling runs */
    bool notices;            /* correction surfaces may be presented */
    bool smart;              /* smart observation may run (when Smart correction is on) */
    bool layout_feedback;    /* verified layout changes may be shown */
} ls_presence;

ls_presence ls_presence_decide(const ls_presence_input *in);

/* ---- fullscreen awareness (Phase 05) ----
 *
 * Geometry decides; the shell's notification state only confirms. A window
 * is fullscreen when it covers its whole monitor (not just the work area) and
 * it is not an ordinary captioned window that happens to be maximized (a
 * maximized window covers the monitor only with an auto-hidden taskbar). The
 * desktop, the taskbar and CSL's own windows are never fullscreen. */
typedef enum ls_shell_state {   /* SHQueryUserNotificationState (QUNS_*) values */
    LS_QUNS_UNKNOWN = 0, LS_QUNS_NOT_PRESENT = 1, LS_QUNS_BUSY = 2, LS_QUNS_D3D_FULLSCREEN = 3,
    LS_QUNS_PRESENTATION = 4, LS_QUNS_ACCEPTS = 5, LS_QUNS_QUIET_TIME = 6, LS_QUNS_APP = 7
} ls_shell_state;

typedef struct ls_fullscreen_probe {
    bool has_window;         /* a foreground window was read (rects valid) */
    bool shell;              /* desktop, taskbar or another shell surface */
    bool own;                /* one of CSL's windows */
    bool cloaked;            /* minimized, invisible or cloaked */
    ls_recti window;         /* foreground window rectangle (px) */
    ls_recti monitor;        /* its monitor (px) */
    ls_recti work;           /* that monitor's work area (px) */
    bool maximized;          /* IsZoomed */
    bool caption;            /* WS_CAPTION */
    int shell_state;         /* ls_shell_state; LS_QUNS_UNKNOWN when the query failed */
} ls_fullscreen_probe;

bool ls_fullscreen_detect(const ls_fullscreen_probe *p);

typedef enum ls_fs_change { LS_FS_SAME = 0, LS_FS_ENTER, LS_FS_EXIT } ls_fs_change;
typedef struct ls_fullscreen_state { bool active; } ls_fullscreen_state;
/* Follows detection; disabling the preference always ends fullscreen
 * suppression. Returns the transition to act on. */
ls_fs_change ls_fullscreen_update(ls_fullscreen_state *s, bool enabled, bool detected);

/* ---- language change feedback (Phase 05) ---- */

#define LS_LANG_FEEDBACK_SECONDS 0.8f

typedef struct ls_langfb {
    bool known;              /* a verified layout has been seen */
    uint32_t layout;         /* last verified layout (HKL bits) */
} ls_langfb;

typedef struct ls_langfb_input {
    uint32_t layout;         /* the verified active layout now, 0 when unknown */
    ls_visibility mode;
    bool enabled;            /* Language change feedback */
    bool when_hidden;        /* Briefly show language changes when the indicator is hidden */
    bool fullscreen;         /* fullscreen suppression is active */
    bool busy;               /* a correction, undo or switch of CSL's own is running, a correction
                              * surface is shown, or the island is open */
} ls_langfb_input;

typedef enum ls_langfb_action {
    LS_LANGFB_NONE = 0,      /* nothing changed, or nothing to show */
    LS_LANGFB_EMPHASIZE,     /* Always visible: emphasize the compact indicator briefly */
    LS_LANGFB_FLASH          /* Suggestions only: show the compact indicator briefly, click-through */
} ls_langfb_action;

/* Called with every verified reading (polls included). Acts once per actual
 * change: repeated readings of the same layout, the first reading and changes
 * while suppressed are recorded without feedback (nothing is replayed later). */
ls_langfb_action ls_langfb_update(ls_langfb *s, const ls_langfb_input *in);

/* ---- native title bar theme (settings window) ---- */

/* Per window: whether the dark title bar attribute must be (re)applied.
 * A new window always applies it, before it is first shown. */
typedef struct ls_title_theme { bool applied; bool dark; } ls_title_theme;
bool ls_title_theme_needs_apply(ls_title_theme *t, bool dark);

/* ---- color ---- */

typedef struct ls_rgb { uint8_t r, g, b; } ls_rgb;

/* WCAG relative luminance, 0..1. */
float ls_luminance(ls_rgb c);
/* WCAG contrast ratio between two colors, 1..21. */
float ls_contrast(ls_rgb a, ls_rgb b);
/* Black or white, whichever reads better on `background`. */
ls_rgb ls_text_on(ls_rgb background);

/* ---- startup command ---- */

/* Writes "\"<exe_path>\"" (the Run key value) into out. Returns false when it
 * does not fit or the path is empty or already contains a quote. */
bool ls_startup_command(const wchar_t *exe_path, wchar_t *out, size_t out_count);

#ifdef __cplusplus
}
#endif

#endif /* LS_LOGIC_H */
