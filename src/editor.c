/*
 * LangSwitch: editor access for text correction (see include/ls_win.h).
 *
 * One small capability model, two adapters:
 *
 *  - WIN32_EDIT: standard Edit and RichEdit controls in another process,
 *    driven with the edit messages Windows marshals across processes
 *    (EM_GETSEL, EM_LINEFROMCHAR, EM_LINEINDEX, EM_LINELENGTH, EM_GETLINE,
 *    EM_SETSEL, EM_REPLACESEL). Exact range, replacement, verification and an
 *    undoable edit. Only the lines that hold the selection are read.
 *  - UIA: anything else that exposes an editable, non-sensitive text control
 *    through UI Automation (src/uia.c): browsers and other accessible editors.
 *    Unknown controls fail closed.
 *
 * Eligibility is decided before any text is read: the control must be the
 * focused control of the foreground window, enabled, editable (not
 * ES_READONLY), not a password field (ES_PASSWORD style and a zero
 * EM_GETPASSWORDCHAR), and reachable (UIPI: an elevated target refuses the
 * messages and nothing happens).
 */
#include "ls_win.h"

#include <string.h>
#include <wchar.h>

#define LS__MSG_TIMEOUT 300

static bool ls__send(HWND w, UINT msg, WPARAM wp, LPARAM lp, DWORD_PTR *out) {
    DWORD_PTR r = 0;
    SetLastError(0);
    if (!SendMessageTimeoutW(w, msg, wp, lp, SMTO_ABORTIFHUNG | SMTO_BLOCK, LS__MSG_TIMEOUT, &r)) return false;
    if (out) *out = r;
    return true;
}

static ls_editor_kind ls__base_kind(const wchar_t *cls, bool *rich) {
    *rich = false;
    if (!_wcsicmp(cls, L"Edit")) return LS_EDITOR_WIN32_EDIT;
    if (!_wcsicmp(cls, L"RichEdit20W") || !_wcsicmp(cls, L"RICHEDIT50W") || !_wcsicmp(cls, L"RichEditD2DPT")) {
        *rich = true;
        return LS_EDITOR_WIN32_EDIT;
    }
    return LS_EDITOR_NONE;
}

/* The control's own class, or the system control it is built on: Windows
 * Forms superclasses Edit and RichEdit as "WindowsForms10.<base>.app.<n>.<id>"
 * (same window procedure, same messages); other toolkits that superclass Edit
 * are recognized through RealGetWindowClass. */
static ls_editor_kind ls__class_kind_of(HWND w, const wchar_t *cls, bool *rich) {
    ls_editor_kind k = ls__base_kind(cls, rich);
    if (k != LS_EDITOR_NONE) return k;
    static const wchar_t wf[] = L"WindowsForms10.";
    size_t n = wcslen(wf);
    if (!_wcsnicmp(cls, wf, n)) {
        wchar_t base[32];
        size_t i = 0;
        for (const wchar_t *p = cls + n; *p && *p != L'.' && i < 31; p++) base[i++] = *p;
        base[i] = 0;
        if (!wcsncmp(cls + n + i, L".app.", 5)) {
            k = ls__base_kind(base, rich);
            if (k != LS_EDITOR_NONE) return k;
        }
    }
    wchar_t real[64];
    if (w && RealGetWindowClassW(w, real, 64) > 0 && _wcsicmp(real, cls) != 0) return ls__base_kind(real, rich);
    return LS_EDITOR_NONE;
}

bool ls_editor_probe(ls_editor *e) {
    memset(e, 0, sizeof *e);
    HWND top = GetForegroundWindow();
    if (!top) return false;
    e->top = top;
    e->tid = GetWindowThreadProcessId(top, &e->pid);
    if (e->pid == GetCurrentProcessId()) return false;
    GUITHREADINFO gi;
    memset(&gi, 0, sizeof gi);
    gi.cbSize = sizeof gi;
    if (!GetGUIThreadInfo(e->tid, &gi) || !gi.hwndFocus) return false;
    e->focus = gi.hwndFocus;
    GetClassNameW(e->focus, e->cls, (int)(sizeof e->cls / sizeof e->cls[0]));
    bool rich;
    e->kind = ls__class_kind_of(e->focus, e->cls, &rich);
    e->rich = rich;
    if (e->kind == LS_EDITOR_NONE) {                       /* not a Win32 edit control: UI Automation */
        ls_uia_probe(e);
        return true;
    }
    e->type_name = rich ? "RichEdit control" : "Win32 Edit control";
    e->tier = LS_TIER_D;

    LONG_PTR style = GetWindowLongPtrW(e->focus, GWL_STYLE);
    e->multiline = (style & ES_MULTILINE) != 0;
    e->readonly = (style & ES_READONLY) != 0;
    e->password = (style & ES_PASSWORD) != 0;
    if (!e->password && !rich) {
        DWORD_PTR pc = 0;
        if (!ls__send(e->focus, EM_GETPASSWORDCHAR, 0, 0, &pc)) { e->kind = LS_EDITOR_NONE; return true; }
        if (pc) e->password = true;
    }
    if (!IsWindowEnabled(e->focus) || !IsWindowVisible(e->focus)) e->readonly = true;
    e->editable = !e->readonly && !e->password;
    if (e->editable) {
        DWORD_PTR sel;
        if (!ls__send(e->focus, EM_GETSEL, 0, 0, &sel)) { e->kind = LS_EDITOR_NONE; e->editable = false; return true; }
        e->can_get_selection = e->can_replace = e->can_verify = e->can_undo = true;
        e->can_observe = true;
        e->tier = LS_TIER_A;
    }
    return true;
}

bool ls_editor_same_target(const ls_editor *a) {
    ls_editor now;
    if (!ls_editor_probe(&now)) return false;
    if (now.top != a->top || now.focus != a->focus || now.pid != a->pid || now.kind != a->kind || !now.editable || now.password) return false;
    if (a->kind == LS_EDITOR_UIA)                          /* the same element, not just the same window */
        return now.rid_len == a->rid_len && !memcmp(now.rid, a->rid, (size_t)now.rid_len * sizeof(int));
    return true;
}

/* Reads the text of lines [l0, l1] with their real line breaks into buf.
 * *base receives the character index of line l0's start. */
static bool ls__is_rich(HWND w) {
    wchar_t cls[64];
    bool rich = false;
    return GetClassNameW(w, cls, 64) > 0 && ls__class_kind_of(w, cls, &rich) == LS_EDITOR_WIN32_EDIT && rich;
}

/* RichEdit: EM_GETLINE does not come back across processes, so the text is
 * read with WM_GETTEXT (bounded; longer documents are refused) and its CR LF
 * pairs are folded to RichEdit's own CR, which is how its character
 * positions count a paragraph break. */
static int ls__read_lines_rich(HWND w, int l0, int l1, wchar_t *buf, int cap, int *base) {
    DWORD_PTR total, idx0, idx1, len1;
    if (!ls__send(w, WM_GETTEXTLENGTH, 0, 0, &total) || total + 2 > LS_EDIT_MAX) return -1;
    if (!ls__send(w, EM_LINEINDEX, (WPARAM)l0, 0, &idx0) || (LONG_PTR)idx0 < 0) return -1;
    if (!ls__send(w, EM_LINEINDEX, (WPARAM)l1, 0, &idx1) || (LONG_PTR)idx1 < 0) return -1;
    if (!ls__send(w, EM_LINELENGTH, (WPARAM)idx1, 0, &len1)) return -1;
    static wchar_t all[LS_EDIT_MAX + 2];
    DWORD_PTR got;
    if (!ls__send(w, WM_GETTEXT, (WPARAM)(total + 1), (LPARAM)all, &got) || got > total) return -1;
    int n = 0;
    for (DWORD_PTR i = 0; i < got; i++) {
        if (all[i] == L'\r' && i + 1 < got && all[i + 1] == L'\n') continue;   /* CR LF counts as one */
        all[n++] = all[i] == L'\n' ? L'\r' : all[i];
    }
    int from = (int)idx0, to = (int)(idx1 + len1);
    if (from > n || to > n || to < from || to - from + 1 > cap) return -1;
    memcpy(buf, all + from, (size_t)(to - from) * sizeof(wchar_t));
    buf[to - from] = 0;
    *base = from;
    return to - from;
}

static int ls__read_lines(HWND w, int l0, int l1, wchar_t *buf, int cap, int *base) {
    if (ls__is_rich(w)) return ls__read_lines_rich(w, l0, l1, buf, cap, base);
    int o = 0;
    DWORD_PTR idx0;
    if (!ls__send(w, EM_LINEINDEX, (WPARAM)l0, 0, &idx0) || (LONG_PTR)idx0 < 0) return -1;
    *base = (int)idx0;
    for (int l = l0; l <= l1; l++) {
        DWORD_PTR idx, len;
        if (!ls__send(w, EM_LINEINDEX, (WPARAM)l, 0, &idx) || (LONG_PTR)idx < 0) return -1;
        if (!ls__send(w, EM_LINELENGTH, (WPARAM)idx, 0, &len)) return -1;
        if (o + (int)len + 3 >= cap || len > 0xFFFF) return -1;
        if (len > 0) {
            static wchar_t tmp[LS_EDIT_MAX + 2];   /* one UI thread: kept off the stack */
            if (len + 1 > LS_EDIT_MAX) return -1;
            tmp[0] = (wchar_t)(len + 1);              /* EM_GETLINE: buffer size in the first WORD */
            DWORD_PTR got;
            if (!ls__send(w, EM_GETLINE, (WPARAM)l, (LPARAM)tmp, &got) || got != len) return -1;
            memcpy(buf + o, tmp, len * sizeof(wchar_t));
            o += (int)len;
        }
        if (l < l1) {
            DWORD_PTR next;
            if (!ls__send(w, EM_LINEINDEX, (WPARAM)(l + 1), 0, &next) || (LONG_PTR)next < 0) return -1;
            int brk = (int)next - (int)idx - (int)len;      /* 2 for \r\n, 1 for RichEdit's \r, 0 for a soft wrap */
            if (brk < 0 || brk > 3) return -1;
            static const wchar_t crlf[] = L"\r\n\n";
            for (int k = 0; k < brk; k++) buf[o++] = (brk == 1) ? L'\r' : crlf[k];
        }
    }
    buf[o] = 0;
    return o;
}

static bool ls__get_sel(HWND w, int *s, int *e) {
    DWORD start = 0, end = 0;
    DWORD_PTR r;
    if (!ls__send(w, EM_GETSEL, (WPARAM)&start, (LPARAM)&end, &r)) return false;
    if (start == 0 && end == 0 && r != 0) { start = LOWORD(r); end = HIWORD(r); }   /* pointers not filled */
    *s = (int)start; *e = (int)end;
    return *s >= 0 && *e >= *s;
}

bool ls_editor_get_selection(const ls_editor *e, ls_selection *sel) {
    memset(sel, 0, sizeof *sel);
    if (e->kind == LS_EDITOR_UIA) return e->can_get_selection && ls_uia_get_selection(e, sel);
    if (e->kind != LS_EDITOR_WIN32_EDIT || !e->can_get_selection) return false;
    int s, t;
    if (!ls__get_sel(e->focus, &s, &t)) return false;
    sel->start = s; sel->end = t;
    if (t - s > LS_SEL_MAX) return false;
    DWORD_PTR l0, l1;
    if (!ls__send(e->focus, EM_LINEFROMCHAR, (WPARAM)s, 0, &l0) || !ls__send(e->focus, EM_LINEFROMCHAR, (WPARAM)t, 0, &l1)) return false;
    int base = 0;
    int n = ls__read_lines(e->focus, (int)l0, (int)l1, sel->context, LS_EDIT_MAX, &base);
    if (n < 0 || s < base || t - base > n) return false;
    sel->line0 = (int)l0; sel->line1 = (int)l1;
    sel->base = base;
    sel->context_len = n;
    sel->len = t - s;
    memcpy(sel->text, sel->context + (s - base), (size_t)sel->len * sizeof(wchar_t));
    sel->text[sel->len] = 0;
    sel->valid = true;
    return true;
}

/* Reads the characters [pos, pos + len) of a Win32 edit control by lines. */
static bool ls__read_range(HWND w, int pos, int len, wchar_t *out, int *line_base, wchar_t *ctx, int *ctx_len) {
    DWORD_PTR l0, l1;
    if (!ls__send(w, EM_LINEFROMCHAR, (WPARAM)pos, 0, &l0) || !ls__send(w, EM_LINEFROMCHAR, (WPARAM)(pos + len), 0, &l1)) return false;
    int base = 0;
    int n = ls__read_lines(w, (int)l0, (int)l1, ctx, LS_EDIT_MAX, &base);
    if (n < 0 || pos < base || pos + len - base > n) return false;
    memcpy(out, ctx + (pos - base), (size_t)len * sizeof(wchar_t));
    out[len] = 0;
    *line_base = base;
    *ctx_len = n;
    return true;
}

ls_replace_status ls_editor_replace(const ls_editor *e, const ls_selection *expect, const wchar_t *with, int with_len) {
    if (e->kind == LS_EDITOR_UIA) {
        if (!e->can_replace || !expect->valid) return LS_REPLACE_UNSUPPORTED;
        if (with_len <= 0 || with_len > LS_SEL_MAX) return LS_REPLACE_FAILED;
        if (with_len == expect->len && !memcmp(with, expect->text, (size_t)with_len * sizeof(wchar_t))) return LS_REPLACE_FAILED;
        if (!ls_editor_same_target(e)) return LS_REPLACE_TARGET_CHANGED;
        return ls_uia_replace(e, expect, with, with_len);
    }
    if (e->kind != LS_EDITOR_WIN32_EDIT || !e->can_replace || !expect->valid) return LS_REPLACE_UNSUPPORTED;
    if (with_len <= 0 || with_len > LS_SEL_MAX) return LS_REPLACE_FAILED;
    if (with_len == expect->len && !memcmp(with, expect->text, (size_t)with_len * sizeof(wchar_t))) return LS_REPLACE_FAILED;
    /* 1. the same window, control and selection, and the same text in it */
    if (!ls_editor_same_target(e)) return LS_REPLACE_TARGET_CHANGED;
    static ls_selection now;
    if (!ls_editor_get_selection(e, &now) || now.start != expect->start || now.end != expect->end ||
        now.len != expect->len || memcmp(now.text, expect->text, (size_t)now.len * sizeof(wchar_t)) != 0)
        return LS_REPLACE_TARGET_CHANGED;
    /* the text around the selection, to check it is untouched afterwards */
    int pre = expect->start - now.base, post_len = now.context_len - (expect->end - now.base);
    static wchar_t before[LS_EDIT_MAX], after[LS_EDIT_MAX];
    memcpy(before, now.context, (size_t)pre * sizeof(wchar_t));
    memcpy(after, now.context + (expect->end - now.base), (size_t)post_len * sizeof(wchar_t));

    /* 2. one undoable replacement */
    static wchar_t buf[LS_SEL_MAX + 1];
    memcpy(buf, with, (size_t)with_len * sizeof(wchar_t));
    buf[with_len] = 0;
    DWORD_PTR r;
    if (!ls__send(e->focus, EM_REPLACESEL, TRUE, (LPARAM)buf, &r)) return LS_REPLACE_FAILED;

    /* 3. verify: caret after the new text, new text in place, surroundings unchanged */
    int s, t;
    if (!ls__get_sel(e->focus, &s, &t)) return LS_REPLACE_UNVERIFIED;
    if (s != expect->start + with_len || t != s) return LS_REPLACE_UNVERIFIED;
    static wchar_t got[LS_SEL_MAX + 1], ctx[LS_EDIT_MAX];
    int base, n;
    if (!ls__read_range(e->focus, expect->start, with_len, got, &base, ctx, &n)) return LS_REPLACE_UNVERIFIED;
    if (memcmp(got, with, (size_t)with_len * sizeof(wchar_t)) != 0) return LS_REPLACE_UNVERIFIED;
    int pre2 = expect->start - base;
    if (pre2 != pre || memcmp(ctx, before, (size_t)pre * sizeof(wchar_t)) != 0) return LS_REPLACE_UNVERIFIED;
    int tail = n - (pre2 + with_len);
    if (tail < post_len || memcmp(ctx + pre2 + with_len, after, (size_t)post_len * sizeof(wchar_t)) != 0) return LS_REPLACE_UNVERIFIED;
    return LS_REPLACE_OK;
}

bool ls_editor_read_at(const ls_editor *e, int pos, int len, wchar_t *out) {
    if (e->kind == LS_EDITOR_UIA) return ls_uia_read(e, pos, pos + len, out, LS_SEL_MAX + 1, NULL);
    if (e->kind != LS_EDITOR_WIN32_EDIT || len < 0 || len > LS_SEL_MAX) return false;
    static wchar_t ctx[LS_EDIT_MAX];
    int base, n;
    return ls__read_range(e->focus, pos, len, out, &base, ctx, &n);
}

bool ls_editor_read_range(const ls_editor *e, int start, int end, wchar_t *out, int cap, int *len) {
    if (start < 0 || end < start || end - start > LS_SEL_MAX) return false;
    if (e->kind == LS_EDITOR_UIA) return ls_uia_read(e, start, end, out, cap, len);
    if (end - start >= cap || !ls_editor_read_at(e, start, end - start, out)) return false;
    if (len) *len = end - start;
    return true;
}

int ls_editor_advance(const ls_editor *e, int pos, const wchar_t *text, int len) {
    if (e->kind == LS_EDITOR_UIA)
        return e->text_api == LS_TEXT_IA2 ? pos + len : pos + ls_u16_cluster_count((const uint16_t *)text, len);
    return pos + len;
}

bool ls_editor_select(const ls_editor *e, int start, int end) {
    if (e->kind == LS_EDITOR_UIA) return ls_uia_select(e, start, end);
    if (e->kind != LS_EDITOR_WIN32_EDIT) return false;
    DWORD_PTR r;
    if (!ls__send(e->focus, EM_SETSEL, (WPARAM)start, (LPARAM)end, &r)) return false;
    int s, t;
    return ls__get_sel(e->focus, &s, &t) && s == start && t == end;
}

bool ls_editor_caret_context(const ls_editor *e, ls_caret_context *c) {
    memset(c, 0, sizeof *c);
    if (e->kind == LS_EDITOR_UIA) return e->can_observe && ls_uia_caret_context(e, c);
    if (e->kind != LS_EDITOR_WIN32_EDIT || !e->can_observe) return false;
    int s, t;
    if (!ls__get_sel(e->focus, &s, &t) || s != t) return false;     /* a selection: not typing */
    DWORD_PTR line;
    if (!ls__send(e->focus, EM_LINEFROMCHAR, (WPARAM)s, 0, &line)) return false;
    static wchar_t ctx[LS_EDIT_MAX];
    int base = 0;
    int n = ls__read_lines(e->focus, (int)line, (int)line, ctx, LS_EDIT_MAX, &base);
    if (n < 0 || s < base || s - base > n) return false;
    int caret = s - base;
    int from = caret > LS_CONTEXT_CHARS ? caret - LS_CONTEXT_CHARS : 0;
    c->start = base + from;
    c->caret = s;
    c->len = caret - from;
    memcpy(c->text, ctx + from, (size_t)c->len * sizeof(wchar_t));
    c->text[c->len] = 0;
    for (int i = 0; i <= c->len; i++) c->pos[i] = c->start + i;
    c->after_caret_is_space = caret >= n || ctx[caret] == L' ' || ctx[caret] == L'\t';
    c->valid = true;
    return true;
}
