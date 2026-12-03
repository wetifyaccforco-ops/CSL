# Application compatibility matrix

PASS = verified by an automated test on a running Windows desktop (the GitHub
Actions `windows-2022` runner, real processes, the real `LangSwitch.exe`);
FAIL = verified not to work; NOT RUN = not tested; UNSUPPORTED = by design or
no safe adapter. Results for **representative fixtures** (a toolkit's standard
control in a test program, or a local test page in a real browser) are kept
apart from results for **actual applications**. The owner's Windows 11 PC has
not run these checks; the manual acceptance procedure is in
`docs/manual-test-checklist.md`.

Per-editor, per-capability results of every CI run are written to
`build/native-evidence/{browser,desktop,firefox,electron}-compatibility-matrix.md`
(test evidence artifact); real applications go to `application-compatibility-matrix.md`. This page summarizes them; the CI run and commit of
each statement are given below the tables.

## Representative fixtures (automated, CI)

| Technology | Fixture | Text model | Manual EN->FA / FA->EN | Multi-line | Smart Suggestions (aggregated, Apply) | Caret continuation | Undo | Layout switched | Secure / read-only refusal | Stale / race refusal | Automatic |
|---|---|---|---|---|---|---|---|---|---|---|---|
| Win32 Edit, RichEdit 2.0 / 5.0 | `tests/test_native.c` | Win32 messages | PASS | PASS | PASS | PASS | PASS | PASS | PASS | PASS | UNSUPPORTED (gate) |
| Chrome (Chromium) | `tests/fixtures/editors.html`: input, search, textarea, React-controlled input, contenteditable (plain, paragraphs, bold/italic/link), ProseMirror-, Lexical-, Slate-, Quill-style composers, iframe editor | IAccessible2 (logical order), UI Automation fallback | PASS | PASS | PASS | PASS | PASS | PASS | PASS | PASS | UNSUPPORTED (gate) |
| Microsoft Edge (Chromium) | same page | same | PASS | PASS | PASS | PASS | PASS | PASS | PASS | PASS | UNSUPPORTED (gate) |
| Electron 33 (Chromium 130) | same page in a BrowserWindow (`tests/fixtures/electron_main.js`) | same | PASS | PASS (see note 3) | PASS | PASS | PASS | PASS | PASS | PASS | UNSUPPORTED (gate) |
| Firefox (Gecko) | same page | IAccessible2 (UI Automation for focus) | PARTIAL: input, search, pm, ce paragraphs PASS; textarea FAIL (manual EN->FA in run 47198737639) | PARTIAL: ce_multi FAIL in run 47198737639 | PARTIAL: input observation FAIL in run 47198737639 | PASS where corrected | PASS where corrected | PARTIAL | PASS | PASS | UNSUPPORTED (gate) |
| Qt 6 widgets | `tests/fixtures/qt_editors.py` (PySide6 6.8.1): QLineEdit, QTextEdit as a Telegram-style composer (Enter sends), QPlainTextEdit, rich QTextEdit with bold/italic/link | UI Automation (Qt's bridge) | PASS | PASS | PASS | PASS | PASS | PASS | PASS | PASS | UNSUPPORTED (gate) |
| Windows Forms | `tests/fixtures/dotnet_editors.ps1`: TextBox (single, multi-line), RichTextBox | Win32 messages (WinForms superclasses Edit/RichEdit) | PASS | PASS | PASS | PASS | PASS | PASS | PASS | PASS | UNSUPPORTED (gate) |
| WPF | same script: TextBox (single, multi-line), RichTextBox, PasswordBox | UI Automation | PASS | PASS | PASS | PASS | PASS | PASS | PASS | PASS | UNSUPPORTED (gate) |

Formatting (bold, italic, link around the corrected words) is kept: PASS in
Chrome, Edge, Electron, Firefox (contenteditable) and Qt (rich QTextEdit).

## Actual applications

| Application | Status | Why |
|---|---|---|
| Telegram Desktop (official portable build 7.5.0) | NOT RUN: BLOCKED at sign-in (external) | CTest `application` installs the official signed client (Authenticode valid, CN=Telegram FZ-LLC), switches it to Telegram's *test environment* (`testmode`; "Test Mode" shown) and enters a reserved test number (+999 66X YYYY; `tests/fixtures/telegram_login.ps1`). Telegram accepts the number and opens the code screen, but refuses the documented test code (X repeated five times, https://core.telegram.org/api/auth#test-accounts) as "You have entered an invalid code" for data centres 1, 2 and 3 (runs 47218358507, 47219398059, 47220325637; code digits verified in the field before submit). The composer was therefore never reached and no CSL check ran in Telegram. The Qt 6 fixture is NOT evidence for Telegram. Owner-side procedure: `docs/manual-test-checklist.md`, rows 73-76 (sign in with your own account, Saved Messages). |
| ChatGPT, Gmail and other signed-in websites | NOT RUN | Need an authenticated account; never accessed. The fixture page reproduces their editor techniques (ProseMirror-, Lexical-, Slate-, Quill-style composers). |
| Visual Studio Code (official archive 1.106.3) | PASS (manual correction, with `editor.accessibilitySupport` on) | CTest `application` (run 47216276340): manual EN->FA, FA->EN (mixed), multi-line, exact-range replacement, surroundings kept, caret continuation, Undo, layout switch, focus kept, nothing submitted: PASS. Code context by design: no Smart Suggestions, no Automatic. With VS Code's default (auto) accessibility mode the editor exposes an empty text to UI Automation and CSL refuses without changing anything (run 47214600785). Copilot chat needs a signed-in account: owner-side, checklist row 78. |
| Notepad (Windows Server 2022) | PASS | CTest `application` (runs 47209704476, 47216276340): manual EN->FA, FA->EN, multi-line, exact range, caret, Undo, layout, Smart Suggestions shown/applied/undone: PASS. |
| Microsoft Word, Outlook | NOT RUN | Not installed on the runner (Office needs a licence). Word's document exposes UI Automation TextPattern; no automated evidence yet. |
| Windows Terminal, consoles | UNSUPPORTED (by design) | Code/terminal context: manual only at most, never observed. |
| Elevated applications | UNSUPPORTED | Windows (UIPI) refuses input from a non-elevated process; CSL refuses before acting. |

## Notes

1. Chromium's UI Automation text for a right-to-left line that contains a
   ZWNJ or mixed directions is not in logical order (CI run 47138820128 unit
   map). Chromium editors therefore use the IAccessible2 text model
   (`src/ia2.c`): logical UTF-16 offsets, verified per transaction; UI
   Automation remains the fallback with an extra guard (the text about to be
   overwritten is read from the selection itself before every line is typed).
2. A selection across paragraphs of a contenteditable editor is handled by the
   IAccessible2 paragraph view: one logical coordinate system (paragraph texts
   with one line-break unit between them), each line selected and verified
   inside its own paragraph.
3. Electron: in earlier runs Chromium 130 reported the page document, not the
   editor, as focused right after a selection across paragraphs; CSL then
   refused (nothing changed). Since 6c0f7b7 the shortcut's probe waits that
   out (bounded); run 47198737639: 238/238 PASS.
4. Firefox: the fixture's editor is focused by the page script; Gecko does not
   announce that focus to UI Automation in a new window, so the harness clicks
   into the editor first, as a user does. Run 47198737639 (6c0f7b7): 225 run,
   13 blocked, 4 failed: in the multi-line and Smart Suggestions failures
   Gecko's UI Automation focus was its read-only page document, not the
   editor, so CSL refused; the textarea correction stopped in the
   IAccessible2 replacement step (fail 84); the FA->EN layout check failed
   once. Firefox is therefore PARTIAL, not supported.

## Runs

The final state, with the gate commit and the portable artifact, is recorded
in `README.md` (Phase 06 gate) and `docs/editor-compatibility.md`.
