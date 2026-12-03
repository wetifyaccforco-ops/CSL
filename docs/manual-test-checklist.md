# Manual verification checklist (Windows 11)

Status values: **PASS**, **FAIL**, **NOT RUN**, **UNSUPPORTED**. A row is marked PASS only
after a person ran it on a real Windows 11 desktop and saw the expected result. Rows that the
automated native tests cover on the CI runner say so in the notes; they are still NOT RUN
here until checked by hand on a real machine.

Setup: Windows 11 x64, English (US) and Persian keyboards installed (Settings > Time &
language > Language & region), LangSwitch.exe started from any folder.

| # | Scenario | Steps | Expected | Status |
|---|---|---|---|---|
| 1 | Notepad | Type in Notepad, click FA, keep typing | Persian letters appear without clicking Notepad; FA highlighted | NOT RUN |
| 2 | Visual Studio Code | Same in an editor tab | Same as 1 | NOT RUN |
| 3 | Windows Terminal | Same at a prompt | Same as 1 | NOT RUN |
| 4 | Microsoft Edge or Chrome | Same in the address bar and in a page text box | Same as 1 | NOT RUN |
| 5 | Telegram Desktop | Same in a chat box | Same as 1 | NOT RUN |
| 6 | Alt+Shift / Win+Space / taskbar indicator | Change language outside LangSwitch | Capsule follows within ~200 ms | NOT RUN |
| 7 | Switching apps | Alt+Tab between two apps on different layouts (with "different input method for each app window" on) | Capsule shows each app's own layout | NOT RUN |
| 8 | Accent color | Settings > Personalization > Colors: pick another accent; then "Automatic" with a new wallpaper | Active segment recolors without restart | NOT RUN |
| 9 | Light / dark | Switch Windows mode | Capsule surface and text follow | NOT RUN |
| 10 | High contrast | Turn on a contrast theme | Opaque capsule in contrast colors | NOT RUN |
| 11 | Animation effects off | Settings > Accessibility > Visual effects | Hover and switch changes snap | NOT RUN |
| 12 | Three or more languages | Add German, then remove it | Capsule widens/narrows and stays centered | NOT RUN |
| 13 | Two layouts of one language | Add US-Dvorak | Two distinct labels (EN1, EN2) with tooltips naming each | NOT RUN |
| 14 | Multi-monitor, mixed DPI | Move the focused app between a 100% and a 150% monitor | Capsule moves to that monitor's top-center at the right size | NOT RUN |
| 15 | Monitor left of/above primary | Arrange a monitor at negative coordinates | Correct top-center position | NOT RUN |
| 16 | Resolution change, plug/unplug | Change resolution; disconnect a monitor | Capsule re-centers on a valid monitor | NOT RUN |
| 17 | Sleep and resume | Sleep, wake, sign in | Capsule visible, correct layout | NOT RUN |
| 18 | Explorer restart | Task Manager > restart Windows Explorer | Tray icon comes back | NOT RUN |
| 19 | Tray menu | Always visible / Suggestions only / Hidden, Exit; left-click the icon | Modes apply at once (current one checked); left-click toggles Hidden and the previous visible mode; icon removed on exit | NOT RUN |
| 20 | Second instance | Start the exe again | No second capsule; the first one shows | NOT RUN |
| 21 | Elevated app | Run Notepad as administrator, click FA | Switch is refused by Windows (UIPI); capsule keeps the real layout, no false highlight | NOT RUN |
| 22 | Focus | Click segments repeatedly while typing | Focus never leaves the app | NOT RUN |
| 23 | Fullscreen game / UAC / lock screen | Open each | No attempt to draw over secure desktops | NOT RUN |

## Dynamic Island and correction (Phases 01-03)

| # | Scenario | Steps | Expected | Status |
|---|---|---|---|---|
| 24 | Collapsed island | Pointer away from the top | Only the active language, attached to the top edge, readable on bright and dark wallpapers | NOT RUN |
| 25 | Expand / collapse | Hover, leave, re-enter quickly | Smooth expansion; collapses ~200 ms after leaving; re-entry reverses without a jump | NOT RUN |
| 26 | No input-blocking area | Click just left/right/below the collapsed island | Clicks reach the window underneath | NOT RUN |
| 27 | Right-click correction (Notepad, Win11) | Type `sghl lk` on English, select, right-click FA | Text becomes سلام من, layout FA, focus stays | NOT RUN |
| 28 | Ctrl+Alt+Space | Select wrong-layout text, press the shortcut | Corrected to the other language; layout switched | NOT RUN |
| 29 | Ctrl+Alt+Backspace | Right after 28 | Original text and layout back | NOT RUN |
| 30 | Smart suggestion | Settings > Correction > Suggestions Only; in Notepad type `sghl lk nhvl thvsd ld k,dsl ` | One suggestion in the island; text untouched until Apply; one undo step | NOT RUN |
| 31 | Dismiss | Dismiss a suggestion, keep typing | The same text is not suggested again | NOT RUN |
| 32 | Unsupported editors | Shortcut in Edge, Telegram, VS Code, Word | "Not supported in this app"; nothing changes | NOT RUN |
| 33 | Password field | Shortcut in a password box | Refused; nothing read | NOT RUN |
| 34 | Exclude an app | Settings > Applications > Exclude (with Notepad in front before opening settings) | No suggestions in Notepad; others unaffected | NOT RUN |
| 35 | Shortcut conflict | Another app owns Ctrl+Alt+Space | Settings > Shortcuts shows the shortcut is in use; right-click still works | NOT RUN |
| 36 | Typing after EN->FA | Notepad: type `hello sghl`, select `sghl`, Ctrl+Alt+Space, keep typing Persian `lk` | `hello سلام من`: one space, nothing overwritten, caret at the end | NOT RUN |
| 37 | Typing after FA->EN | Type Persian-layout `hello` as `اثممخ`, correct, keep typing ` world` in English | `hello world`; no merged words | NOT RUN |
| 38 | Persian RTL caret | In Win11 Notepad, Persian sentence, correct a word in the middle | Caret right after the corrected word; next letters go there | NOT RUN |
| 39 | Undo with separator | Ctrl+Alt+Backspace right after 36 | Original text, no extra space, caret back | NOT RUN |
| 40 | Idle island | Look at the top of the screen | Compact accent semicircle, 38x19 DIP at 100%, flat top on the screen edge, active language only | NOT RUN |
| 41 | Browser tabs under the island | Maximize Edge or Chrome; click, middle-click (close) and drag a tab that lies under the idle island | Each action reaches the browser exactly once; the island does not open | NOT RUN |
| 42 | Title bar under the island | Drag a maximized window's title bar starting under the island | The window drags; the island stays idle | NOT RUN |
| 43 | Quick pass | Move the pointer across the island without stopping | The island does not open | NOT RUN |
| 44 | Deliberate hover | Rest the pointer on the island about half a second | It opens (208x46 for two layouts) with the settings button; layouts switch on click | NOT RUN |
| 45 | Leave | Move away from the open island | Clicks pass through at once; it collapses after about 250 ms | NOT RUN |
| 46 | Activation methods | Settings > Behavior: try Instant, Alt + Hover, Keyboard Shortcut Only (Ctrl+Alt+I) | Each behaves as described on the page | NOT RUN |
| 47 | Label centering | Compare EN and FA in idle and open islands at 100%, 150%, 200% | Labels optically centered in their pills | NOT RUN |
| 48 | Settings window | Click the settings button on the open island; press Ctrl+Alt+O | One window opens, comes forward again on repeat, closing it keeps CSL running | NOT RUN |
| 49 | Appearance live | Change scale, opacities, theme and position | Preview and the real island update at once; position Top Left/Center/Right correct on each monitor | NOT RUN |
| 50 | Shortcut editor | Record a new manual correction shortcut; try Ctrl+C and an in-use combination | Valid one works at once; invalid or in-use ones are refused with a message and the old one keeps working | NOT RUN |
| 51 | Persistence | Change settings, exit from the tray, start again | Everything restored; `%LOCALAPPDATA%\CSL\settings.ini` holds no text | NOT RUN |
| 52 | Reset | Settings > General > Reset, confirm | Defaults back, Start with Windows off, keyboards and Windows settings untouched | NOT RUN |
| 53 | Quiet Mode | Pause for 15 minutes | No suggestions; switching and manual correction work; resumes by itself | NOT RUN |
| 54 | Hidden island | Ctrl+Alt+H | Island hidden, suggestions paused; Ctrl+Alt+O still opens settings; Ctrl+Alt+H brings back the previous visible mode | NOT RUN |
| 55 | Tray | Right-click the tray icon | Only the three Island visibility modes and Exit | NOT RUN |
| 56 | DPI and monitors | 100-200% scaling, two monitors, negative coordinates, plug/unplug | Island and settings window crisp and placed inside the work area | NOT RUN |

## Phase 05 Final Polish

Automated coverage: `logic` and `ui` (every platform) and `native` (the real executable on the
CI runner, see README > Tests). The rows below still need a person on a real Windows 11 desktop.

| # | Scenario | Steps | Expected | Status |
|---|---|---|---|---|
| 57 | Compact idle EN / FA | Look at the idle indicator on EN, then FA, on bright and dark wallpapers, at 100%, 150%, 200% display scale and 75% / 150% interface scale | A small accent semicircle (38x19 DIP at 100%) at the very top edge, label centered and readable, about half the old area or less; EN-US widens without clipping | NOT RUN |
| 58 | Idle opacity | Settings > Appearance: Idle opacity 35% and 100% | The semicircle gets lighter / solid; the label stays solid; the preview matches the real indicator | NOT RUN |
| 59 | Click-through and activation | Click, drag and middle-click a browser tab under the semicircle; rest the pointer on it | Input reaches the tab exactly once; a deliberate rest opens the unchanged expanded island | NOT RUN |
| 60 | Suggestions only | Settings > General > Suggestions only; work normally; click where the indicator was | No indicator, nothing at the top edge takes the click | NOT RUN |
| 61 | Suggestion while hidden | Suggestions only, Smart correction Suggestions Only; type wrong-layout text in Notepad | The suggestion surface appears with Apply / Dismiss and Ctrl+Alt+Enter / Ctrl+Alt+Escape; after it (and its result) the top edge is empty again | NOT RUN |
| 62 | Temporary reveal | Suggestions only or Hidden; press Ctrl+Alt+I, switch a language, leave | The island opens; after it closes the configured mode returns (Settings > General unchanged) | NOT RUN |
| 63 | Visibility toggle | Suggestions only; Ctrl+Alt+H twice; exit and restart | Hidden, then Suggestions only again (not Always visible); the choice persists | NOT RUN |
| 64 | Migration | Start this build with a settings.ini from the previous build with the island hidden | Island visibility is Hidden; with the island shown before, Always visible | NOT RUN |
| 65 | Dark title bar | Theme Dark; exit CSL; start it; open Settings; close and reopen it; repeat with Light and System | The native title bar is dark (light) from the first frame on every open, with no light flash; changing the theme live still updates it; high contrast keeps the system colors | NOT RUN |
| 66 | Language change feedback | Always visible; switch layouts with Win+Space and Alt+Shift | Each real change briefly brightens the indicator (~0.8 s); no expansion, focus change, sound or toast; nothing when the same layout is re-selected | NOT RUN |
| 67 | Feedback with corrections | Ctrl+Alt+Space and Ctrl+Alt+Backspace in Notepad | The correction result shows; no extra language feedback, no loop | NOT RUN |
| 68 | Brief display in Suggestions only | Suggestions only; turn on "Briefly show language changes when the indicator is hidden"; switch layouts; try to hover it | The indicator shows for about 0.8 s and hides; the pointer cannot open it and clicks pass through; with the option off nothing shows | NOT RUN |
| 69 | Reduced motion | Windows animation effects off; switch layouts | The emphasis appears and disappears without animating | NOT RUN |
| 70 | Fullscreen video | YouTube fullscreen (F in Edge or Chrome), a fullscreen media player, a PowerPoint slide show, a borderless or exclusive fullscreen game | The island disappears while fullscreen; no language feedback or suggestion over it; it comes back when fullscreen ends, with no replayed notifications | NOT RUN |
| 71 | Maximized is not fullscreen | Maximize Edge, Notepad and VS Code (also with an auto-hidden taskbar) | The island stays visible | NOT RUN |
| 72 | Hide in fullscreen off | Turn it off in Settings > Behavior; repeat 70 | The island stays as configured; Island visibility is never changed by fullscreen | NOT RUN |

## Phase 06 Editor compatibility (owner-side acceptance)

Automated coverage: `browser` (Chrome, Edge), `firefox`, `electron` and `desktop` (Qt 6,
Windows Forms, WPF) on the CI runner, with local fixtures only; see
`docs/compatibility-matrix.md`. Rows 32 above ("Unsupported editors") is superseded by these rows
for the editors listed here. Use the test phrases `hello sghl lk world` (select `sghl lk`), the
Persian-layout `اثممخ صخقمی` (select it) and, for Smart Suggestions, type
`sghl lk nhvl thvsd ld k,dsl ` on the English layout.

| # | Scenario | Steps | Expected | Status |
|---|---|---|---|---|
| 73 | Chrome / Edge composer | Signed in to your own chat site (e.g. ChatGPT) in Chrome and Edge: manual correction EN->FA and FA->EN in the message box, then keep typing, then Ctrl+Alt+Backspace | Only the selected words change; caret after them; typing continues; Undo restores them and the layout; Enter is never pressed (no message sent) | NOT RUN |
| 74 | Smart Suggestions in a composer | Same box: type the Smart phrase | One aggregated suggestion `سلام من دارم فارسی می‌نویسم`; Apply replaces exactly the phrase (ZWNJ kept); typing continues in Persian | NOT RUN |
| 75 | Multi-paragraph selection | In a composer, Shift+Enter between two wrong-layout lines, select both, Ctrl+Alt+Space | Both lines corrected, line break kept, nothing sent | NOT RUN |
| 76 | Telegram Desktop | Signed in, any chat (e.g. Saved Messages): rows 73-75 in the message field, then an Enter-free check that nothing was sent until you press Enter yourself | Same as 73-75. Telegram is built on Qt 6: the automated Qt composer fixture passes every capability, but the real application has not been tested | NOT RUN |
| 77 | Firefox | Rows 73-74 in Firefox | Same as 73-74 | NOT RUN |
| 78 | VS Code | Chat input: rows 73-74. Code editor: Ctrl+Alt+Space on a selection | Chat input as 73-74; code editor: manual correction only, no suggestions while typing | NOT RUN |
| 79 | Word / Outlook | Rows 73-74 in a document / a new mail | Record the result per capability (no automated evidence exists) | NOT RUN |
| 80 | Secure fields | Your bank's or e-mail's password and one-time-code fields, in each browser | Nothing read, nothing changed, no suggestion | NOT RUN |
