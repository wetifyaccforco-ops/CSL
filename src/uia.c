/*
 * CSL: the UI Automation editor adapter (see include/ls_win.h and
 * docs/editor-compatibility.md).
 *
 * One generic adapter for editors that expose their text through Windows UI
 * Automation: Chromium (Chrome, Edge, Electron) inputs, textareas and
 * contenteditable editors, and other providers with a TextPattern. Nothing is
 * site-, framework- or application-specific.
 *
 *  - Identity: the focused element of the foreground window, by runtime id.
 *    Every operation re-reads the focused element and compares it, so a
 *    destroyed, re-rendered or refocused editor is never used.
 *  - Eligibility before any text is read: enabled, focused, an Edit or
 *    Document (or editable combo box) with a TextPattern, a ValuePattern that
 *    says it is not read-only, not IsPassword, and no sensitive hint (password,
 *    PIN, one-time code, card number ...) in its name, id, help text or ARIA
 *    properties. Anything unknown fails closed.
 *  - Positions: characters counted from the editor's start by moving range
 *    endpoints (no text is read for that), bounded by LS_EDIT_MAX. Text is read
 *    only for the selection, the bounded context before the caret (at most
 *    LS_CONTEXT_CHARS) and a few characters around a replacement.
 *  - Replacement: TextPattern has no replace. The exact range is selected
 *    (ITextRange Select, verified by reading the selection back), then the new
 *    text is typed as Unicode characters with SendInput, which the editor
 *    handles as ordinary typing (its own input events, undo and framework
 *    state). Line breaks are never typed: a multi-line correction replaces each
 *    line's text separately and leaves the breaks alone, so Enter is never
 *    sent. No Backspace, no Select All, no Ctrl+Z, no clipboard, no injection.
 *    The result is verified by reading the range and its surroundings back.
 *  - Threading: a dedicated MTA worker thread makes every provider call; the
 *    UI thread waits for it with a timeout and never blocks on a provider.
 *
 * Text is held only in these static buffers for one operation and wiped.
 */
#define COBJMACROS
#include "ls_win.h"
#include "ls_ia2.h"

#include <ole2.h>
#include <oleauto.h>
#include <oleacc.h>
#include <uiautomationclient.h>

#include <string.h>
#include <wchar.h>
#include <wctype.h>

static const GUID LS_CLSID_CUIAutomation = { 0xff48dba4, 0x60ef, 0x4201, { 0xaa, 0x87, 0x54, 0x10, 0x3e, 0xef, 0x59, 0x4e } };
static const GUID LS_IID_IUIAutomation = { 0x30cbe57d, 0xd9d0, 0x452a, { 0xab, 0x13, 0x7a, 0xc5, 0xac, 0x48, 0x25, 0xee } };
static const GUID LS_IID_IUIAutomation2 = { 0x34723aff, 0x0c9d, 0x49d0, { 0x98, 0x96, 0x7a, 0xb5, 0x2d, 0xf8, 0xcd, 0x8a } };
static const GUID LS_IID_TextPattern = { 0x32eba289, 0x3583, 0x42c9, { 0x9c, 0x59, 0x3b, 0x6d, 0x9a, 0x1e, 0x9b, 0x6a } };
static const GUID LS_IID_LegacyPattern = { 0x828055ad, 0x355b, 0x4435, { 0x86, 0xd5, 0x3b, 0x51, 0xc1, 0x4a, 0x9b, 0x1b } };
static const GUID LS_IID_ValuePattern = { 0xa94cd8b1, 0x0844, 0x4cd6, { 0x9d, 0x2d, 0x64, 0x05, 0x37, 0xab, 0x39, 0xe9 } };

#define LS__PATTERN_VALUE 10002
#define LS__PATTERN_TEXT  10014
#define LS__TYPE_COMBO    50003
#define LS__TYPE_EDIT     50004
#define LS__TYPE_DOCUMENT 50030
#define LS__TYPE_PANE     50033
#define LS__ATTR_READONLY 40015           /* UIA_IsReadOnlyAttributeId */

#define LS__CAP           LS_EDIT_MAX     /* positions beyond this are refused */
#define LS__TIMEOUT_MS    1500
#define LS__REPLACE_MS    5000
#define LS__SETTLE_MS     1200            /* asynchronous providers: selection and text updates */
#define LS__TYPED_MS      2000            /* typed text reaching the provider (a busy browser renderer) */
#define LS__AROUND        24              /* characters checked on each side of a replacement */

typedef enum ls__op {
    LS__OP_NONE = 0, LS__OP_PROBE, LS__OP_SELECTION, LS__OP_READ, LS__OP_SELECT, LS__OP_CARET, LS__OP_REPLACE,
    LS__OP_WARM, LS__OP_QUIT
} ls__op;

static struct {
    HANDLE thread, go, done;
    volatile LONG busy;
    bool started, init_ok;
    IUIAutomation *uia;
    /* request (written by the UI thread only while it owns `busy`) */
    ls__op op;
    ls_editor ed;
    int a, b;
    wchar_t with[LS_SEL_MAX + 1];
    int with_len;
    ls_selection expect;
    /* results (read by the UI thread only after `done` within its wait) */
    bool ok;
    ls_editor out_ed;
    ls_selection sel;
    ls_caret_context cc;
    wchar_t text[LS_SEL_MAX + 2];
    int text_len;
    ls_replace_status rs;
    /* stats and diagnostics (codes only) */
    int fail_at, fail_prev, fail_extra, probe_exit;
    bool warming;                          /* the probe met a web root still building its tree */
    ls_uia_stats stats;
    LARGE_INTEGER qpf;
} W;

/* Where the last request failed (a code, never text), for diagnostics. */
#define LS__FAIL(code) (W.fail_prev = W.fail_at, W.fail_at = (code))

/* ---------------------------------------------------------------------
 * hints (pure, also used by the tests)
 * --------------------------------------------------------------------- */

static bool ls__has_word(const wchar_t *s, const wchar_t *w) {
    size_t n = wcslen(w);
    for (const wchar_t *p = s; (p = wcsstr(p, w)) != NULL; p++) {
        bool before = p == s || !iswalnum(p[-1]);
        bool after = !iswalnum(p[n]);
        if (before && after) return true;
    }
    return false;
}

bool ls_uia_sensitive_hint(const wchar_t *s) {
    if (!s || !s[0]) return false;
    static const wchar_t *const sub[] = {
        L"password", L"passwd", L"passcode", L"passphrase", L"one-time", L"one time", L"onetime", L"verification code",
        L"security code", L"auth code", L"authentication code", L"authenticator", L"2fa", L"mfa", L"totp", L"cvv", L"cvc",
        L"card number", L"cardnumber", L"cc-number", L"cc-csc", L"cc-exp", L"credit card", L"creditcard", L"iban",
        L"social security", L"current-password", L"new-password", L"one-time-code", L"secret",
        L"\u0631\u0645\u0632",                                 /* رمز (password, PIN) */
        L"\u06AF\u0630\u0631\u0648\u0627\u0698\u0647",         /* گذرواژه */
        L"\u06A9\u062F \u062A\u0627\u06CC\u06CC\u062F",        /* کد تایید */
        L"\u06A9\u062F \u062A\u0623\u06CC\u06CC\u062F",        /* کد تأیید */
        L"\u06A9\u062F \u0645\u0644\u06CC",                    /* کد ملی */
        NULL
    };
    for (int i = 0; sub[i]; i++) if (wcsstr(s, sub[i])) return true;
    static const wchar_t *const word[] = { L"pin", L"otp", L"ssn", L"cvv2", L"pwd", L"pass", NULL };
    for (int i = 0; word[i]; i++) if (ls__has_word(s, word[i])) return true;
    return false;
}

bool ls_uia_code_hint(const wchar_t *exe, const wchar_t *role) {
    static const wchar_t *const apps[] = {
        L"code.exe", L"code - insiders.exe", L"cursor.exe", L"windsurf.exe", L"vscodium.exe", L"devenv.exe",
        L"windowsterminal.exe", L"openconsole.exe", L"conhost.exe", L"cmd.exe", L"powershell.exe", L"pwsh.exe",
        L"powershell_ise.exe", L"wt.exe", L"mintty.exe", L"putty.exe", L"sublime_text.exe", L"idea64.exe",
        L"pycharm64.exe", L"webstorm64.exe", L"rider64.exe", L"clion64.exe", L"goland64.exe", L"studio64.exe",
        L"notepad++.exe", L"zed.exe", NULL
    };
    if (exe && exe[0]) for (int i = 0; apps[i]; i++) if (!_wcsicmp(exe, apps[i])) return true;
    if (role && role[0]) {
        static const wchar_t *const roles[] = { L"terminal", L"code editor", L"source code", L"console", NULL };
        for (int i = 0; roles[i]; i++) if (wcsstr(role, roles[i])) return true;
        if (ls__has_word(role, L"editor") || ls__has_word(role, L"code")) return true;
    }
    return false;
}

/* ---------------------------------------------------------------------
 * worker helpers (worker thread only)
 * --------------------------------------------------------------------- */

static void ls__lower_bstr(BSTR b, wchar_t *out, int cap) {
    out[0] = 0;
    if (!b) return;
    int n = (int)SysStringLen(b);
    if (n > cap - 1) n = cap - 1;
    for (int i = 0; i < n; i++) out[i] = (wchar_t)towlower(b[i]);
    out[n] = 0;
    SecureZeroMemory(b, (size_t)SysStringLen(b) * sizeof(wchar_t));
    SysFreeString(b);
}

/* Copies a BSTR (text) into out and wipes it; -1 when longer than cap - 1. */
static int ls__take_text(BSTR b, wchar_t *out, int cap) {
    if (!b) { out[0] = 0; return 0; }
    int n = (int)SysStringLen(b), r = n;
    if (n > cap - 1) r = -1;
    else { memcpy(out, b, (size_t)n * sizeof(wchar_t)); out[n] = 0; }
    SecureZeroMemory(b, (size_t)n * sizeof(wchar_t));
    SysFreeString(b);
    return r;
}

/* A count as two decimal digits for a diagnostic code (99: unknown, 98: more). */
static int ls__code2(int n) { return n < 0 ? 99 : n > 97 ? 98 : n; }

static int ls__clusters(const wchar_t *t, int n) { return ls_u16_cluster_count((const uint16_t *)t, n); }

static int ls__rid(IUIAutomationElement *el, int *rid, int cap) {
    SAFEARRAY *sa = NULL;
    if (FAILED(IUIAutomationElement_GetRuntimeId(el, &sa)) || !sa) return 0;
    LONG lo = 0, hi = -1;
    int n = 0;
    if (SafeArrayGetDim(sa) == 1 && SUCCEEDED(SafeArrayGetLBound(sa, 1, &lo)) && SUCCEEDED(SafeArrayGetUBound(sa, 1, &hi))) {
        int *data = NULL;
        if (SUCCEEDED(SafeArrayAccessData(sa, (void **)&data)) && data) {
            for (LONG i = 0; i <= hi - lo && n < cap; i++) rid[n++] = data[i];
            SafeArrayUnaccessData(sa);
        }
    }
    SafeArrayDestroy(sa);
    return n;
}

static void ls__rel(void *p) {
    if (p) IUnknown_Release((IUnknown *)p);
}

/* The foreground window and its focused window are still the editor's. */
static bool ls__same_window(const ls_editor *e) {
    HWND top = GetForegroundWindow();
    if (top != e->top) return false;
    GUITHREADINFO gi;
    memset(&gi, 0, sizeof gi);
    gi.cbSize = sizeof gi;
    return GetGUIThreadInfo(e->tid, &gi) && gi.hwndFocus == e->focus;
}

typedef struct ls__ctx {
    IUIAutomationElement *el;
    IUIAutomationTextPattern *tp;
    IUIAutomationTextRange *doc;
} ls__ctx;

static void ls__close(ls__ctx *x) {
    ls__rel(x->doc);
    ls__rel(x->tp);
    ls__rel(x->el);
    memset(x, 0, sizeof *x);
}

/* The editor's element, re-read and verified: same window, same runtime id,
 * still not a password field. */
static bool ls__open(const ls_editor *e, ls__ctx *x) {
    memset(x, 0, sizeof *x);
    if (!W.uia || e->kind != LS_EDITOR_UIA || e->rid_len <= 0) { LS__FAIL(1); return false; }
    if (!ls__same_window(e)) {
        /* which part changed (diagnostics): 1 the foreground window, 2 the focused
         * child window; for 1, whose window took the foreground (run 47222260746: a
         * bounded wait did not help, it stays for longer than 150 ms in Firefox):
         * 10 none, 20 another process, 30 the editor's process, 40 this process;
         * then 1 when it is a popup window, 2 when it does not activate */
        HWND fg = GetForegroundWindow();
        int who = 0;
        if (fg != e->top) {
            DWORD pid = 0, epid = 0;
            GetWindowThreadProcessId(fg, &pid);
            GetWindowThreadProcessId(e->top, &epid);
            LONG_PTR st = fg ? GetWindowLongPtrW(fg, GWL_STYLE) : 0, ex = fg ? GetWindowLongPtrW(fg, GWL_EXSTYLE) : 0;
            who = !fg ? 10 : pid == GetCurrentProcessId() ? 40 : pid == epid ? 30 : 20;
            if (st & WS_POPUP) who += 1;
            if (ex & WS_EX_NOACTIVATE) who += 2;
        }
        W.fail_extra = fg != e->top ? 1000 + who : 2;
        LS__FAIL(4);
        return false;
    }
    if (FAILED(IUIAutomation_GetFocusedElement(W.uia, &x->el)) || !x->el) { LS__FAIL(2); return false; }
    int rid[LS_UIA_RID_MAX];
    int n = ls__rid(x->el, rid, LS_UIA_RID_MAX);
    if (n != e->rid_len || memcmp(rid, e->rid, (size_t)n * sizeof(int)) != 0) { LS__FAIL(3); ls__close(x); return false; }
    BOOL pw = TRUE;
    if (FAILED(IUIAutomationElement_get_CurrentIsPassword(x->el, &pw)) || pw) { ls__close(x); return false; }
    if (FAILED(IUIAutomationElement_GetCurrentPatternAs(x->el, LS__PATTERN_TEXT, &LS_IID_TextPattern, (void **)&x->tp)) || !x->tp) {
        ls__close(x);
        return false;
    }
    if (FAILED(IUIAutomationTextPattern_get_DocumentRange(x->tp, &x->doc)) || !x->doc) { ls__close(x); return false; }
    return true;
}

/* A fresh document range from the same text pattern. Framework editors
 * (ProseMirror, Lexical, Slate) re-render their content after typing; a
 * document range taken before the edit can keep its old end, so positions
 * past it read as outside the editor. The element itself is not re-read here:
 * its identity was verified by ls__open and a changed element is never used. */
static bool ls__refresh_doc(ls__ctx *x) {
    IUIAutomationTextRange *d = NULL;
    if (!x->tp || FAILED(IUIAutomationTextPattern_get_DocumentRange(x->tp, &d)) || !d) { LS__FAIL(17); return false; }
    ls__rel(x->doc);
    x->doc = d;
    return true;
}

static IUIAutomationTextRange *ls__clone(IUIAutomationTextRange *r) {
    IUIAutomationTextRange *c = NULL;
    if (!r || FAILED(IUIAutomationTextRange_Clone(r, &c))) return NULL;
    return c;
}

/* A degenerate range at one endpoint of r. */
static IUIAutomationTextRange *ls__point(IUIAutomationTextRange *r, enum TextPatternRangeEndpoint ep) {
    IUIAutomationTextRange *c = ls__clone(r);
    if (!c) return NULL;
    HRESULT hr = ep == TextPatternRangeEndpoint_Start
                     ? IUIAutomationTextRange_MoveEndpointByRange(c, TextPatternRangeEndpoint_End, c, TextPatternRangeEndpoint_Start)
                     : IUIAutomationTextRange_MoveEndpointByRange(c, TextPatternRangeEndpoint_Start, c, TextPatternRangeEndpoint_End);
    if (FAILED(hr)) { ls__rel(c); return NULL; }
    return c;
}

static int ls__cmp(IUIAutomationTextRange *a, enum TextPatternRangeEndpoint ea, IUIAutomationTextRange *b,
                   enum TextPatternRangeEndpoint eb, bool *ok) {
    int c = 0;
    if (FAILED(IUIAutomationTextRange_CompareEndpoints(a, ea, b, eb, &c))) *ok = false;
    return c;
}

/* No text between from.ep1 and to.ep2 (from.ep1 <= to.ep2): two positions a
 * provider orders differently although nothing lies between them (Chromium:
 * the same caret position on the text leaf and on the field). */
static bool ls__nothing_between(IUIAutomationTextRange *from, enum TextPatternRangeEndpoint e1, IUIAutomationTextRange *to,
                                enum TextPatternRangeEndpoint e2) {
    IUIAutomationTextRange *r = ls__point(from, e1);
    bool empty = false;
    if (r && SUCCEEDED(IUIAutomationTextRange_MoveEndpointByRange(r, TextPatternRangeEndpoint_End, to, e2))) {
        BSTR b = NULL;
        if (SUCCEEDED(IUIAutomationTextRange_GetText(r, 4, &b))) {
            empty = !b || SysStringLen(b) == 0;
            if (b) SysFreeString(b);
        }
    }
    ls__rel(r);
    return empty;
}

/* a.ep lies inside the editor: not before its start, not after its end. */
static bool ls__inside(IUIAutomationTextRange *a, enum TextPatternRangeEndpoint ep, IUIAutomationTextRange *doc) {
    bool ok = true;
    int c = ls__cmp(a, ep, doc, TextPatternRangeEndpoint_Start, &ok);
    if (!ok) return false;
    if (c < 0 && !ls__nothing_between(a, ep, doc, TextPatternRangeEndpoint_Start)) return false;
    c = ls__cmp(a, ep, doc, TextPatternRangeEndpoint_End, &ok);
    if (!ok) return false;
    if (c > 0 && !ls__nothing_between(doc, TextPatternRangeEndpoint_End, a, ep)) return false;
    return true;
}

/* Characters from the editor's start to the degenerate range p, without
 * reading text; -1 beyond LS__CAP or when it cannot be established. */
static int ls__offset(IUIAutomationTextRange *doc, IUIAutomationTextRange *p) {
    bool ok = true;
    if (!ls__inside(p, TextPatternRangeEndpoint_Start, doc)) { LS__FAIL(11); return -1; }
    IUIAutomationTextRange *r = ls__point(p, TextPatternRangeEndpoint_Start);
    if (!r) { LS__FAIL(12); return -1; }
    int moved = 0, result = -1;
    if (SUCCEEDED(IUIAutomationTextRange_MoveEndpointByUnit(r, TextPatternRangeEndpoint_Start, TextUnit_Character, -(LS__CAP + 1), &moved))) {
        int n = -moved;
        int c = ls__cmp(r, TextPatternRangeEndpoint_Start, doc, TextPatternRangeEndpoint_Start, &ok);
        if (ok && c > 0 && n <= LS__CAP && ls__nothing_between(doc, TextPatternRangeEndpoint_Start, r, TextPatternRangeEndpoint_Start)) c = 0;
        if (ok && c < 0 && ls__nothing_between(r, TextPatternRangeEndpoint_Start, doc, TextPatternRangeEndpoint_Start)) c = 0;
        if (ok && c == 0) {
            result = n <= LS__CAP ? n : -1;
            if (result < 0) LS__FAIL(13);
        } else if (ok && c < 0 && n <= LS__CAP) {
            /* the provider let the range leave the editor: subtract what lies before it */
            IUIAutomationTextRange *q = ls__point(doc, TextPatternRangeEndpoint_Start);
            int m = 0;
            if (q && SUCCEEDED(IUIAutomationTextRange_MoveEndpointByUnit(q, TextPatternRangeEndpoint_Start, TextUnit_Character, -(LS__CAP + 1), &m)) &&
                ls__cmp(q, TextPatternRangeEndpoint_Start, r, TextPatternRangeEndpoint_Start, &ok) == 0 && ok && -m <= n)
                result = n + m;
            else LS__FAIL(14);
            ls__rel(q);
        } else {
            LS__FAIL(15);
        }
    } else {
        LS__FAIL(16);
    }
    ls__rel(r);
    return result;
}

/* The range [a, b) of the editor in characters, verified to lie inside it. */
static IUIAutomationTextRange *ls__range_at(IUIAutomationTextRange *doc, int a, int b) {
    if (a < 0 || b < a || b > LS__CAP) { LS__FAIL(21); return NULL; }
    IUIAutomationTextRange *r = ls__point(doc, TextPatternRangeEndpoint_Start);
    if (!r) { LS__FAIL(22); return NULL; }
    int m = 0;
    if (a > 0) {
        if (FAILED(IUIAutomationTextRange_MoveEndpointByUnit(r, TextPatternRangeEndpoint_End, TextUnit_Character, a, &m)) || m != a ||
            FAILED(IUIAutomationTextRange_MoveEndpointByRange(r, TextPatternRangeEndpoint_Start, r, TextPatternRangeEndpoint_End))) {
            LS__FAIL(23);
            ls__rel(r);
            return NULL;
        }
    }
    if (b > a && (FAILED(IUIAutomationTextRange_MoveEndpointByUnit(r, TextPatternRangeEndpoint_End, TextUnit_Character, b - a, &m)) || m != b - a)) {
        LS__FAIL(24);
        ls__rel(r);
        return NULL;
    }
    if (!ls__inside(r, TextPatternRangeEndpoint_End, doc)) { LS__FAIL(25); ls__rel(r); return NULL; }
    return r;
}

/* Text of a range, at most cap - 1 units, verified to be `chars` characters. */
static int ls__text_of(IUIAutomationTextRange *r, int chars, wchar_t *out, int cap) {
    BSTR b = NULL;
    if (FAILED(IUIAutomationTextRange_GetText(r, cap, &b))) return -1;
    int n = ls__take_text(b, out, cap);
    if (n < 0) return -1;
    if (chars >= 0 && ls__clusters(out, n) != chars) {
        W.fail_extra = n * 10000 + chars * 10 + 0;     /* units and characters, never the text */
        LS__FAIL(41);
        SecureZeroMemory(out, (size_t)n * sizeof(wchar_t));
        return -1;
    }
    return n;
}

static IUIAutomationTextRange *ls__selection_range(IUIAutomationTextPattern *tp, IUIAutomationTextRange *doc) {
    IUIAutomationTextRangeArray *arr = NULL;
    if (FAILED(IUIAutomationTextPattern_GetSelection(tp, &arr)) || !arr) return NULL;
    int n = 0;
    IUIAutomationTextRange *r = NULL;
    if (SUCCEEDED(IUIAutomationTextRangeArray_get_Length(arr, &n)) && n == 1) IUIAutomationTextRangeArray_GetElement(arr, 0, &r);
    ls__rel(arr);
    if (!r) { LS__FAIL(31); return NULL; }
    if (!ls__inside(r, TextPatternRangeEndpoint_Start, doc) || !ls__inside(r, TextPatternRangeEndpoint_End, doc)) {
        LS__FAIL(32);
        ls__rel(r);                       /* the selection is not inside this editor */
        return NULL;
    }
    return r;
}

/* The selection as positions. */
static bool ls__sel_pos(ls__ctx *x, int *s, int *e) {
    IUIAutomationTextRange *sel = ls__selection_range(x->tp, x->doc);
    if (!sel) return false;
    IUIAutomationTextRange *p0 = ls__point(sel, TextPatternRangeEndpoint_Start), *p1 = ls__point(sel, TextPatternRangeEndpoint_End);
    bool ok = p0 && p1;
    if (ok) {
        *s = ls__offset(x->doc, p0);
        bool same = true;
        int c = ls__cmp(sel, TextPatternRangeEndpoint_Start, sel, TextPatternRangeEndpoint_End, &same);
        *e = (same && c == 0) ? *s : ls__offset(x->doc, p1);
        ok = *s >= 0 && *e >= *s;
    }
    ls__rel(p0);
    ls__rel(p1);
    ls__rel(sel);
    return ok;
}

/* Two endpoints denote the same place: equal, or nothing between them. */
static bool ls__same_place(IUIAutomationTextRange *a, enum TextPatternRangeEndpoint ea, IUIAutomationTextRange *b,
                           enum TextPatternRangeEndpoint eb) {
    bool ok = true;
    int c = ls__cmp(a, ea, b, eb, &ok);
    if (!ok) return false;
    if (c == 0) return true;
    return c < 0 ? ls__nothing_between(a, ea, b, eb) : ls__nothing_between(b, eb, a, ea);
}

/* The selection is exactly [s, e), checked by comparing it with that range
 * (no offsets computed from the selection: a provider that re-renders its
 * content may answer an offset walk differently while the place is the same). */
static bool ls__sel_is(ls__ctx *x, int s, int e) {
    IUIAutomationTextRange *sel = ls__selection_range(x->tp, x->doc);
    if (!sel) return false;
    IUIAutomationTextRange *r = ls__range_at(x->doc, s, e);
    bool ok = r && ls__same_place(sel, TextPatternRangeEndpoint_Start, r, TextPatternRangeEndpoint_Start) &&
              ls__same_place(sel, TextPatternRangeEndpoint_End, r, TextPatternRangeEndpoint_End);
    ls__rel(r);
    ls__rel(sel);
    return ok;
}

/* Waits (bounded) until the selection is [s, e): providers apply it asynchronously. */
static int g__last_a = -1, g__last_b = -1;
static bool ls__wait_sel(ls__ctx *x, int s, int e, DWORD ms) {
    ULONGLONG t0 = GetTickCount64();
    for (;;) {
        int a = -1, b = -1;
        (void)ls__refresh_doc(x);
        if (ls__sel_pos(x, &a, &b) && a == s && b == e) return true;
        g__last_a = a; g__last_b = b;
        if (ls__sel_is(x, s, e)) return true;
        if (GetTickCount64() - t0 >= ms) return false;
        Sleep(10);
    }
}

/* The text from position pos onwards, at most max characters (fewer at the
 * end of the editor): *chars receives how many. Built the same way before and
 * after a replacement, so the two readings are comparable. */
static int ls__read_from(ls__ctx *x, int pos, int max, wchar_t *out, int cap, int *chars) {
    *chars = 0;
    IUIAutomationTextRange *p = ls__range_at(x->doc, pos, pos);
    int m = 0, n = -1;
    if (p && SUCCEEDED(IUIAutomationTextRange_MoveEndpointByUnit(p, TextPatternRangeEndpoint_End, TextUnit_Character, max, &m)) && m >= 0) {
        *chars = m;
        n = m ? ls__text_of(p, m, out, cap) : 0;
        if (n == 0) out[0] = 0;
    }
    ls__rel(p);
    return n;
}

/* ---------------------------------------------------------------------
 * operations (worker thread)
 * --------------------------------------------------------------------- */

/* The accessible object of the verified element `el` for IAccessible2: its
 * LegacyIAccessible pattern (the same element), else the focus chain of its
 * window checked against its rectangle. */
static IUnknown *ls__acc_of(IUIAutomationElement *el) {
    IUIAutomationLegacyIAccessiblePattern *lp = NULL;
    IAccessible *acc = NULL;
    if (SUCCEEDED(IUIAutomationElement_GetCurrentPatternAs(el, 10018 /* LegacyIAccessible */, &LS_IID_LegacyPattern, (void **)&lp)) && lp) {
        if (FAILED(IUIAutomationLegacyIAccessiblePattern_GetIAccessible(lp, &acc))) acc = NULL;
        ls__rel(lp);
    }
    if (acc) return (IUnknown *)acc;
    RECT r;
    UIA_HWND hw = NULL;
    if (FAILED(IUIAutomationElement_get_CurrentBoundingRectangle(el, &r))) return NULL;
    HWND w = SUCCEEDED(IUIAutomationElement_get_CurrentNativeWindowHandle(el, &hw)) && hw ? (HWND)hw : W.ed.focus;
    return ls_ia2_focus_in_window(w, &r);
}

static bool ls__ia2_of(IUIAutomationElement *el, ls_ia2 *x, bool paragraphs) {
    IUnknown *acc = ls__acc_of(el);
    bool ok = paragraphs ? ls_ia2_open_paragraphs(acc, x) : ls_ia2_open(acc, x);
    ls__rel(acc);
    return ok;
}

static bool ls__op_probe(void) {
    ls_editor *e = &W.out_ed;
    *e = W.ed;
    e->kind = LS_EDITOR_NONE;
    e->tier = LS_TIER_D;
    e->type_name = "Unsupported control";
    W.probe_exit = 0;
    IUIAutomationElement *el = NULL;
    if (FAILED(IUIAutomation_GetFocusedElement(W.uia, &el)) || !el) {
        e->restricted = true;
        e->type_name = "Inaccessible (restricted or elevated)";
        W.probe_exit = 1;
        return true;
    }
    int pid = 0, ctype = 0;
    BOOL enabled = FALSE, focus = FALSE, pw = TRUE;
    bool ok = SUCCEEDED(IUIAutomationElement_get_CurrentProcessId(el, &pid)) &&
              SUCCEEDED(IUIAutomationElement_get_CurrentControlType(el, &ctype)) &&
              SUCCEEDED(IUIAutomationElement_get_CurrentIsEnabled(el, &enabled)) &&
              SUCCEEDED(IUIAutomationElement_get_CurrentHasKeyboardFocus(el, &focus)) &&
              SUCCEEDED(IUIAutomationElement_get_CurrentIsPassword(el, &pw));
    e->uia_type = ctype;
    if (!ok) { e->restricted = true; e->type_name = "Inaccessible (restricted or elevated)"; W.probe_exit = 2; ls__rel(el); return true; }
    if ((DWORD)pid != e->pid) {
        /* the element must belong to the foreground application (Chromium may
         * report a helper process of the same executable) */
        wchar_t a[64], b[64];
        ls_process_exe((DWORD)pid, a, 64);
        ls_process_exe(e->pid, b, 64);
        if (!a[0] || _wcsicmp(a, b) != 0) { e->type_name = "Not the foreground application"; W.probe_exit = 3; ls__rel(el); return true; }
    }
    e->rid_len = ls__rid(el, e->rid, LS_UIA_RID_MAX);
    if (e->rid_len <= 0) { W.probe_exit = 4; ls__rel(el); return true; }

    wchar_t fw[32], name[160], aid[96], help[160], aria[256], role[64], lct[64];
    BSTR b = NULL;
    fw[0] = name[0] = aid[0] = help[0] = aria[0] = role[0] = lct[0] = 0;
    if (SUCCEEDED(IUIAutomationElement_get_CurrentFrameworkId(el, &b))) ls__lower_bstr(b, fw, 32);
    b = NULL; if (SUCCEEDED(IUIAutomationElement_get_CurrentName(el, &b))) ls__lower_bstr(b, name, 160);
    b = NULL; if (SUCCEEDED(IUIAutomationElement_get_CurrentAutomationId(el, &b))) ls__lower_bstr(b, aid, 96);
    b = NULL; if (SUCCEEDED(IUIAutomationElement_get_CurrentHelpText(el, &b))) ls__lower_bstr(b, help, 160);
    b = NULL; if (SUCCEEDED(IUIAutomationElement_get_CurrentAriaProperties(el, &b))) ls__lower_bstr(b, aria, 256);
    b = NULL; if (SUCCEEDED(IUIAutomationElement_get_CurrentAriaRole(el, &b))) ls__lower_bstr(b, role, 64);
    b = NULL; if (SUCCEEDED(IUIAutomationElement_get_CurrentLocalizedControlType(el, &b))) ls__lower_bstr(b, lct, 64);

    bool chromium = !wcscmp(fw, L"chrome");
    bool web = chromium || !wcscmp(fw, L"gecko");
    e->type_name = chromium ? "Chromium web editor" : !wcscmp(fw, L"gecko") ? "Firefox web editor"
                 : !wcscmp(fw, L"wpf") ? "WPF text editor" : !wcscmp(fw, L"winform") ? "WinForms text editor"
                 : !wcscmp(fw, L"xaml") ? "WinUI/XAML text editor" : !wcscmp(fw, L"directui") ? "DirectUI text editor"
                 : !wcscmp(fw, L"qt") ? "Qt text editor" : "Accessible text editor";

    /* 1. sensitive: IsPassword or a hint; nothing else is looked at */
    if (pw || ls_uia_sensitive_hint(name) || ls_uia_sensitive_hint(aid) || ls_uia_sensitive_hint(help) || ls_uia_sensitive_hint(aria)) {
        e->password = true;
        e->kind = LS_EDITOR_UIA;
        e->tier = LS_TIER_D;
        SecureZeroMemory(name, sizeof name);
        W.probe_exit = 5;
        ls__rel(el);
        return true;
    }
    SecureZeroMemory(name, sizeof name);
    /* 2. an editable text control with a TextPattern */
    if (ctype != LS__TYPE_EDIT && ctype != LS__TYPE_DOCUMENT && ctype != LS__TYPE_COMBO) {
        e->type_name = web ? "Web page element (not a text field)" : "Unsupported control";
        W.probe_exit = 6;
        W.warming = chromium && ctype == LS__TYPE_PANE;   /* Chromium's root pane while its page tree is being built */
        ls__rel(el);
        return true;
    }
    IUIAutomationTextPattern *tp = NULL;
    IUIAutomationValuePattern *vp = NULL;
    if (FAILED(IUIAutomationElement_GetCurrentPatternAs(el, LS__PATTERN_TEXT, &LS_IID_TextPattern, (void **)&tp)) || !tp) {
        e->type_name = web ? "Web editor without text access" : "Editor without text access";
        W.probe_exit = 7;
        ls__rel(el);
        return true;
    }
    BOOL ro = TRUE;
    bool ro_known = SUCCEEDED(IUIAutomationElement_GetCurrentPatternAs(el, LS__PATTERN_VALUE, &LS_IID_ValuePattern, (void **)&vp)) && vp &&
                    SUCCEEDED(IUIAutomationValuePattern_get_CurrentIsReadOnly(vp, &ro));
    ls__rel(vp);
    if (!ro_known) {
        /* no ValuePattern (a rich document such as WPF's RichTextBox): the text's
         * own IsReadOnly attribute over the whole document, when it is one
         * definite value; a mixed or unsupported answer stays unknown */
        IUIAutomationTextRange *d = NULL;
        if (SUCCEEDED(IUIAutomationTextPattern_get_DocumentRange(tp, &d)) && d) {
            VARIANT v;
            VariantInit(&v);
            if (SUCCEEDED(IUIAutomationTextRange_GetAttributeValue(d, LS__ATTR_READONLY, &v)) && v.vt == VT_BOOL) {
                ro = v.boolVal != VARIANT_FALSE;
                ro_known = true;
            }
            VariantClear(&v);
            ls__rel(d);
        }
    }
    ls__rel(tp);
    /* the text model: IAccessible2 when this element has IAccessible2 text and
     * the selection lies in the one object holding the caret (its offsets are
     * logical UTF-16 offsets); UI Automation's otherwise */
    e->text_api = LS_TEXT_UIA;
    e->ia2_paragraphs = false;
    e->ia2_depth = 0;
    W.stats.ia2_probe = 0;
    if (ro_known && !ro) {
        ls_ia2 ia;
        int why = 0;
        if (ls__ia2_of(el, &ia, false)) {
            if (ls_ia2_selection_in_leaf(&ia)) {
                e->text_api = LS_TEXT_IA2;
                e->ia2_depth = ia.depth;
                memcpy(e->ia2_path, ia.path, sizeof e->ia2_path);
            } else ia.fail = 9;
            ls_ia2_close(&ia);
        }
        why = ia.fail;
        /* a selection across paragraphs (the caret's object does not hold it
         * all): the editor's paragraph view, when the editor is only paragraphs */
        if (e->text_api != LS_TEXT_IA2 && (why == 5 || why == 6 || why == 9)) {
            if (ls__ia2_of(el, &ia, true)) {
                e->text_api = LS_TEXT_IA2;
                e->ia2_paragraphs = true;
                e->ia2_depth = 0;
                ls_ia2_close(&ia);
                why = 50;
            } else why = 30 + ia.fail % 20;
        }
        W.stats.ia2_probe = (e->text_api == LS_TEXT_IA2 ? 100 : 0) + why;
    }
    ls__rel(el);
    e->kind = LS_EDITOR_UIA;
    e->rich = ctype == LS__TYPE_DOCUMENT || wcsstr(aria, L"multiline=true") != NULL;
    e->multiline = e->rich;
    if (!ro_known) {                                  /* editability unknown: fail closed */
        e->readonly = true;
        e->type_name = web ? "Web content (editability unknown)" : "Editor (editability unknown)";
    } else {
        e->readonly = ro || !enabled || !focus;
    }
    e->editable = !e->readonly && !e->password;
    if (!e->editable) {
        e->tier = LS_TIER_D;
        W.probe_exit = ro_known ? 9 : 8;
        /* Chromium's page document while the focus moves to an editor in it (its tree catching up) */
        W.warming = chromium && ctype == LS__TYPE_DOCUMENT && (!ro_known || ro);   /* the page itself, not an editor */
        return true;
    }
    wchar_t exe[64];
    ls_process_exe(e->pid, exe, 64);
    wchar_t roles[200];
    _snwprintf(roles, 200, L"%ls|%ls", lct, role);
    roles[199] = 0;
    e->code_context = ls_uia_code_hint(exe, roles);
    e->can_get_selection = e->can_replace = e->can_verify = e->can_undo = true;
    e->can_observe = !e->code_context;
    e->tier = e->code_context ? LS_TIER_C : LS_TIER_B;
    W.probe_exit = 10;
    return true;
}

static bool ls__op_selection(void) {
    ls__ctx x;
    if (!ls__open(&W.ed, &x)) return false;
    ls_selection *s = &W.sel;
    memset(s, 0, sizeof *s);
    bool ok = false;
    IUIAutomationTextRange *sel = ls__selection_range(x.tp, x.doc);
    int a = -1, b = -1;
    if (sel && ls__sel_pos(&x, &a, &b) && b - a <= LS_SEL_MAX) {
        int n = ls__text_of(sel, b - a, s->text, LS_SEL_MAX + 1);
        if (n >= 0) {
            s->start = a; s->end = b; s->len = n;
            s->base = a; s->context_len = 0;
            s->valid = ok = true;
        }
    }
    ls__rel(sel);
    ls__close(&x);
    return ok;
}

static bool ls__op_read(void) {
    ls__ctx x;
    if (!ls__open(&W.ed, &x)) return false;
    IUIAutomationTextRange *r = ls__range_at(x.doc, W.a, W.b);
    int n = r ? ls__text_of(r, W.b - W.a, W.text, LS_SEL_MAX + 1) : -1;
    ls__rel(r);
    ls__close(&x);
    W.text_len = n;
    return n >= 0;
}

static bool ls__op_select(void) {
    ls__ctx x;
    if (!ls__open(&W.ed, &x)) return false;
    IUIAutomationTextRange *r = ls__range_at(x.doc, W.a, W.b);
    bool ok = r && SUCCEEDED(IUIAutomationTextRange_Select(r)) && ls__wait_sel(&x, W.a, W.b, LS__SETTLE_MS);
    if (!ok && r) { W.fail_extra = W.fail_at * 1000000 + (g__last_a < 0 ? 999 : g__last_a % 1000) * 1000 + (g__last_b < 0 ? 999 : g__last_b % 1000); LS__FAIL(71); }
    ls__rel(r);
    ls__close(&x);
    return ok;
}

static bool ls__is_break(wchar_t c) { return c == L'\r' || c == L'\n' || c == 0x2028 || c == 0x2029 || c == 0x0B || c == 0x0C; }

static bool ls__op_caret(void) {
    ls__ctx x;
    if (!ls__open(&W.ed, &x)) return false;
    ls_caret_context *c = &W.cc;
    memset(c, 0, sizeof *c);
    bool ok = false;
    IUIAutomationTextRange *sel = ls__selection_range(x.tp, x.doc), *p = NULL, *r = NULL, *n1 = NULL;
    bool same = true;
    if (!sel || ls__cmp(sel, TextPatternRangeEndpoint_Start, sel, TextPatternRangeEndpoint_End, &same) != 0 || !same) goto done;
    p = ls__point(sel, TextPatternRangeEndpoint_Start);
    int caret = p ? ls__offset(x.doc, p) : -1;
    if (caret < 0) goto done;
    int k = caret < LS_CONTEXT_CHARS ? caret : LS_CONTEXT_CHARS, moved = 0;
    static wchar_t buf[LS_CONTEXT_CHARS * 4 + 8];
    int n = 0;
    if (k > 0) {
        r = ls__clone(p);
        if (!r || FAILED(IUIAutomationTextRange_MoveEndpointByUnit(r, TextPatternRangeEndpoint_Start, TextUnit_Character, -k, &moved)) || moved != -k) goto done;
        n = ls__text_of(r, k, buf, (int)(sizeof buf / sizeof buf[0]));
        if (n < 0) goto done;
    }
    /* cluster starts, as positions; then keep the caret's line and at most LS_CONTEXT_CHARS units */
    static int at[LS_CONTEXT_CHARS * 4 + 8];
    int from = 0, pos = caret - k;
    for (int i = 0; i < n;) {
        int j = ls_u16_cluster_next((const uint16_t *)buf, n, i);
        for (int q = i; q < j; q++) at[q] = pos;
        if (ls__is_break(buf[i])) from = j;
        pos++;
        i = j;
    }
    at[n] = caret;
    while (n - from > LS_CONTEXT_CHARS) from = ls_u16_cluster_next((const uint16_t *)buf, n, from);
    c->len = n - from;
    memcpy(c->text, buf + from, (size_t)c->len * sizeof(wchar_t));
    c->text[c->len] = 0;
    for (int i = 0; i <= c->len; i++) c->pos[i] = at[from + i];
    c->start = c->pos[0];
    c->caret = caret;
    SecureZeroMemory(buf, sizeof buf);
    /* what follows the caret: the end, a line break or a space means a word boundary */
    n1 = ls__clone(p);
    if (!n1 || FAILED(IUIAutomationTextRange_MoveEndpointByUnit(n1, TextPatternRangeEndpoint_End, TextUnit_Character, 1, &moved))) goto done;
    if (moved == 0) c->after_caret_is_space = true;
    else {
        wchar_t nx[8];
        int m = ls__text_of(n1, -1, nx, 8);
        c->after_caret_is_space = m <= 0 || nx[0] == L' ' || nx[0] == L'\t' || nx[0] == 0x00A0 || ls__is_break(nx[0]);
    }
    c->valid = ok = true;
done:
    ls__rel(n1);
    ls__rel(r);
    ls__rel(p);
    ls__rel(sel);
    ls__close(&x);
    return ok;
}

static bool ls__modifiers_down(void) {
    static const int keys[] = { VK_CONTROL, VK_MENU, VK_SHIFT, VK_LWIN, VK_RWIN };
    for (int i = 0; i < 5; i++) if (GetAsyncKeyState(keys[i]) & 0x8000) return true;
    return false;
}

/* Types `t` as Unicode characters (VK_PACKET): ordinary typing for the editor. */
static bool ls__type(const wchar_t *t, int n) {
    static INPUT in[2 * LS_SEL_MAX];
    if (n <= 0 || n > LS_SEL_MAX) return false;
    memset(in, 0, sizeof in);
    for (int i = 0; i < n; i++) {
        in[2 * i].type = in[2 * i + 1].type = INPUT_KEYBOARD;
        in[2 * i].ki.wScan = in[2 * i + 1].ki.wScan = t[i];
        in[2 * i].ki.dwFlags = KEYEVENTF_UNICODE;
        in[2 * i + 1].ki.dwFlags = KEYEVENTF_UNICODE | KEYEVENTF_KEYUP;
    }
    UINT count = (UINT)(2 * n);
    if (count > (UINT)(sizeof in / sizeof in[0])) return false;
    UINT sent = SendInput(count, in, sizeof(INPUT));
    SecureZeroMemory(in, sizeof in);
    return sent == count;
}

/* Splits text into line segments: seg[i] = [s, e) and the break after it. */
typedef struct ls__seg { int s, e, bs, be; } ls__seg;
static int ls__segments(const wchar_t *t, int n, ls__seg *out, int cap) {
    int k = 0, s = 0, i = 0;
    for (;;) {
        while (i < n && !ls__is_break(t[i])) i++;
        if (k >= cap) return -1;
        int be = i;
        if (i < n) be = (t[i] == L'\r' && i + 1 < n && t[i + 1] == L'\n') ? i + 2 : i + 1;
        out[k].s = s; out[k].e = i; out[k].bs = i; out[k].be = be;
        k++;
        if (i >= n) break;
        s = i = be;
    }
    return k;
}

static bool ls__read_into(ls__ctx *x, int a, int b, wchar_t *out, int cap, int *len) {
    IUIAutomationTextRange *r = ls__range_at(x->doc, a, b);
    int n = r ? ls__text_of(r, b - a, out, cap) : -1;
    ls__rel(r);
    if (len) *len = n;
    return n >= 0;
}

/* A character's class for diagnostics (never the character itself). */
static int ls__char_class(wchar_t c) {
    if (c == 0) return 0;
    if (c == L' ') return 1;
    if (c == 0x00A0) return 2;
    if (c == 0x200C) return 3;
    if (c == 0x200D || c == 0x200E || c == 0x200F || (c >= 0x202A && c <= 0x202E) || (c >= 0x2066 && c <= 0x2069)) return 4;
    if (c == 0x064A || c == 0x0643) return 5;
    if (c == 0x06CC || c == 0x06A9) return 6;
    if (c >= 0x0600 && c <= 0x06FF) return 7;
    if (c < 128) return 8;
    if (c >= 0xFB50 && c <= 0xFEFF) return 9;
    return 10;
}

static ls_replace_status ls__op_replace(void) {
    const ls_editor *e = &W.ed;
    const ls_selection *x = &W.expect;
    const wchar_t *with = W.with;
    int wn = W.with_len;
    if (!x->valid || wn <= 0 || wn > LS_SEL_MAX || x->len <= 0) return LS_REPLACE_FAILED;
    ls__ctx c;
    if (!ls__open(e, &c)) return LS_REPLACE_TARGET_CHANGED;
    ls_replace_status st = LS_REPLACE_TARGET_CHANGED;
    static wchar_t now[LS_SEL_MAX + 2], before[LS__AROUND * 4 + 8], after[LS__AROUND * 4 + 8], chk[LS__AROUND * 4 + 8];
    static ls__seg so[64], sw[64];
    int bn = 0, an = 0, after_chars = 0, nn = 0;
    /* 1. the same selection holding the same text */
    int a = -1, b = -1;
    if ((!ls__sel_pos(&c, &a, &b) || a != x->start || b != x->end) && !ls__sel_is(&c, x->start, x->end)) {
        W.fail_extra = (a < 0 ? 9999 : a % 10000) * 10000 + (b < 0 ? 9999 : b % 10000);
        LS__FAIL(51);
        goto done;
    }
    if (!ls__read_into(&c, x->start, x->end, now, LS_SEL_MAX + 1, &nn) || nn != x->len ||
        memcmp(now, x->text, (size_t)nn * sizeof(wchar_t)) != 0) { LS__FAIL(52); goto done; }
    /* 2. the text around it, to check it is untouched afterwards */
    int pre = x->start > LS__AROUND ? x->start - LS__AROUND : 0;
    if (!ls__read_into(&c, pre, x->start, before, (int)(sizeof before / sizeof before[0]), &bn)) { LS__FAIL(53); goto done; }
    an = ls__read_from(&c, x->end, LS__AROUND, after, (int)(sizeof after / sizeof after[0]), &after_chars);
    if (an < 0) { LS__FAIL(54); goto done; }
    /* 3. line segments: the breaks must match and are never typed */
    int ko = ls__segments(x->text, x->len, so, 64), kw = ls__segments(with, wn, sw, 64);
    if (ko <= 0 || ko != kw) { W.fail_extra = ko * 100 + kw; LS__FAIL(55); st = LS_REPLACE_UNSUPPORTED; goto done; }
    for (int i = 0; i < ko; i++) {
        int lo = so[i].be - so[i].bs, lw = sw[i].be - sw[i].bs;
        if (lo != lw || memcmp(x->text + so[i].bs, with + sw[i].bs, (size_t)lo * sizeof(wchar_t)) != 0) { LS__FAIL(56); st = LS_REPLACE_UNSUPPORTED; goto done; }
        if (so[i].e > so[i].s && sw[i].e == sw[i].s) { LS__FAIL(57); st = LS_REPLACE_UNSUPPORTED; goto done; }   /* would need a deletion */
    }
    /* 4. the keys of the shortcut must be up: typing with Ctrl or Alt held would be a shortcut */
    {
        ULONGLONG t0 = GetTickCount64();
        while (ls__modifiers_down()) {
            if (GetTickCount64() - t0 > 1000) { LS__FAIL(58); st = LS_REPLACE_FAILED; goto done; }
            Sleep(10);
        }
    }
    /* 5. each changed line, last first (earlier positions stay valid) */
    bool typed = false;
    int caret_late = -1;
    for (int i = ko - 1; i >= 0; i--) {
        int ol = so[i].e - so[i].s, wl = sw[i].e - sw[i].s;
        if (ol == wl && !memcmp(x->text + so[i].s, with + sw[i].s, (size_t)ol * sizeof(wchar_t))) continue;
        int sa = x->start + ls__clusters(x->text, so[i].s), sb = sa + ls__clusters(x->text + so[i].s, ol);
        IUIAutomationTextRange *r = ls__range_at(c.doc, sa, sb);
        int got = -1;
        if (r && sb > sa) got = ls__text_of(r, sb - sa, now, LS_SEL_MAX + 1);
        else if (r) got = 0;
        bool ok = r && got == ol && (ol == 0 || !memcmp(now, x->text + so[i].s, (size_t)ol * sizeof(wchar_t)));
        if (ok) ok = SUCCEEDED(IUIAutomationTextRange_Select(r)) && ls__wait_sel(&c, sa, sb, LS__SETTLE_MS);
        ls__rel(r);
        if (ok && ol > 0) {
            /* what typing will overwrite, read from the selection itself rather
             * than from positions: a provider whose positions do not follow the
             * logical order (Chromium's UI Automation around right-to-left runs)
             * can report [sa, sb) while the editor selected something else */
            IUIAutomationTextRange *sel = ls__selection_range(c.tp, c.doc);
            int n2 = sel ? ls__text_of(sel, -1, now, LS_SEL_MAX + 1) : -1;
            ls__rel(sel);
            if (n2 != ol || memcmp(now, x->text + so[i].s, (size_t)ol * sizeof(wchar_t)) != 0) {
                W.fail_extra = i * 1000 + (n2 < 0 ? 999 : n2 % 1000);
                LS__FAIL(63);
                st = typed ? LS_REPLACE_UNVERIFIED : LS_REPLACE_TARGET_CHANGED;
                goto done;
            }
        }
        if (!ok || !ls__same_window(e)) { W.fail_extra = W.fail_at * 1000000 + i * 1000 + (got < 0 ? 999 : got); LS__FAIL(59); st = typed ? LS_REPLACE_UNVERIFIED : LS_REPLACE_TARGET_CHANGED; goto done; }
        if (!ls__type(with + sw[i].s, wl)) { LS__FAIL(60); st = LS_REPLACE_UNVERIFIED; goto done; }
        typed = true;
        int want = sa + ls__clusters(with + sw[i].s, wl);
        /* the caret after the typed text: a provider that re-renders may report
         * it late; the text itself is verified below either way */
        if (!ls__wait_sel(&c, want, want, LS__SETTLE_MS)) {
            /* nothing else is selected or typed before this line's text is in place */
            caret_late = want;
            ULONGLONG t0 = GetTickCount64();
            int got2 = -1;
            for (;;) {
                (void)ls__refresh_doc(&c);
                if (ls__read_into(&c, sa, want, now, LS_SEL_MAX + 1, &got2) && got2 == wl &&
                    !memcmp(now, with + sw[i].s, (size_t)wl * sizeof(wchar_t))) break;
                if (GetTickCount64() - t0 > LS__TYPED_MS) {
                    W.fail_extra = W.fail_at * 1000000 + (g__last_a < 0 ? 999 : g__last_a % 1000) * 1000 + (g__last_b < 0 ? 999 : g__last_b % 1000);
                    LS__FAIL(61);
                    st = LS_REPLACE_UNVERIFIED;
                    goto done;
                }
                Sleep(15);
            }
        }
    }
    /* 6. verify: the new text in place, the surroundings unchanged */
    st = LS_REPLACE_UNVERIFIED;
    {
        int new_end = x->start + ls__clusters(with, wn);
        ULONGLONG t0 = GetTickCount64();
        for (;;) {
            int n1 = -1, n2 = -1, n3 = -1;
            (void)ls__refresh_doc(&c);
            bool ok = ls__read_into(&c, x->start, new_end, now, LS_SEL_MAX + 1, &n1) && n1 == wn && !memcmp(now, with, (size_t)wn * sizeof(wchar_t)) &&
                      ls__read_into(&c, pre, x->start, chk, (int)(sizeof chk / sizeof chk[0]), &n2) && n2 == bn &&
                      !memcmp(chk, before, (size_t)bn * sizeof(wchar_t));
            int ac = -1;
            if (ok) {
                n3 = ls__read_from(&c, new_end, LS__AROUND, chk, (int)(sizeof chk / sizeof chk[0]), &ac);
                ok = n3 == an && ac == after_chars && !memcmp(chk, after, (size_t)an * sizeof(wchar_t));
            }
            if (ok) { st = LS_REPLACE_OK; break; }
            if (GetTickCount64() - t0 > LS__TYPED_MS) {
                W.fail_extra = ls__code2(n1) * 1000000 + ls__code2(n2) * 10000 + ls__code2(n3) * 100 + ls__code2(ac);
                if (n1 == wn && n2 < 0) {
                    /* the new text read back differs: where, and what kind of
                     * character the editor holds there and what was typed (classes, never text) */
                    int at = 0;
                    while (at < wn && now[at] == with[at]) at++;
                    W.fail_extra = 90000000 + ls__code2(at) * 10000 + ls__char_class(at < wn ? now[at] : 0) * 100 + ls__char_class(at < wn ? with[at] : 0);
                }
                LS__FAIL(62);
                break;
            }
            Sleep(15);
        }
    }
    if (st == LS_REPLACE_OK && caret_late >= 0) W.stats.caret_late++;
done:
    SecureZeroMemory(now, sizeof now);
    SecureZeroMemory(before, sizeof before);
    SecureZeroMemory(after, sizeof after);
    SecureZeroMemory(chk, sizeof chk);
    ls__close(&c);
    return st;
}

/* ---------------------------------------------------------------------
 * the IAccessible2 text model (worker thread)
 *
 * The element is the one UI Automation verified (ls__open: same window, same
 * runtime id, not a password field); positions are UTF-16 offsets in the
 * object holding the caret, which must be the object the editor was probed
 * with (its path). One coordinate system for the whole correction.
 * --------------------------------------------------------------------- */

static bool ls__ia2_open(ls__ctx *c, ls_ia2 *x) {
    memset(x, 0, sizeof *x);
    if (!ls__open(&W.ed, c)) return false;
    if (!ls__ia2_of(c->el, x, W.ed.ia2_paragraphs)) { W.fail_extra = x->fail; LS__FAIL(80); ls__close(c); return false; }
    if (!ls_ia2_same_path(x, W.ed.ia2_path, W.ed.ia2_depth)) { LS__FAIL(81); ls_ia2_close(x); ls__close(c); return false; }
    return true;
}

static void ls__ia2_end(ls__ctx *c, ls_ia2 *x) {
    ls_ia2_close(x);
    ls__close(c);
}

/* Bounded wait until the object's selection is [a, b), each look on a fresh
 * object (a framework editor may replace it while it settles). */
static bool ls__ia2_wait_sel(int a, int b, DWORD ms) {
    ULONGLONG t0 = GetTickCount64();
    for (;;) {
        ls__ctx c;
        ls_ia2 x;
        int s = -1, e = -1;
        bool got = ls__ia2_open(&c, &x) && ls_ia2_selection(&x, &s, &e);
        if (got) ls__ia2_end(&c, &x);
        if (got && s == a && e == b) return true;
        g__last_a = s; g__last_b = e;
        if (GetTickCount64() - t0 >= ms) return false;
        Sleep(10);
    }
}

/* Text [a, b) read on a fresh object; -1 when it cannot be read. */
static int ls__ia2_read(int a, int b, wchar_t *out, int cap) {
    ls__ctx c;
    ls_ia2 x;
    if (!ls__ia2_open(&c, &x)) return -1;
    int n = ls_ia2_text(&x, a, b, out, cap);
    ls__ia2_end(&c, &x);
    return n;
}

/* raw: embedded-object characters (U+FFFC) are kept; only for the text around
 * a replacement, which is compared unit for unit and never edited */
static int ls__ia2_read_raw(int a, int b, wchar_t *out, int cap) {
    ls__ctx c;
    ls_ia2 x;
    if (!ls__ia2_open(&c, &x)) return -1;
    int n = ls_ia2_text_raw(&x, a, b, out, cap);
    ls__ia2_end(&c, &x);
    return n;
}

static bool ls__ia2_op_selection(void) {
    ls__ctx c;
    ls_ia2 x;
    if (!ls__ia2_open(&c, &x)) return false;
    ls_selection *s = &W.sel;
    memset(s, 0, sizeof *s);
    int a = -1, b = -1;
    bool ok = ls_ia2_selection(&x, &a, &b) && b - a <= LS_SEL_MAX && ls_ia2_selection_in_leaf(&x);
    if (ok) {
        int n = ls_ia2_text(&x, a, b, s->text, LS_SEL_MAX + 1);
        ok = n == b - a;
        if (ok) {
            s->start = a; s->end = b; s->len = n;
            s->base = a; s->context_len = 0;
            s->valid = true;
        }
    }
    if (!ok) LS__FAIL(82);
    ls__ia2_end(&c, &x);
    return ok;
}

static bool ls__ia2_op_read(void) {
    W.text_len = ls__ia2_read(W.a, W.b, W.text, LS_SEL_MAX + 1);
    return W.text_len >= 0;
}

static bool ls__ia2_op_select(void) {
    ls__ctx c;
    ls_ia2 x;
    if (!ls__ia2_open(&c, &x)) return false;
    int n = ls_ia2_count(&x);
    bool ok = n >= 0 && W.b <= n && ls_ia2_select(&x, W.a, W.b);
    ls__ia2_end(&c, &x);
    ok = ok && ls__ia2_wait_sel(W.a, W.b, LS__SETTLE_MS);
    if (!ok) { W.fail_extra = (g__last_a < 0 ? 999 : g__last_a % 1000) * 1000 + (g__last_b < 0 ? 999 : g__last_b % 1000); LS__FAIL(83); }
    return ok;
}

static bool ls__ia2_op_caret(void) {
    ls__ctx c;
    ls_ia2 x;
    if (!ls__ia2_open(&c, &x)) return false;
    ls_caret_context *cc = &W.cc;
    memset(cc, 0, sizeof *cc);
    bool ok = false;
    static wchar_t buf[LS_CONTEXT_CHARS * 2 + 8];
    int s = -1, e = -1, n = ls_ia2_count(&x);
    if (n < 0 || !ls_ia2_selection(&x, &s, &e) || s != e || s > n) goto done;
    int from = s > LS_CONTEXT_CHARS * 2 ? s - LS_CONTEXT_CHARS * 2 : 0;
    int got = ls_ia2_text_raw(&x, from, s, buf, (int)(sizeof buf / sizeof buf[0]));
    if (got != s - from) goto done;
    /* the caret's line only, never across an embedded object; then at most LS_CONTEXT_CHARS units */
    int k = 0;
    for (int i = 0; i < got; i++) if (ls__is_break(buf[i]) || buf[i] == LS_IA2_EMBED) k = i + 1;
    if (from > 0 && k == 0) k = ls_u16_cluster_next((const uint16_t *)buf, got, 0);   /* never start inside a character */
    while (got - k > LS_CONTEXT_CHARS) k = ls_u16_cluster_next((const uint16_t *)buf, got, k);
    cc->len = got - k;
    memcpy(cc->text, buf + k, (size_t)cc->len * sizeof(wchar_t));
    cc->text[cc->len] = 0;
    for (int i = 0; i <= cc->len; i++) cc->pos[i] = from + k + i;
    cc->start = from + k;
    cc->caret = s;
    if (s >= n) cc->after_caret_is_space = true;
    else {
        wchar_t nx[2];
        int m = ls_ia2_text_raw(&x, s, s + 1, nx, 2);
        cc->after_caret_is_space = m != 1 || nx[0] == L' ' || nx[0] == L'\t' || nx[0] == 0x00A0 || ls__is_break(nx[0]) || nx[0] == LS_IA2_EMBED;
    }
    cc->valid = ok = true;
done:
    SecureZeroMemory(buf, sizeof buf);
    if (!ok) LS__FAIL(84);
    ls__ia2_end(&c, &x);
    return ok;
}

/* Replacement in IAccessible2 offsets: the same steps as ls__op_replace (the
 * same selection holding the same text, surroundings recorded, line breaks
 * never typed, each changed line selected exactly and typed, then the new text
 * and its surroundings verified), each provider look on a fresh object. */
static ls_replace_status ls__ia2_op_replace(void) {
    const ls_selection *x = &W.expect;
    const wchar_t *with = W.with;
    int wn = W.with_len;
    if (!x->valid || wn <= 0 || wn > LS_SEL_MAX || x->len <= 0 || x->end - x->start != x->len) return LS_REPLACE_FAILED;
    ls_replace_status st = LS_REPLACE_TARGET_CHANGED;
    static wchar_t now[LS_SEL_MAX + 2], before[LS__AROUND + 2], after[LS__AROUND + 2], chk[LS_SEL_MAX + LS__AROUND * 2 + 8];
    static ls__seg so[64], sw[64];
    int bn = -1, an = -1, total = -1;
    /* 1. the same selection holding the same text; the text around it */
    {
        ls__ctx c;
        ls_ia2 ia;
        if (!ls__ia2_open(&c, &ia)) return LS_REPLACE_TARGET_CHANGED;
        int s = -1, e = -1;
        bool ok = ls_ia2_selection(&ia, &s, &e) && s == x->start && e == x->end && ls_ia2_selection_in_leaf(&ia);
        if (!ok) { W.fail_extra = (s < 0 ? 9999 : s % 10000) * 10000 + (e < 0 ? 9999 : e % 10000); LS__FAIL(85); }
        ok = ok && ls_ia2_text(&ia, x->start, x->end, now, LS_SEL_MAX + 1) == x->len && !memcmp(now, x->text, (size_t)x->len * sizeof(wchar_t));
        if (!ok && W.fail_at != 85) LS__FAIL(86);
        total = ok ? ls_ia2_count(&ia) : -1;
        int pre = x->start > LS__AROUND ? x->start - LS__AROUND : 0;
        int post = total >= 0 ? (total - x->end > LS__AROUND ? x->end + LS__AROUND : total) : -1;
        if (ok) {
            /* the surroundings may hold embedded objects (a link, an image): kept as
             * U+FFFC and compared unit for unit; the span itself never holds one */
            bn = ls_ia2_text_raw(&ia, pre, x->start, before, LS__AROUND + 1);
            an = ls_ia2_text_raw(&ia, x->end, post, after, LS__AROUND + 1);
            ok = bn == x->start - pre && an == post - x->end;
            if (!ok) LS__FAIL(87);
        }
        ls__ia2_end(&c, &ia);
        if (!ok) goto done;
    }
    /* 2. line segments: the breaks must match and are never typed */
    int ko = ls__segments(x->text, x->len, so, 64), kw = ls__segments(with, wn, sw, 64);
    if (ko <= 0 || ko != kw) { W.fail_extra = ko * 100 + kw; LS__FAIL(55); st = LS_REPLACE_UNSUPPORTED; goto done; }
    for (int i = 0; i < ko; i++) {
        int lo = so[i].be - so[i].bs, lw = sw[i].be - sw[i].bs;
        if (lo != lw || memcmp(x->text + so[i].bs, with + sw[i].bs, (size_t)lo * sizeof(wchar_t)) != 0) { LS__FAIL(56); st = LS_REPLACE_UNSUPPORTED; goto done; }
        if (so[i].e > so[i].s && sw[i].e == sw[i].s) { LS__FAIL(57); st = LS_REPLACE_UNSUPPORTED; goto done; }
    }
    /* 3. the keys of the shortcut must be up */
    {
        ULONGLONG t0 = GetTickCount64();
        while (ls__modifiers_down()) {
            if (GetTickCount64() - t0 > 1000) { LS__FAIL(58); st = LS_REPLACE_FAILED; goto done; }
            Sleep(10);
        }
    }
    /* 4. each changed line, last first (earlier offsets stay valid) */
    bool typed = false;
    for (int i = ko - 1; i >= 0; i--) {
        int ol = so[i].e - so[i].s, wl = sw[i].e - sw[i].s;
        if (ol == wl && !memcmp(x->text + so[i].s, with + sw[i].s, (size_t)ol * sizeof(wchar_t))) continue;
        int sa = x->start + so[i].s, sb = sa + ol;
        bool ok = false;
        {
            ls__ctx c;
            ls_ia2 ia;
            if (ls__ia2_open(&c, &ia)) {
                ok = ls_ia2_text(&ia, sa, sb, now, LS_SEL_MAX + 1) == ol && (ol == 0 || !memcmp(now, x->text + so[i].s, (size_t)ol * sizeof(wchar_t))) &&
                     ls_ia2_select(&ia, sa, sb);
                ls__ia2_end(&c, &ia);
            }
        }
        ok = ok && ls__ia2_wait_sel(sa, sb, LS__SETTLE_MS);
        if (!ok || !ls__same_window(&W.ed)) { W.fail_extra = i * 1000; LS__FAIL(88); st = typed ? LS_REPLACE_UNVERIFIED : LS_REPLACE_TARGET_CHANGED; goto done; }
        if (!ls__type(with + sw[i].s, wl)) { LS__FAIL(60); st = LS_REPLACE_UNVERIFIED; goto done; }
        typed = true;
        /* nothing else is selected or typed before this line's text is in place */
        ULONGLONG t0 = GetTickCount64();
        for (;;) {
            if (ls__ia2_read(sa, sa + wl, now, LS_SEL_MAX + 1) == wl && !memcmp(now, with + sw[i].s, (size_t)wl * sizeof(wchar_t))) break;
            if (GetTickCount64() - t0 > LS__TYPED_MS) { LS__FAIL(89); st = LS_REPLACE_UNVERIFIED; goto done; }
            Sleep(15);
        }
    }
    /* 5. verify once: the new text in place, the surroundings unchanged */
    st = LS_REPLACE_UNVERIFIED;
    {
        int new_end = x->start + wn, pre = x->start - bn, last_t2 = -2;
        ULONGLONG t0 = GetTickCount64();
        for (;;) {
            int n = ls__ia2_read_raw(pre, new_end + an, chk, (int)(sizeof chk / sizeof chk[0]));
            if (n == bn + wn + an && !memcmp(chk, before, (size_t)bn * sizeof(wchar_t)) && !memcmp(chk + bn, with, (size_t)wn * sizeof(wchar_t)) &&
                !memcmp(chk + bn + wn, after, (size_t)an * sizeof(wchar_t))) {
                /* and nothing after the old end was lost or added */
                ls__ctx c;
                ls_ia2 ia;
                int t2 = -1;
                if (ls__ia2_open(&c, &ia)) { t2 = ls_ia2_count(&ia); ls__ia2_end(&c, &ia); }
                if (t2 == total + wn - x->len) { st = LS_REPLACE_OK; break; }
                last_t2 = t2;
            }
            if (GetTickCount64() - t0 > LS__TYPED_MS) {
                /* units read around the new text, and the editor's length after (and expected) */
                /* (when the last read failed at the window check, its detail is kept) */
                if (n >= 0 || W.fail_at != 4)
                    W.fail_extra = (n < 0 ? 999 : n % 1000) * 1000000 + (last_t2 < 0 ? 999 : last_t2 % 1000) * 1000 + (total + wn - x->len) % 1000;
                LS__FAIL(90);
                break;
            }
            Sleep(15);
        }
    }
done:
    SecureZeroMemory(now, sizeof now);
    SecureZeroMemory(before, sizeof before);
    SecureZeroMemory(after, sizeof after);
    SecureZeroMemory(chk, sizeof chk);
    return st;
}

static void ls__op_warm(void) {
    IUIAutomationElement *el = NULL;
    if (SUCCEEDED(IUIAutomation_GetFocusedElement(W.uia, &el)) && el) {
        int t = 0;
        IUIAutomationElement_get_CurrentControlType(el, &t);
        ls__rel(el);
    }
}

static DWORD WINAPI ls__worker(void *arg) {
    (void)arg;
    HRESULT hr = CoInitializeEx(NULL, COINIT_MULTITHREADED);
    bool com = SUCCEEDED(hr);
    if (com) hr = CoCreateInstance(&LS_CLSID_CUIAutomation, NULL, CLSCTX_INPROC_SERVER, &LS_IID_IUIAutomation, (void **)&W.uia);
    if (com && SUCCEEDED(hr) && W.uia) {
        IUIAutomation2 *u2 = NULL;
        if (SUCCEEDED(IUIAutomation_QueryInterface(W.uia, &LS_IID_IUIAutomation2, (void **)&u2)) && u2) {
            IUIAutomation2_put_ConnectionTimeout(u2, 1000);
            IUIAutomation2_put_TransactionTimeout(u2, 1200);
            IUIAutomation2_Release(u2);
        }
        W.init_ok = true;
    }
    for (;;) {
        WaitForSingleObject(W.go, INFINITE);
        ls__op op = W.op;
        if (op == LS__OP_QUIT) break;
        W.ok = false;
        W.fail_at = W.fail_prev = W.fail_extra = 0;
        W.warming = false;
        if (W.init_ok) {
            bool ia2 = W.ed.kind == LS_EDITOR_UIA && W.ed.text_api == LS_TEXT_IA2;   /* the editor's coordinates */
            switch (op) {
            case LS__OP_PROBE: W.ok = ls__op_probe(); W.stats.probe_exit = W.probe_exit * 100000 + W.out_ed.uia_type % 100000; break;
            case LS__OP_SELECTION: W.ok = ia2 ? ls__ia2_op_selection() : ls__op_selection(); break;
            case LS__OP_READ: W.ok = ia2 ? ls__ia2_op_read() : ls__op_read(); break;
            case LS__OP_SELECT: W.ok = ia2 ? ls__ia2_op_select() : ls__op_select(); break;
            case LS__OP_CARET: W.ok = ia2 ? ls__ia2_op_caret() : ls__op_caret(); break;
            case LS__OP_REPLACE: W.rs = ia2 ? ls__ia2_op_replace() : ls__op_replace(); W.ok = true; break;
            case LS__OP_WARM: ls__op_warm(); W.ok = true; break;
            default: break;
            }
        }
        if (!W.ok || (op == LS__OP_REPLACE && W.rs != LS_REPLACE_OK)) { W.stats.last_fail = W.fail_at; W.stats.last_extra = W.fail_extra; }
        if (op == LS__OP_REPLACE) {                   /* kept apart: later reads (the observer) must not hide it */
            W.stats.replace_fail = W.rs == LS_REPLACE_OK ? 0 : W.fail_prev * 1000 + W.fail_at;
            W.stats.replace_extra = W.rs == LS_REPLACE_OK ? 0 : W.fail_extra;
        }
        SetEvent(W.done);
        InterlockedExchange(&W.busy, 0);
    }
    if (W.uia) { IUIAutomation_Release(W.uia); W.uia = NULL; }
    if (com) CoUninitialize();
    SetEvent(W.done);
    InterlockedExchange(&W.busy, 0);
    return 0;
}

/* ---------------------------------------------------------------------
 * UI thread side
 * --------------------------------------------------------------------- */

static bool ls__start(void) {
    if (W.started) return W.thread != NULL;
    W.started = true;
    QueryPerformanceFrequency(&W.qpf);
    W.go = CreateEventW(NULL, FALSE, FALSE, NULL);
    W.done = CreateEventW(NULL, TRUE, FALSE, NULL);
    if (!W.go || !W.done) return false;
    W.thread = CreateThread(NULL, 0, ls__worker, NULL, 0, NULL);
    return W.thread != NULL;
}

/* Takes the request slot; false when the worker still serves an abandoned request. */
static bool ls__acquire(DWORD wait_ms) {
    if (!ls__start()) return false;
    ULONGLONG t0 = GetTickCount64();
    while (InterlockedCompareExchange(&W.busy, 1, 0) != 0) {
        if (GetTickCount64() - t0 >= wait_ms) return false;
        WaitForSingleObject(W.done, 5);
        Sleep(1);
    }
    return true;
}

/* Runs the filled request; false on a timeout (the slot stays taken until the worker finishes). */
static bool ls__run(ls__op op, DWORD timeout) {
    LARGE_INTEGER t0, t1;
    QueryPerformanceCounter(&t0);
    ResetEvent(W.done);
    W.op = op;
    SetEvent(W.go);
    DWORD r = WaitForSingleObject(W.done, timeout);
    QueryPerformanceCounter(&t1);
    double ms = (double)(t1.QuadPart - t0.QuadPart) * 1000.0 / (double)(W.qpf.QuadPart ? W.qpf.QuadPart : 1);
    W.stats.calls++;
    W.stats.last_ms = ms;
    W.stats.total_ms += ms;
    if (ms > W.stats.max_ms) W.stats.max_ms = ms;
    if (r != WAIT_OBJECT_0) { W.stats.timeouts++; return false; }
    if (!W.ok) W.stats.failures++;
    return W.ok;
}

void ls_uia_get_stats(ls_uia_stats *out) { *out = W.stats; }

/* The probe only reads. A browser whose accessibility tree is first being
 * built (the first look after it starts) answers late, or reports its root
 * pane or its page document as focused; the probe is then repeated, at most
 * four looks within a bounded time, instead of calling the field unsupported. */
#define LS__PROBE_WARM_MS 3000
static bool g__patient;
void ls_uia_set_patient(bool on) { g__patient = on; }
bool ls_uia_probe(ls_editor *e) {
    const ls_editor in = *e;
    ULONGLONG t0 = GetTickCount64();
    for (int attempt = 0;; attempt++) {
        *e = in;
        bool last = attempt >= (g__patient ? 3 : 0);   /* the user's shortcut: at most four looks; observation: one */
        if (!ls__acquire(LS__TIMEOUT_MS)) { e->kind = LS_EDITOR_NONE; e->tier = LS_TIER_D; e->type_name = "Not responding"; return false; }
        W.ed = in;
        if (!ls__run(LS__OP_PROBE, LS__TIMEOUT_MS)) {
            e->kind = LS_EDITOR_NONE; e->tier = LS_TIER_D; e->type_name = "Not responding";
            if (last || GetTickCount64() - t0 > LS__PROBE_WARM_MS) return false;
            W.stats.probe_retries++;
            continue;                                   /* ls__acquire waits for the late answer */
        }
        *e = W.out_ed;
        if (!W.warming || last || GetTickCount64() - t0 > LS__PROBE_WARM_MS) return true;
        W.stats.probe_retries++;
        Sleep(250);
    }
}

bool ls_uia_get_selection(const ls_editor *e, ls_selection *sel) {
    memset(sel, 0, sizeof *sel);
    if (!ls__acquire(LS__TIMEOUT_MS)) return false;
    W.ed = *e;
    if (!ls__run(LS__OP_SELECTION, LS__TIMEOUT_MS)) return false;
    *sel = W.sel;
    SecureZeroMemory(&W.sel, sizeof W.sel);
    return sel->valid;
}

bool ls_uia_read(const ls_editor *e, int start, int end, wchar_t *out, int cap, int *len) {
    if (start < 0 || end < start || end - start > LS_SEL_MAX) return false;
    if (!ls__acquire(LS__TIMEOUT_MS)) return false;
    W.ed = *e;
    W.a = start; W.b = end;
    if (!ls__run(LS__OP_READ, LS__TIMEOUT_MS)) return false;
    bool ok = W.text_len >= 0 && W.text_len < cap;
    if (ok) { memcpy(out, W.text, (size_t)W.text_len * sizeof(wchar_t)); out[W.text_len] = 0; if (len) *len = W.text_len; }
    SecureZeroMemory(W.text, sizeof W.text);
    return ok;
}

bool ls_uia_select(const ls_editor *e, int start, int end) {
    if (!ls__acquire(LS__TIMEOUT_MS)) return false;
    W.ed = *e;
    W.a = start; W.b = end;
    return ls__run(LS__OP_SELECT, LS__TIMEOUT_MS + LS__SETTLE_MS);
}

bool ls_uia_caret_context(const ls_editor *e, ls_caret_context *c) {
    memset(c, 0, sizeof *c);
    if (!ls__acquire(LS__TIMEOUT_MS)) return false;
    W.ed = *e;
    if (!ls__run(LS__OP_CARET, LS__TIMEOUT_MS)) return false;
    *c = W.cc;
    SecureZeroMemory(&W.cc, sizeof W.cc);
    return c->valid;
}

ls_replace_status ls_uia_replace(const ls_editor *e, const ls_selection *expect, const wchar_t *with, int with_len) {
    if (with_len <= 0 || with_len > LS_SEL_MAX) return LS_REPLACE_FAILED;
    if (!ls__acquire(LS__TIMEOUT_MS)) return LS_REPLACE_FAILED;
    W.ed = *e;
    W.expect = *expect;
    memcpy(W.with, with, (size_t)with_len * sizeof(wchar_t));
    W.with[with_len] = 0;
    W.with_len = with_len;
    /* a timeout after typing may have started is not a clean failure */
    ls_replace_status st = ls__run(LS__OP_REPLACE, LS__REPLACE_MS) ? W.rs : LS_REPLACE_UNVERIFIED;
    SecureZeroMemory(W.with, sizeof W.with);
    SecureZeroMemory(&W.expect, sizeof W.expect);
    return st;
}

/* Fire and forget: the UI thread does not wait for it. */
void ls_uia_warm(void) {
    if (!ls__start() || InterlockedCompareExchange(&W.busy, 1, 0) != 0) return;
    ResetEvent(W.done);
    W.op = LS__OP_WARM;
    SetEvent(W.go);
}

void ls_uia_shutdown(void) {
    if (!W.thread) return;
    if (ls__acquire(500)) {
        ResetEvent(W.done);
        W.op = LS__OP_QUIT;
        SetEvent(W.go);
        WaitForSingleObject(W.thread, 1000);
    }
    CloseHandle(W.thread);
    W.thread = NULL;
}
