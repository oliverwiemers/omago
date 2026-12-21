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

Phase 0, the foundation, is done; nothing to search yet beyond a made-up list of apps.

- **A resident daemon and a small client.** `omago` (or `omago toggle`), `show`, `hide`, `daemon`, `quit`, `call <method> [json]`, `--version` and `--help`. The client is linked against QtCore only and starts in about 3 ms; it hands the command to the daemon over `$XDG_RUNTIME_DIR/omago.sock`, and starts the daemon if none answers.
- **A window that is already there.** The daemon keeps its layer-shell surface (namespace `omago`) mapped while hidden, so a show is one commit: the first frame reaches the compositor under a millisecond after the client starts, on the monitor Hyprland has focused. Keys typed right after the hotkey land in the search field.
- **The card**: search field, list and a footer with the primary action and `Actions Ctrl K`, following Omarchy's theme, corner radius, text size and language live (English, German and Danish so far).
- **Settings** in `~/.config/omago/config.toml`, read again on save; a mistake is shown in the footer with its line.
- **`--demo`**: a made-up desktop with its own daemon (`omago --demo show`), for screenshots and trying things without touching the real one.

To use it, install it for your user, start the daemon at login and bind a key to the client, for example in Hyprland's Lua config `o.launch_on_start("omago daemon")` and `o.bind("ALT + SPACE", "Omago", "omago toggle")`.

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

Omago is a port of [omacast](https://github.com/typecraft-dev/oma-cast) by typecraft and the omacast contributors (MIT), whose reconstruction of Raycast's behaviour it follows. Raycast, Alfred, Vicinae, tinycast, Walker, Albert and PowerToys inspired features from their public documentation; none of their code is used.

## License

MIT, see [LICENSE](LICENSE).
