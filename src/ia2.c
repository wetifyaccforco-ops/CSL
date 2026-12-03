/*
 * LangSwitch: IAccessible2 text access (see src/ls_ia2.h).
 *
 * Only the parts of IAccessible2 that text correction needs are declared here
 * (IAccessibleText, IAccessibleHypertext), in C, from the published
 * IAccessible2 1.3 interface definitions (BSD licensed; see
 * THIRD_PARTY_NOTICES.md). Nothing is linked: the interfaces are reached with
 * QueryService / QueryInterface on the editor's own accessible object.
 *
 * How the editor's accessible object is found:
 *  1. UI Automation's LegacyIAccessible pattern of the very element the UI
 *     Automation adapter verified (same element, no second lookup), else
 *  2. the focus chain of the focused window's MSAA object (oleacc.dll is
 *     loaded from System32 at run time, no import), accepted only when its
 *     bounding rectangle is the verified element's.
 * Then IAccessible2 text is asked for. Protected or read-only objects are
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
static const GUID LS_IID_LegacyPattern = { 0x828055ad, 0x355b, 0x4435, { 0x86, 0xd5, 0x3b, 0x51, 0xc1, 0x4a, 0x9b, 0x1b } };
#define LS__PATTERN_LEGACY 10018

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

static IAccessible *ls__acc_from_uia(IUIAutomationElement *el) {
    IUIAutomationLegacyIAccessiblePattern *lp = NULL;
    IAccessible *acc = NULL;
    if (SUCCEEDED(IUIAutomationElement_GetCurrentPatternAs(el, LS__PATTERN_LEGACY, &LS_IID_LegacyPattern, (void **)&lp)) && lp) {
        if (FAILED(IUIAutomationLegacyIAccessiblePattern_GetIAccessible(lp, &acc))) acc = NULL;
        ls__rel(lp);
    }
    return acc;
}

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

static bool ls__same_rect(IAccessible *acc, IUIAutomationElement *el) {
    RECT r;
    long x = 0, y = 0, w = 0, h = 0;
    VARIANT self;
    VariantInit(&self);
    self.vt = VT_I4;
    self.lVal = CHILDID_SELF;
    if (FAILED(IUIAutomationElement_get_CurrentBoundingRectangle(el, &r))) return false;
    if (FAILED(IAccessible_accLocation(acc, &x, &y, &w, &h, self))) return false;
    return w > 0 && h > 0 && labs(x - r.left) <= 1 && labs(y - r.top) <= 1 && labs(x + w - r.right) <= 1 && labs(y + h - r.bottom) <= 1;
}

/* The focused descendant of the focused window's client object. */
static IAccessible *ls__acc_from_focus(IUIAutomationElement *el) {
    ls__aofw_fn aofw = ls__aofw();
    UIA_HWND hw = NULL;
    HWND w = NULL;
    if (SUCCEEDED(IUIAutomationElement_get_CurrentNativeWindowHandle(el, &hw)) && hw) w = (HWND)hw;
    if (!w) {
        GUITHREADINFO gi;
        memset(&gi, 0, sizeof gi);
        gi.cbSize = sizeof gi;
        if (GetGUIThreadInfo(GetWindowThreadProcessId(GetForegroundWindow(), NULL), &gi)) w = gi.hwndFocus;
    }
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
    if (!ls__same_rect(acc, el)) { ls__rel(acc); return NULL; }
    return acc;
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

/* ---- public ---- */

void ls_ia2_close(ls_ia2 *x) {
    ls__rel(x->leaf_acc);
    ls__rel(x->leaf);
    ls__rel(x->root);
    int fail = x->fail;
    memset(x, 0, sizeof *x);
    x->fail = fail;
}

bool ls_ia2_open(IUIAutomationElement *el, ls_ia2 *x) {
    memset(x, 0, sizeof *x);
    IAccessible *acc = ls__acc_from_uia(el);
    IUnknown *root = acc ? ls__text_of_acc((IUnknown *)acc) : NULL;
    if (!root) {
        ls__rel(acc);
        acc = ls__acc_from_focus(el);
        root = acc ? ls__text_of_acc((IUnknown *)acc) : NULL;
    }
    if (!root) { ls__rel(acc); x->fail = acc ? 2 : 1; return false; }
    bool writable = ls__acc_writable((IUnknown *)acc);
    ls__rel(acc);
    if (!writable) { ls__rel(root); x->fail = 3; return false; }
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

int ls_ia2_count(ls_ia2 *x) { return ls__count(x->leaf); }

int ls_ia2_text(ls_ia2 *x, int a, int b, wchar_t *out, int cap) {
    int n = ls__get(x->leaf, a, b, out, cap);
    for (int i = 0; i < n; i++)
        if (out[i] == LS_IA2_EMBED) { SecureZeroMemory(out, (size_t)n * sizeof(wchar_t)); return -1; }
    return n;
}

int ls_ia2_text_raw(ls_ia2 *x, int a, int b, wchar_t *out, int cap) { return ls__get(x->leaf, a, b, out, cap); }

bool ls_ia2_selection(ls_ia2 *x, int *s, int *e) {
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
    if (a == b) return SUCCEEDED(T(x->leaf)->v->setCaretOffset(T(x->leaf), a));
    long k = 0;
    if (SUCCEEDED(T(x->leaf)->v->get_nSelections(T(x->leaf), &k)) && k > 0)
        return SUCCEEDED(T(x->leaf)->v->setSelection(T(x->leaf), 0, a, b));
    return SUCCEEDED(T(x->leaf)->v->addSelection(T(x->leaf), a, b));
}
