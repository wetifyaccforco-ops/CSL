/*
 * LangSwitch: application lifecycle and state.
 *
 * One thread, one message loop, no busy waiting:
 *  - a hidden tray window owns the timers, the notification icon and the
 *    system broadcasts (settings, display, power, Explorer restarts);
 *  - the overlay window takes the mouse and is drawn with CUI on demand;
 *  - the active layout is re-read from Windows on foreground changes
 *    (EVENT_SYSTEM_FOREGROUND) and by a 100 ms poll, because Windows sends no
 *    cross-process notification when another application's layout changes;
 *  - frames are drawn only when something changed or an animation runs.
 *
 * The highlighted segment always comes from GetKeyboardLayout on the focused
 * thread of the foreground application, never from what was clicked.
 */
#include "ls_win.h"

#include <cui/cui_render.h>

#include <commctrl.h>
#include <shellapi.h>
#include <stdio.h>
#include <wtsapi32.h>
#include <string.h>
#include <time.h>

#define LS_TRAY_CLASS      L"LangSwitch.Tray"
#define LS_MUTEX_NAME      L"Local\\LangSwitch.SingleInstance.9b0f3c2e"

#define LS_TIMER_POLL      1
#define LS_TIMER_ANIM      2
#define LS_TIMER_VERIFY    3
#define LS_POLL_MS         100        /* active layout: well inside the 200 ms target */
#define LS_LIST_EVERY      10         /* layout list: every 10th poll (1 s) */
#define LS_ANIM_MS         15
#define LS_VERIFY_MS       15
#define LS_VERIFY_FALLBACK_MS 150     /* then ask the focus window directly, once */
#define LS_VERIFY_TIMEOUT_MS  600
#define LS_TIMER_SMART     4          /* smart correction: typing pause */
#define LS_TIMER_NOTICE    5          /* result surface: back to the switcher */
#define LS_TIMER_EXPIRE    6          /* a suggestion nobody acted on */
#define LS_TIMER_SETTLE    7          /* after a correction: the caret is checked once more */
#define LS_TIMER_POINTER   8          /* bounded pointer polling for intentional activation */
#define LS_POINTER_NEAR_MS 30         /* pointer near the island, or the island not idle */
#define LS_POINTER_FAR_MS  120        /* pointer far away: position only, no rendering */
#define LS_POINTER_NEAR_DIP 48.0f
#define LS_RESULT_MS       ((UINT)(LS_FEEDBACK_SECONDS * 1000))
#define LS_SUGGEST_EXPIRE_MS 12000
#define LS_TIMER_SAVE      9          /* settings: debounced save */
#define LS_TIMER_QUIET     10         /* Quiet Mode: a timed pause ends */
#define LS_TIMER_LANGFB    11         /* language change feedback: its brief display ends */
#define LS_TIMER_FULLSCREEN 12        /* fullscreen awareness: bounded re-check */
#define LS_TIMER_UIA_WARM  13         /* after a foreground change: ask the focused element once */
#define LS_UIA_WARM_MS     300
#define LS_FULLSCREEN_MS   500
#define LS_SAVE_MS         500
#define LS_QUIET_CHECK_MS  15000
/* Global shortcuts: hotkey id = LS_HOTKEY_BASE + ls_shortcut_action. Accept and
 * Dismiss are registered only while a suggestion is shown. */
#define LS_HOTKEY_BASE     100

#ifndef LS_VERSION
#define LS_VERSION "0.5.0"
#endif
#ifndef LS_COMMIT
#define LS_COMMIT "local"
#endif

/* Automatic smart correction stays locked until the independent accuracy
 * evaluation (docs/accuracy-report.md) meets its acceptance targets. */
#define LS_AUTO_GATE_PASSED 0
static bool g_auto_gate = LS_AUTO_GATE_PASSED;   /* a variable, so the code paths stay compiled and analyzed */

typedef struct ls_pending {
    bool active;
    HKL want;
    DWORD thread;
    HWND top, focus;
    bool fallback_sent;
    ULONGLONG start;
} ls_pending;

static struct {
    HINSTANCE inst;
    DWORD pid;
    HWND tray;
    ls_overlay ov;
    UINT msg_taskbar_created;
    HICON icon_small;
    HWINEVENTHOOK fg_hook;

    cui_ctx *ui;
    cui_sw_renderer *sw;
    cui_font font;
    cui_font fonts[LS_TYPE_COUNT];
    float cap_ratio;
    ls_interaction_config interaction;
    bool interactive;           /* the overlay takes input (else WS_EX_TRANSPARENT) */
    bool open_request;          /* activation shortcut pressed */
    bool hotkey_accept, hotkey_dismiss;

    /* settings */
    ls_settings settings;
    ls_settings_window win;
    bool hk_ok[LS_SC_COUNT];            /* registered now */
    ls_hotkey hk_reg[LS_SC_COUNT];      /* what is registered under each id */
    char hk_problem[LS_SC_COUNT][96];
    bool hotkeys_paused;                /* a shortcut is being recorded */
    char startup_error[128];
    char fg_exe[LS_SET_APP_LEN];
    ls_app_support fg_support;
    const char *fg_editor;              /* the editor type the Applications page reports (static text) */
    /* the last editor probed in the foreground application (no text): what the Applications page shows */
    DWORD seen_pid;
    ls_tier seen_tier;
    bool seen_password, seen_restricted, seen_code;
    const char *seen_type;
    HWINEVENTHOOK text2_hook, ia2_hook;
    int diag_replace, diag_undo, diag_manual, diag_probe;   /* outcome codes for the tests (LS_WM_DIAG) */
    char quiet_text[16];
    char platform[64];
    UINT pointer_ms;            /* current polling interval */
    bool ptr_in_idle, ptr_in_island, ptr_buttons, ptr_alt, ptr_near;
    ls_rectf last_idle, last_island;
    float last_idle_r, last_island_r;
    ls_island_state last_state;
    bool btn_latch;             /* a press seen by polling, not yet given to a frame */

    ls_layout_list layouts;
    int active;                 /* index into layouts, from Windows; -1 unknown */
    ls_appearance appearance;
    ls_palette palette;
    ls_pending pending;

    HMONITOR monitor;
    ls_recti work;
    UINT dpi;
    ls_geometry geo;
    float canvas_w, canvas_h;
    bool tooltips_dirty;
    ls_island island;

    bool want_visible;          /* the overlay window is shown (follows g.pres.window) */
    bool anim_timer;

    /* Phase 05: visibility modes, language feedback, fullscreen */
    ls_presence pres;           /* what the overlay may do now */
    bool reveal, reveal_armed;  /* the Open Dynamic Island shortcut showed a hidden island */
    bool flash;                 /* Suggestions only: brief language display */
    bool emphasis;              /* language change emphasis */
    bool own_switch;            /* the next layout reading follows CSL's own switch */
    bool poll_on, pointer_on, fs_timer;
    ls_langfb langfb;
    ls_fullscreen_state fs;

    /* correction */
    ls_prefs prefs;
    ls_fix fix;                 /* the pending suggestion / last transaction */
    bool fix_switching;         /* waiting to verify the layout after a replacement */
    ls_notice notice;
    char notice_msg[64];
    HWINEVENTHOOK text_hook, focus_hook;
    uint32_t dismissed[8];
    int dismissed_next;
    DWORD last_app_pid;         /* foreground application other than LangSwitch */
    unsigned poll_count;
    LARGE_INTEGER qpf, last_frame;
} g;

/* ---------------------------------------------------------------------- */

static float ls__scale(void) { return ls_scale_for_dpi(g.dpi); }

static void ls__update_monitor(HWND foreground) {
    HMONITOR mon = ls_pick_monitor(foreground);
    ls_recti work;
    UINT dpi = 96;
    if (!ls_monitor_info(mon, &work, &dpi)) {
        mon = ls_pick_monitor(NULL);
        if (!ls_monitor_info(mon, &work, &dpi)) return;
    }
    if (mon != g.monitor || dpi != g.dpi || memcmp(&work, &g.work, sizeof work) != 0) g.tooltips_dirty = true;
    g.monitor = mon;
    g.work = work;
    g.dpi = dpi;
}

/* Mouse buttons from polling alone (no hook): held now (high bit), or pressed
 * and released since the last poll (low bit). A quick click lasts less than
 * one polling interval, so the low bit is what lets a click during the hover
 * dwell cancel the activation. A press seen by a poll is latched until the
 * next frame consumes it, so polling and drawing never lose it between them. */
static bool ls__buttons_poll(void) {
    SHORT l = GetAsyncKeyState(VK_LBUTTON), r = GetAsyncKeyState(VK_RBUTTON), m = GetAsyncKeyState(VK_MBUTTON);
    bool held = ((l | r | m) & 0x8000) != 0;
    if (((l | r | m) & 0x0001) != 0 || held) g.btn_latch = true;
    return held;
}

static bool ls__buttons_take(void) {
    bool held = ls__buttons_poll();
    bool any = held || g.btn_latch;
    g.btn_latch = false;
    return any;
}

/* The pointer in canvas DIP, read now (GetCursorPos / GetAsyncKeyState):
 * used only to decide intentional activation, never stored. */
static ls_pointer ls__pointer(void) {
    ls_pointer p;
    memset(&p, 0, sizeof p);
    p.valid = true;
    POINT pt;
    float s = ls__scale();
    if (GetCursorPos(&pt) && g.ov.visible) {
        p.x = (float)(pt.x - g.ov.x) / s;
        p.y = (float)(pt.y - g.ov.y) / s;
    } else {
        p.x = p.y = -1e6f;
    }
    p.buttons = ls__buttons_take();
    p.alt = g.interaction.method == LS_ACTIVATE_ALT && (GetAsyncKeyState(VK_MENU) & 0x8000);
    return p;
}

static ls_view ls__view(void) {
    ls_view v;
    memset(&v, 0, sizeof v);
    v.count = g.layouts.count;
    for (int i = 0; i < v.count; i++) v.labels[i] = g.layouts.items[i].label;
    v.active = g.active;
    v.font = g.font;
    memcpy(v.fonts, g.fonts, sizeof g.fonts);
    v.cap_ratio = g.cap_ratio;
    v.scale = (float)g.settings.scale_pct / 100.0f;
    v.idle_opacity = (float)g.settings.idle_opacity / 100.0f;
    v.active_opacity = (float)g.settings.active_opacity / 100.0f;
    v.align = g.settings.position == LS_POS_TOP_LEFT ? -1 : g.settings.position == LS_POS_TOP_RIGHT ? 1 : 0;
    v.anim_duration = (float)g.settings.anim_ms / 1000.0f;
    v.show_settings = true;
    v.interaction_set = true;
    v.interaction = g.interaction;
    v.pointer = ls__pointer();
    v.open_request = g.open_request;
    v.palette = g.palette;
    v.notice = g.notice;
    v.indicator_hidden = !g.pres.indicator;
    v.emphasis = g.emphasis;
    if (g.flash && !g.reveal) {
        /* the brief language display never activates and never takes the pointer */
        v.interaction.method = LS_ACTIVATE_SHORTCUT;
        v.interaction.click_through = true;
        v.open_request = false;
    }
    return v;
}

static void ls__request_switch(int index);
static void ls__open_settings(void);
static void ls__settings_changed(bool save);
static void ls__fix_from_segment(int index);
static void ls__fix_apply_pending(void);
static void ls__fix_dismiss(void);
static void ls__fix_result_layout(bool switched);
static void ls__apply_presence(void);
static void ls__set_visible(bool visible);

/* Layouts whose short label does not identify them alone (EN-US, EN1, ...):
 * the only ones that get a tooltip. */
static void ls__ambiguous(bool *out) {
    for (int i = 0; i < g.layouts.count; i++) {
        out[i] = false;
        const char *a = g.layouts.items[i].label;
        for (const char *c = a; *c; c++)
            if ((*c >= '0' && *c <= '9') || *c == '-' || *c == '#') out[i] = true;
    }
}

/* Draws one frame with CUI and pushes it to the layered window. */
static void ls__render(void) {
    if (!g.ov.hwnd || !g.want_visible) return;
    float scale = ls__scale();
    ls_view v = ls__view();
    ls_ui_apply_settings(g.ui, &g.palette);
    ls_geometry geo;
    ls_ui_measure(g.ui, &v, &geo);
    float cw, ch;
    ls_ui_canvas_size(g.ui, &v, &cw, &ch);
    if (geo.count != g.geo.count || geo.width != g.geo.width || cw != g.canvas_w) g.tooltips_dirty = true;
    g.geo = geo;
    g.canvas_w = cw;
    g.canvas_h = ch;

    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    float dt = g.last_frame.QuadPart ? (float)((double)(now.QuadPart - g.last_frame.QuadPart) / (double)g.qpf.QuadPart) : 0.0f;
    if (dt > 0.1f) dt = 0.1f;               /* after an idle stretch: no jump */
    g.last_frame = now;

    cui_set_viewport(g.ui, cw, ch, scale);
    cui_begin_frame(g.ui, dt);
    ls_frame_result res = ls_ui_frame(g.ui, &v, &g.island, g.want_visible);
    cui_end_frame(g.ui);
    g.open_request = false;
    g.last_idle = res.idle; g.last_idle_r = res.idle_radius;
    g.last_island = res.island; g.last_island_r = res.island_radius;
    g.last_state = res.state;
    g.ptr_in_idle = ls_in_island_shape(res.idle, res.idle_radius, v.pointer.x, v.pointer.y);
    g.ptr_in_island = ls_in_island_shape(res.island, res.island_radius, v.pointer.x, v.pointer.y);
    g.ptr_buttons = v.pointer.buttons;
    g.ptr_alt = v.pointer.alt;

    const cui_draw_data *dd = cui_get_draw_data(g.ui);
    if (ls_overlay_resize_bitmap(&g.ov, dd->width_px, dd->height_px)) {
        cui_sw_render(g.sw, dd, g.ov.bits, g.ov.w, g.ov.h, g.ov.w * 4, CUI_SW_BGRA);
        /* Region = the island as drawn plus its antialiased edge, so input and pixels agree
         * and the edge coverage is never clipped. */
        ls_overlay_set_region(&g.ov, res.island.x * scale, res.island.w * scale, res.island.h * scale, res.island_radius * scale);
        int x, y;
        ls_place_ex(g.work, g.ov.w, scale, (ls_position)g.settings.position, &x, &y);
        ls_overlay_present(&g.ov, x, y, 255);
        if (!g.ov.visible) ls_overlay_show(&g.ov, true);
        /* the region and pixels are in place: now the input ownership follows */
        ls_overlay_set_click_through(&g.ov, !res.interactive);
        g.interactive = res.interactive;
    }
    if (g.tooltips_dirty) {
        bool amb[LS_MAX_LAYOUTS];
        ls__ambiguous(amb);
        ls_overlay_set_tooltips(&g.ov, &g.layouts, &g.geo, (cw - geo.width) * 0.5f, amb, scale);
        g.tooltips_dirty = false;
    }

    /* Frames only while a spring moves or the collapse delay runs. The state
     * is decided from the previous frame's expansion, so a frame that ends a
     * transition (always the case with reduced motion, where the spring snaps)
     * still reports EXPANDING / COLLAPSING: one more frame settles it, so the
     * state, a temporary reveal and language feedback never wait on a frame
     * that is not coming. */
    bool settling = res.state == LS_ISLAND_EXPANDING || res.state == LS_ISLAND_COLLAPSING;
    bool more = cui_needs_redraw(g.ui) || res.wake_after >= 0.0f || settling;
    if (more && !g.anim_timer) { SetTimer(g.tray, LS_TIMER_ANIM, LS_ANIM_MS, NULL); g.anim_timer = true; }
    if (!more && g.anim_timer) { KillTimer(g.tray, LS_TIMER_ANIM); g.anim_timer = false; }

    /* A temporary reveal lasts until the island has opened and closed again. */
    if (g.reveal) {
        if (res.state != LS_ISLAND_IDLE && res.state != LS_ISLAND_HIDDEN) g.reveal_armed = true;
        else if (g.reveal_armed && res.progress < 0.001f && !g.island.open) { g.reveal = g.reveal_armed = false; ls__apply_presence(); return; }
    }
    /* Nothing left to draw and nothing allowed: no window at all (no region, no input). */
    if (res.empty && !g.pres.window) { ls__set_visible(false); return; }

    if (res.clicked >= 0) ls__request_switch(res.clicked);
    if (res.right_clicked >= 0) ls__fix_from_segment(res.right_clicked);
    if (res.apply) ls__fix_apply_pending();
    if (res.dismiss) ls__fix_dismiss();
    if (res.settings) ls__open_settings();
}

/* Bounded pointer polling: it only decides when a frame is needed for
 * activation (pointer entering / leaving the island, a button or Alt
 * changing near it). Far from the island it polls slowly and renders
 * nothing; nothing about the pointer is kept or reported. */
static void ls__pointer_tick(void) {
    if (!g.want_visible || !g.ov.visible || !g.pres.hover) return;
    POINT pt;
    float sc = ls__scale();
    ls_pointer p;
    memset(&p, 0, sizeof p);
    if (GetCursorPos(&pt)) { p.x = (float)(pt.x - g.ov.x) / sc; p.y = (float)(pt.y - g.ov.y) / sc; }
    else p.x = p.y = -1e6f;
    p.buttons = ls__buttons_poll() || g.btn_latch;
    p.alt = g.interaction.method == LS_ACTIVATE_ALT && (GetAsyncKeyState(VK_MENU) & 0x8000);
    bool in_idle = ls_in_island_shape(g.last_idle, g.last_idle_r, p.x, p.y);
    bool in_island = ls_in_island_shape(g.last_island, g.last_island_r, p.x, p.y);
    float m = LS_POINTER_NEAR_DIP;
    ls_rectf zone = { g.last_island.x - m, -m, g.last_island.w + 2 * m, g.last_island.h + 2 * m };
    bool is_near = p.x >= zone.x && p.x < zone.x + zone.w && p.y >= zone.y && p.y < zone.y + zone.h;
    bool changed = in_idle != g.ptr_in_idle || in_island != g.ptr_in_island ||
                   (is_near && (p.buttons != g.ptr_buttons || p.alt != g.ptr_alt));
    if (!is_near) g.btn_latch = false;          /* a click far away never affects a later visit */
    if (changed && !g.anim_timer) ls__render();
    UINT want = (is_near || g.last_state != LS_ISLAND_IDLE) ? LS_POINTER_NEAR_MS : LS_POINTER_FAR_MS;
    if (want != g.pointer_ms) { g.pointer_ms = want; SetTimer(g.tray, LS_TIMER_POINTER, want, NULL); }
    g.ptr_near = is_near;
}


/* Re-reads the layout list; returns true when it changed. */
static bool ls__refresh_layouts(void) {
    ls_layout_list now;
    ls_kb_enumerate(&now);
    bool changed = !ls_kb_same_list(&now, &g.layouts);
    if (changed) {
        HKL active = g.active >= 0 && g.active < g.layouts.count ? g.layouts.items[g.active].hkl : NULL;
        g.layouts = now;
        g.active = ls_kb_index_of(&g.layouts, active);
        g.tooltips_dirty = true;
    } else {
        /* names can change with the display language; keep the fresh ones */
        g.layouts = now;
    }
    return changed;
}

/* Language change feedback: every verified reading goes through the state
 * machine, which acts once per real change and never for CSL's own switches,
 * corrections, undo, an open island, a shown surface or fullscreen. */
static void ls__language_feedback(uint32_t layout) {
    ls_langfb_input in;
    memset(&in, 0, sizeof in);
    in.layout = layout;
    in.mode = (ls_visibility)g.settings.island_visibility;
    in.enabled = g.settings.lang_feedback;
    in.when_hidden = g.settings.lang_feedback_hidden;
    in.fullscreen = g.fs.active;
    in.busy = g.own_switch || g.pending.active || g.fix_switching || g.notice.kind != LS_NOTICE_NONE || g.reveal ||
              g.island.open || (g.last_state != LS_ISLAND_IDLE && g.last_state != LS_ISLAND_HIDDEN);
    g.own_switch = false;
    ls_langfb_action a = ls_langfb_update(&g.langfb, &in);
    if (a == LS_LANGFB_NONE) return;
    g.emphasis = true;
    g.flash = a == LS_LANGFB_FLASH;
    SetTimer(g.tray, LS_TIMER_LANGFB, (UINT)(LS_LANG_FEEDBACK_SECONDS * 1000.0f), NULL);
    if (g.flash) ls__apply_presence();
}

static void ls__language_feedback_end(void) {
    KillTimer(g.tray, LS_TIMER_LANGFB);
    bool was_flash = g.flash;
    g.flash = g.emphasis = false;
    if (was_flash) ls__apply_presence();
    else ls__render();
}

/* Reads the foreground application's layout from Windows and shows it. */
static void ls__sync(bool reposition) {
    ls_kb_target t = ls_kb_query();
    bool dirty = false;
    if (t.valid && t.process != g.pid) {
        int idx = ls_kb_index_of(&g.layouts, t.hkl);
        if (idx < 0) {                     /* a layout we have not seen: re-enumerate */
            dirty |= ls__refresh_layouts();
            idx = ls_kb_index_of(&g.layouts, t.hkl);
        }
        if (idx != g.active) { g.active = idx; dirty = true; }
        if (idx >= 0) ls__language_feedback((uint32_t)(uintptr_t)t.hkl);
        if (reposition) {
            HMONITOR before = g.monitor;
            UINT dpi = g.dpi;
            ls__update_monitor(t.top);
            if (before != g.monitor || dpi != g.dpi) dirty = true;
        }
    }
    if (dirty) ls__render();
}

/* ---- switching ---- */

static void ls__request_switch(int index) {
    if (index < 0 || index >= g.layouts.count) return;
    HKL want = g.layouts.items[index].hkl;
    ls_kb_target t = ls_kb_query();
    if (!t.valid || t.process == g.pid) return;
    if (t.hkl == want) return;              /* already active: nothing to do */
    ls_switch_status st = ls_kb_request(t.top, want);
    if (st != LS_SWITCH_SENT) {
        /* Denied (elevated target, UIPI) or gone: the indicator keeps showing the
         * real layout and nothing is retried. */
        g.pending.active = false;
        ls__sync(false);
        return;
    }
    g.pending.active = true;
    g.pending.want = want;
    g.pending.thread = t.thread;
    g.pending.top = t.top;
    g.pending.focus = t.focus;
    g.pending.fallback_sent = false;
    g.pending.start = GetTickCount64();
    SetTimer(g.tray, LS_TIMER_VERIFY, LS_VERIFY_MS, NULL);
}

static void ls__verify_tick(void) {
    if (!g.pending.active) { KillTimer(g.tray, LS_TIMER_VERIFY); return; }
    ULONGLONG elapsed = GetTickCount64() - g.pending.start;
    HKL now = ls_kb_thread_layout(g.pending.thread);
    bool done = false;
    if (now == g.pending.want) {
        done = true;                                    /* verified */
    } else if (!IsWindow(g.pending.top) || now == NULL) {
        done = true;                                    /* target went away */
    } else if (!g.pending.fallback_sent && elapsed >= LS_VERIFY_FALLBACK_MS &&
               g.pending.focus && g.pending.focus != g.pending.top && IsWindow(g.pending.focus)) {
        /* Some frameworks only handle the request in the focused child. One more
         * request, then no more. */
        g.pending.fallback_sent = true;
        ls_kb_request(g.pending.focus, g.pending.want);
    } else if (elapsed >= LS_VERIFY_TIMEOUT_MS) {
        done = true;                                    /* rejected: keep the real state */
    }
    if (done) {
        g.pending.active = false;
        KillTimer(g.tray, LS_TIMER_VERIFY);
        if (g.fix_switching) {
            g.fix_switching = false;
            ls__fix_result_layout(now == g.pending.want);
        }
    }
    if (done) g.own_switch = true;   /* the reading that follows is CSL's own switch: no feedback */
    ls__sync(false);   /* the indicator follows Windows either way */
}

/* ---- correction ---- */

static const char *ls__lang_label(ls_lang l) { return l == LS_LANG_FA ? "FA" : l == LS_LANG_EN ? "EN" : "?"; }

static void ls__clear_notice_quiet(void);
static void ls__suggest_keys(bool on) {
    /* Ctrl+Alt+Enter / Ctrl+Alt+Escape exist only while a suggestion is shown,
     * so they never take those combinations from other applications otherwise */
    if (g.hotkeys_paused) on = false;
    if (on && !g.hotkey_accept && !g.hotkey_dismiss) {
        ls_hotkey a = g.settings.shortcuts[LS_SC_ACCEPT], d = g.settings.shortcuts[LS_SC_DISMISS];
        g.hotkey_accept = a.vk && RegisterHotKey(g.tray, LS_HOTKEY_BASE + LS_SC_ACCEPT, a.mods | MOD_NOREPEAT, a.vk) != 0;
        g.hotkey_dismiss = d.vk && RegisterHotKey(g.tray, LS_HOTKEY_BASE + LS_SC_DISMISS, d.mods | MOD_NOREPEAT, d.vk) != 0;
    } else if (!on) {
        if (g.hotkey_accept) UnregisterHotKey(g.tray, LS_HOTKEY_BASE + LS_SC_ACCEPT);
        if (g.hotkey_dismiss) UnregisterHotKey(g.tray, LS_HOTKEY_BASE + LS_SC_DISMISS);
        g.hotkey_accept = g.hotkey_dismiss = false;
    }
}

static void ls__show_feedback(const char *msg, bool ok, ls_feedback_icon icon) {
    ls__suggest_keys(false);
    if (ok && !g.settings.feedback) { ls__clear_notice_quiet(); return; }   /* problems are always shown */
    if (!g.pres.notices) { ls__clear_notice_quiet(); return; }             /* Hidden or fullscreen: nothing is presented */
    snprintf(g.notice_msg, sizeof g.notice_msg, "%s", msg);
    memset(&g.notice, 0, sizeof g.notice);
    g.notice.kind = LS_NOTICE_RESULT;
    g.notice.message = g.notice_msg;
    g.notice.success = ok;
    g.notice.icon = icon;
    KillTimer(g.tray, LS_TIMER_EXPIRE);
    SetTimer(g.tray, LS_TIMER_NOTICE, LS_RESULT_MS, NULL);
    ls__apply_presence();
}

static void ls__show_result(const char *msg, bool ok) { ls__show_feedback(msg, ok, ok ? LS_FEEDBACK_CHECK : LS_FEEDBACK_WARNING); }

static void ls__clear_notice_quiet(void) {
    if (g.notice.kind == LS_NOTICE_NONE) return;
    memset(&g.notice, 0, sizeof g.notice);
    KillTimer(g.tray, LS_TIMER_NOTICE);
    KillTimer(g.tray, LS_TIMER_EXPIRE);
    ls__apply_presence();   /* Suggestions only: the surface shrinks away, then the window goes */
}

static void ls__clear_notice(void) {
    ls__suggest_keys(false);
    if (g.notice.kind == LS_NOTICE_NONE) return;
    memset(&g.notice, 0, sizeof g.notice);
    KillTimer(g.tray, LS_TIMER_NOTICE);
    KillTimer(g.tray, LS_TIMER_EXPIRE);
    ls__apply_presence();   /* Suggestions only: the surface shrinks away, then the window goes */
}

static void ls__show_suggestion(void) {
    if (!g.pres.notices) {                     /* nowhere to show it: nothing is suggested */
        SecureZeroMemory(&g.fix, sizeof g.fix);
        ls__clear_notice();
        return;
    }
    memset(&g.notice, 0, sizeof g.notice);
    g.notice.kind = LS_NOTICE_SUGGESTION;
    g.notice.from_label = ls__lang_label(g.fix.from);
    g.notice.to_label = ls__lang_label(g.fix.to);
    g.notice.original = g.fix.preview_from;
    g.notice.corrected = g.fix.preview_to;
    g.notice.cut = g.fix.preview_cut;
    KillTimer(g.tray, LS_TIMER_NOTICE);
    SetTimer(g.tray, LS_TIMER_EXPIRE, LS_SUGGEST_EXPIRE_MS, NULL);   /* re-armed while it is updated */
    ls__suggest_keys(true);
    ls__apply_presence();
}

/* Text and layout are separate outcomes: success is only both verified. */
static void ls__fix_result_layout(bool switched) {
    ls_fix_settle_caret(&g.fix);                      /* the layout change must not leave a selection */
    SetTimer(g.tray, LS_TIMER_SETTLE, 150, NULL);
    char msg[64];
    if (switched) snprintf(msg, sizeof msg, "Corrected to %s", ls__lang_label(g.fix.to));
    else snprintf(msg, sizeof msg, "Text corrected; layout not switched");
    ls__show_result(msg, switched);
}

/* A reason as a number for LS_WM_DIAG (index + 1 in this list, 99 unknown). */
static int ls__reason_code(const char *r) {
    static const char *const known[] = {
        "No text field", "Protected field", "Restricted application", "Not supported in this app", "Read-only field",
        "Paused for this app", "Cannot read the selection", "Select text first", "Selection too long", "Choose English or Persian",
        "Needs English and Persian layouts", "Nothing to correct", "Result too long", "Language data missing", "Nothing to undo",
        "Undo expired", "Different window", "Text changed since", "Cannot select", "Undone", "Undo not verified", NULL };
    if (!r) return 0;
    for (int i = 0; known[i]; i++) if (!strcmp(r, known[i])) return i + 1;
    return 99;
}

static void ls__fix_after_replace(ls_replace_status st) {
    g.diag_replace = (int)st + 1;
    switch (st) {
    case LS_REPLACE_OK: break;
    case LS_REPLACE_UNVERIFIED: ls__show_result("Not verified - check the text", false); return;
    case LS_REPLACE_TARGET_CHANGED: ls__show_result("Text changed - nothing done", false); return;
    default: ls__show_result("Could not correct here", false); return;
    }
    /* switch the focused app to the target layout, verified like a click */
    int idx = ls_kb_index_of(&g.layouts, g.fix.target_hkl);
    ls_kb_target t = ls_kb_query();
    if (idx < 0) { ls__fix_result_layout(false); return; }
    if (t.valid && t.hkl == g.fix.target_hkl) { ls__fix_result_layout(true); return; }
    g.fix_switching = true;
    ls__request_switch(idx);
    if (!g.pending.active) { g.fix_switching = false; ls__fix_result_layout(false); }
}

/* What the Applications page reports for the application the user came from:
 * the capability of its focused editor, never any text. */
static void ls__remember_editor(const ls_editor *e) {
    if (!e->pid || e->pid == g.pid) return;
    g.seen_pid = e->pid;
    g.seen_tier = e->tier;
    g.seen_password = e->password;
    g.seen_restricted = e->restricted;
    g.seen_code = e->code_context;
    g.seen_type = e->type_name;
}

static ls_app_support ls__support_of(ls_tier tier, bool password, bool restricted) {
    if (password) return LS_APP_PROTECTED;
    if (restricted) return LS_APP_RESTRICTED;
    switch (tier) {
    case LS_TIER_A: return LS_APP_SUPPORTED;
    case LS_TIER_B: return LS_APP_SUGGEST;
    case LS_TIER_C: return LS_APP_MANUAL;
    default: return LS_APP_UNSUPPORTED;
    }
}

static void ls__fix_start(ls_lang target) {
    if (!g.poll_on) ls__refresh_layouts();      /* Hidden: the layout list is not polled */
    ls_kb_target t = ls_kb_query();
    if (!t.valid || t.process == g.pid) { ls__show_result("No text field", false); return; }
    ls__clear_notice();
    ls_fix_manual(&g.fix, target, &g.layouts, t.hkl);
    {
        ls_uia_stats us;
        ls_uia_get_stats(&us);
        g.diag_probe = g.fix.ed.kind == LS_EDITOR_WIN32_EDIT ? -2 : us.probe_exit;
    }
    ls__remember_editor(&g.fix.ed);
    g.diag_manual = (int)g.fix.state * 100 + ls__reason_code(g.fix.reason);
    g.fix.previous_hkl = t.hkl;
    if (g.fix.state == LS_FIX_READY) ls__fix_after_replace(ls_fix_apply(&g.fix));
    else if (g.fix.state == LS_FIX_PREVIEW) ls__show_suggestion();
    else ls__show_result(g.fix.reason ? g.fix.reason : "Nothing to correct", false);
}

static void ls__fix_from_segment(int index) {
    if (index < 0 || index >= g.layouts.count) return;
    ls_lang target = ls_fix_layout_lang(&g.layouts.items[index]);
    if (target == LS_LANG_NONE) { ls__show_result("Correction: English and Persian only", false); return; }
    ls__fix_start(target);
}

static void ls__fix_apply_pending(void) {
    if (g.notice.kind != LS_NOTICE_SUGGESTION || g.fix.state != LS_FIX_PREVIEW) return;
    ls_kb_target t = ls_kb_query();
    g.fix.previous_hkl = t.valid ? t.hkl : NULL;
    ls__fix_after_replace(ls_fix_apply(&g.fix));
}

static void ls__fix_dismiss(void) {
    if (g.fix.smart && g.fix.fingerprint) {
        g.dismissed[g.dismissed_next] = g.fix.fingerprint;     /* not shown again for the same text */
        g.dismissed_next = (g.dismissed_next + 1) % 8;
    }
    SecureZeroMemory(&g.fix, sizeof g.fix);
    ls__clear_notice();
}

static void ls__undo(void) {
    HKL back = NULL;
    const char *reason = "";
    bool ok = ls_fix_undo(&back, &reason);
    g.diag_undo = ls__reason_code(reason);
    if (ok && back) {
        int idx = ls_kb_index_of(&g.layouts, back);
        if (idx >= 0) ls__request_switch(idx);
    }
    ls__show_feedback(reason, ok, ok ? LS_FEEDBACK_UNDO : LS_FEEDBACK_WARNING);
}

static bool ls__dismissed(uint32_t fp) {
    for (int i = 0; i < 8; i++) if (fp && g.dismissed[i] == fp) return true;
    return false;
}

/* Smart: after a typing pause, look at the text before the caret. */
static void ls__smart_tick(void) {
    KillTimer(g.tray, LS_TIMER_SMART);
    if (g.prefs.smart == LS_SMART_OFF || !g.pres.smart || (ls_settings_window_is_open(&g.win) && GetForegroundWindow() == g.win.hwnd)) return;
    if (g.notice.kind == LS_NOTICE_SUGGESTION && !g.fix.smart) return;   /* a manual preview waits for the user */
    ls_kb_target t = ls_kb_query();
    if (!t.valid || t.process == g.pid) return;
    /* Suggestions only has no window and polls no layouts: the target layout
     * of a suggestion still has to come from the current list */
    if (!g.poll_on) ls__refresh_layouts();
    static ls_fix f;
    ls_fix_smart(&f, &g.prefs, &g.layouts, t.hkl);
    ls__remember_editor(&f.ed);
    if (f.state == LS_FIX_PREVIEW && !ls__dismissed(f.fingerprint)) {
        bool update = g.notice.kind == LS_NOTICE_SUGGESTION;   /* one suggestion, updated in place */
        g.fix = f;
        g.fix.previous_hkl = t.hkl;
        (void)update;
        ls__show_suggestion();
    } else if (g.notice.kind == LS_NOTICE_SUGGESTION && g.fix.smart) {
        SecureZeroMemory(&g.fix, sizeof g.fix);                 /* stale: the text moved on */
        ls__clear_notice();
    }
    SecureZeroMemory(&f, sizeof f);
}

/* IAccessible2 text events (IA2EventID): Chromium and Gecko report edits in
 * web editors with these, from their accessibility window. */
#define LS_IA2_EVENT_FIRST 0x0118    /* IA2_EVENT_TEXT_ATTRIBUTE_CHANGED */
#define LS_IA2_EVENT_LAST  0x011F    /* IA2_EVENT_TEXT_SELECTION_CHANGED */

static void CALLBACK ls__on_text_event(HWINEVENTHOOK hook, DWORD event, HWND hwnd, LONG obj, LONG child, DWORD thread, DWORD time) {
    (void)hook; (void)child; (void)thread; (void)time;
    HWND fg = GetForegroundWindow();
    if (event == EVENT_OBJECT_FOCUS) {
        if (g.notice.kind != LS_NOTICE_SUGGESTION || !g.fix.smart) return;
        if (g.fix.ed.kind == LS_EDITOR_UIA) {
            /* focus moved inside a browser or another accessible app: the next
             * look decides (a suggestion is only ever applied to its own element) */
            if (fg == g.fix.ed.top) SetTimer(g.tray, LS_TIMER_SMART, 120, NULL);
            else ls__fix_dismiss();
        } else if (hwnd != g.fix.ed.focus) {
            ls__fix_dismiss();
        }
        return;
    }
    bool text = event == EVENT_OBJECT_VALUECHANGE || (event == EVENT_OBJECT_LOCATIONCHANGE && obj == OBJID_CARET) ||
                event == EVENT_OBJECT_TEXTSELECTIONCHANGED || (event >= LS_IA2_EVENT_FIRST && event <= LS_IA2_EVENT_LAST);
    if (!text || !fg || !hwnd) return;
    /* only the focused control of the foreground window, or (accessible
     * editors such as browsers) a window inside the foreground window */
    GUITHREADINFO gi;
    memset(&gi, 0, sizeof gi);
    gi.cbSize = sizeof gi;
    if (!GetGUIThreadInfo(GetWindowThreadProcessId(fg, NULL), &gi)) return;
    if (gi.hwndFocus != hwnd && GetAncestor(hwnd, GA_ROOT) != fg) return;
    SetTimer(g.tray, LS_TIMER_SMART, (UINT)g.settings.suggest_delay_ms, NULL);   /* debounce: restart the pause */
}

/* Observation exists only while smart correction is on. */
static void ls__smart_apply_mode(void) {
    bool on = g.prefs.smart != LS_SMART_OFF;
    if (on && !g.text_hook) {
        g.text_hook = SetWinEventHook(EVENT_OBJECT_LOCATIONCHANGE, EVENT_OBJECT_VALUECHANGE, NULL, ls__on_text_event, 0, 0,
                                      WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
        g.focus_hook = SetWinEventHook(EVENT_OBJECT_FOCUS, EVENT_OBJECT_FOCUS, NULL, ls__on_text_event, 0, 0,
                                       WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
        g.text2_hook = SetWinEventHook(EVENT_OBJECT_TEXTSELECTIONCHANGED, EVENT_OBJECT_TEXTSELECTIONCHANGED, NULL, ls__on_text_event, 0, 0,
                                       WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
        g.ia2_hook = SetWinEventHook(LS_IA2_EVENT_FIRST, LS_IA2_EVENT_LAST, NULL, ls__on_text_event, 0, 0,
                                     WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
        SetTimer(g.tray, LS_TIMER_UIA_WARM, LS_UIA_WARM_MS, NULL);
    } else if (!on && g.text_hook) {
        UnhookWinEvent(g.text_hook);
        if (g.focus_hook) UnhookWinEvent(g.focus_hook);
        if (g.text2_hook) UnhookWinEvent(g.text2_hook);
        if (g.ia2_hook) UnhookWinEvent(g.ia2_hook);
        g.text_hook = g.focus_hook = g.text2_hook = g.ia2_hook = NULL;
        KillTimer(g.tray, LS_TIMER_UIA_WARM);
        KillTimer(g.tray, LS_TIMER_SMART);
        if (g.fix.smart) ls__fix_dismiss();
    }
}

/* ---- visibility ---- */

/* Shows or hides the overlay window itself. Hidden, it has no region, takes
 * no input and no pointer is polled. */
static void ls__set_visible(bool visible) {
    if (visible == g.want_visible && visible == g.ov.visible) return;
    g.want_visible = visible;
    if (visible) {
        ls__update_monitor(GetForegroundWindow());
        g.last_frame.QuadPart = 0;
        ls__sync(false);
        ls__render();
    } else {
        KillTimer(g.tray, LS_TIMER_ANIM);
        g.anim_timer = false;
        ls_island_init(&g.island);
        g.last_state = LS_ISLAND_HIDDEN;
        ls_overlay_set_click_through(&g.ov, true);
        g.interactive = false;
        ls_overlay_show(&g.ov, false);
    }
}

static bool ls__smart_active(void);

/* Everything that follows from the visibility mode and the moment: the
 * overlay window, layout polling, pointer polling, fullscreen checks and smart
 * observation. The saved mode is only read here, never changed. */
static void ls__apply_presence(void) {
    ls_presence_input in;
    memset(&in, 0, sizeof in);
    in.mode = (ls_visibility)g.settings.island_visibility;
    in.fullscreen = g.fs.active;
    in.notice = g.notice.kind != LS_NOTICE_NONE;
    in.reveal = g.reveal;
    in.flash = g.flash;
    bool smart_before = g.pres.smart;
    g.pres = ls_presence_decide(&in);

    /* the active layout is read while anything can show it */
    bool poll = g.pres.window || (g.pres.layout_feedback && g.settings.island_visibility == LS_VIS_SUGGESTIONS &&
                                  g.settings.lang_feedback && g.settings.lang_feedback_hidden);
    if (poll && !g.poll_on) {
        ls__refresh_layouts();
        g.langfb.known = false;                  /* a fresh start: nothing missed is replayed */
        SetTimer(g.tray, LS_TIMER_POLL, LS_POLL_MS, NULL);
    } else if (!poll && g.poll_on) {
        KillTimer(g.tray, LS_TIMER_POLL);
    }
    g.poll_on = poll;
    /* the pointer is polled only where hover can activate the island */
    bool pointer = g.pres.window && g.pres.hover;
    if (pointer && !g.pointer_on) { g.pointer_ms = LS_POINTER_FAR_MS; SetTimer(g.tray, LS_TIMER_POINTER, g.pointer_ms, NULL); }
    else if (!pointer && g.pointer_on) { KillTimer(g.tray, LS_TIMER_POINTER); g.pointer_ms = 0; }
    g.pointer_on = pointer;
    /* fullscreen is watched while it could hide something */
    bool fs = g.settings.hide_fullscreen && g.settings.island_visibility != LS_VIS_HIDDEN;
    if (fs && !g.fs_timer) SetTimer(g.tray, LS_TIMER_FULLSCREEN, LS_FULLSCREEN_MS, NULL);
    else if (!fs && g.fs_timer) KillTimer(g.tray, LS_TIMER_FULLSCREEN);
    g.fs_timer = fs;
    if (smart_before != g.pres.smart) {
        ls_prefs_from_settings(&g.settings, ls__smart_active(), &g.prefs);
        ls__smart_apply_mode();
    }

    if (g.pres.window) {
        if (!g.want_visible || !g.ov.visible) ls__set_visible(true);
        else ls__render();
    } else if (g.want_visible) {
        /* Hidden and fullscreen go at once; a finished surface shrinks away first */
        if (g.fs.active || g.settings.island_visibility == LS_VIS_HIDDEN || !g.ov.visible) ls__set_visible(false);
        else ls__render();
    }
}

/* Fullscreen awareness: enter hides and suspends, exit restores the mode;
 * stale surfaces are dropped and nothing accumulated is replayed. */
static void ls__fullscreen_check(void) {
    bool detected = g.settings.hide_fullscreen && g.settings.island_visibility != LS_VIS_HIDDEN && ls_fullscreen_foreground(g.pid);
    ls_fs_change c = ls_fullscreen_update(&g.fs, g.settings.hide_fullscreen && g.settings.island_visibility != LS_VIS_HIDDEN, detected);
    if (c == LS_FS_SAME) return;
    if (g.notice.kind == LS_NOTICE_SUGGESTION) ls__fix_dismiss();
    else ls__clear_notice();
    KillTimer(g.tray, LS_TIMER_LANGFB);
    g.flash = g.emphasis = false;
    g.reveal = g.reveal_armed = false;
    g.langfb.known = false;
    ls__apply_presence();
}

/* The island's colors: the system appearance with the chosen theme. High
 * contrast always wins; animations follow Windows and the CSL switch. */
static ls_palette ls__palette_for(int theme) {
    ls_appearance a = g.appearance;
    if (theme == LS_THEME_LIGHT) a.dark = false;
    else if (theme == LS_THEME_DARK) a.dark = true;
    ls_palette p = ls_appearance_palette(&a);
    p.reduced_motion = g.appearance.reduced_motion || !g.settings.animations;
    return p;
}

static void ls__reload_appearance(void) {
    ls_appearance_read(&g.appearance);
    g.palette = ls__palette_for(g.settings.theme);
    ls__render();
    ls_settings_window_refresh(&g.win);
}

/* ---- settings ---- */

static bool ls__permanent(int a) { return a != LS_SC_ACCEPT && a != LS_SC_DISMISS; }

static void ls__hk_problem(int a, bool ok) {
    if (ok) { g.hk_problem[a][0] = 0; return; }
    char k[48];
    snprintf(g.hk_problem[a], sizeof g.hk_problem[a], "%s is in use by another application. Choose another shortcut.",
             ls_hotkey_format(g.settings.shortcuts[a], k, sizeof k));
}

static void ls__unregister_shortcuts(void) {
    for (int a = 0; a < LS_SC_COUNT; a++)
        if (ls__permanent(a) && g.hk_ok[a]) { UnregisterHotKey(g.tray, LS_HOTKEY_BASE + a); g.hk_ok[a] = false; }
}

/* Registers every permanent shortcut (MOD_NOREPEAT); an unavailable one is
 * reported on the Shortcuts page, never silently dropped. */
static void ls__register_shortcuts(void) {
    for (int a = 0; a < LS_SC_COUNT; a++) {
        if (!ls__permanent(a)) continue;
        if (g.hk_ok[a]) { UnregisterHotKey(g.tray, LS_HOTKEY_BASE + a); g.hk_ok[a] = false; }
        ls_hotkey k = g.settings.shortcuts[a];
        g.hk_ok[a] = k.vk && RegisterHotKey(g.tray, LS_HOTKEY_BASE + a, k.mods | MOD_NOREPEAT, k.vk) != 0;
        g.hk_reg[a] = k;
        ls__hk_problem(a, g.hk_ok[a]);
    }
}

/* Applies a new shortcut only once Windows accepted it; otherwise the previous
 * one stays registered and in the settings. */
static bool ls__set_shortcut(int a, ls_hotkey k, char *err, size_t cap) {
    if (a < 0 || a >= LS_SC_COUNT) return false;
    ls_shortcut_error e = ls_shortcut_check(&g.settings, (ls_shortcut_action)a, k);
    if (e != LS_SC_OK) { snprintf(err, cap, "%s", ls_shortcut_error_text(e)); return false; }
    if (ls_hotkey_equal(g.settings.shortcuts[a], k) && (!ls__permanent(a) || g.hk_ok[a])) return true;
    int id = LS_HOTKEY_BASE + a;
    if (ls__permanent(a)) {
        bool had = g.hk_ok[a];
        if (had) UnregisterHotKey(g.tray, id);
        if (!g.hotkeys_paused && !RegisterHotKey(g.tray, id, k.mods | MOD_NOREPEAT, k.vk)) {
            if (had) g.hk_ok[a] = RegisterHotKey(g.tray, id, g.hk_reg[a].mods | MOD_NOREPEAT, g.hk_reg[a].vk) != 0;
            char t[48];
            snprintf(err, cap, "%s is in use by another application.", ls_hotkey_format(k, t, sizeof t));
            return false;
        }
        g.hk_ok[a] = !g.hotkeys_paused;
        g.hk_reg[a] = k;
        if (g.hotkeys_paused) UnregisterHotKey(g.tray, id);
    } else {
        /* registered only while a suggestion is shown: check that Windows would accept it now */
        bool active = a == LS_SC_ACCEPT ? g.hotkey_accept : g.hotkey_dismiss;
        if (!active) {
            if (!RegisterHotKey(g.tray, id, k.mods | MOD_NOREPEAT, k.vk)) {
                char t[48];
                snprintf(err, cap, "%s is in use by another application.", ls_hotkey_format(k, t, sizeof t));
                return false;
            }
            UnregisterHotKey(g.tray, id);
        }
    }
    g.settings.shortcuts[a] = k;
    g.hk_problem[a][0] = 0;
    return true;
}

static void ls__pause_shortcuts(bool pause) {
    if (pause == g.hotkeys_paused) return;
    g.hotkeys_paused = pause;
    if (pause) { ls__unregister_shortcuts(); ls__suggest_keys(false); }
    else { ls__register_shortcuts(); if (g.notice.kind == LS_NOTICE_SUGGESTION) ls__suggest_keys(true); }
}

static bool ls__smart_active(void) {
    /* independent of visibility, except that Hidden and fullscreen suspend observation */
    return g.settings.smart_mode != 0 && g.pres.smart && !ls_quiet_active(&g.settings, (int64_t)time(NULL));
}

/* Everything that follows from the settings, applied at once; save=true
 * schedules a debounced save. */
static void ls__settings_changed(bool save) {
    g.interaction.method = (ls_activation)g.settings.activation;
    g.interaction.hover_delay = (float)g.settings.hover_delay_ms / 1000.0f;
    g.interaction.collapse_delay = (float)g.settings.collapse_delay_ms / 1000.0f;
    g.interaction.click_through = g.settings.click_through;
    g.interaction.drag_protection = g.settings.drag_protection;
    g.palette = ls__palette_for(g.settings.theme);
    ls_fix_set_trailing_space(g.settings.trailing_space);
    if (g.settings.island_visibility == LS_VIS_HIDDEN && g.notice.kind == LS_NOTICE_SUGGESTION) ls__fix_dismiss();   /* nothing invisible is suggested */
    if (!g.settings.lang_feedback && (g.flash || g.emphasis)) { KillTimer(g.tray, LS_TIMER_LANGFB); g.flash = g.emphasis = false; }
    ls__fullscreen_check();                 /* the preference may have ended (or allowed) suppression */
    ls__apply_presence();
    ls_prefs_from_settings(&g.settings, ls__smart_active(), &g.prefs);
    ls__smart_apply_mode();
    if (g.settings.quiet == LS_QUIET_UNTIL) SetTimer(g.tray, LS_TIMER_QUIET, LS_QUIET_CHECK_MS, NULL);
    else KillTimer(g.tray, LS_TIMER_QUIET);
    if (save) SetTimer(g.tray, LS_TIMER_SAVE, LS_SAVE_MS, NULL);
}

/* Tray and shortcut: Hidden <-> the preferred visible mode, or a mode chosen in the tray menu. */
static void ls__set_visibility_mode(int mode, bool toggle) {
    if (toggle) ls_settings_toggle_visibility(&g.settings);
    else ls_settings_set_visibility(&g.settings, mode);
    ls__settings_changed(true);
    ls_settings_window_refresh(&g.win);
}

static void ls__platform_text(void) {
    typedef LONG(WINAPI * rtl_fn)(OSVERSIONINFOEXW *);
    OSVERSIONINFOEXW v;
    memset(&v, 0, sizeof v);
    v.dwOSVersionInfoSize = sizeof v;
    HMODULE nt = GetModuleHandleW(L"ntdll.dll");
    rtl_fn rtl = nt ? (rtl_fn)(void *)GetProcAddress(nt, "RtlGetVersion") : NULL;
    if (rtl && rtl(&v) == 0)
        snprintf(g.platform, sizeof g.platform, "Windows %s (build %lu), x64",
                 v.wProductType != VER_NT_WORKSTATION ? "Server" : v.dwBuildNumber >= 22000 ? "11" : "10", v.dwBuildNumber);
    else
        snprintf(g.platform, sizeof g.platform, "Windows, x64");
}

static void ls__settings_info(ls_settings_info *info, void *user) {
    (void)user;
    static const char *labels[LS_MAX_LAYOUTS];
    memcpy(info->fonts, g.fonts, sizeof g.fonts);
    info->cap_ratio = g.cap_ratio;
    info->palette = ls__palette_for(g.settings.theme);
    info->dark = g.settings.theme == LS_THEME_DARK || (g.settings.theme == LS_THEME_SYSTEM && g.appearance.dark);
    if (g.appearance.high_contrast) info->dark = !(ls_luminance(info->palette.surface) > 0.5f);
    info->system_reduced_motion = g.appearance.reduced_motion;
    info->startup_enabled = ls_startup_enabled();
    info->startup_error = g.startup_error[0] ? g.startup_error : NULL;
    info->label_count = g.layouts.count;
    for (int i = 0; i < g.layouts.count && i < LS_MAX_LAYOUTS; i++) labels[i] = g.layouts.items[i].label;
    memcpy((void *)info->labels, labels, sizeof labels);
    info->active = g.active;
    info->auto_allowed = g_auto_gate;
    info->foreground_app = g.fg_exe[0] ? g.fg_exe : NULL;
    info->foreground_support = g.fg_support;
    info->foreground_editor = g.fg_editor;
    for (int a = 0; a < LS_SC_COUNT; a++) info->shortcut_problem[a] = g.hk_problem[a][0] ? g.hk_problem[a] : NULL;
    if (g.settings.quiet == LS_QUIET_UNTIL) {
        time_t t = (time_t)g.settings.quiet_until;
        struct tm lt;
        if (localtime_s(&lt, &t) == 0) strftime(g.quiet_text, sizeof g.quiet_text, "%H:%M", &lt);
        else snprintf(g.quiet_text, sizeof g.quiet_text, "later");
        info->quiet_until_text = g.quiet_text;
    }
    info->version = LS_VERSION;
    info->commit = LS_COMMIT;
    info->platform = g.platform;
}

static void ls__settings_result(const ls_settings_result *r, void *user) {
    (void)user;
    ls__pause_shortcuts(r->recording && ls_settings_window_is_open(&g.win));
    bool changed = r->changed;
    if (r->startup_request) {
        g.startup_error[0] = 0;
        if (!ls_startup_set(r->startup_value) || ls_startup_enabled() != r->startup_value)
            snprintf(g.startup_error, sizeof g.startup_error, "Windows did not accept the change. Start with Windows is %s.",
                     ls_startup_enabled() ? "on" : "off");
    }
    if (r->shortcut_action >= 0) {
        char err[96] = "";
        if (ls__set_shortcut(r->shortcut_action, r->shortcut_value, err, sizeof err)) changed = true;
        else snprintf(g.win.st.shortcut_error[r->shortcut_action], sizeof g.win.st.shortcut_error[0], "%s", err);
    }
    if (r->shortcuts_reset_all) {
        ls__unregister_shortcuts();
        for (int a = 0; a < LS_SC_COUNT; a++) { g.settings.shortcuts[a] = ls_settings_default_shortcut((ls_shortcut_action)a); g.win.st.shortcut_error[a][0] = 0; }
        if (!g.hotkeys_paused) ls__register_shortcuts();
        changed = true;
    }
    if (r->quiet_request >= 0) {
        int64_t now = (int64_t)time(NULL);
        g.settings.quiet = r->quiet_request == 0 ? LS_QUIET_OFF : r->quiet_request == 3 ? LS_QUIET_MANUAL : LS_QUIET_UNTIL;
        g.settings.quiet_until = r->quiet_request == 1 ? now + 15 * 60 : r->quiet_request == 2 ? now + 60 * 60 : 0;
        changed = true;
    }
    if (r->reset) {
        ls__unregister_shortcuts();
        ls_settings_defaults(&g.settings);
        ls_settings_validate(&g.settings, g_auto_gate);
        g.startup_error[0] = 0;
        if (ls_startup_enabled()) ls_startup_set(false);
        if (!g.hotkeys_paused) ls__register_shortcuts();
        for (int a = 0; a < LS_SC_COUNT; a++) g.win.st.shortcut_error[a][0] = 0;
        changed = true;
    }
    if (r->open_url) ShellExecuteW(NULL, L"open", L"" LS_REPOSITORY_URL, NULL, NULL, SW_SHOWNORMAL);
    if (changed) {
        ls_settings_validate(&g.settings, g_auto_gate);
        ls__settings_changed(true);
    }
}

/* The settings button and its shortcut. Settings is an ordinary window: it
 * takes focus because the user asked for it. */
static void ls__open_settings(void) {
    if (!ls_settings_window_is_open(&g.win)) {
        /* what the Applications page reports: the application the user came from */
        g.fg_exe[0] = 0;
        g.fg_support = LS_APP_UNKNOWN;
        g.fg_editor = NULL;
        wchar_t exe[64] = L"";
        if (!g.last_app_pid) {                       /* no switch seen yet: the application in front now */
            DWORD pid = 0;
            HWND fg = GetForegroundWindow();
            if (fg) GetWindowThreadProcessId(fg, &pid);
            if (pid && pid != g.pid) g.last_app_pid = pid;
        }
        if (g.last_app_pid) ls_process_exe(g.last_app_pid, exe, 64);
        if (exe[0]) WideCharToMultiByte(CP_UTF8, 0, exe, -1, g.fg_exe, (int)sizeof g.fg_exe, NULL, NULL);
        ls_editor e;
        if (ls_editor_probe(&e) && e.pid == g.last_app_pid) ls__remember_editor(&e);
        if (g.last_app_pid && g.seen_pid == g.last_app_pid) {
            g.fg_support = ls__support_of(g.seen_tier, g.seen_password, g.seen_restricted);
            g.fg_editor = g.seen_type;
        }
    }
    if (g.notice.kind == LS_NOTICE_SUGGESTION) ls__fix_dismiss();         /* nothing stale while settings is open */
    ls_settings_window_open(&g.win, g.inst, &g.settings, ls__settings_info, ls__settings_result, NULL);
}

/* ---- window procedures ---- */

static LRESULT CALLBACK ls__overlay_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_MOUSEACTIVATE:
        return MA_NOACTIVATE;                 /* clicks never activate the overlay */
    case WM_ACTIVATE:
        return 0;
    case WM_MOUSEMOVE: {
        if (!g.ov.tracking_mouse) {
            TRACKMOUSEEVENT tme = { sizeof tme, TME_LEAVE, hwnd, 0 };
            if (TrackMouseEvent(&tme)) g.ov.tracking_mouse = true;
        }
        float s = ls__scale();
        cui_input_mouse_move(g.ui, (float)(short)LOWORD(lp) / s, (float)(short)HIWORD(lp) / s);
        ls__render();
        return 0;
    }
    case WM_LBUTTONDOWN:
    case WM_LBUTTONUP:
    case WM_RBUTTONDOWN:
    case WM_RBUTTONUP: {
        float s = ls__scale();
        cui_input_mouse_move(g.ui, (float)(short)LOWORD(lp) / s, (float)(short)HIWORD(lp) / s);
        bool left = msg == WM_LBUTTONDOWN || msg == WM_LBUTTONUP;
        cui_input_mouse_button(g.ui, left ? CUI_MOUSE_LEFT : CUI_MOUSE_RIGHT, msg == WM_LBUTTONDOWN || msg == WM_RBUTTONDOWN);
        ls__render();
        return 0;
    }
    case WM_MOUSELEAVE:
        g.ov.tracking_mouse = false;
        cui_input_mouse_leave(g.ui);
        ls__render();
        return 0;
    case WM_DPICHANGED:
        return 0;                             /* sizes come from the monitor's DPI in ls__render */
    case WM_DISPLAYCHANGE:
        ls__update_monitor(GetForegroundWindow());
        ls__render();
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

static void ls__tray_command(int cmd) {
    switch (cmd) {
    case LS_CMD_TOGGLE: ls__set_visibility_mode(0, true); break;
    case LS_CMD_VIS_ALWAYS: case LS_CMD_VIS_SUGGESTIONS: case LS_CMD_VIS_HIDDEN:
        ls__set_visibility_mode(cmd - LS_CMD_VIS_ALWAYS, false);
        break;
    case LS_CMD_EXIT: DestroyWindow(g.tray); break;
    }
}

/* Lifecycle only: everything else lives in the settings window. */
static void ls__tray_menu(HWND hwnd) {
    ls_tray_state st;
    memset(&st, 0, sizeof st);
    st.overlay_visible = g.settings.island_visibility != LS_VIS_HIDDEN;
    st.visibility = g.settings.island_visibility;
    ls__tray_command(ls_tray_menu(hwnd, &st));
}

static LRESULT CALLBACK ls__tray_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == g.msg_taskbar_created && msg != 0) {
        ls_tray_add(hwnd, g.icon_small);      /* Explorer restarted */
        return 0;
    }
    switch (msg) {
    case LS_WM_TRAY:
        switch (LOWORD(lp)) {
        case NIN_SELECT:
        case NIN_KEYSELECT:
            ls__set_visibility_mode(0, true);
            break;
        case WM_CONTEXTMENU:
            ls__tray_menu(hwnd);
            break;
        }
        return 0;
    case LS_WM_SHOW:
        /* started again: bring a hidden island back in its preferred visible mode */
        if (g.settings.island_visibility == LS_VIS_HIDDEN) ls__set_visibility_mode(0, true);
        return 0;
    case LS_WM_SETTINGS:
        ls__open_settings();
        return 0;
    case LS_WM_SETTINGS_PAGE:
        ls_settings_window_show_page(&g.win, (int)wp);
        return 0;
    case LS_WM_DIAG: {
        /* outcome codes for the tests (no text): 0/1 the UI Automation adapter's last
         * failure point and detail, 2 the last replacement status + 1, 3 the last
         * undo reason, 4 the last manual correction state * 100 + reason, 5/6/7
         * provider calls, timeouts and the longest call (ms), 8 where the last manual
         * probe ended * 100000 + control type, 9 letter counts of the last manual
         * selection, 10 replacements whose caret was reported late, 11 the KLID of
         * the layout the indicator shows for the foreground app, 12 the text model of
         * the last probe (1 IAccessible2, 0 UI Automation) * 100 + where IAccessible2 stopped,
         * 13/14 the last replacement's failure points (previous * 1000 + last) and detail,
         * 15 probes repeated while a browser built its accessibility tree */
        ls_uia_stats us;
        ls_uia_get_stats(&us);
        switch (wp) {
        case 0: return us.last_fail;
        case 1: return us.last_extra;
        case 2: return g.diag_replace;
        case 3: return g.diag_undo;
        case 4: return g.diag_manual;
        case 5: return us.calls;
        case 6: return us.timeouts;
        case 7: return (LRESULT)us.max_ms;
        case 8: return g.diag_probe;
        case 9: return ls_fix_selection_diag();
        case 10: return us.caret_late;
        case 11: return (g.active >= 0 && g.active < g.layouts.count) ? (LRESULT)ls_kb_klid(g.layouts.items[g.active].hkl) : 0;
        case 12: return us.ia2_probe;
        case 13: return us.replace_fail;
        case 14: return us.replace_extra;
        case 15: return us.probe_retries;
        default: return -1;
        }
    }
    case WM_TIMER:
        if (wp == LS_TIMER_POLL) {
            if (++g.poll_count % LS_LIST_EVERY == 0 && ls__refresh_layouts()) ls__render();
            ls__sync(false);
        } else if (wp == LS_TIMER_ANIM) {
            ls__render();
        } else if (wp == LS_TIMER_VERIFY) {
            ls__verify_tick();
        } else if (wp == LS_TIMER_SMART) {
            ls__smart_tick();
        } else if (wp == LS_TIMER_NOTICE) {
            ls__clear_notice();
            ls__apply_presence();
        } else if (wp == LS_TIMER_SAVE) {
            KillTimer(hwnd, LS_TIMER_SAVE);
            ls_store_save(&g.settings);
        } else if (wp == LS_TIMER_QUIET) {
            if (ls_quiet_expire(&g.settings, (int64_t)time(NULL))) { KillTimer(hwnd, LS_TIMER_QUIET); ls__settings_changed(true); }
        } else if (wp == LS_TIMER_POINTER) {
            ls__pointer_tick();
        } else if (wp == LS_TIMER_SETTLE) {
            KillTimer(hwnd, LS_TIMER_SETTLE);
            ls_fix_settle_caret(&g.fix);
        } else if (wp == LS_TIMER_LANGFB) {
            ls__language_feedback_end();
        } else if (wp == LS_TIMER_FULLSCREEN) {
            ls__fullscreen_check();
        } else if (wp == LS_TIMER_UIA_WARM) {
            KillTimer(hwnd, LS_TIMER_UIA_WARM);
            /* Smart Suggestions on, another application in front: ask its focused
             * element once (Chromium builds its accessibility tree for a client) */
            HWND fg = GetForegroundWindow();
            DWORD pid = 0;
            if (fg) GetWindowThreadProcessId(fg, &pid);
            if (g.text_hook && pid && pid != g.pid && !g.fs.active) ls_uia_warm();
        } else if (wp == LS_TIMER_EXPIRE) {
            if (g.notice.kind == LS_NOTICE_SUGGESTION) ls__fix_dismiss();
            KillTimer(hwnd, LS_TIMER_EXPIRE);
        }
        return 0;
    case WM_HOTKEY:
        switch ((int)wp - LS_HOTKEY_BASE) {
        case LS_SC_MANUAL: ls__fix_start(LS_LANG_NONE); break;
        case LS_SC_UNDO: ls__undo(); break;
        case LS_SC_OPEN_ISLAND:
            /* a temporary reveal in any mode; the configured mode returns when the island closes */
            if (!g.pres.indicator || g.flash) {
                if (g.flash) { KillTimer(g.tray, LS_TIMER_LANGFB); g.flash = g.emphasis = false; }
                g.reveal = true;
                g.reveal_armed = false;
                ls__apply_presence();
            }
            g.open_request = true;
            ls__render();
            break;
        case LS_SC_ACCEPT: if (g.notice.kind == LS_NOTICE_SUGGESTION) ls__fix_apply_pending(); break;
        case LS_SC_DISMISS: if (g.notice.kind == LS_NOTICE_SUGGESTION) ls__fix_dismiss(); break;
        case LS_SC_SETTINGS: ls__open_settings(); break;
        case LS_SC_VISIBILITY: ls__set_visibility_mode(0, true); break;
        default: break;
        }
        return 0;
    case WM_WTSSESSION_CHANGE:
        if (wp == WTS_SESSION_LOCK) { ls_fix_forget_undo(); if (g.fix.smart) ls__fix_dismiss(); }
        return 0;
    case WM_SETTINGCHANGE:
    case WM_DWMCOLORIZATIONCOLORCHANGED:
    case WM_THEMECHANGED:
    case WM_SYSCOLORCHANGE:
        ls__reload_appearance();
        if (msg == WM_SETTINGCHANGE && wp == SPI_SETWORKAREA) { ls__update_monitor(GetForegroundWindow()); ls__render(); }
        return 0;
    case WM_DISPLAYCHANGE:
        ls__update_monitor(GetForegroundWindow());
        ls__render();
        return 0;
    case WM_POWERBROADCAST:
        if (wp == PBT_APMRESUMEAUTOMATIC || wp == PBT_APMRESUMESUSPEND) {
            ls__refresh_layouts();
            ls__update_monitor(GetForegroundWindow());
            ls__reload_appearance();
            ls__sync(false);
            ls_overlay_raise(&g.ov);
        }
        return TRUE;
    case WM_ENDSESSION:
        if (wp) ls_tray_remove(hwnd);
        return 0;
    case WM_DESTROY:
        ls_tray_remove(hwnd);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

static void CALLBACK ls__on_foreground(HWINEVENTHOOK hook, DWORD event, HWND hwnd, LONG obj, LONG child,
                                       DWORD thread, DWORD time) {
    (void)hook; (void)event; (void)hwnd; (void)obj; (void)child; (void)thread; (void)time;
    if (g.fs_timer) ls__fullscreen_check();   /* a fullscreen application came forward or left */
    if (g.text_hook) SetTimer(g.tray, LS_TIMER_UIA_WARM, LS_UIA_WARM_MS, NULL);   /* Smart Suggestions: see the new editor */
    if (!g.want_visible) return;
    DWORD pid = 0;
    HWND fg = GetForegroundWindow();
    if (fg) GetWindowThreadProcessId(fg, &pid);
    if (pid && pid != g.pid) {
        if (g.last_app_pid && pid != g.last_app_pid && g.fix.smart && g.notice.kind == LS_NOTICE_SUGGESTION) ls__fix_dismiss();
        g.last_app_pid = pid;
    }
    ls__sync(true);
    ls_overlay_raise(&g.ov);
}

/* ---- startup ---- */

/* Embedded fonts (RCDATA): Vazirmatn by role and the Hugeicons subset. The
 * data lives in the executable's image, so CUI keeps no copy. */

static bool ls__load_fonts(void) {
    for (int i = 0; i < LS_TYPE_COUNT; i++) {
        DWORD n = 0;
        const void *d = ls_resource_data(LS_RES_FONT_FIRST + i, &n);
        if (!d || !n) return false;
        g.fonts[i] = cui_font_load_memory(g.ui, d, n, false);
        if (g.fonts[i] < 0) return false;
        if (i == LS_TYPE_LABEL) g.cap_ratio = ls_font_cap_ratio(d, n);
    }
    DWORD n = 0;
    const void *d = ls_resource_data(LS_RES_ICONS, &n);
    cui_font icons = d ? cui_font_load_memory(g.ui, d, n, false) : -1;
    if (icons < 0) return false;
    g.font = g.fonts[LS_TYPE_LABEL];
    cui_font_set_role(g.ui, CUI_FONT_BODY, g.fonts[LS_TYPE_BODY]);
    cui_font_set_role(g.ui, CUI_FONT_MEDIUM, g.fonts[LS_TYPE_CONTROL]);
    cui_font_set_role(g.ui, CUI_FONT_DISPLAY, g.fonts[LS_TYPE_HEADING]);
    cui_font_set_role(g.ui, CUI_FONT_ICONS, icons);
    return true;
}

int WINAPI wWinMain(_In_ HINSTANCE inst, _In_opt_ HINSTANCE prev, _In_ PWSTR cmd, _In_ int show) {
    (void)prev; (void)cmd; (void)show;

    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);   /* also in the manifest */

    HANDLE mutex = CreateMutexW(NULL, TRUE, LS_MUTEX_NAME);
    if (mutex && GetLastError() == ERROR_ALREADY_EXISTS) {
        HWND other = FindWindowW(LS_TRAY_CLASS, NULL);
        if (other) PostMessageW(other, LS_WM_SHOW, 0, 0);
        CloseHandle(mutex);
        return 0;
    }

    memset(&g, 0, sizeof g);
    g.inst = inst;
    g.pid = GetCurrentProcessId();
    g.active = -1;
    ls_island_init(&g.island);
    QueryPerformanceFrequency(&g.qpf);

    INITCOMMONCONTROLSEX icc = { sizeof icc, ICC_WIN95_CLASSES };
    InitCommonControlsEx(&icc);

    g.sw = cui_sw_create();
    cui_sw_set_threads(g.sw, 1);             /* the capsule is tiny: no worker threads */
    g.ui = cui_create(&(cui_ctx_desc){ .renderer = cui_sw_iface(g.sw), .no_default_fonts = true });
    if (!g.sw || !g.ui || !ls__load_fonts()) {
        MessageBoxW(NULL, L"CSL could not load its embedded fonts.", L"CSL", MB_ICONERROR);
        return 1;
    }
    ls_interaction_defaults(&g.interaction);

    ls_appearance_init();
    ls_appearance_read(&g.appearance);
    WNDCLASSEXW wc;
    memset(&wc, 0, sizeof wc);
    wc.cbSize = sizeof wc;
    wc.lpfnWndProc = ls__tray_proc;
    wc.hInstance = inst;
    wc.lpszClassName = LS_TRAY_CLASS;
    RegisterClassExW(&wc);
    g.tray = CreateWindowExW(WS_EX_TOOLWINDOW, LS_TRAY_CLASS, L"LangSwitch", WS_POPUP, 0, 0, 0, 0, NULL, NULL, inst, NULL);
    if (!g.tray || !ls_overlay_create(&g.ov, inst, ls__overlay_proc, NULL)) {
        MessageBoxW(NULL, L"LangSwitch could not create its window.", L"LangSwitch", MB_ICONERROR);
        return 1;
    }

    g.msg_taskbar_created = RegisterWindowMessageW(L"TaskbarCreated");
    LoadIconMetric(inst, MAKEINTRESOURCEW(1), LIM_SMALL, &g.icon_small);
    ls_tray_add(g.tray, g.icon_small);

    g.fg_hook = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, NULL, ls__on_foreground, 0, 0,
                                WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);

    bool migrated = false;
    ls_store_origin origin = ls_store_load(&g.settings, g_auto_gate, &migrated);
    /* first run, migration (registry or an older settings.ini) or a repaired file */
    if (origin != LS_STORE_LOADED || migrated) ls_store_save(&g.settings);
    ls__platform_text();
    ls__register_shortcuts();
    WTSRegisterSessionNotification(g.tray, NOTIFY_FOR_THIS_SESSION);
    ls__settings_changed(false);

    MSG m;
    while (GetMessageW(&m, NULL, 0, 0) > 0) {
        TranslateMessage(&m);
        DispatchMessageW(&m);
    }

    /* Cleanup: every handle, timer, hook and graphics resource. */
    if (g.fg_hook) UnhookWinEvent(g.fg_hook);
    if (g.text_hook) UnhookWinEvent(g.text_hook);
    if (g.focus_hook) UnhookWinEvent(g.focus_hook);
    if (g.text2_hook) UnhookWinEvent(g.text2_hook);
    if (g.ia2_hook) UnhookWinEvent(g.ia2_hook);
    KillTimer(g.tray, LS_TIMER_UIA_WARM);
    ls_settings_window_close(&g.win);
    KillTimer(g.tray, LS_TIMER_SAVE);
    KillTimer(g.tray, LS_TIMER_QUIET);
    ls_store_save(&g.settings);
    ls__unregister_shortcuts();
    ls__suggest_keys(false);
    WTSUnRegisterSessionNotification(g.tray);
    KillTimer(g.tray, LS_TIMER_POINTER);
    KillTimer(g.tray, LS_TIMER_SMART);
    KillTimer(g.tray, LS_TIMER_NOTICE);
    KillTimer(g.tray, LS_TIMER_EXPIRE);
    ls_fix_forget_undo();
    SecureZeroMemory(&g.fix, sizeof g.fix);
    KillTimer(g.tray, LS_TIMER_POLL);
    KillTimer(g.tray, LS_TIMER_ANIM);
    KillTimer(g.tray, LS_TIMER_VERIFY);
    KillTimer(g.tray, LS_TIMER_LANGFB);
    KillTimer(g.tray, LS_TIMER_FULLSCREEN);
    ls_uia_shutdown();
    ls_overlay_destroy(&g.ov);
    if (g.icon_small) DestroyIcon(g.icon_small);
    cui_destroy(g.ui);
    cui_sw_destroy(g.sw);
    ls_appearance_shutdown();
    if (mutex) { ReleaseMutex(mutex); CloseHandle(mutex); }
    return (int)m.wParam;
}
