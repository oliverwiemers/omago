# What other launchers do, and what omago should take from them

> **Context.** This report was written on 2026-12-21, while Omago was still the Tuna-style launcher that now lives on branch `tuna`. Where it speaks of Subject, Verb and Target slots, `stage`, Text Mode or Ctrl+G, read it in terms of the new Omago: a Raycast-style list, the Ctrl+K action panel, argument pills and views (see `docs/SPEC.md`). *(local)* marks facts checked on an Omarchy install.

Research date: 2026-12-21. Sources are official sites, docs, changelogs and GitHub READMEs, read on that date. A few Omarchy facts were checked locally on an Omarchy install (Hyprland 0.57.2) with `omarchy --help` and `omarchy commands --all`; they are marked *(local)*.

**How to read the claims.** A feature is only listed if a source says so. "Not found" means the pages I read don't mention it, not that it is absent. Open questions are collected in section 6.

---

## 0. Already covered, so not proposed again

**Baseline from the brief:**
- omacast: app focus-or-launch, the Omarchy menu, ranking, aliases, favorites, the action panel, quick picks, search history, the calculator, clipboard history, emoji, the theme switcher, window management, script commands, web-search fallbacks, toasts.
- The previous omago: text transforms, `pick`, staging, Text and Combo modes, the color picker, Smart Links, window layouts, moving windows between monitors and workspaces.

**Also already in omago's current README** (the Tuna-style version, now on branch `tuna`), so these rows are left out of the matrix:
- An **Open Windows** source: switch to, close, or move a window to a workspace. This is the equivalent of Raycast's and Vicinae's *Switch Windows*.
- **Folder navigation** with → and ←, the equivalent of Alfred's *File Navigation*.
- **`,` to collect several subjects**, the equivalent of Alfred's *File Buffer*.
- **Large Type**, as in Alfred.
- **Current Selection**, read from the Wayland PRIMARY selection (`wl-paste --primary`, Ctrl+G). It is the basis for Universal Actions in section 3.
- **Current Clipboard** and **Last Download**.
- Move to Trash, Open With…, and SHA-256 / Base64 / URL encoding.
- **Ctrl+Shift+C** copies a sentence as an `omago run …` line, which is close to a deeplink.
- **`[[items]]`**: named text of your own in `config.toml`, a minimal snippet library without placeholders.

**Omarchy backends that make some candidates cheap** *(local)*:

| Area | Commands |
| --- | --- |
| Bluetooth | `omarchy bluetooth list/connect/disconnect --json` |
| Wi-Fi | `omarchy network wifi list/connect --json` |
| Audio | `omarchy audio output set default <node-id> <sink>`, which also moves running streams; `omarchy audio output volume +N`, which shows the OSD |
| Capture | `omarchy capture text` (OCR of a region), `omarchy capture qr` |
| Reminders | `omarchy reminder <min> [msg]`, `omarchy reminder show --json` |
| Sharing | `omarchy share <clipboard\|file\|folder>` (LocalSend) |
| Web apps | `omarchy launch webapp <url>` |
| Packages | `omarchy pkg add`, `pkg aur add`, `pkg drop` |
| Dictation | `omarchy dictation` (Voxtype, Hex or Superwhisper) |
| Local models | `omarchy models` |
| Browser hooks | `omarchy chromium copy url host`: Omarchy already ships a Chromium native-messaging host |

Tools on that install:
- **Present:** `plocate` (with a daily `plocate-updatedb.timer`), `fd`, `rg`, `tesseract`, `zbarimg`, `wtype`, `wpctl`, `secret-tool`, `bw`, `sqlite3`, `jq`, `localsend`, `grim`, `slurp`, `~/.local/share/recently-used.xbel`.
- **Absent:** `playerctl`, `ydotool`, `espanso`, `trans`, `khal`, `localsearch`/`tracker3`.

---

## 1. The launchers, one by one

### 1.1 tinycast
- **License:** AGPL-3.0-or-later. The repository's LICENSE file says so, though GitHub's license field shows "NOASSERTION". [repo][tc-gh]
- **Platform and stack:** macOS 26+ on Apple silicon; Intel Macs only up to v0.19.1. Swift, SwiftUI and AppKit, "no dependencies, no Electron, no telemetry". About 10.6k stars. [repo][tc-gh]
- **Defaults:** most features are off until enabled; clipboard history is the only one on by default. [docs][tc-docs]

Features beyond the baseline:
- **Snippets** [snip][tc-snip]
  - Each snippet is a Markdown file. A keyword expands in any app through Accessibility. Keywords are case-insensitive and the longest match wins. The typing buffer holds 256 characters and resets on app switch or after 15 s idle.
  - Insertion tries an Accessibility replacement first. If that fails, text of ≤100 characters is typed; longer text is pasted and the user's clipboard restored. Pasted expansions are kept out of clipboard history.
  - Placeholders: `{clipboard}` (with `offset`), `{selection}`, `{date}`, `{time}`, `{datetime}`, `{day}`, `{uuid}`, `{argument name/default/options}`, `{snippet:Name}` (nested up to 5 levels, loops detected) and `{cursor}`.
  - Modifiers: `uppercase`, `trim`, `percent-encode`. Each snippet can also have its own global shortcut.
- **Also listed:** Quicklinks, Custom commands, Fallbacks, Aliases and Favorites. The docs index lists them; I did not read their detail pages. [docs][tc-docs]
- **File Search** [fs][tc-fs]
  - Uses its own index, not Spotlight, and needs Full Disk Access. You set scopes and ignore patterns.
  - Type filters: Folders, Documents, Images, Audio, Videos, Archives. A preview pane plays audio and video.
  - Actions: Open, Show in Finder, Quick Look, Share, Copy File, Paste File to, Copy Name, Copy Path, Move to Trash. Rows can be dragged into other apps.
  - Up to 5 file results can appear in the main launcher.
- **Navigation** [nav][tc-nav]
  - *Switch Windows*, including a backwards variant and hold-modifier cycling like ⌘-Tab.
  - *Search Menu Bar Items* for the frontmost app, capped at 4,000 items.
- **Notes:** a floating editor over one `.md` file per note, with autosave after 300 ms and a switcher. [notes][tc-notes]
- **Widgets:** up to 4 cards above the results. Weather, World Clocks, Flight Tracker, Agenda, Notes, AI Chat Sessions, AI Usage (Claude/ChatGPT limits), Now Playing, Network, Memory, CPU. [widgets][tc-widgets]
- **32 system actions:** session, media, volume presets, desktop, Trash and eject, Bluetooth toggle, mic mute. [sys][tc-sys]
- **App uninstaller:** finds leftovers by bundle ID, group container, name and linked CLI tools, always confirms, and moves everything to the Trash. [uninst][tc-uninst]
- **Smaller items:** input source switching, Hyper key, Calendar & meetings, iCloud Sync, Backup & restore. Raycast `.rayconfig` import covers shortcuts, favorites, aliases, snippets, quicklinks and clipboard history. [site][tc-site] [docs][tc-docs]
- **AI**
  - AI Chat with history; Quick AI, which can also use local models. [site][tc-site]
  - **Quick Actions** on selected text: Fix Grammar replaces in place; Rewrite previews; Translate uses Apple's on-device translator; Summarize shows a panel. Custom prompt actions are possible.
  - The selection is read through Accessibility, falling back to ⌘C and restoring the clipboard. [qa][tc-qa]
- **Dictation** runs on-device. [site][tc-site]
- **Raycast extensions** run "natively" in JavaScriptCore with SwiftUI rendering, including menu-bar commands with background refresh and per-command hotkeys. [ext][tc-ext]

[tc-gh]: https://github.com/abue-ammar/tinycast
[tc-site]: https://tinycast.dev/
[tc-docs]: https://tinycast.dev/docs/
[tc-snip]: https://tinycast.dev/docs/features/snippets/
[tc-fs]: https://tinycast.dev/docs/features/file-search/
[tc-nav]: https://tinycast.dev/docs/features/navigation/
[tc-notes]: https://tinycast.dev/docs/features/notes/
[tc-widgets]: https://tinycast.dev/docs/launcher/widgets/
[tc-sys]: https://tinycast.dev/docs/launcher/system-actions/
[tc-uninst]: https://tinycast.dev/docs/launcher/uninstall/
[tc-qa]: https://tinycast.dev/docs/ai/quick-actions/
[tc-ext]: https://tinycast.dev/docs/extensions/

### 1.2 Vicinae
- **License:** GPL-3.0, per GitHub. `src/typescript/api/package.json` declares "ISC" for `@vicinae/api`, but there is no separate license file in that folder; see section 5. [repo][vi-gh]
- **Platform and stack:** Linux first, plus macOS and Windows; Windows left alpha in v0.29.0. C++23 and Qt; extensions in React and TypeScript on Node. Latest release v0.31.2 (16 Dec 2026). About 11k stars. [repo][vi-gh] [releases][vi-rel]

Features beyond the baseline:
- **Extensions:** Raycast-compatible React/TypeScript extensions, with the Vicinae store and the Raycast store inside the app. Script commands are Raycast-compatible. There is a dmenu mode, which gained custom actions in v0.31. [repo][vi-gh] [releases][vi-rel]
- **Snippets with system-wide keyword expansion** [snip][vi-snip]
  - Placeholders: `{shell code="…"}` (all run concurrently, 2 s budget each), `{argument}`, `{cursor}`, `{clipboard}`, `{date format}`, `{uuid}`. A keyword can be limited to some apps.
  - **On Linux:** a separate `vicinae-input-server` reads `/dev/input/eventXX` and injects through `/dev/uinput`. It needs `cap_dac_override` set with `setcap`. The text itself goes in by clipboard paste.
  - **Documented limits:** the keymap can't always be detected; keys can be dropped on slow systems; undo is "Backspace restores the keyword"; moving to `{cursor}` is slow; typing or moving the mouse cancels an injection.
- **File search** [fs][vi-fs]
  - On Linux, its own indexer runs as a separate process: a full scan first, then a watcher with incremental updates. Paths and exclusions are configurable.
  - Recent files show on an empty query. Category filters and a content preview are available. Results can join the root search.
  - CLI: `vicinae fs query`.
- **Clipboard** [clip][vi-clip] [releases][vi-rel]
  - A server on `ext-data-control-v1`. It skips entries with `x-kde-passwordManagerHint` or its own `vicinae/concealed` type.
  - Keywords/tags on entries; optional encryption of the SQLite database and data files; eviction that spares pinned or tagged entries.
  - Added in recent releases: text of images and files indexed (v0.29.0), filter by source app (v0.29.1), AI tagging of images (v0.31.0).
- **Window switching** [win][vi-win] [releases][vi-rel]
  - Switch Windows can focus or close.
  - Backends: Hyprland and Niri through their native IPC; X11; GNOME through an extension; KDE; any compositor with `wlr-foreign-toplevel`.
  - v0.31.1 added COSMIC, Niri workspace focus and Hyprland special workspaces.
- **Shortcuts (≈ Raycast quicklinks)** [sc][vi-sc]
  - Placeholders `{query}`, `{clipboard}`, `{uuid}`. The target can be any URL, file path or text, opened by any app, including desktop-file sub-actions such as a Firefox private window.
  - A shortcut with one argument can act as a fallback.
- **Browser extension** [bx][vi-bx] [releases][vi-rel]
  - For Chromium-family browsers and Firefox/Zen, through native messaging.
  - Search, focus and close tabs, and turn a tab into a shortcut. v0.30.0 added bookmark search and history search/clearing.
- **Dictation** [dict][vi-dict]
  - Local whisper.cpp or Parakeet models, or a cloud provider. Push-to-talk on Hyprland.
  - Pastes into the active window, falling back to copying. Vocabulary hints, per-app AI rewrite "styles", and a history.
- **AI** [ai][vi-ai] [releases][vi-rel]
  - Local and cloud providers, plus ACP agents (claude-code, codex, mistral vibe, grok code).
  - Quick AI as a fallback, or with Tab on an empty root. An AI Chat window keeps conversations and takes attachments.
  - Tool calling (files, clipboard, shell) with permission per tool. An MCP export of Vicinae's tools (v0.30.1). AI commands (v0.31.0).
  - CLI: `vicinae ai ask`, with piped input as context.
- **Notes:** Markdown files with attachments; AI chat can create and search them (v0.31.0). [releases][vi-rel]
- **Deeplinks:** `vicinae://launch/<provider>/<entrypoint>`, `fallbackText`, `toggle`, `theme/set/…`, and a *Copy Deeplink* command. `raycast://` is accepted as an alias. [dl][vi-dl]
- **Other:** font browser, volume controller, power management, Trash commands (v0.31.1), color recognition in root search, theming with Matugen. [site][vi-site] [releases][vi-rel] [docs][vi-docs]

[vi-gh]: https://github.com/vicinaehq/vicinae
[vi-rel]: https://github.com/vicinaehq/vicinae/releases
[vi-site]: https://vicinae.com/
[vi-docs]: https://docs.vicinae.com/
[vi-snip]: https://docs.vicinae.com/snippets
[vi-fs]: https://docs.vicinae.com/file-search
[vi-clip]: https://docs.vicinae.com/clipboard
[vi-win]: https://docs.vicinae.com/window
[vi-sc]: https://docs.vicinae.com/shortcuts
[vi-bx]: https://docs.vicinae.com/browser-extension
[vi-dict]: https://docs.vicinae.com/dictation
[vi-ai]: https://docs.vicinae.com/ai
[vi-dl]: https://docs.vicinae.com/deeplinks

### 1.3 Raycast
- **License:** proprietary and freemium; Pro unlocks AI, Translate and long clipboard retention.
- **Platform:** macOS, Windows and iOS. Latest version v2.18 (18 Dec 2026). [manual][ra-man] [changelog][ra-cl]
- **Extension API:** React, TypeScript and Node. `@raycast/api` is MIT on npm; `raycast/extensions` is MIT. [ext][ra-ext]

Features beyond the baseline:
- **Snippets** [snip][ra-snip]
  - Auto-expansion that fires immediately, or after a delimiter (keeping or dropping it). Optional expansion inside words.
  - Disabled apps, with 1Password and Keychain excluded by default. Adjustable injection delay.
  - Import from JSON, TextExpander, aText, Espanso, PhraseExpress, macOS Text Replacements and Alfred. Export too.
- **Dynamic placeholders** [ph][ra-ph]
  - `{clipboard offset=n}`, `{snippet name}`, `{cursor}`, `{date}`, `{time}`, `{datetime}`, `{day}`, `{uuid}`, `{selection}`, `{argument name default options}` (up to 3), `{calculator}`, `{browser-tab format selector}`.
  - Modifiers: `uppercase`, `lowercase`, `trim`, `percent-encode`, `json-stringify`, `raw`. Date `offset`, `format` and `locale`.
- **Quicklinks** [ql][ra-ql]
  - Arguments, *Open With* a chosen app, favicons, and JSON import (`name`, `link`, `iconName`, `openWith`).
  - *Autofill* from the browser tab, and *Pass Selected Text as Argument*.
- **Clipboard extras** [clip][ra-clip]
  - *Paste Sequentially*; OCR of copied images; *Copy Text from Image* and *Copy Text from QR Code*.
  - *Paste as…* a chosen format, or always as plain text.
  - Edit, rename and pin entries; *Save as Snippet*; filter by type; bulk-delete by time window; *Ask Clipboard* with AI.
- **Notes** [notes][ra-notes] [changelog][ra-cl]
  - A floating Markdown notes window organized as a stack. Pinned notes on Ctrl+0–9, images, and export to Markdown or HTML.
  - *Create Daily Note* (v2.16).
- **Focus** [focus][ra-focus]
  - Block or allow lists of apps and websites, enforced at the system level. Categories, snooze, breaks, and a Focus Bar.
- **File Search** [fs][ra-fs] [v2][ra-v2]
  - Appears in root search since v2, on a new index. Honors `.gitignore`, `.ignore` and `.rayignore`.
  - Content search through the OS index. Quick Look, *Open in Terminal*, *Save as Quicklink*, and recent files on an empty query.
- **Navigation:** *Switch Windows* and *Search Menu Bar Items*. [nav][ra-nav]
- **Hyper Key:** remaps Caps Lock, a modifier or an F-key to ⌃⌥⌘ (Ctrl+Alt on Windows). A tap can send Escape. [hyper][ra-hyper]
- **System commands** [sys][ra-sys]
  - Sound output and input device pickers, a volume mixer, and per-app mute and volume.
  - Wi-Fi and Bluetooth pickers; Quit All Apps; Restart Frontmost App; Toggle Hidden Files; Eject.
- **Widgets above root search (v2.16):** Weather, My Schedule, Next Event, Now Playing, Focus, Flight Tracker, AI sessions, AI usage, Notes. Extensions can add their own. [widgets][ra-widgets]
- **Screenshots:** a search with on-device OCR, filters `name:`, `text:` and `date:`, and *Paste Latest Screenshot*. [ss][ra-ss]
- **Translate** [tr][ra-tr]
  - Inline queries like `hello in german`, with auto-detect.
  - Custom commands fixed to one language pair, and *Use Selected Text as Source*.
- **Calendar:** *My Schedule*, join the next meeting (Zoom, Meet, Teams…), auto-join, and the next event in the menu bar. [cal][ra-cal]
- **Auto Quit:** quits chosen apps after an idle timeout. [aq][ra-aq]
- **Browser Companion:** AI reads the current page, tabs, history and bookmarks. *Browser Use* lets AI fill forms (v2.14). [bx][ra-bx] [changelog][ra-cl]
- **Menu-bar commands** for extensions, with a background refresh interval (macOS only). [mb][ra-mb]
- **Store:** "thousands" of extensions, updated automatically. [ext][ra-ext]
- **AI** [ai][ra-ai] [cmds][ra-aicmd] [mcp][ra-mcp] [auto][ra-auto] [v2][ra-v2]
  - Quick AI, which can be the fallback; AI Chat with branching, projects and memory.
  - **AI Commands** with `{selection}` and the output mode *Replace Selection*. **Quick Fix** fixes the focused text on one hotkey.
  - AI Extensions; an MCP client (stdio or HTTP, with OAuth); **Raycast as an MCP server** (v2.13).
  - Local models; bring your own key (Anthropic, Google, OpenAI, OpenRouter); custom OpenAI-compatible providers.
  - Screen Awareness; Dictation with per-app styles; scheduled Automations; Presets; Skills.
- **Other:** *Run* (Windows only), Cloud Sync, themes, games, Wrapped, and *Raycast Agents*, a separate app (v2.18). [manual][ra-man] [run][ra-run] [changelog][ra-cl]

[ra-man]: https://manual.raycast.com/
[ra-cl]: https://www.raycast.com/changelog
[ra-v2]: https://manual.raycast.com/new-in-v2
[ra-snip]: https://manual.raycast.com/snippets
[ra-ph]: https://manual.raycast.com/dynamic-placeholders
[ra-ql]: https://manual.raycast.com/quicklinks
[ra-clip]: https://manual.raycast.com/clipboard-history
[ra-notes]: https://manual.raycast.com/notes
[ra-focus]: https://manual.raycast.com/focus
[ra-fs]: https://manual.raycast.com/file-search
[ra-nav]: https://manual.raycast.com/navigation
[ra-hyper]: https://manual.raycast.com/hyper-key
[ra-sys]: https://manual.raycast.com/system-commands
[ra-widgets]: https://manual.raycast.com/widgets
[ra-ss]: https://manual.raycast.com/screenshots
[ra-tr]: https://manual.raycast.com/translate
[ra-cal]: https://manual.raycast.com/calendar
[ra-aq]: https://manual.raycast.com/auto-quit
[ra-bx]: https://manual.raycast.com/browser-extension
[ra-mb]: https://developers.raycast.com/api-reference/menu-bar-commands
[ra-ext]: https://manual.raycast.com/extensions
[ra-ai]: https://manual.raycast.com/ai
[ra-aicmd]: https://manual.raycast.com/ai/ai-commands
[ra-mcp]: https://manual.raycast.com/ai/model-context-protocol
[ra-auto]: https://manual.raycast.com/ai/automations
[ra-run]: https://manual.raycast.com/run

### 1.4 Alfred
- **License:** proprietary. The core is free; the Powerpack is paid.
- **Platform:** macOS 12+ only. Current version 6.0.6. [site][al-site]

Features beyond the baseline:
- **Universal Actions** [ua][al-ua]
  - Select text, a URL or a file in any app and press the selection hotkey. Alfred offers "over 60" default actions, filtered by type.
  - Workflows can add custom actions.
- **File search** [fs][al-fs]
  - Keywords `open`, `find` and `in` (content search).
  - **File Navigation:** start with `/` or `~`, use `*` wildcards, sort, and toggle a preview.
  - **File Buffer:** ⌥↑ adds a file, ⌥→ acts on all of them.
  - Recent Documents per app.
- **Snippets** [snip][al-snip]
  - Collections with a shared prefix or suffix. Auto-expansion is off by default and ignores secure fields. Apps can be excluded.
  - Placeholders `{date}`, `{time}`, `{datetime}` and `{clipboard}`, with date arithmetic. A snippet can trigger a workflow.
- **Clipboard** [clip][al-clip]
  - Merge by double-tapping ⌘C to append to the previous clip. Ignored apps. Concealed (password) data is ignored.
  - Save a clip as a snippet. The Clipboard Viewer shows 30 items in Alfred 6.
- **Terminal:** a `>` prefix runs the command in the configured terminal. [term][al-term]
- **Also built in:** System commands, Large Type, Contacts, 1Password 1Click bookmarks, Safari and Chrome bookmarks, Music.app control, Dictionary, usage stats, sync folder, and persistent query history. [site][al-site] [features][al-feat] [lt][al-lt]
- **Workflows** [wf][al-wf]
  - Built visually from Triggers, Inputs (including the Script Filter), Actions, Automations, User Interface, Utilities and Outputs.
  - Shared through the Alfred Gallery.
- **New in Alfred 6:** the Alfred UI toolkit, a *Text Transformer* workflow, *Brain Outsourcing* (AI with your own key), and Workflow Automation search over 230 tasks. [new][al-new]

[al-site]: https://www.alfredapp.com/
[al-new]: https://www.alfredapp.com/whats-new/
[al-feat]: https://www.alfredapp.com/help/features/
[al-ua]: https://www.alfredapp.com/help/features/universal-actions/
[al-fs]: https://www.alfredapp.com/help/features/file-search/
[al-snip]: https://www.alfredapp.com/help/features/snippets/
[al-clip]: https://www.alfredapp.com/help/features/clipboard/
[al-term]: https://www.alfredapp.com/help/features/terminal/
[al-lt]: https://www.alfredapp.com/help/features/large-type/
[al-wf]: https://www.alfredapp.com/help/workflows/

### 1.5 Walker and Elephant
- **License:** GPL-3.0 for both.
- **Platform and stack:** Linux on Wayland with gtk4-layer-shell.
  - Walker is the Rust/GTK4 user interface.
  - Elephant is the provider service in Go. It talks over a Unix socket with Protocol Buffers, and providers are Go plugins configured in TOML. [walker][wk-gh] [elephant][el-gh]
- **Walker itself:** dmenu mode, service and socket mode, opening on an empty Niri workspace, themes in CSS plus GTK XML layouts. [walker][wk-gh]

Providers [list][el-gh] [dir][el-prov]:
- **desktopapplications:** history, pins and aliases; detects uwsm and app2unit.
- **files:** uses `fd`. Previews text, images and PDF; drag and drop; copy file or path; LocalSend.
- **clipboard:** uses `wl-clipboard` and ImageMagick. Edit entries, pin them, send them with LocalSend.
- **runner:** everything executable in `$PATH`.
- **symbols** and **unicode.**
- **calc:** `qalc`, with history.
- **menus:** custom TOML menus, dynamic menus in **Lua**, several actions per entry.
- **websearch.**
- **archlinuxpkgs:** search official and AUR packages; install or remove with pacman, yay or paru. Siblings `aptpackages` and `dnfpackages`.
- **todo:** due times, notifications, time tracking, git sync.
- **bookmarks:** categories, a browser per bookmark, import from Chromium (via `jq`) and Firefox (via `sqlite3`), git sync.
- **bluetooth** and **windows.**
- **snippets:** several keywords per snippet, pasted with `wtype`. Auto-expansion is not documented.
- **1password:** via `op`; clears the clipboard after 5 s.
- **bitwarden:** via `rbw`; copy or type username, password and TOTP.
- **protonpass:** via `pass-cli`.
- **wireplumber:** audio devices.
- **playerctl:** media control.
- **niriactions** and **nirisessions:** sets of apps launched together.

[wk-gh]: https://github.com/abenz1267/walker
[el-gh]: https://github.com/abenz1267/elephant
[el-prov]: https://github.com/abenz1267/elephant/tree/master/internal/providers

### 1.6 Ulauncher, Albert, Anyrun, Sherlock and PowerToys Command Palette (notable features only)

**Ulauncher**
- **License and stack:** GPL-3.0-or-later; Python and GTK; Linux. [repo][ul-gh]
- **Status:** v6 is an unreleased rewrite. v5 is in maintenance with "no new features".
- **Features:**
  - Fuzzy app search that remembers your picks; calculator; directory browser (`~` or `/`, Alt+Enter for options); color themes; Python extensions with a website. [site][ul-site]
  - "Shortcuts" open web URLs with the query or run custom scripts. This comes only from a secondary source; the exact syntax is not confirmed. [linuxlinks][ul-ll]
- **Nothing unique** worth adopting.

**Albert**
- **License:** the *Albert license v1.1*. It is source-available: personal use, no redistribution of modified source, and binaries "must not target Microsoft or Apple platforms". [LICENSE][alb-lic]
- **Stack:** C++/Qt, with C++ and Python plugins.
- **Concepts** [basics][alb-basics]
  - Trigger handlers vs global handlers, merged "by match and usage score".
  - Fallbacks, also shown on demand by holding a modifier.
  - Input history on Shift+↑/↓, alternative actions, and Tab to complete the input.
- **Official plugins** [org][alb-org]
  - **docs:** offline Zeal/Dash docsets. [docs][alb-docs]
  - **ssh:** hosts from `~/.ssh/config`, with an optional user or remote script. [ssh][alb-ssh]
  - **System and hardware:** `vpn`, `wifi`, `bluetooth`, `caffeine` (inhibit sleep), `timer`.
  - **Text and time:** `timezones`, `hash`, `snippets` (copy to clipboard), `dictionary`.
  - **Browsers and apps:** `chromium` and `firefox` bookmarks, `menubar` (the focused app's menus), `mediaremote`, `spotify`, `github`, `obsidian`, `telegram`, `virtualbox`, `contacts` (also Akonadi).
  - **Python:** `arch-wiki`, `aur`, `pacman`, `docker`, `kill` (processes), `pass`, `bitwarden` (rbw), `lpass`, `pomodoro`, `syncthing`, `jetbrains-projects`, `zed-workspaces`, `python-eval`/`node-eval`, `locate`, `tex-to-unicode`, `goldendict`, `googletrans`, `firefox` (bookmarks and history).

**Anyrun**
- **License and platform:** GPL-3.0; Wayland; Rust/GTK4. Plugins are `cdylib` libraries. [repo][any-gh]
- **Plugins:** applications, symbols, rink (calc and units), shell, **translate**, **kidex** (file search), **randr** (rotate and resize monitors, Hyprland only), stdin (dmenu), **dictionary**, websearch, nix-run, niri-focus, actions (power).

**Sherlock**
- **License and platform:** GPL-3.0; Wayland, developed on Arch with Hyprland; Rust/GTK4. Last push April 2026. [repo][sh-gh]
- **Notable features:**
  - An **async widget** that shows the response of an API request in the launcher.
  - An MPRIS music widget, a weather widget, and a **Microsoft Teams events launcher**.
  - **Category search** (an alias plus space).
  - A context menu with extra actions, such as opening a private browser window.
- **Plugins:** wiki, dict, clipboard.

**PowerToys Command Palette**
- **License and platform:** MIT; Windows. [overview][pt-ov]
- **Compact search box** with a **quick-access shelf** of pinned and recent commands (Alt+1–9), and a Home page with pins.
- **Prefixes:** `>` runs commands, `??` searches the web, `=` calculates, `$` opens Settings pages.
- **Built in:** WinGet install, window switcher, clipboard history, time and date, **Windows Services** start/stop/restart, Terminal profiles, Registry, Remote Desktop.
- **System metrics** (CPU, memory, network, disk, GPU, battery) can be pinned to a **Dock**: a persistent per-monitor toolbar.
- **Bookmarks** point to files, folders, URLs or shell commands, with `{query}` placeholders filled in inline.
- **Ctrl+Shift+Enter** runs as administrator. **Copy command link**. An Extension Gallery.

[ul-gh]: https://github.com/Ulauncher/Ulauncher
[ul-site]: https://ulauncher.io/
[ul-ll]: https://linuxlinks.com/excellent-utilities-ulauncher-application-launcher-linux/3
[alb-lic]: https://github.com/albertlauncher/albert/blob/main/LICENSE.md
[alb-basics]: https://albertlauncher.github.io/basics/
[alb-org]: https://github.com/orgs/albertlauncher/repositories
[alb-docs]: https://github.com/albertlauncher/albert-plugin-docs
[alb-ssh]: https://github.com/albertlauncher/albert-plugin-ssh
[any-gh]: https://github.com/anyrun-org/anyrun
[sh-gh]: https://github.com/Skxxtz/sherlock
[pt-ov]: https://learn.microsoft.com/en-us/windows/powertoys/command-palette/overview

### 1.7 macOS 26 Spotlight
- **License:** proprietary, part of macOS.
- **Browse views:** Apps, Files, Actions and Clipboard, on ⌘-Space then 1–4. [MacRumors][mr-spot]
- **Filters:** `/pdf` for a kind, `kind:`, an app or location name followed by Tab to search inside it, and refiners like `author:`. [MacRumors][mr-spot] [Apple][ap-spot]
- **Actions:** "hundreds of actions" from any app through the **App Intents** API, with parameters filled in steps (Tab).
  - Built-ins include Translate Text, Change Case, Random Number and Remove Image Background.
  - You can also run the current app's **menu-bar actions** and Shortcuts. [Apple][ap-spot] [MacRumors][mr-spot]
- **Quick Keys:** short strings assigned to actions. Omago's aliases are the same idea. [Apple][ap-spot]
- **Clipboard history:** text, links, images and files, kept 8 h by default. Since 26.1 it can be set to 30 min, 8 h or 7 days, or switched off, and cleared. [MacRumors][mr-spot]
- **Learning:** personalized actions learned from routines. [Apple][ap-spot]

[ap-spot]: https://www.apple.com/newsroom/2025/06/macos-tahoe-26-makes-the-mac-more-capable-productive-and-intelligent-than-ever/
[mr-spot]: https://www.macrumors.com/how-to/do-more-with-spotlight-in-macos-tahoe/

---

## 2. Feature matrix (beyond the baseline)

Columns: **TC** tinycast · **Vic** Vicinae · **Ray** Raycast · **Alf** Alfred · **Wlk** Walker+Elephant · **Ul** Ulauncher · **Alb** Albert · **Any** Anyrun · **Shr** Sherlock · **PT** PowerToys Command Palette · **Spot** macOS 26 Spotlight · **omago** what omago has today.

Legend:
- **Y** built in
- **E** through an official plugin, extension or workflow
- **p** partial
- **–** not found in the sources read
- **?** unclear from the sources

| Feature | TC | Vic | Ray | Alf | Wlk | Ul | Alb | Any | Shr | PT | Spot | omago |
|---|---|---|---|---|---|---|---|---|---|---|---|---|
| **Text & snippets** | | | | | | | | | | | | |
| Snippet library: search, then paste | Y | Y | Y | Y | Y | – | E | – | – | – | – | p (`[[items]]`) |
| Keyword auto-expansion inside other apps | Y | Y | Y | Y | – | – | – | – | – | – | – | – |
| Placeholders (date, clipboard, cursor, argument, uuid) | Y | Y | Y | Y | – | – | ? | – | – | p | – | p (Smart Links) |
| Shell-command placeholder | – | Y | – | ? | – | – | – | – | – | – | – | – |
| Import snippets from other tools | Y | – | Y | – | – | – | – | – | – | – | – | – |
| Act on the selection from any app (universal actions) | p | – | p | Y | – | – | – | – | – | – | p | p (Ctrl+G) |
| Rewrite the selection in place | Y | ? | Y | – | – | – | – | – | – | – | – | – |
| Translate | Y | – | Y | – | – | – | E | Y | – | – | Y | – |
| Dictionary / definitions | – | – | – | Y | – | – | E | Y | E | – | – | – |
| **Clipboard extras** | | | | | | | | | | | | |
| Paste sequentially (paste stack) | – | – | Y | – | – | – | – | – | – | – | – | – |
| OCR text of copied images | – | Y | Y | – | – | – | – | – | – | – | – | – |
| Copy text from a QR code | – | – | Y | – | – | – | – | – | – | – | – | – |
| Paste as plain text / pick format | – | – | Y | – | – | – | – | – | – | – | – | – |
| Append to the last clip (merge) | – | – | – | Y | – | – | – | – | – | – | – | – |
| History encrypted at rest | – | Y | – | – | – | – | – | – | – | – | – | – |
| Tag or rename entries | – | Y | Y | – | – | – | – | – | – | – | – | – |
| Filter by source app | – | Y | – | – | – | – | – | – | – | – | – | – |
| Edit an entry before pasting | – | Y | Y | – | Y | – | – | – | – | – | – | – |
| Save a clip as a snippet | – | – | Y | Y | – | – | – | – | – | – | – | – |
| **Files** | | | | | | | | | | | | |
| Indexed search across home | Y | Y | Y | Y | p (fd, live) | – | E | E (Kidex) | – | Y | Y | p (folders to a depth) |
| Content search | – | ? | Y | Y | – | – | ? | – | – | ? | ? | – |
| Preview pane / Quick Look | Y | Y | Y | Y | Y | – | ? | – | – | – | ? | – |
| Kind filters (`/pdf`, images…) | Y | Y | – | E | – | – | – | – | – | – | Y | – |
| Recent files | – | Y | Y | Y | – | – | – | – | – | – | – | p (Last Download) |
| Drag files out of the launcher | Y | – | – | – | Y | – | – | – | – | – | – | – |
| Share via LocalSend | – | – | – | – | Y | – | – | – | – | – | – | – |
| Open / empty the Trash | Y | Y | Y | Y | – | – | – | – | – | Y | – | p (Move to Trash) |
| **Apps & windows** | | | | | | | | | | | | |
| Desktop-file sub-actions (e.g. private window) | – | Y | – | – | – | – | – | – | Y | – | – | – |
| Browser tab search and switch | – | Y | p (AI) | – | – | – | – | – | – | – | – | – |
| Search the focused app's menu items | Y | – | Y | – | – | – | E (macOS) | – | – | – | Y | – |
| Uninstall an app | Y | ? | ? | – | p (pkg remove) | – | – | – | – | – | – | – |
| Quit apps that sit idle | – | – | Y | – | – | – | – | – | – | – | – | – |
| App sessions (a set of apps launched together) | – | – | – | – | Y (Niri) | – | – | – | – | – | – | p (layouts) |
| Run elevated | – | – | – | – | – | – | – | – | – | Y | – | – |
| Hyper key | Y | – | Y | – | – | – | – | – | – | – | – | – |
| Switch keyboard layout | Y | – | – | – | – | – | – | – | – | – | – | – |
| **System** | | | | | | | | | | | | |
| Audio device switch and volume | p | Y | Y | – | Y | – | – | – | – | – | – | p (Omarchy menu) |
| Media control / now playing | Y | p | Y | Y | Y | – | E | – | Y | – | – | – |
| Bluetooth devices | p | – | Y | – | Y | – | E | – | – | – | – | p (Omarchy menu) |
| Wi-Fi networks | – | – | Y | – | – | – | E | – | – | – | – | p (Omarchy menu) |
| Package search and install | – | – | – | – | Y | – | E | – | – | Y | – | p (Omarchy menu TUI) |
| Kill a process | – | – | – | – | – | – | E | – | – | – | – | p (`pick` example) |
| Services start/stop | – | – | – | – | – | – | – | – | – | Y | – | – |
| System monitor (CPU, memory…) | Y | – | – | – | – | – | – | – | – | Y | – | – |
| Timers / reminders / todos | – | – | – | – | Y | – | E | – | – | – | Y | – |
| Focus mode (block apps and sites) | – | – | Y | – | – | – | – | – | – | – | – | – |
| Font browser | – | Y | – | – | – | – | – | – | – | – | – | – |
| **Web, bookmarks, accounts** | | | | | | | | | | | | |
| Quicklinks to any URL/file, with arguments and Open With | Y | Y | Y | p | p | p | p | p | ? | Y | – | p (Smart Links) |
| Browser bookmarks | – | Y | p (AI) | Y | Y | – | E | – | – | – | – | – |
| Browser history | – | Y | p (AI) | – | – | – | E | – | – | – | – | – |
| Password manager lookup | – | – | – | Y | Y | – | E | – | – | – | – | – |
| SSH hosts | – | – | – | – | – | – | E | – | – | – | – | – |
| Calendar / join the next meeting | Y | – | Y | – | – | – | – | – | Y | – | p | – |
| Contacts | – | – | p | Y | – | – | E | – | – | – | – | – |
| Offline API docs (Dash/Zeal) | – | – | – | – | – | – | E | – | – | – | – | – |
| Weather | Y | – | Y | – | – | – | – | – | Y | – | – | – |
| **Developer & power user** | | | | | | | | | | | | |
| Run a shell command (`>`) | – | – | p (Win Run) | Y | Y | – | E | Y | p | Y | – | p (scripts) |
| Script-driven dynamic result lists | – | p | – | Y | Y (Lua) | – | E | Y (stdin) | – | – | – | p (`pick`) |
| Open projects and workspaces | – | – | – | – | – | – | E | – | – | – | – | – |
| Containers (Docker) | – | – | – | – | – | – | E | – | – | – | – | – |
| Terminal profiles | – | – | – | – | – | – | – | – | – | Y | – | – |
| **Extensibility & UI** | | | | | | | | | | | | |
| Runs Raycast extensions | Y | Y | Y | – | – | – | – | – | – | – | – | – |
| Extension store / gallery | ? | Y | Y | Y | – | Y | p | – | – | Y | – | – |
| URL-scheme deeplinks | ? | Y | Y | – | – | – | – | – | – | Y | – | p (`omago run` line) |
| Visual workflow builder | – | – | – | Y | – | – | – | – | – | – | – | – |
| Widgets on an empty query | Y | – | Y | – | – | – | – | – | p | p | – | – |
| Menu-bar / tray items from extensions | Y | – | Y | – | – | – | – | – | – | – | – | – |
| Compact mode with pinned items | Y | – | Y | – | – | – | – | – | – | Y | – | – |
| Floating Markdown notes | Y | Y | Y | – | – | – | – | – | – | – | – | p (append to file) |
| Settings sync / backup | Y | – | Y | Y | p (git) | – | – | – | – | – | – | p (dotfiles) |
| **AI** | | | | | | | | | | | | |
| Quick AI answer in the launcher | Y | Y | Y | E | – | – | – | – | – | – | – | p (Smart Links to web chat) |
| AI chat window | Y | Y | Y | – | – | – | – | – | – | – | – | – |
| AI commands on the selection | Y | p | Y | – | – | – | – | – | – | – | – | – |
| Local models | Y | Y | Y | – | – | – | – | – | – | – | – | – |
| AI tools / MCP client | ? | p | Y | – | – | – | – | – | – | – | – | – |
| Launcher as an MCP server | – | Y | Y | – | – | – | – | – | – | – | – | – |
| Drives coding agents (ACP) | – | Y | p | – | – | – | – | – | – | – | – | – |
| Screen awareness | – | – | Y | – | – | – | – | – | – | – | – | – |
| Dictation | Y | Y | Y | – | – | – | – | – | – | – | – | – (Omarchy has it) |
| Scheduled AI automations | – | – | Y | – | – | – | – | – | – | – | – | – |
| AI CLI with piped input | – | Y | – | – | – | – | – | – | – | – | – | – |
| **Spotlight-style** | | | | | | | | | | | | |
| App-provided actions with parameters | – | – | p | p | – | – | – | – | – | – | Y | p (subject→action→target) |

---

## 3. Candidate extensions for omago

**Effort:** **S** ≈ up to 2 days · **M** ≈ 3–10 days · **L** ≈ weeks, or new privileged or runtime components.
**Recommendation:** **must** · **should** · **later** · **skip**.

### 3.0 What Wayland and Hyprland make hard, and how others cope

1. **Watching keystrokes globally, as snippet auto-expansion needs.** Wayland does not let one client see another client's keys. Every Linux implementation reaches under the compositor:
   - Vicinae ships a `vicinae-input-server` that reads `/dev/input/event*` and injects through `/dev/uinput`, with `cap_dac_override` set by `setcap` at install. [vi-snip][vi-snip]
   - Espanso works the same way, and calls its Wayland support "experimental". You set the keyboard layout by hand and restart it when a keyboard is plugged in. [espanso][esp-linux]
   - Both carry known problems: the keymap, dropped keys, slow cursor moves, and no way to see that a password field has focus. macOS has Secure Input; Wayland has no equivalent. A privileged helper that reads every keyboard is also, by construction, a keylogger.
   - **Alternatives:**
     - An input method (`zwp_input_method_v2`): only one can be active, so it clashes with fcitx5, and it only works in apps with text-input-v3 (Chromium and Electron need `--enable-wayland-ime`).
     - A Hyprland plugin that hooks key events: no privileges needed, but it breaks with Hyprland releases, as the 0.55 move to Lua showed.
2. **Reading another app's selected text.** There is no cross-toolkit Accessibility API that works dependably; AT-SPI needs flags for Chromium and Electron.
   - **The Linux answer is the PRIMARY selection** (`wl-paste --primary`, which omago already uses). GTK, Qt, Chromium, Firefox and terminals set it.
   - **Fallback:** send the copy shortcut with `wtype`, using Ctrl+Shift+C when `hyprctl activewindow -j` reports a terminal class, read the clipboard, then restore it. That is the same trick tinycast uses with ⌘C. [tc-qa][tc-qa]
3. **Putting text into other apps.** `wtype` uses the virtual-keyboard protocol. Pasting (Shift+Insert, as omago does now) is more reliable than typing non-ASCII text.
   - `{cursor}` means sending ← N times, which is slow for long tails; tinycast and Vicinae say the same.
   - Hyprland's `sendshortcut` dispatcher is an alternative. Its name under the 0.55+ Lua API is unverified.
4. **The focused app's menu bar.** Hyprland has no global-menu protocol. DBusMenu is exported only by some Qt/KDE apps and by GTK3 with appmenu-gtk-module; GTK4 and Electron mostly don't. **Not feasible.**
5. **Which app is in front.** This is easy on Hyprland: `hyprctl activewindow -j` gives the class and title. That is enough for per-app snippet exclusions and per-app AI styles.
6. **Which app copied something.** The data-control protocols don't say. The only option is a heuristic: the active window at the moment of the copy, taken from Hyprland's socket2 `activewindow` events.
7. **Browser tabs.** There is no OS API. They need a browser extension plus a native-messaging host, as in Vicinae. Omarchy already installs native-messaging hosts for its own Chromium extensions *(local)*, so the pattern is familiar there.
8. **Global hotkeys and a Hyper key.** omago never grabs keys; bindings live in Hyprland's `bindings.lua`, which is right. A Hyper key belongs to the keyboard layer (an xkb `kb_options` value, or keyd/kanata), not to a launcher.
9. **Tray and menu-bar commands.** Hyprland has no menu bar of its own. The Omarchy shell bar has its own QML plugin system (`omarchy plugin …`) *(local)*, and that is where periodic status belongs.

### 3.1 Text, snippets and the selection

**A1. Snippets with placeholders: library, search, paste (no auto-expansion)** · M · **must**
- **For the user:** reusable text (addresses, replies, templates) found by name or by a keyword such as `;addr` inside omago, and pasted into the window behind. Fields can be filled in at paste time.
- **Seen in:** Raycast, Alfred, tinycast and Vicinae, all with placeholders. Walker and Albert search and paste only.
- **On Hyprland:**
  - **Storage:** one plain file per snippet in `~/.config/omago/snippets/`, Markdown with a small header for the keyword. This is dotfile-friendly, like tinycast.
  - **Pasting:** the existing `wl-copy` + `wtype` Shift+Insert path, then restore the previous clipboard. Offer `x-kde-passwordManagerHint` so clipboard history skips the transient copy (Vicinae honors this hint). Check that the clipboard history omago uses does too.
  - **Placeholders:**
    - `{clipboard}` and `{clipboard offset=n}` from clipboard history; `{selection}` from PRIMARY.
    - `{date}`, `{time}`, `{datetime}` and `{day}` with `format`, `offset` and `locale`, through QDateTime/QLocale; `{uuid}` through QUuid.
    - `{argument name default options}`, asked in omago's **Target** slot, which fits subject→action→target naturally.
    - `{snippet:Name}`; `{shell …}` with a 2 s timeout, as Vicinae does; `{cursor}`.
    - Modifiers `| uppercase | trim | percent-encode | json-stringify`, reusing the existing transforms.
  - Smart Links (E1) would use the same engine.
- **Why:** after clipboard history, this is the feature every reference launcher has. Everything except `{cursor}` is cheap with tools omago already uses.

**A2. Import and export snippets (Raycast JSON, espanso YAML)** · S · **should**
- **For the user:** bring snippets over from a Mac or from espanso. Export to espanso to get keyword auto-expansion today, without omago ever reading keyboards.
- **Seen in:** Raycast imports TextExpander, aText, Espanso, PhraseExpress and Alfred; tinycast imports `.rayconfig`.
- **How:**
  - Raycast's documented JSON fields are `name`, `text` and `keyword`.
  - Espanso's `matches:` entries use `trigger` and `replace`.
  - Placeholders that have no equivalent stay as written, as tinycast does.
- **Why:** cheap, and it hands auto-expansion to a separate tool that already exists.

**A3. Built-in keyword auto-expansion** · L · **later**
- **Seen in:** tinycast, Raycast, Alfred, Vicinae.
- **On Hyprland:** only through a separate, opt-in privileged helper as Vicinae does, or a Hyprland plugin. See 3.0 (1).
- **If built:**
  - Translate keycodes with xkbcommon, using the layout from `hyprctl devices -j`.
  - Exclude window classes, starting with password managers and terminals running `sudo`.
  - Cancel on mouse movement.
- **Meanwhile:** offer a Hyprland binding that opens omago's snippet list (`omago stage source:snippets`) and rely on A2's espanso export.
- **Why:** a large security and privilege cost for a convenience the binding plus espanso already covers.

**A4. Universal Actions on the current selection** · S · **must**
- **For the user:** select text, a URL or files anywhere, press a key, and omago opens with that as the subject. Fitting actions come first: search, open URL, transform, translate, send to a Smart Link or AI, save as snippet, append to a note, share.
- **Seen in:** Alfred (⌘/, "over 60" actions); Raycast and tinycast through `{selection}`, *Use Selected Text as Source* and Quick Actions; Spotlight (Change Case, Translate Text).
- **On Hyprland:**
  - Add `omago selection`, or `omago stage selection:`, for a Hyprland binding.
  - Classify what PRIMARY holds: `text/uri-list` means files, a URL means a link, anything else is text.
  - If PRIMARY is empty, use the copy-shortcut fallback from 3.0 (2).
- **Why:** almost all of it exists already (Ctrl+G), and it is the Linux-native way to act on what's on screen.

**A5. Replace the selection with the result** · S · **should**
- **For the user:** uppercase, tidy JSON, translate or AI-fix text in place.
- **Seen in:** tinycast (Replace, or Preview then Replace, falling back to the clipboard on failure); Raycast (AI Commands → *Replace Selection*, Quick Fix).
- **How:** when omago hides, Hyprland refocuses the previous window and the selection is still active, so pasting with `wtype` replaces it.
- **Caveats:**
  - Terminals don't replace a selection when you paste.
  - Some apps drop the selection when they lose focus.
  - Default to preview first for actions that change the meaning of the text.
- **Why:** turns the existing text transforms into something used dozens of times a day.

**A6. Translate** · M · **should**
- **For the user:** `hello in german` inline, or translate the selection, with the language detected automatically.
- **Seen in:** Raycast, tinycast, Spotlight, Anyrun, Albert.
- **On Arch, choose a backend:**
  - The DeepL API, with the key in Secret Service through QtKeychain (BSD-3) or `secret-tool`.
  - A self-hosted LibreTranslate.
  - A local model through `omarchy models`. Check that it serves an OpenAI-compatible endpoint.
  - Bergamot through `translateLocally`.
  - `translate-shell` relies on an unofficial Google endpoint and is fragile.
- **Why:** high daily value for anyone working in several languages, and it builds on A4 and A5.

**A7. Paste sequentially (paste stack)** · S · **should**
- **For the user:** copy several things, then paste them one after another into a form.
- **Seen in:** Raycast (*Paste Sequentially*, which resets after a timeout).
- **How:**
  - `omago run clipboard:next paste`, bound in Hyprland; no key snooping needed.
  - Also "paste each in turn" for subjects collected with `,`.
- **Why:** small, and it fits the staging model omago already has.

**A8. Paste as plain text / choose a format** · S · **should**
- **For the user:** get rid of rich formatting.
- **Seen in:** Raycast.
- **How:** `wl-copy --type text/plain`, plus the list from `wl-paste --list-types` for *Paste as…*.

**A9. Text from images: OCR and QR codes** · S · **should**
- **For the user:** copy the text out of a screenshot, an image file or a clipboard image, or read a QR code.
- **Seen in:** Raycast (OCR of clipboard images, *Copy Text from Image/QR*, screenshot OCR search); Vicinae (text of clipboard images indexed).
- **On Omarchy:**
  - `tesseract` and `zbarimg` are installed, and `omarchy capture text` / `omarchy capture qr` handle a screen region *(local)*.
  - Add these as actions on image items.
  - **Later:** index OCR text of clipboard images and of `~/Pictures/Screenshots` in the background (Raycast's *Search Screenshots*).

**A10. Append the selection to the clipboard (merge)** · S · **later**
- **Seen in:** Alfred (double-tap ⌘C).
- **How:** a Hyprland binding to `omago run selection append-to-clipboard`.
- **Why later:** niche.

**A11. Dictionary** · S · **later**
- **Seen in:** Alfred, Albert, Anyrun, Sherlock.
- **How:** `dict` (dictd) or the Wiktionary API.
- **Why later:** low demand.

### 3.2 Files

**B1. Indexed file search across home** · M · **must**
- **For the user:** find any file by name, not just files in the configured folders.
- **Seen in:**
  - tinycast and Vicinae run their own indexers.
  - Raycast's new index honors `.gitignore`.
  - Walker runs `fd` live; PowerToys and Spotlight also search files.
- **On Arch/Hyprland:**
  - Omarchy ships `plocate` with a daily system timer *(local)*, but that index is up to a day old and system-wide.
  - **Plan:** keep a per-user database with `updatedb -l 0 -U ~ -o ~/.cache/omago/files.db --prunenames ".git node_modules …"`, refreshed by a systemd user timer about every 15 minutes, and query it with `plocate -d`.
  - **Freshness:** cover the gap with inotify watches on hot folders (Downloads, Desktop, Documents, the active terminal's directory) and with `fd` for live search inside a chosen folder (it respects `.gitignore`).
  - A Vicinae-style C++ indexer of its own would be L; avoid it at first.
- **Why:** the biggest gap against every reference launcher.

**B2. Recent files** · S · **must**
- **For the user:** what you opened lately, shown on an empty query in Files.
- **Seen in:** Vicinae, Raycast, Alfred.
- **How:** read `~/.local/share/recently-used.xbel`, which GTK apps and Nautilus write (present *(local)*), and merge in what omago itself opened.

**B3. Preview pane / Quick Look** · M · **should**
- **For the user:** look before opening.
- **Seen in:** tinycast, Vicinae, Raycast, Alfred, Walker.
- **How:**
  - Images through Qt; text through the first N KB in a monospace view.
  - PDF through `pdftoppm` as a subprocess, which avoids linking GPL poppler code; otherwise the freedesktop thumbnail cache (`~/.cache/thumbnails/…/md5(uri).png`) or the Thumbnailer D-Bus service.
  - Space toggles the pane, as Quick Look does.

**B4. Kind filters and scoped search** · S · **should**
- **For the user:** `/pdf report`, `/img`, `/dir`.
- **Seen in:** Spotlight, tinycast, Vicinae.
- **How:** QMimeDatabase on top of B1.

**B5. Share via LocalSend** · S · **should**
- **For the user:** send a file or the clipboard to a phone or another machine.
- **Seen in:** Walker.
- **How:** `omarchy share file|folder|clipboard` already exists *(local)*.

**B6. File content search** · M · **later**
- **Seen in:** Raycast (through the OS index), Alfred (`in`).
- **How:** `rg -l` inside a chosen folder. Omarchy has no content index; localsearch and tracker aren't installed.

**B7. Drag files out of the launcher** · S–M · **later**
- **Seen in:** tinycast, Walker.
- **How:** Qt Quick Drag with `text/uri-list` works on Wayland.
- **Why later:** low value for a keyboard-first launcher.

### 3.3 Apps and windows

**C1. Desktop-file actions as items** · S · **must**
- **For the user:** "Chromium: New Incognito Window" and similar, directly from search.
- **Seen in:** Vicinae (app sub-actions), Sherlock (context menu with a private window).
- **How:** parse the `Actions=` key and the `[Desktop Action …]` groups; launch their `Exec` lines through `uwsm-app`.
- **Why:** cheap, and it adds many useful items at once.

**C2. Uninstall an app** · S · **should**
- **For the user:** remove an app from its launcher entry.
- **Seen in:** tinycast; Walker (package removal).
- **How:**
  - `pacman -Qqo <desktop file>` finds the owning package; after confirmation, run `omarchy pkg drop <pkg>` in a terminal, which keeps the sudo prompt visible.
  - `flatpak uninstall` for Flatpaks; Omarchy's own removal for web apps.

**C3. Browser tab switcher** · M–L · **later**
- **Seen in:** Vicinae (extension plus native messaging).
- **How:** a small Chromium extension with a native-messaging host, Chromium-family browsers first. Don't use the remote-debugging port; it exposes full control of the browser.
- **Why later:** web apps are already focused correctly, and an extension is a separate product to maintain.

**C4. App sessions: a set of apps on given workspaces** · M · **later**
- **Seen in:** Walker (Niri Sessions).
- **How:** Hyprland exec with workspace rules, combined with omago's existing layouts.

**C5. Switch keyboard layout** · S · **later**
- **Seen in:** tinycast.
- **How:** `hyprctl switchxkblayout all next`, and the list of layouts from `hyprctl devices -j`.

**C6. Quit apps that sit idle** · **skip**
- **Seen in:** Raycast.
- **Why skip:** risks losing work for little gain on Linux.

**C7. Search the focused app's menu items** · **skip**
- **Seen in:** Raycast, tinycast, Spotlight.
- **Why skip:** not feasible on Hyprland; see 3.0 (4).

**C8. Hyper key** · **skip**
- **Seen in:** Raycast, tinycast.
- **Why skip:** keyboard remapping belongs in xkb or keyd. At most, document it.

### 3.4 System

**D1. Audio output and input picker, and set volume** · S · **should**
- **For the user:** "headphones" + Return switches output; `vol 40`.
- **Seen in:** Raycast, Vicinae, Walker; tinycast has volume only.
- **How:**
  - List devices with `pw-dump` or `wpctl status`.
  - Switch with `omarchy audio output set default <node-id> <sink>`, which moves running streams *(local)*.
  - Set the volume with `omarchy audio output volume +N`, which shows the OSD.

**D2. Bluetooth devices** · S · **should**
- **Seen in:** Raycast, Walker, Albert.
- **How:** `omarchy bluetooth list --json`, then `connect` or `disconnect` *(local)*.

**D3. Wi-Fi networks** · S · **should**
- **Seen in:** Raycast, Albert.
- **How:** `omarchy network wifi list --json` and `connect` *(local)*. The password goes in a masked Target field and is never stored by omago.

**D4. Media control / now playing** · S · **should**
- **Seen in:** Raycast, tinycast, Alfred, Walker, Albert, Sherlock.
- **How:** MPRIS over QtDBus (`org.mpris.MediaPlayer2.Player`: PlayPause, Next, Metadata). Talking D-Bus directly avoids a dependency on `playerctl`.

**D5. Timers and reminders** · S · **should**
- **For the user:** `timer 10 tea`.
- **Seen in:** Albert (timer, pomodoro), Walker (todo), Spotlight (timer actions).
- **How:** `omarchy reminder 10 "tea"`, and list or clear with `omarchy reminder show --json` and `clear` *(local)*.

**D6. Kill a process** · S · **should**
- **Seen in:** Albert.
- **How:** read `/proc`, sort by CPU or RSS, send SIGTERM and then SIGKILL. The README's `pick` example shows the demand; a built-in source makes it discoverable.

**D7. Search and install packages** · M · **should**
- **Seen in:** Walker (archlinuxpkgs, including AUR), Albert (pacman, aur), PowerToys (WinGet).
- **How:**
  - `expac -S` or `pacman -Ss` over the sync databases, plus the AUR RPC v5 search.
  - Install or remove in a floating terminal through `omarchy pkg add`, `pkg aur add` or `pkg drop` *(local)*.
  - Today the Omarchy menu only opens a TUI.

**D8. systemd units: start, stop, restart, logs** · S–M · **later**
- **Seen in:** PowerToys (Windows Services).
- **How:** systemd over D-Bus; user units directly, system units through polkit.

**D9. Focus session** · M (partial) · **later**
- **Seen in:** Raycast.
- **How on Hyprland:**
  - Do-not-disturb with `omarchy toggle notification silencing` *(local)*, plus a timer.
  - Close or move away windows of blocked classes on socket2 `openwindow` events.
  - Site blocking needs a Chromium managed policy (`URLBlocklist`, root) or an extension, so a full Focus mode is L.

**D10. Font browser** · S · **later**
- **Seen in:** Vicinae.
- **How:** `fc-list` with a QML preview; apply with `omarchy font set`.

**D11. Widgets on an empty query (now playing, weather, system load)** · **skip**
- **Seen in:** Raycast, tinycast, PowerToys (Dock).
- **Why skip:** the Omarchy shell bar already shows these. Duplicating them adds clutter.

### 3.5 Web, bookmarks, accounts

**E1. Quicklinks: upgrade Smart Links** · S · **must**
- **For the user:** one-word links to anything, such as a site, a search, a folder, an `obsidian://` or `vscode://` link, or a web app, with arguments.
- **Seen in:** Raycast, tinycast, Vicinae (Shortcuts), PowerToys (Bookmarks with an inline `{query}`), Ulauncher.
- **How:**
  - Use the A1 placeholder engine: several named `{argument}` values with defaults and options, plus `{selection}`, `{clipboard}` and `{date}`.
  - Targets can be file paths and custom schemes, not only http.
  - **Open With:** a given browser, a private window (C1), or **as an Omarchy web app** (`omarchy launch webapp <url>`). That last one is a uniquely Omarchy touch.
  - Favicons; *Save as Quicklink* on files and URLs; import of Raycast's quicklink JSON (`name`, `link`, `openWith`).
- **Why:** the plumbing exists, and every reference launcher has a richer version.

**E2. Browser bookmarks** · S · **must**
- **Seen in:** Alfred, Vicinae, Walker, Albert.
- **How:**
  - Read the `Bookmarks` JSON of every Chromium-family profile: `chromium`, `google-chrome`, `BraveSoftware/Brave-Browser`, `microsoft-edge`, `vivaldi`.
  - Read Firefox and Zen `places.sqlite`, opened read-only with `immutable=1` or copied, because the browser locks it.
  - Reload when the file's modification time changes.
  - Omarchy lets users choose between eight browsers *(local)*, so scan them all.

**E3. Browser history** · S–M · **later**
- **Seen in:** Vicinae; Albert (Firefox).
- **How:** a copy of Chromium's `History` SQLite database, or Firefox's places. Opt-in, for privacy.

**E4. Password manager lookup** · M · **should**
- **For the user:** copy or type a username, password or TOTP without opening the vault app.
- **Seen in:** Walker (1Password `op`, Bitwarden `rbw`, Proton Pass `pass-cli`), Albert (pass, rbw, lpass), Alfred (1Password bookmarks).
- **How:**
  - Query the CLI on demand and never cache secrets.
  - Copy with the password-manager hint and clear after N seconds, or type with `wtype`.
- **Why:** high value, but it needs careful UX for locked vaults.

**E5. SSH hosts** · S · **should**
- **Seen in:** Albert.
- **How:** parse `Host` entries in `~/.ssh/config`, following `Include`, and open a terminal with `ssh <host>`.

**E6. Offline API docs (Dash/Zeal docsets)** · M · **later**
- **Seen in:** Albert.
- **How:** docsets are a SQLite index plus HTML, opened in the browser.

**E7. Calendar / join the next meeting** · M · **later**
- **Seen in:** Raycast, tinycast, Sherlock (Teams).
- **Why later:** Omarchy has no calendar store, so this needs Google Calendar OAuth or CalDAV through vdirsyncer and khal.

**E8. Contacts** · **skip**
- **Why skip:** no common contacts store on Omarchy.

### 3.6 Developer tools

**F1. Run a shell command (`>`)** · S · **must**
- **For the user:** `> journalctl -fu …`.
- **Seen in:** Alfred, PowerToys, Walker (runner), Anyrun (shell), Albert.
- **How:**
  - Return runs it in a terminal through `omarchy launch terminal …`.
  - Ctrl+Return runs it in the background and hands stdout back as a Text subject. This fits omago's model, like Raycast's `fullOutput` scripts.
  - Complete executable names from `$PATH`; ↑ history comes for free.

**F2. Open projects** · S · **should**
- **For the user:** jump to a repository in the editor or a terminal.
- **Seen in:** Albert (JetBrains, Zed, Atom projects).
- **How:**
  - Find `.git` folders under the configured roots with B1 or `fd`.
  - Actions: open in the editor (`omarchy launch editor <path>`), a terminal there, or the file manager.

**F3. Script filters: dynamic results from a script** · M · **should**
- **For the user:** small integrations such as Jira, `gh` or Docker without a plugin runtime.
- **Seen in:** Alfred (Script Filter), Elephant (dynamic Lua menus), Albert (Python plugins and the older external-extension protocol).
- **How:**
  - A script with `@omago.output items` receives the query on each keystroke, debounced and killed when superseded.
  - It prints JSON items: `title`, `subtitle`, `arg`, `icon`, `actions`.
  - Separately, read `@raycast.argument2` and `argument3`; today only the first is read.
- **Why:** most of an extension API's value at a fraction of the cost.

**F4. Containers (docker/podman)** · S · **later**
- **Seen in:** Albert.
- **How:** `docker ps --format json`; start, stop, open logs.

**F5. tmux sessions** · S · **later**
- **Seen in:** PowerToys has Terminal profiles; this is the Linux analog.
- **How:** `tmux ls`, then attach in a terminal.

### 3.7 Extensibility and integration

**G1. Deeplinks: `omago://` and Copy Deeplink** · S · **should**
- **For the user:** a link in notes, bookmarks or a QR code that runs an omago sentence.
- **Seen in:** Vicinae (`vicinae://launch/…`, which also accepts `raycast://`), Raycast, PowerToys (*Copy command link*).
- **How:**
  - Register `x-scheme-handler/omago` in a `.desktop` file and set it with `xdg-mime`. Map links onto the existing `stage`/`run` grammar.
  - Confirm before a link runs a script or shell command.

**G2. Quick capture to a daily note** · S · **should**
- **For the user:** throw text into today's note without breaking flow.
- **Seen in:** Raycast (*Create Daily Note*), tinycast and Vicinae (notes).
- **How:** omago can already append text to a file. Add a "Daily Note" target at `~/Notes/YYYY-MM-DD.md` or a configured path.

**G3. Floating notes window** · M · **later**
- **Seen in:** Raycast, tinycast, Vicinae.
- **How:** a QML window with a Hyprland rule to float and pin it, over plain `.md` files.
- **Why later:** Omarchy already ships writing apps, and the app would grow a lot.

**G4. MCP server (`omago mcp`)** · M · **later**
- **For the user:** Claude Code and other agents can use omago's search, clipboard (opt-in), windows and sentences.
- **Seen in:** Raycast (v2.13), Vicinae (v0.30.1).
- **How:** a stdio MCP server with a per-tool allow-list.

**G5. Compact mode with a pinned-favorites row** · S · **later**
- **Seen in:** PowerToys, Raycast, tinycast.

**G6. Run Raycast extensions** · XL · **skip**
- Needs a Node runtime, a React reconciler, the Raycast API surface (only the type definitions are MIT) and store integration. Vicinae built a whole TypeScript runtime; tinycast embeds JavaScriptCore.
- QJSEngine can't run Node modules.
- Users who want Raycast extensions on Linux can use Vicinae.

**G7. Extension store** · **skip**
- It follows from G6.

**G8. Tray / menu-bar commands** · **skip**
- Hyprland has no menu bar, and the Omarchy shell bar has its own plugin system.

**G9. Cloud sync** · **skip**
- Keep everything users write as plain files under `~/.config/omago` and let dotfiles handle it.

### 3.8 AI

**H1. Quick AI answer in the launcher** · M · **should**
- **For the user:** ask, get the answer in place, then copy, paste or transform it.
- **Seen in:** Raycast, tinycast and Vicinae (Quick AI, which can also be the fallback); Alfred (*Brain Outsourcing*).
- **How:**
  - Keep the Smart Links to ChatGPT and Claude as the zero-setup default.
  - Add streaming SSE over QNetworkAccessManager to:
    - the Anthropic Messages API;
    - OpenAI-compatible endpoints (OpenAI, OpenRouter, Ollama, llama.cpp);
    - possibly `omarchy models`, if it serves such an endpoint (to be checked).
  - API keys go in Secret Service.
  - The answer becomes a Text Mode subject.

**H2. AI commands on the selection** · M · **should** (after H1, A4 and A5)
- **For the user:** fix grammar, rewrite, summarize, translate, or a custom prompt.
- **Seen in:** Raycast, tinycast, Vicinae (AI commands).
- **How:**
  - Prompts take `{selection}`, `{argument}` and `{clipboard}`.
  - Output is Replace, Preview or Copy. tinycast's defaults are sensible: grammar replaces, rewrite previews, summarize shows a panel.

**H3. Screen awareness** · M · **later**
- **Seen in:** Raycast.
- **How:** `grim -g` with the active window's geometry from `hyprctl activewindow -j`, sent to a vision model. Ask before each use, for privacy.

**H4. Skipped AI features**
- **AI chat window:** web apps and `omarchy agent` already cover it.
- **Dictation:** Omarchy has `omarchy dictation` with Voxtype, Hex or Superwhisper *(local)*.
- **Also skipped:** scheduled automations, ACP agent driving, and an MCP client.
- **Why:** outside a launcher's core, or already provided by Omarchy.

### 3.9 Shortlist

- **Must:**
  - A1 snippets with placeholders
  - A4 Universal Actions on the selection
  - B1 indexed file search
  - B2 recent files
  - C1 desktop actions
  - E1 quicklinks
  - E2 browser bookmarks
  - F1 shell runner
- **Should:**
  - Text: A2 import/export, A5 replace selection, A6 translate, A7 paste stack, A8 plain-text paste, A9 OCR and QR
  - Files: B3 preview, B4 kind filters, B5 LocalSend
  - Apps and system: C2 uninstall, D1–D7 (audio, Bluetooth, Wi-Fi, media, timers, kill process, packages)
  - Accounts and developer: E4 passwords, E5 SSH, F2 projects, F3 script filters
  - Integration and AI: G1 deeplinks, G2 daily note, H1 Quick AI, H2 AI commands
- **Later:** A3 built-in auto-expansion, A10, A11, B6, B7, C3–C5, D8–D10, E3, E6, E7, F4, F5, G3–G5, H3.
- **Skip:** C6, C7, C8, D11, E8, G6–G9, H4.

---

## 4. Licensing notes for an MIT omago

| Project | License | Reuse code in MIT omago? | Notes |
|---|---|---|---|
| tinycast | AGPL-3.0-or-later ([repo][tc-gh]) | **No, ideas only** | Its docs describe behavior in detail (insertion rules, uninstall matching, file-search filters). Reimplement from the description; don't port the Swift. |
| Vicinae | GPL-3.0 ([repo][vi-gh]) | **No, ideas only** | `src/typescript/api/package.json` says "ISC" for `@vicinae/api`, but that folder has no separate license file and the repo is GPL-3.0. Treat it as GPL unless the maintainers confirm otherwise. |
| Walker / Elephant | GPL-3.0 | **No, ideas only** | The provider TOML and Lua formats are fine as inspiration. |
| Ulauncher | GPL-3.0-or-later | **No, ideas only** | |
| Anyrun / Sherlock | GPL-3.0 | **No, ideas only** | |
| Espanso | GPL-3.0 | **No code** | Writing its YAML match files for interop (A2) and running it as a separate process is fine. |
| Albert | Albert license v1.1 ([LICENSE][alb-lic]) | **No, ideas only** | Source-available but not open source: personal use, no redistribution of modifications, binaries must not target Microsoft or Apple platforms. |
| Raycast app | Proprietary | **No** | Use the manual as an idea source; don't copy its text or icons, and don't use the Raycast name for omago features. |
| `raycast/extensions`, `raycast/script-commands`, `@raycast/api`, `@raycast/utils` | MIT ([npm][ra-npm]) | **Yes, with the copyright notice** | E.g. bundle or adapt individual script commands, or port an extension's logic. Keep the MIT notice and credit. |
| Alfred | Proprietary | **No** | Its Script Filter JSON is a published interface. Being compatible with it is interoperability, not copying. |
| PowerToys (incl. Command Palette) | MIT ([repo][pt-gh]) | **Yes, with the copyright notice** | C#/.NET for Windows, so little ports directly, but calculator function lists or matching heuristics could be adapted with attribution. |
| macOS Spotlight | Proprietary | **No** | Ideas only. |
| oma-cast fork | MIT | **Yes** | Already used and credited in the README. |

**Runtime dependencies:**
- Calling GPL command-line tools as separate processes leaves omago's MIT license untouched. That covers `wl-clipboard` (GPL-3.0+), `plocate` (GPL-2.0+), `bitwarden-cli` (GPL-3.0) and `qalc`.
- **Don't link** GPL libraries into the binary if omago should stay distributable under MIT terms alone: libqalculate (GPL-2.0) and poppler's GPL parts.
- **Fine to link or use:** Qt (LGPL-3, dynamic), QtKeychain (BSD-3), zbar (LGPL-2.1+, dynamic), tesseract (Apache-2.0), whisper.cpp (MIT), `wtype` (MIT), `fd` (MIT or Apache-2.0).
- Licenses come from pacman and GitHub metadata.

This is not legal advice.

[ra-npm]: https://www.npmjs.com/package/@raycast/api
[pt-gh]: https://github.com/microsoft/PowerToys
[esp-linux]: https://espanso.org/docs/install/linux/

---

## 5. Notes on the sources
- **Vicinae's TypeScript API license is ambiguous:** ISC in `package.json`, GPL-3.0 for the repository. Checked with `gh api` against `src/typescript/api/package.json`.
- **Release dates:** Raycast's 2026 dates come from its changelog; Vicinae's come from GitHub releases ("16 Dec" etc., year implied by the current page).
- **Spotlight sources:** Apple's newsroom post, and MacRumors for the 26.1 clipboard-retention options. I did not find an Apple support page covering Quick Keys.

## 6. Unverified or open points
- tinycast's Quicklinks, Custom commands, Fallbacks and Calendar detail pages were not read; only their names are confirmed.
- Whether Raycast or Vicinae has a built-in app uninstaller. Vicinae v0.29.0 mentions "an uninstall action" without saying for what.
- Whether Vicinae's v0.31 AI commands take the selection and can replace it.
- The exact syntax of Ulauncher's "Shortcuts"; the only source is secondary.
- Whether the clipboard history omago uses honors `x-kde-passwordManagerHint` or similar hints (A1, E4).
- Whether `omarchy models` exposes an OpenAI-compatible endpoint (A6, H1).
- What Hyprland's `sendshortcut` dispatcher is called under the 0.55+ Lua API. Omago doesn't need it; `wtype` works.
- Albert's snippet placeholders and Spotlight's content search and previews were not covered by the pages read (marked "?" in the matrix).
