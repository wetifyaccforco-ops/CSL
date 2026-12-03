# CSL

## LangSwitch (working name)

A small native Windows 11 utility: a Dynamic Island-style indicator attached to the top-center
of the screen that shows the keyboard layout of the application you are typing in, switches it
with one click without taking keyboard focus, and corrects English/Persian text typed with the
wrong layout.


Screen captures of the real `LangSwitch.exe` on the GitHub Actions Windows desktop (100% scale,
default blue accent, dark theme, four layouts enabled):

| Idle, EN | Idle, FA | Open (deliberate hover) |
|---|---|---|
| ![idle EN](docs/images/app-idle-en.png) | ![idle FA](docs/images/app-idle-fa.png) | ![open](docs/images/app-expanded-fa.png) |

| Smart suggestion, one aggregated phrase | Correction feedback | Settings |
|---|---|---|
| ![suggestion](docs/images/app-suggestion-aggregated.png) | ![feedback](docs/images/app-result-corrected.png) | ![settings](docs/images/settings-page-appearance.png) |

- Pure C99, [CUI](https://github.com/yappologistic/CUI) for drawing and interaction, Win32 for
  everything else. No C++, .NET, runtimes, network access, hooks or injected code.
- One portable `LangSwitch.exe`, statically linked against the C runtime. No installer.
- Supported: Windows 11 x64 (Windows 10 1903+ x64 is expected to work but is not tested).

### Screenshots

Captured from the real executable on the CI runner (`tests/test_native.c`): the open island with
the settings button ([settings icon](docs/images/app-settings-icon.png)), 150% interface scale at
Top Left ([scale 150](docs/images/app-scale-150-top-left.png)), mixed-language suggestion
([mixed](docs/images/app-suggestion-mixed.png)), classic Notepad corrected
([Notepad](docs/images/app-notepad-corrected.png)), and every settings page:
[General](docs/images/settings-page-general.png), [Appearance](docs/images/settings-page-appearance.png),
[Behavior](docs/images/settings-page-behavior.png), [Correction](docs/images/settings-page-correction.png),
[Shortcuts](docs/images/settings-page-shortcuts.png), [Applications](docs/images/settings-page-applications.png),
[About](docs/images/settings-page-about.png).

Drawn by the same island and settings code through CUI's software renderer (`tests/test_ui.c`):
[light theme](docs/images/island-light-expanded.png), [high contrast](docs/images/island-high-contrast.png),
[green accent](docs/images/island-idle-green-accent.png), interface scale
[75%](docs/images/island-scale-75-expanded.png) / [100%](docs/images/island-scale-100.png) /
[150%](docs/images/island-scale-150-expanded.png), feedback [corrected](docs/images/island-feedback.png) and
[undone](docs/images/island-feedback-undo.png), a [long Persian suggestion](docs/images/island-suggestion-long.png),
and settings in light: [General](docs/images/settings-general-light.png),
[Appearance](docs/images/settings-appearance-light.png), [Shortcuts](docs/images/settings-shortcuts-light.png).

### Download

Every CI run on the `feature/langswitch` branch uploads the artifact **LangSwitch-Windows-x64**
(`LangSwitch.exe`, `README.md`, `LICENSE`, `THIRD_PARTY_NOTICES.md`, `LICENSE-Vazirmatn.txt`,
`LICENSE-Hugeicons.txt`, `SHA256SUMS.txt`) on the
run's page under *Actions*. GitHub delivers artifacts as a zip, so the download is the portable
package. The executable is **unsigned**: Windows SmartScreen may warn on first start
(*More info > Run anyway*). Check the hash against `SHA256SUMS.txt`.

### Use

- The idle island is a compact **semicircle** (38 x 19 DIP at 100%) hanging from the top edge of
  the screen, in the Windows accent, showing only the active language. It is **click-through**: clicks, middle-clicks and drags on browser tabs or title bars under it
  reach the application exactly as if the island were not there.
- **Rest the pointer** on it for about half a second (Delayed Hover) to open it; passing over it,
  pressing a mouse button or dragging across it never opens it. Once open it shows every layout
  and a settings button; it stops taking input the moment the pointer leaves and collapses after
  250 ms. Other activation methods (Instant Hover, Alt + Hover, Keyboard Shortcut Only) are in
  Settings > Behavior.
- **Left-click** a segment to switch the focused application to that layout. The highlight moves
  only after Windows reports the new layout.
- **Right-click** EN or FA to correct the selected text to English or Persian, then switch to that
  layout. **Ctrl+Alt+Space** does the same for the other language of the selection. After a
  correction the caret sits right after the corrected text with one space (if you were at the end
  of what you typed), so you can keep typing.
- **Ctrl+Alt+Backspace** undoes the last correction (within 2 minutes, if the corrected text is
  still exactly as written): text, space and caret.
- **Smart Suggestions** (Settings > Correction, off for a new installation): after a typing pause
  one suggestion appears in the island; nothing changes until you press Apply (or Ctrl+Alt+Enter;
  Ctrl+Alt+Escape dismisses). *Automatic* is locked (see Correction accuracy).
- **Island visibility** (Settings > General, and the tray menu): *Always visible* (default),
  *Suggestions only* (no indicator and no window during normal use; the island appears only for a
  correction suggestion or its result) or *Hidden* (no island; Smart Suggestions pause; manual
  correction, undo and settings keep working by shortcut). **Ctrl+Alt+H** or a click on the tray
  icon switches between Hidden and your visible mode; **Ctrl+Alt+I** opens the island for a
  moment in any mode, and the mode returns when it closes.
- **Language change feedback**: when Windows reports a real layout change the compact indicator
  briefly comes to full strength (about 800 ms; it never expands, takes focus or input, makes a
  sound or a toast). In Suggestions only it can optionally show the indicator for a moment
  (*Briefly show language changes when the indicator is hidden*, off by default).
- **Hide in fullscreen** (on by default): while a fullscreen video, game or presentation is in
  front, the island is hidden and smart observation pauses; it comes back when fullscreen ends.
  A maximized window is not fullscreen.
- **Settings**: the settings button on the open island, or **Ctrl+Alt+O**. All shortcuts can be
  changed in Settings > Shortcuts.
- The tray menu holds only the three Island visibility modes and *Exit*.

### Settings

Seven pages: **General** (Start with Windows, Island visibility, Reset), **Appearance** (live
preview drawn by the real island renderer, interface scale 75-150%, idle and active opacity,
System/Light/Dark theme, the Windows accent, Vazirmatn, Top Left/Center/Right position),
**Behavior** (activation method and delay, collapse delay, idle click-through, drag protection,
animations and their duration, correction feedback, language change feedback and its
Suggestions-only option, Hide in fullscreen, Quiet Mode), **Correction** (Off / Suggestions
Only / Automatic - Locked, suggestion delay, trailing space, supported languages, privacy),
**Shortcuts** (recorder per action with conflict checks and reset), **Applications** (the
application you came from and whether it is supported, exclusion list), **About** (version,
build, licenses, limitations). Changes apply at once and are saved automatically to
`%LOCALAPPDATA%\CSL\settings.ini` (versioned, written atomically, debounced; a malformed file
falls back to defaults). The first run takes over the previous version's smart mode and paused
applications; a locked Automatic becomes Suggestions Only. A version 1 file's `show_island`
becomes `island_visibility` (shown: Always visible, hidden: Hidden); the file is version 2 now
(`island_visibility`, `island_last_visible`, `language_feedback`, `language_feedback_hidden`,
`hide_in_fullscreen`). Reset returns to Always visible, feedback on, its hidden-indicator
option off, Hide in fullscreen on.

The settings window's native title bar follows its theme from the first frame: the dark title
bar attribute is applied to each new window right after it is created and before it is shown
(previously the applied state was shared by all windows, so a reopened window kept a light
title bar until the theme was changed).

### Correction (English and Persian only)

The engine (`src/correct.c`) maps characters by physical key using layout tables generated from
Windows itself (US, United Kingdom, Persian, Persian Standard), checks both readings against an
embedded lexicon (Lilak, SCOWL, FrequencyWords; see docs/linguistic-resources.md), protects URLs,
e-mail addresses, paths, numbers, identifiers, acronyms, technical terms and common Finglish, and
applies conservative Persian normalization (Persian yeh/kaf, ا/آ only when the lexicon
establishes it, ZWNJ after می/نمی for verb forms) to its own output only. Consecutive wrong-layout
words become one segment: one suggestion, one replacement, one undo step.

Where it works: standard Win32 **Edit and RichEdit** controls (including classic Notepad), through
the edit messages Windows marshals across processes: exact selection, one undoable replacement,
verification of the new text and of the text around it. Editors that do not expose those
(Chromium browsers, Telegram, VS Code, Word, terminals) are **not supported yet** and fail closed:
"Not supported in this app", nothing touched. Password and read-only fields are refused before any
text is read. See docs/compatibility-matrix.md.

### Build

No local setup is needed: GitHub Actions (`.github/workflows/build.yml`) builds, tests and
packages on `windows-2022`. To build locally you need Visual Studio 2022 (C workload), CMake 3.20+
and Git:

```bat
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

CMake fetches CUI at the pinned commit and refuses any other. For an offline build pass
`-DFETCHCONTENT_SOURCE_DIR_CUI=<checkout of that commit>`.

### CUI dependency

| | |
|---|---|
| Upstream | https://github.com/yappologistic/CUI (MIT) |
| Version | v1.5.0, commit `f9597a30d3bba4f7ef3e0f918e31c28bdcd4d2a3`, verified at configure time |
| Built with | `CUI_WITH_APP=OFF`, `CUI_DEFAULT_FONTS=OFF`, `CUI_STB_IMAGE=OFF` (core + software renderer only) |
| Local change | one line, `third_party/patches/cui-sw-clear-alpha.patch`, applied by `cmake/PatchCUI.cmake` |

The change: CUI's software renderer cleared the frame with an opaque background
(`alpha = 255` hard-coded). LangSwitch needs a transparent clear for per-pixel window
transparency, so the clear now keeps the theme background's alpha. With CUI's default opaque
backgrounds the output is identical. This is a candidate for an upstream pull request.

How it is used: one `cui_canvas` is the island; CUI reports hover, press and click, measures,
shapes and rasterizes the embedded Vazirmatn labels and Hugeicons, draws the rounded shapes, and
runs the springs (`cui_animate_spring`) for opening, the sliding accent pill and the correction
surface. The settings window uses CUI's components (navigation, switches, sliders, segmented
controls, radio buttons, the shortcut recorder, dialogs) with CUI's accent tokens set to the
Windows accent.
`cui_needs_redraw` decides when another frame is needed; otherwise nothing is drawn.

### How it works

**Island.** Idle: a 38 x 19 DIP semicircle (flat top at the work area's top edge, lower corner
radius 19 = its height, zero top offset), filled with the accent at 0.55 + 0.45 x idle opacity
(65% idle opacity: 84%), with the active language in Vazirmatn SemiBold 11 DIP centered
horizontally and on 0.46 of the height (cap height); a longer label (EN-US) widens the flat part
just enough to keep 2.5 DIP between the label and the curve. The native region is the same
semicircle. Open: 208 x 46
DIP for two layouts (padding 7, segments 77 x 32, gap 4, a 32 DIP settings button), 97% opacity,
wider for more layouts; all lengths times the interface scale. Lower corners fully round, top
corners square against the screen edge. Type: Vazirmatn (embedded; Regular body, Medium
controls, SemiBold labels, Bold headings); labels are centered on the font's cap height (OS/2
sCapHeight), so EN and FA sit on the optical center at every size. Icons: a 39-glyph subset of
Hugeicons Stroke Rounded, also mapped to the codepoints CUI's own components use. A CUI spring
drives the 180 ms opening and the accent pill; an explicit state machine (`ls_island_step`)
handles activation, delays, drag protection and the correction surfaces.

**Window (non-activating, click-through when idle).** CUI's `cui_app` window layer creates
normal, activating windows with an OpenGL or D3D swap chain, which cannot be a per-pixel layered
window. LangSwitch therefore hosts CUI's core in a narrow Win32 window of its own
(`src/window.c`): `WS_POPUP` with `WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE |
WS_EX_TOPMOST`, never activated. While the island is idle the window also has
`WS_EX_TRANSPARENT`: Windows does not hit test it at all, so input goes to the window underneath
natively and exactly once (nothing is intercepted, replayed or hooked). Opening is decided from
bounded polling of `GetCursorPos` and `GetAsyncKeyState` (30 ms near the island, 120 ms
elsewhere); only then does the window take input, inside its region. Input ownership never
changes while a mouse button is held.

**Rendering.** CUI's software renderer draws premultiplied BGRA into a DIB section and
`UpdateLayeredWindow(ULW_ALPHA)` composites it. Pixels outside the capsule have alpha 0, so the
corners are truly transparent, and a rounded window region (`SetWindowRgn`) of the capsule's shape
sends clicks there to the window underneath. The window is sized for the largest state; the island
animates inside it (width from the center, height from the top) and the window region is set to
the island's exact shape every frame, so the region, the drawn pixels and the hit test always
agree and no invisible rectangle takes the mouse.

**Keyboard layouts (`src/keyboard.c`).**
- Enumeration: `GetKeyboardLayoutList`, in Windows order. Every HKL stays its own segment.
  Labels: language code (`EN`, `FA`); language-region when one language has several regions
  (`EN-US`, `EN-GB`); numbered when language and region repeat (`EN1`, `EN2`). Tooltips carry the
  full name from the locale and the layout's registry display name (read only).
- Detection: `GetForegroundWindow` → `GetWindowThreadProcessId` → `GetGUIThreadInfo` (the thread
  that owns keyboard focus, which may differ from the top-level window's) → `GetKeyboardLayout`
  of that thread. UWP frames are followed to their `CoreWindow`.
- Switching: `WM_INPUTLANGCHANGEREQUEST` posted to the foreground window. The target's own
  `DefWindowProc` activates the layout on its thread, which is the same mechanism the shell's
  language indicator uses. A successful post is not treated as success: LangSwitch re-reads the
  thread's layout every 15 ms for up to 600 ms. If the window has a focused child, one more request
  goes to that child after 150 ms. If the layout never changes, nothing more is sent and the
  capsule keeps showing what Windows reports.
- Synchronization: `EVENT_SYSTEM_FOREGROUND` (out-of-context WinEvent, not a keyboard hook) for
  app switches, plus a 100 ms timer that reads one `GetKeyboardLayout` value, because Windows
  sends no cross-process notification when another application's layout changes. The layout list
  is re-read every second and whenever an unknown HKL appears.

**Accent and appearance (`src/appearance.c`).** `Windows.UI.ViewManagement.UISettings` is
activated through the WinRT ABI from C (`RoActivateInstance` from `combase.dll`, a hand-declared
`IUISettings3` vtable) and `GetColorValue` reads Accent, AccentLight2 and AccentDark1. Like
Windows 11 controls, the pill uses AccentLight2 on dark and AccentDark1 on light. The label is
black or white by WCAG contrast. Changes, including automatic accent from the wallpaper, arrive
as `WM_SETTINGCHANGE` ("ImmersiveColorSet") and `WM_DWMCOLORIZATIONCOLORCHANGED`; everything is
re-read then. Light/dark follows `SystemUsesLightTheme`; high contrast (`SPI_GETHIGHCONTRAST`)
switches to opaque system colors; "Animation effects" off (`SPI_GETCLIENTAREAANIMATION`) makes all
motion snap. If WinRT is unavailable, the DWM colorization color is used.

**Placement.** Per-monitor-v2 DPI aware (manifest). The island hangs from the top of the work
area of the foreground window's monitor (the primary when there is none), centered exactly or
24 DIP from the left or right edge, re-placed on foreground, display, work-area, DPI and resume
changes. The interface scale applies on top of the DPI scale.

**Settings window.** An ordinary window on the same thread and message loop as the island, with
its own CUI context and software renderer, created when it opens and destroyed when it closes;
the island stays non-activating. One instance; closing it never exits CSL.

**Tray and startup (`src/tray.c`).** `Shell_NotifyIcon` (v4), re-added on `TaskbarCreated` after
Explorer restarts, removed on exit; the menu has only the Island visibility modes and Exit. Start with Windows (Settings > General) writes a quoted path to
`HKCU\Software\Microsoft\Windows\CurrentVersion\Run\LangSwitch` and deletes it when unticked. A
named mutex (`Local\…`) keeps one instance; a second start asks the first to show and exits.

### Tests

`ctest` on the CI runner (Windows) runs:

| Suite | What it checks |
|---|---|
| `logic` | labels, compact semicircular idle geometry (label clearance at 75-150%, DPI rounding) and open geometry at every interface scale, Island visibility (v1 migration, toggle keeping the preferred mode, persistence), the presence policy per mode, fullscreen detection (borderless, exclusive, maximized with and without an auto-hidden taskbar, captioned, shell state only as confirmation, desktop/own/hidden windows, failures) and its enter/exit transitions, language-change feedback (once per verified change, suppression without replay), per-window title bar state, hit testing, DPI rounding 100-200%, top left/center/right placement incl. negative coordinates, the interaction state machine (every activation method, dwell never accumulating, presses and drags cancelling, ownership frozen mid-gesture, click-through off, suggestion and feedback), font metric parsing, the settings model (defaults, validation, locked Automatic, shortcut rules, INI round trip, malformed and unknown input, Quiet Mode), contrast, startup command |
| `ui` | the real island drawn by CUI's software renderer with the embedded Vazirmatn and Hugeicons, at 5 DPI levels and 3 interface scales: the compact semicircle (shape, no surrounding capsule, region radius), optical label centering, Suggestions only drawing nothing and taking no input, a suggestion and feedback while the indicator is hidden, temporary reveal, language-change emphasis (animated, reduced motion snaps, never expands), the click-through brief display, idle/open opacity, quick pass, deliberate dwell, press and drag protection, activation methods, collapse and re-entry, settings button, suggestion surface with right-aligned Persian, feedback, typography weights and shaping, every icon; the settings window's seven pages in light and dark at 5 DPI levels, live preview, navigation and switches by click |
| `correct` | layout tables, mapping in both directions and all four layouts, Unicode, lexicon, normalization, protected patterns, every example of the specification, manual and smart decisions |
| `native` | real processes, windows and input: Phase 1-3 behavior, typing continuation after correction in Edit and RichEdit, the real `LangSwitch.exe` with an application under the island (quick click, middle click, right click, double click and drag reach it exactly once; deliberate hover opens; CSL's own clicks; click-through restored), settings window opened from the island's button and Ctrl+Alt+O (one instance, focus, size, every page captured, closing keeps CSL running), Ctrl+Alt+H with persistence, first-run migration, malformed settings file, saved scale and position applied, memory and CPU; Suggestions only with no window at the top edge, Ctrl+Alt+I reveal and return, Hidden/Suggestions toggle, version 1 `show_island` migration, the settings title bar dark (or light) when first visible on first open and on reopen, a borderless fullscreen window hiding the island and its end restoring it, a maximized window not hiding it |
| `keymap_dump` | regenerates the layout tables from Windows (data tool) |
| `accuracy_dev`, `accuracy_test` | the independent accuracy evaluation (docs/accuracy-report.md) |

### Correction accuracy

On the held-out Tatoeba test split (14,794 valid and 14,769 wrong-layout examples, both
directions, four layout pairs): Suggestion Only proposed a change on **1** valid example
(0.0068%, 95% CI up to 0.038%) and correctly proposed the intended text for **94.5%** of
wrong-layout examples; 5.0% of proposals were not exactly the intended text. The high-confidence
subset reached 95.4% precision and 57.6% coverage, short of the 99.9% / 90% gate, so **Automatic
correction remains locked**. Details and method: docs/accuracy-report.md.

### Measurements

See the pull request for the measured values of the final CI run (size, memory, CPU, latency).

### Known limitations

- **TSF-only input profiles.** Enumeration and switching use HKLs. Keyboard layouts and classic
  IMEs (e.g. Japanese, Chinese, Korean) appear and switch, but TSF text services that have no HKL
  of their own, and IME conversion modes, are not shown separately.
- **Elevated applications.** Windows (UIPI) does not let a normal process post messages to an
  administrator window, so LangSwitch cannot switch an elevated app's layout. The request fails or
  is ignored, the capsule keeps showing the real layout, and nothing is retried. Running LangSwitch
  elevated is not supported.
- **Applications that ignore `WM_INPUTLANGCHANGEREQUEST`** (some games and custom frameworks) are
  not switched; the capsule stays truthful.
- **Detection latency** is bounded by the 100 ms poll (Windows offers no cross-process layout
  change event without a hook).
- **No background blur.** Acrylic/Mica blur behind a per-pixel layered window needs undocumented
  APIs (`SetWindowCompositionAttribute`), so the capsule is a real translucent surface without
  blur.
- **Secure desktops** (UAC, lock screen) and exclusive fullscreen apps are not drawn over, by
  design.
- The overlay follows the foreground window's monitor; it does not follow the mouse.
- **Correction editors.** Only Win32 Edit/RichEdit controls; no UI Automation adapter yet
  (Chromium, Telegram, VS Code, Word unsupported, fail closed). Win11 Notepad's RichEditD2DPT is
  allow-listed but untested.
- **Smart observation** relies on the control's out-of-context WinEvents (value and caret
  changes); controls that do not send them get no suggestions.
- **Automatic correction** is locked: it did not pass its accuracy gate.
- **Executable size** is about 2.9 MB: the 1.85 MB lexicon and the four Vazirmatn weights
  (0.49 MB) are embedded (resources, mapped on demand). The package target is under 5 MB.
- **Settings while recording a shortcut**: CSL's global shortcuts pause until the recorder
  finishes, so the combination reaches the recorder.

### Manual verification

See [docs/manual-test-checklist.md](docs/manual-test-checklist.md). Interactive scenarios with
real apps (Notepad, VS Code, Terminal, Edge, Telegram), multi-monitor, sleep/resume and Explorer
restart need a real Windows 11 desktop and are **NOT RUN** until someone checks them.

### Privacy

Offline: no network, telemetry, cloud or AI services. Since the correction features, LangSwitch can
read text, within these limits:

- **Manual correction** (only when you ask): the selected text of the focused control and the
  lines it sits on, once.
- **Smart correction** (only when you turn it on): after a typing pause, at most 256 characters
  before the caret on the caret's line, in eligible controls only. Off means no observation hooks
  are installed at all.
- Never: password fields, read-only or unknown controls, keystroke recording (no keyboard hooks),
  the clipboard, screen capture or OCR, other processes' memory.
- Text is kept only in memory: the current transaction, and the last correction for undo (120 s,
  cleared on session lock). Nothing is written to disk or logs. Preferences
  (`%LOCALAPPDATA%\CSL\settings.ini`) store only choices, shortcuts and excluded executable
  names, never text, clipboard contents or history.
- The pointer position is read only to decide whether to open the island; it is not stored.

### License

MIT, see [LICENSE](LICENSE). Third-party code: [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
