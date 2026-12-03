# Application compatibility matrix

PASS = verified on a running Windows desktop; FAIL = verified not to work;
NOT RUN = not tested; UNSUPPORTED = by design or no safe adapter. A PASS on the
CI runner (Windows Server 2022 desktop session of GitHub Actions) is marked as
such; the owner's Windows 11 PC has not run these checks yet.

| Application / control | Language switching | Selection extraction | Manual correction | Smart suggestions | Automatic | Verified exact-span replacement | Focus retention | Undo |
|---|---|---|---|---|---|---|---|---|
| Native Win32 Edit (test fixture, separate process) | PASS (CI) | PASS (CI) | PASS (CI) | PASS (CI) | UNSUPPORTED (gate not met) | PASS (CI) | PASS (CI) | PASS (CI) |
| Notepad (classic, CI runner) | PASS (CI) | see CI log | see CI log | NOT RUN | UNSUPPORTED | see CI log | PASS (CI) | NOT RUN |
| Notepad (Windows 11, RichEditD2DPT) | NOT RUN | NOT RUN | NOT RUN | NOT RUN | UNSUPPORTED | NOT RUN | NOT RUN | NOT RUN |
| Microsoft Word | NOT RUN | UNSUPPORTED | UNSUPPORTED | UNSUPPORTED | UNSUPPORTED | UNSUPPORTED | NOT RUN | UNSUPPORTED |
| Telegram Desktop | NOT RUN | UNSUPPORTED | UNSUPPORTED | UNSUPPORTED | UNSUPPORTED | UNSUPPORTED | NOT RUN | UNSUPPORTED |
| Microsoft Edge / Google Chrome (inputs, text areas) | NOT RUN | UNSUPPORTED | UNSUPPORTED | UNSUPPORTED | UNSUPPORTED | UNSUPPORTED | NOT RUN | UNSUPPORTED |
| Visual Studio Code | NOT RUN | UNSUPPORTED | UNSUPPORTED | UNSUPPORTED | UNSUPPORTED | UNSUPPORTED | NOT RUN | UNSUPPORTED |
| Windows Terminal | NOT RUN | UNSUPPORTED (excluded) | UNSUPPORTED | UNSUPPORTED | UNSUPPORTED | UNSUPPORTED | NOT RUN | UNSUPPORTED |
| Password fields | n/a | declined, PASS (CI) | declined, PASS (CI) | declined, PASS (CI) | UNSUPPORTED | n/a | PASS (CI) | n/a |
| Read-only fields | n/a | declined, PASS (CI) | declined, PASS (CI) | declined | UNSUPPORTED | n/a | PASS (CI) | n/a |
| Elevated applications | refused by Windows (UIPI), NOT RUN | UNSUPPORTED | UNSUPPORTED | UNSUPPORTED | UNSUPPORTED | UNSUPPORTED | NOT RUN | UNSUPPORTED |
| Mixed-DPI monitors | NOT RUN | n/a | n/a | n/a | n/a | n/a | NOT RUN | n/a |

Why UNSUPPORTED for Word, Telegram, Chromium and VS Code: they do not expose
their text through the Edit/RichEdit messages, and this candidate has no UI
Automation adapter yet. The planned adapter (UIA TextPattern for selection,
clipboard fallback for replacement under the safeguards of the specification)
is not implemented, so these editors fail closed: the shortcut shows "Not
supported in this app" and nothing is touched. Language switching itself works
there as before (owner-confirmed for the Phase 1 build).
