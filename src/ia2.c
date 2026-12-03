/*
 * LangSwitch: IAccessible2 text access (see src/ls_ia2.h).
 *
 * Only the parts of IAccessible2 that text correction needs are declared here
 * (IAccessibleText, IAccessibleHypertext), in C, from the published
 * IAccessible2 1.3 interface definitions (BSD licensed; see
 * THIRD_PARTY_NOTICES.md). Nothing is linked: the interfaces are reached with
 * QueryService / QueryInterface on the editor's own accessible object.
 *
 * The editor's accessible object comes from uia.c (the verified element's
 * LegacyIAccessible pattern, else ls_ia2_focus_in_window: the focus chain of
 * the window's MSAA object, oleacc.dll loaded from System32 at run time, no
 * import, accepted only on the element's own rectangle). Then IAccessible2
 * text is asked for. Protected or read-only objects are
 * refused before any text is read.
 */
#define COBJMACROS
#include "ls_ia2.h"

#include <ole2.h>
#include <oleauto.h>
#include <oleacc.h>
#include <servprov.h>

#include <stdlib.h>
#include <string.h>

/* ---- interface declarations (IAccessible2 1.3) ---- */

static const GUID LS_IID_IAccessible = { 0x618736e0, 0x3c3d, 0x11cf, { 0x81, 0x0c, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71 } };
static const GUID LS_IID_IServiceProvider = { 0x6d5140c1, 0x7436, 0x11ce, { 0x80, 0x34, 0x00, 0xaa, 0x00, 0x60, 0x09, 0xfa } };
static const GUID LS_IID_IAccessible2 = { 0xe89f726e, 0xc4f4, 0x4c19, { 0xbb, 0x19, 0xb6, 0x47, 0xd7, 0xfa, 0x84, 0x78 } };
static const GUID LS_IID_IAccessibleText = { 0x24fd2ffb, 0x3aad, 0x4a08, { 0x83, 0x35, 0xa3, 0xad, 0x89, 0xc0, 0xfb, 0x4b } };
static const GUID LS_IID_IAccessibleHypertext = { 0x6b4f8bbf, 0xf1f2, 0x418a, { 0xb3, 0x5e, 0xa1, 0x95, 0xbc, 0x41, 0x03, 0xb9 } };

typedef struct ls_atext ls_atext;
typedef struct ls_atext_vtbl {
    HRESULT (STDMETHODCALLTYPE *QueryInterface)(ls_atext *, REFIID, void **);
    ULONG (STDMETHODCALLTYPE *AddRef)(ls_atext *);
    ULONG (STDMETHODCALLTYPE *Release)(ls_atext *);
    HRESULT (STDMETHODCALLTYPE *addSelection)(ls_atext *, long, long);
    HRESULT (STDMETHODCALLTYPE *get_attributes)(ls_atext *, long, long *, long *, BSTR *);
    HRESULT (STDMETHODCALLTYPE *get_caretOffset)(ls_atext *, long *);
    HRESULT (STDMETHODCALLTYPE *get_characterExtents)(ls_atext *, long, int, long *, long *, long *, long *);
    HRESULT (STDMETHODCALLTYPE *get_nSelections)(ls_atext *, long *);
    HRESULT (STDMETHODCALLTYPE *get_offsetAtPoint)(ls_atext *, long, long, int, long *);
    HRESULT (STDMETHODCALLTYPE *get_selection)(ls_atext *, long, long *, long *);
    HRESULT (STDMETHODCALLTYPE *get_text)(ls_atext *, long, long, BSTR *);
    HRESULT (STDMETHODCALLTYPE *get_textBeforeOffset)(ls_atext *, long, int, long *, long *, BSTR *);
    HRESULT (STDMETHODCALLTYPE *get_textAfterOffset)(ls_atext *, long, int, long *, long *, BSTR *);
    HRESULT (STDMETHODCALLTYPE *get_textAtOffset)(ls_atext *, long, int, long *, long *, BSTR *);
    HRESULT (STDMETHODCALLTYPE *removeSelection)(ls_atext *, long);
    HRESULT (STDMETHODCALLTYPE *setCaretOffset)(ls_atext *, long);
    HRESULT (STDMETHODCALLTYPE *setSelection)(ls_atext *, long, long, long);
    HRESULT (STDMETHODCALLTYPE *get_nCharacters)(ls_atext *, long *);
    HRESULT (STDMETHODCALLTYPE *scrollSubstringTo)(ls_atext *, long, long, int);
    HRESULT (STDMETHODCALLTYPE *scrollSubstringToPoint)(ls_atext *, long, long, int, long, long);
    HRESULT (STDMETHODCALLTYPE *get_newText)(ls_atext *, void *);
    HRESULT (STDMETHODCALLTYPE *get_oldText)(ls_atext *, void *);
    /* IAccessibleHypertext (only valid on an object obtained as one) */
    HRESULT (STDMETHODCALLTYPE *get_nHyperlinks)(ls_atext *, long *);
    HRESULT (STDMETHODCALLTYPE *get_hyperlink)(ls_atext *, long, IUnknown **);
    HRESULT (STDMETHODCALLTYPE *get_hyperlinkIndex)(ls_atext *, long, long *);
} ls_atext_vtbl;
struct ls_atext { const ls_atext_vtbl *v; };

static ls_atext *T(IUnknown *u) { return (ls_atext *)(void *)u; }

static void ls__rel(void *p) {
    if (p) IUnknown_Release((IUnknown *)p);
}

/* ---- the editor's accessible object ---- */

typedef HRESULT (WINAPI *ls__aofw_fn)(HWND, DWORD, REFIID, void **);
static ls__aofw_fn ls__aofw(void) {
    static ls__aofw_fn fn;
    static bool tried;
    if (!tried) {
        tried = true;
        HMODULE m = LoadLibraryExW(L"oleacc.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
        FARPROC p = m ? GetProcAddress(m, "AccessibleObjectFromWindow") : NULL;
        if (p) memcpy(&fn, &p, sizeof fn);
    }
    return fn;
}

static bool ls__same_rect(IAccessible *acc, const RECT *r) {
    long x = 0, y = 0, w = 0, h = 0;
    VARIANT self;
    VariantInit(&self);
    self.vt = VT_I4;
    self.lVal = CHILDID_SELF;
    if (FAILED(IAccessible_accLocation(acc, &x, &y, &w, &h, self))) return false;
    return w > 0 && h > 0 && labs(x - r->left) <= 1 && labs(y - r->top) <= 1 && labs(x + w - r->right) <= 1 && labs(y + h - r->bottom) <= 1;
}

IUnknown *ls_ia2_focus_in_window(HWND w, const RECT *must_match) {
    ls__aofw_fn aofw = ls__aofw();
    IAccessible *acc = NULL;
    if (!aofw || !w || FAILED(aofw(w, (DWORD)OBJID_CLIENT, &LS_IID_IAccessible, (void **)&acc)) || !acc) return NULL;
    for (int i = 0; i < 32; i++) {
        VARIANT v;
        VariantInit(&v);
        if (FAILED(IAccessible_get_accFocus(acc, &v))) { VariantClear(&v); break; }
        if (v.vt == VT_DISPATCH && v.pdispVal) {
            IAccessible *next = NULL;
            HRESULT hr = IDispatch_QueryInterface(v.pdispVal, &LS_IID_IAccessible, (void **)&next);
            VariantClear(&v);
            if (FAILED(hr) || !next) break;
            if (next == acc) { ls__rel(next); break; }
            ls__rel(acc);
            acc = next;
            continue;
        }
        bool self = v.vt == VT_I4 && v.lVal == CHILDID_SELF;
        VariantClear(&v);
        if (self) break;
        ls__rel(acc);                          /* nothing focused, or a simple child: no text object */
        return NULL;
    }
    if (must_match) {
        if (!ls__same_rect(acc, must_match)) { ls__rel(acc); return NULL; }
    } else {
        /* no rectangle to match: the object must itself report the keyboard focus */
        VARIANT self, st;
        VariantInit(&self);
        VariantInit(&st);
        self.vt = VT_I4;
        self.lVal = CHILDID_SELF;
        bool focused = SUCCEEDED(IAccessible_get_accState(acc, self, &st)) && st.vt == VT_I4 && (st.lVal & STATE_SYSTEM_FOCUSED);
        VariantClear(&st);
        if (!focused) { ls__rel(acc); return NULL; }
    }
    return (IUnknown *)acc;
}

static IUnknown *ls__text_of_acc(IUnknown *acc) {
    IUnknown *t = NULL;
    IServiceProvider *sp = NULL;
    if (SUCCEEDED(IUnknown_QueryInterface(acc, &LS_IID_IServiceProvider, (void **)&sp)) && sp) {
        IUnknown *a2 = NULL;
        if (SUCCEEDED(IServiceProvider_QueryService(sp, &LS_IID_IAccessible, &LS_IID_IAccessible2, (void **)&a2)) && a2) {
            if (FAILED(IUnknown_QueryInterface(a2, &LS_IID_IAccessibleText, (void **)&t))) t = NULL;
            ls__rel(a2);
        }
        ls__rel(sp);
    }
    if (!t && FAILED(IUnknown_QueryInterface(acc, &LS_IID_IAccessibleText, (void **)&t))) t = NULL;
    return t;
}

/* Protected (password-like) or read-only objects are never read. */
static bool ls__acc_writable(IUnknown *u) {
    IAccessible *acc = NULL;
    if (FAILED(IUnknown_QueryInterface(u, &LS_IID_IAccessible, (void **)&acc)) || !acc) return false;
    VARIANT self, st;
    VariantInit(&self);
    VariantInit(&st);
    self.vt = VT_I4;
    self.lVal = CHILDID_SELF;
    bool ok = SUCCEEDED(IAccessible_get_accState(acc, self, &st)) && st.vt == VT_I4 &&
              !(st.lVal & (STATE_SYSTEM_PROTECTED | STATE_SYSTEM_READONLY | STATE_SYSTEM_UNAVAILABLE));
    VariantClear(&st);
    ls__rel(acc);
    return ok;
}

/* ---- text primitives ---- */

static int ls__count(IUnknown *t) {
    long n = -1;
    if (!t || FAILED(T(t)->v->get_nCharacters(T(t), &n)) || n < 0 || n > LS_EDIT_MAX * 64) return -1;
    return (int)n;
}

static int ls__get(IUnknown *t, int a, int b, wchar_t *out, int cap) {
    if (!t || a < 0 || b < a || b - a >= cap) return -1;
    if (a == b) { out[0] = 0; return 0; }
    BSTR s = NULL;
    if (FAILED(T(t)->v->get_text(T(t), a, b, &s)) || !s) { if (s) SysFreeString(s); return -1; }
    int n = (int)SysStringLen(s);
    bool ok = n == b - a;
    if (ok) {
        memcpy(out, s, (size_t)n * sizeof(wchar_t));
        out[n] = 0;
    }
    SecureZeroMemory(s, (size_t)SysStringLen(s) * sizeof(wchar_t));
    SysFreeString(s);
    return ok ? n : -1;
}

static wchar_t ls__char_at(IUnknown *t, int i) {
    wchar_t c[2];
    return ls__get(t, i, i + 1, c, 2) == 1 ? c[0] : 0;
}

static int ls__caret(IUnknown *t) {
    long c = -1;
    HRESULT hr = T(t)->v->get_caretOffset(T(t), &c);
    return hr == S_OK && c >= 0 ? (int)c : -1;
}

/* The child object behind the embedded character at `off`. */
static IUnknown *ls__child_at(IUnknown *t, int off, int *index) {
    IUnknown *ht = NULL, *link = NULL, *child = NULL;
    long idx = -1;
    if (FAILED(IUnknown_QueryInterface(t, &LS_IID_IAccessibleHypertext, (void **)&ht)) || !ht) return NULL;
    if (SUCCEEDED(T(ht)->v->get_hyperlinkIndex(T(ht), off, &idx)) && idx >= 0 &&
        SUCCEEDED(T(ht)->v->get_hyperlink(T(ht), idx, &link)) && link) {
        if (FAILED(IUnknown_QueryInterface(link, &LS_IID_IAccessibleText, (void **)&child))) child = NULL;
    }
    ls__rel(link);
    ls__rel(ht);
    *index = (int)idx;
    return child;
}

/* ---- the paragraph view ---- */

/* Paragraph k of the editor (its k-th character is that paragraph's embedded object). */
static IUnknown *ls__kid(ls_ia2 *x, int k) {
    int idx = -1;
    return ls__child_at(x->leaf, k, &idx);
}

/* Lengths of all paragraphs into len[] (x->kids entries); false when one cannot be read. */
static bool ls__kid_lens(ls_ia2 *x, int *len) {
    for (int k = 0; k < x->kids; k++) {
        IUnknown *c = ls__kid(x, k);
        len[k] = c ? ls__count(c) : -1;
        ls__rel(c);
        if (len[k] < 0) return false;
    }
    return true;
}

/* Position -> paragraph and offset in it. A position equal to the end of a
 * paragraph is that paragraph's end; the unit after it is the line break. */
static bool ls__locate(const int *len, int kids, int pos, int *k, int *off) {
    int start = 0;
    for (int i = 0; i < kids; i++) {
        if (pos >= start && pos <= start + len[i]) { *k = i; *off = pos - start; return true; }
        start += len[i] + 1;
    }
    return false;
}

static int ls__para_count(ls_ia2 *x) {
    int len[LS_IA2_KIDS_MAX];
    if (!ls__kid_lens(x, len)) return -1;
    int n = 0;
    for (int k = 0; k < x->kids; k++) n += len[k] + (k ? 1 : 0);
    return n;
}

/* Text [a, b) of the paragraph view, line breaks as '\n'; embedded objects kept (raw). */
static int ls__para_get(ls_ia2 *x, int a, int b, wchar_t *out, int cap) {
    if (a < 0 || b < a || b - a >= cap) return -1;
    int len[LS_IA2_KIDS_MAX];
    if (!ls__kid_lens(x, len)) return -1;
    int o = 0, start = 0;
    for (int k = 0; k < x->kids && start < b; k++) {
        int lo = a > start ? a - start : 0, hi = b - start < len[k] ? b - start : len[k];
        if (hi > lo) {
            IUnknown *c = ls__kid(x, k);
            int n = c ? ls__get(c, lo, hi, out + o, cap - o) : -1;
            ls__rel(c);
            if (n != hi - lo) return -1;
            o += n;
        }
        int brk = start + len[k];                    /* the line break after paragraph k */
        if (k + 1 < x->kids && brk >= a && brk < b) out[o++] = L'\n';
        start += len[k] + 1;
    }
    if (o != b - a) return -1;
    out[o] = 0;
    return o;
}

/* The selection of the paragraph view: the first and the last paragraph that
 * hold part of it, each asked for its own part; else the caret's paragraph. */
static bool ls__para_selection(ls_ia2 *x, int *s, int *e) {
    int len[LS_IA2_KIDS_MAX];
    if (!ls__kid_lens(x, len)) return false;
    int start = 0, first = -1, last = -1, caret = -1;
    for (int k = 0; k < x->kids; k++) {
        IUnknown *c = ls__kid(x, k);
        if (!c) return false;
        long m = 0, a = -1, b = -1;
        if (SUCCEEDED(T(c)->v->get_nSelections(T(c), &m)) && m > 0 && SUCCEEDED(T(c)->v->get_selection(T(c), 0, &a, &b)) && a >= 0 && b >= 0) {
            if (a > b) { long t = a; a = b; b = t; }
            if (first < 0) first = start + (int)a;
            last = start + (int)b;
        } else if (caret < 0) {
            int cc = ls__caret(c);
            if (cc >= 0) caret = start + cc;
        }
        ls__rel(c);
        start += len[k] + 1;
    }
    if (first >= 0) { *s = first; *e = last; return true; }
    if (caret >= 0) { *s = *e = caret; return true; }
    return false;
}

static bool ls__para_select(ls_ia2 *x, int a, int b) {
    int len[LS_IA2_KIDS_MAX], k1, o1, k2, o2;
    if (!ls__kid_lens(x, len) || !ls__locate(len, x->kids, a, &k1, &o1) || !ls__locate(len, x->kids, b, &k2, &o2) || k1 != k2) return false;
    IUnknown *c = ls__kid(x, k1);
    if (!c) return false;
    HRESULT hr;
    if (o1 == o2) hr = T(c)->v->setCaretOffset(T(c), o1);
    else {
        long m = 0;
        hr = SUCCEEDED(T(c)->v->get_nSelections(T(c), &m)) && m > 0 ? T(c)->v->setSelection(T(c), 0, o1, o2) : T(c)->v->addSelection(T(c), o1, o2);
    }
    ls__rel(c);
    return SUCCEEDED(hr);
}

bool ls_ia2_open_paragraphs(IUnknown *acc, ls_ia2 *x) {
    memset(x, 0, sizeof *x);
    IUnknown *root = acc ? ls__text_of_acc(acc) : NULL;
    if (!root) { x->fail = acc ? 2 : 1; return false; }
    if (!ls__acc_writable(acc)) { ls__rel(root); x->fail = 3; return false; }
    x->root = root;
    IUnknown_AddRef(root);
    x->leaf = root;
    int n = ls__count(root);
    if (n < 2 || n > LS_IA2_KIDS_MAX) { x->fail = 20; ls_ia2_close(x); return false; }
    static wchar_t buf[LS_IA2_KIDS_MAX + 2];
    if (ls__get(root, 0, n, buf, LS_IA2_KIDS_MAX + 2) != n) { x->fail = 21; ls_ia2_close(x); return false; }
    for (int i = 0; i < n; i++) if (buf[i] != LS_IA2_EMBED) { x->fail = 22; ls_ia2_close(x); return false; }
    x->kids = n;
    /* each paragraph: text without embedded objects */
    for (int k = 0; k < n; k++) {
        IUnknown *c = ls__kid(x, k);
        int m = c ? ls__count(c) : -1;
        bool ok = m >= 0 && m <= LS_EDIT_MAX;
        if (ok && m > 0) {
            static wchar_t t[LS_EDIT_MAX + 2];
            ok = ls__get(c, 0, m, t, LS_EDIT_MAX + 2) == m;
            for (int i = 0; ok && i < m; i++) if (t[i] == LS_IA2_EMBED) ok = false;
            SecureZeroMemory(t, (size_t)m * sizeof(wchar_t));
        }
        ls__rel(c);
        if (!ok) { x->fail = 23; ls_ia2_close(x); return false; }
    }
    if (FAILED(IUnknown_QueryInterface(root, &LS_IID_IAccessible, (void **)&x->leaf_acc)) || !x->leaf_acc) { x->fail = 8; ls_ia2_close(x); return false; }
    x->paragraphs = true;
    return true;
}

/* ---- public ---- */

void ls_ia2_close(ls_ia2 *x) {
    ls__rel(x->leaf_acc);
    ls__rel(x->leaf);
    ls__rel(x->root);
    int fail = x->fail;
    memset(x, 0, sizeof *x);
    x->fail = fail;
}

bool ls_ia2_open(IUnknown *acc, ls_ia2 *x) {
    memset(x, 0, sizeof *x);
    IUnknown *root = acc ? ls__text_of_acc(acc) : NULL;
    if (!root) { x->fail = acc ? 2 : 1; return false; }
    if (!ls__acc_writable(acc)) { ls__rel(root); x->fail = 3; return false; }
    x->root = root;
    /* follow the caret down through embedded objects */
    IUnknown *cur = root;
    IUnknown_AddRef(cur);
    for (;;) {
        int c = ls__caret(cur), n = ls__count(cur);
        if (c < 0 || n < 0 || c > n) { x->fail = 4; ls__rel(cur); ls_ia2_close(x); return false; }
        int emb = -1;
        if (c < n && ls__char_at(cur, c) == LS_IA2_EMBED) emb = c;
        else if (c > 0 && ls__char_at(cur, c - 1) == LS_IA2_EMBED) emb = c - 1;
        if (emb < 0) break;
        int idx = -1;
        IUnknown *child = ls__child_at(cur, emb, &idx);
        if (!child) { x->fail = 5; ls__rel(cur); ls_ia2_close(x); return false; }
        if (ls__caret(child) < 0) {
            ls__rel(child);
            if (emb == c - 1) break;          /* the caret is after the object, in this one */
            x->fail = 6; ls__rel(cur); ls_ia2_close(x); return false;
        }
        if (x->depth >= LS_IA2_PATH_MAX) { ls__rel(child); x->fail = 7; ls__rel(cur); ls_ia2_close(x); return false; }
        x->path[x->depth++] = idx;
        ls__rel(cur);
        cur = child;
    }
    x->leaf = cur;
    if (FAILED(IUnknown_QueryInterface(cur, &LS_IID_IAccessible, (void **)&x->leaf_acc)) || !x->leaf_acc ||
        !ls__acc_writable(x->leaf_acc)) {
        x->fail = 8;
        ls_ia2_close(x);
        return false;
    }
    return true;
}

bool ls_ia2_same_path(const ls_ia2 *x, const int *path, int depth) {
    return x->depth == depth && (depth == 0 || !memcmp(x->path, path, (size_t)depth * sizeof(int)));
}

int ls_ia2_count(ls_ia2 *x) { return x->paragraphs ? ls__para_count(x) : ls__count(x->leaf); }

int ls_ia2_text(ls_ia2 *x, int a, int b, wchar_t *out, int cap) {
    int n = x->paragraphs ? ls__para_get(x, a, b, out, cap) : ls__get(x->leaf, a, b, out, cap);
    for (int i = 0; i < n; i++)
        if (out[i] == LS_IA2_EMBED) { SecureZeroMemory(out, (size_t)n * sizeof(wchar_t)); return -1; }
    return n;
}

int ls_ia2_text_raw(ls_ia2 *x, int a, int b, wchar_t *out, int cap) { return x->paragraphs ? ls__para_get(x, a, b, out, cap) : ls__get(x->leaf, a, b, out, cap); }

bool ls_ia2_selection(ls_ia2 *x, int *s, int *e) {
    if (x->paragraphs) return ls__para_selection(x, s, e);
    long k = 0, a = -1, b = -1;
    if (SUCCEEDED(T(x->leaf)->v->get_nSelections(T(x->leaf), &k)) && k > 0) {
        if (FAILED(T(x->leaf)->v->get_selection(T(x->leaf), 0, &a, &b)) || a < 0 || b < 0) return false;
        if (a > b) { long t = a; a = b; b = t; }
        *s = (int)a; *e = (int)b;
        return true;
    }
    int c = ls__caret(x->leaf);
    if (c < 0) return false;
    *s = *e = c;
    return true;
}

bool ls_ia2_selection_in_leaf(ls_ia2 *x) {
    if (x->paragraphs) return true;                 /* the view is the whole editor */
    /* at each ancestor, a selection may only cover the embedded character of
     * the next object on the path */
    IUnknown *cur = x->root;
    IUnknown_AddRef(cur);
    bool ok = true;
    for (int d = 0; d < x->depth && ok; d++) {
        long k = 0, a = -1, b = -1;
        int c = ls__caret(cur);
        if (SUCCEEDED(T(cur)->v->get_nSelections(T(cur), &k)) && k > 0) {
            ok = k == 1 && SUCCEEDED(T(cur)->v->get_selection(T(cur), 0, &a, &b));
            if (ok && a > b) { long t = a; a = b; b = t; }
            ok = ok && b - a <= 1 && (a == b || ls__char_at(cur, (int)a) == LS_IA2_EMBED);
        }
        int emb = (c >= 0 && ls__char_at(cur, c) == LS_IA2_EMBED) ? c : c - 1, idx = -1;
        IUnknown *child = ok && emb >= 0 ? ls__child_at(cur, emb, &idx) : NULL;
        ok = ok && child && idx == x->path[d];
        ls__rel(cur);
        cur = child;
    }
    ls__rel(cur);
    return ok;
}

bool ls_ia2_select(ls_ia2 *x, int a, int b) {
    if (a < 0 || b < a) return false;
    if (x->paragraphs) return ls__para_select(x, a, b);
    if (a == b) return SUCCEEDED(T(x->leaf)->v->setCaretOffset(T(x->leaf), a));
    long k = 0;
    if (SUCCEEDED(T(x->leaf)->v->get_nSelections(T(x->leaf), &k)) && k > 0)
        return SUCCEEDED(T(x->leaf)->v->setSelection(T(x->leaf), 0, a, b));
    return SUCCEEDED(T(x->leaf)->v->addSelection(T(x->leaf), a, b));
}
