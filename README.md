# Bonito

A keyboard launcher for Omarchy that works in sentences. Pick a thing, pick what to do with it, and, when the action needs one, pick a target: *Budget 2027.ods → Open With… → Omacalc*. Most of the time the sentence is one word and Return, because the action Bonito offers first is the one you wanted.

![Bonito with a file, the action Open With…, and an app as its target](docs/screenshot.png)

It finds your apps, files, open windows, the Omarchy menu, Omarchy's themes, emoji, the clipboard history, your own scripts and web searches; it converts units, currencies, time zones and colours, and picks a colour from the screen; it puts windows in halves, thirds and quarters, or on another monitor or workspace; it learns which result you mean by what you type; and it follows your Omarchy theme and language as they change.

Built with **Qt Quick (QML)** and the Material style, like Omarchy's own apps. The C++ side compiles to a single executable with the QML embedded in it. It stays running after its first start, so the window is there the moment you press the key.

## How it works

The window has a slot for each part of the sentence:

1. **Subject.** Type a few letters of anything. Letters match in order, not only at the start: `ff` finds Firefox, `b27` finds Budget 2027.ods. The list underneath shows the other matches.
2. **Action.** Tab moves on to what can be done with the subject, with the usual action already chosen. Type to pick another: `ow` for Open With…, `tr` for Move to Trash.
3. **Target.** Actions that end in `…` take one more thing: the app to open a file with, the folder to move it to, the text to send to a search.

Return runs the sentence from any slot, and Ctrl+Return runs the second action instead: Open New Window rather than switching to the one open, Copy rather than Open for a file. The footer says what each would do. With nothing typed, ↑ brings back the commands run lately, one per press, as a shell does; ↓ goes the other way. What you pick for a few letters is remembered, so the next time those letters put it first, and an action you prefer for an item becomes its default.

Some things to try:

| Type | Then | What happens |
| --- | --- | --- |
| `fire` | Return | Firefox opens, or its window comes to the front if it is already running |
| `notes` | Tab `ow` Tab `ed` Return | The file opens in the app you picked |
| `.` `6*7+12` | Return | `54` is copied; Text Mode works out what you type |
| `.` `5 ft in cm`, `15% of 240`, `days until 24 dec`, `time in tokyo` | | Units, percentages, dates and time zones are worked out too |
| `.` `3 weeks from now`, `unix 1767225600`, `2 kg 500 g in lb`, `24 px to rem` | | So are dates counted forward or back, Unix time, mixed units, and stylesheet sizes |
| `.` `100 dkk in usd`, `€25 to sek`, `9 pm PST tomorrow`, `15:00 in tokyo` | | Currencies at the European Central Bank's rate of the day, and a time of day from one zone to another |
| `.` `#ff8800 to rgb`, `rgb(255 136 0) as hsl`, `hsl(32, 100%, 50%) in hex` | | Colours from one way of writing them to another, with the colour beside the answer |
| `.` `6*7` | Tab `keep` Return | Keep Calculating: the answer stays in Text Mode to go on with, `42` then `/ 6` |
| `color` | Return | Bonito steps aside for Omarchy's colour picker; the colour you click comes back to copy, paste or convert |
| `left half` | Return | The window behind moves to the left half; again for two thirds, again for one third |
| `next mon` | Return | The window behind goes to the next monitor, its place and size kept in proportion |
| `open win` `→` `fire` | Tab `ws` Tab `3` Return | Firefox's window goes to workspace 3 of its monitor, numbered as Omarchy's bar numbers them |
| `nord` | Return | Omarchy switches to the Nord theme |
| `.` `{"a":1}` | Tab `json` Return | The JSON comes back indented, ready to copy |
| `wiki` | Return, type `bonito`, Return | A Smart Link searches the web with what you typed |
| `claude` | Return, type a question, Return | ChatGPT and Claude are Smart Links too: the question opens in a new chat |
| `bonito fish recipes` | Return | Nothing has that name, so the Smart Links offer to search for it; the one you use most comes first |
| `down` | → | Steps into the folder; ← steps back out |
| `report` `,` `budget` | Tab `mt` Tab `doc` Return | Both files move to the folder: the comma collects several subjects |
| `.` `Gate B14` | Tab `lar` Return | Shows the text across the screen in large type |

### What it finds

| Source | What is in it |
| --- | --- |
| Applications | Every app with a launcher entry, minus the ones Omarchy hides |
| Files | Your home folder and the usual folders in it, to a depth you can set |
| Open Windows | Every window on any workspace: Switch To, Close, Move to Workspace…, or any window layout |
| Window Layouts | Maximize, center, halves, thirds, fourths, quarters, move to an edge, the next or previous monitor, and Restore, for the window behind the launcher |
| Themes | Omarchy's themes, with their previews; Return applies one |
| Omarchy Menu | Everything in the Omarchy menu as a searchable command |
| Smart Links | Web searches that take what you type, such as Wikipedia and the Arch Wiki, and a new chat with ChatGPT or Claude |
| Scripts | Your own scripts in `~/.config/bonito/scripts` |
| Emoji | Stepped into rather than searched, so they don't crowd the list |
| Clipboard History | Omarchy's clipboard history; Return pastes the entry |
| Current Selection, Current Clipboard, Last Download | What is selected in the window behind, what was copied last, the newest file in Downloads |
| Combo Keys | Your Combo Mode keys by name, with the group they are in, for the ones you don't remember |
| Bonito | Its own commands: Color Picker, Keyboard Shortcuts, Open Configuration File, Rescan Sources, Quit Bonito |

→ on a source steps into it, and with nothing typed the window lists the sources.

### Modes

- **Fuzzy** (Ctrl+1) is the search above.
- **Text** (Ctrl+2, or `.`) takes what you type as text: a calculation, a web address, a path, or words to copy, paste, append to a file, or send to a Smart Link or script. Actions change it too: upper, lower and title case, trimmed, as a slug, counted, URL- or Base64-encoded and decoded, as a SHA-256 hash, or JSON indented. The result comes back as the next subject. Typing a number followed by an operator switches to it by itself. `.` on text you have picked, a clipboard entry or a result, opens that text to change, and the action Keep Calculating takes an answer into Text Mode to go on with.
- **Combo** (Ctrl+4) runs a command per key, one key after another: `t` for a terminal, `o` then `s` for an Omarchy screenshot. The keys are yours to define, and each can be found by name in the search as well.

## Shortcuts

| Key | Action |
| --- | --- |
| Return | Run, or go on to the target |
| Ctrl+Return | Run the second action |
| Tab / Shift+Tab | Next / previous part of the command |
| ↑ ↓, Page Up / Page Down | Move in the list |
| ↑ with nothing typed | The commands run lately, the last one first |
| Alt+1 … Alt+9 | Run the result in that place |
| → ← | Into a folder or source, and back |
| `,` | Add another subject |
| `.` | Type text or a calculation, or change the text picked |
| `'` | Edit the selection as text |
| Backspace | Clear what was typed, or step back |
| Esc | Leave Text Mode or a group of Combo keys, otherwise close |
| Ctrl+1 / Ctrl+2 / Ctrl+4 | Fuzzy, Text, Combo Mode |
| Ctrl+K | Choose the action |
| Ctrl+G | Take the text selected in the window behind |
| Ctrl+V | Take the clipboard |
| Ctrl+C | Copy the selection |
| Ctrl+Shift+C | Copy the command as a `bonito run` line, for a key binding or a script |
| Alt+. | Repeat the last action on the current subject |
| Ctrl+R | Read the sources again |
| F1, Ctrl+? | Show or hide the shortcuts |
| Ctrl+W | Close |
| Ctrl+Q | Quit Bonito |

## Install

Bonito isn't in the Omarchy Package Repository. Build it and install it for your user:

```bash
omarchy-pkg-add base-devel cmake qt6-base qt6-declarative qt6-svg qt6-wayland layer-shell-qt tomlplusplus
bin/build
cmake --install build --prefix ~/.local
```

It then shows up in the app launcher. Bonito never changes your Omarchy configuration, so binding a key is yours to do, in `~/.config/hypr/bindings.lua`:

```lua
o.bind("ALT + SPACE", "Bonito", "bonito toggle")
```

The first press starts it; from then on it stays in the background and answers at once. To have it ready from login, add `o.launch_on_start("bonito daemon")` to `~/.config/hypr/autostart.lua`.

## Command line

```text
bonito [toggle]                           Show the launcher, or hide it
bonito show | hide                        Show it, or hide it
bonito daemon                             Start in the background without showing it
bonito stage <subject> [action] [target]  Show it with a command filled in
bonito run <subject> [action] [target]    Run a command without showing it
bonito text [text]                        Show it in Text Mode, holding the text
bonito combo                              Show it in Combo Mode
bonito pick [--files] [--prompt <name>]   Pick one of the lines on standard input and print it
bonito rescan                             Read the sources again
bonito quit                               Stop the running Bonito
bonito --demo                             A made-up desktop instead of yours, for trying it out
```

A subject or target is an item's id (`app:firefox`, `file:~/notes.md`, `text:hello`, `link:Wikipedia`), a path (`.` is the folder you are in), or `-` for the text on standard input. The action Copy Item ID gives the id of anything, and Ctrl+Shift+C in the launcher copies the whole command as a line to paste. That makes any sentence a key binding:

```lua
o.bind("SUPER + SHIFT + W", "Search Wikipedia", "bonito stage link:Wikipedia")
o.bind("SUPER + SHIFT + SPACE", "Bonito Text", "bonito text")
```

`pick` makes the launcher a chooser for shell scripts: the lines it is given are the only results, the one picked is printed, and closing the window instead exits with 1. `,` picks several, one per line. With `--files` the lines are paths and show as files.

```bash
ps -eo pid=,comm= | bonito pick --prompt Kill | awk '{print $1}' | xargs -r kill
git branch --format='%(refname:short)' | bonito pick --prompt Switch | xargs -r git switch
ls ~/Downloads/*.pdf | bonito pick --files | xargs -r xdg-open
echo "some text" | bonito stage - upper
bonito stage .
```

## Configuration

`~/.config/bonito/config.toml` holds only what differs from the defaults, and is read again as you save it. Open Configuration File in the launcher creates it with every setting as a commented example. A mistake in it is shown in the window with its line number.

```toml
[settings]
results_delay = 0.0          # seconds before the list shows; Down shows it at once
typing_timeout = 2.5         # seconds of pause after which typing starts over; 0 is never
navigation = "arrows"        # "arrows", "emacs" (Ctrl+N/P/F/B) or "vim" (Ctrl+J/K/L/H)
backspace = "clear"          # "clear" or "delete"
space = "normal"             # "normal", "text" or "target"
text_when_no_results = false # go to Text Mode when nothing matches, rather than offer a web search
exchange_rates = true        # fetch the day's rates from the European Central Bank to convert currencies
max_results = 60

[sources]                    # "search", "browse" (only by stepping into it) or "off"
emoji = "browse"
clipboard = "browse"
themes = "search"
layouts = "off"
combo = "search"             # the Combo keys by name; "browse" by default

[aliases]                    # an abbreviation that always finds one item
ff = "app:firefox"

[files]
ignore = ["node_modules", "build"]

[[files.folders]]            # a list here replaces the default folders
path = "~/Projects"
depth = 2

[[links]]                    # a list here replaces the default Smart Links
name = "Arch Wiki"
url = "https://wiki.archlinux.org/index.php?search={{input}}"

[[items]]                    # text of your own to find by name
name = "shrug"
value = '¯\_(ツ)_/¯'

[[combo]]                    # a list here replaces the default Combo Mode keys
key = "t"
label = "Terminal"
command = "omarchy-launch-terminal"

[[combo]]                    # a key can open a group of further keys
key = "w"
label = "Web"
  [[combo.bindings]]
  key = "g"
  url = "https://github.com"
```

A Combo key leads to exactly one of `command`, `item` (with an optional `action`), `url`, `text`, `search`, or `bindings`. In a Smart Link, `{{input}}` is what you type, `{{input|plusify}}` the same with `+` for spaces, and `{{clipboard}}` what was copied last.

### Scripts

Any executable file in `~/.config/bonito/scripts` is an item you can run. Comments at its top say how:

```bash
#!/bin/bash
# @bonito.name Shout
# @bonito.subtitle Uppercase what it is given
# @bonito.input stdin-required
# @bonito.output text
tr '[:lower:]' '[:upper:]'
```

- `input`: `arguments` (the default), `stdin` or `none`; add `-required` (`stdin-required`) when it can't run without.
- `output`: `text` hands what the script prints back as the next subject, `files` does the same with the paths it prints, and by default the output is ignored.
- `mode background` runs it without waiting for it.

Send to Script… passes text or files to a script, so scripts work as actions too.

Scripts written for Tuna (`@tuna.name` and the rest) are read the same way. So are Raycast script commands, for what the two share: `@raycast.title` is the name, `@raycast.description` the subtitle, `@raycast.icon` an emoji, an image or an icon name, `@raycast.mode` `fullOutput` or `inline` hands the output back while `compact` and `silent` run in the background, and `@raycast.argument1` becomes the text it asks for. Only the first argument is read, and a `@bonito.` line wins over a Raycast one.

## Requirements

Omarchy with Hyprland. At run time Bonito uses what Omarchy already has: `uwsm-app` to start apps, `hyprctl` for windows, `omarchy` for themes, `wl-clipboard` and `wtype` to copy and paste, `gio` for the trash, `hyprpicker` for colours, `curl` for exchange rates, and `xdg-open`.

What Bonito learns, the last fifty commands for ↑ among it, is kept in `~/.local/state/bonito/learning.json`; delete it to start over. Text you type for a command, such as a search, is not kept. Nothing leaves the machine except the web address you choose to open and, once you convert a currency, a request for the day's exchange rates to the European Central Bank, at most twice a day. The rates are kept in `~/.cache/bonito/rates.xml`, and `exchange_rates = false` turns this off.

## Build

```bash
bin/build
```

This produces a single `bonito` binary in `build/`. It needs a C++17 compiler, `cmake`, Qt 6 (`qt6-base`, `qt6-declarative`, `qt6-svg`, `qt6-wayland`), `layer-shell-qt` and `tomlplusplus`.

## Test

```bash
bin/test
```

Builds, then runs every test offscreen: the matching, the learning, the calculator, the configuration, each source, the actions against a fake desktop, and the real window driven by key presses. CI runs the same on Arch on every push.

To see the window without touching your own desktop, `omarchy agent look app -- ./build/bonito --demo` draws it offscreen with made-up apps and files.

## What's next

Ideas, roughly in the order they would be useful:

- Snippets with placeholders, and a file search that goes beyond the indexed folders.
- `bonito doctor` and a setup command that prints the binding to add.
- A package in the Omarchy Package Repository.

## Credits

Bonito's way of working, a subject, an action and a target, comes from [Tuna](https://tunaformac.com) for the Mac, which has it from Quicksilver. Bonito is an independent app written from Tuna's public documentation and introduction videos; it contains no Tuna code and is not affiliated with it. If you are on a Mac, use Tuna.

On Omarchy, [oma-cast](https://github.com/typecraft-dev/oma-cast) showed how well a launcher fits the desktop (the Omarchy menu as commands, switching to a window that is already open). The window layouts are a port of the Window Management commands in [this fork of it](https://github.com/oliverwiemers/oma-cast) (MIT), gaps, borders and titlebars included, and [tinycast](https://github.com/abue-ammar/tinycast) is another take worth a look.

## License

MIT. See [LICENSE](LICENSE).
