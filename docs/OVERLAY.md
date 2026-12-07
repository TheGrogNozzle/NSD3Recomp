# The overlay menu

The overlay menu is a menu of our own, drawn over the game on Windows, Linux and macOS. It
has every Mods setting the Options menu has, and pages that you (or a mod) write in a
simple text file.

- **Open or close it:** `F10`, or a controller's two middle buttons pressed together (Back +
  Start, View + Menu, Minus + Plus; with the PS4's data the touch pad + Options).
- **Use it:** the mouse, the keyboard (arrow keys, Space or Enter, Escape) or the controller
  (d-pad or left stick; the confirm button chooses, the back button goes back or closes).
  Up and down move through a page's rows; left and right, or L1 and R1, change page.
- While it is open the game gets no keys, mouse or controller input. The game keeps running.

Changes take effect as they do on the Options pages: most at once, a few (marked "takes
effect when the game restarts") at the next start. **Restart now** restarts the game.

It is drawn with [Dear ImGui](https://github.com/ocornut/imgui) (MIT), whose source the build
downloads at a fixed version (`cmake/Overlay.cmake`; releases carry it in `toolchain/imgui`).
Phones, tablets and the headless builds have no overlay menu. Build with `-DD3_OVERLAY=OFF` to
leave it out.

## Pages of your own

Every `.json` file in the `menus` folder of your save folder is a page (or several), read each
time the menu opens; **Reload menu files** reads them again while it is open. The first time the
menu opens it makes the folder with `example.json.txt` in it: rename that to `example.json` to
try it.

```json
{
  "page": "My build",
  "rows": [
    {"text": "Settings"},
    {"label": "Run speed", "command": "set run_speed 1|1.5|2|3", "help": "Walk and run faster."},
    {"label": "Pick up legendaries", "command": "item qol AutoPickup"},
    {"label": "Frame counter", "command": "on fps"},
    {"text": "Cheats"},
    {"label": "Level 70", "button": "cheat level 70", "help": "Takes the hero to level 70."}
  ]
}
```

A file can also hold several pages: `{"pages": [{"page": ..., "rows": [...]}, ...]}`. Lines
starting with `//` and a comma after the last item are allowed.

Each row is one of:

| Row | What it shows |
|---|---|
| `{"text": "..."}` | A heading line. |
| `{"label": "...", "command": "..."}` | A setting: a checkbox or a list of values. |
| `{"label": "...", "button": "..."}` | A button that runs a command. |

Any row can have `"help"`: the line shown at the bottom while the cursor is on the row.

**Setting commands** are the ones the Options pages use (`src/mods/mod_rows.h`), so any
setting in [MODS.md](MODS.md) can go on a page:

| Command | Row |
|---|---|
| `on <setting>` | A checkbox that sets the setting to 1 or 0. |
| `item <setting> <item>` | A checkbox for one item of a list setting, e.g. `item qol InstantPortal`. |
| `set <setting> <value>\|<value>\|...` | A list of values; a value can carry a label after `=`, e.g. `set fps_cap -1=60\|120\|0=none`. |

Put `*` after the command word (`set*`, `on*`) for a setting that is only read at start, and `!`
(`on!`) for one whose items are saved with heroes: turning it off then asks for a second press.

**Button commands:**

| Command | What it does |
|---|---|
| `cheat <line>` | Runs a cheats command, as `cheats/commands.txt` does: `cheat level 70`, `cheat paragon 100`, `cheat gold 1000000`. |
| `theme <request>` | Changes the season theme: a season number, `off` or `Season`. |
| `set <setting> <value>` | Chooses that value. |
| `restart` | Restarts the game. |

A file that can't be read is named in red at the bottom of the page list, with the line, and in
`d3.log`.

## For developers

- `src/host/overlay.cpp`: the ImGui context, the queued input (the window's events arrive on the
  main thread, ImGui runs on the render thread) and the controller mapping.
- `src/host/overlay_menu.cpp`: the pages: the settings rows (`src/mods/mod_rows.h`), then the menu
  files, and a small JSON reader for them.
- The renderers draw it last, over everything: `OverlayDraw` in `src/gfx/vulkan/nvn_vulkan.cpp`
  (dynamic rendering into the window's image) and `DrawOverlay` in `src/gfx/metal/nvn_metal.mm`.
- `src/host/window.cpp` sends it the keys, mouse and controller while it is open, and opens it
  with F10 or the middle buttons.
- Window places are kept in `overlay.ini` in the save folder.
