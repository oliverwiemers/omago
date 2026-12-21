# Omago

**A launcher and command palette for [Omarchy](https://omarchy.org)**, native to the desktop: one key opens a single search over your apps, every Omarchy action, a calculator, your clipboard, windows, files, snippets, quicklinks and your own scripts, and every result comes with the things you can do with it.

> **Status: in development.** Omago is being rebuilt as a native C++/Qt port of [omacast](https://github.com/typecraft-dev/oma-cast), the Raycast-style launcher plugin for Omarchy. The plan is in [`docs/SPEC.md`](docs/SPEC.md) and the order of work in [`docs/ROADMAP.md`](docs/ROADMAP.md). The earlier, Tuna-inspired Omago is kept on the branch [`tuna`](https://github.com/oliverwiemers/omago/tree/tuna) (tag `v0.1.0-tuna`).

## What it will do

- **Learn what you use.** Results are ranked with omacast's port of Raycast's root-search algorithm, plus frecency and learned search terms: type `ff`, pick Firefox, and `ff` keeps meaning Firefox.
- **Search everything Omarchy has.** Apps (focusing the window you already have open), every Omarchy menu action with its breadcrumbs, themes, windows, and the commands Omago brings itself.
- **Do the maths.** Units, percentages, dates, time zones, currencies and colours, right in the search.
- **Keep your clipboard**, find emoji, run Raycast-style script commands, place windows in 52 layouts, paste snippets and open quicklinks with arguments.
- **Stay out of the way.** A resident daemon opens the window in a frame, the theme and language follow Omarchy live, and nothing you type ever leaves your machine unless you asked it to.

## Build and test

```sh
bin/build   # configure and build into build/
bin/test    # build, then run every test offscreen
```

## Credits

Omago is a port of [omacast](https://github.com/typecraft-dev/oma-cast) by typecraft and the omacast contributors (MIT), whose reconstruction of Raycast's behaviour it follows. Raycast, Alfred, Vicinae, tinycast, Walker, Albert and PowerToys inspired features from their public documentation; none of their code is used.

## License

MIT, see [LICENSE](LICENSE).
