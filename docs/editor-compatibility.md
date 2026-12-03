# Editor compatibility (Phase 06)

CSL supports editors by the **technology** they expose, not by application
name. Every capability is decided for the focused editor at the moment it is
used, so two fields in the same application can be supported differently
(a chat composer and the password field next to it, a VS Code chat input and
its code editor).

## Adapters

| Adapter | Source | Editors | How text is read | How text is replaced |
|---|---|---|---|---|
| Win32 edit | `src/editor.c` | Standard Edit, RichEdit 2.0/4.1 (RICHEDIT50W), classic Notepad, WinForms TextBox (an Edit) | `EM_GETSEL`, `EM_GETLINE` / `WM_GETTEXT` (bounded) | `EM_REPLACESEL` (one undoable edit) |
| UI Automation | `src/uia.c` | Chromium (Chrome, Edge, Electron apps such as VS Code chat inputs and Discord), other providers with a TextPattern (WPF, WinUI/XAML, Qt with its accessibility plugin, Firefox) | `IUIAutomationTextPattern` selection and bounded ranges | exact range `Select()`, verified, then the new text typed as Unicode characters (`SendInput` `KEYEVENTF_UNICODE`), verified by reading back |

No browser extension, remote debugging, injected code, DLL, driver, clipboard
or elevated helper is used. Nothing is specific to a website, a CSS class or a
JavaScript framework.

## Capability tiers

| Tier | Meaning | Who gets it today |
|---|---|---|
| A — full | manual correction, smart observation, exact-range replacement, undo; eligible for Automatic only after the Phase 07 gate | Win32 Edit / RichEdit controls |
| B — manual + suggestions | verified selected-text correction, Smart Suggestions with explicit acceptance, undo; **no automatic correction** | eligible UI Automation editors (browser inputs, textareas, contenteditable and rich-text editors) |
| C — manual only | explicit selected-text correction; nothing is observed while typing | source code editors and terminals (VS Code editor, Windows Terminal, consoles, IDEs; editors that describe themselves as "editor", "terminal" or "code") |
| D — unsupported / protected | nothing read, nothing changed; layout switching still works | password, PIN, one-time code, card fields; read-only or disabled fields; controls whose editability is unknown; elevated or inaccessible applications; anything that is not a text field |

The Applications settings page shows the tier of the last editor CSL looked at
in the application you came from, with its editor type ("Chromium web
editor", "Win32 Edit control" ...), and says that other fields in the same
application can differ.

## UI Automation adapter in detail

**Threading.** All provider calls run on one dedicated MTA worker thread
(`CoInitializeEx(COINIT_MULTITHREADED)`, `CUIAutomation`, connection timeout
1 s, transaction timeout 1.2 s). The UI thread hands it one request and waits
at most 1.5 s (4 s for a replacement). A request that timed out leaves the
worker busy; later requests fail fast until it returns, so a hung provider
never blocks CSL's island, shortcuts or layout switching. COM objects are
released inside each request; nothing is cached across requests.

**Identity and stale elements.** The editor is the focused element of the
foreground window, identified by its UI Automation runtime id. Every request
re-reads the focused element and compares the runtime id (and the foreground
window and its focus window). A suggestion or an undo step is only ever
applied to the same element: a rebuilt editor (framework re-render that
replaces the node), another field, another tab or another window all fail
the check, and nothing is written.

**Eligibility, before any text is read** (fail closed):

1. `IsPassword` is false;
2. no sensitive hint in the element's name, automation id (the HTML id in
   Chromium), help text or ARIA properties: password, passcode, PIN, OTP,
   one-time code, verification / security / authentication code, 2FA, MFA,
   TOTP, CVV/CVC, card number, IBAN, social security, `current-password`,
   `new-password`, `one-time-code`, and the Persian words for password, PIN
   and verification code;
3. the control type is Edit, Document or an editable ComboBox, and it has a
   TextPattern;
4. a ValuePattern exists and says the control is **not** read-only; when
   editability cannot be established the editor is treated as read-only;
5. enabled and holding keyboard focus; the element belongs to the foreground
   application.

**Positions.** UI Automation has no character offsets. CSL counts characters
from the editor's start by moving range endpoints (`MoveEndpointByUnit`), which
reads no text, up to 8,192 characters (larger offsets are refused). Providers
count user-perceived characters (Chromium moves by grapheme cluster: a
Persian letter with its zero-width non-joiner is one); CSL maps them to UTF-16
with `ls_u16_cluster_next` and every mapping is verified against the text the
provider returns, so a disagreement fails closed. When a provider lets a
range leave the editor, the part before the editor is measured and
subtracted.

**What is read.** Only the selection (manual), the text before the caret on
the caret's line up to 256 characters (Smart Suggestions), the characters at
a correction's position, and 24 characters on each side of a replacement (to
verify they are unchanged). Never the page, the document or other fields.

**Replacement.** TextPattern has no replace operation, and `ValuePattern.SetValue`
would overwrite the whole field, so neither is used. Instead:

1. the target, the selection and its text are verified again;
2. the text around it is read for the later check;
3. CSL waits (at most 1 s) until Ctrl, Alt, Shift and Windows are released,
   so typed characters can never form a shortcut;
4. for each line of the correction (last line first), the exact range is
   selected with `IUIAutomationTextRange::Select`, the selection is read back
   and must match, the foreground window must be unchanged, then the new text
   is typed as Unicode characters. Line breaks are never typed: a multi-line
   correction keeps the editor's own paragraph breaks, so Enter is never
   pressed and a composer can never be submitted;
5. the new text, the caret after it and the unchanged surroundings are read
   back (bounded wait for the browser's asynchronous update). Anything else
   is reported as "Not verified" and **not** retried or rolled back.

Typing goes through the editor's own input pipeline, so web frameworks see
ordinary `beforeinput`/`input` events: React controlled inputs keep their
state, ProseMirror/Lexical/Slate/Quill-style editors apply the edit to their
model, and the browser's own undo stack records it. CSL's Instant Undo
(Ctrl+Alt+Backspace) uses the same verified path in reverse, and only while
the corrected span is still exactly what CSL wrote.

No Backspace sequences, no Select All, no Ctrl+Z, no clipboard, no paste.

**Caret.** After the replacement the caret is placed after the corrected text
(and the configured trailing space) with a verified degenerate `Select()`,
so the next keystroke continues the text; typing after a smart suggestion's
span is preserved and the caret returns after it.

**Smart observation.** No keyboard hook. CSL listens to WinEvents for text
changes (value change, caret location, text selection change, and the
IAccessible2 text events Chromium and Firefox emit) from the foreground
window only, restarts a typing-pause timer (default 700 ms) and then reads
the bounded context before the caret of the focused editor. After a
foreground change CSL asks the focused element once, because Chromium only
builds its accessibility tree (and emits these events) for a client that asks;
no browser flag or extension is needed. Bulk changes are not special-cased
beyond the existing rules: a suggestion needs the wrong-layout segment to end
at the caret.

**Sources of failure and what happens:**

| Situation | Result |
|---|---|
| Provider hangs or times out | request abandoned after 1.5 s; "Could not correct here"; nothing typed |
| Element destroyed or re-rendered, focus moved, window switched | runtime id or window check fails: "Text changed - nothing done" |
| Text changed under a pending suggestion | span text check fails: nothing written |
| Shortcut keys still held after 1 s | declined, nothing typed |
| Browser applies the selection but not the text in time | "Not verified - check the text" (no retry, no rollback) |
| Selection crosses an embedded object or a structure CSL cannot map | position/text verification fails: declined |
| Line structure of the correction differs from the selection | declined (CSL never types a line break) |

## Code and terminal contexts

Tier C: manual correction of an explicitly selected range only, never Smart
Suggestions, never Automatic. Detected by process (VS Code, Cursor, Visual
Studio, JetBrains IDEs, Sublime Text, Notepad++, Windows Terminal, consoles,
PowerShell) or by the element describing itself as an editor, terminal or
code (Monaco's `aria-roledescription="editor"`). A VS Code **chat** input is
an ordinary text field and can be Tier B when it does not describe itself as
a code editor.

## Known limits

- IME composition: CSL does not inspect a composition in progress in a UIA
  editor; with the English and Persian layouts there is none.
- Rich formatting: replacing typed text inside one formatted run keeps that
  run's formatting (the browser applies the surrounding style). A selection
  that spans several formats is replaced line by line as typed text; the
  editor decides the resulting formatting. Formatting preservation is
  reported separately in the matrix.
- Emoji and other multi-unit characters before the caret are mapped with the
  cluster rules above; a provider that counts differently fails closed.
- Editors that expose no TextPattern (some custom canvases, some Electron apps
  with accessibility disabled, Telegram Desktop's Qt composer without the
  accessibility plugin, Word's canvas without the UIA document provider) stay
  Tier D. Layout switching still works there.
- Chromium may disable its accessibility tree after a long time without an
  accessibility client ("auto-disable"); the next foreground change or
  correction request turns it on again.

## Evidence

See [compatibility-matrix.md](compatibility-matrix.md) for per-editor,
per-capability results, and the CI artifact `test-evidence`
(`native-evidence/browser-compatibility-matrix.md` and the `browser-*.bmp`
screenshots).
