# Settings

Part of the [RIDE51 manual](README.md).

**File ▸ Settings...** (Ctrl+Alt+S) has the IDE's settings, a page each:

- **Appearance**: the style, *retro* (text mode, as the IDEs of the time)
  or *modern*, the color theme, and the zoom: everything twice, three or
  four times as large (the font stays sharp), or *Auto*: as the desktop says.
  In the modern style, **Font** is *System*, RIDE51's own (the default),
  or a monospaced font installed in the system (JetBrains Mono, Consolas,
  Cascadia Mono, DejaVu Sans Mono...) at the **Size** chosen; the zoom
  makes either larger. The retro style always uses its own font. A font
  that is uninstalled later gives RIDE51's own until it is back.
- **Keymap**: RIDE51's keys, Borland C++ 3.1's or IntelliJ IDEA's, and
  any key of any command changed over them.
- **Editor**: line numbers, whitespace, indent guides, right margin,
  matching brace, auto-indent.
- **Code Style**: tabs or spaces, tab size, indentation, right margin,
  trailing spaces and the final line feed on saving; for every language
  or for one.

A project can have its own code style (Project settings ▸ Code Style),
over the IDE's.

## The panels

The panels can be moved to another side, floated, put in a window of
their own, hidden and maximized; the Window menu and each panel's menu
(≡) have it. The layout is kept; Window ▸ Layouts saves others and goes
back to the default. **Window ▸ Toolbar** shows or hides the toolbar.

## Where settings are kept

In `config/` inside RIDE51's folder:

| File | What it keeps |
|------|---------------|
| `config/ride51/settings.json` | The IDE's settings, the layout, whether the toolbar shows |
| `config/ride51/projects.json` | The recent projects (File ▸ Recent projects) |
| `config/ride51/platforms/` | Each platform's settings (Tools ▸ Platform settings) |
| `config/ride51/tools.json` | Where your own tools are (Locate...) |
| `config/ride51/catalog/` | Your own compilers, tools and libraries ([the catalog](06-catalog.md)) |
| `config/ride51/workspace.json` | Breakpoints, watches and recent files of files without a project |
| `config/ride-zx/`, `config/ride-cpc/`, `config/ride-dos/` | The emulators' |
| `config/themes/` | Your own color themes, for RIDE51 and the emulators |

A project's settings are in its `ride51.json`, and your state of it
(active configurations, breakpoints, watches, recent files) in its `.ride51/`.

## Your own themes

The built-in themes are in `data/themes/` (Borland, Dark, Light,
Monochrome), one JSON file each: a name and a color for every part of the
screen. To make one of your own, copy one of them into `config/themes/`
under another file name and change its `name` and its colors; RIDE51,
ride-zx, ride-cpc and ride-dos list it with the others from their next start. Leave the
files in `data/` as they are: RIDE51 stops at the start, saying which
file, when one is missing or damaged.
