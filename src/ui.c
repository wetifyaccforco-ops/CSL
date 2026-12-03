/*
 * CSL: the Dynamic Island, drawn and hit tested with CUI (see include/ls_ui.h).
 *
 * One CUI canvas covers the native window. The island is drawn inside it,
 * hanging from the top edge (centered, or anchored left / right). One CUI
 * spring drives the opening (width from the anchor, height from the top), one
 * the accent pill, one the correction surface. The interaction state machine
 * (ls_island_step) decides the target and whether the window takes input;
 * reversing mid-animation only changes the spring's target. Frames are
 * requested only while a spring moves or a timed change is due; reduced
 * motion snaps.
 *
 * Text: Vazirmatn by role (ls_design.h). Language labels are centered on
 * their cap height, so Latin labels sit on the optical center of the segment
 * at every size. Icons: the Hugeicons subset (CUI_FONT_ICONS role).
 */
#include "ls_ui.h"

#include <stdio.h>
#include <string.h>

/* ---- helpers ---- */

static float ls__k(const ls_view *v) { return v->scale > 0.1f ? v->scale : 1.0f; }

static cui_font ls__font(const ls_view *v, ls_type_role role) {
    cui_font f = v->fonts[role];
    return f ? f : v->font;
}

static float ls__w(cui_ctx *ui, cui_font f, float size, const char *s, int n) {
    return n > 0 ? cui_measure_text(ui, f, size, s, n).width : 0.0f;
}

static cui_color ls__c(ls_rgb c, float alpha) {
    if (alpha < 0) alpha = 0;
    if (alpha > 1) alpha = 1;
    cui_color out = { c.r, c.g, c.b, (uint8_t)(alpha * 255.0f + 0.5f) };
    if (out.a == 0) out.r = out.g = out.b = 0;
    return out;
}

static float ls__lerp(float a, float b, float t) { return a + (b - a) * t; }
static float ls__clamp01(float v) { return v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v; }
static ls_rectf ls__lerp_rect(ls_rectf a, ls_rectf b, float t) {
    ls_rectf r = { ls__lerp(a.x, b.x, t), ls__lerp(a.y, b.y, t), ls__lerp(a.w, b.w, t), ls__lerp(a.h, b.h, t) };
    return r;
}
static bool ls__in(ls_rectf r, float x, float y) { return x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h; }

/* Greedy wrapping at spaces with shaped widths. */
static int ls__wrap(cui_ctx *ui, cui_font f, float size, const char *s, int n, float maxw,
                    int *starts, int *lens, int max_lines, bool *ellipsis) {
    int lines = 0, i = 0;
    *ellipsis = false;
    while (i < n && lines < max_lines) {
        while (i < n && s[i] == ' ') i++;
        int best = -1, j = i;
        while (j <= n) {
            if (j == n || s[j] == ' ' || s[j] == '\n') {
                if (ls__w(ui, f, size, s + i, j - i) <= maxw || best < 0) best = j;
                else break;
                if (j == n || s[j] == '\n') break;
            }
            j++;
        }
        if (best < 0) best = n;
        /* an overlong word: cut at the width, on a UTF-8 boundary */
        while (best > i + 1 && ls__w(ui, f, size, s + i, best - i) > maxw) {
            best--;
            while (best > i && ((unsigned char)s[best] & 0xC0) == 0x80) best--;
        }
        starts[lines] = i; lens[lines] = best - i; lines++;
        i = best;
        if (i < n && s[i] == '\n') i++;
    }
    while (i < n && s[i] == ' ') i++;
    if (i < n) *ellipsis = true;
    return lines;
}

/* First strong direction of a UTF-8 run: Persian/Arabic block -> RTL. */
static bool ls__rtl(const char *s, int n) {
    for (int i = 0; i < n;) {
        uint32_t cp = 0;
        unsigned char c = (unsigned char)s[i];
        int k = c < 0x80 ? 1 : (c & 0xE0) == 0xC0 ? 2 : (c & 0xF0) == 0xE0 ? 3 : 4;
        if (k == 2 && i + 1 < n) cp = ((uint32_t)(c & 0x1F) << 6) | ((unsigned char)s[i + 1] & 0x3F);
        else if (k == 1) cp = c;
        if ((cp >= 'A' && cp <= 'Z') || (cp >= 'a' && cp <= 'z')) return false;
        if (cp >= 0x0590 && cp <= 0x08FF) return true;
        i += k;
    }
    return false;
}

/* Draws s centered in r. Latin labels: the baseline goes half the cap height
 * below the center (optical centering, any size); without cap metrics, the
 * line box is centered. */
static void ls__center_text(cui_ctx *ui, cui_font f, float size, float cap_ratio, ls_rectf r, float ox, float oy,
                            const char *s, cui_color c) {
    int len = (int)strlen(s);
    if (len <= 0) return;
    cui_text_metrics m = cui_measure_text(ui, f, size, s, len);
    float tx = ox + r.x + (r.w - m.width) * 0.5f;
    float ty;
    if (cap_ratio > 0.0f) ty = oy + r.y + r.h * 0.5f + cap_ratio * size * 0.5f - m.ascent;
    else ty = oy + r.y + (r.h - m.line_height) * 0.5f;
    cui_draw_text(ui, f, size, (cui_vec2){ tx, ty }, c, s, len);
}

/* Strong direction of one word: 1 RTL, 0 LTR, -1 neutral (digits, punctuation). */
static int ls__word_dir(const char *s, int n) {
    for (int i = 0; i < n;) {
        unsigned char c = (unsigned char)s[i];
        int k = c < 0x80 ? 1 : (c & 0xE0) == 0xC0 ? 2 : (c & 0xF0) == 0xE0 ? 3 : 4;
        uint32_t cp = c;
        if (k == 2 && i + 1 < n) cp = ((uint32_t)(c & 0x1F) << 6) | ((unsigned char)s[i + 1] & 0x3F);
        if ((cp >= 'A' && cp <= 'Z') || (cp >= 'a' && cp <= 'z')) return 0;
        if (cp >= 0x0590 && cp <= 0x08FF) return 1;
        i += k;
    }
    return -1;
}

/* A line of text vertically centered on y_mid (by its line box). Text whose
 * first strong character is Persian is an RTL paragraph: it is right-aligned
 * and its directional runs are ordered right to left (so "سلام API" reads
 * with API on the left), each run shaped by CUI. Other text is LTR. */
static void ls__line_mid(cui_ctx *ui, cui_font f, float size, float x, float y_mid, float w, const char *s, int n,
                         cui_color c, bool ellipsis, bool allow_rtl) {
    char buf[700];
    if (n > (int)sizeof buf - 4) n = (int)sizeof buf - 4;
    if (n < 0) n = 0;
    memcpy(buf, s, (size_t)n);
    if (ellipsis) { memcpy(buf + n, "\xE2\x80\xA6", 3); n += 3; }
    if (n == 0) return;
    cui_text_metrics m = cui_measure_text(ui, f, size, buf, n);
    float y = y_mid - m.line_height * 0.5f;
    if (!(allow_rtl && ls__rtl(buf, n))) {
        cui_draw_text(ui, f, size, (cui_vec2){ x, y }, c, buf, n);
        return;
    }
    /* words, each with a direction (neutral words take the previous one) */
    enum { MAXW = 96 };
    int ws[MAXW], wl[MAXW], wd[MAXW], nw = 0, prev = 1;
    for (int i = 0; i < n && nw < MAXW;) {
        while (i < n && buf[i] == ' ') i++;
        if (i >= n) break;
        int e = i;
        while (e < n && buf[e] != ' ') e++;
        int d = ls__word_dir(buf + i, e - i);
        if (d < 0) d = prev;
        ws[nw] = i; wl[nw] = e - i; wd[nw] = d; nw++;
        prev = d;
        i = e;
    }
    /* runs of same-direction words, placed from the right edge in logical order */
    float space = ls__w(ui, f, size, " ", 1);
    float cursor = x + w;
    for (int i = 0; i < nw;) {
        int j = i;
        while (j + 1 < nw && wd[j + 1] == wd[i]) j++;
        int start = ws[i], len = ws[j] + wl[j] - ws[i];
        float rw = ls__w(ui, f, size, buf + start, len);
        cursor -= rw;
        cui_draw_text(ui, f, size, (cui_vec2){ cursor, y }, c, buf + start, len);
        cursor -= space;
        i = j + 1;
    }
}

/* ---- correction surfaces ---- */

typedef struct ls__nlayout {
    float w, h;
    int lines;                        /* corrected text lines */
    int line_start[LS_NOTICE_LINES], line_len[LS_NOTICE_LINES];
    bool ellipsis;                    /* last line ends with "…" */
    float y_head, y_orig, y_corr, line_h, y_btn;
    ls_rectf apply, dismiss;
    bool result;
} ls__nlayout;

static void ls__notice_layout(cui_ctx *ui, const ls_view *v, ls__nlayout *L) {
    memset(L, 0, sizeof *L);
    const ls_notice *nt = &v->notice;
    const float k = ls__k(v), pad = LS_NOTICE_PAD_DIP * k;
    cui_font fb = ls__font(v, LS_TYPE_BODY), fc = ls__font(v, LS_TYPE_CONTROL);
    if (nt->kind == LS_NOTICE_RESULT) {
        const char *m = nt->message ? nt->message : "";
        L->result = true;
        L->w = ls__w(ui, fc, LS_TEXT_CONTROL * k, m, (int)strlen(m)) + LS_ICON_SMALL * k + 2 * pad + 8.0f * k;
        if (L->w < 120.0f * k) L->w = 120.0f * k;
        if (L->w > LS_NOTICE_MAX_WIDTH_DIP * k) L->w = LS_NOTICE_MAX_WIDTH_DIP * k;
        L->h = 34.0f * k;
        return;
    }
    const char *orig = nt->original ? nt->original : "", *corr = nt->corrected ? nt->corrected : "";
    cui_font fp = ls__font(v, LS_TYPE_CONTROL);
    float want = ls__w(ui, fp, LS_TEXT_PREVIEW * k, corr, (int)strlen(corr)) + 2 * pad;
    float ow = ls__w(ui, fb, LS_TEXT_BODY * k, orig, (int)strlen(orig)) + 2 * pad;
    if (ow > want) want = ow;
    float lo = LS_NOTICE_MIN_WIDTH_DIP * k, hi = LS_NOTICE_MAX_WIDTH_DIP * k;
    L->w = want < lo ? lo : want > hi ? hi : want;
    L->lines = ls__wrap(ui, fp, LS_TEXT_PREVIEW * k, corr, (int)strlen(corr), L->w - 2 * pad, L->line_start, L->line_len,
                        LS_NOTICE_LINES, &L->ellipsis);
    if (nt->cut) L->ellipsis = true;
    if (L->lines == 0) L->lines = 1;
    L->line_h = 23.0f * k;
    L->y_head = 20.0f * k;                         /* centers of the rows */
    L->y_orig = L->y_head + 24.0f * k;
    L->y_corr = L->y_orig + 22.0f * k;             /* center of the first corrected line */
    L->y_btn = L->y_corr + L->line_h * ((float)L->lines - 0.5f) + 10.0f * k;
    L->h = L->y_btn + LS_BUTTON_HEIGHT * k + 12.0f * k;
    float bw_apply = ls__w(ui, fc, LS_TEXT_CONTROL * k, "Apply", 5) + 30.0f * k + LS_ICON_SMALL * k;
    float bw_dis = ls__w(ui, fc, LS_TEXT_CONTROL * k, "Dismiss", 7) + 26.0f * k;
    L->apply = (ls_rectf){ L->w - pad - bw_apply, L->y_btn, bw_apply, LS_BUTTON_HEIGHT * k };
    L->dismiss = (ls_rectf){ L->apply.x - 8.0f * k - bw_dis, L->y_btn, bw_dis, LS_BUTTON_HEIGHT * k };
}

typedef struct ls__paint {
    ls_view view;
    ls_geometry geo;          /* open, relative to the open island */
    ls_collapsed col;         /* idle, relative to the idle island */
    float canvas_w;
    float t;                  /* opening 0..1 */
    float pill_x;             /* animated pill position in open geometry */
    float pill_alpha;
    float opacity;            /* surface opacity this frame */
    int hovered;              /* segment, or LS__HOVER_ACTION */
    ls_rectf island;
    float radius;
    float n;                  /* correction surface 0..1 */
    ls__nlayout nl;
    int hover_btn;            /* 1 apply, 2 dismiss */
    float emph;               /* language change emphasis 0..1 */
    bool no_indicator;        /* Suggestions only: the switcher is not drawn */
} ls__paint;

#define LS__HOVER_ACTION 100

/* x of an island of width w in the canvas, by alignment */
static float ls__anchor_x(const ls_view *v, float canvas_w, float w) {
    if (v->align < 0) return 0.0f;
    if (v->align > 0) return canvas_w - w;
    return (canvas_w - w) * 0.5f;
}

static void ls__paint_notice(cui_ctx *ui, const ls__paint *p, float ox, float oy) {
    const ls_view *v = &p->view;
    const ls_palette *pal = &v->palette;
    const ls_notice *nt = &v->notice;
    const ls__nlayout *L = &p->nl;
    const float k = ls__k(v), pad = LS_NOTICE_PAD_DIP * k;
    float a = p->n <= 0.9f ? 0.0f : (p->n - 0.9f) * 10.0f;    /* content once the shape is (nearly) there */
    if (a <= 0.0f || nt->kind == LS_NOTICE_NONE) return;
    cui_font fb = ls__font(v, LS_TYPE_BODY), fc = ls__font(v, LS_TYPE_CONTROL);
    /* anchored to the island's bottom while it finishes growing, so nothing
     * ever sits outside its rounded shape */
    float x0 = ox + p->island.x + (p->island.w - L->w) * 0.5f, y0 = oy + (p->island.h - L->h);
    if (L->result) {
        const char *m = nt->message ? nt->message : "";
        const char *icon = nt->icon == LS_FEEDBACK_UNDO ? LS_ICON_UNDO : nt->icon == LS_FEEDBACK_WARNING ? LS_ICON_WARNING : LS_ICON_CHECK;
        cui_color ic = nt->success ? ls__c(pal->accent, a) : ls__c(pal->text, a * LS_OPACITY_MUTED);
        if (pal->high_contrast) ic = ls__c(pal->text, a);
        float is = LS_ICON_SMALL * k;
        cui_draw_icon(ui, icon, (cui_rect){ x0 + pad, y0, is, L->h }, is, ic);
        ls__line_mid(ui, fc, LS_TEXT_CONTROL * k, x0 + pad + is + 8.0f * k, y0 + L->h * 0.5f, L->w, m, (int)strlen(m),
                     ls__c(pal->text, a), false, false);
        return;
    }
    /* header: indicator, English heading, direction */
    float is = LS_ICON_SMALL * k;
    cui_draw_icon(ui, LS_ICON_MAGIC, (cui_rect){ x0 + pad, y0 + L->y_head - is * 0.5f, is, is }, is,
                  pal->high_contrast ? ls__c(pal->text, a) : ls__c(pal->accent, a));
    ls__line_mid(ui, fc, LS_TEXT_CAPTION * k, x0 + pad + is + 6.0f * k, y0 + L->y_head, L->w, "Correction suggestion", 21,
                 ls__c(pal->text, LS_OPACITY_MUTED * a), false, false);
    /* direction chip: source, a chevron, target */
    const char *fl = nt->from_label ? nt->from_label : "", *tl = nt->to_label ? nt->to_label : "";
    float fw = ls__w(ui, fc, LS_TEXT_CAPTION * k, fl, (int)strlen(fl)), tw = ls__w(ui, fc, LS_TEXT_CAPTION * k, tl, (int)strlen(tl));
    float cs = 12.0f * k, gap = 3.0f * k;
    float chip_w = fw + tw + cs + 2 * gap + 16.0f * k, chip_h = 20.0f * k;
    cui_rect chip = { x0 + L->w - pad - chip_w, y0 + L->y_head - chip_h * 0.5f, chip_w, chip_h };
    cui_draw_rect(ui, chip, CUI_CORNERS(chip_h * 0.5f), ls__c(pal->text, 0.08f * a));
    float cx0 = chip.x + 8.0f * k;
    cui_color chc = ls__c(pal->text, 0.8f * a);
    ls__line_mid(ui, fc, LS_TEXT_CAPTION * k, cx0, y0 + L->y_head, fw + 2, fl, (int)strlen(fl), chc, false, false);
    cui_draw_icon(ui, LS_ICON_CHEVRON_RIGHT, (cui_rect){ cx0 + fw + gap, chip.y, cs, chip.h }, cs, chc);
    ls__line_mid(ui, fc, LS_TEXT_CAPTION * k, cx0 + fw + gap + cs + gap, y0 + L->y_head, tw + 2, tl, (int)strlen(tl), chc, false, false);
    /* original, dimmed, one line, in its own direction */
    const char *orig = nt->original ? nt->original : "";
    int os[1] = { 0 }, ol[1] = { 0 };
    bool oe;
    ls__wrap(ui, fb, LS_TEXT_BODY * k, orig, (int)strlen(orig), L->w - 2 * pad, os, ol, 1, &oe);
    ls__line_mid(ui, fb, LS_TEXT_BODY * k, x0 + pad, y0 + L->y_orig, L->w - 2 * pad, orig + os[0], ol[0],
                 ls__c(pal->text, 0.55f * a), oe || nt->cut, true);
    /* corrected, wrapped, in its own direction */
    const char *corr = nt->corrected ? nt->corrected : "";
    for (int i = 0; i < L->lines; i++)
        ls__line_mid(ui, fc, LS_TEXT_PREVIEW * k, x0 + pad, y0 + L->y_corr + L->line_h * (float)i, L->w - 2 * pad,
                     corr + L->line_start[i], L->line_len[i], ls__c(pal->text, a), L->ellipsis && i == L->lines - 1, true);
    /* buttons */
    cui_rect ap = { x0 + L->apply.x, y0 + L->apply.y, L->apply.w, L->apply.h };
    cui_rect ds = { x0 + L->dismiss.x, y0 + L->dismiss.y, L->dismiss.w, L->dismiss.h };
    float br = L->apply.h * 0.5f;
    if (pal->high_contrast) {
        cui_draw_rect_border(ui, ap, CUI_CORNERS(br), ls__c(pal->accent, a), ls__c(pal->text, a), 1.0f);
        cui_draw_rect_border(ui, ds, CUI_CORNERS(br), ls__c(pal->surface, a), ls__c(pal->text, a), 1.0f);
    } else {
        cui_draw_rect(ui, ap, CUI_CORNERS(br), ls__c(pal->accent, a * (p->hover_btn == 1 ? 1.0f : 0.92f)));
        cui_draw_rect(ui, ds, CUI_CORNERS(br), ls__c(pal->text, a * (p->hover_btn == 2 ? LS_OPACITY_PRESSED : 0.08f)));
    }
    float aw = ls__w(ui, fc, LS_TEXT_CONTROL * k, "Apply", 5);
    float cx = ap.x + (ap.w - (is + 6.0f * k + aw)) * 0.5f;
    cui_draw_icon(ui, LS_ICON_CHECK, (cui_rect){ cx, ap.y, is, ap.h }, is, ls__c(pal->accent_text, a));
    ls__line_mid(ui, fc, LS_TEXT_CONTROL * k, cx + is + 6.0f * k, ap.y + ap.h * 0.5f, aw + 2, "Apply", 5, ls__c(pal->accent_text, a), false, false);
    float dw2 = ls__w(ui, fc, LS_TEXT_CONTROL * k, "Dismiss", 7);
    ls__line_mid(ui, fc, LS_TEXT_CONTROL * k, ds.x + (ds.w - dw2) * 0.5f, ds.y + ds.h * 0.5f, dw2 + 2, "Dismiss", 7, ls__c(pal->text, a), false, false);
}

/* ---- the island ---- */

/* A shape hanging from its top edge: top corners `rt`, lower corners `rb`.
 * CUI limits a corner to half the rectangle's height, so a lower radius
 * larger than that (the compact semicircle) is drawn on a taller rectangle
 * that extends above the shape, clipped to the shape's own rectangle. */
static void ls__hanging_shape(cui_ctx *ui, ls_rectf r, float ox, float oy, float rt, float rb, cui_color c,
                              const cui_color *border) {
    if (r.w <= 0.0f || r.h <= 0.0f) return;
    if (rb > r.w * 0.5f) rb = r.w * 0.5f;
    if (rt > r.w * 0.5f) rt = r.w * 0.5f;
    float ext = 2.0f * rb - r.h;
    if (ext < 0.0f) ext = 0.0f;
    cui_corners cr = { rt, rt, rb, rb };
    cui_rect rc = { ox + r.x, oy + r.y - ext, r.w, r.h + ext };
    if (ext > 0.0f) cui_push_clip(ui, (cui_rect){ ox + r.x, oy + r.y, r.w, r.h });
    if (border) cui_draw_rect_border(ui, rc, cr, c, *border, 1.0f);
    else if (c.a) cui_draw_rect(ui, rc, cr, c);
    if (ext > 0.0f) cui_pop_clip(ui);
}

static void ls__hanging_rect(cui_ctx *ui, ls_rectf r, float ox, float oy, float rt, float rb, cui_color c) {
    if (c.a) ls__hanging_shape(ui, r, ox, oy, rt, rb, c, NULL);
}

static float ls__label_width(cui_ctx *ui, const ls_view *view, int i, float size) {
    const char *s = (i >= 0 && i < view->count && view->labels[i]) ? view->labels[i] : "--";
    return cui_measure_text(ui, view->font, size, s, (int)strlen(s)).width;
}

void ls_ui_apply_settings(cui_ctx *ui, const ls_palette *palette) {
    cui_theme *t = cui_theme_get(ui);
    t->colors[CUI_TOKEN_BACKGROUND] = CUI_TRANSPARENT;
    cui_set_reduced_motion(ui, palette->reduced_motion);
}

void ls_ui_measure(cui_ctx *ui, const ls_view *view, ls_geometry *out) {
    float widths[LS_MAX_LAYOUTS];
    const float k = ls__k(view);
    int n = view->count > LS_MAX_LAYOUTS ? LS_MAX_LAYOUTS : view->count;
    for (int i = 0; i < n; i++) widths[i] = ls__label_width(ui, view, i, LS_TEXT_LABEL * k);
    ls_compute_geometry_ex(n, widths, k, view->show_settings, out);
}

/* The compact idle indicator for label i: measured with the label font at
 * its idle size, the curve kept clear of the label's real cap height. */
static void ls__collapsed_for(cui_ctx *ui, const ls_view *view, int i, ls_collapsed *out) {
    const float k = ls__k(view), size = LS_TEXT_LABEL_IDLE * k;
    ls_compute_compact(ls__label_width(ui, view, i, size), view->cap_ratio > 0.0f ? view->cap_ratio * size : 0.0f, k, out);
}

void ls_ui_canvas_size(cui_ctx *ui, const ls_view *view, float *w, float *h) {
    ls_geometry geo;
    ls_collapsed col;
    ls_ui_measure(ui, view, &geo);
    float widest = 0.0f, hh = 0.0f;   /* any label may become the active one */
    for (int i = 0; i < view->count && i < LS_MAX_LAYOUTS; i++) {
        ls__collapsed_for(ui, view, i, &col);
        if (col.width > widest) widest = col.width;
        hh = col.height;
    }
    if (view->count == 0) { ls__collapsed_for(ui, view, -1, &col); widest = col.width; hh = col.height; }
    *w = geo.width > widest ? geo.width : widest;
    *h = geo.height > hh ? geo.height : hh;
    if (view->preview) {                       /* a picture of one state: just that island */
        if (view->preview_t < 0.5f) { *w = widest; *h = hh; }
        else { *w = geo.width; *h = geo.height; }
    }
    /* room for a suggestion surface, always: the window never resizes when one appears */
    const float k = ls__k(view);
    if (!view->preview && LS_NOTICE_MAX_WIDTH_DIP * k > *w) *w = LS_NOTICE_MAX_WIDTH_DIP * k;
    if (view->notice.kind != LS_NOTICE_NONE) {
        ls__nlayout L;
        ls__notice_layout(ui, view, &L);
        if (L.w > *w) *w = L.w;
        if (L.h > *h) *h = L.h;
    }
    *w = (float)(int)(*w + 0.999f);
    *h = (float)(int)(*h + 0.999f);
}

/* Open segment i (or the pill at pill_x), in canvas coordinates. */
static ls_rectf ls__seg(const ls__paint *p, int i, float pill_x) {
    float ex = ls__anchor_x(&p->view, p->canvas_w, p->geo.width);
    ls_rectf s = p->geo.segments[i];
    if (pill_x >= 0) s.x = pill_x;
    s.x += ex;
    return s;
}

static ls_rectf ls__collapsed_pill(const ls__paint *p) {
    ls_rectf r = p->col.pill;
    r.x += ls__anchor_x(&p->view, p->canvas_w, p->col.width);
    return r;
}

static ls_rectf ls__collapsed_label(const ls__paint *p) {
    ls_rectf r = p->col.label;
    r.x += ls__anchor_x(&p->view, p->canvas_w, p->col.width);
    return r;
}

static void ls__paint_island(cui_ctx *ui, cui_rect rect, void *user) {
    const ls__paint *p = *(ls__paint *const *)user;
    if (!p) return;
    const ls_view *v = &p->view;
    const ls_palette *pal = &v->palette;
    const float t = p->t, ox = rect.x, oy = rect.y, k = ls__k(v);
    const ls_rectf is = p->island;
    const float op = p->opacity;
    if (is.w < 0.5f || is.h < 0.5f) return;            /* nothing to show */
    const float open = t > p->n ? t : p->n;

    /* Glass surface hanging from the top edge: square top corners, rounded
     * lower corners. Idle there is none (the compact indicator is the accent
     * itself); it grows in as the island opens or a correction surface shows.
     * The outline's top edge sits above the canvas, so only the sides and
     * bottom show a hairline. */
    float body_a = pal->high_contrast ? (open > 0.001f ? 1.0f : 0.0f) : op * ls__clamp01(open * 2.5f);
    if (body_a > 0.0f) {
        ls_rectf body = { is.x, is.y - 1.0f, is.w, is.h + 1.0f };
        cui_color edge = ls__c(pal->border, ((float)pal->border_alpha / 255.0f) * (pal->high_contrast ? 1.0f : body_a));
        ls__hanging_shape(ui, body, ox, oy, 0.0f, p->radius, ls__c(pal->surface, body_a), &edge);
    }

    cui_push_clip(ui, (cui_rect){ ox + is.x, oy + is.y, is.w, is.h });
    if (p->n > 0.0f) ls__paint_notice(ui, p, ox, oy);
    if (p->n >= 0.5f || p->no_indicator) { cui_pop_clip(ui); return; }
    const float sw = 1.0f - 2.0f * p->n;      /* switcher content fades out as the surface opens */
    ls_rectf cpill = ls__collapsed_pill(p), clabel = ls__collapsed_label(p);
    int n = p->geo.count;
    bool known = v->active >= 0 && v->active < n;
    cui_font lf = v->font;
    float size = ls__lerp(LS_TEXT_LABEL_IDLE, LS_TEXT_LABEL, t) * k;
    /* the compact shape: flat top, round bottom; it becomes the active segment as the island opens */
    const float rt = ls__lerp(0.0f, p->geo.inner_radius, t), rb = ls__lerp(p->col.radius, p->geo.inner_radius, t);
    /* idle fill: the configured idle opacity over a floor that keeps the label readable;
     * a language change briefly brings it to full strength */
    float idle_fill = pal->high_contrast ? 1.0f
                    : LS_COLLAPSED_MIN_FILL + (1.0f - LS_COLLAPSED_MIN_FILL) * ls__clamp01(v->idle_opacity > 0 ? v->idle_opacity : LS_OPACITY_IDLE);
    idle_fill = ls__lerp(idle_fill, 1.0f, p->emph);
    const float fill = ls__lerp(idle_fill, 1.0f, t);

    /* No verified layout: a neutral compact shape, so the indicator stays visible. */
    if (p->pill_alpha < 1.0f && t < 1.0f) {
        float a = idle_fill * (1.0f - t) * (1.0f - p->pill_alpha) * sw;
        if (a > 0.0f) ls__hanging_rect(ui, cpill, ox, oy, rt, rb, ls__c(pal->surface, a));
    }

    /* Hovered inactive segment: a faint wash, only while open. */
    if (p->hovered >= 0 && p->hovered < n && p->hovered != v->active && !pal->high_contrast) {
        ls_rectf s = ls__lerp_rect(cpill, ls__seg(p, p->hovered, -1.0f), t);
        float r = ls__lerp(cpill.h * 0.5f, p->geo.inner_radius, t);
        cui_draw_rect(ui, (cui_rect){ ox + s.x, oy + s.y, s.w, s.h }, CUI_CORNERS(r), ls__c(pal->text, LS_OPACITY_HOVER * t * sw));
    }

    /* Accent: the compact indicator grows into the active segment and slides between segments. */
    if (p->pill_alpha > 0.0f && n > 0) {
        ls_rectf r = ls__lerp_rect(cpill, ls__seg(p, 0, p->pill_x), t);
        ls__hanging_rect(ui, r, ox, oy, rt, rb, ls__c(pal->accent, p->pill_alpha * fill * sw));
    }

    /* Labels: each starts at the compact indicator and moves to its segment.
     * Inactive labels fade in as the island opens, so idle shows one. */
    for (int i = 0; i < n; i++) {
        const char *s = v->labels[i] ? v->labels[i] : "";
        bool active = i == v->active;
        float a = active ? 1.0f : (pal->high_contrast ? (t > 0.5f ? 1.0f : 0.0f) : t * t * 0.9f);
        if (a <= 0.0f) continue;
        ls_rectf r = ls__lerp_rect(clabel, ls__seg(p, i, -1.0f), t);
        ls__center_text(ui, lf, size, v->cap_ratio, r, ox, oy, s, active ? ls__c(pal->accent_text, sw) : ls__c(pal->text, a * sw));
    }
    if (!known) ls__center_text(ui, lf, size, v->cap_ratio, clabel, ox, oy, "--", ls__c(pal->text, (1.0f - t) * sw));

    /* Settings: a round button at the end of the row, only while open. */
    if (p->geo.has_action && t > 0.5f) {
        float a = (t - 0.5f) / 0.5f * sw;
        ls_rectf ar = p->geo.action;
        ar.x = is.x + is.w - (p->geo.width - p->geo.action.x);     /* rides the island's trailing edge */
        if (p->hovered == LS__HOVER_ACTION && !pal->high_contrast)
            cui_draw_rect(ui, (cui_rect){ ox + ar.x, oy + ar.y, ar.w, ar.h }, CUI_CORNERS(ar.h * 0.5f), ls__c(pal->text, LS_OPACITY_HOVER * a));
        float isz = LS_ICON_DIP * k;
        cui_draw_icon(ui, LS_ICON_SETTINGS, (cui_rect){ ox + ar.x, oy + ar.y, ar.w, ar.h }, isz, ls__c(pal->text, 0.85f * a));
    }
    cui_pop_clip(ui);
}

ls_frame_result ls_ui_frame(cui_ctx *ui, const ls_view *view, ls_island *island, bool visible) {
    ls_frame_result res;
    memset(&res, 0, sizeof res);
    res.clicked = res.right_clicked = res.hovered = -1;
    res.wake_after = -1.0f;
    const float k = ls__k(view);

    /* Paint data lives in CUI's frame arena; the canvas copies only the
     * pointer and paints at cui_end_frame, after the values below are set. */
    ls__paint *p = cui_frame_alloc(ui, sizeof *p);
    ls__paint local;
    ls__paint *paint = p;
    if (!p) { memset(&local, 0, sizeof local); p = &local; }
    memset(p, 0, sizeof *p);
    p->view = *view;
    ls_ui_measure(ui, view, &p->geo);
    ls__collapsed_for(ui, view, view->active, &p->col);
    /* Suggestions only: there is no ordinary indicator to grow from or to hover */
    const bool no_indicator = view->indicator_hidden && !view->preview;
    if (no_indicator) p->col.width = p->col.height = p->col.radius = 0.0f;
    p->no_indicator = no_indicator;
    float cw, ch;
    ls_ui_canvas_size(ui, view, &cw, &ch);
    p->canvas_w = cw;

    cui_canvas_result c = cui_canvas(ui, "ls.island", CUI_PX(cw), CUI_PX(ch), ls__paint_island, &paint, sizeof paint);
    cui_vec2 m = cui_mouse_pos(ui);
    float mx = m.x - c.rect.x, my = m.y - c.rect.y;

    /* The correction surface, when there is one. */
    bool has_notice = view->notice.kind != LS_NOTICE_NONE;
    if (has_notice) {
        ls__notice_layout(ui, view, &p->nl);
        island->notice_w = p->nl.w;
        island->notice_h = p->nl.h;
    }

    /* The island as drawn last frame (also the native window region). */
    float t_prev = ls__clamp01(island->progress), n_prev = ls__clamp01(island->notice_progress);
    float bw = ls__lerp(p->col.width, p->geo.width, t_prev), bh = ls__lerp(p->col.height, p->geo.height, t_prev);
    float br = ls__lerp(p->col.radius, p->geo.radius, t_prev);
    ls_rectf cur;
    cur.w = ls__lerp(bw, island->notice_w > 0 ? island->notice_w : bw, n_prev);
    cur.h = ls__lerp(bh, island->notice_h > 0 ? island->notice_h : bh, n_prev);
    cur.x = ls__anchor_x(view, cw, cur.w);
    cur.y = 0.0f;
    float cur_r = ls__lerp(br, p->geo.radius, n_prev);
    ls_rectf idle = { ls__anchor_x(view, cw, p->col.width), 0.0f, p->col.width, p->col.height };

    /* The pointer: polled by the host (works while click-through), else CUI's. */
    float px, py;
    bool buttons, alt = false;
    if (view->pointer.valid) {
        px = view->pointer.x; py = view->pointer.y;
        buttons = view->pointer.buttons; alt = view->pointer.alt;
    } else {
        px = c.hovered ? mx : -1e6f; py = c.hovered ? my : -1e6f;
        buttons = cui_mouse_down(ui, CUI_MOUSE_LEFT) || cui_mouse_down(ui, CUI_MOUSE_RIGHT) || cui_mouse_down(ui, CUI_MOUSE_MIDDLE);
    }
    ls_island_input in;
    memset(&in, 0, sizeof in);
    in.now = cui_time(ui);
    /* without an indicator the state machine only runs for a correction surface:
     * no hover, no activation, no input */
    in.visible = visible && (!no_indicator || has_notice);
    in.pointer_in_idle = ls_in_island_shape(idle, p->col.radius, px, py);
    in.pointer_in_island = ls_in_island_shape(cur, cur_r, px, py);
    in.buttons = buttons;
    in.alt = alt;
    in.open_request = view->open_request;
    in.progress = t_prev;
    in.suggestion = view->notice.kind == LS_NOTICE_SUGGESTION;
    in.feedback = view->notice.kind == LS_NOTICE_RESULT;
    if (view->interaction_set) in.cfg = view->interaction;
    else ls_interaction_defaults(&in.cfg);

    ls_island_output o;
    float dur = view->anim_duration > 0.0f ? view->anim_duration : LS_EXPAND_DURATION;
    float t;
    if (view->preview) {
        /* a picture of the island: no pointer, no timers, no input */
        memset(&o, 0, sizeof o);
        o.state = view->preview_t >= 0.5f ? LS_ISLAND_INTERACTIVE : LS_ISLAND_IDLE;
        o.wake_after = -1.0f;
        t = ls__clamp01(view->preview_t);
        in.pointer_in_island = false;
        c.clicked = c.hovered = false;
    } else {
        o = ls_island_step(island, &in);
        /* Retarget; the spring keeps its position and velocity, so a re-entry
         * during collapse reverses smoothly. */
        t = ls__clamp01(cui_animate_spring(ui, cui_make_id(ui, "ls.expand"), has_notice ? 0.0f : o.target, dur, 0.0f));
    }
    float n = view->preview ? 0.0f : ls__clamp01(cui_animate_spring(ui, cui_make_id(ui, "ls.notice"), has_notice ? 1.0f : 0.0f, LS_DURATION_SURFACE, 0.0f));
    p->emph = view->preview ? 0.0f
                            : ls__clamp01(cui_animate_spring(ui, cui_make_id(ui, "ls.emphasis"), view->emphasis && !no_indicator ? 1.0f : 0.0f,
                                                             LS_DURATION_PILL, 0.0f));
    island->progress = t;
    island->notice_progress = n;
    if (!has_notice && n <= 0.0f) island->notice_w = island->notice_h = 0.0f;
    if (o.wake_after >= 0.0f) cui_request_wakeup(ui, o.wake_after);

    p->t = t;
    p->n = n;
    float idle_op = view->idle_opacity > 0 ? view->idle_opacity : LS_OPACITY_IDLE;
    float act_op = view->active_opacity > 0 ? view->active_opacity : LS_OPACITY_ACTIVE;
    float open = t > n ? t : n;
    p->opacity = view->palette.high_contrast ? 1.0f : ls__lerp(idle_op, act_op, open);
    float w0 = ls__lerp(p->col.width, p->geo.width, t), h0 = ls__lerp(p->col.height, p->geo.height, t);
    float r0 = ls__lerp(p->col.radius, p->geo.radius, t);
    p->island.w = ls__lerp(w0, island->notice_w > 0 ? island->notice_w : w0, n);
    p->island.h = ls__lerp(h0, island->notice_h > 0 ? island->notice_h : h0, n);
    p->island.x = ls__anchor_x(view, cw, p->island.w);
    p->island.y = 0.0f;
    p->radius = ls__lerp(r0, LS_OUTER_RADIUS_DIP * k, n);
    /* the compact indicator is a semicircle (radius = height); a short correction
     * surface gets full round ends (radius = half its height) */
    float rmax = ls__lerp(p->island.h, p->island.h * 0.5f, n);
    if (p->radius > rmax) p->radius = rmax;
    if (p->radius > p->island.w * 0.5f) p->radius = p->island.w * 0.5f;

    /* CUI's own pointer (it gets input only while the window takes it). */
    bool cui_inside = c.hovered && ls_in_island_shape(cur, cur_r, mx, my) && o.interactive;

    /* Suggestion buttons, once the surface is open: press and release on the same button. */
    int on_btn = 0;
    if (has_notice && !p->nl.result && n > 0.9f && cui_inside) {
        float nx = mx - (p->island.x + (p->island.w - p->nl.w) * 0.5f);
        float ny = my - (p->island.h - p->nl.h);
        on_btn = ls__in(p->nl.apply, nx, ny) ? 1 : ls__in(p->nl.dismiss, nx, ny) ? 2 : 0;
        p->hover_btn = on_btn;
        if (c.clicked) { res.apply = on_btn == 1; res.dismiss = on_btn == 2; }
    }
    res.notice_progress = n;

    bool known = view->active >= 0 && view->active < p->geo.count;
    float target_x = known ? p->geo.segments[view->active].x : (p->geo.count ? p->geo.segments[0].x : 0.0f);
    p->pill_x = view->preview ? target_x : cui_animate_spring(ui, cui_make_id(ui, "ls.pill"), target_x, LS_SWITCH_DURATION, 0.0f);
    p->pill_alpha = view->preview ? (known ? 1.0f : 0.0f)
                                  : ls__clamp01(cui_animate_spring(ui, cui_make_id(ui, "ls.pill.alpha"), known ? 1.0f : 0.0f, LS_SWITCH_DURATION, 0.0f));

    /* Segments and the settings button take clicks only once the island is mostly open. */
    int hit = -1;
    bool on_action = false;
    if (cui_inside && t > 0.6f && n < 0.1f) {
        float ex = ls__anchor_x(view, cw, p->geo.width);
        if (p->geo.has_action && ls__in(p->geo.action, mx - ex, my)) on_action = true;
        else hit = ls_hit_segment(&p->geo, mx - ex, my);
    }
    p->hovered = on_action ? LS__HOVER_ACTION : hit;

    res.hovered = hit;
    res.pointer_inside = in.pointer_in_island;
    res.clicked = (c.clicked && hit >= 0) ? hit : -1;
    res.settings = c.clicked && on_action;
    /* Right click: press and release on the same segment. */
    if (cui_mouse_clicked(ui, CUI_MOUSE_RIGHT)) island->right_press = hit;
    else if (!cui_mouse_down(ui, CUI_MOUSE_RIGHT)) {
        if (island->right_press >= 0 && island->right_press == hit) res.right_clicked = hit;
        island->right_press = -1;
    }
    res.state = o.state;
    res.progress = t;
    res.island = p->island;
    res.island_radius = p->radius;
    res.wake_after = o.wake_after;
    res.interactive = o.interactive;
    res.idle = idle;
    res.idle_radius = p->col.radius;
    res.empty = p->island.w < 0.5f || p->island.h < 0.5f;
    res.emphasis = p->emph;
    if (res.empty) res.interactive = false;      /* nothing drawn never takes input */
    return res;
}
