/*
 * LangSwitch: correction transactions (manual and smart) and Instant Undo.
 *
 * Each correction is one bounded transaction on one verified span of one
 * editor: read and check, decide with the shared engine, re-check that the
 * target, span and text are unchanged, replace once, verify, then the caller
 * switches the layout and verifies that separately. Nothing is retried after
 * an unclear outcome, and nothing is applied twice.
 *
 * Text lives only in these structures, in memory, for one transaction (and
 * the last correction for undo, for at most LS_UNDO_SECONDS). It is never
 * written to disk or logged.
 */
#include "ls_win.h"
#include <ctype.h>

#include <string.h>
#include <wchar.h>

#define LS_UNDO_SECONDS 120

/* ---- UTF-16 <-> UTF-8 with an offset map ---- */

/* Converts text to UTF-8; map[b] = UTF-16 index of UTF-8 byte offset b. */
static int ls__to_u8(const wchar_t *w, int wn, char *out, int cap, int *map) {
    int o = 0;
    for (int i = 0; i < wn;) {
        uint32_t cp = w[i];
        int units = 1;
        if (cp >= 0xD800 && cp <= 0xDBFF && i + 1 < wn && w[i + 1] >= 0xDC00 && w[i + 1] <= 0xDFFF) {
            cp = 0x10000 + ((cp - 0xD800) << 10) + (w[i + 1] - 0xDC00);
            units = 2;
        }
        int k = ls_utf8_encode(cp, out + o, cap - o - 1);
        if (!k) return -1;
        for (int j = 0; j < k; j++) if (map) map[o + j] = i;
        o += k;
        i += units;
    }
    if (map) map[o] = wn;
    out[o] = 0;
    return o;
}

static int ls__to_u16(const char *s, int n, wchar_t *out, int cap) {
    int o = 0;
    for (int i = 0; i < n;) {
        uint32_t cp;
        i += ls_utf8_decode(s + i, n - i, &cp);
        if (cp >= 0x10000) {
            if (o + 2 >= cap) return -1;
            cp -= 0x10000;
            out[o++] = (wchar_t)(0xD800 + (cp >> 10));
            out[o++] = (wchar_t)(0xDC00 + (cp & 0x3FF));
        } else {
            if (o + 1 >= cap) return -1;
            out[o++] = (wchar_t)cp;
        }
    }
    out[o] = 0;
    return o;
}

/* ---- layouts ---- */

static ls_lang ls__lang_of(const ls_layout *l) {
    const ls_keymap *m = ls_keymap_find(l->klid);
    return m ? m->lang : LS_LANG_NONE;
}

/* The enabled layout of a language to use: the current one when it is of
 * that language, else the first enabled one with a verified table. */
static const ls_layout *ls__pick(const ls_layout_list *list, ls_lang lang, HKL current) {
    const ls_layout *first = NULL;
    for (int i = 0; i < list->count; i++) {
        if (ls__lang_of(&list->items[i]) != lang) continue;
        if (list->items[i].hkl == current) return &list->items[i];
        if (!first) first = &list->items[i];
    }
    return first;
}

ls_lang ls_fix_layout_lang(const ls_layout *l) { return ls__lang_of(l); }

/* ---- manual correction ---- */

static int g_sel_diag;
int ls_fix_selection_diag(void) { return g_sel_diag; }

static void ls__preview(ls_fix *f, const char *from, int fn, const char *to, int tn) {
    int a = fn < (int)sizeof f->preview_from - 1 ? fn : (int)sizeof f->preview_from - 1;
    int b = tn < (int)sizeof f->preview_to - 1 ? tn : (int)sizeof f->preview_to - 1;
    /* never cut inside a UTF-8 sequence */
    while (a > 0 && ((unsigned char)from[a] & 0xC0) == 0x80) a--;
    while (b > 0 && ((unsigned char)to[b] & 0xC0) == 0x80) b--;
    memcpy(f->preview_from, from, (size_t)a); f->preview_from[a] = 0;
    memcpy(f->preview_to, to, (size_t)b); f->preview_to[b] = 0;
    f->preview_cut = a < fn || b < tn;
}

static bool ls__layouts_for(ls_fix *f, const ls_layout_list *list, ls_lang target, HKL current) {
    const ls_layout *en = ls__pick(list, LS_LANG_EN, current), *fa = ls__pick(list, LS_LANG_FA, current);
    if (!en || !fa) { f->reason = "Needs English and Persian layouts"; return false; }
    f->en = ls_keymap_find(en->klid);
    f->fa = ls_keymap_find(fa->klid);
    f->target_hkl = target == LS_LANG_FA ? fa->hkl : en->hkl;
    return f->en && f->fa;
}

static bool ls__eligible(ls_fix *f, const ls_prefs *prefs, bool smart) {
    ls_uia_set_patient(!smart);
    bool found = ls_editor_probe(&f->ed);
    ls_uia_set_patient(false);
    if (!found) { f->reason = "No text field"; return false; }
    if (f->ed.password) { f->reason = "Protected field"; return false; }
    if (f->ed.restricted) { f->reason = "Restricted application"; return false; }
    if (f->ed.kind == LS_EDITOR_NONE) { f->reason = "Not supported in this app"; return false; }
    if (!f->ed.editable) { f->reason = "Read-only field"; return false; }
    if (smart && prefs) {
        wchar_t exe[64];
        ls_process_exe(f->ed.pid, exe, 64);
        if (ls_prefs_is_excluded(prefs, exe)) { f->reason = "Paused for this app"; return false; }
    }
    return true;
}

void ls_fix_manual(ls_fix *f, ls_lang target, const ls_layout_list *list, HKL current) {
    memset(f, 0, sizeof *f);
    f->state = LS_FIX_DECLINED;
    if (!ls_lexicon_load()) { f->reason = "Language data missing"; return; }
    if (!ls__eligible(f, NULL, false)) {
        /* an accessible editor (a browser) may build its accessibility tree only
         * when it is first asked: one more look, for an explicit request only */
        if (f->ed.kind != LS_EDITOR_NONE || f->ed.password || f->ed.restricted || !f->ed.focus) return;
        Sleep(200);
        if (!ls__eligible(f, NULL, false)) return;
    }
    bool got = f->ed.can_get_selection && ls_editor_get_selection(&f->ed, &f->sel);
    if (!got && f->ed.kind == LS_EDITOR_UIA) {
        /* a browser builds its accessibility tree when it is first asked: one more look */
        Sleep(200);
        got = ls__eligible(f, NULL, false) && f->ed.can_get_selection && ls_editor_get_selection(&f->ed, &f->sel);
        if (!got && f->reason) return;
    }
    if (!got) { f->reason = "Cannot read the selection"; return; }
    if (f->sel.len == 0) { f->state = LS_FIX_NOTHING; f->reason = "Select text first"; return; }

    if (f->sel.len < 0 || f->sel.len > LS_SEL_MAX) { f->reason = "Selection too long"; return; }
    {
        /* for the tests: what kind of text was selected (counts only, never the text) */
        int lat = 0, ar = 0;
        for (int i = 0; i < f->sel.len; i++) {
            wchar_t c = f->sel.text[i];
            if ((c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z')) lat++;
            else if (c >= 0x0600 && c <= 0x06FF) ar++;
        }
        g_sel_diag = (lat > 99 ? 99 : lat) * 1000000 + (ar > 99 ? 99 : ar) * 10000 + f->sel.len;   /* len <= LS_SEL_MAX */
    }
    char in[LS_CORR_MAX];
    int n = ls__to_u8(f->sel.text, f->sel.len, in, LS_CORR_MAX, NULL);
    if (n <= 0) { f->reason = "Selection too long"; return; }
    if (target == LS_LANG_NONE) {
        /* the shortcut: the other language, from the selection itself */
        int lat = 0, ar = 0;
        for (int i = 0; i < f->sel.len; i++) {
            wchar_t c = f->sel.text[i];
            if ((c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z')) lat++;
            else if (c >= 0x0600 && c <= 0x06FF) ar++;
        }
        if (lat && !ar) target = LS_LANG_FA;
        else if (ar && !lat) target = LS_LANG_EN;
        else {
            /* mixed: the language opposite to the current layout */
            ls_layout cur;
            memset(&cur, 0, sizeof cur);
            cur.klid = ls_kb_klid(current);
            ls_lang now = ls__lang_of(&cur);
            target = now == LS_LANG_EN ? LS_LANG_FA : now == LS_LANG_FA ? LS_LANG_EN : LS_LANG_NONE;
        }
        if (target == LS_LANG_NONE) { f->reason = "Choose English or Persian"; return; }
    }
    if (!ls__layouts_for(f, list, target, current)) return;

    ls_correct_opts o;
    memset(&o, 0, sizeof o);
    o.manual = true; o.target = target; o.en = f->en; o.fa = f->fa;
    static ls_correction c;
    if (!ls_correct(in, n, &o, &c)) { f->state = LS_FIX_NOTHING; f->reason = "Nothing to correct"; return; }
    f->from = c.from; f->to = c.to;
    f->olen = f->sel.len;
    if (f->olen < 0 || f->olen > LS_SEL_MAX) { f->state = LS_FIX_DECLINED; f->reason = "Selection too long"; return; }
    memcpy(f->original, f->sel.text, (size_t)f->olen * sizeof(wchar_t));
    f->clen = ls__to_u16(c.text, c.text_len, f->corrected, LS_SEL_MAX + 1);
    if (f->clen <= 0) { f->reason = "Result too long"; return; }
    f->span_start = f->sel.start;
    f->span_end = f->sel.end;
    f->confidence = c.confidence;
    ls__preview(f, in, n, c.text, c.text_len);
    f->state = c.ambiguous ? LS_FIX_PREVIEW : LS_FIX_READY;
}

/* ---- the last correction, for Instant Undo ---- */

static struct {
    bool valid;
    ls_editor ed;
    int start;
    wchar_t original[LS_SEL_MAX + 1], corrected[LS_SEL_MAX + 1];
    int olen, clen;
    HKL previous;
    ULONGLONG at;
} U;

void ls_fix_forget_undo(void) { SecureZeroMemory(&U, sizeof U); }

static void ls__remember(const ls_fix *f) {
    ls_fix_forget_undo();
    U.valid = true;
    U.ed = f->ed;
    U.start = f->span_start;
    memcpy(U.original, f->original, (size_t)f->olen * sizeof(wchar_t)); U.olen = f->olen;
    memcpy(U.corrected, f->corrected, (size_t)f->clen * sizeof(wchar_t)); U.clen = f->clen;
    U.previous = f->previous_hkl;
    U.at = GetTickCount64();
}

static bool g_trailing_space = true;
void ls_fix_set_trailing_space(bool on) { g_trailing_space = on; }

static bool ls__is_punct(wchar_t ch) {
    return (ch < 128 && ispunct((int)ch)) || ch == 0x060C || ch == 0x061B || ch == 0x061F || ch == 0x06D4 ||
           ch == 0x00AB || ch == 0x00BB || ch == 0x2026;
}
static bool ls__is_space(wchar_t ch) { return ch == L' ' || ch == L'\t' || ch == 0x00A0; }
static bool ls__is_eol(wchar_t ch) { return ch == 0 || ch == L'\r' || ch == L'\n'; }

/* What follows the span decides the separator: at the end of a line, one space
 * is added; one existing space before the end of the line is reused (the caret
 * goes after it); before punctuation or more text, nothing. */
typedef enum { LS_SEP_NONE, LS_SEP_ADD, LS_SEP_REUSE } ls_sep;
static ls_sep ls__separator(const ls_fix *f, int span_end) {
    if (!g_trailing_space || f->clen <= 0) return LS_SEP_NONE;
    wchar_t last = f->corrected[f->clen - 1];
    if (ls__is_space(last) || ls__is_punct(last)) return LS_SEP_NONE;
    for (int i = 0; i < f->clen; i++)                       /* a multi-line selection is an edit, not typing */
        if (f->corrected[i] == L'\r' || f->corrected[i] == L'\n') return LS_SEP_NONE;
    wchar_t next[16] = { 0 };
    int n = 0;
    if (!ls_editor_read_range(&f->ed, span_end, span_end + 1, next, 16, &n) || n <= 0) next[0] = 0;   /* past the end: end of text */
    else if (!ls_editor_read_range(&f->ed, span_end, span_end + 2, next, 16, &n) || n < 2) next[1] = 0;
    if (ls__is_eol(next[0])) return LS_SEP_ADD;
    if (ls__is_space(next[0]) && ls__is_eol(next[1])) return LS_SEP_REUSE;
    return LS_SEP_NONE;
}

/* Applies a READY or PREVIEW (confirmed) correction once. The result is one
 * EM_REPLACESEL (the corrected text and, at a typing boundary, its separator),
 * so the editor's own undo and Instant Undo each see a single step. Afterwards
 * the selection is collapsed explicitly at the logical end, so the next
 * keystroke appends instead of replacing. */
ls_replace_status ls_fix_apply(ls_fix *f) {
    if (f->state != LS_FIX_READY && f->state != LS_FIX_PREVIEW) return LS_REPLACE_FAILED;
    f->state = LS_FIX_APPLIED;                          /* never twice, whatever happens next */
    static ls_selection expect;                         /* one UI thread: kept off the stack */
    expect = f->sel;
    int keep_after = 0;                                 /* smart: characters typed after the span, kept */
    if (f->smart) {
        /* the span must still hold exactly the text the suggestion was built from */
        static wchar_t now[LS_SEL_MAX + 1];
        int nlen = 0;
        if (!ls_editor_same_target(&f->ed) || !ls_editor_read_range(&f->ed, f->span_start, f->span_end, now, LS_SEL_MAX + 1, &nlen) ||
            nlen != f->olen || memcmp(now, f->original, (size_t)f->olen * sizeof(wchar_t)) != 0) { f->text = LS_REPLACE_TARGET_CHANGED; return f->text; }
        /* the caret goes back after what was typed behind the span, only when it is still where it was */
        static ls_selection cur;
        if (ls_editor_get_selection(&f->ed, &cur) && cur.start == f->caret && cur.end == f->caret)
            keep_after = f->caret - f->span_end;
        if (keep_after < 0) keep_after = 0;
        if (!ls_editor_select(&f->ed, f->span_start, f->span_end) || !ls_editor_get_selection(&f->ed, &expect) ||
            expect.len != f->olen || memcmp(expect.text, f->original, (size_t)f->olen * sizeof(wchar_t)) != 0) {
            f->text = LS_REPLACE_TARGET_CHANGED; return f->text;
        }
    }
    ls_sep sep = keep_after > 0 ? LS_SEP_NONE : ls__separator(f, f->span_end);
    if (sep == LS_SEP_ADD && f->clen < LS_SEL_MAX) {
        f->corrected[f->clen++] = L' ';
        f->separator = true;
    }
    f->text = ls_editor_replace(&f->ed, &expect, f->corrected, f->clen);
    if (f->text != LS_REPLACE_OK) {
        if (f->separator) { f->clen--; f->separator = false; }
        return f->text;
    }
    int caret = ls_editor_advance(&f->ed, f->span_start, f->corrected, f->clen);
    if (keep_after > 0) caret += keep_after;
    else if (sep == LS_SEP_REUSE) caret += 1;
    f->final_caret = caret;
    /* an explicit collapsed selection: editors and text services see a plain caret */
    if (!ls_editor_select(&f->ed, caret, caret)) f->text = LS_REPLACE_UNVERIFIED;
    if (f->text == LS_REPLACE_OK) ls__remember(f);
    return f->text;
}

void ls_fix_settle_caret(const ls_fix *f) {
    if (f->state != LS_FIX_APPLIED || f->text != LS_REPLACE_OK || !ls_editor_same_target(&f->ed)) return;
    static ls_selection now;
    if (!ls_editor_get_selection(&f->ed, &now)) return;
    if (now.start == now.end) return;                                   /* a caret: fine */
    /* the corrected span (or it and its separator) selected again: collapse it */
    int s = f->span_start, e = ls_editor_advance(&f->ed, f->span_start, f->corrected, f->clen);
    if (now.start == s && (now.end == e || now.end == f->final_caret)) ls_editor_select(&f->ed, f->final_caret, f->final_caret);
}

/* Restores the last correction if its span is still exactly what we wrote. */
bool ls_fix_undo(HKL *restore_layout, const char **reason) {
    *restore_layout = NULL;
    if (!U.valid) { *reason = "Nothing to undo"; return false; }
    if (GetTickCount64() - U.at > LS_UNDO_SECONDS * 1000ull) { ls_fix_forget_undo(); *reason = "Undo expired"; return false; }
    if (!ls_editor_same_target(&U.ed)) { *reason = "Different window"; return false; }
    static wchar_t now[LS_SEL_MAX + 1];
    int end = ls_editor_advance(&U.ed, U.start, U.corrected, U.clen), nlen = 0;
    if (!ls_editor_read_range(&U.ed, U.start, end, now, LS_SEL_MAX + 1, &nlen) || nlen != U.clen ||
        memcmp(now, U.corrected, (size_t)U.clen * sizeof(wchar_t)) != 0) {
        ls_fix_forget_undo();
        *reason = "Text changed since";
        return false;
    }
    static ls_selection expect;
    if (!ls_editor_select(&U.ed, U.start, end) || !ls_editor_get_selection(&U.ed, &expect)) { *reason = "Cannot select"; return false; }
    ls_replace_status st = ls_editor_replace(&U.ed, &expect, U.original, U.olen);
    *restore_layout = st == LS_REPLACE_OK ? U.previous : NULL;
    *reason = st == LS_REPLACE_OK ? "Undone" : "Undo not verified";
    ls_fix_forget_undo();                               /* one step; no correction/undo loops */
    return st == LS_REPLACE_OK;
}

/* ---- smart correction ---- */

void ls_fix_smart(ls_fix *f, const ls_prefs *prefs, const ls_layout_list *list, HKL current) {
    memset(f, 0, sizeof *f);
    f->state = LS_FIX_DECLINED;
    f->smart = true;
    if (!prefs || prefs->smart == LS_SMART_OFF || !ls_lexicon_load()) return;
    if (!ls__eligible(f, prefs, true) || !f->ed.can_observe) return;
    ls_caret_context cc;
    if (!ls_editor_caret_context(&f->ed, &cc) || cc.len == 0) return;
    /* never in the middle of a word being typed */
    if (!cc.after_caret_is_space) return;
    char in[LS_CORR_MAX];
    static int map[LS_CORR_MAX + 1];
    /* rich web editors keep a typed trailing or doubled space as NO-BREAK SPACE:
     * for the analysis it is a space (the editor's own text is what is verified) */
    static wchar_t norm[LS_CONTEXT_CHARS + 1];
    for (int i = 0; i <= cc.len; i++) norm[i] = cc.text[i] == 0x00A0 ? L' ' : cc.text[i];
    int n = ls__to_u8(norm, cc.len, in, LS_CORR_MAX, map);
    if (n <= 0) return;
    const ls_layout *en = ls__pick(list, LS_LANG_EN, current), *fa = ls__pick(list, LS_LANG_FA, current);
    if (!en || !fa) return;
    f->en = ls_keymap_find(en->klid);
    f->fa = ls_keymap_find(fa->klid);
    ls_correct_opts o;
    memset(&o, 0, sizeof o);
    o.en = f->en; o.fa = f->fa;
    static ls_correction c;
    if (!ls_correct(in, n, &o, &c) || c.confidence == LS_CONF_LOW) { f->state = LS_FIX_NOTHING; return; }
    /* the segment must end at the caret (only spaces after it) */
    for (int i = c.seg_end; i < n; i++) if (in[i] != ' ' && in[i] != '\t') { f->state = LS_FIX_NOTHING; return; }
    /* the source language must be what the foreground uses now: typing English
     * on a Persian layout means the layout is Persian */
    f->from = c.from; f->to = c.to;
    f->target_hkl = c.to == LS_LANG_FA ? fa->hkl : en->hkl;
    f->span_start = cc.pos[map[c.seg_start]];
    f->span_end = cc.pos[map[c.seg_end]];
    f->olen = map[c.seg_end] - map[c.seg_start];
    f->caret = cc.caret;
    if (f->olen <= 0 || f->olen > LS_SEL_MAX) { f->state = LS_FIX_NOTHING; return; }
    memcpy(f->original, cc.text + map[c.seg_start], (size_t)f->olen * sizeof(wchar_t));
    f->clen = ls__to_u16(c.seg_text, c.seg_len, f->corrected, LS_SEL_MAX + 1);
    if (f->clen <= 0) { f->state = LS_FIX_NOTHING; return; }
    f->confidence = c.confidence;
    ls__preview(f, in + c.seg_start, c.seg_end - c.seg_start, c.seg_text, c.seg_len);
    /* a fingerprint of the span, for dismissal suppression (no text kept) */
    uint32_t h = 2166136261u;
    for (int i = 0; i < f->olen; i++) { h ^= (uint32_t)f->original[i]; h *= 16777619u; }
    h ^= (uint32_t)(ULONG_PTR)f->ed.focus; h *= 16777619u;
    for (int i = 0; i < f->ed.rid_len; i++) { h ^= (uint32_t)f->ed.rid[i]; h *= 16777619u; }
    h ^= (uint32_t)f->span_start;
    f->fingerprint = h;
    f->state = LS_FIX_PREVIEW;
}
