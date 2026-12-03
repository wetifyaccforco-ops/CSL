/*
 * CSL settings window content (see include/ls_settings_ui.h).
 *
 * English, left to right, Vazirmatn and Hugeicons, the Windows accent. A left
 * sidebar with the seven pages; each page is a title, one line of
 * description and grouped rows (label and description on the left, the
 * control on the right). Every change edits the in-memory settings at once;
 * the host applies and saves them.
 */
#include "ls_settings_ui.h"

#include <stdio.h>
#include <string.h>

static const char *LS_PAGE_NAMES[LS_PAGE_COUNT] = { "General", "Appearance", "Behavior", "Correction", "Shortcuts", "Applications", "About" };
static const char *LS_PAGE_DESC[LS_PAGE_COUNT] = {
    "Manage how CSL runs on your desktop.",
    "Personalize the look and size of your Dynamic Island.",
    "Control when and how the Dynamic Island responds.",
    "Manage English and Persian keyboard correction.",
    "Customize CSL's keyboard shortcuts.",
    "Manage application-specific correction preferences.",
    "Version, licenses and acknowledgments.",
};

const char *ls_settings_page_name(int page) { return (page >= 0 && page < LS_PAGE_COUNT) ? LS_PAGE_NAMES[page] : "?"; }

/* ---- key combinations ---- */

ls_hotkey ls_hotkey_from_combo(cui_key_combo c) {
    ls_hotkey k = { 0, 0 };
    cui_key key = c.key;
    if (key >= CUI_KEY_A && key <= CUI_KEY_Z) k.vk = 'A' + (unsigned)(key - CUI_KEY_A);
    else if (key >= CUI_KEY_0 && key <= CUI_KEY_9) k.vk = '0' + (unsigned)(key - CUI_KEY_0);
    else if (key >= CUI_KEY_F1 && key <= CUI_KEY_F12) k.vk = 0x70 + (unsigned)(key - CUI_KEY_F1);
    else switch (key) {
        case CUI_KEY_TAB: k.vk = 0x09; break;
        case CUI_KEY_ENTER: k.vk = 0x0D; break;
        case CUI_KEY_ESCAPE: k.vk = 0x1B; break;
        case CUI_KEY_BACKSPACE: k.vk = 0x08; break;
        case CUI_KEY_DELETE: k.vk = 0x2E; break;
        case CUI_KEY_SPACE: k.vk = 0x20; break;
        case CUI_KEY_LEFT: k.vk = 0x25; break;
        case CUI_KEY_UP: k.vk = 0x26; break;
        case CUI_KEY_RIGHT: k.vk = 0x27; break;
        case CUI_KEY_DOWN: k.vk = 0x28; break;
        case CUI_KEY_HOME: k.vk = 0x24; break;
        case CUI_KEY_END: k.vk = 0x23; break;
        case CUI_KEY_PAGE_UP: k.vk = 0x21; break;
        case CUI_KEY_PAGE_DOWN: k.vk = 0x22; break;
        case CUI_KEY_MINUS: k.vk = 0xBD; break;
        case CUI_KEY_EQUAL: k.vk = 0xBB; break;
        case CUI_KEY_COMMA: k.vk = 0xBC; break;
        case CUI_KEY_PERIOD: k.vk = 0xBE; break;
        case CUI_KEY_SLASH: k.vk = 0xBF; break;
        default: break;
    }
    if (k.vk == 0) return k;
    if (c.mods & CUI_MOD_CTRL) k.mods |= LS_MOD_CONTROL;
    if (c.mods & CUI_MOD_ALT) k.mods |= LS_MOD_ALT;
    if (c.mods & CUI_MOD_SHIFT) k.mods |= LS_MOD_SHIFT;
    if (c.mods & CUI_MOD_SUPER) k.mods |= LS_MOD_WIN;
    return k;
}

cui_key_combo ls_combo_from_hotkey(ls_hotkey k) {
    cui_key_combo c = { 0, CUI_KEY_NONE };
    unsigned v = k.vk;
    if (v >= 'A' && v <= 'Z') c.key = (cui_key)(CUI_KEY_A + (int)(v - 'A'));
    else if (v >= '0' && v <= '9') c.key = (cui_key)(CUI_KEY_0 + (int)(v - '0'));
    else if (v >= 0x70 && v <= 0x7B) c.key = (cui_key)(CUI_KEY_F1 + (int)(v - 0x70));
    else switch (v) {
        case 0x09: c.key = CUI_KEY_TAB; break;
        case 0x0D: c.key = CUI_KEY_ENTER; break;
        case 0x1B: c.key = CUI_KEY_ESCAPE; break;
        case 0x08: c.key = CUI_KEY_BACKSPACE; break;
        case 0x2E: c.key = CUI_KEY_DELETE; break;
        case 0x20: c.key = CUI_KEY_SPACE; break;
        case 0x25: c.key = CUI_KEY_LEFT; break;
        case 0x26: c.key = CUI_KEY_UP; break;
        case 0x27: c.key = CUI_KEY_RIGHT; break;
        case 0x28: c.key = CUI_KEY_DOWN; break;
        case 0x24: c.key = CUI_KEY_HOME; break;
        case 0x23: c.key = CUI_KEY_END; break;
        case 0x21: c.key = CUI_KEY_PAGE_UP; break;
        case 0x22: c.key = CUI_KEY_PAGE_DOWN; break;
        case 0xBD: c.key = CUI_KEY_MINUS; break;
        case 0xBB: c.key = CUI_KEY_EQUAL; break;
        case 0xBC: c.key = CUI_KEY_COMMA; break;
        case 0xBE: c.key = CUI_KEY_PERIOD; break;
        case 0xBF: c.key = CUI_KEY_SLASH; break;
        default: break;
    }
    if (c.key == CUI_KEY_NONE) return c;
    if (k.mods & LS_MOD_CONTROL) c.mods |= CUI_MOD_CTRL;
    if (k.mods & LS_MOD_ALT) c.mods |= CUI_MOD_ALT;
    if (k.mods & LS_MOD_SHIFT) c.mods |= CUI_MOD_SHIFT;
    if (k.mods & LS_MOD_WIN) c.mods |= CUI_MOD_SUPER;
    return c;
}

/* ---- theme ---- */

static cui_color ls__rgb(ls_rgb c, uint8_t a) { cui_color o = { c.r, c.g, c.b, a }; return o; }

void ls_settings_state_init(ls_settings_state *st) {
    memset(st, 0, sizeof *st);
    ls_island_init(&st->preview_idle);
    ls_island_init(&st->preview_open);
}

/* The Windows accent on CUI's accent tokens. Also applied inside each frame,
 * after CUI's own theme transition has written its colors for that frame. */
static void ls__accent_tokens(cui_ctx *ui, const ls_settings_info *info) {
    cui_theme *t = cui_theme_get(ui);
    /* the Windows accent drives selection, switches, sliders and focus */
    ls_rgb a = info->palette.accent;
    t->colors[CUI_TOKEN_ACCENT] = ls__rgb(a, 255);
    t->colors[CUI_TOKEN_ACCENT_STRONG] = ls__rgb(a, 255);
    t->colors[CUI_TOKEN_ACCENT_SUBTLE] = ls__rgb(a, 40);
    t->colors[CUI_TOKEN_ACCENT_FOREGROUND] = ls__rgb(info->palette.accent_text, 255);
    t->colors[CUI_TOKEN_CONTROL_ON] = ls__rgb(a, 255);
    t->colors[CUI_TOKEN_CONTROL_THUMB_ON] = ls__rgb(info->palette.accent_text, 255);
    t->colors[CUI_TOKEN_FOCUS_RING] = ls__rgb(a, 160);
}

void ls_settings_apply_theme(cui_ctx *ui, const ls_settings_info *info) {
    if (cui_get_theme_mode(ui) != (info->dark ? CUI_THEME_DARK : CUI_THEME_LIGHT))
        cui_set_theme(ui, info->dark ? CUI_THEME_DARK : CUI_THEME_LIGHT);
    ls__accent_tokens(ui, info);
    cui_theme *t = cui_theme_get(ui);
    t->radius_control = LS_RADIUS_CONTROL;
    t->radius_panel = LS_RADIUS_CARD;
    t->radius_surface = LS_RADIUS_CARD;
    t->heading[0] = LS_TEXT_TITLE + 6;
    t->heading[1] = LS_TEXT_TITLE;
    t->heading[2] = 18.0f;
    t->heading[3] = LS_TEXT_SECTION;
    cui_set_reduced_motion(ui, info->system_reduced_motion);
}

/* ---- building blocks ---- */

static cui_font ls__f(const ls_settings_info *info, ls_type_role r) { return info->fonts[r]; }

/* One setting: label and description on the left, the control after it. */
#define LS_ROW(ui, info, title, desc) \
    for (int ls__once = (ls__row_begin((ui), (info), (title), (desc)), 1); ls__once; ls__once = 0, cui_box_end(ui), cui_box_end(ui))

static void ls__row_begin(cui_ctx *ui, const ls_settings_info *info, const char *title, const char *desc) {
    cui_row_begin(ui, &(cui_box){ .width = CUI_FILL, .gap = 24, .align = CUI_ALIGN_CENTER });
    cui_column(ui, .width = CUI_FILL, .gap = 3) {
        cui_text(ui, title, .font = ls__f(info, LS_TYPE_CONTROL), .size = LS_TEXT_CONTROL);
        if (desc) cui_text(ui, desc, .font = ls__f(info, LS_TYPE_BODY), .size = LS_TEXT_CAPTION, .color = CUI_COLOR_TEXT_SECONDARY);
    }
    cui_row_begin(ui, &(cui_box){ .gap = 8, .align = CUI_ALIGN_CENTER });
}

static void ls__section(cui_ctx *ui, const ls_settings_info *info, const char *title) {
    cui_gap(ui, 4);
    cui_text(ui, title, .font = ls__f(info, LS_TYPE_LABEL), .size = LS_TEXT_SECTION);
}

static void ls__note(cui_ctx *ui, const ls_settings_info *info, const char *text) {
    cui_text(ui, text, .font = ls__f(info, LS_TYPE_BODY), .size = LS_TEXT_CAPTION, .color = CUI_COLOR_TEXT_SECONDARY);
}

static void ls__error(cui_ctx *ui, const ls_settings_info *info, const char *text) {
    cui_row(ui, .gap = 6, .align = CUI_ALIGN_CENTER) {
        cui_icon(ui, LS_ICON_WARNING, LS_ICON_SMALL, CUI_COLOR_DANGER);
        cui_text(ui, text, .font = ls__f(info, LS_TYPE_BODY), .size = LS_TEXT_CAPTION, .color = CUI_COLOR_DANGER);
    }
}

static bool ls__switch(cui_ctx *ui, const char *id, bool *v, bool disabled) {
    char lbl[64];
    snprintf(lbl, sizeof lbl, "##%s", id);
    return cui_switch(ui, lbl, v, .disabled = disabled);
}

static bool ls__slider_int(cui_ctx *ui, const char *id, int *v, int lo, int hi, int step, const char *fmt, bool disabled) {
    char lbl[64];
    snprintf(lbl, sizeof lbl, "##%s", id);
    float f = (float)*v;
    bool ch = cui_slider(ui, lbl, &f, (float)lo, (float)hi, .step = (float)step, .show_value = true, .format = fmt,
                         .disabled = disabled, .width = CUI_PX(220));
    if (ch) {
        int x = (int)(f + (f >= 0 ? 0.5f : -0.5f));
        x = lo + ((x - lo + step / 2) / step) * step;
        if (x > hi) x = hi;
        if (x < lo) x = lo;
        ch = x != *v;
        *v = x;
    }
    return ch;
}

static void ls__card_begin(cui_ctx *ui) { cui_card_begin(ui, &(cui_card_opts){ .width = CUI_FILL, .gap = 14, .pad = 16 }); }

/* ---- pages ---- */

static void ls__page_general(cui_ctx *ui, const ls_settings_info *info, ls_settings_state *st, ls_settings *s, ls_settings_result *r) {
    char vis[48];
    ls_hotkey_format(s->shortcuts[LS_SC_VISIBILITY], vis, sizeof vis);
    char settings_key[48];
    ls_hotkey_format(s->shortcuts[LS_SC_SETTINGS], settings_key, sizeof settings_key);
    ls__card_begin(ui);
    LS_ROW(ui, info, "Start with Windows", "Start CSL when you sign in to Windows (current user only).") {
        bool on = info->startup_enabled;
        if (ls__switch(ui, "startup", &on, false)) { r->startup_request = true; r->startup_value = on; }
    }
    if (info->startup_error) ls__error(ui, info, info->startup_error);
    cui_separator(ui);
    ls__section(ui, info, "Island visibility");
    char open_key[48];
    ls_hotkey_format(s->shortcuts[LS_SC_OPEN_ISLAND], open_key, sizeof open_key);
    char hidden_desc[200];
    snprintf(hidden_desc, sizeof hidden_desc, "No island. Smart Suggestions pause; manual correction, undo and %s (settings) keep working.", settings_key);
    const char *vis_names[LS_VIS_COUNT] = { "Always visible", "Suggestions only", "Hidden" };
    const char *vis_descs[LS_VIS_COUNT] = {
        "The compact language indicator, the language selector and correction suggestions.",
        "No language indicator during normal use. The island appears only for a correction suggestion or its result.",
        hidden_desc };
    int mode = s->island_visibility;
    for (int i = 0; i < LS_VIS_COUNT; i++)
        if (cui_radio(ui, vis_names[i], &mode, i, .description = vis_descs[i])) {
            ls_settings_set_visibility(s, mode);
            r->changed = true;
        }
    char n[256];
    snprintf(n, sizeof n, "Press %s to hide the island or bring back your visible mode. %s opens the island for a moment in any mode.", vis, open_key);
    ls__note(ui, info, n);
    cui_card_end(ui);
    ls__card_begin(ui);
    LS_ROW(ui, info, "Reset settings", "Restore every CSL preference to its default. Keyboard layouts, Windows settings and other applications are not touched.") {
        if (cui_button(ui, "Reset", .icon = LS_ICON_RESET, .variant = CUI_BUTTON_SECONDARY)) st->confirm_reset = true;
    }
    cui_card_end(ui);
    cui_dialog(ui, "Reset all settings?", &st->confirm_reset,
               .description = "CSL returns to its default appearance, behavior, correction mode, shortcuts and application list. Start with Windows is turned off.") {
        cui_dialog_footer(ui) {
            if (cui_button(ui, "Cancel", .variant = CUI_BUTTON_SECONDARY)) st->confirm_reset = false;
            if (cui_button(ui, "Reset settings", .variant = CUI_BUTTON_DANGER)) { st->confirm_reset = false; r->reset = true; }
        }
    }
}

typedef struct ls__posdata { int position; ls_rgb accent, text; bool dark; } ls__posdata;

static void ls__paint_positions(cui_ctx *ui, cui_rect rc, void *user) {
    const ls__posdata *d = user;
    cui_color screen = d->dark ? (cui_color){ 255, 255, 255, 18 } : (cui_color){ 0, 0, 0, 12 };
    cui_color edge = d->dark ? (cui_color){ 255, 255, 255, 60 } : (cui_color){ 0, 0, 0, 50 };
    cui_draw_rect_border(ui, rc, CUI_CORNERS(6), screen, edge, 1.0f);
    float w = 34, h = 10, y = rc.y + 1;
    float xs[3] = { rc.x + (rc.w - w) * 0.5f, rc.x + 10, rc.x + rc.w - 10 - w };   /* center, left, right */
    for (int i = 0; i < 3; i++) {
        bool sel = i == d->position;
        cui_corners cr = { 0, 0, h * 0.5f, h * 0.5f };
        cui_draw_rect(ui, (cui_rect){ xs[i], y, w, h }, cr, sel ? (cui_color){ d->accent.r, d->accent.g, d->accent.b, 255 }
                                                                : (cui_color){ d->text.r, d->text.g, d->text.b, 50 });
    }
}

static void ls__preview(cui_ctx *ui, const ls_settings_info *info, ls_settings_state *st, const ls_settings *s) {
    ls_view v;
    memset(&v, 0, sizeof v);
    v.count = info->label_count;
    for (int i = 0; i < v.count && i < LS_MAX_LAYOUTS; i++) v.labels[i] = info->labels[i];
    v.active = info->active;
    v.font = info->fonts[LS_TYPE_LABEL];
    memcpy(v.fonts, info->fonts, sizeof v.fonts);
    v.cap_ratio = info->cap_ratio;
    v.scale = (float)s->scale_pct / 100.0f;
    v.idle_opacity = (float)s->idle_opacity / 100.0f;
    v.active_opacity = (float)s->active_opacity / 100.0f;
    v.show_settings = true;
    v.palette = info->palette;
    v.preview = true;
    cui_box(ui, .width = CUI_FILL, .radius = LS_RADIUS_CARD, .pad = 16, .gap = 6,
            .bg = info->dark ? (cui_color){ 40, 70, 120, 255 } : (cui_color){ 120, 160, 210, 255 }) {
        cui_row(ui, .width = CUI_FILL, .gap = 24, .align = CUI_ALIGN_START, .justify = CUI_JUSTIFY_CENTER) {
            cui_column(ui, .gap = 6, .align = CUI_ALIGN_CENTER) {
                v.preview_t = 0.0f;
                cui_push_id(ui, "preview.idle");
                ls_ui_frame(ui, &v, &st->preview_idle, true);
                cui_pop_id(ui);
                cui_text(ui, "Idle", .font = ls__f(info, LS_TYPE_CONTROL), .size = LS_TEXT_CAPTION, .color = (cui_color){ 255, 255, 255, 230 });
            }
            cui_column(ui, .gap = 6, .align = CUI_ALIGN_CENTER) {
                v.preview_t = 1.0f;
                cui_push_id(ui, "preview.open");
                ls_ui_frame(ui, &v, &st->preview_open, true);
                cui_pop_id(ui);
                cui_text(ui, "Active", .font = ls__f(info, LS_TYPE_CONTROL), .size = LS_TEXT_CAPTION, .color = (cui_color){ 255, 255, 255, 230 });
            }
        }
    }
}

static void ls__page_appearance(cui_ctx *ui, const ls_settings_info *info, ls_settings_state *st, ls_settings *s, ls_settings_result *r) {
    ls__preview(ui, info, st, s);
    ls__card_begin(ui);
    LS_ROW(ui, info, "Interface scale", "Size of the island and its suggestions, on top of the Windows display scale.") {
        if (ls__slider_int(ui, "scale", &s->scale_pct, LS_SCALE_MIN, LS_SCALE_MAX, 5, "%.0f%%", false)) r->changed = true;
    }
    cui_separator(ui);
    LS_ROW(ui, info, "Idle opacity", "How visible the island is when you are not using it. Labels stay solid.") {
        if (ls__slider_int(ui, "idle", &s->idle_opacity, LS_IDLE_OPACITY_MIN, 100, 5, "%.0f%%", false)) r->changed = true;
    }
    cui_separator(ui);
    LS_ROW(ui, info, "Active opacity", "How solid the island is while it is open.") {
        if (ls__slider_int(ui, "active", &s->active_opacity, LS_ACTIVE_OPACITY_MIN, 100, 1, "%.0f%%", false)) r->changed = true;
    }
    cui_card_end(ui);
    ls__card_begin(ui);
    LS_ROW(ui, info, "Color theme", info->palette.high_contrast ? "Windows high contrast is on and takes precedence." : "Follow Windows, or always light or dark.") {
        static const char *items[] = { "System", "Light", "Dark" };
        const char *icons[] = { LS_ICON_MONITOR, LS_ICON_SUN, LS_ICON_MOON };
        if (cui_segmented(ui, "theme", items, 3, &s->theme, .icons = icons, .size = CUI_SIZE_SM)) r->changed = true;
    }
    cui_separator(ui);
    LS_ROW(ui, info, "Windows accent color", "CSL follows your Windows accent color automatically.") {
        char hex[16];
        snprintf(hex, sizeof hex, "#%02X%02X%02X", info->palette.accent.r, info->palette.accent.g, info->palette.accent.b);
        cui_box(ui, .width = CUI_PX(22), .height = CUI_PX(22), .radius = 11, .bg = ls__rgb(info->palette.accent, 255),
                .border = 1, .border_color = CUI_COLOR_BORDER) {}
        cui_text(ui, hex, .font = ls__f(info, LS_TYPE_BODY), .size = LS_TEXT_CAPTION, .color = CUI_COLOR_TEXT_SECONDARY, .tabular = true);
    }
    cui_separator(ui);
    LS_ROW(ui, info, "Typeface", "Part of the CSL design, for English and Persian alike.") {
        cui_text(ui, "Vazirmatn", .font = ls__f(info, LS_TYPE_LABEL), .size = LS_TEXT_CONTROL);
    }
    cui_card_end(ui);
    ls__card_begin(ui);
    LS_ROW(ui, info, "Island position", "Where the island sits at the top of the screen with the active window.") {
        cui_column(ui, .gap = 6, .align = CUI_ALIGN_CENTER) {
            ls__posdata pd = { s->position, info->palette.accent, info->dark ? (ls_rgb){ 255, 255, 255 } : (ls_rgb){ 0, 0, 0 }, info->dark };
            cui_canvas_result c = cui_canvas(ui, "position", CUI_PX(150), CUI_PX(64), ls__paint_positions, &pd, sizeof pd);
            if (c.clicked) {
                float x = c.mouse.x - c.rect.x;
                int pos = x < c.rect.w / 3.0f ? LS_POS_TOP_LEFT : x > c.rect.w * 2.0f / 3.0f ? LS_POS_TOP_RIGHT : LS_POS_TOP_CENTER;
                if (pos != s->position) { s->position = pos; r->changed = true; }
            }
            static const char *names[] = { "Top Left", "Top Center", "Top Right" };
            static const int order[] = { LS_POS_TOP_LEFT, LS_POS_TOP_CENTER, LS_POS_TOP_RIGHT };
            int idx = s->position == LS_POS_TOP_LEFT ? 0 : s->position == LS_POS_TOP_RIGHT ? 2 : 1;
            if (cui_segmented(ui, "position.seg", names, 3, &idx, .size = CUI_SIZE_SM)) { s->position = order[idx]; r->changed = true; }
        }
    }
    cui_card_end(ui);
}

static void ls__page_behavior(cui_ctx *ui, const ls_settings_info *info, ls_settings *s, ls_settings_result *r) {
    char open_key[48];
    ls_hotkey_format(s->shortcuts[LS_SC_OPEN_ISLAND], open_key, sizeof open_key);
    ls__card_begin(ui);
    ls__section(ui, info, "Activation method");
    char d3[160];
    snprintf(d3, sizeof d3, "The pointer never opens the island; press %s.", open_key);
    const char *names[] = { "Instant Hover", "Delayed Hover", "Alt + Hover", "Keyboard Shortcut Only" };
    const char *descs[] = { "Opens as soon as the pointer is over the island.",
                            "Opens after the pointer rests on the island; passing over it does nothing.",
                            "Opens while you hold Alt with the pointer over the island.", d3 };
    for (int i = 0; i < 4; i++)
        if (cui_radio(ui, names[i], &s->activation, i, .description = descs[i])) r->changed = true;
    cui_separator(ui);
    LS_ROW(ui, info, "Activation delay", "How long the pointer rests on the island before it opens (Delayed Hover).") {
        if (ls__slider_int(ui, "delay", &s->hover_delay_ms, LS_HOVER_DELAY_MIN, LS_HOVER_DELAY_MAX, 50, "%.0f ms", s->activation != LS_ACTIVATE_DELAYED))
            r->changed = true;
    }
    cui_separator(ui);
    LS_ROW(ui, info, "Collapse delay", "How long the island stays open after the pointer leaves.") {
        if (ls__slider_int(ui, "collapse", &s->collapse_delay_ms, 0, LS_COLLAPSE_DELAY_MAX, 50, "%.0f ms", false)) r->changed = true;
    }
    cui_card_end(ui);
    ls__card_begin(ui);
    LS_ROW(ui, info, "Idle click-through", "Clicks and drags pass through the idle island to the window underneath, such as browser tabs. Turn off to make the idle island catch clicks in its own area.") {
        if (ls__switch(ui, "through", &s->click_through, false)) r->changed = true;
    }
    cui_separator(ui);
    LS_ROW(ui, info, "Drag protection", "The island does not open while you drag tabs, windows or files across it. A gesture in progress is never taken over, even when this is off.") {
        if (ls__switch(ui, "drag", &s->drag_protection, false)) r->changed = true;
    }
    cui_card_end(ui);
    ls__card_begin(ui);
    LS_ROW(ui, info, "Animations", info->system_reduced_motion ? "Windows animation effects are off, so CSL does not animate." : "Animate opening, closing and switching.") {
        if (ls__switch(ui, "anim", &s->animations, false)) r->changed = true;
    }
    cui_separator(ui);
    LS_ROW(ui, info, "Animation duration", "Length of the open and close animation.") {
        if (ls__slider_int(ui, "anim_ms", &s->anim_ms, LS_ANIM_MIN, LS_ANIM_MAX, 10, "%.0f ms", !s->animations || info->system_reduced_motion))
            r->changed = true;
    }
    cui_separator(ui);
    LS_ROW(ui, info, "Correction feedback", "A short status after a correction or an undo. It never shows your text.") {
        if (ls__switch(ui, "feedback", &s->feedback, false)) r->changed = true;
    }
    cui_separator(ui);
    LS_ROW(ui, info, "Language change feedback", "Briefly emphasize the language indicator when the keyboard language changes. No sound, no notification.") {
        if (ls__switch(ui, "langfb", &s->lang_feedback, false)) r->changed = true;
    }
    LS_ROW(ui, info, "Briefly show language changes when the indicator is hidden",
           "Suggestions only: show the language indicator for a moment when the language changes. It never takes the pointer.") {
        if (ls__switch(ui, "langfb_hidden", &s->lang_feedback_hidden, !s->lang_feedback)) r->changed = true;
    }
    cui_separator(ui);
    LS_ROW(ui, info, "Hide in fullscreen", "Hide the island while a fullscreen video, game or presentation is in front. It returns when fullscreen ends.") {
        if (ls__switch(ui, "fullscreen", &s->hide_fullscreen, false)) r->changed = true;
    }
    cui_card_end(ui);
    ls__card_begin(ui);
    char qd[160];
    if (s->quiet == LS_QUIET_MANUAL) snprintf(qd, sizeof qd, "Smart Suggestions are paused until you resume them.");
    else if (s->quiet == LS_QUIET_UNTIL) snprintf(qd, sizeof qd, "Smart Suggestions are paused until %s.", info->quiet_until_text ? info->quiet_until_text : "later");
    else snprintf(qd, sizeof qd, "Pause Smart Suggestions for a while. Keyboard switching and manual correction keep working.");
    LS_ROW(ui, info, "Quiet Mode", qd) {
        if (s->quiet != LS_QUIET_OFF) {
            if (cui_button(ui, "Resume", .icon = LS_ICON_CHECK, .variant = CUI_BUTTON_PRIMARY, .size = CUI_SIZE_SM)) r->quiet_request = 0;
        }
        if (cui_button(ui, "15 min", .variant = CUI_BUTTON_SECONDARY, .size = CUI_SIZE_SM)) r->quiet_request = 1;
        if (cui_button(ui, "1 hour", .variant = CUI_BUTTON_SECONDARY, .size = CUI_SIZE_SM)) r->quiet_request = 2;
        if (s->quiet != LS_QUIET_MANUAL && cui_button(ui, "Until resumed", .icon = LS_ICON_PAUSE, .variant = CUI_BUTTON_SECONDARY, .size = CUI_SIZE_SM))
            r->quiet_request = 3;
    }
    cui_card_end(ui);
}

static void ls__page_correction(cui_ctx *ui, const ls_settings_info *info, ls_settings *s, ls_settings_result *r) {
    ls__card_begin(ui);
    ls__section(ui, info, "Smart correction");
    if (cui_radio(ui, "Off", &s->smart_mode, 0, .description = "CSL corrects only when you ask: select text and press the manual correction shortcut, or right-click a language on the island."))
        r->changed = true;
    if (cui_radio(ui, "Suggestions Only", &s->smart_mode, 1, .description = "After a short pause in typing, CSL shows a suggestion in the island. Nothing changes until you choose Apply."))
        r->changed = true;
    if (info->auto_allowed) {
        if (cui_radio(ui, "Automatic", &s->smart_mode, 2, .description = "Clear corrections are applied as you type.")) r->changed = true;
    } else {
        int locked = s->smart_mode;
        cui_radio(ui, "Automatic \xE2\x80\x94 Locked", &locked, 2, .disabled = true,
                  .description = "Automatic correction is unavailable until accuracy and safety requirements are met.");
    }
    cui_separator(ui);
    LS_ROW(ui, info, "Suggestion delay", "How long CSL waits after you stop typing before it suggests a correction.") {
        if (ls__slider_int(ui, "suggest", &s->suggest_delay_ms, LS_SUGGEST_DELAY_MIN, LS_SUGGEST_DELAY_MAX, 100, "%.0f ms", s->smart_mode == 0))
            r->changed = true;
    }
    cui_separator(ui);
    LS_ROW(ui, info, "Add trailing space", "Add one space after a correction at the end of what you typed, so you can keep typing. Never doubled, never before punctuation.") {
        if (ls__switch(ui, "space", &s->trailing_space, false)) r->changed = true;
    }
    cui_card_end(ui);
    ls__card_begin(ui);
    ls__section(ui, info, "Supported languages");
    cui_row(ui, .gap = 8) {
        cui_badge(ui, "English", .icon = LS_ICON_TRANSLATE);
        cui_badge(ui, "Persian", .icon = LS_ICON_TRANSLATE);
    }
    ls__note(ui, info, "Correction converts text typed with the wrong English or Persian layout, including whole phrases at once. "
                       "The island still switches between every keyboard layout enabled in Windows.");
    cui_card_end(ui);
    ls__card_begin(ui);
    ls__section(ui, info, "Privacy");
    static const char *lines[] = {
        "Corrections are processed on this computer. CSL needs no network connection and sends nothing.",
        "Smart observation is limited to supported editor controls in the active window.",
        "Password and other protected fields are always excluded.",
        "Typed text is never stored: not in settings, not on disk, not in logs.",
    };
    for (int i = 0; i < 4; i++)
        cui_row(ui, .gap = 8, .align = CUI_ALIGN_START, .width = CUI_FILL) {
            cui_icon(ui, LS_ICON_CHECK, LS_ICON_SMALL, CUI_COLOR_ACCENT);
            cui_text(ui, lines[i], .font = ls__f(info, LS_TYPE_BODY), .size = LS_TEXT_BODY, .width = CUI_FILL);
        }
    cui_card_end(ui);
}

static void ls__page_shortcuts(cui_ctx *ui, const ls_settings_info *info, ls_settings_state *st, ls_settings *s, ls_settings_result *r) {
    static const char *desc[LS_SC_COUNT] = {
        "Correct the selected text to the other language.", "Undo the last correction (within two minutes).",
        "Open the island without the pointer.", "Apply the suggestion shown in the island. Active only while a suggestion is shown.",
        "Dismiss the suggestion. Active only while a suggestion is shown.", "Open this window, even when the island is hidden.",
        "Hide the Dynamic Island, or bring back your visible mode.",
    };
    ls__card_begin(ui);
    for (int i = 0; i < LS_SC_COUNT; i++) {
        if (i) cui_separator(ui);
        cui_push_id_int(ui, i);
        LS_ROW(ui, info, ls_shortcut_action_name((ls_shortcut_action)i), desc[i]) {
            cui_key_combo before = st->combos[i];
            if (cui_shortcut_recorder(ui, "rec", &st->combos[i], .placeholder = "Press a shortcut", .width = CUI_PX(190))) {
                ls_hotkey k = ls_hotkey_from_combo(st->combos[i]);
                ls_shortcut_error e = k.vk ? ls_shortcut_check(s, (ls_shortcut_action)i, k) : LS_SC_ERR_EMPTY;
                if (e != LS_SC_OK) {
                    snprintf(st->shortcut_error[i], sizeof st->shortcut_error[i], "%s", ls_shortcut_error_text(e));
                    st->combos[i] = before;                 /* the previous shortcut stays */
                } else {
                    st->shortcut_error[i][0] = 0;
                    r->shortcut_action = i;
                    r->shortcut_value = k;
                }
            }
            bool is_default = ls_hotkey_equal(s->shortcuts[i], ls_settings_default_shortcut((ls_shortcut_action)i));
            if (cui_icon_button(ui, LS_ICON_RESET, .tooltip = "Reset to default", .size = CUI_SIZE_SM, .disabled = is_default,
                                .variant = CUI_BUTTON_GHOST)) {
                ls_hotkey d = ls_settings_default_shortcut((ls_shortcut_action)i);
                ls_shortcut_error e = ls_shortcut_check(s, (ls_shortcut_action)i, d);
                if (e == LS_SC_OK) { r->shortcut_action = i; r->shortcut_value = d; st->shortcut_error[i][0] = 0; }
                else snprintf(st->shortcut_error[i], sizeof st->shortcut_error[i], "%s", ls_shortcut_error_text(e));
            }
        }
        if (st->shortcut_error[i][0]) ls__error(ui, info, st->shortcut_error[i]);
        else if (info->shortcut_problem[i]) ls__error(ui, info, info->shortcut_problem[i]);
        cui_pop_id(ui);
    }
    cui_card_end(ui);
    cui_row(ui, .width = CUI_FILL, .gap = 12, .align = CUI_ALIGN_CENTER) {
        cui_column(ui, .width = CUI_FILL) {
            ls__note(ui, info, "Shortcuts need Ctrl or Alt. Windows key combinations and system shortcuts are not offered. "
                               "CSL's shortcuts pause while you record a new one.");
        }
        if (cui_button(ui, "Reset all", .icon = LS_ICON_RESET, .variant = CUI_BUTTON_SECONDARY)) r->shortcuts_reset_all = true;
    }
    r->recording = false;
}

static void ls__page_apps(cui_ctx *ui, const ls_settings_info *info, ls_settings_state *st, ls_settings *s, ls_settings_result *r) {
    ls__card_begin(ui);
    ls__section(ui, info, "Current application");
    if (info->foreground_app && info->foreground_app[0]) {
        bool excluded = ls_settings_has_app(s, info->foreground_app);
        const ls_app_support sup = info->foreground_support;
        const char *status = excluded ? "Excluded"
                           : sup == LS_APP_SUPPORTED ? "Full support"
                           : sup == LS_APP_SUGGEST ? "Manual correction and suggestions"
                           : sup == LS_APP_MANUAL ? "Manual correction only"
                           : sup == LS_APP_PROTECTED ? "Protected field"
                           : sup == LS_APP_RESTRICTED ? "Elevated or restricted"
                           : sup == LS_APP_UNSUPPORTED ? "Unsupported editor" : "Not checked yet";
        cui_tone tone = excluded ? CUI_TONE_WARNING
                      : (sup == LS_APP_SUPPORTED || sup == LS_APP_SUGGEST) ? CUI_TONE_SUCCESS
                      : sup == LS_APP_MANUAL ? CUI_TONE_INFO
                      : (sup == LS_APP_PROTECTED || sup == LS_APP_RESTRICTED) ? CUI_TONE_WARNING : CUI_TONE_NEUTRAL;
        const char *detail = sup == LS_APP_SUPPORTED ? "Manual correction, Smart Suggestions and Undo in this editor."
                           : sup == LS_APP_SUGGEST ? "Manual correction, Smart Suggestions and Undo. Automatic correction is not offered in this editor."
                           : sup == LS_APP_MANUAL ? "Code or terminal: selected text can be corrected on request; nothing is watched while you type."
                           : sup == LS_APP_PROTECTED ? "Password or other sensitive field: CSL never reads or changes it."
                           : sup == LS_APP_RESTRICTED ? "This application runs with higher privileges: CSL cannot read or change its text."
                           : sup == LS_APP_UNSUPPORTED ? "This editor does not expose its text safely. Layout switching still works."
                           : NULL;
        cui_row(ui, .width = CUI_FILL, .gap = 12, .align = CUI_ALIGN_CENTER) {
            cui_icon(ui, LS_ICON_APPLICATIONS, LS_ICON_MEDIUM, CUI_COLOR_TEXT_SECONDARY);
            cui_column(ui, .width = CUI_FILL, .gap = 2) {
                cui_text(ui, info->foreground_app, .font = ls__f(info, LS_TYPE_CONTROL), .size = LS_TEXT_CONTROL);
                cui_badge(ui, status, .tone = tone, .dot = true, .size = CUI_SIZE_SM);
            }
            if (excluded) {
                if (cui_button(ui, "Include", .variant = CUI_BUTTON_SECONDARY, .size = CUI_SIZE_SM)) {
                    ls_settings_remove_app(s, info->foreground_app);
                    r->changed = true;
                }
            } else if (cui_button(ui, "Exclude", .icon = LS_ICON_PAUSE, .variant = CUI_BUTTON_SECONDARY, .size = CUI_SIZE_SM)) {
                if (ls_settings_add_app(s, info->foreground_app)) r->changed = true;
            }
        }
        if (!excluded && (info->foreground_editor || detail)) {
            char line[160];
            if (info->foreground_editor) {
                snprintf(line, sizeof line, "Last editor: %s", info->foreground_editor);
                ls__note(ui, info, line);
            }
            if (detail) ls__note(ui, info, detail);
            ls__note(ui, info, "Support is per editor: other fields in the same application can differ.");
        }
    } else {
        ls__note(ui, info, "Switch to an application, then come back here to see whether it is supported.");
    }
    cui_card_end(ui);
    ls__card_begin(ui);
    ls__section(ui, info, "Excluded applications");
    ls__note(ui, info, "Smart Suggestions never run in these applications. Manual correction still works when you ask for it.");
    cui_row(ui, .width = CUI_FILL, .gap = 8, .align = CUI_ALIGN_START) {
        int ev = cui_input(ui, "app.add", st->app_input, sizeof st->app_input, .placeholder = "application.exe",
                           .error = st->app_error[0] ? st->app_error : NULL);
        bool add = cui_button(ui, "Add", .icon = LS_ICON_ADD, .variant = CUI_BUTTON_SECONDARY);
        if ((ev & CUI_SUBMITTED) || add) {
            char norm[LS_SET_APP_LEN];
            if (!ls_app_normalize(st->app_input, norm, sizeof norm))
                snprintf(st->app_error, sizeof st->app_error, "Enter an executable file name, such as notepad.exe.");
            else if (ls_settings_has_app(s, norm))
                snprintf(st->app_error, sizeof st->app_error, "%s is already excluded.", norm);
            else if (!ls_settings_add_app(s, norm))
                snprintf(st->app_error, sizeof st->app_error, "The list is full (%d applications).", LS_SET_MAX_APPS);
            else { st->app_error[0] = 0; st->app_input[0] = 0; r->changed = true; }
        } else if (ev & CUI_CHANGED) {
            st->app_error[0] = 0;
        }
    }
    if (s->app_count == 0) ls__note(ui, info, "No applications are excluded.");
    for (int i = 0; i < s->app_count; i++) {
        cui_push_id_int(ui, i);
        bool remove = false;
        cui_row(ui, .width = CUI_FILL, .gap = 8, .align = CUI_ALIGN_CENTER) {
            cui_icon(ui, LS_ICON_PAUSE, LS_ICON_SMALL, CUI_COLOR_TEXT_SECONDARY);
            cui_text(ui, s->apps[i], .font = ls__f(info, LS_TYPE_BODY), .size = LS_TEXT_BODY, .width = CUI_FILL);
            remove = cui_icon_button(ui, LS_ICON_DELETE, .tooltip = "Remove", .size = CUI_SIZE_SM, .variant = CUI_BUTTON_GHOST);
        }
        cui_pop_id(ui);
        if (remove) { ls_settings_remove_app(s, s->apps[i]); r->changed = true; break; }
    }
    cui_card_end(ui);
    ls__card_begin(ui);
    ls__section(ui, info, "Compatibility");
    ls__note(ui, info, "Smart Suggestions and correction work in standard Windows edit controls, such as Notepad, WordPad and classic dialogs. "
                       "Browsers, Chromium and Electron apps (Chrome, Edge, VS Code, Telegram), Microsoft Word and terminals are not supported yet: "
                       "CSL does not observe or change text there, and including an application never makes an unsupported editor supported.");
    cui_card_end(ui);
}

static void ls__about_line(cui_ctx *ui, const ls_settings_info *info, const char *name, const char *detail) {
    cui_row(ui, .width = CUI_FILL, .gap = 12, .align = CUI_ALIGN_START) {
        cui_text(ui, name, .font = ls__f(info, LS_TYPE_CONTROL), .size = LS_TEXT_BODY, .width = CUI_PX(150));
        cui_text(ui, detail, .font = ls__f(info, LS_TYPE_BODY), .size = LS_TEXT_BODY, .color = CUI_COLOR_TEXT_SECONDARY, .width = CUI_FILL);
    }
}

static void ls__page_about(cui_ctx *ui, const ls_settings_info *info, ls_settings_result *r) {
    ls__card_begin(ui);
    cui_row(ui, .gap = 14, .align = CUI_ALIGN_CENTER) {
        cui_box(ui, .width = CUI_PX(44), .height = CUI_PX(44), .radius = 12, .bg = CUI_COLOR_ACCENT, .align = CUI_ALIGN_CENTER,
                .justify = CUI_JUSTIFY_CENTER) {
            cui_icon(ui, LS_ICON_TRANSLATE, LS_ICON_LARGE, CUI_COLOR_ACCENT_FOREGROUND);
        }
        cui_column(ui, .gap = 2) {
            cui_text(ui, "CSL", .font = ls__f(info, LS_TYPE_HEADING), .size = 20);
            char v[128];
            snprintf(v, sizeof v, "Version %s \xC2\xB7 build %s", info->version ? info->version : "?", info->commit ? info->commit : "unknown");
            cui_text(ui, v, .font = ls__f(info, LS_TYPE_BODY), .size = LS_TEXT_CAPTION, .color = CUI_COLOR_TEXT_SECONDARY);
        }
    }
    ls__note(ui, info, "A keyboard language switcher for Windows with English and Persian wrong-layout correction. Everything runs on this computer.");
    if (info->platform) ls__about_line(ui, info, "Platform", info->platform);
    cui_row(ui, .gap = 8) {
        if (cui_button(ui, "Repository", .icon = LS_ICON_EXTERNAL_LINK, .variant = CUI_BUTTON_SECONDARY, .size = CUI_SIZE_SM))
            r->open_url = LS_REPOSITORY_URL;
    }
    ls__note(ui, info, "CSL never checks for updates and makes no network requests. The link above opens only when you click it.");
    cui_card_end(ui);
    ls__card_begin(ui);
    ls__section(ui, info, "Third-party software and data");
    ls__about_line(ui, info, "CUI", "v1.5.0, user interface library. MIT License.");
    ls__about_line(ui, info, "Vazirmatn", "v33.003 typeface by Saber Rastikerdar and contributors. SIL Open Font License 1.1.");
    ls__about_line(ui, info, "Hugeicons", "Stroke Rounded free icons. MIT License.");
    ls__about_line(ui, info, "Lilak", "Persian word list. Apache License 2.0.");
    ls__about_line(ui, info, "SCOWL", "English word list (SCOWL and friends), its permissive license.");
    ls__about_line(ui, info, "FrequencyWords", "Word frequencies by Hermit Dave. CC BY-SA 4.0.");
    ls__about_line(ui, info, "Unicode", "Bidi and joining data in CUI. Unicode License.");
    ls__note(ui, info, "The full notices ship with CSL in THIRD_PARTY_NOTICES.md and the license files beside it.");
    cui_card_end(ui);
    ls__card_begin(ui);
    ls__section(ui, info, "Known limitations");
    ls__note(ui, info, "Correction works only in standard Windows edit controls. Applications running as administrator cannot be switched or corrected from a normal CSL. "
                       "Automatic correction stays locked until it meets its accuracy requirements.");
    cui_card_end(ui);
}

/* ---- the window ---- */

void ls_settings_frame(cui_ctx *ui, const ls_settings_info *info, ls_settings_state *st, ls_settings *s, ls_settings_result *out) {
    memset(out, 0, sizeof *out);
    ls__accent_tokens(ui, info);
    out->shortcut_action = -1;
    out->quiet_request = -1;
    if (!st->inited) {
        st->inited = true;
        if (st->page < 0 || st->page >= LS_PAGE_COUNT) st->page = 0;
    }
    /* recorders show the live shortcuts (unless one is mid-error) */
    for (int i = 0; i < LS_SC_COUNT; i++) st->combos[i] = ls_combo_from_hotkey(s->shortcuts[i]);
    static const char *icons[LS_PAGE_COUNT] = { LS_ICON_GENERAL, LS_ICON_APPEARANCE, LS_ICON_BEHAVIOR, LS_ICON_CORRECTION,
                                                LS_ICON_SHORTCUTS, LS_ICON_APPLICATIONS, LS_ICON_INFO };
    bool rec = cui_wants_keyboard(ui) && st->page == LS_PAGE_SHORTCUTS;
    cui_row(ui, .width = CUI_FILL, .height = CUI_FILL, .align = CUI_ALIGN_STRETCH) {
        cui_column(ui, .width = CUI_PX(212), .height = CUI_FILL, .pad = 12, .pad_top = 18, .gap = 2, .bg = CUI_COLOR_SURFACE_MUTED) {
            cui_row(ui, .gap = 10, .align = CUI_ALIGN_CENTER, .pad_x = 8, .pad_bottom = 14) {
                cui_box(ui, .width = CUI_PX(28), .height = CUI_PX(28), .radius = 8, .bg = CUI_COLOR_ACCENT, .align = CUI_ALIGN_CENTER,
                        .justify = CUI_JUSTIFY_CENTER) {
                    cui_icon(ui, LS_ICON_TRANSLATE, LS_ICON_SMALL, CUI_COLOR_ACCENT_FOREGROUND);
                }
                cui_column(ui, .gap = 0) {
                    cui_text(ui, "CSL", .font = ls__f(info, LS_TYPE_HEADING), .size = 15);
                    cui_text(ui, "Settings", .font = ls__f(info, LS_TYPE_BODY), .size = LS_TEXT_CAPTION, .color = CUI_COLOR_TEXT_SECONDARY);
                }
            }
            for (int i = 0; i < LS_PAGE_COUNT; i++) {
                /* the selected page: an accent bar beside CUI's highlight, as Windows 11 Settings does */
                cui_push_id_int(ui, i);
                cui_row(ui, .width = CUI_FILL, .gap = 4, .align = CUI_ALIGN_CENTER) {
                    cui_box(ui, .width = CUI_PX(3), .height = CUI_PX(16), .radius = 1.5f,
                            .bg = st->page == i ? CUI_COLOR_ACCENT : CUI_TRANSPARENT) {}
                    cui_box(ui, .width = CUI_FILL) {
                        /* each item its own group: the selection moves at once, no highlight is left behind */
                        static const char *groups[LS_PAGE_COUNT] = { "p0", "p1", "p2", "p3", "p4", "p5", "p6" };
                        if (cui_nav_item(ui, LS_PAGE_NAMES[i], .icon = icons[i], .selected = st->page == i, .group = groups[i])) st->page = i;
                    }
                }
                cui_pop_id(ui);
            }
        }
        cui_scroll(ui, .id = "page", .width = CUI_FILL, .height = CUI_FILL, .fade_edges = true) {
            cui_column(ui, .width = CUI_FILL, .max_width = 760, .pad_x = 28, .pad_top = 24, .pad_bottom = 32, .gap = 14) {
                cui_column(ui, .gap = 4) {
                    cui_text(ui, LS_PAGE_NAMES[st->page], .font = ls__f(info, LS_TYPE_HEADING), .size = LS_TEXT_TITLE);
                    cui_text(ui, LS_PAGE_DESC[st->page], .font = ls__f(info, LS_TYPE_BODY), .size = LS_TEXT_BODY, .color = CUI_COLOR_TEXT_SECONDARY);
                }
                cui_push_id_int(ui, st->page);
                switch (st->page) {
                case LS_PAGE_GENERAL: ls__page_general(ui, info, st, s, out); break;
                case LS_PAGE_APPEARANCE: ls__page_appearance(ui, info, st, s, out); break;
                case LS_PAGE_BEHAVIOR: ls__page_behavior(ui, info, s, out); break;
                case LS_PAGE_CORRECTION: ls__page_correction(ui, info, s, out); break;
                case LS_PAGE_SHORTCUTS: ls__page_shortcuts(ui, info, st, s, out); break;
                case LS_PAGE_APPLICATIONS: ls__page_apps(ui, info, st, s, out); break;
                default: ls__page_about(ui, info, out); break;
                }
                cui_pop_id(ui);
            }
        }
    }
    out->recording = rec;
    /* CUI drops a navigation highlight only after its item has been unselected for
     * two frames; a page change therefore owes a few more frames even when nothing
     * else animates (otherwise a stale highlight stays on screen). */
    if (st->page != st->drawn_page) { st->drawn_page = st->page; st->settle = 3; }
    if (st->settle > 0) { st->settle--; cui_request_redraw(ui); }
}
