# Omago: instructions for coding agents

Omago is a native launcher and command palette for Omarchy, written in C++17 and Qt 6 Quick. It is a native port of [omacast](https://github.com/typecraft-dev/oma-cast), a Raycast-style launcher that runs as a QML plugin inside omarchy-shell. It also brings over what worked in the earlier, Tuna-style Omago, and adds features from other launchers that make sense on Hyprland.

The user writes in German. **Reply to the user in German.** Code, comments, commit messages, the README and the docs are written in English.

## Read first

| File | What it holds |
|---|---|
| `docs/SPEC.md` | What Omago is, its principles and architecture, and the feature catalog with a priority for each feature |
| `docs/ROADMAP.md` | The phases in order, with acceptance criteria. Work on the first phase that is not done, and tick its boxes as they are finished |
| `docs/research/omacast.md` | omacast in detail: every feature, key, config key and store; 32 lessons a port must keep; the algorithms to port, with line counts |
| `docs/research/launchers.md` | What tinycast, Vicinae, Raycast, Alfred, Walker, Albert, PowerToys and Spotlight do, and candidate features A1–H4 with effort and recommendation |

Building an Omarchy app follows the skill **omarchy-make-app** (`~/.claude/skills/omarchy-make-app/`, the same as `/usr/share/omarchy/default/agents/skills/omarchy-make-app/`). It is binding here: theme and language followed live, `qsTr`/`tr` everywhere with catalogs in `src/i18n/`, `theme.radius` corners, keyboard first, `QSaveFile` for writes, no polling, and the test and look loop. Read it before changing the window.

## Reference code (read-only)

- **omacast:** `~/.config/omarchy/plugins/typecraft.omacast`, a git checkout of the upstream repository, MIT. Port from it, and keep its tests' golden tables as test data. **Never run it**: not its `bin/omacast` CLI, not `omarchy-shell`, not its smoke test. Since M2 (2026-12-22) Omago has all of its keys (Alt+Space, the `CTRL + ALT` window commands, Ctrl+Alt+H), and its shell plugin is disabled at the user's request; never enable it again unasked.
- **The Tuna-style Omago:** branch `tuna` (tag `v0.1.0-tuna`), checked out in `~/Work/omago-tuna`. Its modules are tested C++ that can be reused: `ipc` (daemon and client over a local socket), `platform` (a `Platform` interface with a `FakePlatform` in `tests/support.h`), `calc` (currencies from the ECB, time zones, colours), `windowlayout`, `theme` and `translator`, `config` (TOML through tomlplusplus), `demo` (the made-up desktop behind `--demo`) and `main.cpp`'s client commands, which answer without creating a `QGuiApplication`. Copy and adapt; never commit to that branch or edit that worktree.
- **tinycast, Vicinae, Walker, Ulauncher, Anyrun, Sherlock, espanso and Albert are copyleft or source-available: ideas only, never their code.** Raycast's `raycast/extensions` and `raycast/script-commands` repositories and PowerToys are MIT and may be adapted with their notice. `docs/research/launchers.md` §4 has the table.

## Ground rules

1. **No user text in another process's arguments.** Queries, clipboard text, calculator questions and answers, and snippet text go to other processes on stdin or through files that only the user can read. `/proc/<pid>/cmdline` is readable by every local user. The only exception is a script command's own arguments.
2. **Private files.** Omago's directories are `0700` and its stores `0600`, made so before the first write. Modes are only ever tightened.
3. **No telemetry, and no network access the user didn't ask for.** Currency rates are fetched only when a conversion is typed, and can be turned off.
4. **Never edit Omarchy's files.** Read `omarchy-menu.jsonc`, themes and emoji keywords in place. Omago never changes the user's Hyprland or Omarchy config by itself; a future `omago setup hyprland` writes only its own file, after showing the plan and asking.
5. **Ranking is a port, not a replacement.** Port omacast's ranker (`core/Ranker.js`) and Flea's typed matcher with their golden tests. Don't substitute another fuzzy matcher.
6. **Plain files for what the user writes.** Config, aliases, favourites, quicklinks, snippets and scripts live under `~/.config/omago` as files that can be versioned. What the app learns or records (frecency, history, the clipboard) lives under `~/.local/share/omago` and must never land in `~/.config`.
7. **React to events, never poll.** Watch files with `QFileSystemWatcher` and Hyprland through its event socket.
8. **Attribution.** Code translated from omacast keeps its MIT notice in `LICENSE`. Flea's notice is added when its matcher is ported, and Unicode's when emoji data is bundled.

## The user's desktop

- **Never look at the real desktop.** No screenshots of it, and no reading the user's clipboard, files or windows to check something. Every look goes through `--demo`, a made-up desktop.
- **Never start the app's window from the shell**; it never returns. Look at it with `omarchy agent look app [--keys …] [--language …] [--theme …] --out <file> -- ./build/omago --demo`, and `mkdir -p` the output folder first.
- **Never move, close or focus the user's real windows** to try something. Check dispatchers with a made-up address such as `address:0xdeadbeef00`.
- **Never start the daemon from the agent's shell.** It would live as a child of that shell. Start it through Hyprland: `hyprctl dispatch 'hl.dsp.exec_cmd("uwsm-app -- omago daemon")'`.
- **`ALT + SPACE` runs `omago toggle`, and autostart runs `omago daemon`** (both in the user's `~/.config/hypr`). They reach the new Omago, installed in `~/.local` after Phase 0 at the user's request (2026-12-21, ahead of milestone M1); the Tuna-style binary and its desktop file are kept in `~/.local/lib/omago-tuna/` for going back. Keep `omago toggle`, `omago show`, `omago hide`, `omago daemon` and `omago quit` working, so the binding keeps working. Since M2 the `CTRL + ALT` keys run `omago toggle clipboard` and `omago run builtin:window-management.<id>` (`maximizeAlmost`, `firstTwoThird`, `lastThird`, `leftHalf`, `rightHalf`, `maximize`, `reasonableSize`, `centerThreeFourth`, `restore`): never rename those ids. Since 2026-12-25 `CTRL + ALT + X` runs `omago selection`, the key the user chose.
- **Reinstall only with `bin/test` green, at the end of a phase or when the user asks**, since it replaces the user's live launcher: `cmake --install build --prefix ~/.local`, `omago quit`, then start the daemon through Hyprland as below and check `omago call ping`.
- Editing anything under `~/.config/hypr` happens only when the user asks, through the omarchy skill: back up first, then `hyprctl reload` and `hyprctl configerrors`.
- Don't mute crash notifications (`omarchy-crash-mute`) unless asked.

## Working loop

1. `bin/build`, then `bin/test` (offscreen; arguments go to `ctest`, so `bin/test -V` shows each test function). Keep the build free of warnings.
2. `/usr/lib/qt6/bin/qmllint --unqualified disable src/*.qml` after every QML change. Its only accepted warning is `Member "layoutDirection" not found on type "QQmlApplication"`.
3. Look at every window change with `omarchy agent look app … --demo`: the user's theme, `--theme catppuccin-latte`, `--language da` and `--language de`, and `--language ar` for right to left. Open every view and popup with `--keys`.
4. Tests never touch the real desktop. They go through the `Platform` interface and its fake, a fake Hyprland socket, and temporary directories.
5. Strings: `tr()` / `qsTr()`, with `en.json`, `de.json` and `da.json` kept in step. Edit the catalogs with a script: load the JSON, add the keys, sort them, write with `indent=2` and `ensure_ascii=False`.
6. Commit with a short imperative message, and end every commit message with the trailer `Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>`. Push to `origin main` and check that CI turns green (`gh run list --limit 1`, `gh run watch`).
7. After a phase: tick its boxes in `docs/ROADMAP.md` and update the README's feature list. Give the user a short report in German: what works, how to try it, and what is next.

## Code conventions learned so far

- `src/` stays flat, as a static library `omago_core`; CMake picks up new files and every `tests/*_tests.cpp` by itself. Files named `*_main.cpp` are program entry points and stay out of it.
- Two programs: `omago`, the client (`src/client.*`, built as `omago_client`), links QtCore and nothing else, so a key binding starts in about 3 ms; a test reads its `NEEDED` libraries. `omago-daemon` is the window. Anything that needs QtGui or more belongs in the daemon. What the client runs itself (`doctor`, `hyprsetup`, `paths`) is listed in `omago_client_sources` in `CMakeLists.txt`, which keeps it out of the core's glob; the core links the client library, so the daemon and tests have it too.
- `--demo` runs its own daemon on `omago-demo.sock`, so it never reaches the real one. `bin/measure-open` times shows of that demo daemon on the running Hyprland (it starts it through Hyprland and quits it after); `OMAGO_SURFACE=remap` makes the daemon remap on every show, for comparison.
- A test that waits for a detached process to end counts a zombie as ended: in CI's container PID 1 never reaps it. `unshare -r -f -p --mount-proc build/<name>_tests` reproduces that locally.
- The window tests run offscreen with two named screens, `DP-1` and `HDMI-A-1` (an offscreen config file set in their `main`), and a fake Hyprland socket.
- Aggregate structs with new fields get default member initializers (`QString color = {};`), or `-Wmissing-field-initializers` fires.
- No defaulted `operator==`.
- Derive prefix lengths from the prefix (`prefix.size()`), never hard-code them.
- In tests, take the last call with a helper that returns an empty value (`lastStarted()`), never `constLast()` on a list that may be empty; a test that expected a call should fail, not crash.
- moc can't read raw string literals that contain a lone `"`. Write such strings as ordinary escaped literals.
- Nerd Font glyphs (private use, U+E000–U+F8FF) get lost when source is written through some tools: write them as `\uXXXX` escapes in C++ (`QStringLiteral(u"\uf023")`) and check the bytes when a glyph shows as a letter.
- Tables of texts in C++ (units, currencies, places) mark each literal with `QT_TR_NOOP("…")`, or `QT_TR_N_NOOP("…")` for a counted one whose catalog entry has `one` and `other`, and translate it where it is shown; the catalog test reads both macros.
- `unix` is a predefined macro under `gnu++17`: never name a field or variable `unix`.
- The calculator's grammar is English and stays so; only its display follows the language. `Result::copy` stays in the grammar's own words, so an answer can be calculated with again.
- C++ outside a `QObject` translates through a `struct Text { Q_DECLARE_TR_FUNCTIONS(Name) };` and `Text::tr("…")` literals; the catalog test only sees literals, so never `tr(variable)`.
- Right to left: a `Text` or `TextInput` that should start where the language starts sets `horizontalAlignment: Text.AlignLeft` explicitly (unset, it follows its own text's script). `LayoutMirroring.enabled: false` also unmirrors the item's own anchors, so put it on an inner item, as `KeyHint` does.
- The result list keeps `cacheBuffer: 0`: delegates made ahead in the background are cancelled half made when a query shortens the list, and Qt warns.
- Anything a row does goes through `Backend::perform`, which answers with an `Outcome` (close with a HUD, push a view, toast, confirm); the launcher applies it. Text the user typed reaches a browser only through a 0600 redirect page in `$XDG_RUNTIME_DIR/omago`.
- The window tests run the real backend over `Demo::populate` in a temp folder, with the menu's catalogs pointed at an empty folder and `Demo::output` answering the menu's guards; `FakeHyprland` needs its folder to exist.
- Another program's SQLite database (a browser's) is only ever read from a private copy, with its `-wal`, in a `QTemporaryDir` under `$XDG_RUNTIME_DIR/omago`, through a uniquely named `QSqlDatabase` connection opened and removed in the thread that reads it. Test fixtures for them come from `Demo::writeChromium` and `Demo::writeFirefox`, never from a real profile.
- Actions every row shares (favourites, alias, ranking, disable) fall through to `Backend::perform`'s common handlers; a kind's own handler (`snippetAction`, `quicklinkAction`) only gets its own actions.
- A form (the `snippet-form` view) keeps its fields in the launcher's frame, so a hide or a pop to root leaves a draft that comes back, and only an explicit Esc asks before discarding. A `TextEdit` takes ↵, ↑ and ↓ before the window's `Shortcut`s do, so while a question or the overview is up over a form, the keyboard moves to `keySink`.
- The `omago` submap is entered only while Super is held (`Submap::watch`); entered for the whole show, it leaves every other binding dead, the Print key included.
- Files are found through Omago's own index (`FileIndex`, `~/.cache/omago/files.idx`), never `plocate` or `locate`, whose query goes on the command line. The demo has its own `recently-used.xbel` and `mimeapps.list` (`Demo::Files`), so Recent Files and Open With never read the user's.
- Icons go through Qt's own theme loader: `Icons` sets the theme name the desktop gives, since Omarchy's platform theme (qtengine) blows a theme's 16 px picture up instead of drawing its SVG. An icon shown larger than a row's asks `icons.source(name, side)`, which gives it an address of its own; Qt keeps one picture per address.
- To see what the app logs in a look, put `QT_FORCE_STDERR_LOGGING=1` before `omarchy agent look app`; never wrap the program in `env`, as the harness only drives a binary that carries its hook.
- `omarchy agent look app --after N` counts seconds, not milliseconds.
- A raw string that holds `)"` needs a delimiter: `R"json(…)json"`.
- `RootSearch::kindSections` ranks or sorts by title; a view that must keep a list's own order (Omarchy's device lists, the config's hosts) builds its section itself for an empty query.
- A row shows as a card (calculator, translation) through `Row::calculator`, set in `Launcher` from the candidate's kind; rows of a view's untitled section have no header, so they start at row 0, while a root section's header takes row 0.
- A counted string's key is its English plural (`tr("%n minutes", "", n)`), with `one` and `other` in `en.json`; the backend tests have no translator, so they assert plural forms other than one.
- Desktop notifications go through `Platform::notify` (D-Bus), never `notify-send` or `omarchy-notification-send` with the text in arguments. Reminders keep Omarchy's unit names and message folder, so Omarchy's bar and `omarchy reminder show` count them; only the unit's name is ever an argument.
- Omarchy's floating terminal (`omarchy-launch-floating-terminal-with-presentation`) runs its argument as a line of bash: only a name that passes `Packages::validName` goes in.
- A list of thousands (packages) is searched through a `RootSearch::Index`, from two letters on, with the `high` sensitivity and only word-aligned description hits; the ranker then orders the hits it was given (`fleaHits`).
- The client tests run without `DBUS_SESSION_BUS_ADDRESS`, so no daemon they start can reach the real desktop's notifications; stand-ins in their `bin` note what Omarchy's commands were asked.
- Another program's plain files (Omarchy's local model `status.json` and its key file) are read in place, never copied or changed; only SQLite databases need the private copy.
- A Markdown `Text` (`textFormat: Text.MarkdownText`) spaces its paragraphs from the font's point size: give it `font.pointSize`, not `pixelSize`, or the gaps come out at the default size.
- `RootSearch::kindSections` keeps only rows of the kind it is given; a section that mixes kinds is built by hand.
- Never range-for over a member of a temporary (`for (row : sections(...).constLast().rows)`): the temporary is gone before the loop runs. Keep the list in a local first.
- A request to curl goes in its config on standard input, so in tests the JSON body arrives escaped twice; read it back with `sentBody()`.
- A kind's own handler in `Backend::perform` is guarded with `&& !shared`, or the common actions (favourites, alias, disable, Copy Deeplink) fail on its rows with "Unknown action".
- Ctrl+Shift+C runs the action whose shortcut says "Ctrl Shift C", else the first `copy-*` that isn't Copy Deeplink; a kind whose main copy isn't ↵ gives that action the shortcut.
- A secret goes to `wl-copy --foreground --sensitive` on standard input as a `Platform::stream`, which is stopped after `clear_after` seconds while it is still the latest copy; never `Backend::copy` (its wl-copy returns at once) and never a later `wl-copy --clear`, which would take away whatever the user copied since.
- Bitwarden gets its session and master password through `IFS= read -r` in a `bash -c` wrapper on standard input, exported only inside that shell; neither is ever an argument or in Omago's own environment.
- The window tests' `respond` answers only bash and the theme switcher; a test that needs another demo program (rbw) sets its own from `Demo::output`.
- A new setting in `Config::parse` goes into `src/config-example.toml` too, commented out at its default with a line on what it does; the config test uncomments the example and fails on a setting it lacks or a default that differs.
- `QLocale::c()` doesn't group digits; English text for the terminal that needs "12,345" uses `QLocale(QLocale::English)`.
- Hyprland's Lua binds show in `j/binds` without their command (`arg` is an id), so what a key runs is read from the config files (`HyprSetup::scan`), and only the submap is asked of Hyprland live.
- `omago setup hyprland` is tried only with `HOME` pointing at a made-up folder and `HYPRLAND_INSTANCE_SIGNATURE` unset, so it can't reload the real Hyprland; `omago doctor` only reads, and may run on the real machine.
