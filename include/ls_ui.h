/*
 * LangSwitch: the Dynamic Island, drawn and hit tested with CUI.
 *
 * This file only talks to CUI, never to Windows, so the same code draws the
 * real overlay (through the software renderer into a layered window) and the
 * images the tests check.
 */
#ifndef LS_UI_H
#define LS_UI_H

#include <cui/cui.h>

#include "ls_logic.h"
#include "ls_design.h"
#include "ls_icons.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Colors and system settings the capsule follows. */
typedef struct ls_palette {
    ls_rgb accent;            /* active segment fill (from the Windows accent) */
    ls_rgb accent_text;       /* label on the accent (black or white by contrast) */
    ls_rgb surface;           /* capsule fill */
    uint8_t surface_alpha;    /* capsule fill opacity at full (hover) visibility */
    ls_rgb text;              /* inactive labels */
    ls_rgb border;            /* capsule outline */
    uint8_t border_alpha;
    bool high_contrast;       /* system high contrast: opaque system colors */
    bool reduced_motion;      /* animations snap */
} ls_palette;

/* A correction surface in the island (same visual system as the switcher). */
typedef enum ls_notice_kind { LS_NOTICE_NONE = 0, LS_NOTICE_SUGGESTION, LS_NOTICE_RESULT /* feedback */ } ls_notice_kind;
typedef enum ls_feedback_icon { LS_FEEDBACK_CHECK = 0, LS_FEEDBACK_WARNING, LS_FEEDBACK_UNDO } ls_feedback_icon;

typedef struct ls_notice {
    ls_notice_kind kind;
    const char *from_label, *to_label;  /* "EN", "FA" */
    const char *original;               /* UTF-8, bounded preview */
    const char *corrected;              /* UTF-8, bounded preview */
    bool cut;                           /* previews are shortened */
    const char *message;                /* feedback: "Corrected", "Layout not switched", ... (never user text) */
    bool success;
    ls_feedback_icon icon;              /* feedback indicator */
} ls_notice;

#define LS_NOTICE_MAX_WIDTH_DIP   LS_SUGGEST_MAX_W
#define LS_NOTICE_MIN_WIDTH_DIP   LS_SUGGEST_MIN_W
#define LS_NOTICE_PAD_DIP          14.0f
#define LS_NOTICE_LINES             3     /* corrected text: lines shown before "…" */

/* The pointer as the host polled it (GetCursorPos / GetAsyncKeyState), in
 * canvas DIP. While the window is click-through it receives no mouse input,
 * so this, not CUI's mouse, drives activation. !valid: use CUI's mouse (tests). */
typedef struct ls_pointer {
    bool valid;
    float x, y;
    bool buttons;           /* any mouse button held */
    bool alt;
} ls_pointer;

/* What the island shows this frame. */
typedef struct ls_view {
    int count;
    const char *labels[LS_MAX_LAYOUTS];   /* UTF-8 */
    int active;                           /* index of the verified active layout, -1 if unknown */
    cui_font font;                        /* language labels (Vazirmatn SemiBold) */
    cui_font fonts[LS_TYPE_COUNT];        /* by role; 0 entries fall back to `font` */
    float cap_ratio;                      /* label font cap height / em (0: center the line box) */
    float scale;                          /* interface scale, 0.75 .. 1.5 (0 = 1) */
    int align;                            /* island in its canvas: -1 left, 0 center, 1 right */
    float idle_opacity, active_opacity;   /* 0 = LS_OPACITY_IDLE / LS_OPACITY_ACTIVE */
    bool show_settings;                   /* settings button in the open island */
    bool interaction_set;                 /* false: ls_interaction_defaults */
    ls_interaction_config interaction;
    ls_pointer pointer;
    bool open_request;                    /* activation shortcut pressed since the last frame */
    float anim_duration;                  /* island open / close, seconds (0 = LS_EXPAND_DURATION) */
    bool preview;                         /* a static picture (settings preview): no input, no state machine */
    float preview_t;                      /* with preview: 0 idle .. 1 open */
    ls_palette palette;
    ls_notice notice;
    bool indicator_hidden;                /* Suggestions only: no ordinary indicator; a correction surface
                                           * grows from the top edge and nothing is drawn without one */
    bool emphasis;                        /* language change feedback: emphasize the compact indicator */
} ls_view;

typedef struct ls_frame_result {
    int clicked;          /* segment left-clicked this frame, or -1 */
    int right_clicked;    /* segment right-clicked this frame, or -1 */
    int hovered;          /* segment under the pointer, or -1 */
    bool pointer_inside;  /* pointer over the visible island */
    ls_island_state state;
    float progress;       /* expansion as drawn, 0 collapsed .. 1 expanded */
    ls_rectf island;      /* the visible island in the canvas (DIP); the host
                           * makes this the window region, so drawing, hit
                           * testing and input always agree */
    float island_radius;  /* lower corner radius of `island` (DIP) */
    float wake_after;     /* seconds until a timed change (collapse delay), < 0 none */
    bool apply, dismiss;  /* suggestion buttons clicked this frame */
    bool settings;        /* settings button clicked this frame */
    float notice_progress;/* 0 switcher .. 1 correction surface */
    bool interactive;     /* the window should take input (else click-through) */
    ls_rectf idle;        /* the idle island in the canvas (activation area) */
    float idle_radius;
    bool empty;           /* nothing is drawn: the host hides the window (no region, no input) */
    float emphasis;       /* language change emphasis as drawn, 0..1 */
} ls_frame_result;

#define LS_SWITCH_DURATION    LS_DURATION_PILL    /* accent pill slide */

/* Expanded geometry for a view, in DIP (measures labels with CUI). */
void ls_ui_measure(cui_ctx *ui, const ls_view *view, ls_geometry *out);

/* Size of the canvas (and the native window) for a view, in DIP: wide and
 * tall enough for every state, so the window never moves or resizes while
 * the island animates inside it. */
void ls_ui_canvas_size(cui_ctx *ui, const ls_view *view, float *w, float *h);

/* Builds one frame. Call between cui_begin_frame and cui_end_frame, with a
 * viewport the size ls_ui_canvas_size returned. `island` keeps the state
 * machine between frames. */
ls_frame_result ls_ui_frame(cui_ctx *ui, const ls_view *view, ls_island *island, bool visible);

/* Prepares a CUI context for the island: transparent background and reduced
 * motion as given. Call when settings change. */
void ls_ui_apply_settings(cui_ctx *ui, const ls_palette *palette);

#ifdef __cplusplus
}
#endif

#endif /* LS_UI_H */
