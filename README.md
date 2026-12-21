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

Phases 0 and 1 are done: the foundation, and the root search over your apps and Omarchy's menu.

- **One search over apps and Omarchy's menu.** Desktop entries as Omarchy's launcher lists them (minus `launcher.hides`, hidden and `NoDisplay` entries), their desktop actions ("New Incognito Window") while you search, and every item of `omarchy-menu.jsonc` with your own overrides, breadcrumbs, live ✓ for toggles, fonts, kernels and power profiles, and submenus that open in place. Google and DuckDuckGo searches, and both as fallbacks for any query.
- **Ranking that learns.** omacast's port of Raycast's ranker and Flea's typed matcher, with frecency and learned search terms in `~/.local/share/omago/db/frecency.json`. An empty search shows Favorites, Suggestions, Commands and Applications; ↑ brings back earlier searches.
- **The window you already have.** ↵ on an app focuses its open window (by desktop id, `StartupWMClass` or a web app's URL, fetched from a minimized workspace and raised), once Omago has let go of the keyboard; Shift+↵ opens a new one.
- **Everything a row can do** on Ctrl+K: open in Omarchy's menu, copy the desktop id or command, show in the file manager, favourites in your order, aliases, Disable (with Undo), Reset Ranking. Ctrl+Shift+K says what a row is and where it comes from. Toasts carry Undo and Copy Error Message on Ctrl+T, copies are confirmed in Omarchy's OSD, and shutdown, reboot and log out ask first.
- **Your settings as files**: favourites, aliases and disabled commands in `~/.config/omago/commands.json`, read again when you edit it.
- **A resident daemon and a small client.** `omago` (or `omago toggle`), `show`, `hide`, `daemon`, `quit`, `call <method> [json]`, `--version` and `--help`. The client is linked against QtCore only and starts in about 3 ms; it hands the command to the daemon over `$XDG_RUNTIME_DIR/omago.sock`, and starts the daemon if none answers.
- **A window that is already there.** The daemon keeps its layer-shell surface (namespace `omago`) mapped while hidden, so a show is one commit: the first frame reaches the compositor under a millisecond after the client starts, on the monitor Hyprland has focused. Keys typed right after the hotkey land in the search field.
- **The card**: search field, list and a footer with the primary action and `Actions Ctrl K`, following Omarchy's theme, corner radius, text size and language live (English, German and Danish so far, plus Omarchy's own translations of its menu). A compact mode shows only the search field until you type.
- **Settings** in `~/.config/omago/config.toml`, read again on save; a mistake is shown in the footer with its line.
- **`--demo`**: a made-up desktop with its own daemon (`omago --demo show`), for screenshots and trying things without touching the real one.

To use it, install it for your user, start the daemon at login and bind a key to the client, for example in Hyprland's Lua config `o.launch_on_start("omago daemon")` and `o.bind("ALT + SPACE", "Omago", "omago toggle")`.

Hyprland handles Super binds before any window sees them, so Super+J/K reach Omago only inside a submap of its own. Omago enters it while it is shown, but only if your config defines it; mark the hotkey `submap_universal` so it still closes Omago from inside:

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
| Ctrl+P | All, Applications or Commands |
| Ctrl+Shift+F, Ctrl+Alt+↑/↓ | Add or remove a favourite, move it |
| Ctrl+Shift+C, Alt+Shift+D | Copy the desktop id or command, disable the command |
| Esc, Shift+Esc, Ctrl+[ or Backspace in an empty field | Back one step, back to the start, back one view |
| Ctrl+= / Ctrl+- / Ctrl+0 | Zoom, remembered |
| F1 or ? | All of these |

The search stays for `pop_to_root_timeout` seconds after Omago hides (90 by default, `[window]` in `config.toml`), selected so typing replaces it. `[search] navigation = "vim"` switches to Ctrl+J/K, and `[window] mode = "compact"` to the compact card.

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

Omago is a port of [omacast](https://github.com/typecraft-dev/oma-cast) by typecraft and the omacast contributors (MIT), whose reconstruction of Raycast's behaviour it follows. Its typed matcher is a port of [Flea](https://github.com/thisisgm/flea) (MIT). Raycast, Alfred, Vicinae, tinycast, Walker, Albert and PowerToys inspired features from their public documentation; none of their code is used.

## License

MIT, see [LICENSE](LICENSE).
