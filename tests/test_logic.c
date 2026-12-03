/* Unit tests for the platform-independent logic: labels, geometry, placement,
 * contrast and the startup command line. */
#include "ls_logic.h"
#include "ls_test.h"

#include <wchar.h>

static void labels(const ls_layout_info *in, int n, char out[][LS_LABEL_MAX]) { ls_make_labels(in, n, out); }

static int all_distinct(char l[][LS_LABEL_MAX], int n) {
    for (int i = 0; i < n; i++) for (int j = i + 1; j < n; j++) if (!strcmp(l[i], l[j])) return 0;
    return 1;
}

TEST(labels_single_language) {
    ls_layout_info in[] = { { "en", "US", 0x04090409 } };
    char l[1][LS_LABEL_MAX];
    labels(in, 1, l);
    CHECK_STR(l[0], "EN");
}

TEST(labels_two_languages) {
    ls_layout_info in[] = { { "en", "US", 0x04090409 }, { "fa", "IR", 0x04290429 } };
    char l[2][LS_LABEL_MAX];
    labels(in, 2, l);
    CHECK_STR(l[0], "EN");
    CHECK_STR(l[1], "FA");
}

TEST(labels_four_languages_keep_order) {
    ls_layout_info in[] = { { "en", "US", 1 }, { "fa", "IR", 2 }, { "de", "DE", 3 }, { "fr", "FR", 4 } };
    char l[4][LS_LABEL_MAX];
    labels(in, 4, l);
    CHECK_STR(l[0], "EN"); CHECK_STR(l[1], "FA"); CHECK_STR(l[2], "DE"); CHECK_STR(l[3], "FR");
}

TEST(labels_same_language_different_regions) {
    ls_layout_info in[] = { { "en", "US", 1 }, { "fa", "IR", 2 }, { "en", "GB", 3 } };
    char l[3][LS_LABEL_MAX];
    labels(in, 3, l);
    CHECK_STR(l[0], "EN-US"); CHECK_STR(l[1], "FA"); CHECK_STR(l[2], "EN-GB");
}

TEST(labels_same_language_same_region_are_numbered) {
    /* US and US-Dvorak: same language and region, different layouts */
    ls_layout_info in[] = { { "en", "US", 0x04090409 }, { "en", "US", 0xF0020409 } };
    char l[2][LS_LABEL_MAX];
    labels(in, 2, l);
    CHECK_STR(l[0], "EN1"); CHECK_STR(l[1], "EN2");
}

TEST(labels_mixed_duplicates_never_merge) {
    ls_layout_info in[] = { { "en", "US", 1 }, { "en", "US", 2 }, { "en", "GB", 3 }, { "fa", "IR", 4 }, { "fa", "IR", 5 } };
    char l[5][LS_LABEL_MAX];
    labels(in, 5, l);
    CHECK(all_distinct(l, 5));
    CHECK_STR(l[2], "EN-GB");
    CHECK_STR(l[3], "FA1"); CHECK_STR(l[4], "FA2");
}

TEST(labels_unknown_language) {
    ls_layout_info in[] = { { "", "", 1 }, { "", "", 2 } };
    char l[2][LS_LABEL_MAX];
    labels(in, 2, l);
    CHECK(all_distinct(l, 2));
}

TEST(open_two_segments_and_settings_is_208_dip) {
    float w[2] = { 20, 20 };
    ls_geometry g;
    ls_compute_geometry_ex(2, w, 1.0f, true, &g);
    CHECK_NEAR(g.width, 208, 0.01);
    CHECK_NEAR(g.height, 46, 0.01);
    CHECK_NEAR(g.segments[0].x, 7, 0.01);
    CHECK_NEAR(g.segments[1].x, 7 + 77 + 4, 0.01);
    CHECK_NEAR(g.segments[0].h, 32, 0.01);
    CHECK_NEAR(g.segments[0].y, 7, 0.01);
    CHECK(g.has_action);
    CHECK_NEAR(g.action.w, 32, 0.01);
    CHECK_NEAR(g.action.x + g.action.w + 7, 208, 0.01);
    CHECK_NEAR(g.action.y, 7, 0.01);
    ls_compute_geometry(2, w, &g);                    /* without the button */
    CHECK_NEAR(g.width, 7 + 77 + 4 + 77 + 7, 0.01);
    CHECK(!g.has_action);
}

TEST(open_grows_with_count_and_scale) {
    float w[4] = { 20, 20, 20, 20 };
    ls_geometry g1, g3, g4, gs;
    ls_compute_geometry_ex(1, w, 1.0f, true, &g1);
    ls_compute_geometry_ex(3, w, 1.0f, true, &g3);
    ls_compute_geometry_ex(4, w, 1.0f, true, &g4);
    CHECK_NEAR(g1.width, 7 + 77 + 4 + 32 + 7, 0.01);
    CHECK_NEAR(g4.width - g3.width, 81, 0.01);
    float ws[2] = { 30, 30 };                         /* labels measured at 1.5 x 14 */
    ls_compute_geometry_ex(2, ws, 1.5f, true, &gs);
    CHECK_NEAR(gs.width, 208 * 1.5f, 0.01);
    CHECK_NEAR(gs.height, 46 * 1.5f, 0.01);
    CHECK_NEAR(gs.radius, 23 * 1.5f, 0.01);
}

TEST(open_wide_label_widens_all_segments) {
    float w[2] = { 20, 52 };   /* "EN-US" at 14 DIP */
    ls_geometry g;
    ls_compute_geometry_ex(2, w, 1.0f, true, &g);
    CHECK_NEAR(g.segment_width, 52 + 28, 0.01);
    CHECK_NEAR(g.segments[0].w, g.segments[1].w, 0.001);
}

TEST(island_radii) {
    CHECK_NEAR(LS_OUTER_RADIUS_DIP * 2, LS_HEIGHT_DIP, 0.001);              /* fully round */
    CHECK_NEAR(LS_INNER_RADIUS_DIP * 2, LS_HEIGHT_DIP - 2 * LS_PADDING_DIP, 0.001);
    CHECK_NEAR(LS_COLLAPSED_RADIUS_DIP, LS_COLLAPSED_HEIGHT_DIP, 0.001);     /* compact idle: a semicircle */
    CHECK_NEAR(LS_COLLAPSED_RADIUS_DIP * 2, LS_COLLAPSED_WIDTH_DIP, 0.001);
    CHECK_NEAR(LS_TOP_MARGIN_DIP, 0, 0.0001);
}

TEST(idle_geometry) {
    ls_collapsed c;
    ls_compute_collapsed(16, &c);                         /* "EN" at 11 DIP */
    CHECK_NEAR(c.width, 38, 0.01);
    CHECK_NEAR(c.height, 19, 0.01);
    CHECK_NEAR(c.radius, 19, 0.01);                       /* flat top, semicircular bottom */
    CHECK_NEAR(c.pill.x, 0, 0.01);                        /* the accent is the indicator: no inset capsule */
    CHECK_NEAR(c.pill.w, 38, 0.01);
    CHECK_NEAR(c.pill.h, 19, 0.01);
    CHECK_NEAR(c.label.y + c.label.h / 2, 19 * LS_COLLAPSED_LABEL_Y, 0.01);
    ls_compute_collapsed(34, &c);                         /* "EN-US": grows to fit, curve clear of the label */
    CHECK(c.width > 38 && c.width >= 34 + 2 * LS_COLLAPSED_TEXT_PAD);
    float bottom = c.label.y + c.label.h / 2 + LS_COLLAPSED_CAP_RATIO * LS_COLLAPSED_FONT_DIP / 2;
    CHECK(ls_shape_half_width(c.width, c.height, c.radius, bottom) >= 34 / 2.0f + LS_COLLAPSED_TEXT_PAD - 0.01f);
    ls_compute_collapsed(0, &c);
    CHECK_NEAR(c.width, 38, 0.01);
    ls_compute_collapsed_ex(12, 0.75f, &c);
    CHECK_NEAR(c.width, 28.5f, 0.01);
    CHECK_NEAR(c.height, 14.25f, 0.01);
    /* at least half the area of the previous 68 x 26 DIP capsule is gone */
    ls_compute_collapsed(16, &c);
    CHECK(c.width * c.height <= 0.5f * 68 * 26);
}

TEST(island_shape_hit_test) {
    ls_rectf r = { 10, 0, 68, 26 };
    CHECK(ls_in_island_shape(r, 13, 44, 1));
    CHECK(ls_in_island_shape(r, 13, 10.5f, 0.5f));           /* top corners are square */
    CHECK(!ls_in_island_shape(r, 13, 10.5f, 25.5f));         /* lower corners round: outside */
    CHECK(!ls_in_island_shape(r, 13, 9, 5));
    CHECK(!ls_in_island_shape(r, 13, 44, 27));
}

TEST(geometry_empty) {
    ls_geometry g;
    ls_compute_geometry(0, NULL, &g);
    CHECK(g.count == 0);
    CHECK(g.width > 0);
    CHECK(ls_hit_segment(&g, 5, 5) == -1);
}

TEST(hit_testing) {
    float w[3] = { 20, 20, 20 };
    ls_geometry g;
    ls_compute_geometry_ex(3, w, 1.0f, true, &g);
    CHECK(ls_hit_segment(&g, 10, 23) == 0);
    CHECK(ls_hit_segment(&g, 1, 23) == 0);             /* outer padding */
    CHECK(ls_hit_segment(&g, 7 + 77 + 1.5f, 23) == 0); /* first half of the gap */
    CHECK(ls_hit_segment(&g, 7 + 77 + 2.5f, 23) == 1); /* second half */
    CHECK(ls_hit_segment(&g, g.segments[2].x + 5, 23) == 2);
    CHECK(ls_hit_segment(&g, g.action.x + 5, 23) == -1);   /* the settings button is not a segment */
    CHECK(ls_hit_segment(&g, g.width + 1, 23) == -1);
    CHECK(ls_hit_segment(&g, 10, -1) == -1);
}

TEST(dpi_scaling_levels) {
    unsigned dpis[] = { 96, 120, 144, 168, 192 };
    int heights[] = { 46, 58, 69, 81, 92 };
    int widths[] = { 208, 260, 312, 364, 416 };
    int idle[] = { 19, 24, 29, 33, 38 };
    for (int i = 0; i < 5; i++) {
        float s = ls_scale_for_dpi(dpis[i]);
        CHECK(ls_dip_to_px(LS_HEIGHT_DIP, s) == heights[i]);
        CHECK(ls_dip_to_px(208, s) == widths[i]);
        CHECK(ls_dip_to_px(LS_COLLAPSED_HEIGHT_DIP, s) == idle[i]);
    }
    CHECK_NEAR(ls_scale_for_dpi(0), 1.0, 0.0001);
}

TEST(placement_attached_to_top_center) {
    ls_recti work = { 0, 0, 1920, 1040 };
    int x, y;
    ls_place(work, 360, 1.0f, &x, &y);
    CHECK(x == (1920 - 360) / 2);
    CHECK(y == 0);
    ls_place(work, 540, 1.5f, &x, &y);
    CHECK(x == (1920 - 540) / 2);
    CHECK(y == 0);
}

TEST(placement_left_and_right) {
    ls_recti work = { 0, 0, 1920, 1040 };
    int x, y;
    ls_place_ex(work, 360, 1.0f, LS_POS_TOP_LEFT, &x, &y);
    CHECK(x == 24 && y == 0);
    ls_place_ex(work, 360, 1.0f, LS_POS_TOP_RIGHT, &x, &y);
    CHECK(x == 1920 - 24 - 360);
    ls_place_ex(work, 540, 1.5f, LS_POS_TOP_RIGHT, &x, &y);
    CHECK(x == 1920 - 36 - 540);
    ls_recti neg = { -2560, -200, 0, 1240 };
    ls_place_ex(neg, 720, 2.0f, LS_POS_TOP_LEFT, &x, &y);
    CHECK(x == -2560 + 48 && y == -200);
    ls_place_ex(neg, 720, 2.0f, LS_POS_TOP_RIGHT, &x, &y);
    CHECK(x == -48 - 720);
    ls_place_ex(neg, 720, 2.0f, LS_POS_TOP_CENTER, &x, &y);
    CHECK(x == -2560 + (2560 - 720) / 2);
    ls_recti small = { 100, 0, 400, 600 };                /* never outside the work area */
    ls_place_ex(small, 290, 1.0f, LS_POS_TOP_RIGHT, &x, &y);
    CHECK(x >= 100 && x + 290 <= 400);
}

TEST(placement_negative_coordinates) {
    ls_recti left = { -2560, -200, 0, 1240 };   /* monitor left of and above the primary */
    int x, y;
    ls_place(left, 324, 2.0f, &x, &y);
    CHECK(x == -2560 + (2560 - 324) / 2);
    CHECK(y == -200);
}

TEST(placement_respects_work_area_top) {
    ls_recti work = { 0, 48, 1920, 1080 };      /* taskbar at the top */
    int x, y;
    ls_place(work, 162, 1.25f, &x, &y);
    CHECK(y == 48);
}

TEST(placement_wider_than_work_area) {
    ls_recti work = { 100, 0, 200, 600 };
    int x, y;
    ls_place(work, 300, 1.0f, &x, &y);
    CHECK(x == 100);
}

/* ---- interaction state machine ---- */

typedef struct sim { ls_island s; ls_island_input in; } sim;

static void sim_init(sim *m) {
    ls_island_init(&m->s);
    memset(&m->in, 0, sizeof m->in);
    m->in.visible = true;
    ls_interaction_defaults(&m->in.cfg);
}

static ls_island_output sim_at(sim *m, double now) {
    m->in.now = now;
    ls_island_output o = ls_island_step(&m->s, &m->in);
    m->in.open_request = false;
    return o;
}

TEST(defaults) {
    ls_interaction_config c;
    ls_interaction_defaults(&c);
    CHECK(c.method == LS_ACTIVATE_DELAYED);
    CHECK_NEAR(c.hover_delay, 0.45, 0.0001);
    CHECK_NEAR(c.collapse_delay, 0.25, 0.0001);
    CHECK(c.click_through && c.drag_protection);
}

TEST(delayed_hover_opens_after_dwell_and_collapses_after_delay) {
    sim m;
    sim_init(&m);
    ls_island_output o = sim_at(&m, 0.0);
    CHECK(o.state == LS_ISLAND_IDLE && o.target == 0.0f && !o.interactive && o.wake_after < 0);
    m.in.pointer_in_idle = m.in.pointer_in_island = true;
    o = sim_at(&m, 1.0);
    CHECK(o.state == LS_ISLAND_HOVER_PENDING && !o.interactive);
    CHECK_NEAR(o.wake_after, 0.45, 0.001);
    o = sim_at(&m, 1.3);
    CHECK(o.state == LS_ISLAND_HOVER_PENDING && o.target == 0.0f);
    o = sim_at(&m, 1.45);
    CHECK(o.state == LS_ISLAND_EXPANDING && o.target == 1.0f && o.interactive);
    m.in.progress = 1.0f;
    o = sim_at(&m, 1.7);
    CHECK(o.state == LS_ISLAND_INTERACTIVE);
    m.in.pointer_in_idle = m.in.pointer_in_island = false;
    o = sim_at(&m, 2.0);                        /* left: held open, input released */
    CHECK(o.state == LS_ISLAND_COLLAPSE_PENDING && o.target == 1.0f && !o.interactive);
    CHECK_NEAR(o.wake_after, 0.25, 0.001);
    o = sim_at(&m, 2.26);
    CHECK(o.state == LS_ISLAND_COLLAPSING && o.target == 0.0f && o.wake_after < 0);
    m.in.progress = 0.0f;
    o = sim_at(&m, 2.6);
    CHECK(o.state == LS_ISLAND_IDLE);
}

TEST(quick_pass_and_dwell_never_accumulate) {
    sim m;
    sim_init(&m);
    m.in.pointer_in_idle = true;
    sim_at(&m, 0.0);
    sim_at(&m, 0.3);
    m.in.pointer_in_idle = false;
    sim_at(&m, 0.35);
    m.in.pointer_in_idle = true;
    ls_island_output o = sim_at(&m, 0.4);
    CHECK(o.target == 0.0f);
    o = sim_at(&m, 0.7);                        /* 0.3 + 0.3 would be 0.6: no */
    CHECK(o.target == 0.0f && o.state == LS_ISLAND_HOVER_PENDING);
    o = sim_at(&m, 0.85);
    CHECK(o.target == 1.0f);
}

TEST(press_cancels_and_needs_fresh_visit) {
    sim m;
    sim_init(&m);
    m.in.pointer_in_idle = true;
    sim_at(&m, 0.0);
    m.in.buttons = true;
    ls_island_output o = sim_at(&m, 0.2);
    CHECK(o.target == 0.0f && !o.interactive);
    m.in.buttons = false;
    o = sim_at(&m, 0.3);
    o = sim_at(&m, 2.0);
    CHECK(o.target == 0.0f);                    /* the visit is spent */
    m.in.pointer_in_idle = false;
    sim_at(&m, 2.1);
    m.in.pointer_in_idle = true;
    sim_at(&m, 2.2);
    o = sim_at(&m, 2.7);
    CHECK(o.target == 1.0f && o.interactive);
}

TEST(no_drag_protection_still_waits_for_release) {
    sim m;
    sim_init(&m);
    m.in.cfg.drag_protection = false;
    m.in.pointer_in_idle = true;
    m.in.buttons = true;
    ls_island_output o = sim_at(&m, 0.0);
    o = sim_at(&m, 1.0);
    CHECK(o.target == 0.0f && !o.interactive);
    m.in.buttons = false;
    o = sim_at(&m, 1.1);
    CHECK(o.state == LS_ISLAND_HOVER_PENDING);
    o = sim_at(&m, 1.56);
    CHECK(o.target == 1.0f);
}

TEST(ownership_frozen_while_a_button_is_held) {
    sim m;
    sim_init(&m);
    m.in.cfg.method = LS_ACTIVATE_INSTANT;
    m.in.pointer_in_idle = m.in.pointer_in_island = true;
    ls_island_output o = sim_at(&m, 0.0);
    CHECK(o.interactive);
    m.in.buttons = true;                        /* press on a segment */
    sim_at(&m, 0.1);
    m.in.pointer_in_idle = m.in.pointer_in_island = false;   /* dragged out */
    o = sim_at(&m, 1.0);
    CHECK(o.interactive && o.target == 1.0f);   /* CSL's gesture: kept */
    m.in.buttons = false;
    o = sim_at(&m, 1.1);
    CHECK(!o.interactive);
    /* the other way: a press that started outside never makes the island take input mid-gesture */
    sim n;
    sim_init(&n);
    n.in.cfg.method = LS_ACTIVATE_SHORTCUT;
    n.in.buttons = true;
    sim_at(&n, 0.0);
    n.in.open_request = true;                   /* shortcut while a drag is in progress */
    o = sim_at(&n, 0.1);
    CHECK(o.target == 1.0f && !o.interactive);
    n.in.buttons = false;
    o = sim_at(&n, 0.2);
    CHECK(o.interactive);
}

TEST(instant_alt_and_shortcut_policies) {
    sim m;
    sim_init(&m);
    m.in.cfg.method = LS_ACTIVATE_INSTANT;
    m.in.pointer_in_idle = true;
    CHECK(sim_at(&m, 0.0).target == 1.0f);
    sim a;
    sim_init(&a);
    a.in.cfg.method = LS_ACTIVATE_ALT;
    a.in.pointer_in_idle = true;
    CHECK(sim_at(&a, 0.0).target == 0.0f);
    CHECK(sim_at(&a, 2.0).target == 0.0f);
    a.in.alt = true;
    CHECK(sim_at(&a, 2.1).target == 1.0f);
    sim k;
    sim_init(&k);
    k.in.cfg.method = LS_ACTIVATE_SHORTCUT;
    k.in.pointer_in_idle = true;
    CHECK(sim_at(&k, 0.0).target == 0.0f);
    CHECK(sim_at(&k, 5.0).target == 0.0f);
    k.in.pointer_in_idle = false;
    k.in.open_request = true;
    ls_island_output o = sim_at(&k, 6.0);
    CHECK(o.target == 1.0f && o.interactive);
    o = sim_at(&k, 8.0);
    CHECK(o.target == 1.0f);                    /* waits for the pointer */
    o = sim_at(&k, 6.0 + LS_SHORTCUT_GRACE + 0.01);
    CHECK(o.target == 0.0f);                    /* never pointed at: closes */
    k.in.open_request = true;
    sim_at(&k, 20.0);
    k.in.open_request = true;                   /* pressed again: toggles closed */
    CHECK(sim_at(&k, 20.5).target == 0.0f);
}

TEST(click_through_off_keeps_idle_island_interactive) {
    sim m;
    sim_init(&m);
    m.in.cfg.click_through = false;
    ls_island_output o = sim_at(&m, 0.0);
    CHECK(o.state == LS_ISLAND_IDLE && o.interactive && o.target == 0.0f);
}

TEST(hidden_suggestion_and_feedback_states) {
    sim m;
    sim_init(&m);
    m.in.visible = false;
    ls_island_output o = sim_at(&m, 0.0);
    CHECK(o.state == LS_ISLAND_HIDDEN && !o.interactive);
    m.in.visible = true; m.in.suggestion = true;
    o = sim_at(&m, 1.0);
    CHECK(o.state == LS_ISLAND_SUGGESTION && o.target == 1.0f && o.interactive);
    m.in.suggestion = false; m.in.feedback = true;
    o = sim_at(&m, 1.1);
    CHECK(o.state == LS_ISLAND_FEEDBACK && !o.interactive);
    m.in.feedback = false;
    m.in.progress = 0.0f;
    o = sim_at(&m, 1.2);
    CHECK(o.state == LS_ISLAND_IDLE && o.target == 0.0f);
    CHECK(strcmp(ls_island_state_name(LS_ISLAND_HOVER_PENDING), "HOVER_PENDING") == 0);
    CHECK(strcmp(ls_island_state_name(LS_ISLAND_COLLAPSE_PENDING), "COLLAPSE_PENDING") == 0);
}

TEST(font_metric_parsing_rejects_garbage) {
    unsigned char junk[64];
    memset(junk, 0xAB, sizeof junk);
    CHECK(ls_font_cap_ratio(junk, sizeof junk) == 0.0f);
    CHECK(ls_font_cap_ratio(NULL, 0) == 0.0f);
    CHECK(ls_font_ascent_ratio(junk, 5) == 0.0f);
}

/* ---- settings model ---- */

#include "ls_settings.h"

TEST(settings_defaults_match_the_spec) {
    ls_settings s;
    ls_settings_defaults(&s);
    CHECK(s.version == LS_SETTINGS_VERSION);
    CHECK(s.island_visibility == LS_VIS_ALWAYS && s.scale_pct == 100 && s.idle_opacity == 65 && s.active_opacity == 97);
    CHECK(s.island_last_visible == LS_VIS_ALWAYS);
    CHECK(s.lang_feedback && !s.lang_feedback_hidden && s.hide_fullscreen);   /* Phase 05 defaults */
    CHECK(s.theme == LS_THEME_SYSTEM && s.position == LS_POS_TOP_CENTER);
    CHECK(s.activation == LS_ACTIVATE_DELAYED && s.hover_delay_ms == 450 && s.collapse_delay_ms == 250);
    CHECK(s.click_through && s.drag_protection && s.animations && s.anim_ms == 180 && s.feedback);
    CHECK(s.quiet == LS_QUIET_OFF);
    CHECK(s.smart_mode == 0);                          /* new install: off */
    CHECK(s.suggest_delay_ms == 700 && s.trailing_space);
    char b[48];
    const char *want[LS_SC_COUNT] = { "Ctrl+Alt+Space", "Ctrl+Alt+Backspace", "Ctrl+Alt+I", "Ctrl+Alt+Enter",
                                      "Ctrl+Alt+Escape", "Ctrl+Alt+O", "Ctrl+Alt+H" };
    for (int i = 0; i < LS_SC_COUNT; i++) {
        CHECK(!strcmp(ls_hotkey_format(s.shortcuts[i], b, sizeof b), want[i]));
        CHECK(ls_shortcut_check(&s, (ls_shortcut_action)i, s.shortcuts[i]) == LS_SC_OK);
    }
    CHECK(ls_settings_validate(&s, false) == 0);       /* defaults are valid as they are */
}

TEST(settings_validation_clamps_snaps_and_locks_automatic) {
    ls_settings s;
    ls_settings_defaults(&s);
    s.scale_pct = 300; s.idle_opacity = 10; s.active_opacity = 50; s.theme = 9; s.position = -1;
    s.activation = 7; s.hover_delay_ms = 473; s.collapse_delay_ms = -5; s.anim_ms = 1000; s.quiet = 5;
    s.smart_mode = 2; s.suggest_delay_ms = 760;
    CHECK(ls_settings_validate(&s, false) > 0);
    CHECK(s.scale_pct == 150 && s.idle_opacity == 35 && s.active_opacity == 65);
    CHECK(s.theme == LS_THEME_SYSTEM && s.position == LS_POS_TOP_CENTER && s.activation == LS_ACTIVATE_DELAYED);
    CHECK(s.hover_delay_ms == 450 || s.hover_delay_ms == 500);
    CHECK(s.hover_delay_ms % 50 == 0 && s.collapse_delay_ms == 0 && s.anim_ms == 400 && s.quiet == LS_QUIET_OFF);
    CHECK(s.smart_mode == 1);                          /* locked Automatic never survives */
    CHECK(s.suggest_delay_ms == 800);
    s.smart_mode = 2;
    ls_settings_validate(&s, true);
    CHECK(s.smart_mode == 2);                          /* only once its gate passes */
    s.scale_pct = 77;
    ls_settings_validate(&s, false);
    CHECK(s.scale_pct == 75);
}

TEST(shortcut_rules) {
    ls_settings s;
    ls_settings_defaults(&s);
    ls_hotkey k;
    CHECK(ls_hotkey_parse("ctrl+alt+k", &k) && k.vk == 'K' && k.mods == (LS_MOD_CONTROL | LS_MOD_ALT));
    CHECK(ls_shortcut_check(&s, LS_SC_MANUAL, k) == LS_SC_OK);
    CHECK(ls_hotkey_parse("Enter", &k) && ls_shortcut_check(&s, LS_SC_ACCEPT, k) == LS_SC_ERR_NEEDS_MODIFIER);   /* bare Enter */
    CHECK(ls_hotkey_parse("Space", &k) && ls_shortcut_check(&s, LS_SC_MANUAL, k) == LS_SC_ERR_NEEDS_MODIFIER);
    CHECK(ls_hotkey_parse("Escape", &k) && ls_shortcut_check(&s, LS_SC_DISMISS, k) == LS_SC_ERR_NEEDS_MODIFIER);
    CHECK(ls_hotkey_parse("Shift+A", &k) && ls_shortcut_check(&s, LS_SC_MANUAL, k) == LS_SC_ERR_NEEDS_MODIFIER);
    CHECK(ls_hotkey_parse("Win+Ctrl+A", &k) && ls_shortcut_check(&s, LS_SC_MANUAL, k) == LS_SC_ERR_WINDOWS_KEY);
    CHECK(ls_hotkey_parse("Alt+Tab", &k) && ls_shortcut_check(&s, LS_SC_MANUAL, k) == LS_SC_ERR_RESERVED);
    CHECK(ls_hotkey_parse("Alt+F4", &k) && ls_shortcut_check(&s, LS_SC_MANUAL, k) == LS_SC_ERR_RESERVED);
    CHECK(ls_hotkey_parse("Ctrl+Escape", &k) && ls_shortcut_check(&s, LS_SC_MANUAL, k) == LS_SC_ERR_RESERVED);
    CHECK(ls_hotkey_parse("Ctrl+Shift+Escape", &k) && ls_shortcut_check(&s, LS_SC_MANUAL, k) == LS_SC_ERR_RESERVED);
    CHECK(ls_hotkey_parse("Ctrl+Alt+Delete", &k) && ls_shortcut_check(&s, LS_SC_MANUAL, k) == LS_SC_ERR_RESERVED);
    CHECK(ls_hotkey_parse("Ctrl+C", &k) && ls_shortcut_check(&s, LS_SC_MANUAL, k) == LS_SC_ERR_RESERVED);
    CHECK(ls_hotkey_parse("Alt+F", &k) && ls_shortcut_check(&s, LS_SC_MANUAL, k) == LS_SC_ERR_RESERVED);
    CHECK(ls_hotkey_parse("Ctrl+Alt+H", &k) && ls_shortcut_check(&s, LS_SC_MANUAL, k) == LS_SC_ERR_DUPLICATE);
    CHECK(ls_shortcut_check(&s, LS_SC_VISIBILITY, k) == LS_SC_OK);   /* its own is fine */
    CHECK(ls_hotkey_parse("Ctrl+F9", &k) && ls_shortcut_check(&s, LS_SC_MANUAL, k) == LS_SC_OK);
    CHECK(!ls_hotkey_parse("Ctrl+Alt+", &k));
    CHECK(!ls_hotkey_parse("Hyper+X", &k));
    CHECK(!ls_hotkey_parse("Ctrl+Alt+F25", &k));
    char b[48];
    for (int i = 0; i < LS_SC_COUNT; i++) {
        ls_hotkey r;
        CHECK(ls_hotkey_parse(ls_hotkey_format(s.shortcuts[i], b, sizeof b), &r) && ls_hotkey_equal(r, s.shortcuts[i]));
    }
    /* validation repairs duplicates and invalid entries */
    s.shortcuts[LS_SC_UNDO] = s.shortcuts[LS_SC_MANUAL];
    s.shortcuts[LS_SC_SETTINGS].mods = 0;
    ls_settings_validate(&s, false);
    CHECK(!strcmp(ls_hotkey_format(s.shortcuts[LS_SC_UNDO], b, sizeof b), "Ctrl+Alt+Backspace"));
    CHECK(!strcmp(ls_hotkey_format(s.shortcuts[LS_SC_SETTINGS], b, sizeof b), "Ctrl+Alt+O"));
    for (int i = 0; i < LS_SC_COUNT; i++) CHECK(s.shortcuts[i].vk != 0);   /* no action left without one */
}

TEST(settings_ini_round_trip) {
    ls_settings s, r;
    ls_settings_defaults(&s);
    s.scale_pct = 125; s.idle_opacity = 50; s.theme = LS_THEME_DARK; s.position = LS_POS_TOP_RIGHT;
    s.activation = LS_ACTIVATE_ALT; s.hover_delay_ms = 800; s.click_through = false; s.anim_ms = 250;
    s.quiet = LS_QUIET_UNTIL; s.quiet_until = 1900000000; s.smart_mode = 1; s.trailing_space = false;
    ls_settings_set_visibility(&s, LS_VIS_SUGGESTIONS);
    s.lang_feedback = false; s.lang_feedback_hidden = true; s.hide_fullscreen = false;
    ls_hotkey_parse("Ctrl+Shift+F7", &s.shortcuts[LS_SC_MANUAL]);
    CHECK(ls_settings_add_app(&s, "Notepad.EXE"));
    CHECK(ls_settings_add_app(&s, "code.exe"));
    CHECK(!ls_settings_add_app(&s, "notepad.exe"));        /* duplicate */
    CHECK(!ls_settings_add_app(&s, "C:\\x\\a.exe"));       /* paths are not identities */
    CHECK(!ls_settings_add_app(&s, "notepad"));
    char ini[4096];
    size_t n = ls_settings_to_ini(&s, ini, sizeof ini);
    CHECK(n > 0);
    CHECK(strstr(ini, "shortcut_manual=Ctrl+Shift+F7") != NULL);
    CHECK(strstr(ini, "exclude=notepad.exe") != NULL);
    ls_settings_defaults(&r);
    ls_ini_result res = ls_settings_from_ini(&r, ini, n);
    CHECK(res.recognized && res.version == LS_SETTINGS_VERSION && res.unknown_keys == 0 && res.bad_values == 0);
    CHECK(!res.migrated_visibility);
    CHECK(ls_settings_validate(&r, false) == 0);
    CHECK(memcmp(&r, &s, sizeof s) == 0);
    CHECK(ls_settings_to_ini(&s, ini, 64) == 0);           /* does not fit: nothing half written */
}

TEST(settings_ini_malformed_and_unknown) {
    const char *t = "\xEF\xBB\xBF; comment\n[CSL]\nversion=1\nscale_percent=abc\nidle_opacity=55\nfuture_key=7\n"
                    "theme = 2 \nshow_island=5\nshortcut_undo=Ctrl+Win+X\nno equals here\n[Other]\nx=1\n"
                    "[Applications]\nexclude=Word.exe\nexclude=../bad\n";
    ls_settings s;
    ls_settings_defaults(&s);
    ls_ini_result r = ls_settings_from_ini(&s, t, strlen(t));
    CHECK(r.recognized);
    CHECK(r.unknown_keys == 2);                            /* future_key, [Other] x */
    CHECK(r.bad_values == 4);                              /* scale, show_island, no '=', ../bad */
    ls_settings_validate(&s, false);
    CHECK(s.scale_pct == 100 && s.idle_opacity == 55 && s.theme == LS_THEME_DARK && s.island_visibility == LS_VIS_ALWAYS);
    CHECK(!r.migrated_visibility);                         /* an invalid old value migrates nothing */
    char b[48];
    CHECK(!strcmp(ls_hotkey_format(s.shortcuts[LS_SC_UNDO], b, sizeof b), "Ctrl+Alt+Backspace"));   /* invalid: default */
    CHECK(s.app_count == 1 && !strcmp(s.apps[0], "word.exe"));
    /* garbage: not recognized, defaults stand */
    ls_settings g;
    ls_settings_defaults(&g);
    const char junk[] = "\x01\x02 binary \xff\xfe garbage";
    ls_ini_result jr = ls_settings_from_ini(&g, junk, sizeof junk - 1);
    CHECK(!jr.recognized);
    ls_settings d;
    ls_settings_defaults(&d);
    ls_settings_validate(&g, false);
    CHECK(memcmp(&g, &d, sizeof d) == 0);
    /* a very long line is skipped, not overflowed */
    static char longline[2000];
    memset(longline, 'a', sizeof longline - 1);
    longline[sizeof longline - 1] = 0;
    ls_settings_from_ini(&g, longline, sizeof longline - 1);
}

TEST(quiet_mode) {
    ls_settings s;
    ls_settings_defaults(&s);
    CHECK(!ls_quiet_active(&s, 100));
    s.quiet = LS_QUIET_UNTIL; s.quiet_until = 1000;
    CHECK(ls_quiet_active(&s, 999));
    CHECK(!ls_quiet_expire(&s, 999));
    CHECK(ls_quiet_expire(&s, 1000) && s.quiet == LS_QUIET_OFF && !ls_quiet_active(&s, 1000));
    s.quiet = LS_QUIET_MANUAL;
    CHECK(ls_quiet_active(&s, (int64_t)1000000000000LL) && !ls_quiet_expire(&s, (int64_t)1000000000000LL));
}

TEST(contrast_text_choice) {
    ls_rgb white = { 255, 255, 255 }, black = { 0, 0, 0 };
    CHECK_NEAR(ls_contrast(white, black), 21.0, 0.01);
    CHECK_NEAR(ls_contrast(white, white), 1.0, 0.001);
    ls_rgb dark_blue = { 0, 90, 158 }, light_blue = { 153, 235, 255 }, yellow = { 255, 185, 0 }, purple = { 107, 0, 143 };
    CHECK(ls_text_on(dark_blue).r == 255);
    CHECK(ls_text_on(light_blue).r == 0);
    CHECK(ls_text_on(yellow).r == 0);
    CHECK(ls_text_on(purple).r == 255);
    /* whichever is picked meets WCAG AA for large/bold UI text (3:1) on any accent */
    for (int r = 0; r < 256; r += 51) for (int g = 0; g < 256; g += 51) for (int b = 0; b < 256; b += 51) {
        ls_rgb c = { (uint8_t)r, (uint8_t)g, (uint8_t)b };
        CHECK(ls_contrast(c, ls_text_on(c)) >= 4.5f);
    }
}

TEST(startup_command_quotes_paths_with_spaces) {
    wchar_t out[64];
    CHECK(ls_startup_command(L"C:\\Program Files\\Lang Switch\\LangSwitch.exe", out, 64));
    CHECK(wcscmp(out, L"\"C:\\Program Files\\Lang Switch\\LangSwitch.exe\"") == 0);
    CHECK(!ls_startup_command(L"", out, 64));
    CHECK(!ls_startup_command(L"C:\\a\"b.exe", out, 64));
    CHECK(!ls_startup_command(L"C:\\very\\long\\path.exe", out, 8));
}

/* ---- Phase 05: visibility, fullscreen, language feedback, title bar ---- */

TEST(compact_geometry_scales_and_keeps_labels_clear) {
    float ks[] = { 0.75f, 1.0f, 1.25f, 1.5f };
    float labels[] = { 0, 14, 16, 22, 34, 48 };              /* FA, EN, ..., EN-US, a long label */
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 6; j++) {
            ls_collapsed c;
            float k = ks[i], lw = labels[j] * k, cap = 0.7f * 11.0f * k;
            ls_compute_compact(lw, cap, k, &c);
            CHECK_NEAR(c.height, 19 * k, 0.001);
            CHECK_NEAR(c.radius, 19 * k, 0.001);
            CHECK(c.width >= 38 * k - 0.001f);
            float mid = c.label.y + c.label.h / 2;
            CHECK_NEAR(mid, LS_COLLAPSED_LABEL_Y * 19 * k, 0.001);
            /* the cap box sits inside the shape with the padding at every depth */
            for (float y = mid - cap / 2; y <= mid + cap / 2; y += 0.25f)
                CHECK(ls_shape_half_width(c.width, c.height, c.radius, y) >= lw / 2 + LS_COLLAPSED_TEXT_PAD * k - 0.01f);
            CHECK(mid - cap / 2 > 0 && mid + cap / 2 < c.height);   /* within the flat top and the bottom */
        }
    /* the shape function agrees with the hit test that builds the region */
    ls_rectf r = { 0, 0, 38, 19 };
    for (float y = 0.5f; y < 19; y += 1.0f) {
        float hw = ls_shape_half_width(38, 19, 19, y);
        CHECK(ls_in_island_shape(r, 19, 19 - hw + 0.2f, y));
        CHECK(!ls_in_island_shape(r, 19, 19 - hw - 0.3f, y));
    }
    CHECK_NEAR(ls_shape_half_width(38, 19, 19, 0), 19, 0.001);   /* full width at the top edge */
    CHECK(ls_shape_half_width(38, 19, 19, 18.9f) < 2.0f);       /* round at the bottom */
}

TEST(compact_geometry_at_every_dpi) {
    unsigned dpis[] = { 96, 120, 144, 168, 192 };
    int w[] = { 38, 48, 57, 67, 76 }, h[] = { 19, 24, 29, 33, 38 };
    for (int i = 0; i < 5; i++) {
        float s = ls_scale_for_dpi(dpis[i]);
        CHECK(ls_dip_to_px(LS_COLLAPSED_WIDTH_DIP, s) == w[i]);
        CHECK(ls_dip_to_px(LS_COLLAPSED_HEIGHT_DIP, s) == h[i]);
        CHECK(ls_dip_to_px(LS_COLLAPSED_RADIUS_DIP, s) == h[i]);
    }
    ls_recti work = { 0, 0, 1920, 1040 };
    int x, y;
    ls_place_ex(work, 38, 1.0f, LS_POS_TOP_CENTER, &x, &y);
    CHECK(y == 0);                                       /* zero top offset */
}

TEST(visibility_migration_from_version_1) {
    const char *shown = "[CSL]\nversion=1\nshow_island=1\n", *hidden = "[CSL]\nversion=1\nshow_island=0\n";
    const char *both = "[CSL]\nversion=2\nshow_island=0\nisland_visibility=1\n";
    ls_settings s;
    ls_settings_defaults(&s);
    ls_ini_result r = ls_settings_from_ini(&s, shown, strlen(shown));
    CHECK(r.recognized && r.migrated_visibility && r.bad_values == 0);
    CHECK(ls_settings_validate(&s, false) == 0);             /* nothing else to repair */
    CHECK(s.island_visibility == LS_VIS_ALWAYS && s.version == LS_SETTINGS_VERSION);
    ls_settings_defaults(&s);
    r = ls_settings_from_ini(&s, hidden, strlen(hidden));
    ls_settings_validate(&s, false);
    CHECK(r.migrated_visibility && s.island_visibility == LS_VIS_HIDDEN);
    CHECK(s.island_last_visible == LS_VIS_ALWAYS);          /* showing it again restores Always visible */
    ls_settings_defaults(&s);
    r = ls_settings_from_ini(&s, both, strlen(both));
    ls_settings_validate(&s, false);
    CHECK(!r.migrated_visibility && s.island_visibility == LS_VIS_SUGGESTIONS);   /* the new key wins */
    CHECK(ls_visibility_from_legacy(true) == LS_VIS_ALWAYS && ls_visibility_from_legacy(false) == LS_VIS_HIDDEN);
    /* the file written now carries the new key only */
    char ini[4096];
    CHECK(ls_settings_to_ini(&s, ini, sizeof ini) > 0);
    CHECK(strstr(ini, "island_visibility=1") != NULL && strstr(ini, "show_island") == NULL);
    CHECK(strstr(ini, "version=2") != NULL);
    CHECK(strstr(ini, "language_feedback=1") && strstr(ini, "language_feedback_hidden=0") && strstr(ini, "hide_in_fullscreen=1"));
    /* out-of-range modes are repaired */
    s.island_visibility = 7; s.island_last_visible = LS_VIS_HIDDEN;
    CHECK(ls_settings_validate(&s, false) > 0);
    CHECK(s.island_visibility == LS_VIS_ALWAYS && s.island_last_visible == LS_VIS_ALWAYS);
}

TEST(visibility_toggle_keeps_the_preferred_mode) {
    ls_settings s;
    ls_settings_defaults(&s);
    ls_settings_set_visibility(&s, LS_VIS_SUGGESTIONS);
    ls_settings_toggle_visibility(&s);                       /* tray click / Ctrl+Alt+H */
    CHECK(s.island_visibility == LS_VIS_HIDDEN && s.island_last_visible == LS_VIS_SUGGESTIONS);
    CHECK(ls_settings_validate(&s, false) == 0);
    ls_settings_toggle_visibility(&s);
    CHECK(s.island_visibility == LS_VIS_SUGGESTIONS);        /* not flattened to Always visible */
    ls_settings_set_visibility(&s, LS_VIS_ALWAYS);
    ls_settings_toggle_visibility(&s);
    ls_settings_toggle_visibility(&s);
    CHECK(s.island_visibility == LS_VIS_ALWAYS);
    ls_settings_set_visibility(&s, 9);                       /* invalid: ignored */
    CHECK(s.island_visibility == LS_VIS_ALWAYS);
    /* persisted across a save and load */
    ls_settings_set_visibility(&s, LS_VIS_SUGGESTIONS);
    ls_settings_toggle_visibility(&s);
    char ini[4096];
    size_t n = ls_settings_to_ini(&s, ini, sizeof ini);
    ls_settings r;
    ls_settings_defaults(&r);
    ls_settings_from_ini(&r, ini, n);
    CHECK(ls_settings_validate(&r, false) == 0);
    CHECK(r.island_visibility == LS_VIS_HIDDEN && r.island_last_visible == LS_VIS_SUGGESTIONS);
    ls_settings_toggle_visibility(&r);
    CHECK(r.island_visibility == LS_VIS_SUGGESTIONS);
    /* reset: defaults */
    ls_settings_defaults(&r);
    CHECK(r.island_visibility == LS_VIS_ALWAYS && r.lang_feedback && !r.lang_feedback_hidden && r.hide_fullscreen);
    CHECK(!strcmp(ls_visibility_name(LS_VIS_SUGGESTIONS), "Suggestions only"));
}

static ls_presence presence(ls_visibility mode, bool fullscreen, bool notice, bool reveal, bool flash) {
    ls_presence_input in = { mode, fullscreen, notice, reveal, flash };
    return ls_presence_decide(&in);
}

TEST(presence_by_visibility_mode) {
    ls_presence p = presence(LS_VIS_ALWAYS, false, false, false, false);
    CHECK(p.window && p.indicator && p.hover && p.notices && p.smart && p.layout_feedback);
    /* Suggestions only, nothing pending: no window at all (nothing invisible can take input), no hover polling */
    p = presence(LS_VIS_SUGGESTIONS, false, false, false, false);
    CHECK(!p.window && !p.indicator && !p.hover);
    CHECK(p.smart && p.notices && p.layout_feedback);        /* observation follows the correction mode */
    /* ... a suggestion: the surface, still no ordinary indicator or hover */
    p = presence(LS_VIS_SUGGESTIONS, false, true, false, false);
    CHECK(p.window && !p.indicator && !p.hover && p.notices);
    /* ... a brief language display: the compact indicator, no hover */
    p = presence(LS_VIS_SUGGESTIONS, false, false, false, true);
    CHECK(p.window && p.indicator && !p.hover);
    p = presence(LS_VIS_SUGGESTIONS, false, true, false, true);
    CHECK(p.window && !p.indicator);                         /* a suggestion takes priority */
    /* Hidden: nothing, smart suggestions suspended */
    p = presence(LS_VIS_HIDDEN, false, true, false, true);
    CHECK(!p.window && !p.indicator && !p.notices && !p.smart && !p.layout_feedback);
    /* the Open Dynamic Island shortcut reveals the island in any mode, temporarily */
    for (int m = 0; m < LS_VIS_COUNT; m++) {
        p = presence((ls_visibility)m, false, false, true, false);
        CHECK(p.window && p.indicator && p.hover);
        CHECK(p.smart == (m != LS_VIS_HIDDEN));
    }
    /* invalid mode: treated as the default */
    p = presence((ls_visibility)9, false, false, false, false);
    CHECK(p.window && p.indicator);
}

TEST(presence_in_fullscreen) {
    for (int m = 0; m < LS_VIS_COUNT; m++) {
        ls_presence p = presence((ls_visibility)m, true, true, false, true);
        CHECK(!p.window && !p.indicator && !p.hover && !p.notices && !p.smart && !p.layout_feedback);
    }
    /* an explicit reveal still works, but nothing is observed behind fullscreen content */
    ls_presence p = presence(LS_VIS_ALWAYS, true, false, true, false);
    CHECK(p.window && !p.smart);
}

static ls_fullscreen_probe probe_on(ls_recti mon, ls_recti work, ls_recti win, bool maximized, bool caption, int shell) {
    ls_fullscreen_probe p;
    memset(&p, 0, sizeof p);
    p.has_window = true;
    p.monitor = mon; p.work = work; p.window = win;
    p.maximized = maximized; p.caption = caption; p.shell_state = shell;
    return p;
}

TEST(fullscreen_detection_and_maximized_distinction) {
    ls_recti mon = { 0, 0, 1920, 1080 }, work = { 0, 0, 1920, 1040 };
    /* borderless fullscreen (browser video, player, game, presentation) */
    ls_fullscreen_probe p = probe_on(mon, work, mon, false, false, LS_QUNS_BUSY);
    CHECK(ls_fullscreen_detect(&p));
    p.shell_state = LS_QUNS_ACCEPTS;                         /* geometry decides even when the shell disagrees */
    CHECK(ls_fullscreen_detect(&p));
    p.shell_state = LS_QUNS_UNKNOWN;                         /* the shell query failed */
    CHECK(ls_fullscreen_detect(&p));
    /* larger than the monitor (exclusive mode, borders off screen) */
    p = probe_on(mon, work, (ls_recti){ -1, -1, 1921, 1081 }, false, false, LS_QUNS_D3D_FULLSCREEN);
    CHECK(ls_fullscreen_detect(&p));
    /* an ordinary maximized window: the work area plus its borders, not the taskbar */
    p = probe_on(mon, work, (ls_recti){ -8, -8, 1928, 1048 }, true, true, LS_QUNS_ACCEPTS);
    CHECK(!ls_fullscreen_detect(&p));
    p.shell_state = LS_QUNS_BUSY;                            /* the shell alone never decides */
    CHECK(!ls_fullscreen_detect(&p));
    /* maximized with an auto-hidden taskbar covers the monitor: still a desktop window */
    p = probe_on(mon, mon, (ls_recti){ -8, -8, 1928, 1088 }, true, true, LS_QUNS_ACCEPTS);
    CHECK(!ls_fullscreen_detect(&p));
    p.caption = false;                                       /* a maximized window with a custom title bar */
    CHECK(!ls_fullscreen_detect(&p));
    p.shell_state = LS_QUNS_BUSY;                            /* ... the shell confirms a fullscreen application */
    CHECK(ls_fullscreen_detect(&p));
    /* a captioned window sized over the monitor: only with the shell's confirmation */
    p = probe_on(mon, work, mon, false, true, LS_QUNS_ACCEPTS);
    CHECK(!ls_fullscreen_detect(&p));
    p.shell_state = LS_QUNS_PRESENTATION;
    CHECK(ls_fullscreen_detect(&p));
    /* not covering: a large window, half a screen */
    p = probe_on(mon, work, (ls_recti){ 0, 0, 1920, 1079 }, false, false, LS_QUNS_BUSY);
    CHECK(!ls_fullscreen_detect(&p));
    p = probe_on(mon, work, (ls_recti){ 0, 0, 960, 1080 }, false, false, LS_QUNS_BUSY);
    CHECK(!ls_fullscreen_detect(&p));
    /* the desktop, the taskbar, CSL itself and hidden windows are never fullscreen */
    p = probe_on(mon, work, mon, false, false, LS_QUNS_BUSY);
    p.shell = true;
    CHECK(!ls_fullscreen_detect(&p));
    p.shell = false; p.own = true;
    CHECK(!ls_fullscreen_detect(&p));
    p.own = false; p.cloaked = true;
    CHECK(!ls_fullscreen_detect(&p));
    /* detection failure: never hidden */
    p = probe_on(mon, work, mon, false, false, LS_QUNS_BUSY);
    p.has_window = false;
    CHECK(!ls_fullscreen_detect(&p));
    CHECK(!ls_fullscreen_detect(NULL));
    p = probe_on((ls_recti){ 0, 0, 0, 0 }, work, mon, false, false, LS_QUNS_BUSY);
    CHECK(!ls_fullscreen_detect(&p));
    /* a second monitor at negative coordinates */
    ls_recti left = { -2560, -200, 0, 1240 };
    p = probe_on(left, left, left, false, false, LS_QUNS_ACCEPTS);
    CHECK(ls_fullscreen_detect(&p));
    p.window.right = -1;
    CHECK(!ls_fullscreen_detect(&p));
}

TEST(fullscreen_enter_and_exit) {
    ls_fullscreen_state st = { false };
    CHECK(ls_fullscreen_update(&st, true, false) == LS_FS_SAME);
    CHECK(ls_fullscreen_update(&st, true, true) == LS_FS_ENTER && st.active);
    CHECK(ls_fullscreen_update(&st, true, true) == LS_FS_SAME);       /* polling: one transition */
    CHECK(ls_fullscreen_update(&st, true, false) == LS_FS_EXIT && !st.active);
    CHECK(ls_fullscreen_update(&st, false, true) == LS_FS_SAME && !st.active);   /* preference off: never */
    CHECK(ls_fullscreen_update(&st, true, true) == LS_FS_ENTER);
    CHECK(ls_fullscreen_update(&st, false, true) == LS_FS_EXIT);      /* turning it off ends suppression at once */
    /* the saved visibility is not part of this state: fullscreen never rewrites it */
    ls_settings s;
    ls_settings_defaults(&s);
    ls_settings_set_visibility(&s, LS_VIS_SUGGESTIONS);
    ls_presence_input in = { (ls_visibility)s.island_visibility, true, false, false, false };
    (void)ls_presence_decide(&in);
    CHECK(s.island_visibility == LS_VIS_SUGGESTIONS);
}

static ls_langfb_action langfb(ls_langfb *st, uint32_t layout, ls_visibility mode, bool enabled, bool hidden_too, bool fs, bool busy) {
    ls_langfb_input in = { layout, mode, enabled, hidden_too, fs, busy };
    return ls_langfb_update(st, &in);
}

TEST(language_change_feedback) {
    ls_langfb st;
    memset(&st, 0, sizeof st);
    const uint32_t EN = 0x04090409u, FA = 0x04290429u;
    CHECK(langfb(&st, EN, LS_VIS_ALWAYS, true, false, false, false) == LS_LANGFB_NONE);       /* startup reading */
    CHECK(langfb(&st, EN, LS_VIS_ALWAYS, true, false, false, false) == LS_LANGFB_NONE);       /* every poll: nothing */
    CHECK(langfb(&st, 0, LS_VIS_ALWAYS, true, false, false, false) == LS_LANGFB_NONE);        /* unverified */
    CHECK(langfb(&st, FA, LS_VIS_ALWAYS, true, false, false, false) == LS_LANGFB_EMPHASIZE);  /* a real change */
    CHECK(langfb(&st, FA, LS_VIS_ALWAYS, true, false, false, false) == LS_LANGFB_NONE);       /* once */
    CHECK(langfb(&st, EN, LS_VIS_ALWAYS, false, false, false, false) == LS_LANGFB_NONE);      /* setting off */
    /* Suggestions only: strict by default, brief display when asked for */
    CHECK(langfb(&st, FA, LS_VIS_SUGGESTIONS, true, false, false, false) == LS_LANGFB_NONE);
    CHECK(langfb(&st, EN, LS_VIS_SUGGESTIONS, true, true, false, false) == LS_LANGFB_FLASH);
    CHECK(langfb(&st, FA, LS_VIS_SUGGESTIONS, false, true, false, false) == LS_LANGFB_NONE);  /* subordinate to the main switch */
    /* Hidden: never */
    CHECK(langfb(&st, EN, LS_VIS_HIDDEN, true, true, false, false) == LS_LANGFB_NONE);
    /* a correction, undo or CSL's own switch: no feedback, and no loop afterwards */
    CHECK(langfb(&st, FA, LS_VIS_ALWAYS, true, false, false, true) == LS_LANGFB_NONE);
    CHECK(langfb(&st, FA, LS_VIS_ALWAYS, true, false, false, false) == LS_LANGFB_NONE);
    /* fullscreen: suppressed, and not replayed when it ends */
    CHECK(langfb(&st, EN, LS_VIS_ALWAYS, true, false, true, false) == LS_LANGFB_NONE);
    CHECK(langfb(&st, FA, LS_VIS_ALWAYS, true, false, true, false) == LS_LANGFB_NONE);
    CHECK(langfb(&st, FA, LS_VIS_ALWAYS, true, false, false, false) == LS_LANGFB_NONE);
    CHECK(langfb(&st, EN, LS_VIS_ALWAYS, true, false, false, false) == LS_LANGFB_EMPHASIZE);
    CHECK_NEAR(LS_LANG_FEEDBACK_SECONDS, 0.8, 0.0001);
}

TEST(title_bar_theme_applies_to_every_new_window) {
    /* one window: applied before it is shown, then only on a change */
    ls_title_theme a = { false, false };
    CHECK(ls_title_theme_needs_apply(&a, true));
    CHECK(!ls_title_theme_needs_apply(&a, true));
    CHECK(ls_title_theme_needs_apply(&a, false));
    CHECK(ls_title_theme_needs_apply(&a, true));
    /* reopening creates a new window, which needs the attribute again even
     * though the theme did not change (the cause of the light title bar) */
    ls_title_theme b = { false, false };
    CHECK(ls_title_theme_needs_apply(&b, true));
    ls_title_theme c = { false, false };
    CHECK(ls_title_theme_needs_apply(&c, false));          /* light is applied explicitly too */
}

/* UI Automation positions: clusters as providers count characters */
TEST(text_clusters_match_user_perceived_characters) {
    static const uint16_t ascii[] = { 'a', 'b', 'c' };
    CHECK(ls_u16_cluster_count(ascii, 3) == 3);
    static const uint16_t crlf[] = { 'a', '\r', '\n', 'b', '\n', '\n' };
    CHECK(ls_u16_cluster_count(crlf, 6) == 5);                  /* CR LF is one, two LFs are two */
    /* می‌نویسم: the zero-width non-joiner is a character of its own, as
     * Chromium's UI Automation provider moves over it (browser suite evidence) */
    static const uint16_t fa[] = { 0x0645, 0x06CC, 0x200C, 0x0646, 0x0648, 0x06CC, 0x0633, 0x0645 };
    CHECK(ls_u16_cluster_count(fa, 8) == 8);
    CHECK(ls_u16_cluster_next(fa, 8, 1) == 2);
    CHECK(ls_u16_cluster_next(fa, 8, 2) == 3);
    static const uint16_t zwnj_mark[] = { 0x0628, 0x064E, 0x200C, 0x0647 };   /* a mark still joins; the ZWNJ does not */
    CHECK(ls_u16_cluster_count(zwnj_mark, 4) == 3);
    static const uint16_t mark[] = { 'e', 0x0301, 0x0628, 0x064E, ' ' };
    CHECK(ls_u16_cluster_count(mark, 5) == 3);
    static const uint16_t emoji[] = { 0xD83D, 0xDE00, 'x' };      /* U+1F600 then x */
    CHECK(ls_u16_cluster_count(emoji, 3) == 2);
    /* family: man ZWJ woman ZWJ girl */
    static const uint16_t fam[] = { 0xD83D, 0xDC68, 0x200D, 0xD83D, 0xDC69, 0x200D, 0xD83D, 0xDC67 };
    CHECK(ls_u16_cluster_count(fam, 8) == 1);
    static const uint16_t flag[] = { 0xD83C, 0xDDEE, 0xD83C, 0xDDF7, 'a' };   /* IR flag, a */
    CHECK(ls_u16_cluster_count(flag, 5) == 2);
    static const uint16_t thumbs[] = { 0xD83D, 0xDC4D, 0xD83C, 0xDFFD };       /* thumbs up, medium skin tone */
    CHECK(ls_u16_cluster_count(thumbs, 4) == 1);
    static const uint16_t lone[] = { 0xD83D, 'a' };                            /* unpaired surrogate */
    CHECK(ls_u16_cluster_count(lone, 2) == 2);
    CHECK(ls_u16_cluster_count(ascii, 0) == 0);
}

/* The window region keeps the antialiased edge: rows cover the shape plus a margin */
TEST(island_region_rows_cover_the_shape) {
    int x0[64], x1[64];
    int rows = ls_island_region_rows(10.0f, 38.0f, 19.0f, 19.0f, 64, x0, x1);
    CHECK(rows == 19);
    CHECK(x0[0] == 10 && x1[0] == 48);                          /* the flat top: full width */
    for (int y = 0; y < rows; y++) {
        CHECK(x0[y] >= 10 && x1[y] <= 48 && x1[y] > x0[y]);
        /* every pixel whose square touches the shape is inside */
        for (int x = 10; x < 48; x++) {
            bool touches = false;
            for (int sy = 0; sy <= 4 && !touches; sy++)
                for (int sx = 0; sx <= 4 && !touches; sx++)
                    touches = ls_in_island_shape((ls_rectf){ 10, 0, 38, 19 }, 19, x + sx * 0.25f, y + sy * 0.25f);
            if (touches) CHECK(x >= x0[y] && x < x1[y]);
        }
    }
    CHECK(x0[18] > 20 && x1[18] < 38);                           /* still a semicircle at the bottom */
    CHECK(ls_island_region_rows(0, 0, 19, 19, 64, x0, x1) == 0);
    CHECK(ls_island_region_rows(0, 57.0f, 28.5f, 28.5f, 64, x0, x1) == 29);   /* 150% */
}

int main(void) {
    RUN(labels_single_language);
    RUN(text_clusters_match_user_perceived_characters);
    RUN(island_region_rows_cover_the_shape);
    RUN(labels_two_languages);
    RUN(labels_four_languages_keep_order);
    RUN(labels_same_language_different_regions);
    RUN(labels_same_language_same_region_are_numbered);
    RUN(labels_mixed_duplicates_never_merge);
    RUN(labels_unknown_language);
    RUN(open_two_segments_and_settings_is_208_dip);
    RUN(open_grows_with_count_and_scale);
    RUN(open_wide_label_widens_all_segments);
    RUN(island_radii);
    RUN(idle_geometry);
    RUN(island_shape_hit_test);
    RUN(geometry_empty);
    RUN(hit_testing);
    RUN(dpi_scaling_levels);
    RUN(placement_attached_to_top_center);
    RUN(placement_left_and_right);
    RUN(placement_negative_coordinates);
    RUN(placement_respects_work_area_top);
    RUN(placement_wider_than_work_area);
    RUN(defaults);
    RUN(delayed_hover_opens_after_dwell_and_collapses_after_delay);
    RUN(quick_pass_and_dwell_never_accumulate);
    RUN(press_cancels_and_needs_fresh_visit);
    RUN(no_drag_protection_still_waits_for_release);
    RUN(ownership_frozen_while_a_button_is_held);
    RUN(instant_alt_and_shortcut_policies);
    RUN(click_through_off_keeps_idle_island_interactive);
    RUN(hidden_suggestion_and_feedback_states);
    RUN(font_metric_parsing_rejects_garbage);
    RUN(settings_defaults_match_the_spec);
    RUN(settings_validation_clamps_snaps_and_locks_automatic);
    RUN(shortcut_rules);
    RUN(settings_ini_round_trip);
    RUN(settings_ini_malformed_and_unknown);
    RUN(quiet_mode);
    RUN(contrast_text_choice);
    RUN(startup_command_quotes_paths_with_spaces);
    RUN(compact_geometry_scales_and_keeps_labels_clear);
    RUN(compact_geometry_at_every_dpi);
    RUN(visibility_migration_from_version_1);
    RUN(visibility_toggle_keeps_the_preferred_mode);
    RUN(presence_by_visibility_mode);
    RUN(presence_in_fullscreen);
    RUN(fullscreen_detection_and_maximized_distinction);
    RUN(fullscreen_enter_and_exit);
    RUN(language_change_feedback);
    RUN(title_bar_theme_applies_to_every_new_window);
    return TEST_SUMMARY();
}
