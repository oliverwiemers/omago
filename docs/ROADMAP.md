# Omago: roadmap

Work through the phases in order. A phase is done when its boxes are ticked, `bin/test` is green locally and in CI, the looks in `CLAUDE.md` have been checked, and the user has had a short report in German. Feature details are in `docs/SPEC.md` §5; how omacast does each thing is in `docs/research/omacast.md`.

Two milestones change the user's desktop. Each needs the user's go-ahead before anything under `~/.config/hypr` changes:

- **M1, after Phase 2:** the new Omago replaces the Tuna-style one on `ALT + SPACE` (`cmake --install build --prefix ~/.local`, then `omago quit` and a restart through Hyprland). The binding and autostart stay as they are.
- **M2, after Phase 4:** Omago covers everything omacast does. With the user's approval, the `CTRL + ALT` window bindings and the clipboard binding move from omacast to `omago run …` / `omago toggle clipboard`, and omacast's data is imported.

## Phase 0: Foundation

Turn the starter counter into the shell of the launcher.

- [x] Daemon and client from the Tuna version: `omago [toggle]`, `show`, `hide`, `daemon`, `quit`, `--version`, `--help`; the client never creates a `QGuiApplication` and starts the daemon when none answers.
- [x] Layer-shell window (namespace `omago`) kept mapped while hidden; content hidden until the scale has landed; shown on the focused monitor; measured from the client call to the first frame (target: under 50 ms, with the surface kept mapped).
- [x] Keys typed between the hotkey and the first frame land in the search field.
- [x] Card layout: header with the search field, list area, footer with the primary action and "Actions Ctrl K"; Omarchy theme, radius, text size and language followed live; catalogs `en`, `de`, `da`.
- [x] `Platform` interface with a fake for tests; Hyprland socket and event-socket client with a fake socket in tests.
- [x] Stores: versioned JSON with `QSaveFile`, `0700` / `0600` created before the first write (test under `umask 022`), read-only on an unreadable or newer file. `config.toml` reader that reports mistakes with their line.
- [x] `--demo`: a made-up desktop (apps, windows, monitors) for looks, never the user's.
- [x] CI green; README describes the plan honestly ("in development").

Measured with `bin/measure-open` (20 shows each): kept mapped, 0.7 ms from the client's `main()` to the first frame handed to Hyprland, 3.8 ms counting the client's process start; remapped on every show the same within 0.1 ms, but Hyprland then fades the new layer in over 140–320 ms on Omarchy's defaults. LayerShellQt does change keyboard interactivity on a mapped surface (SPEC §7, question 3), so the surface stays mapped.

## Phase 1: Root search, apps and the Omarchy menu

- [x] Port omacast's ranker and Flea's typed matcher with their golden tables as Qt Test data; frecency with learned search terms and search history (`frecency.json`).
- [x] Apps from desktop entries, minus hidden ones; launch through Omarchy's launcher; desktop actions as rows.
- [x] ↵ focuses the open window (desktop id, `StartupWMClass`, web-app URL; from `special:minimized`; raised with `alterzorder top`) after Omago's layer has released the keyboard; Shift+↵ opens a new one.
- [x] Omarchy menu: parse `omarchy-menu.jsonc` plus the user's overrides, breadcrumbs, guards run in parallel and published only when complete, live ✓, providers, submenus pushed in place, Open in Omarchy Menu; fixtures for Omarchy v4.0.0 and v4.5.0-rc2 from omacast.
- [x] Sections (Favorites, Suggestions, Commands, Applications; Results; fallbacks), root filter, Ctrl+1…9, ↑ history.
- [x] Action panel (Ctrl+K), About panel (Ctrl+Shift+K), toasts with Undo and Copy Error Message, HUD through Omarchy's OSD, confirmations for shutdown, restart and log out.
- [x] Aliases, favourites with order, Disable Command with Undo, Reset Ranking (`commands.json`).
- [x] Emacs and vim navigation, Super+J/K through the `omago` submap, zoom, Esc chain, pop-to-root timeout, compact mode.
- [x] Shortcut overlay on `?` / F1.

## Phase 2: Calculator

- [x] Port `core/Calculator.js` (lexer, grammar, units with dimensions, percentages, dates and holidays, `ago` / `from now`, mixed units, work time, unix time, bases) with its tests as a table; time zones through `QTimeZone` and omacast's place list.
- [x] Currencies from the ECB as in the Tuna version (fetched only when needed, cached 12 h, `exchange_rates = false` turns it off).
- [x] Colours and their conversions with a swatch (from the Tuna version).
- [x] Calculator card with Copy Answer, Paste Answer, Copy Question and Answer; Calculator History view; continue calculating with an answer.
- [x] **M1** (ask first): install, restart the daemon through Hyprland, let the user try it on `ALT + SPACE`. Installed on 2026-12-22. (The Phase 0 build has been on `ALT + SPACE` since 2026-12-21, at the user's request; M1 is the first install that searches.)

Beyond omacast: the display follows the Omarchy language (group separators, decimal point, dates, unit and currency names, and number words in English, German and Danish), while the grammar stays English and what is copied stays in its words, so Keep Calculating (Tab) can read it again. omacast's unit table had a few slips that the port fixes with tests: hertz's plural, "millimeters of mercury", and `cubic yd` losing its scale.

## Phase 3: Windows and themes

- [x] Port the 52 window commands: geometry as pure functions with omacast's golden table; gaps; halves cycling; Restore per window (200 kept); float on, resize, move, sent twice on odd size changes; title bars and borders counted.
- [x] `omago run builtin:window-management.<name>` works without showing the window, and a failure shows a HUD.
- [x] Next and previous monitor, move to a workspace (from the Tuna version); Minimize, Toggle Fullscreen, Always on Top.
- [x] Switch Windows view: every window, with switch to, close, move to a workspace and the layouts as actions.
- [x] Switch Theme view with previews, opening on the current theme; replaces Omarchy's theme row.

## Phase 4: Clipboard, emoji and pasting

- [x] Settle the clipboard source (`docs/SPEC.md` §7.1), then Clipboard History with categories, dedupe, retention, pins, type filter, detail pane, source app, exclusions and the password-manager hint.
- [x] Paste into the window behind (stdin to `wl-copy`, then Shift+Insert, or Ctrl+Shift+V for terminals); paste as plain text; paste sequentially.
- [x] OCR and QR actions on images (`tesseract`, `zbarimg`).
- [x] Emoji & Symbols grid with Pinned, Recently Used, skin tones and Omarchy's keywords; only visible rows decoded.
- [x] Colour picker through `hyprpicker`.
- [x] `omago toggle clipboard|emoji|themes|windows` for bindings.
- [x] `omago import omacast`: aliases, favourites, disabled commands, frecency, calculator and clipboard history, and emoji.
- [x] **M2** (ask first): offer to move the `CTRL + ALT` window bindings and the clipboard binding from omacast to Omago. Moved on 2026-12-22 at the user's yes, and omacast's data imported.

## Phase 5: Scripts and the shell

- [x] Script Commands (`@raycast.*` and `@omago.*` headers, three arguments, modes silent, compact, fullOutput with a streamed view, inline with a refresh time), run through a login shell with arguments as the only argv text.
- [x] Script filters: rows as JSON from a script for each query, debounced and cancelled when superseded.
- [x] `>` shell runner: in a terminal on ↵, in the background with its output shown on Ctrl+↵; `$PATH` completion.
- [x] `omago pick [--files] [--prompt] [--multi]`.

## Phase 6: Snippets, quicklinks and the web

- [x] Placeholder engine shared by snippets and quicklinks, with Raycast's grammar and modifiers; tests per placeholder.
- [x] Snippets as Markdown files: search by name or keyword, paste with arguments asked in pills, create from the clipboard or selection.
- [x] Quicklinks: arguments, any scheme or path, Open With (browser, private window, Omarchy web app), favicons, usable as fallbacks; the Tuna version's links and the ChatGPT and Claude defaults carried over.
- [x] Browser bookmarks from Chromium-family profiles and Firefox/Zen (read-only copies), reloaded when they change.
- [x] Configurable fallbacks; a typed URL opens directly.
- [x] Import and export: Raycast snippets and quicklinks JSON, espanso YAML.

## Phase 7: Files

- [x] Recent files (`recently-used.xbel` plus Omago's own).
- [x] Omago's own index of the home folder under `~/.cache/omago` (0600), walked off the GUI thread, refreshed on show once it is 15 minutes old and when Downloads, Desktop or Documents change; a typed path (`~/…`, `/…`) lists its folder directly. Not `plocate` with a systemd timer as first planned: `plocate` takes the query only on its command line, which ground rule 1 rules out, and a timer would run whether Omago is used or not. No `fd` either: listing one folder needs no other program.
- [x] File actions: open, open with (the file type's apps, the default first), show in the file manager, open in the editor or a terminal, copy path, name or the file itself, share through Omarchy's share menu (LocalSend), move to the trash with Undo.
- [x] Preview pane always shown beside the files (text, pictures, PDF and video thumbnails, the type's icon otherwise) rather than on Space, which types into the search field; kind filters on Ctrl+P (folders, documents, pictures, audio and video, PDFs, code); projects are the git repositories the index finds, in the root search and opened in the editor.

## Phase 8: Selection, text and the system

- [x] `omago selection` with the PRIMARY selection and the copy-shortcut fallback (never in a terminal, `[selection] copy_fallback` turns it off); fitting actions first: open a link or files, format JSON, decode Base64 or a URL.
- [x] Text transforms as actions on any text (the selection, Clipboard History with Tab, the clipboard, the Text Actions fallback), 25 of them with a preview; Replace Selection, Copy, and Tab to keep transforming.
- [x] Translate, through Google Translate's keyless endpoint (the user's choice, 2026-12-24) with the text as a POST body on curl's standard input: inline as `<text> in <language>` after a pause, as `translate <text>`, and on any text. Kept in memory only; `[translate]` turns it off or sets the languages.
- [x] Audio outputs and inputs, the volume (`vol 40`) and mute through Omarchy's commands; media over MPRIS with QtDBus (no `playerctl`); Bluetooth and Wi-Fi through `omarchy-bluetooth` and `omarchy-network-wifi`, a Wi-Fi password in a masked field handed over on stdin; keyboard layouts through Hyprland with xkb's names.
- [x] Timers and reminders as Omarchy keeps them (`omarchy-reminder-<m>m-<time>` units, messages in `$XDG_RUNTIME_DIR/omarchy-reminders`), so the bar counts them; unlike `omarchy reminder`, the message never goes into an argument: the unit runs `omago reminder <unit>` and the daemon sends the notification over D-Bus. Quit a Process (TERM or KILL, after asking, never a pid that has changed hands).
- [x] Packages from pacman's whole list searched in Omago (never the query in pacman's arguments), installed and removed in Omarchy's floating terminal; the AUR only from its own row, the query on curl's stdin. Uninstall an app: its package (`pacman -Qqo`), or Omarchy's web app and TUI removers. SSH hosts from `~/.ssh/config` and its Includes.

## Phase 9: AI and integration

- [x] Quick AI with streaming answers: Claude (`claude-opus-5-6`, low effort, server-side fallbacks on refusals), any OpenAI-compatible service, and Omarchy's local model when one runs (read from its `status.json` and key file). Keys in Secret Service through `secret-tool`, typed in a masked field; the request (address, headers, key and question) goes in curl's config on its standard input. Ask AI comes after the web searches among the fallbacks, so ↵ on an unmatched query still searches the web.
- [x] AI commands on the selection: Fix Spelling and Grammar replaces it in the background (pasted only into the window the text came from, while it is still in front, else copied); Improve Writing and the other rewrites preview first; Summarize, Explain and Ask AI About This answer. Your own as `[[ai.commands]]`.
- [x] `omago://search` and `omago://run/<id>?arguments=<json>` through `omago deeplink` and the `omago-deeplink.desktop` handler (the handler cache is updated on install, `mimeapps.list` never touched). Anything but opening an app, a view or a quicklink asks first; Copy Deeplink in every command's actions.
- [x] Daily note: `note …` in the search, Add to Daily Note and the text view add a timed line to today's Markdown file (`[notes]` folder and date pattern, `~/Notes/yyyy-MM-dd.md` by default), only ever at its end; Open Daily Note opens it in the editor.
- [x] Search Passwords over pass, rbw, bw and op, listed by their own tools without secrets; a secret only on copy or type, on standard input, copied with wl-copy's `--sensitive` hint by a wl-copy that is ended after `clear_after` seconds (so only Omago's own copy is cleared), typed with `wtype -`. bw is unlocked from a masked field into a session key kept in memory and locked again after `lock_after` minutes; rbw unlocks through its own pinentry. TOTP codes for pass and rbw are made by Omago (RFC 6238, tested with its table). Only bw was installed here: rbw, op and pass are tested against made-up output.

## Phase 10: Settings, setup and release

- [x] `omago doctor` (and `--json`): the daemon answers `call doctor` with what only it knows (its version, config.toml's mistakes, Hyprland and the omago submap, the clipboard watcher, the file index, the programs on the session's PATH); the client checks the rest itself (private folders, the key, submap and autostart in Hyprland's config, the `omago://` handler, the theme) and still answers when no daemon runs, which it never starts. Each problem comes with what to do; exit 1 when something doesn't work.
- [x] `omago setup hyprland [--print] [--yes]`: scans `~/.config/hypr` (comments and backups left out) and Omarchy's default bindings, and offers only what is missing (`ALT + SPACE` with `submap_universal`, the omago submap, `omago daemon` at login) as `~/.config/hypr/omago.lua`, naming a key it takes from another binding (Omarchy's dictation). Asked first, an earlier omago.lua kept as `.bak.<time>`, `hyprctl reload` and `configerrors` once hyprland.lua loads it; the `require("hypr.omago")` line is shown for the user to add, as no other file is changed. No blur rule: the card is opaque. Checked only against made-up folders.
- [x] Open Configuration File (and `settings`, `config` in the search, and the AI setup's row) writes `config.toml` from `src/config-example.toml` the first time, 0600 in a 0700 folder, then opens it in the editor. A test uncomments the example and checks it gives every setting `Config` reads, at its default. No settings view: the file is read again on save, its mistakes show in the footer and in `omago doctor`, and it stays a plain file for dotfiles.
- [x] README with a screenshot from `--demo` (Tokyo Night), install with setup and doctor, the full feature list, keys and credits.
- [x] Tag `v1.0.0` and a GitHub release (2026-12-25), at the user's yes.
- [ ] The omarchy-pkgs recipe. Written and built from the release tarball, but not submitted: omarchy-pkgs's `AGENTS.md` asks not to submit unrequested third-party apps without a clear Omarchy use case, and a human PR there needs a maintainer to merge it. It waits for the user's word on asking Omarchy's maintainers first.
