# omacast: research for the omago C++/Qt 6 port

> **Context.** Research for the native port, written on 2026-12-21 from a read-only look at the omacast checkout. Paths are relative to that checkout (github.com/typecraft-dev/oma-cast at `c9f17a2`).

Source: `~/.config/omarchy/plugins/typecraft.omacast` (git checkout of github.com/typecraft-dev/oma-cast), HEAD `c9f17a2` "Window Management: keep the window border on its own monitor" (2026-11-20), 84 commits. I only read files and ran `git log`, `grep`, `wc` and `sed`. Nothing was run or changed.

All paths below are relative to that checkout unless they start with `~` or `/`.

What omacast is:
- A Raycast clone written as an Omarchy shell plugin (Quickshell/QML plus plain ES5 JS in `core/`), with an optional Rust search helper.
- `manifest.json`: id `typecraft.omacast`, name `omacast`, version `0.1.0`, author `typecraft`, kinds `["menu"]`, `keepLoaded: true`, entry `Launcher.qml`.
- Main docs: `SPEC.md` (863 lines), `CLAUDE.md` (181), `README.md` (434), `reference/04-frontend-features.md` (1321), `reference/02-backend.md` (2079).
- Tested on Omarchy 4.0.x and 4.5, Quickshell 0.3.2 and Hyprland 0.56.2.

---

## 1. Implemented today

### 1.1 Architecture as built (where each piece lives)

| Piece | File | Lines | Role |
|---|---|---|---|
| Plugin entry | `Launcher.qml` | 193 | open/close, `GlobalShortcut`s, `IpcHandler` target `omacast`, routes `scriptCommands.finished` / `windowManagement.failed` notifications to a toast or HUD |
| Backend | `Backend.qml` | 1046 | RPC registry (`call`/`callSync`/`emit`), stores, providers, all `performAction` side effects |
| Window and UI | `ui/LauncherWindow.qml` | 1419 | layer-shell window, every key binding, views, footer, toasts, alerts |
| Row | `ui/ResultRow.qml` | 326 | list row: icon, glyph or emoji, title, subtitle, accessories, alias badge, ✓ |
| Action panel | `ui/ActionPanel.qml` | 164 | Ctrl+K popup, filterable, per-row shortcut hints |
| Detail pane | `ui/DetailPane.qml` | 156 | clipboard and theme detail (text, image, colour swatch, Information rows); two `Image`s take turns while one decodes |
| Alert | `ui/Alert.qml` | 122 | confirm dialog (↵ confirms, Esc cancels) |
| About panel | `ui/InfoPanel.qml` | 82 | Ctrl+Shift+K label/value panel |
| Key hint | `ui/KeyHint.qml` | 37 | keycap chips |
| Logo | `ui/Logo.qml`, `ui/logo.svg` | | omacast logo, sized to multiples of 15 device px |
| Pure logic | `core/*.js` | ~4300 | ranking, calculator, clipboard, emoji, window maths, menu parsing, schema; tested with `node --test` |
| Services | `services/*.qml`, `services/superwhisper-frame.py` | | processes: `wl-paste` watcher, `wl-copy` writer, `hyprctl`, script runner, theme rows, the flea helper |
| Search helper | `search/` (Rust crate, output `bin/omacast-search`) | ~970 | optional NDJSON matcher (Flea's typed matcher) |
| CLI | `bin/omacast` | 376 | bash: IPC wrapper, install, setup, doctor |
| Data builders | `bin/build-search`, `bin/build-emoji` | | build the helper; build `data/emoji.json` from `emoji-test.txt` |
| Emoji data | `data/emoji.json` | | keys `source` ("Unicode emoji-test.txt 17.0"), `groups` (9), `emoji` (1914 rows) |
| Tests | `tests/*.test.js`, `tests/smoke.sh`, `tests/fixtures/` | | golden ranker and geometry tables, calculator, privacy, menu compatibility (Omarchy v4.0.0 and v4.5.0-rc2 fixtures), QML imports, doctor, live smoke and latency |

### 1.2 Root search (`core/RootSearch.js`, `core/Ranker.js`, `core/Frecency.js`)

**Candidate id schemes:**
- `app:<desktopId>`
- `omarchy:<menuId>`
- `builtin:<name>`
- `script:<path>`
- `clipboard:<id>`
- `emoji:<symbol>`
- `theme:<slug>`
- `calculator:result`
- `calculator-history:<id>`
- `fallback:google`, `fallback:duckduckgo`

**Providers:**
- Apps come from `shell.appLibrary` (Omarchy's shell).
- The whole Omarchy menu, about 400 items, with breadcrumbs, guards, ✓ state and provider rows (`services/OmarchyMenuSource.qml` + `core/OmarchyMenu.js`).
- Built-ins (`RootSearch.BUILTINS`).
- Script commands.
- 52 window commands.

**Type priorities** used by the ranker: application 5, command 4, quicklink 3, menu-bar 3, preference/file/calendar-event 1, contact 0.

**Sections:**
- Empty query: **Favorites** (by `favoriteOrder`), **Suggestions** (frecency > 1, top 6), **Commands**, **Applications**.
- With a query: **Calculator** (only when the root filter is All), **Results**, then fallbacks in the section `Use “<q>” with…` (only when not filtered).
- Root filter dropdown (Ctrl+P): All / Applications / Commands. It is hidden by `"rootFilter": false`.
- `rootSearch.when: "searching"` rows (window commands, deep Omarchy items) are hidden at an empty root unless they are favourites.
- Omarchy items deeper than the top level appear only while searching.
- A pushed submenu lists its direct children when the query is empty and ranks all descendants when there is a query.
- A launch from root clears the query [I].

**Built-in commands (`RootSearch.BUILTINS`):**

| Id | Title | Notes |
|---|---|---|
| `builtin:google-search` | Search Google | query argument pill; `run.url` `https://www.google.com/search?q={query}` |
| `builtin:duckduckgo-search` | Search DuckDuckGo | keyword `ddg`; `https://duckduckgo.com/?q={query}` |
| `builtin:omarchy-menu` | Omarchy Menu | summons `omarchy.menu` with `{"menu":"root"}` |
| `builtin:clipboard-history` | Clipboard History | glyph `\uf0ea`; pushes the clipboard view |
| `builtin:switch-theme` | Switch Theme | `supersedes: ["omarchy:appearance.theme"]`, so it removes Omarchy's theme row |
| `builtin:emoji-picker` | Search Emoji & Symbols | pushes the emoji grid |
| `builtin:calculator-history` | Calculator History | pushes the history view |
| `builtin:window-management.<name>` | 52 commands (§1.10) | subtitle "Window Management", glyph nf-fa-window_maximize, keywords `["window", …]`, `when: searching` |

Fallbacks: `fallback:google` and `fallback:duckduckgo` open the query in the browser.

**Actions per kind (`RootSearch.actionsFor`):**
- Primary action:

  | Kind | Primary action |
  |---|---|
  | app | "Open Application" |
  | omarchy action | "Run" |
  | menu or link | "Open Menu" |
  | script | "Run Script" |
  | anything else | "Open Command" |

- Extra actions:
  - Omarchy rows: "Open in Omarchy Menu" (Ctrl+↵).
  - Apps: "Open New Window" (Shift+↵) and "Copy Desktop ID" (Ctrl+Shift+C).
  - Omarchy actions: "Copy Command" (Ctrl+Shift+C).
  - Favourites: "Add to Favorites", or "Remove from Favorites" / "Move Up" / "Move Down" (Ctrl+Shift+F, Ctrl+Alt+↑/↓).
  - Aliases: "Set Alias" or "Change Alias", plus "Remove Alias".
  - "Reset Ranking", only when frecency > 1.
  - "Disable Command" (Alt+Shift+D). Its toast has an "Undo" action, reached with Ctrl+T.
- Confirmations (alerts):
  - `omarchy:system.shutdown`, `omarchy:system.reboot` and `omarchy:system.logout` ("Are you sure you want to shut down?" and so on).
  - Calculator "Delete All Entries".
  - Clipboard "Delete All" ("This removes every unpinned entry… Pinned entries are kept.").
  - Emoji "Clear Recently Used" ("This forgets every emoji you have pasted or copied.").
  - A script with `needsConfirmation` ("Are you sure you want to run this script?", primary "Run", not destructive).
  - `omacast run <id>` passes `confirmed: true` and skips all of these.
- About panel (`aboutFor`, Ctrl+Shift+K) rows: Title, Type, Location, ID, Desktop Entry, Command, Opens, Script, Mode, URL, Arguments, Keywords, Alias, Favorite #n, Last Opened, Frecency.
- `relativeTime` labels: "Just now", "N min ago", "N h ago", "Yesterday", "N days ago".

**Outcome protocol (`performAction` return values; `Backend.qml` and `LauncherWindow.qml`):**
- `{close: true, hud: "…"}`: hide, then show the HUD with `omarchy-shell osd show '{"icon":"…","message":…,"duration":1500}'`.
- `{push: {kind, …}}`: push a view. Kinds: menu, alias editor, calculator-history, clipboard, theme, emoji.
- `{toast: {style, title, actions}}`: toast actions are `{id:"undo", title, done, call:{method,data}}` or `{copy}`. Every failure toast also gets "Copy Error Message".
  - Timeout is 2500 ms, or 6000 ms when the toast has actions.
- `{confirm: {title, message, primary, destructive}}`: shows an alert, then re-calls with `confirmed: true`.

**Opening an app that is already open (`RootSearch.findAppWindow`, `services/AppFocuser.qml`):**
- ↵ focuses the most recently used window and launches only when none is open. Shift+↵ always launches.
- Window match keys:
  - the desktop id
  - `StartupWMClass`
  - `webapp:<host+path>`, from an `Exec` line containing `--app=` or `webapp`
- Class keys:
  - strip `brave-`, `chrome-` and `chromium-`
  - drop a trailing `-profile` segment
  - turn `__` into `/` and `_` into `/`
- Among mapped windows it picks the lowest `focusHistoryID`.
- Focus script:
  1. Wait up to 1 s for the `omacast` layer to leave `hyprctl layers`.
  2. If the window is on `special:minimized`, move it to the active workspace.
  3. Try focus up to 10 times, 50 ms apart.
  4. Then `alter_zorder top`.
- Launch: `shell.appLibrary.launch`, with `uwsm-app -- gtk-launch <id>` as the fallback.

### 1.3 Views

| View kind | Opened by | Layout | Placeholder |
|---|---|---|---|
| root | default | list | "Search for apps and commands…" |
| menu (Omarchy submenu) | ↵ on a menu or link row | list | "Search <title>…" |
| alias editor | Set/Change Alias | single input | "Type an alias, then press ↵" |
| calculator-history | `builtin:calculator-history`, or the inline row's "Open Calculator History" | list | "Search calculations…" |
| clipboard | `builtin:clipboard-history`, `omacast:clipboard` | 40/60 list/detail, type dropdown | "Type to filter entries…" |
| theme | `builtin:switch-theme`, `omacast:theme` | 40/60 list/detail with a preview image | "Search themes…" |
| emoji | `builtin:emoji-picker`, `omacast:emoji` | 8-column grid; the selected emoji's name shows in the footer | "Search Emoji & Symbols…" |

Feature details:
- **Calculator** (`core/Calculator.js`, `services/CalculatorData.qml`):
  - Shows a two-pane card (question → answer, with captions) in the Calculator section.
  - Actions:
    - "Copy Answer" (↵), "Paste Answer" (Ctrl+↵), "Copy Question and Answer" (Ctrl+Shift+C).
    - "Open Calculator History", on the inline row only.
    - "Delete Entry" (Ctrl+D) and "Delete All Entries" (Ctrl+Shift+D), on history rows only.
  - Each copy or paste saves to history.
- **Clipboard History** (`core/ClipboardHistory.js`, `services/ClipboardWatcher.qml`, `services/ClipboardWriter.qml`):
  - Sections: Pinned / Today / Yesterday / Earlier.
  - Filters: all, text, image, file, link, color (Ctrl+P).
  - Actions:
    - "Paste to <App>" (↵), "Copy" (Ctrl+↵)
    - "Open in Browser" / "Compose Email" / "Open File" (Ctrl+O)
    - "Pin" / "Unpin" (Ctrl+Shift+P)
    - "Delete" (Ctrl+D), "Delete All" (Ctrl+Shift+D, confirmed; pins are kept)
  - Detail rows: Source, Content type, Characters, Words, Image size, Times copied, Last copied, First copied.
- **Switch Theme** (`core/Themes.js`, `services/ThemeSource.qml`):
  - Rows come from `omarchy-theme-switcher --print-rows` (`<preview>\t<thumbnail>`), reloaded on each push.
  - The view opens on the current theme, which is shown checked. The current theme is read from the watched file `~/.local/state/omarchy/current/theme.name`.
  - ↵ runs `omarchy-theme-set <slug>`. Rows have no icon.
- **Emoji & Symbols** (`core/Emoji.js`):
  - Sections: Pinned, Recently Used (frecency), then the 9 Unicode groups.
  - Keys: ←/→/↑/↓ move in the grid; ↵ pastes; Ctrl+↵ copies; Ctrl+Shift+C copies the name; Ctrl+Shift+P pins; Ctrl+D removes from recent; Ctrl+Shift+D clears recent (confirmed).
  - "Skin Tone: …" is set in the action panel.
  - Search uses the flea helper, falling back to `Emoji.matchScore`.
- **Script Commands** (`core/ScriptCommands.js`, `services/ScriptCommandSource.qml`, `services/ScriptRunner.qml`):
  - Scripts are root rows with argument pills: text, password, or dropdown (cycled with ←/→).
  - `silent` closes the window and shows a HUD. `compact` shows a "Running X…" toast, then a result toast (a HUD if the window has closed).
- **Window Management**: §1.10.

### 1.4 Keyboard (`ui/LauncherWindow.qml` `handleKey`)

Esc runs the first of these that applies:
1. close the alert
2. close the About panel
3. close the dropdown
4. close the toast panel
5. close the action panel
6. leave the argument pill
7. clear a non-empty query
8. pop the view
9. dismiss

`escapeKeyBehavior: close-and-pop-to-root` makes Esc dismiss and pop to root instead.

| Keys | Action |
|---|---|
| Shift+Esc | pop to root |
| Ctrl+[ | pop the view |
| Backspace on an empty query (not at root) | pop the view |
| Super+Backspace | clear the query |
| Ctrl+= / Ctrl++ , Ctrl+- , Ctrl+0 | zoom in, zoom out, reset (`uiZoom` 0.8–1.5, step 0.1) |
| Ctrl+V, Ctrl+Shift+V, Super+V, Shift+Insert | paste into the query: a hidden `TextEdit.paste()` with newlines flattened to spaces |
| Ctrl+K (Alt+K in `vim-motions`) | action panel |
| Ctrl+Shift+K | About panel |
| Ctrl+P | root filter or view dropdown (in emacs mode, "up" works only inside popups) |
| Ctrl+T | toast actions panel |
| ↵ / Ctrl+↵ / Ctrl+Shift+↵ | first / second / third action |
| Shift+↵ | open-new (app: "Open New Window") |
| Tab / Shift+Tab | into the argument pills and cycle them; Backspace on an empty pill goes back; a dropdown pill cycles with ←→↑↓ and Backspace clears it |
| ↑ / ↓, Super+K / Super+J | move (every mode) |
| Ctrl+N (emacs) ; Ctrl+J / Ctrl+K (vim) | move down / up |
| PageUp / PageDown | move 8 rows |
| Ctrl+↑ / Ctrl+↓ | jump between sections |
| Ctrl+Alt+↑ / ↓ | reorder favourites |
| ↑ on the first row of an empty root | search history (last 20 queries); ↓ walks back |
| ← / → | move in the emoji grid |
| Ctrl+1 … Ctrl+9 | open the nth row |
| Ctrl+Shift+F | toggle favourite |
| Ctrl+Shift+C | copy-command / copy-id / copy-question-answer / copy-name (by context) |
| Ctrl+Shift+P | pin / unpin (clipboard, emoji) |
| Ctrl+O | open link or file |
| Ctrl+D / Ctrl+Shift+D | delete-entry or remove-recent / delete-all or clear-recent |
| Alt+Shift+D | disable the command |
| Enter in a popup | activates; typing in a popup filters it |
| printable text with no modifier or Shift only | goes into the query |

Other UI rules:
- Hover selects a row only after a real pointer move (Omarchy's PointerMoveGate).
- A click outside the card dismisses, unless `keepVisibleOnFocusLoss` is set.
- A hidden `TextInput` key catcher receives input-method commits (fcitx5, Superwhisper) through the same `insertText` path as paste.

### 1.5 Global shortcuts and IPC (`Launcher.qml`)

`GlobalShortcut` with `appid: "omacast"`. Hyprland binds them as `hl.dsp.global("omacast:<name>")`.

| Name | Handler |
|---|---|
| `toggle` | `root.toggle()` |
| `theme` | `toggleView("builtin:switch-theme","theme")`: a second press while the view is shown closes it |
| `clipboard` | `toggleView("builtin:clipboard-history","clipboard")` |
| `emoji` | `run("builtin:emoji-picker")`. The code calls run, not toggleView, although commit c56de9b says it toggles |
| `window-<kebab title>` | one per window command, created by an `Instantiator`; `backend.callSync("windowManagement.run",{command})` with no launcher shown; a failure shows a HUD |

`shortcutName(title)` = `"window-" + title.toLowerCase().replace(/[^a-z0-9]+/g,"-")`; for example "First Two Thirds" becomes `window-first-two-thirds`.

`IpcHandler` target `omacast` (called with `qs ipc call omacast …` inside `bin/omacast`):

| Function | Returns |
|---|---|
| `toggle()` | "shown" or "hidden" |
| `show()` | |
| `hide()` | |
| `isOpen()` | |
| `ping()` | "ok" |
| `run(commandId)` | JSON; `performAction` with `action:"open"` and `confirmed:true`; pushes or closes the view and may show a HUD |
| `call(method, dataJson)` | `{ok, data}` or `{ok:false, error}` |

### 1.6 CLI (`bin/omacast`, bash, 376 lines)

| Subcommand | What it does |
|---|---|
| `toggle`, `show`, `hide`, `ping` | IPC calls |
| `run <id>` | IPC `run` |
| `call <method> [json]` | IPC `call` |
| `build-search` | needs `cargo`; target dir `~/.cache/omacast/search-target`; installs `bin/omacast-search` |
| `install` | moves legacy dirs; builds search if cargo exists; removes the legacy install; links a dev checkout into `~/.config/omarchy/plugins`; links the CLI to `~/.local/bin/omacast`; rescans plugins; enables the plugin with retries; waits for ping |
| `uninstall [--yes]` | removes the CLI link; asks before removing `omacast.lua` and the require line; managed install → `omarchy plugin remove`, otherwise disables the plugin and removes its links |
| `reload` | relinks the checkout as `typecraft.omacast.dev-<ns>` to force a reload |
| `dev` | `inotifywait` loop that reloads on save |
| `setup hyprland [--yes]` | see below |
| `doctor` | see below |
| `-h`, `--help`, `help` | usage |

`setup hyprland`:
- Requires `~/.config/hypr/hyprland.lua`.
- Detects conflicting `ALT + SPACE` binds in the hypr dir and in `$OMARCHY_PATH/default/hypr`.
- Prints a plan and confirms it (gum, or `read`).
- Writes `~/.config/hypr/omacast.lua` (and migrates an `oma-cast.lua`, keeping its mode).
- Appends `require("hypr.omacast")`, then runs `hyprctl reload`.

The file it writes:
```lua
o.bind("ALT + SPACE", "omacast launcher", hl.dsp.global("omacast:toggle"), { submap_universal = true })
hl.define_submap("omacast", function()
  hl.bind("SUPER + F24", hl.dsp.no_op()) -- a submap needs one bind to exist
end)
hl.layer_rule({ match = { namespace = "^omacast$" }, blur = true, ignore_alpha = 0.3 })
```

README binding examples (not written by setup):
- `SUPER + CTRL + V` → `omacast:clipboard`
- `SUPER + CTRL + SPACE` → `omacast:emoji`, after `hl.unbind`, because it is Omarchy's background switcher
- `SUPER + CTRL + T` → `omacast:theme`, after `hl.unbind`
- `CTRL + ALT + LEFT/RIGHT/G/D/BACKSPACE` → window commands

`doctor` checks:
- omarchy-shell is installed and running
- `socat` is installed
- the Hyprland socket answers
- the plugin is linked and enabled
- IPC `ping`
- `system.healthPing`
- QML errors for the plugin path in `qs log` since the last "reloading:" line
- the search helper is built
- legacy oma-cast dirs or hotkey are left over
- the hotkey file exists

### 1.7 config.json (`~/.config/omacast/config.json`, hot reloaded; `core/Schema.js` `configDefaults`)

| Key | Default | Notes |
|---|---|---|
| `logLevel` | `"info"` | |
| `keepVisibleOnFocusLoss` | `false` | a click outside does not dismiss |
| `currencyRates` | `true` | frankfurter.dev fetch |
| `remToPxRate` | `16` | calculator |
| `workHoursPerDay` | `8` | calculator; work week = 5 days |
| `clockFormat` | `"auto"` | `auto` follows the Qt locale, or `"12h"` / `"24h"` |
| `rootFilter` | `true` | show the All/Applications/Commands dropdown and Ctrl+P |
| `clipboardHistory` | `true` | |
| `clipboardHistoryDuration` | `"P1W"` | `P1D`, `P1W`, `P1M`, `P3M`, `P6M`, `P1Y`, `unlimited` |
| `screenGap` | `0` | window management outer gap |
| `windowGap` | `0` | inner gap |
| `clipboardDisabledApplications` | `["org.keepassxc.KeePassXC","Bitwarden","1Password","seahorse","org.gnome.seahorse.Application"]` | |

Validation (`validConfigValue`, `withConfigDefaults`):
- The type must equal the default's type.
- Arrays must hold strings.
- Keys with `configChoices` must use a listed value.
- Numbers must be finite and > 0. This is a quirk: an explicit `"screenGap": 0` or `"windowGap": 0` is rejected, which is harmless only because 0 is also the default.
- An invalid or unknown key keeps the default.

### 1.8 General settings (`db/settings.json` → `general`; migration v1 in `core/Migrate.js`)

| Key | Default | Choices |
|---|---|---|
| `windowMode` | `expanded` | `expanded`, `compact` |
| `showFavoritesInCompactMode` | `true` | stored, row not built |
| `windowPresentationMode` | `mouse-screen` | stored, unused (the focused monitor is always used) |
| `popToRootTimeout` | `90` (s) | |
| `escapeKeyBehavior` | `pop-back-or-close` | `pop-back-or-close`, `close-and-pop-to-root` |
| `navigationBindings` | `emacs` | `emacs`, `vim-motions` |
| `rootSearchSensitivity` | `medium` | `low`, `medium`, `high` |
| `uiZoom` | `1` | 0.8–1.5 |
| `theme` | `"omarchy"` | |

- There is no settings window. Values are set with `omacast call settings.updateGeneralSettings '{"navigationBindings":"vim-motions"}'`.
- `commands[<id>]` holds:
  - `alias`: lowercase, no spaces, unique; duplicates are rejected
  - `favoriteOrder`
  - `enabled: false`
- To re-enable a disabled command, use Undo or edit the file.

### 1.9 Data stores and paths

Rules shared by every store (`services/JsonStore.qml`, `core/Schema.js`, `core/Paths.js`):
- Versioned JSON with `schemaVersion` and `schemaHistory`.
- Pretty-printed, with a trailing newline.
- Atomic writes (temp file + rename), debounced by 250 ms.
- A file that is unreadable or from a newer build makes the store read-only, and it is never overwritten.

| Path | Content |
|---|---|
| `~/.config/omacast/config.json` | §1.7 |
| `~/.config/omacast/script-commands/` | user scripts |
| `~/.local/share/omacast/db/settings.json` | `general`, `commands` |
| `~/.local/share/omacast/db/frecency.json` | `items: {id: {anchor (s), openedAt (ms), searchTerms:[{term, at}] ≤20}}`, `searchHistory` ≤20 queries |
| `~/.local/share/omacast/db/calculator.json` | `history: [{id, query, result, copy, kind, createdAt}]`, newest first, unique by query, ≤4096 rows, ≤90 days |
| `~/.local/share/omacast/db/emoji.json` | `items` (frecency per symbol), `pinned[]`, `skinTone` |
| `~/.local/share/omacast/db/clipboard.json` | `entries: [{id, type, text?, path?, mime, hash, bytes, categories, source{appId,name}, copyCount, createdAt, updatedAt, pinned}]` |
| `~/.local/share/omacast/clipboard/<md5>.<ext>` | image blobs |
| `~/.local/share/omacast/clipboard/file-<md5>.txt` | text of 30720 bytes or more |
| `~/.cache/omacast/currencies.json` | `{fetchedAt, base, date, rates}` |
| `~/.cache/omacast/search-target` | cargo target dir |

`Paths.resolve` keys:
- config, configFile, scriptCommands
- data, db, extensions, extensionSupport, clipboard, notesAttachments
- cache, state, logs, backups
- runtime: `<base>/omacast`, where the base is `$XDG_RUNTIME_DIR`, else `/run/user/$UID`, else `/tmp`

An `XDG_*` override is used only when it is absolute.

`Paths.SETUP_SCRIPT` runs at startup:
1. `umask 077`
2. legacy `mv -T` of the `oma-cast` dirs to `omacast`
3. `mkdir -p` of the dirs
4. `chmod go-rwx` on the roots
5. `find -xdev ! -type l -perm /077 -exec chmod go-rwx` over the config, data and state trees
6. create empty store files (mode 0600) before the first write

It only tightens modes and never broadens them.

### 1.10 Window Management (`core/WindowManagement.js` 332 lines, `services/WindowManager.qml` 97)

The 52 commands, as `name` → title. Shapes are `[x, y, w, h]` fractions of the work area, or a named rule.
- Size:
  - `maximize` Maximize [0,0,1,1] (keywords full, fill)
  - `maximizeAlmost` Almost Maximize "almost" (90%)
  - `maximizeWidth` Maximize Width
  - `maximizeHeight` Maximize Height
  - `reasonableSize` Reasonable Size (60%, max 1024×900)
  - `center` Center (keyword middle)
  - `centerHalf` Center Half [¼,0,½,1]
  - `restore` Restore (keywords undo, tile)
- Halves: `leftHalf`, `rightHalf`, `topHalf`, `bottomHalf`. Repeating a half on the same window cycles ½ → ⅔ → ⅓.
- Thirds:
  - columns: `firstThird`, `centerThird`, `lastThird`, `firstTwoThird`, `centerTwoThird` [⅙,0,⅔,1], `lastTwoThird`
  - rows: `topThird`, `middleThird`, `bottomThird`, `topTwoThird`, `bottomTwoThird`
  - `topCenterTwoThird` [⅙,0,⅔,½] and `bottomCenterTwoThird` [⅙,½,⅔,½]
- Fourths:
  - columns: `firstFourth`, `secondFourth`, `thirdFourth`, `lastFourth`, `firstThreeFourth`, `centerThreeFourth` [⅛,0,¾,1], `lastThreeFourth`
  - rows [I]: `topFirstFourth`, `topSecondFourth`, `topThirdFourth`, `topLastFourth`, `topThreeFourth`, `bottomThreeFourth`
- Quarters: `topLeftQuarter`, `topRightQuarter`, `bottomLeftQuarter`, `bottomRightQuarter`.
- Sixths (3×2): `topLeftSixth`, `topCenterSixth`, `topRightSixth`, `bottomLeftSixth`, `bottomCenterSixth`, `bottomRightSixth`.
- Move: `moveLeft`, `moveRight`, `moveTop` (keyword up), `moveBottom` (keyword down). These keep the size and centre the window on the other axis.

Behaviour:
- Reads `hyprctl activewindow -j` and `hyprctl monitors -j`, plus `getoption` for `general:border_size` and the hyprbars options.
- A tiled window is always floated first [D]. Restore tiles it again, or puts back a floating window's old bounds. Bounds are kept in memory per window address, capped at 200 entries.
- A fullscreen or maximized window leaves that state first, by mode name. Restore returns it to that state.
- Failures ("No focused window", "Nothing to restore") are emitted as `windowManagement.failed` and shown as a HUD.

### 1.11 RPC surface (`Backend.registerServices`)

Methods:
- `system.healthPing | healthDatabase | info | getPaths`
- `settings.getGeneralSettings | updateGeneralSettings | getAllCommandSettings | getCommandSettings | updateCommandSettings`
- `rootSearch.search | getActions | getItemInfo | performAction | getSearchHistory`
- `calculator.calculate | historyGetAll | historyDelete | historyDeleteAll | refreshCurrencies | getCurrencies`
- `emojiPicker.search | get | pin | unpin | uprank | resetRanking | getSkinTone | setSkinTone`
- `clipboard.getAll | getDetail | copy | paste | pin | unpin | delete | deleteAll`
- `themes.getAll | getDetail`
- `windowManagement.getCommands | run`
- `frecency.visit | get`

Notifications:
- `window.visibilityChanged`
- `settings.generalSettingsChanged`, `settings.commandSettingsChanged`
- `calculator.historyStateChanged`
- `emojiPicker.stateChanged`
- `clipboard.stateChanged`
- `themes.changed`
- `scriptCommands.finished`
- `windowManagement.failed`

On every open (`visible: true`) the backend:
- refreshes the menu guards and providers
- rescans scripts
- runs `calculatorData.refresh` (currencies and zone offsets)
- prunes the clipboard

### 1.12 Window behaviour (`ui/LauncherWindow.qml`)

**Surface:**
- A Quickshell `PanelWindow`: fullscreen, anchored to all edges, transparent, `exclusionMode: Ignore`.
- `WlrLayershell` namespace `omacast`, layer Overlay.
- Keyboard focus is Exclusive while shown and None while hidden.
- After the first open, the surface stays mapped. "Hidden" means an empty input mask plus opacity 0.
- It is remapped only to move to `Hyprland.focusedMonitor`.
- Content stays transparent until the window size and device pixel ratio match the monitor's scale (`contentReady`).

**Card geometry:**
- 750×475 × `uiZoom`; header 66, footer 42.
- Centred horizontally; y = height/4, clamped.
- List/detail split 40/60.
- Compact mode shows only the header until the user types.

**Theme:**
- Colours: `Commons.Color.menu.{background,text,selectedText,selectedBackground,border}`.
- Font: `Style.font.menuFamily`. Radius: `Style.cornerRadius`.
- Glassy mode is read on every show from `~/.local/state/omarchy/toggles/hypr/window-glassy.lua`; the card alpha is then capped at 0.65.

**Submap:** `hl.dsp.submap("omacast")` on show; `"reset"` on hide and on destruction.

**Footer:**
- Left: the logo, or a toast.
- "Loading…" appears only after 500 ms of loading, gives way to toasts and resets on hide.
- Right: the primary action with its ↵ hint, plus "Actions Ctrl K".

**Lists:**
- `core/Rows.js` `update()` changes the ListModel in place, so delegates stay stable.
- The emoji grid has 8 columns and `cacheBuffer: 0`.

**Timers:** the pop-to-root timer starts after hide.

**Superwhisper:** while the launcher is open, `services/superwhisper-frame.py` owns `com.superwhisper.ShellOverlay` on D-Bus and publishes `Frame (siiii)` (the monitor and card geometry). Superwhisper's recording glow then follows the card. Without PyGObject it idles.

### 1.13 External tools called

| Tool | Where | How |
|---|---|---|
| `wl-copy` | `ClipboardWriter.qml` | text on **stdin**; `--type <mime>`; a file via `<` redirection |
| `wtype` | ClipboardWriter | after `sleep 0.15`: Ctrl+Shift+V for terminal classes (alacritty, kitty, foot, footclient, wezterm, ghostty, konsole, gnome-terminal, ptyxis, herdr), Shift+Insert elsewhere |
| `wl-paste --watch` | ClipboardWatcher | under `setpriv --pdeathsig TERM`; also `--list-types`, `--type`, `md5sum`, `timeout`, `stat`, `mktemp` |
| `hyprctl` | WindowManager, AppFocuser, OmarchyMenuSource | `activewindow`, `clients`, `monitors`, `layers`, `getoption -j`; `dispatch` (Lua form first, classic as the fallback) |
| `jq` | shell scripts | |
| `pkill` | watcher reaping | |
| `omarchy-launch-browser`, `xdg-open` | web search, links | |
| `omarchy-shell shell summon <id> '<payload>'` | Omarchy menu | `summonAction` runs it in-process when the regex matches |
| `omarchy-shell osd show` | HUD | |
| `omarchy-theme-switcher --print-rows`, `omarchy-theme-set <slug>` | themes | |
| `omarchy-kernel get/list/set`, `omarchy-font-current/list/set`, `powerprofilesctl get`, `omarchy-powerprofiles-list`, `omarchy-powerprofiles-set autodetect` | menu providers | |
| `uwsm-app -- gtk-launch` | app launch fallback | |
| `bash -c` loop over `TZ=$z printf '%(%z)T'` | `CalculatorData.qml` | zone offsets, because QML has no Intl |
| XHR `https://api.frankfurter.dev/v1/latest` | CalculatorData | refetch when older than 12 h; retry after 30 min; 15 s timeout |
| `python3 services/superwhisper-frame.py` | | D-Bus |
| `bash -lc` | ScriptRunner | `cd -- "$1"; shift; exec "$@" </dev/null 2>&1` |
| `qs log`, `qs ipc`, `omarchy plugin add/enable/disable/remove/list`, `gum`, `inotifywait`, `cargo`, `socat` | CLI | |

---

## 2. Specified but not built yet

| Feature | Spec reference | Linux notes from the spec |
|---|---|---|
| Snippets (CRUD, search, paste) and expansion | SPEC §5.4, §8.3, §12 Phase 4; ref 04 §1.C snippets, App. B `snippets` | evdev reader (input group) with xkbcommon, a 64-char rolling buffer and a keyword trie; uinput backspaces, then paste; restore the clipboard after ~300 ms; modes `Immediately` / `AfterDelimiterKeeping` / `AfterDelimiterDiscarding`; skip AT-SPI password fields. IBus/Fcitx5 engine later. Opt-in, because it is a keylogger. The placeholder grammar is to be ported exactly (`{cursor}`, `{clipboard offset=N}`, `{uuid}`, `{selection}`, `{argument name= default= options=}` max 3, `{date/time/datetime/day format= locale= offset=}`, `{snippet name=}`, `{calculator expression=}`; modifiers uppercase, lowercase, trim, percent-encode, json-stringify, raw) |
| Quicklinks | SPEC §8.4; ref 04 §1.C quicklinks | name, link template, icon, open-with desktop id, tags, open count; argument pills; percent-encoded unless `raw`; can be a fallback; import/export JSON `[{name, link, openWith?}]`; open via `xdg-open` / `gio launch` |
| File search | SPEC §8.6, Phase 7 | crawl with ignore rules (`.gitignore`, `.rayignore`, node_modules, .cache, .git, CACHEDIR.TAG); SQLite FTS5 trigram or fst; inotify; content extraction in a subprocess; accept: 500k files indexed in under 2 min, queries under 50 ms |
| Window Management, the rest | SPEC §8.1, §8.5, Phase 6 | Minimize, Make Larger/Smaller, Toggle Fullscreen, Move to Next/Prev Display, Move to / Switch to workspace 1–10 and next/prev, exact Resize/Move Window, Always on Top, Custom Command, Create/Save Layout, `cycleMode: displays` (Keep Aspect Ratio, Wrap Around), grid overlay, per-command icons |
| Switch Windows view, Search Menu Bar Items | SPEC §8.1 Navigation | window adapter list + focus; menus over dbusmenu / `org.gtk.Menus` (partial) |
| Extension runtime (Raycast API) | SPEC §9.1–§9.8, Phase 5 | Node worker pool, reconciler, `@raycast/api`-compatible runtime, MenuBarExtra → SNI (§9.6), build from a local `raycast/extensions` clone (§9.8) |
| Script Commands, the rest | SPEC §9.9 | `fullOutput` view (streamed, with ANSI colours); `inline` subtitle refreshed every `refreshTime` ≥ 10 s; `iconDark`/image icons; a settings list of folders; Create (from template) and Reload; login-shell env cached from `$SHELL -lc env` |
| Settings window | SPEC §10.5; ref 04 §3, App. B | sidebar; pages General, Launcher, Extensions (alias, hotkey recorder with conflict dot, enabled), Keyboard, Advanced, About; preferences UI generated from schemas |
| `.rayconfig` import/export | SPEC §11 | RAYCFG3: magic, u32le header length, gzip JSON header; payload gzip or AES-256-GCM with a scrypt key (N 16384, r 8, p 1). Raycast 1.x: gzip, or AES-256-CBC with key SHA-256(password). Scheduled exports |
| Deep links `omacast://` and `raycast://` | SPEC §5.5 | `.desktop` with `MimeType=x-scheme-handler/…`; `raycast://extensions/<owner>/<ext>/<command>?arguments=…` |
| Per-command hotkeys + recorder | SPEC §5.2 | `commands.hotkey {modifiers, key}` with conflict detection; Hyper via keyd/kanata, documented only |
| Single instance via D-Bus, argv forwarding | SPEC §5.1 | `toggle`, `run <id>`, deep link, `import file.rayconfig` |
| `windowPresentationMode` | SPEC §5.1 | `mouse-screen` (default), `active-screen`, `primary-screen`; stored, unused |
| Compact mode favourites row | SPEC §5.1 | `showFavoritesInCompactMode` is stored |
| Keystroke buffering | SPEC §5.1 | "won't do" in the plugin (needs a parked surface); a resident C++ daemon could do it |
| Tray (SNI) | SPEC §5.5 | Open, Settings, Notes, Quit |
| Notifications, autostart, sleep/network/power events | SPEC §5.5 | logind `PrepareForSleep`, NetworkManager, UPower |
| System Actions beyond the Omarchy menu | SPEC §8.1 System | logind, `wpctl`, MPRIS, NetworkManager, rfkill, BlueZ, power-profiles-daemon, `hyprsunset`, the freedesktop Trash spec, UDisks2 |
| System Settings panels | SPEC §8.1 | `.desktop` with `Categories=Settings` |
| Applications: Quit / Force Quit / Show in File Manager / Uninstall / `Actions=` sub-actions | SPEC §8.1 | launch under `systemd-run --user --scope`; Force Quit with SIGKILL; `pacman -Qo` + `pkexec pacman -Rns` |
| Web: Bing fallback, Open in Browser for URL queries | SPEC §8.1 | `xdg-open` |
| Clipboard: OCR, QR, Paste Sequentially, rich text, edit/rename, Save as Snippet/Quicklink, moving pins, image dimensions | SPEC §8.2 | tesseract; `addNewLine` |
| Emoji: Unicode symbols, custom keywords, moving pins, category dropdown | SPEC §8.1; CLAUDE.md Status | Raycast has 2,736 records including 822 symbols |
| Switch Theme: live preview while moving, palette swatches | CLAUDE.md Status | |
| Notes, Theme Studio, Focus, Screenshots, Calendar, Contacts, Dictionary, Translator, Dictation, Typing Practice, Confetti, Kill Process, Color Picker | SPEC §8.1, Phase 8; ref 04 §1.C | Notes: separate editor window, soft delete; Screenshots: watch the screenshots dir, OCR; Calendar/Contacts: EDS or vdirsyncer; Dictionary: dictd; Translator: LibreTranslate/Argos; Dictation: whisper.cpp; Kill Process: `/proc`; Color Picker: `hyprpicker` |
| Calculator: Color, Weather, Flight, crypto, pinned history, history detail | CLAUDE.md "Won't do" | decided 2026-10-22 |
| Packaging | SPEC §12 Phase 9 | PKGBUILD, `.desktop`, systemd user unit, `setup hyprland`, `doctor` |

---

## 3. Lessons a port must keep

Each rule is quoted briefly, with its source and the reason it exists.

1. **"No user text in argv"** (CLAUDE.md ground rule 6; SPEC §2.0 Privacy; commit 5236a6f).
   - Rule: queries, calculator questions and answers, and clipboard text go to other processes on stdin (`wl-copy` reads stdin; paste uses `wtype` with keys only).
   - Why: `/proc/<pid>/cmdline` is readable by other local users. The marketplace review enforced this.
   - The one exception is Script Command arguments `$1..$3`, because that is the interface and the script is the user's own.
2. **"omacast dirs are 0700 and store files 0600"**, created before the first write and tightened from older builds, but never broadened.
   - Why: clipboard and history are private. `tests/privacy.test.js` checks it under `umask 022`.
3. **The default-agent hand-off was removed (2026-11-02)**.
   - Why: `omarchy-agent --prompt` put the question in argv. Bring it back only if a stdin or file transport appears.
4. **"Port the root-search ranker exactly … Do not substitute fzf, nucleo or fuse.js"** (ground rule 5). Flea's typed matcher is the one approved exception, and personalisation still goes through the ranker.
   - Why: Raycast parity, plus golden tests that pin the order.
5. **Clean room; no `*.raycast.com`; no telemetry; no embedded AI** (SPEC §0).
6. **Hyprland config is Lua (0.56) and Omarchy's own files are never edited.**
   - Setup writes `~/.config/hypr/omacast.lua` and one `require` line.
   - Commands with conflicting binds are detected first and need `hl.unbind`.
7. **"Hyprland refuses focus while it holds exclusive keyboard focus"** (commit 65e95e6).
   - Rule: wait for the launcher layer to unmap or lose the keyboard before focusing another window.
   - In the plugin the wait polls `hyprctl layers` for up to 1 s.
8. **"Focus doesn't raise on Omarchy 4.5's floating workspaces"** and **minimized windows live on `special:minimized`** (commit 7562461).
   - Rule: after focus, `alter_zorder top`; move a minimized window back first, as the dock does.
9. **Window placement on Hyprland** (commits 300ff6a, ce53351, c9f17a2):
   - Set float with "on"/"off" rather than a toggle. Leaving fullscreen on a floating workspace floats the window by itself, so a toggle would tile it again.
   - A maximized window "leaves that state by name"; a bare "unset" left it maximized.
   - "Resize and move are sent twice when the size changes by an odd amount", because Hyprland resizes about the centre and rounds.
   - The hyprbars title bar and the `general:border_size` border are drawn outside the reported bounds, so place the outer frame.
   - "The window under the launcher stays the active one while it is open", so window commands need no wait. The layer stays in `hyprctl layers` while hidden, so a wait would always time out at 1 s.
10. **"Keys sent within ~40 ms of the hotkey go to the window underneath"** (CLAUDE.md Won't do).
    - Why it matters: tests must not `wtype` right after showing.
    - A resident C++ daemon could buffer keys, but the plugin declined to.
11. **"The query survives hide/show until pop-to-root. A live test must clear it first (Ctrl+U) … Pressing ↵ on a stale query once opened real browser tabs."**
12. **Keep the surface mapped** (commit c4cb76c).
    - "Each open mapped a new layer surface … the card appeared ~130 ms after the hotkey."
    - Hidden = transparent, no input region, no keyboard. Open became 5–7 ms plus one frame.
    - Reuse the root list when nothing has changed.
13. **Hide the first frame until the output's scale lands** (commit 0b3277d).
    - "Qt draws the first frame after the surface maps at scale 1 … shown stretched and soft."
14. **Colour emoji glyph cache is dropped on hide.**
    - Rule: do not prebuild off-screen rows; use `cacheBuffer: 0`, so only visible lines decode. The emoji view opens in about 70 ms.
15. **Icons and images** (commits ecd1e91, 8416c17):
    - "Key the source on whether the row has an icon", not on `visible`, which turns false on every hide.
    - Use `retainWhileLoading`.
    - Detail previews use two Images that take turns, so the pane never blanks.
16. **Footer flicker** (commit 3f13dc9): "Keep the last action until the search settles; a new selection or view still updates it."
17. **"Loading…" only after 500 ms**; it gives way to toasts and resets on hide (commit 1761972).
18. **Super+J/K need a submap** (commit c36602b).
    - Why: Hyprland handles its own Super binds first.
    - Rule: on show, dispatch `hl.dsp.submap("omacast")` with one dummy bind (`SUPER + F24`); mark omacast's own hotkeys `submap_universal`; reset on hide and on destruction.
    - Inside the submap, Omarchy's universal Super+V / Super+Backspace are handled by the launcher itself.
19. **Glassy blur**: `layer_rule { blur = true, ignore_alpha = 0.3 }` and card alpha ≤ 0.65; the toggle file is read on every show (commit 1b9dc59).
20. **Theme tokens and radius**:
    - Use `Commons.Color.menu.*` (Omarchy's menu palette).
    - "Follow Omarchy's corner radius instead of forcing rounded corners" (commit 2019a5b): `decoration:rounding = 0` must give square corners.
21. **Input-method text** (commit 2a9e706): "The launcher's key catcher was a plain Item, which ignores input-method commits." Use a text input that accepts IME commits.
22. **Paste into terminals** (commit e77de27): "Shift+Insert pastes the primary selection in Alacritty, Kitty and Ghostty". Send Ctrl+Shift+V to terminal classes (list in §1.13).
23. **Omarchy menu guard refresh**: "retain valid results on failed or partial refreshes". Publish only a complete refresh (commit 1761972).
    - Compile the guard script with Omarchy's own `MenuModel.js` when importable, so semantics stay identical; otherwise use the fallback.
24. **The wl-paste watcher must be reaped and restarted.**
    - It runs under `setpriv --pdeathsig TERM`, is killed on reload, and is restarted 2 s after it dies.
    - The first line after start is marked `initial`, so a stale clipboard is not counted again.
    - Copies by omacast itself within 5 s (same hash) do not count.
25. **Password managers**: skip `x-kde-passwordManagerHint` offers, `CLIPBOARD_STATE != data`, and the apps listed in `clipboardDisabledApplications`.
26. **Crisp logo** (commits fcddc2c, a902706): snap glyph sizes to multiples of 15 device px using `window.devicePixelRatio`, because `Screen.devicePixelRatio` reports 1 in layer windows; render natively so FreeType hints the strokes.
27. **PlainText for dynamic text**, so clipboard or menu text cannot inject rich text.
28. **Missing imports are silent** (commit 130abe7). A missing `import Quickshell.Hyprland` was "a ReferenceError only when the binding runs" and the window stayed transparent.
    - Remedy in omacast: a test checks imports, and doctor reads the shell log.
    - Lesson for C++/QML: fail tests on QML warnings.
29. **A bare number or word never yields a calculator row**, because that section takes ↵ (`evaluate` returns null when no operation happened; queries over 200 characters are ignored).
30. **Trig takes radians unless given `°`/`deg`** [D].
31. **Performance targets measured** (CLAUDE.md, `tests/smoke.sh`):

    | Measure | Value |
    |---|---|
    | show → mapped | 59–66 ms |
    | hide | 24–42 ms |
    | open with the surface kept mapped | 5–7 ms plus a frame |
    | emoji view | ~70 ms |
    | guard script | ~40 ms |
    | zone offsets | ~40 ms |
    | flea search median | 42.8–45.3 ms → about 7.7 ms |

32. **Test practice**:
    - `node --test tests/*.test.js`
    - golden ranker and window-geometry tables
    - menu compatibility against both Omarchy menu versions (v4.0.0 top-level `style`, v4.5.0-rc2 `appearance`)
    - privacy under umask 022
    - doctor against stand-in binaries
    - the smoke test times the keyboard-interactivity handoff, reading `interactivity` or `keyboardInteractivity` because Hyprland 0.56.2 renamed the field

---

## 4. Logic worth porting closely

All `core/*.js` files are pure ES5 with no Qt dependency. Each can become a C++17 module with no QML, tested with Qt Test (or Catch2) offscreen, reusing the JS tests' golden tables as data.

| File | Lines | What it does | C++ mapping |
|---|---|---|---|
| `core/Ranker.js` | 541 | Raycast root-search ranker (ref 02 §4.2–4.6) | `ranker.{h,cpp}`; work on `QString` normalised with `QString::normalized(NormalizationForm_D)` minus combining marks plus the TRANSLIT map; DP over `std::vector<float>`; comparators as `std::stable_sort` lambdas. Port the golden tests first |
| `core/Frecency.js` | 54 | decay scores and learned search terms | header-only; `std::exp`, `std::log`; seconds as `double` |
| `core/RootSearch.js` | 535 | candidates, sections, actions, About rows, `findAppWindow`, built-ins | `RootSearch` class plus a `Candidate` struct and an `Action` struct; the outcome protocol becomes `std::variant<Close, Push, Toast, Confirm>` or a `QVariantMap` |
| `core/Calculator.js` | 1409 | Soulver-style evaluator: units, currencies, dates, zones, bases | recursive-descent parser in C++; zones through `QTimeZone` (IANA, so no bash `printf %z` loop); dates through `QDateTime`; locale clock through `QLocale` |
| `core/WindowManagement.js` | 332 | 52 commands → dispatches | pure `Rect target(cmd, window, monitor, cfg)`; talk to Hyprland over its socket (`$XDG_RUNTIME_DIR/hypr/$HYPRLAND_INSTANCE_SIGNATURE/.socket.sock`, `j/…` requests) instead of spawning `hyprctl` |
| `core/ClipboardHistory.js` | 296 | categorise, dedupe, prune, search, sections | pure logic; capture through `wl-paste --watch` (QProcess) at first, later a native `ext-data-control-v1` / `zwlr_data_control` client |
| `core/OmarchyMenu.js` | 228 | read Omarchy's `omarchy-menu.jsonc`, merge the user's file, guards, providers | JSONC strip + `QJsonDocument`; guards as one bash script run through `QProcess` (8 parallel groups) |
| `core/Emoji.js` | 186 | emoji rows, keyword merge, match score, skin tones | small; bundle `data/emoji.json` as a Qt resource |
| `core/Schema.js` | 167 | config defaults, validation, store schemas | `QJsonObject` defaults + validation |
| `core/ScriptCommands.js` | 157 | `@raycast.*` header parse, args, modes | `QRegularExpression` + `QProcess` |
| `core/Rpc.js` | 101 | method registry, `{ok,data,error}` | becomes the daemon's IPC dispatch (local socket, NDJSON) |
| `core/Paths.js` | 95 | XDG paths, setup script | `QStandardPaths` cannot express "absolute-only override", so read the env vars directly; `mkdir` + `chmod` with `::umask(077)` |
| `core/Migrate.js` | 73 | store migrations | |
| `core/Themes.js` | 56 | parse theme rows | |
| `core/FleaSearch.js` | 45 | client for the helper | link the matcher in-process instead |
| `core/Rows.js` | 20 | in-place ListModel update | a `QAbstractListModel` with `dataChanged` / minimal insert/remove |
| `search/src/{engine,backend/searchmatch,searchtypo,searchascii,searchbits,protocol}.rs` | 277+233+219+55+23+160 | Flea tiers | port to C++ (~800 lines) and drop the process and NDJSON, or keep it as a helper. Port with the MIT notice |

### 4.1 Frecency (`core/Frecency.js`, 54 lines)
- `λ = ln 2 / 10` (10-day half-life).
- `score(t) = max(1, exp(min(709.78, λ·(anchor − t)/86400)))`.
- A visit computes `s = score(now)` and sets `anchor = now + 86400·ln(s + 100)/λ` (the score goes up by 100).
- Learned search terms:
  - window 1,468,800,000 ms (17 days)
  - at most 20 terms per item, each `{term, at}`
  - a term matches if it is equal, is a prefix, or "overbounds" by 1–3 characters
- `searchHistory`: the last 20 queries.
- C++: about 40 lines.

### 4.2 Ranker (`core/Ranker.js`, 541 lines; ref 02 §4.2–4.6)
- Separators `"\t\n -./()[]"`.
- Fuzzy DP: first column 4, word start 3, otherwise 2, a separator match 1, −1 per jump. A quick precheck runs when u > 2.
- Sensitivity thresholds, where n = query length and `skipped` = separators skipped:
  - low: any match
  - medium: `≥ 1.5·(n − skipped − 2) + 4`
  - high: `> 2·(n − skipped)`
- Alias match: exact or prefix (exact goes to the top).
- Whole-word boost to `4 + (q − 1)·2 + 0.5` for queries of 3+ characters.
- Four buckets, with `comparePlain` and `compareMatched` tie-break chains (frecency, type priority, title) as in ref 02 §4.5.
- TRANSLIT map plus NFD accent stripping; `boostedTerms`.
- Flea integration constants: `FLEA_EXACT 5e6`, `FLEA_PREFIX 4e6`, `FLEA_WORD 3.5e6`.
  - The shorter title wins prefix/word ties after frecency.
  - Keyword scores break ties only when no title or subtitle matched.
- Port line by line and keep `tests/ranker*.test.js` as golden data.

### 4.3 Flea matcher (`search/`, Rust)
- Tiers:

  | Tier | Score |
  |---|---|
  | EXACT | 5,000,000 |
  | PREFIX | 4,000,000 |
  | WORD | 3,500,000 |
  | ALIGNED | 3,000,000 |
  | NAME | 2,000,000 ± 100,000 (DP: run bonus 8, boundary 6, basename 4, −1 per gap) |
  | TYPO | 1,000,000 − 1000·distance |

- Edit budget:
  - 1 edit at 4 or more alphanumeric characters
  - 2 edits at 8 or more
  - 0 if the query starts with a non-alphanumeric character
- Shadow typos ≤ 992,000 are dropped. High sensitivity drops anything below 1,900,000.
- Protocol (NDJSON on stdin/stdout):
  - load: `{id, entries}` → `{id, loaded}`
  - search: `{id, query, sensitivity}` → `{id, hits:[{index, title, alternate, subtitle, keyword}]}`
- Limits:
  - 20,000 entries
  - 1024 fields
  - 16,384 bytes per field
  - 256-character query
  - 8 MiB per line
  - a 1 s timeout falls back to the built-in matcher
- In a resident C++ daemon there is no reason for a second process. Port `searchmatch.rs` + `searchtypo.rs` + `searchascii.rs` + `searchbits.rs` (bitset ASCII prefilter) to C++.

### 4.4 Calculator (`core/Calculator.js`, 1409 lines)
- Lexer token kinds:
  - number with comma grouping
  - `0x`/`0b`/`0o`
  - date and time (am/pm, `HH:MM`)
  - currency symbol or code (30 codes; symbols `$ € £ ¥ ₹ ₩ ₺ ₪`)
  - `°C`/`°F`
  - operators `** -> → × ÷ − ² ³ √`
- Grammar: `parseStatement → parseExpr → parseMul → parseUnary → parsePower → parsePostfix → parsePrimary`.
- Dimensions are vectors over `L M T K I D A C P`. About 250 units with SI prefixes, plus `NUMBER_ONLY_UNITS`.
- Constants `pi tau e phi`, plus a function list.
- Natural-language forms:
  - percentages: `of` / `off` / `on` / `as a % of`
  - `days until <holiday>`, holidays, `since`
  - `ago`, `from now`, `after` / `before`
  - mixed units (`5 ft 3 in`)
  - `5k`
  - work time (work week = 5 × `workHoursPerDay`)
  - `unix …` (≥ 1e11 means ms)
  - `time in <place>`, using about 150 PLACES → IANA zones
  - bases: hex / bin / oct / dec / sci
- Output:
  - `trimNumber` to 12 significant digits
  - measures to 4 decimals
  - currency decimals
  - number-word captions
- Returns null when no operation happened; ignores queries over 200 characters.
- `services/CalculatorData.qml` (125 lines) supplies the currency rates and zone offsets.
- C++: same structure. `QTimeZone` replaces the offsets script. Keep `tests/calculator*.test.js` as a table of input → output.

### 4.5 WindowManagement (`core/WindowManagement.js`, 332 lines; `services/WindowManager.qml`, 97)
- Work area:
  - start from the logical monitor size (mode / scale, with width and height swapped when the transform is odd)
  - subtract `reserved [l, t, r, b]`
  - subtract `screenGap`
- Edges are rounded to integers; an inner edge (not on the work-area border) gives up `windowGap/2`.
- Special shapes:
  - almost: 90%
  - reasonable: 60%, capped at 1024×900
  - center: keep the size
  - width / height: maximise one axis
  - halves: cycle ½ → ⅔ → ⅓
  - move-*: keep the size and centre the other axis
- Outer frame = reported bounds + hyprbars bar height (from `getoption`) + `border_size`.
- Dispatch order: float on → resize → move. Send twice unless the size change is even on both axes.
- Lua dispatchers first: `hl.dsp.window.float/resize/move/fullscreen`. Classic fallback: `setfloating`/`settiled`, `resizewindowpixel exact …`, `movewindowpixel exact …`, `fullscreenstate 0 0`.
- Restore memory: per address, capped at 200.
- C++: geometry as pure functions with a golden table; dispatch over the Hyprland socket.

### 4.6 ClipboardHistory (`core/ClipboardHistory.js`, 296 lines; `services/ClipboardWatcher.qml`, 110)
- Categories:
  - image MIME → `image`
  - `file://` uri-list → `file`, plus `image` if the file is an image
  - `mailto:` → `link` + `email`
  - a URL with a scheme → `link`
  - hex / `rgb()` / `rgba()` colour → `color`
  - otherwise `text`
- Primary category order: email, color, image, file, link, text.
- Dedupe by MD5. A repeat bumps `copyCount`, `updatedAt` and source, and moves the entry to the top. Self-copies within 5 s do not count.
- Retention:
  - days `{P1D:1, P1W:7, P1M:30, P3M:91, P6M:182, P1Y:365, unlimited:0}`
  - plus a cap of 1000 unpinned entries
  - orphaned files are deleted, but only inside the clipboard dir
- Search covers the first 8192 characters plus the source name.
- Capture script:
  - prefers `image/(png|jpeg|webp|gif|bmp)`
  - keeps `text/uri-list` for files
  - sends blobs of 30720 bytes or more to files
  - prints one JSON line per copy
- Source app: `ToplevelManager.activeToplevel` + `DesktopEntries.heuristicLookup`. A C++ port can use Hyprland `activewindow` or `wlr-foreign-toplevel`.

### 4.7 OmarchyMenu (`core/OmarchyMenu.js`, 228 lines; `services/OmarchyMenuSource.qml`, 206)
- Read Omarchy's `omarchy-menu.jsonc` in place.
- Strip `//` comment lines and trailing commas.
- Items come from `items` or the root object. Fields: `kind` (action / link / menu), `icon`, `iconFont`, `label`, `title`, `description`, `action`, `target`, `provider`, `aliases`, `when`, `checked`, `disabled`.
- The parent comes from the dotted id.
- The user file `~/.config/omarchy/extensions/omarchy-menu.jsonc` overrides non-default fields only.
- Guards:
  - one bash line per guard, printing `id:w|c|d:0|1`
  - split into 8 groups run in parallel
  - publish only a complete result
- PROVIDERS: kernels, fonts, power-profiles. An unknown provider opens in the stock menu.
- `summonAction` regex: a bare `omarchy-shell shell summon X 'payload'` is run in-process. A standalone app would call `omarchy-shell` over IPC instead.
- Fixtures cover v4.0.0 and v4.5.0-rc2.

### 4.8 Emoji (`core/Emoji.js`, 186 lines)
- Rows are `[symbol, name, groupIdx, toneable]`. Keywords are merged from Omarchy's `shell/plugins/emojis/emojis.json` (`[{e, k}]`).
- `matchScore` (additive):
  - whole word in the name: 4
  - whole word in the keywords: 3
  - prefix in the name: 2
  - prefix in the keywords: 1
  - exact name: +10
- TONES: none, light, medium-light, medium, medium-dark, dark. The modifier U+1F3FB–1F3FF is inserted after the first code point.
- `RECENT_LIMIT` 16, `COLUMNS` 8.
- `bin/build-emoji` builds the data from `emoji-test.txt`.

### 4.9 ScriptCommands (`core/ScriptCommands.js`, 157 lines; runner 40, source 45)
- Header regex: `^(?:#|REM|::|\/{2})\s*@raycast\.(\w+)\s+(.*)$`; keys are case-insensitive.
- Modes:
  - `fullOutput` (also `full-output`), `compact`, `silent`, `inline`
  - `inline` without `refreshTime` becomes `compact`
  - `fullOutput` and `inline` currently run as `compact`
- Up to 3 arguments of type text, password or dropdown, with `optional` and `percentEncoded`.
- `packageName` defaults to the title-cased folder name.
- Icon: an emoji of ≤ 8 characters, otherwise a terminal glyph.
- Run: `bash -lc 'cd -- "$1"; shift; exec "$@" </dev/null 2>&1'`. The result is the last non-empty line with ANSI stripped, read after both exit and EOF.
- Scan:
  - executable files only
  - 0 < size ≤ 2 MB
  - no `.template.` files
  - read the first 60 lines
- C++: `QProcess` with merged channels.

### 4.10 AppFocuser and findAppWindow
- See §1.2.
- C++: Hyprland socket `j/clients`, then dispatch `focuswindow address:…` and `alterzorder top`.
- As a standalone layer-shell app, release the keyboard (or unmap) before focusing.

### 4.11 Stores (`services/JsonStore.qml`, 116 lines; `core/Schema.js`, `core/Migrate.js`)
- `QSaveFile` (atomic), file mode 0600, 250 ms debounce `QTimer`.
- Read-only on a parse error or a newer `schemaVersion`.
- Keep the same JSON shapes, so omacast data can be imported.

---

## 5. Licensing and attribution

| Item | License / holder | Port obligation |
|---|---|---|
| omacast (all code, `ui/logo.svg`) | MIT, "Copyright (c) 2026 typecraft and omacast contributors" (`LICENSE`) | a translated port must keep this copyright and permission notice (for example in `LICENSE` or `NOTICE` / `THIRD_PARTY`) |
| Flea matcher (`search/`) | MIT, (c) 2026 GM, from github.com/thisisgm/flea, base commit `7c866397b`; license SHA-256 recorded in `search/PROVENANCE.md`; `search/LICENSE` | if `searchmatch`/`searchtypo` are ported, keep Flea's MIT notice as well |
| `data/emoji.json` | built from Unicode `emoji-test.txt` 17.0: Unicode License v3 | keep the Unicode notice if it is bundled |
| Emoji keywords (`shell/plugins/emojis/emojis.json`), `omarchy-menu.jsonc`, `MenuModel.js` guard compiler | Omarchy, MIT (c) David Heinemeier Hansson | omacast reads them in place, so nothing is bundled; do the same, or add the notice if bundling |
| Currency rates | ECB data via api.frankfurter.dev | attribution only; no key |
| Site (`site/`) | `symbols.woff2` is a subset of JetBrainsMono Nerd Font (OFL 1.1, "Copyright 2020 The JetBrains Mono Project Authors"); the Cartridge font is licensed and not committed | not needed for the app |
| Clean-room rule | no code or assets from Raycast.app; Raycast command names and theme hex values are used as data and behaviour | keep: re-derive behaviour from the spec and omacast, never from Raycast binaries |

The spec docs (`SPEC.md`, `reference/*.md`) are part of the MIT repo, so quoting or adapting them carries the same MIT notice.
