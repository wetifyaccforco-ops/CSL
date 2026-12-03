/*
 * LangSwitch: IAccessible2 text access (src/ia2.c), private to the editor adapters.
 *
 * IAccessible2 exposes an accessible object's text in logical order with
 * UTF-16 offsets (its "hypertext": an embedded object such as a paragraph is
 * one U+FFFC character). Chromium and Gecko implement it natively. The UI
 * Automation adapter uses it as an alternative text model for an editor it has
 * already identified and found eligible: the element, its window and its
 * security checks stay UI Automation's, only positions, reading, selecting and
 * verification move to IAccessible2's coordinates (see uia.c).
 *
 * The object that holds the caret (the "leaf") is reached from the focused
 * editor by following embedded-object characters; the chain of hyperlink
 * indices (the path) identifies it across re-renders of a framework editor,
 * which replace the objects but keep their place. Every call runs on the UI
 * Automation worker thread (MTA).
 */
#ifndef LS_IA2_H
#define LS_IA2_H

#include "ls_win.h"

#include <ole2.h>
#include <oleauto.h>

#define LS_IA2_EMBED 0xFFFC   /* an embedded object in hypertext: never read as text */

typedef struct ls_ia2 {
    IUnknown *root;           /* IAccessibleText of the focused editor */
    IUnknown *leaf;           /* IAccessibleText of the object holding the caret */
    IUnknown *leaf_acc;       /* its IAccessible (states) */
    int depth;
    int path[LS_IA2_PATH_MAX];
    int fail;                 /* where acquisition stopped (diagnostics, a code) */
    /* paragraph view (ls_ia2_open_paragraphs): the leaf is the editor itself,
     * whose text is one embedded object per paragraph; positions run through
     * the paragraphs' own texts with one unit (a line break) between two
     * paragraphs, so every position belongs to exactly one paragraph */
    bool paragraphs;
    int kids;
} ls_ia2;

/* The editor's accessible object, for the UI Automation adapter, which finds
 * it (uiautomationclient.h defines data and is included by uia.c alone):
 * the focus chain of window `w`'s client object, accepted only when its
 * bounding rectangle is `must_match` (the verified element's); with no
 * rectangle, only when the object itself reports the keyboard focus. NULL if none. */
IUnknown *ls_ia2_focus_in_window(HWND w, const RECT *must_match);
/* The IAccessible2 text of accessible object `acc` (the verified, focused
 * editor) and the object holding its caret. False when it has no
 * IAccessible2 text, is protected or read-only, or the caret cannot be placed
 * in one object. */
bool ls_ia2_open(IUnknown *acc, ls_ia2 *x);
/* The paragraph view of editor `acc`, for a selection across paragraphs: the
 * editor's text must be only paragraphs (embedded objects whose own text holds
 * no embedded object), at most LS_IA2_KIDS_MAX of them. Reading spans
 * paragraphs; selecting and the caret stay inside one paragraph. */
#define LS_IA2_KIDS_MAX 64
bool ls_ia2_open_paragraphs(IUnknown *acc, ls_ia2 *x);
void ls_ia2_close(ls_ia2 *x);
/* Same object as `path` (the leaf's place in the editor). */
bool ls_ia2_same_path(const ls_ia2 *x, const int *path, int depth);
/* Characters (UTF-16 units) in the leaf, or -1. */
int ls_ia2_count(ls_ia2 *x);
/* Text of the leaf in [a, b): the units read, or -1 (also when it holds an
 * embedded object, which is never text). At most cap - 1 units. */
int ls_ia2_text(ls_ia2 *x, int a, int b, wchar_t *out, int cap);
/* The same, embedded objects included (the caller decides what they mean). */
int ls_ia2_text_raw(ls_ia2 *x, int a, int b, wchar_t *out, int cap);
/* The leaf's selection, or its caret as an empty selection. */
bool ls_ia2_selection(ls_ia2 *x, int *s, int *e);
/* The editor's selection lies inside the leaf (nothing selected across objects). */
bool ls_ia2_selection_in_leaf(ls_ia2 *x);
/* Selects [a, b) of the leaf (a == b places the caret). */
bool ls_ia2_select(ls_ia2 *x, int a, int b);

#endif
