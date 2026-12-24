# Omago

**A launcher and command palette for [Omarchy](https://omarchy.org)**, native to the desktop: one key opens a single search over your apps, every Omarchy action, a calculator, your clipboard, windows, files, snippets, quicklinks and your own scripts, and every result comes with the things you can do with it.

> **Status: in development.** Omago is being rebuilt as a native C++/Qt port of [omacast](https://github.com/typecraft-dev/oma-cast), the Raycast-style launcher plugin for Omarchy. The plan is in [`docs/SPEC.md`](docs/SPEC.md) and the order of work in [`docs/ROADMAP.md`](docs/ROADMAP.md). The earlier, Tuna-inspired Omago is kept on the branch [`tuna`](https://github.com/oliverwiemers/omago/tree/tuna) (tag `v0.1.0-tuna`).

## What it will do

- **Learn what you use.** Results are ranked with omacast's port of Raycast's root-search algorithm, plus frecency and learned search terms: type `ff`, pick Firefox, and `ff` keeps meaning Firefox.
- **Search everything Omarchy has.** Apps (focusing the window you already have open), every Omarchy menu action with its breadcrumbs, themes, windows, and the commands Omago brings itself.
- **Do the maths.** Units, percentages, dates, time zones, currencies and colours, right in the search.
- **Keep your clipboard**, find emoji, run Raycast-style script commands, place windows in 52 layouts, paste snippets and open quicklinks with arguments.
- **Stay out of the way.** A resident daemon opens the window in a frame, the theme and language follow Omarchy live, and nothing you type ever leaves your machine unless you asked it to.

## What works today

Phases 0 to 7 are done: the foundation, the root search over your apps and Omarchy's menu, the calculator, windows and themes, the clipboard and emoji, scripts and the shell, snippets, quicklinks and the web, and files. Phase 8, the selection and the system, is under way.

- **One search over apps and Omarchy's menu.** Desktop entries as Omarchy's launcher lists them (minus `launcher.hides`, hidden and `NoDisplay` entries), their desktop actions ("New Incognito Window") while you search, and every item of `omarchy-menu.jsonc` with your own overrides, breadcrumbs, live ✓ for toggles, fonts, kernels and power profiles, and submenus that open in place. Google and DuckDuckGo searches, and both as fallbacks for any query.
- **Ranking that learns.** omacast's port of Raycast's ranker and Flea's typed matcher, with frecency and learned search terms in `~/.local/share/omago/db/frecency.json`. An empty search shows Favorites, Suggestions, Commands and Applications; ↑ brings back earlier searches.
- **The window you already have.** ↵ on an app focuses its open window (by desktop id, `StartupWMClass` or a web app's URL, fetched from a minimized workspace and raised), once Omago has let go of the keyboard; Shift+↵ opens a new one.
- **Everything a row can do** on Ctrl+K: open in Omarchy's menu, copy the desktop id or command, show in the file manager, favourites in your order, aliases, Disable (with Undo), Reset Ranking. Ctrl+Shift+K says what a row is and where it comes from. Toasts carry Undo and Copy Error Message on Ctrl+T, copies are confirmed in Omarchy's OSD, and shutdown, reboot and log out ask first.
- **A calculator in the search.** Arithmetic and percentages (`20% of 50`, `$30 + 20%`), units with dimensions (`5 ft 11 in to cm`, data sizes, speeds, energy), dates and holidays (`days until christmas`, `3 days from now`), time zones (`time in tokyo`), currencies at the ECB's daily rates (`100 usd in eur`), colours with a swatch (`#7aa2f7`), bases (`255 to hex`) and unix time: omacast's calculator, ported with its golden tests. The answer is a card above the results: ↵ copies it, Ctrl+↵ pastes it into the window you came from, Ctrl+Shift+C copies question and answer, and Tab goes on calculating with it. What you copy or paste is kept in Calculator History (`~/.local/share/omago/db/calculator.json`), searchable, split into Today and Earlier, with Ctrl+D and Ctrl+Shift+D to delete. The grammar is English; numbers, dates, captions and number words follow your language.
- **Exchange rates only when you ask.** The ECB's rates are fetched the first time you type a conversion between currencies, kept for 12 hours in `~/.cache/omago/rates.xml`, and never fetched with `[calculator] exchange_rates = false`.
- **52 window layouts and more.** omacast's window commands, ported with its golden table: halves, thirds, quarters, sixths and the rest, with halves that cycle through ½, ⅔ and ⅓ when run again, Restore for each window, and gaps, borders and hyprbars' title bars counted. Omago adds Next and Previous Monitor, Move to Workspace 1–10 (in Omarchy's blocks per monitor), Minimize, Toggle Fullscreen and Always on Top. They show up while you search (`left half`, `maximize`), and `omago run builtin:window-management.leftHalf` runs one from a key binding without showing the window; what goes wrong is said in Omarchy's OSD.
- **Switch Windows**: every window, most recently used first, with its app's icon and its workspace as Omarchy's bar numbers it. ↵ switches to it (fetching it back if minimized), Ctrl+W closes it, and Ctrl+K moves it to another monitor or workspace or lays it out.
- **Switch Theme**: Omarchy's themes with a preview of each, opening on the one you use; ↵ applies it through `omarchy-theme-set`. It takes the place of the menu's theme row, and follows a theme set elsewhere.
- **Clipboard History.** Omago watches the clipboard itself (`wl-paste --watch`, as omacast does) and keeps text, links, colours, files and images with the app they were copied from, in `~/.local/share/omago` (private, `0600`). Pinned entries first, then Today, Yesterday and Earlier; Ctrl+P shows one type, and a pane beside the list shows the text, picture or colour with its details. ↵ pastes into the window you came from (through `wl-copy`'s input, then Shift+Insert, or Ctrl+Shift+V in a terminal), Ctrl+↵ copies, Ctrl+O opens a link or file, Ctrl+Shift+P pins. An image's text or QR code can be copied (`tesseract`, `zbarimg`). Copies from password managers and anything marked with their hint are never kept, and `[clipboard]` takes `history`, `keep` (`P1D` to `P1Y`, or `unlimited`; a week by default) and `ignore_applications`.
- **Paste as Plain Text and Paste Next.** Paste the clipboard without its formatting, or start Paste Sequentially from Here on an entry and paste the copies after it one by one with Paste Next.
- **Emoji & Symbols**: Unicode's emoji as a grid, with Pinned and Recently Used first, Omarchy's keywords searched along with the names, a category on Ctrl+P, skin tones, and ↵ to paste.
- **Pick Color**: `hyprpicker`, then the colour comes back as a search, where the calculator shows it with a swatch.
- **Snippets**: Markdown files in `~/.config/omago/snippets`, each with a `name:` and an optional `keyword:` in its header, found by either; Search Snippets (`omago toggle snippets`) shows the text beside the list. ↵ pastes into the window you came from, Ctrl+↵ copies. Raycast's placeholders are filled in as it pastes: `{clipboard}` (and `offset=` for older copies), `{selection}`, `{cursor}`, `{date}`, `{time}`, `{datetime}` and `{day}` with `format`, `offset` and `locale`, `{uuid}`, another `{snippet name="…"}`, and up to three `{argument}`s asked in pills beside the search field (text, or a dropdown with `options`), each with modifiers such as `| uppercase` or `| trim`. Create Snippet, and Edit Snippet (Ctrl+E) on any snippet, write its name, text and keyword right in the window (Tab between them, Ctrl+↵ saves; one left without saving comes back as it was, and Esc asks before it goes); Open in Editor is there too. Save Selection as Snippet keeps what is selected, and a clipboard entry can be saved as one.
- **Quicklinks**: links with the same placeholders, in `~/.config/omago/quicklinks.json` (and `[[links]]` in `config.toml`), opened in the browser, a private window or as an Omarchy web app, whichever each one says, with the others on Ctrl+↵ and Ctrl+K; any scheme or a path works too. Google, DuckDuckGo, Wikipedia, YouTube, GitHub, Stack Overflow, the Arch Wiki, ChatGPT and Claude come with it, and Create Quicklink adds one in pills. Any quicklink can be a fallback, offered below the results for whatever you typed ("Use as Fallback"). Text you typed reaches the browser through a private page that removes itself, never in another program's arguments.
- **A typed URL opens directly**: `omarchy.org/manual` or `localhost:8080` is listed first, ↵ opens it.
- **Browser bookmarks** from every Chromium-family profile (Chromium, Chrome, Brave, Edge, Vivaldi, Helium, Opera) and from Firefox, Zen and LibreWolf, while you type and in Search Bookmarks (`omago toggle bookmarks`). They are read where the browsers keep them, Firefox's from a private copy since the browser holds it locked, and again in the background when one changed; `[search] bookmarks = false` leaves them out. Quicklinks and bookmarks show their sites' icons from the browsers' own favicon caches, without asking the sites.
- **Files**: recent files first (GTK's list and what you opened through Omago), then your home folder as you type, in Search Files (`omago toggle files`) and the root search. Omago keeps its own index in `~/.cache/omago` (private), walked in the background, again on a show once it is a quarter of an hour old and when Downloads, Desktop or Documents change; hidden folders, `node_modules`, build folders and other folders on another disk are left out. A typed path (`~/Downloads/`, `/etc/`) lists that folder, and Tab goes into one. A pane shows the text, picture, PDF page (`pdftoppm`) or video frame (`ffmpeg`), or the type's icon, with its details; Ctrl+P keeps folders, documents, pictures, audio and video, PDFs or code. ↵ opens, Ctrl+↵ shows it in the file manager, Ctrl+O opens it with another app (the file type's default first), Ctrl+E in the editor, and the actions copy the path, name or the file itself, open a terminal there, share it through Omarchy's share menu, or move it to the trash, with Undo. Git repositories are projects, found from the root search and opened in the editor. `[files]` takes `index`, `hidden`, `ignore` and `root_search`.
- **Text actions on the selection**: `omago selection` opens Omago on what is selected in the window in front (the primary selection; if that is empty, Omago presses Ctrl+C for you and puts the clipboard back afterwards, never in a terminal, and `[selection] copy_fallback = false` turns that off). What fits comes first: open a link, open or show selected files, format JSON, decode Base64 or a URL. Then 25 transforms, each with a preview: UPPERCASE to kebab-case and the other programmers' cases, trim, join, sort, reverse or deduplicate lines, a slug, URL and Base64 coding, SHA-256, formatted or minified JSON, and a count of characters, words and lines. ↵ replaces the selection, Ctrl+↵ copies, and Tab keeps transforming the result. Text Actions on Clipboard, Tab on a text in Clipboard History, and the Text Actions fallback for any query open the same view on that text; text can also be searched with your fallbacks or saved as a snippet.
- **Translate**: `hello in german`, `bonjour to english` or `translate hallo to da` in the search shows the translation as a card, as the calculator shows its answer (↵ copies, Ctrl+↵ pastes, Tab opens its text actions). Translate among the text actions puts the selection or any text into your language, or into English when it is in yours already, and ↵ replaces the selection; typing there picks one of 81 other languages, by its name in English, in your language or in itself. It uses Google Translate's keyless web endpoint, so **the text goes to Google**: only for a query that names a language (a moment after the last key) or when you choose Translate, in the body of an HTTPS request, never in an address or another program's arguments. Nothing is kept on disk. `[translate]` takes `enabled`, `inline` (the card in the search), `language` and `second_language`.
- **Audio and media**: Switch Audio Output and Switch Audio Input list what can be heard or used now (unplugged ports and monitors left out), with the volume and a ✓ on the one in use, and ↵ switches through Omarchy's own command, which moves the running streams along. `vol 40` sets the volume and `vol +10` or `vol -5` moves it, through Omarchy's volume command and its OSD; Mute or Unmute Audio and Mute or Unmute Microphone are there too. Play or Pause Media, Next Track and Previous Track talk to the player that plays (MPRIS over D-Bus, no `playerctl` needed) and say what it plays.
- **Bluetooth, Wi-Fi and keyboard layouts**: Bluetooth Devices lists the paired devices with their battery, ↵ connects, disconnects or pairs, and Search for New Devices listens for six seconds. Wi-Fi Networks lists what is in range with its signal, security and bands, and ↵ joins one; a network that needs a password asks for it in a masked field, hands it to Omarchy on stdin (never in a program's arguments) and forgets it when the window hides. Turn Bluetooth On or Off and Turn Wi-Fi On or Off say how it ended. Switch Keyboard Layout lists the layouts in Hyprland's config by their xkb names, and Next Keyboard Layout moves on. All of it goes through Omarchy's own commands and Hyprland.
- **Reminders, timers and processes**: `timer 10 tea`, `timer 1h30m` or `remind me in 20 minutes to call Ada` sets a reminder from the search field. It is kept as Omarchy keeps its own (a systemd user timer named `omarchy-reminder-…`), so the bar's indicator counts it and `omarchy reminder show` lists it, but its message stays in a file only you can read and never goes into a program's arguments: when the time is up, the timer runs `omago reminder <unit>` and Omago shows the message as a notification. Upcoming Reminders lists what is waiting, Omago's and Omarchy's, and ↵ cancels one; Cancel All Reminders asks first. Quit a Process lists your own processes, most memory first, with the app's name and icon where it has one; ↵ asks the process to quit and Ctrl+↵ ends it at once, each after asking, and a process ID that has meanwhile gone to another process is left alone.
- **Snippets and quicklinks in and out**: `omago import snippets <file>` takes Raycast's snippet export or an espanso match file or folder (its cursor, clipboard, dates and choices become Omago's placeholders; shell variables are never run), and `omago import quicklinks <file>` Raycast's quicklinks. `omago export snippets [raycast|espanso]` and `omago export quicklinks` print them. What is there already is left alone.
- **Coming from omacast**: `omago import omacast` adds its aliases, favourites, disabled commands, what it learned, Calculator and Clipboard History and emoji to Omago's. Nothing Omago has is replaced, and omacast's files are only read.
- **Script Commands**: your scripts in `~/.config/omago/scripts` with Raycast's `@raycast.*` headers (title, icon, mode, `needsConfirmation`, `refreshTime`, up to three arguments as text, password or dropdown pills beside the search field; Tab goes through them) and Omago's own `@omago.*` ones (`@omago.input stdin` adds a pill whose text goes to the script's standard input rather than its arguments, `@omago.output text` shows its output to copy or paste). They run through a login shell in their folder, and the arguments are the only text in their command line. `silent` says the last line in Omarchy's OSD (over the shell's socket, never in another program's arguments), `compact` in a toast, `fullOutput` streams the output with its ANSI colours (Ctrl+R runs it again, Ctrl+. stops it), and `inline` shows the last line as the row's subtitle, run again while the window is shown. `omago run script:<path> --arg …` runs one from a key binding.
- **Script filters**: a script with `# @omago.output items` gets the query on its standard input as you type (a pause after the last key, a run for an older query stopped) and answers with rows: Alfred's Script Filter JSON (`title`, `subtitle`, `arg`, `uid`, `icon`, `text.copy`, `url` or `quicklookurl`) or plain lines, which Omago ranks itself. ↵ opens an item's link or runs the script again with its `arg`.
- **`>` runs a shell command**: ↵ in a terminal, which stays with the command in its history; Ctrl+↵ right here, with its output shown. Tab completes the program's name from `$PATH`, and ↑ brings back earlier commands. bash reads the command from a private file that removes itself, never from its arguments.
- **`omago pick`**, Omago as dmenu: `git branch --format='%(refname:short)' | omago pick --prompt Branch` lists the lines, ranked as you type, and prints the one you pick, exactly as it came. `--multi` lets Tab mark several, printed one a line; `--files` shows the lines as files with their folder and icon; closing without a pick exits with 1. The lines travel over Omago's socket, never in arguments.
- **Your settings as files**: favourites, aliases and disabled commands in `~/.config/omago/commands.json`, read again when you edit it.
- **A resident daemon and a small client.** `omago` (or `omago toggle`), `show`, `hide`, `daemon`, `quit`, `run <command id>`, `selection`, `reminder <unit>`, `pick`, `import omacast`, `import snippets` and `quicklinks`, `export`, `call <method> [json]`, `--version` and `--help`. `omago toggle clipboard` (or `emoji`, `files`, `snippets`, `bookmarks`, `themes`, `windows`) opens that view from a key binding and hides it again on the second press. The client is linked against QtCore only and starts in about 3 ms; it hands the command to the daemon over `$XDG_RUNTIME_DIR/omago.sock`, and starts the daemon if none answers.
- **A window that is already there.** The daemon keeps its layer-shell surface (namespace `omago`) mapped while hidden, so a show is one commit: the first frame reaches the compositor under a millisecond after the client starts, on the monitor Hyprland has focused. Keys typed right after the hotkey land in the search field.
- **The card**: search field, list and a footer with the primary action and `Actions Ctrl K`, following Omarchy's theme, corner radius, text size and language live (English, German and Danish so far, plus Omarchy's own translations of its menu). A compact mode shows only the search field until you type.
- **Settings** in `~/.config/omago/config.toml`, read again on save; a mistake is shown in the footer with its line.
- **`--demo`**: a made-up desktop with its own daemon (`omago --demo show`), for screenshots and trying things without touching the real one.

To use it, install it for your user, start the daemon at login and bind a key to the client, for example in Hyprland's Lua config `o.launch_on_start("omago daemon")` and `o.bind("ALT + SPACE", "Omago", "omago toggle")`.

Hyprland handles Super binds before any window sees them, so Super+J/K reach Omago only inside a submap of its own. Omago enters it only while it is shown and Super is held, so every other binding (the Print key, the volume keys) keeps working while it is open, and only if your config defines it; mark the hotkey `submap_universal` so it still closes Omago from inside:

```lua
o.bind("ALT + SPACE", "Omago", "omago toggle", { submap_universal = true })
hl.define_submap("omago", function()
  hl.bind("SUPER + F24", hl.dsp.no_op()) -- a submap needs one bind to exist
end)
```

## Keys

| Key | What it does |
|---|---|
| ↵ / Shift+↵ | Run the row's first action / open a new window |
| Ctrl+↵, Ctrl+Shift+↵ | The second and third action |
| Ctrl+K (Alt+K with vim keys) | All actions of the row, filtered as you type |
| Ctrl+Shift+K | About the row |
| Ctrl+1…9 | Open the nth row |
| Ctrl+T | The toast's actions (Undo, Copy Error Message) |
| ↑ ↓, Ctrl+N (emacs) or Ctrl+J/K (vim), Super+J/K | Move |
| PgUp / PgDn, Ctrl+↑ / Ctrl+↓ | Eight rows, or to the next section |
| ↑ in an empty search | Earlier searches |
| Ctrl+P | All, Applications or Commands; one type in Clipboard History and Search Files, one category in Emoji & Symbols |
| ← → | Move in the emoji grid |
| Ctrl+Shift+F, Ctrl+Alt+↑/↓ | Add or remove a favourite, move it |
| Ctrl+Shift+C, Alt+Shift+D | Copy the desktop id, command or link (an emoji's name), disable the command |
| Ctrl+O, Ctrl+Shift+P | Open a clipboard link or file, or a file with another app; pin or unpin an entry or emoji |
| Tab, Shift+Tab | Keep calculating with the calculator's answer; keep transforming a text, or open a clipboard text's text actions; go into a folder; through a script's argument pills; complete a program after `>`; mark a line in `omago pick --multi` |
| Ctrl+R, Ctrl+. | Run a script again, stop it |
| Ctrl+E, Ctrl+S | Edit a snippet in the window, or open a file in the editor; save the snippet (also Ctrl+↵) |
| Ctrl+D, Ctrl+Shift+D | Delete a snippet, quicklink, Calculator or Clipboard History entry, or all entries; move a file to the trash; forget a recently used emoji, or all |
| Ctrl+W | Close the window in Switch Windows |
| Esc, Shift+Esc, Ctrl+[ or Backspace in an empty field | Back one step, back to the start, back one view |
| Ctrl+= / Ctrl+- / Ctrl+0 | Zoom, remembered |
| F1 or ? | All of these |

The search stays for `pop_to_root_timeout` seconds after Omago hides (90 by default, `[window]` in `config.toml`), selected so typing replaces it. `[search] navigation = "vim"` switches to Ctrl+J/K, `[search] bookmarks = false` keeps the browsers' bookmarks out, and `[window] mode = "compact"` to the compact card. `[calculator]` takes `exchange_rates`, `clock` (`"auto"`, `"12h"` or `"24h"`), `rem_to_px` and `work_hours_per_day`, and `[windows]` the `screen_gap` and `window_gap` the layouts leave, in pixels.

## Build and test

```sh
bin/build          # configure and build into build/
bin/test           # build, then run every test offscreen
bin/measure-open   # on Hyprland: time 20 shows of a demo window, kept mapped and remapped
```

The build makes two programs: `build/omago`, the client, and `build/omago-daemon`, the window, which installs to `lib/omago/`. `omago daemon` turns into the daemon, so autostart runs `omago daemon`.

```sh
cmake --install build --prefix ~/.local   # install for this user
omago quit                                # then start `omago daemon` again
```

## Credits

Omago is a port of [omacast](https://github.com/typecraft-dev/oma-cast) by typecraft and the omacast contributors (MIT), whose reconstruction of Raycast's behaviour it follows. Snippets and quicklinks use Raycast's placeholder grammar, from its public documentation. Its typed matcher is a port of [Flea](https://github.com/thisisgm/flea) (MIT). The emoji list is Unicode's (Unicode License v3), as omacast bundles it, and the emoji keywords are Omarchy's, read where Omarchy keeps them. Raycast, Alfred, Vicinae, tinycast, Walker, Albert and PowerToys inspired features from their public documentation; none of their code is used.

## License

MIT, see [LICENSE](LICENSE).
