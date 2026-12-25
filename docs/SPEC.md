# Omago: specification

Status: plan, written 2026-12-21 at the restart. `docs/ROADMAP.md` puts this into order; the research it rests on is in `docs/research/`.

## 1. What Omago is

Omago is the launcher and command palette for Omarchy: one key (`ALT + SPACE`) opens a single search over apps, every Omarchy action, a calculator, the clipboard, windows, files, snippets, quicklinks and your own scripts, and every result has a list of things to do with it. It learns what you use, follows the Omarchy theme and language live, and is driven entirely from the keyboard.

It is a **native port of omacast**. omacast rebuilds Raycast's behaviour as a QML plugin inside omarchy-shell; Omago rebuilds omacast as a standalone C++17/Qt 6 Quick app with a resident daemon, so it can be tested offscreen, packaged like Omarchy's own apps, and buffer keys, index files and run background work that a shell plugin can't.

**What changes from the Tuna-style Omago** (branch `tuna`): the three panes of Subject, Verb and Target and the Fuzzy, Text and Combo modes are gone. Omago now works like Raycast: one ranked list, an action panel on Ctrl+K, argument pills for commands that take input, and views (clipboard, emoji, themes…) that are pushed and popped. What proved itself in the Tuna version stays: the daemon and its command line, `omago pick`, the calculator's currencies, time zones and colours, the colour picker, text transforms, window moves across monitors and workspaces, and Smart Links (as quicklinks).

## 2. Principles

1. **Keyboard first, instant.** The hotkey shows a ready window in one frame. Every action has a key, and `?` / F1 lists them.
2. **Native to Omarchy.** Follows `colors.toml`, the Omarchy language, Hyprland's rounding and the shell's text size, live. Reads Omarchy's menu, themes and emoji keywords in place, and never edits Omarchy's files.
3. **Private by design.** No user text in argv, private files (`0700` / `0600`), no telemetry, the network only for what the user asked for, password managers' copies never recorded.
4. **Plain files.** What the user writes (config, aliases, favourites, quicklinks, snippets, scripts) is plain files under `~/.config/omago`, so dotfiles can version it. What Omago learns or records lives under `~/.local/share/omago` and never in `~/.config`.
5. **Ported behaviour is pinned by tests.** omacast's golden tables (ranker, window geometry, calculator, clipboard categories, Omarchy menu fixtures) become Qt Test data before the code is ported.
6. **Say what's wrong.** A missing tool (`wtype`, `hyprpicker`, `pdftoppm`…) or a failed action is reported in a toast with Copy Error Message, never worked around silently.
7. **Clean room.** Nothing from Raycast's binaries or servers. Copyleft launchers are ideas only.

## 3. Architecture

### 3.1 Processes

```
omago daemon (one per session, started by Hyprland's autostart)
 ├─ IPC server on $XDG_RUNTIME_DIR/omago.sock (lock file beside it)
 ├─ launcher window: a wlr-layer-shell surface (LayerShellQt), namespace "omago"
 ├─ core: ranker, matcher, frecency, calculator, window geometry, clipboard model,
 │        placeholder engine, Omarchy menu parser, script header parser (pure C++, no QML)
 ├─ sources: apps, Omarchy menu, built-ins, scripts, clipboard, emoji, themes, windows,
 │           quicklinks, snippets, files, bookmarks … (each one a provider of candidates)
 ├─ platform: processes, Hyprland socket and event socket, clipboard watch and write,
 │            paste into the previous window, notifications/OSD (an interface with a fake for tests)
 └─ stores: versioned JSON, QSaveFile, 0600, debounced writes

omago <command> (client): sends the command over the socket and exits; it never creates a
QGuiApplication, so a key binding costs a few milliseconds. It starts the daemon if none answers.
```

The Tuna version's `ipc`, `platform` and client code is the starting point (see `CLAUDE.md`).

**Two binaries.** Loading Qt's GUI and Quick libraries costs a process 12–13 ms before `main()` runs, QtCore alone 2.7 ms, and no Qt 0.9 ms (measured on the development machine in Phase 0). So the client is its own binary, `bin/omago`, linked against QtCore only, and the daemon is `lib/omago/omago-daemon`. `omago daemon` (what autostart runs) replaces itself with the daemon through `execv`, so the process Hyprland started is the daemon. `omago show` or `toggle` with no daemon starts it through `uwsm-app` when that exists, then waits for it to answer.

### 3.2 The window

- **Kept mapped.** The surface is mapped once, hidden, when the daemon starts, and stays mapped; hidden means transparent content, an empty input region (`Qt::WindowTransparentForInput`) and no keyboard interactivity, and a show flips all three in one commit. omacast measured 130 ms to first frame when it mapped a new surface on every show and 5–7 ms plus one frame when it kept it. Remap only to move to another monitor: while hidden, the surface follows the monitor Hyprland has focused (after 150 ms, so focus passing over a monitor doesn't move it), so a show on another monitor is as quick as one on the same.
- **Measured (Phase 0, `bin/measure-open`, 20 shows each, Hyprland 0.57, LayerShellQt 6.8):** kept mapped, from the client's `main()` to the first frame handed to the compositor 0.7 ms (median; 1.2 ms max), 3.8 ms counted from before the client process is spawned; the keyboard arrives 1.4 ms after the request. Remapped on every show the numbers are within 0.1 ms of those, because a new layer surface's configure round trip is short; the difference is what the compositor does with a newly mapped layer: Omarchy animates it in (`layersIn` fade and `fadeLayersIn`, 140–320 ms), while a kept-mapped surface's change of content shows on the next refresh. The first show after the daemon starts takes 13 ms kept mapped and 27 ms remapped. Kept mapped is the way; `OMAGO_SURFACE=remap` keeps the other for measuring.
- **First frame at the right scale.** Keep the content hidden until the surface has its final size and device pixel ratio (omacast lesson 13).
- **Card:** 750 × 475 logical pixels scaled by `uiZoom` (0.8–1.5), header 66, footer 42, centred horizontally at a quarter of the height; list and detail split 40/60 in views that have a detail pane. Corners from `theme.radius`. Under Omarchy's Glassy Windows the card's alpha is capped at 0.65 and the user's Hyprland `layer_rule` for namespace `omago` blurs behind it.
- **Keys typed right after the hotkey belong to Omago.** The daemon takes keyboard focus as it shows and keeps what arrives before the first frame (omacast couldn't; lesson 10).
- **Super+J/K:** Hyprland handles Super binds first, so while Omago is shown and Super is held it enters a Hyprland submap named `omago`, and resets it when Super comes up, the keyboard goes or the window hides (lesson 18). Entering it for the whole show would leave every other binding dead, the Print key included. The submap itself comes from the user's config (`omago setup hyprland` offers it).
- A click outside the card dismisses unless `keep_visible_on_focus_loss` is set. That includes a click on another monitor, which Omago learns through Hyprland's focus grab; the window clicked there then gets the keyboard.
- Text input goes through an input that accepts input-method commits (fcitx5, Superwhisper; lesson 21). Dynamic text is `PlainText` (lesson 27).

### 3.3 Talking to Hyprland

Through its sockets, not by spawning `hyprctl`: requests on `$XDG_RUNTIME_DIR/hypr/$HYPRLAND_INSTANCE_SIGNATURE/.socket.sock` (`j/clients`, `j/activewindow`, `j/monitors`, dispatches in the Lua form first, the classic form as a fallback), and events on `.socket2.sock` (`activewindow`, `openwindow`, `closewindow`, `configreloaded`, `monitoradded`…). The event stream tells Omago which window was in front before it showed, which app a copy came from, and when its own layer has released the keyboard so another window can take focus (lesson 7).

### 3.4 Identifiers

Every candidate has a stable id. Ids follow omacast's schemes where omacast has them, so its stores import without a mapping:

| Id | Candidate |
|---|---|
| `app:<desktopId>` | an application; `app:<desktopId>#<action>` for one of its desktop actions |
| `omarchy:<menuId>` | an Omarchy menu item |
| `builtin:<name>` | an Omago command, e.g. `builtin:clipboard-history`, `builtin:window-management.leftHalf` |
| `script:<path>` | a script command |
| `clipboard:<id>`, `emoji:<symbol>`, `theme:<slug>` | entries in those views |
| `calculator:result`, `calculator-history:<id>` | calculator rows |
| `fallback:<name>` | a web-search fallback |
| `quicklink:<name>`, `snippet:<name>`, `file:<path>`, `bookmark:<browser>:<id>`, `window:<address>` | the new sources |

### 3.5 Files

| Path | Holds | Written by |
|---|---|---|
| `~/.config/omago/config.toml` | settings that differ from the defaults; read again on save; a mistake is shown with its line | the user (Omago only creates it, with every setting as a commented example) |
| `~/.config/omago/commands.json` | aliases, favourites and their order, disabled commands, later hotkeys | Omago (from the UI); readable and versionable |
| `~/.config/omago/scripts/` | script commands | the user |
| `~/.config/omago/snippets/` | one Markdown file per snippet with a small header (name, keyword) | both |
| `~/.config/omago/quicklinks.*` | quicklinks; the format is settled in Phase 6, hand-editable and written by Omago without losing anything | both |
| `~/.local/share/omago/db/*.json` | `frecency.json` (scores, learned terms, search history), `calculator.json`, `clipboard.json`, `emoji.json`; versioned, atomic, `0600`, read-only when unreadable or from a newer build | Omago |
| `~/.local/share/omago/clipboard/` | image blobs and long text | Omago |
| `~/.cache/omago/` | exchange rates, thumbnails, the file index | Omago |
| `$XDG_RUNTIME_DIR/omago.sock`, `omago.lock` | IPC | the daemon |
| `$XDG_RUNTIME_DIR/omago-demo.sock`, `omago-demo.lock` | IPC of the `--demo` daemon, so a demo never reaches the real one | the demo daemon |

The Tuna version left `~/.config/omago/config.toml` (keys `[settings]`, `[sources]`, `[aliases]`, `[[links]]`), `~/.local/state/omago/learning.json` and `~/.cache/omago/rates.xml`. The new config reader carries over `[aliases]` and the links, reports other unknown keys once, and ignores the learning file.

## 4. Interaction model

Ported from omacast; `docs/research/omacast.md` §1.2–1.5 has every detail.

- **Root, empty:** Favorites, Suggestions (frecency above 1, top 6), Commands, Applications. Rows marked "only while searching" (window commands, deep Omarchy items) stay hidden unless they are favourites.
- **Root, typing:** a Calculator card when the query is maths, then ranked Results, then `Use "<query>" with…` fallbacks. Ctrl+P filters to All, Applications or Commands. ↑ on the first row of an empty root walks the last 20 queries.
- **Ranking:** omacast's port of Raycast's root-search ranker (fuzzy DP, sensitivity low/medium/high, alias and whole-word boosts, four buckets with tie-break chains) with Flea's typed matcher (exact, prefix, word, aligned, name, typo tiers) and frecency with a 10-day half-life and learned search terms: type `ff`, pick Firefox, and `ff` keeps meaning Firefox.
- **Actions:** ↵, Ctrl+↵ and Ctrl+Shift+↵ run a row's first three actions; Ctrl+K opens all of them, filterable, with their keys. Ctrl+Shift+K shows an About panel (id, type, location, alias, frecency…). Ctrl+1…9 open the nth row.
- **Arguments:** a command that takes input shows argument pills; Tab moves into them. Dropdown pills cycle with ← →.
- **Outcomes:** an action closes the window (optionally with a HUD through Omarchy's OSD), pushes a view, shows a toast (2.5 s, or 6 s when it has actions such as Undo or Copy Error Message, reached with Ctrl+T), or asks for confirmation first (shutdown, restart, log out, Delete All, scripts that ask for it).
- **Views:** clipboard history, emoji grid, theme switcher, calculator history, an Omarchy submenu, the alias editor, later snippets, files and windows. Esc backs out one step at a time (alert, panel, dropdown, pill, query, view, window); Shift+Esc pops to root; the query survives a hide until the pop-to-root timeout (90 s).
- **Navigation:** arrows everywhere, plus emacs (Ctrl+N/P) or vim (Ctrl+J/K) bindings; Super+J/K through the submap; Ctrl+↑/↓ jump sections; PageUp/PageDown move 8 rows; Ctrl+= / Ctrl+- / Ctrl+0 zoom.
- **Personalising:** Set Alias, Add to Favorites (Ctrl+Shift+F, reorder with Ctrl+Alt+↑/↓), Disable Command (Alt+Shift+D, with Undo), Reset Ranking.

### 4.1 Command line

The contract `ALT + SPACE` and autostart rely on is kept from the Tuna version: `omago [toggle]`, `show`, `hide`, `daemon`, `quit`. Added or changed:

```text
omago toggle|show [<view>]        open on a view: clipboard, emoji, themes, windows, files, snippets…
omago run <id> [--arg <value>]…   run a command without showing the window (window commands, scripts…)
omago call <method> [<json>]      call a backend method, as omacast's CLI does
omago pick [--files] [--prompt <text>] [--multi]
                                  choose from the lines on stdin and print the choice (dmenu mode)
omago selection                   open with what is selected in the window behind (Universal Actions)
omago import omacast|raycast <file>
omago doctor                      check that everything Omago needs is installed and wired up
omago setup hyprland              offer a file of Omago's own for the hotkey, the submap and the daemon at login
omago --demo                      a made-up desktop, for looks and screenshots
```

Global shortcuts are plain Hyprland bindings that run the client, for example `o.bind("CTRL + ALT + LEFT", "Left Half", "omago run builtin:window-management.leftHalf")`.

## 5. Feature catalog

**From:** OC = omacast, built · OC-spec = in omacast's spec, not built · T = the Tuna-style Omago · R Raycast · A Alfred · V Vicinae · TC tinycast · W Walker · Al Albert · PT PowerToys · S Spotlight. Codes like A1 or E2 refer to `docs/research/launchers.md` §3.
**Priority:** **port** = omacast parity · **keep** = from the Tuna version · **must** · **should** · **later**. **Phase** refers to `docs/ROADMAP.md`.

### 5.1 Launcher core

| Feature | From | Priority | Phase |
|---|---|---|---|
| Daemon, IPC, client CLI, instant show with the surface kept mapped | T, OC | port | 0 |
| `--demo` desktop for looks and screenshots | T | keep | 0 |
| Ranker, Flea matcher, frecency, learned search terms, search history | OC | port | 1 |
| Sections, root filter, Ctrl+1…9, action panel, About panel, toasts, HUD, confirmations | OC | port | 1 |
| Aliases, favourites, disabling with Undo, Reset Ranking | OC | port | 1 |
| Emacs or vim navigation, zoom, compact mode, Esc behaviour, pop-to-root timeout | OC | port | 1 |
| Keyboard shortcut overlay (`?` / F1) | Omarchy apps | must | 1 |
| Key buffering between the hotkey and the first frame | OC-spec | must | 0 |

### 5.2 Apps and the Omarchy menu

| Feature | From | Priority | Phase |
|---|---|---|---|
| Apps from desktop entries, minus the ones Omarchy hides; launched through Omarchy's launcher, TUIs through `omarchy-launch-tui` | OC, T | port | 1 |
| ↵ focuses the app's open window (desktop id, `StartupWMClass`, web-app URL), from `special:minimized` too; Shift+↵ opens a new one | OC | port | 1 |
| Desktop actions (`Actions=`) as rows, e.g. "New Incognito Window" | V, C1 | must | 1 |
| Every Omarchy menu item with breadcrumbs, guards, live ✓, providers (kernels, fonts, power profiles), submenus in place, Open in Omarchy Menu | OC | port | 1 |
| Copy Desktop ID, Copy Command, Show in File Manager | OC, OC-spec | port | 1 |
| Uninstall an app (owning package, confirmed, run in a terminal) | TC, W, C2 | should | 8 |

### 5.3 Calculator

| Feature | From | Priority | Phase |
|---|---|---|---|
| Arithmetic and functions, percentages, ~250 units incl. mixed units, dates and holidays, time zones and `time in <place>`, number bases, unix time, work time | OC | port | 2 |
| Currencies from the European Central Bank, fetched only when a conversion is typed, cached 12 h, can be turned off | T (ECB directly; omacast goes through frankfurter.dev) | keep | 2 |
| Colours: `#rgb`, `rgb()`, `hsl()` and conversions, with a swatch | T | keep | 2 |
| Copy Answer, Paste Answer, Copy Question and Answer; Calculator History view (90 days) | OC | port | 2 |
| Continue calculating with the answer as the new query | T | keep | 2 |

### 5.4 Windows and themes

| Feature | From | Priority | Phase |
|---|---|---|---|
| 52 window commands (halves cycling ½ → ⅔ → ⅓, thirds, fourths, quarters, sixths, moves, Center, Almost Maximize, Reasonable Size, Restore) with outer and inner gaps | OC | port | 3 |
| Runnable from a key binding without showing the window | OC | port | 3 |
| Next and previous monitor, move to a workspace of the current monitor | T | keep | 3 |
| Switch Windows: every window on any workspace; switch to, close, move to a workspace, apply a layout | T, OC-spec | keep | 3 |
| Minimize, Toggle Fullscreen, Always on Top | OC-spec | should | 3 |
| Switch Theme view with previews; replaces Omarchy's theme row | OC | port | 3 |
| Keyboard layout switcher | TC, C5 | later | 8 |

### 5.5 Clipboard, emoji and pasting

| Feature | From | Priority | Phase |
|---|---|---|---|
| Clipboard History: text, links, colours, files and images, with source app, count and dates; Pinned/Today/Yesterday/Earlier; type filter; detail pane | OC | port | 4 |
| Retention (`P1D` … `unlimited`, 1000 unpinned), password managers and listed apps never recorded, `x-kde-passwordManagerHint` honoured | OC | port | 4 |
| Paste into the window behind: `wl-copy` on stdin, then Shift+Insert, or Ctrl+Shift+V in terminals | OC, T | port | 4 |
| Paste as plain text | R, A8 | should | 4 |
| Paste sequentially (a paste stack) | R, A7 | should | 4 |
| Copy text from an image (OCR) or a QR code, as actions on image entries | R, V, A9 | should | 4 |
| Emoji & Symbols grid (8 columns, Pinned, Recently Used, skin tones, Omarchy's emoji keywords) | OC | port | 4 |
| Colour picker (`hyprpicker`), the colour coming back as a row to copy or convert | T | keep | 4 |
| Import omacast's aliases, favourites, frecency, calculator and clipboard history | new | must | 4 |

### 5.6 Scripts and the shell

| Feature | From | Priority | Phase |
|---|---|---|---|
| Script Commands in Raycast's format (`@raycast.*`), up to 3 arguments (text, password, dropdown), modes silent and compact | OC | port | 5 |
| `fullOutput` view (streamed, ANSI colours) and `inline` rows refreshed on a timer | OC-spec | must | 5 |
| Omago's own headers (`@omago.input stdin-required`, `@omago.output text`) so a script can take and give text | T | keep | 5 |
| Script filters (`@omago.output items`): a script that returns rows for each query, as Alfred's Script Filter JSON or plain lines | A, Elephant, Al, F3 | should | 5 |
| `>` runs a shell command in a terminal; Ctrl+↵ runs it in the background and shows its output | A, PT, W, F1 | must | 5 |
| `omago pick` (dmenu mode) | T | keep | 5 |

### 5.7 Snippets, quicklinks and the web

| Feature | From | Priority | Phase |
|---|---|---|---|
| Placeholder engine: `{clipboard}`, `{selection}`, `{date}` / `{time}` with format and offset, `{uuid}`, `{argument name default options}`, `{snippet}`, `{cursor}`, modifiers (uppercase, trim, percent-encode, json-stringify) | OC-spec (Raycast's grammar), A1 | must | 6 |
| Snippets: search by name or keyword, paste with placeholders filled, create from the clipboard | R, A, TC, V, A1 | must | 6 |
| Quicklinks with arguments, any URL scheme or path, Open With a browser, a private window or **as an Omarchy web app**; replace Smart Links (ChatGPT and Claude stay as defaults); usable as fallbacks | R, TC, V, PT, T, E1 | must | 6 |
| Browser bookmarks from every Chromium-family profile and Firefox/Zen | A, V, W, Al, E2 | must | 6 |
| Web-search fallbacks configurable; a URL typed in opens directly | OC, OC-spec | port | 6 |
| Import and export snippets (Raycast JSON, espanso YAML) and quicklinks (Raycast JSON) | R, TC, A2 | should | 6 |
| Typing a keyword to expand a snippet anywhere | TC, R, A, V, A3 | later (export to espanso meanwhile) | — |
| Browser history | V, Al, E3 | later | — |

### 5.8 Files

| Feature | From | Priority | Phase |
|---|---|---|---|
| Recent files from `recently-used.xbel` plus what Omago opened | V, R, A, B2 | must | 7 |
| File search across home: Omago's own index in `~/.cache/omago`, walked in the background and refreshed on show when stale, watches on the hot folders, a typed path listing its folder (not `plocate`, whose query goes on its command line) | TC, V, R, W, B1 | must | 7 |
| Actions: open, open with, show in folder, open in the editor or a terminal, copy path, name or file, share with LocalSend (Omarchy's share menu), move to the trash with Undo | A, W, B5 | must | 7 |
| Preview pane beside the list: images, text, PDFs through `pdftoppm`, videos through `ffmpeg`, or the shared thumbnail cache | TC, V, R, A, B3 | should | 7 |
| Kind filters on Ctrl+P (folders, documents, pictures, audio and video, PDFs, code) | S, TC, V, B4 | should | 7 |
| Open projects (the git repositories in the index) in the editor, a terminal or the file manager | Al, F2 | should | 7 |
| Content search with `rg` inside a folder | R, A, B6 | later | — |

### 5.9 Selection, text and the system

| Feature | From | Priority | Phase |
|---|---|---|---|
| Universal Actions: `omago selection` opens with the PRIMARY selection (falling back to a copy shortcut) as a row with fitting actions | A, R, TC, S, T, A4 | must | 8 |
| Text transforms as actions on any text (case, trim, slug, count, URL/Base64 encode and decode, SHA-256, JSON indent) | T | keep | 8 |
| Replace the selection with the result | TC, R, A5 | should | 8 |
| Translate (inline `hello in german`, `translate …`, or any text), through Google Translate's keyless endpoint with the text on curl's standard input, kept in memory only | R, TC, S, A6 | should | 8 |
| Audio output and input, volume; Bluetooth; Wi-Fi (a password masked, on stdin); media (MPRIS over D-Bus); timers and reminders as Omarchy keeps them, the message in a 0600 file and never in an argument (`omago reminder <unit>` notifies over D-Bus) | R, V, W, Al, D1–D5 | should | 8 |
| Kill a process (asked first; a pid that changed hands is left alone); search and install packages (pacman's whole list searched in Omago, the AUR only from its own row with the query on stdin, both in Omarchy's floating terminal); SSH hosts from `~/.ssh/config` and its Includes | Al, W, D6, D7, E5 | should | 8 |
| systemd units, Focus mode, font browser, dictionary | PT, R, V, Al | later | — |

### 5.10 AI and integration

| Feature | From | Priority | Phase |
|---|---|---|---|
| Quick AI: ask from the search, the answer streams into a view to copy, paste or keep working on; Anthropic and OpenAI-compatible endpoints; keys in Secret Service; the question goes over HTTPS, never through argv | R, TC, V, H1 | should | 9 |
| AI commands on the selection (fix, rewrite, summarise, translate, custom prompts) with Replace, Preview or Copy | R, TC, V, H2 | should | 9 |
| Deeplinks `omago://` and Copy Deeplink, confirmed before running a script or shell command | V, R, PT, G1 | should | 9 |
| Quick capture to a daily note | R, G2 | should | 9 |
| Password manager lookup (Bitwarden `bw`/`rbw`, 1Password `op`, `pass`), never cached, copied with the password-manager hint and cleared after a while | W, Al, A, E4 | should | 9 |
| MCP server for agents (`omago mcp`) | R, V, G4 | later | — |
| Screen awareness, floating notes, calendar | R, TC, V | later | — |

### 5.11 Release

| Feature | From | Priority | Phase |
|---|---|---|---|
| `omago doctor` | OC | port | 10 |
| `omago setup hyprland` (own file only, plan shown, asked first, conflicts detected) | OC | port | 10 |
| Settings: `config.toml` with Open Configuration File; a settings view only if the file proves not enough | OC-spec | must | 10 |
| README with screenshot, v1.0 release, recipe for omarchy-pkgs (only when the user wants it published) | skill | must | 10 |

## 6. Not doing

- **Running Raycast extensions and an extension store.** They need Node, a React reconciler and the whole Raycast API. Script commands and script filters cover most of the value; Vicinae exists for the rest.
- **Searching the focused app's menu bar.** Hyprland has no global-menu protocol.
- **A tray icon, menu-bar commands or widgets on an empty query.** Hyprland has no menu bar, and the Omarchy shell bar already shows status.
- **A Hyper key.** That belongs to xkb, keyd or kanata.
- **Cloud sync.** Plain files and dotfiles cover it.
- **Quitting idle apps, contacts, an AI chat window, dictation.** Risky, without a store on Omarchy, or already provided by Omarchy.
- **Handing a question to `omarchy-agent`** while it only takes the prompt in argv (omacast removed it for that reason).

## 7. Open questions

1. ~~**Clipboard source.**~~ Settled in Phase 4: Omago watches the clipboard itself with `wl-paste --watch`, as omacast does. Omarchy's own history (`~/.local/state/omarchy/clipboard-history.json`, kept by its shell's clipboard plugin) holds text and images only: no files or links as such, no source app, capture times only as localized text, and no way to leave out one app's copies. The watcher runs under `setpriv --pdeathsig`, so it ends with the daemon, and it skips anything marked with `x-kde-passwordManagerHint`.
2. **Theme tokens.** omacast draws with the shell's `menu` colours and font. Check which of them `colors.toml` and `shell.toml` expose, so Omago looks like Omarchy's own menu and not only like its apps.
3. ~~**Changing keyboard interactivity on a mapped layer surface** through LayerShellQt.~~ Settled in Phase 0: it works. `LayerShellQt::Window::setKeyboardInteractivity` on a mapped surface gives Omago the keyboard 1.4 ms after the request and takes it back on every hide (21 of 21 in `bin/measure-open`). The surface stays mapped; see 3.2 for both ways measured.
4. ~~**Name of Hyprland's submap dispatch in the Lua API**, and whether the user's existing `ALT + SPACE` binding in `bindings.lua` should move into a file written by `omago setup hyprland`.~~ Settled: the dispatch is `hl.dsp.submap("omago")` (and `"reset"`), as `Submap` sends it. Setup leaves bindings where the user has them and writes `~/.config/hypr/omago.lua` with only what the config lacks (the key, the submap, `omago daemon` at login), after showing the plan and asking; the `require("hypr.omago")` line is shown for the user to add, since no other file is ever changed. There is no blur rule: the card is drawn opaque in the theme's background.
5. ~~**Whether `omarchy models` serves an OpenAI-compatible endpoint**~~ Settled in Phase 9: it does. A running local model is described in `~/.local/state/omarchy/agent-local/status.json` (its address, port and model) with its key in `~/.config/omarchy/agent-local/key`; Quick AI reads both in place and asks it at `/v1/chat/completions` while it runs. Translation stays with Google Translate (Phase 8).
6. **The hidden surface over fullscreen windows.** Kept mapped, the hidden surface covers its monitor on the overlay layer, transparent and without input. Check whether that stops Hyprland's direct scanout or tearing for a fullscreen game or video; if it does, shrink the hidden surface to one pixel in a corner rather than unmapping it, so a show still skips the open animation.

## 8. Licensing and credits

Omago is MIT. omacast is MIT, "Copyright (c) 2026 typecraft and omacast contributors"; its notice is in `LICENSE` because Omago translates its code and adapts its spec. Flea (MIT, (c) 2026 GM) joins it when the matcher is ported, Unicode's licence when emoji data is bundled. Raycast's and the other launchers' behaviour is described from public documentation; their code is not used. See `docs/research/launchers.md` §4 and `docs/research/omacast.md` §5.
