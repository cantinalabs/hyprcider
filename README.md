<img src="docs/images/icon.png" width="128" alt="Hyprcider icon">

# Hyprcider

[Hyprland](https://hypr.land)'s tiling, keybindings, config and `hyprctl` on macOS.

Bring your `hyprland.lua` or `hyprland.conf` and your Mac windows tile the way
your Linux ones do. No config yet? Hyprcider writes Hyprland's default one and a
guide walks you through the rest. It works with **System Integrity Protection on**.

> Hyprcider is an independent project. It isn't made or endorsed by the Hyprland developers.

- [Features](#features)
- [Installation](#installation)
- [First launch](#first-launch)
- [Default keybindings](#default-keybindings)
- [Configuration](#configuration)
- [Default hyprland.lua](#default-hyprlandlua)
- [Stacking windows](#stacking-windows)
- [Workspaces and macOS Desktops](#workspaces-and-macos-desktops)
- [Scripting with hyprctl](#scripting-with-hyprctl)
- [Bars and widgets with quickzsh](#bars-and-widgets-with-quickzsh)
- [What carries over from Linux](#what-carries-over-from-linux)
- [Limits on macOS](#limits-on-macos)
- [Troubleshooting](#troubleshooting)
- [Contributing](#contributing)

## Features

- **Tiling that never leaves a hole.** Dwindle, master, scrolling and monocle layouts, per workspace if you like.
- **Your config, unchanged.** `hyprland.lua` with Hyprland's Lua API (objects, queries, events, timers), or
  `hyprland.conf` read by Hyprland's own parser. It reloads when you save it, with the red error bar.
- **Your keybindings.** All bind flags, submaps, mouse binds, key chords, long presses.
- **Mouse.** Super + left drag rearranges windows, Super + right drag resizes them, and focus follows the pointer.
- **Animations** with your curves and springs, that change course when you do.
- **Coloured borders**, gradients included.
- **Stacking.** Drop windows on one another by the title bar and switch between them like tabs. Optional.
- **Settings per display setup.** Scrolling on the MacBook alone, dwindle at the desk: plug a display in and the windows glide over.
- **Window and workspace rules**, matched on Linux class names too: a rule for `firefox` finds Firefox.app.
- **`hyprctl`, its JSON and the event socket**, so scripts keep working.
- **Your workspaces at a glance.** The menu bar shows the current one, and an overview shows them all: drag windows from one to another.
- **Find anything.** Type to jump to an open window, or call up a sheet with all your shortcuts.
- **Trackpad gestures**, such as a swipe between workspaces.
- **Picks up where it left off.** After a restart, windows return to their workspaces, splits and stacks. After a crash, hidden windows come back on screen.
- **Settings without code**, from the menu bar icon: Super key, gaps, border colours (yours or your wallpaper's), layouts, animations, keybindings, apps.
  Search them, back them up, or start from a preset.

## Installation

You need:

- macOS 26. Older versions back to 14 may work, but haven't been tested.
- Xcode 16 or newer, or its command line tools (`xcode-select --install`)
- CMake 3.24 or newer (`brew install cmake`)

Clone this repository, then in its folder:

```sh
scripts/install.sh
```

That builds `Hyprcider.app`, puts it into your Applications folder and opens it. If Hyprcider is already running, it is quit first.
The [guide](#first-launch) then asks for the Accessibility permission.

No administrator account? `scripts/install.sh --to ~/Applications` works too. `--no-open` installs without quitting or opening anything.

Hyprcider has no Dock icon: look for it in the menu bar. Opening the app again while it runs shows its settings.

**`hyprctl`** is inside the app. To use it in your own shell, add this to `~/.zshrc`:

```sh
export PATH="$PATH:/Applications/Hyprcider.app/Contents/MacOS"
```

The version is at the bottom of the settings window.

**Updating:** `git pull`, then `scripts/install.sh` again. Your config and settings stay. macOS ties the Accessibility
permission to the exact build, so it asks for it again after an update. If you have a code signing certificate, for example from
Xcode, sign with it every time and the permission stays:

```sh
security find-identity -v -p codesigning             # lists yours
HYPRCIDER_SIGN="name from the list" scripts/install.sh
```

The app then contains the name on that certificate, so keep this for your own Mac.

**Uninstalling:** turn off *Open Hyprcider at login* in its settings, quit it from the menu bar icon and move
`Hyprcider.app` to the Trash. What it may have left behind: `~/Library/LaunchAgents/local.hyprcider.login.plist`,
`~/Library/Logs/hyprcider.log`, `~/Library/Logs/hyprcider/`, and `hyprcider-settings.conf` and `.hyprcider-welcome-done` in
`~/.config/hypr`. Remove Hyprcider from the Accessibility list as well.

**Building without installing:**

```sh
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j                       # build/hyprcider, to run from a terminal
ctest --test-dir build --output-on-failure   # optional
cmake --build build --target app             # build/Hyprcider.app
```

## First launch

A guide opens and takes you through:

1. **Accessibility.** macOS only lets an app move other apps' windows once you allow it in System Settings >
   Privacy & Security > Accessibility. Started from a terminal, the permission belongs to that terminal app.
2. **Your Super key.** Command, Control or Option. The guide shows which Mac shortcuts each one costs you with *your* config.
3. **The shortcuts to know**, read from your config.
4. **Choices:** open at login, stacking, focus follows the mouse, borders, animations.
5. **macOS settings that get in the way**, such as Stage Manager. Hyprcider tells you about them and doesn't change them.

The guide is also in the menu bar icon's menu, along with Settings, Reload Config and Quit.
Quitting leaves your windows where they are and brings back those on hidden workspaces.

To try Hyprcider on one app and leave the rest alone, quit it and run
`/Applications/Hyprcider.app/Contents/MacOS/hyprcider --only-pid PID` in a terminal.

## Default keybindings

These are Hyprland's. Super is Command unless you choose another key.

| Keys | What it does |
|---|---|
| Super + Q | Open a terminal (kitty, or the terminal app you have) |
| Super + C | Close the window |
| Super + E | Open a new Finder window on the current Desktop |
| Super + R | Open the app launcher |
| Super + V | Float the window, or tile it again |
| Super + J | Turn the split |
| Super + P | Pseudo-tile: keep the window's own size inside its tile |
| Super + arrow keys | Move the focus |
| Super + 1 … 0 | Go to workspace 1 … 10 |
| Super + Shift + 1 … 0 | Take the window to workspace 1 … 10 |
| Super + S | Show or hide the scratchpad |
| Super + Shift + S | Put the window in the scratchpad |
| Super + scroll | Next or previous workspace |
| Super + left drag | Rearrange windows |
| Super + right drag | Resize windows |
| Super + M | Quit Hyprcider |

With Command as Super, these win over the Mac's own Command + C, V, Q, M and so on while Hyprcider runs.
There are two ways around that, both in Settings:

- **Use Control for copy, paste, undo and other ⌘ shortcuts.** Control + C copies, Control + V pastes, Control + Z undoes, and
  so on for every ⌘ shortcut with a letter, number or sign, while Super keeps your Hyprland shortcuts. Shortcuts of your own
  that use Control win. In terminals add Shift, as on Linux: Control + C still stops a program there.
- **Choose Control or Option as Super.** Your Hyprland shortcuts move to that key and ⌘ stays the Mac's.

## Configuration

Hyprcider reads the first of these it finds:

1. `~/.config/hypr/hyprland.lua` (current Hyprland)
2. `~/.config/hypr/hyprland.conf` (older Hyprland)

or the file you name with `-c PATH`. The [Hyprland wiki](https://wiki.hypr.land) describes everything they can hold.

**The settings window** never edits your config. Its changes go to `hyprcider-settings.conf` next to it and apply on top.
*Undo All Changes* removes them. **Backup and Presets** saves them to a file, reads such a file back, or applies a ready-made look. An imported
file can't run anything by itself, and the commands its shortcuts would run are shown before you agree.

**Mac-only options** live under `hyprcider`, a category Hyprland doesn't have. Guard them so the same file still loads on Linux:

```lua
if tostring(hl.version()):find("hyprcider") then
    hl.config({ hyprcider = {
        super_key          = "cmd",   -- "cmd", "ctrl" or "option"
        control_shortcuts  = false,   -- Control + C, V, Z, ... do what Command + C, V, Z, ... do
        title_bar_stacking = true,    -- stack windows by dropping one on another by its title bar
        borders            = true,    -- draw general.border_size and its colours
        border_colors      = "config", -- "wallpaper" takes the colours from your wallpaper instead
        drop_preview       = true,    -- while dragging, show where the window will land
        menu_bar_workspace = true,    -- show the current workspace in the menu bar
        remember_arrangement = true,  -- put windows back where they were after a restart
    } })
end
```

### Settings per display setup

Any option can have another value while certain displays are connected. In Settings, open **Displays**, pick the displays
and choose what should differ. Everything left at *As usual* follows your normal settings.

In `hyprland.lua`, scrolling on the MacBook's own display and your usual layout everywhere else:

```lua
if tostring(hl.version()):find("hyprcider") then
    hl.monitor_setup({ displays = "laptop", config = {
        general   = { layout = "scrolling" },
        scrolling = { column_width = 0.5 },
    } })
end
```

In `hyprland.conf`, one option per line:

```ini
monitorsetup = laptop, general:layout, scrolling
monitorsetup = laptop, scrolling:column_width, 0.5
```

| Displays | Applies with |
|---|---|
| `laptop` | only the MacBook's own display |
| `external` | only one external display, such as with the lid closed |
| `multiple` | two or more displays |
| `{ "Built-in Retina Display", "DELL U2720Q" }` | exactly these. `hyprctl monitors` shows the names. In `hyprland.conf`, put ` + ` between them |

Exact displays win over the general kinds, and later lines win over earlier ones. A workspace rule with its own layout keeps it.

When a display comes or goes, Hyprcider waits 0.3 seconds for things to settle, then moves every window once. It remembers
the arrangement of each layout, so your splits are back when you return to the desk, and a display that returns gets its workspaces back.
It remembers until you quit.

## Default hyprland.lua

With no config, Hyprcider writes this file to `~/.config/hypr/hyprland.lua`, with a few lines about the Super key above it.
It is Hyprland's own example config (BSD-3-Clause), unchanged, and also in [`examples/hyprland.lua`](examples/hyprland.lua).

<details>
<summary>Show the whole file</summary>

```lua
-- This is an example Hyprland Lua config file.
-- Refer to the wiki for more information.
-- https://wiki.hypr.land/configuring/

-- Please note not all available settings / options are set here.
-- For a full list, see the wiki

-- You can (and should!!) split this configuration into multiple files
-- Create your files separately and then require them like this:
-- require("myColors")


------------------
---- MONITORS ----
------------------

-- See https://wiki.hypr.land/configuring/core/monitors/
hl.monitor({
    output   = "",
    mode     = "preferred",
    position = "auto",
    scale    = "auto",
})


---------------------
---- MY PROGRAMS ----
---------------------

-- Set programs that you use
local terminal    = "kitty"
local fileManager = "dolphin"
local menu        = "hyprlauncher"


-------------------
---- AUTOSTART ----
-------------------

-- See https://wiki.hypr.land/configuring/core/autostart/

-- Autostart necessary processes (like notifications daemons, status bars, etc.)
-- Or execute your favorite apps at launch like this:
--
-- hl.on("hyprland.start", function () 
--   hl.exec_cmd(terminal)
--   hl.exec_cmd("nm-applet")
--   hl.exec_cmd("waybar & hyprpaper & firefox")
-- end)


-------------------------------
---- ENVIRONMENT VARIABLES ----
-------------------------------

-- See https://wiki.hypr.land/configuring/core/environment-variables/

hl.env("XCURSOR_SIZE", "24")
hl.env("HYPRCURSOR_SIZE", "24")


-----------------------
----- PERMISSIONS -----
-----------------------

-- See https://wiki.hypr.land/configuring/core/advanced-configuration/permissions/
-- Please note permission changes here require a Hyprland restart and are not applied on-the-fly
-- for security reasons

-- hl.config({
--   ecosystem = {
--     enforce_permissions = true,
--   },
-- })

-- hl.permission("/usr/(bin|local/bin)/grim", "screencopy", "allow")
-- hl.permission("/usr/(lib|libexec|lib64)/xdg-desktop-portal-hyprland", "screencopy", "allow")
-- hl.permission("/usr/(bin|local/bin)/hyprpm", "plugin", "allow")


-----------------------
---- LOOK AND FEEL ----
-----------------------

-- Refer to https://wiki.hypr.land/configuring/core/config-options/
hl.config({
    general = {
        gaps_in  = 5,
        gaps_out = 20,

        border_size = 2,

        col = {
            active_border   = { colors = {"rgba(33ccffee)", "rgba(00ff99ee)"}, angle = 45 },
            inactive_border = "rgba(595959aa)",
        },

        -- Set to true to enable resizing windows by clicking and dragging on borders and gaps
        resize_on_border = false,

        -- Please see https://wiki.hypr.land/configuring/extra/tearing/ before you turn this on
        allow_tearing = false,

        layout = "dwindle",
    },

    decoration = {
        rounding       = 10,
        rounding_power = 2,

        -- Change transparency of focused and unfocused windows
        active_opacity   = 1.0,
        inactive_opacity = 1.0,

        shadow = {
            enabled      = true,
            range        = 4,
            render_power = 3,
            color        = 0xee1a1a1a,
        },

        blur = {
            enabled   = true,
            size      = 3,
            passes    = 1,
            vibrancy  = 0.1696,
        },
    },

    animations = {
        enabled = true,
    },
})

-- Default curves and animations, see https://wiki.hypr.land/configuring/core/animations/
hl.curve("easeOutQuint",   { type = "bezier", points = { {0.23, 1},    {0.32, 1}    } })
hl.curve("easeInOutCubic", { type = "bezier", points = { {0.65, 0.05}, {0.36, 1}    } })
hl.curve("linear",         { type = "bezier", points = { {0, 0},       {1, 1}       } })
hl.curve("almostLinear",   { type = "bezier", points = { {0.5, 0.5},   {0.75, 1}    } })
hl.curve("quick",          { type = "bezier", points = { {0.15, 0},    {0.1, 1}     } })

-- Default springs
hl.curve("easy",           { type = "spring", mass = 1, stiffness = 238.1191, damping = 24.21279333 })

hl.animation({ leaf = "global",        enabled = true,  speed = 10,   bezier = "default" })
hl.animation({ leaf = "border",        enabled = true,  speed = 5.39, bezier = "easeOutQuint" })
hl.animation({ leaf = "windows",       enabled = true,  speed = 4.79, spring = "easy" })
hl.animation({ leaf = "windowsIn",     enabled = true,  speed = 4.1,  spring = "easy",         style = "popin 87%" })
hl.animation({ leaf = "windowsOut",    enabled = true,  speed = 1.49, bezier = "linear",       style = "popin 87%" })
hl.animation({ leaf = "fadeIn",        enabled = true,  speed = 1.73, bezier = "almostLinear" })
hl.animation({ leaf = "fadeOut",       enabled = true,  speed = 1.46, bezier = "almostLinear" })
hl.animation({ leaf = "fade",          enabled = true,  speed = 3.03, bezier = "quick" })
hl.animation({ leaf = "layers",        enabled = true,  speed = 3.81, bezier = "easeOutQuint" })
hl.animation({ leaf = "layersIn",      enabled = true,  speed = 4,    bezier = "easeOutQuint", style = "fade" })
hl.animation({ leaf = "layersOut",     enabled = true,  speed = 1.5,  bezier = "linear",       style = "fade" })
hl.animation({ leaf = "fadeLayersIn",  enabled = true,  speed = 1.79, bezier = "almostLinear" })
hl.animation({ leaf = "fadeLayersOut", enabled = true,  speed = 1.39, bezier = "almostLinear" })
hl.animation({ leaf = "workspaces",    enabled = true,  speed = 1.94, bezier = "almostLinear", style = "fade" })
hl.animation({ leaf = "workspacesIn",  enabled = true,  speed = 1.21, bezier = "almostLinear", style = "fade" })
hl.animation({ leaf = "workspacesOut", enabled = true,  speed = 1.94, bezier = "almostLinear", style = "fade" })
hl.animation({ leaf = "zoomFactor",    enabled = true,  speed = 7,    bezier = "quick" })

-- Ref https://wiki.hypr.land/configuring/core/rules/workspace-rules/
-- "Smart gaps" / "No gaps when only"
-- uncomment all if you wish to use that.
-- hl.workspace_rule({ workspace = "w[tv1]", gaps_out = 0, gaps_in = 0 })
-- hl.workspace_rule({ workspace = "f[1]",   gaps_out = 0, gaps_in = 0 })
-- hl.window_rule({
--     name  = "no-gaps-wtv1",
--     match = { float = false, workspace = "w[tv1]" },
--     border_size = 0,
--     rounding    = 0,
-- })
-- hl.window_rule({
--     name  = "no-gaps-f1",
--     match = { float = false, workspace = "f[1]" },
--     border_size = 0,
--     rounding    = 0,
-- })

-- See https://wiki.hypr.land/configuring/layouts/dwindle-layout/ for more
hl.config({
    dwindle = {
        preserve_split = true, -- You probably want this
    },
})

-- See https://wiki.hypr.land/configuring/layouts/master-layout/ for more
hl.config({
    master = {
        new_status = "master",
    },
})

-- See https://wiki.hypr.land/configuring/layouts/scrolling-layout/ for more
hl.config({
    scrolling = {
        fullscreen_on_one_column = true,
    },
})

----------------
----  MISC  ----
----------------

hl.config({
    misc = {
        force_default_wallpaper = -1,    -- Set to 0 or 1 to disable the anime mascot wallpapers
        disable_hyprland_logo   = false, -- If true disables the random hyprland logo / anime girl background. :(
    },
})


----------------
---- LAYERS ----
----------------

hl.config({
    layers = {
        allow_new_top_layers_over_existing_fullscreen = true, -- Set to false to make newly mapped top layers render below existing covering fullscreen window
    },
})


---------------
---- INPUT ----
---------------

hl.config({
    input = {
        kb_layout  = "us",
        kb_variant = "",
        kb_model   = "",
        kb_options = "",
        kb_rules   = "",

        follow_mouse = 1,

        sensitivity = 0, -- -1.0 - 1.0, 0 means no modification.

        touchpad = {
            natural_scroll = false,
        },
    },
})

hl.gesture({
    fingers = 3,
    direction = "horizontal",
    action = "workspace"
})

-- Example per-device config
-- See https://wiki.hypr.land/configuring/core/devices/ for more
hl.device({
    name        = "epic-mouse-v1",
    sensitivity = -0.5,
})


---------------------
---- KEYBINDINGS ----
---------------------

local mainMod = "SUPER" -- Sets "Windows" key as main modifier

-- Example binds, see https://wiki.hypr.land/configuring/core/binds/ for more
hl.bind(mainMod .. " + Q", hl.dsp.exec_cmd(terminal))
local closeWindowBind = hl.bind(mainMod .. " + C", hl.dsp.window.close())
-- closeWindowBind:set_enabled(false)
hl.bind(mainMod .. " + M", hl.dsp.exec_cmd("command -v hyprshutdown >/dev/null 2>&1 && hyprshutdown || hyprctl dispatch 'hl.dsp.exit()'"))
hl.bind(mainMod .. " + E", hl.dsp.exec_cmd(fileManager))
hl.bind(mainMod .. " + V", hl.dsp.window.float({ action = "toggle" }))
hl.bind(mainMod .. " + R", hl.dsp.exec_cmd(menu))
hl.bind(mainMod .. " + P", hl.dsp.window.pseudo())
hl.bind(mainMod .. " + J", hl.dsp.layout("togglesplit"))    -- dwindle only

-- Move focus with mainMod + arrow keys
hl.bind(mainMod .. " + left",  hl.dsp.focus({ direction = "left" }))
hl.bind(mainMod .. " + right", hl.dsp.focus({ direction = "right" }))
hl.bind(mainMod .. " + up",    hl.dsp.focus({ direction = "up" }))
hl.bind(mainMod .. " + down",  hl.dsp.focus({ direction = "down" }))

-- Switch workspaces with mainMod + [0-9]
-- Move active window to a workspace with mainMod + SHIFT + [0-9]
for i = 1, 10 do
    local key = i % 10 -- 10 maps to key 0
    hl.bind(mainMod .. " + " .. key,             hl.dsp.focus({ workspace = i}))
    hl.bind(mainMod .. " + SHIFT + " .. key,     hl.dsp.window.move({ workspace = i }))
end

-- Example special workspace (scratchpad)
hl.bind(mainMod .. " + S",         hl.dsp.workspace.toggle_special("magic"))
hl.bind(mainMod .. " + SHIFT + S", hl.dsp.window.move({ workspace = "special:magic" }))

-- Scroll through existing workspaces with mainMod + scroll
hl.bind(mainMod .. " + mouse_down", hl.dsp.focus({ workspace = "e+1" }))
hl.bind(mainMod .. " + mouse_up",   hl.dsp.focus({ workspace = "e-1" }))

-- Move/resize windows with mainMod + LMB/RMB and dragging
hl.bind(mainMod .. " + mouse:272", hl.dsp.window.drag(),   { mouse = true })
hl.bind(mainMod .. " + mouse:273", hl.dsp.window.resize(), { mouse = true })

-- Laptop multimedia keys for volume and LCD brightness
hl.bind("XF86AudioRaiseVolume", hl.dsp.exec_cmd("wpctl set-volume -l 1 @DEFAULT_AUDIO_SINK@ 5%+"), { locked = true, repeating = true })
hl.bind("XF86AudioLowerVolume", hl.dsp.exec_cmd("wpctl set-volume @DEFAULT_AUDIO_SINK@ 5%-"),      { locked = true, repeating = true })
hl.bind("XF86AudioMute",        hl.dsp.exec_cmd("wpctl set-mute @DEFAULT_AUDIO_SINK@ toggle"),     { locked = true, repeating = true })
hl.bind("XF86AudioMicMute",     hl.dsp.exec_cmd("wpctl set-mute @DEFAULT_AUDIO_SOURCE@ toggle"),   { locked = true, repeating = true })
hl.bind("XF86MonBrightnessUp",  hl.dsp.exec_cmd("brightnessctl -e4 -n2 set 5%+"),                  { locked = true, repeating = true })
hl.bind("XF86MonBrightnessDown",hl.dsp.exec_cmd("brightnessctl -e4 -n2 set 5%-"),                  { locked = true, repeating = true })

-- Requires playerctl
hl.bind("XF86AudioNext",  hl.dsp.exec_cmd("playerctl next"),       { locked = true })
hl.bind("XF86AudioPause", hl.dsp.exec_cmd("playerctl play-pause"), { locked = true })
hl.bind("XF86AudioPlay",  hl.dsp.exec_cmd("playerctl play-pause"), { locked = true })
hl.bind("XF86AudioPrev",  hl.dsp.exec_cmd("playerctl previous"),   { locked = true })


--------------------------------
---- WINDOWS AND WORKSPACES ----
--------------------------------

-- See https://wiki.hypr.land/configuring/core/rules/

-- Example window rules that are useful

local suppressMaximizeRule = hl.window_rule({
    -- Ignore maximize requests from all apps. You'll probably like this.
    name  = "suppress-maximize-events",
    match = { class = ".*" },

    suppress_event = "maximize",
})
-- suppressMaximizeRule:set_enabled(false)

hl.window_rule({
    -- Fix some dragging issues with XWayland
    name  = "fix-xwayland-drags",
    match = {
        class      = "^$",
        title      = "^$",
        xwayland   = true,
        float      = true,
        fullscreen = false,
        pin        = false,
    },

    no_focus = true,
})

-- Layer rules also return a handle.
-- local overlayLayerRule = hl.layer_rule({
--     name  = "no-anim-overlay",
--     match = { namespace = "^my-overlay$" },
--     no_anim = true,
-- })
-- overlayLayerRule:set_enabled(false)

-- Hyprland-run windowrule
hl.window_rule({
    name  = "move-hyprland-run",
    match = { class = "hyprland-run" },

    move  = "20 monitor_h-120",
    float = true,
})
```

</details>

## Stacking windows

Drag a window by its title bar, without holding Super:

- Drop a window on the **middle** of another to stack them. They share the tile, with a tab each.
- Drop it near an **edge** to put it beside that window instead.
- **Click a tab** to switch to its window, **pull it off** the bar to take the window out, **middle-click** it to close the window.

To turn this off, untick *Stack windows by dragging their title bar* in Settings, or set `hyprcider.title_bar_stacking` to `false`.

Stacks are Hyprland's groups, so its dispatchers work on them as well, whether or not title bar stacking is on:

```lua
hl.bind("SUPER + G",   hl.dsp.group.toggle())
hl.bind("SUPER + Tab", hl.dsp.group.next())
hl.bind("SUPER + SHIFT + Tab", hl.dsp.group.prev())
```

Shortcuts for the next and previous tab can also be set in Settings, under Stacking.

## Workspaces and macOS Desktops

Workspaces are Hyprcider's own, as on Linux: switching is instant and needs no Mission Control. Each macOS Desktop
has its own workspaces and layout, and windows you open there fill that Desktop only.

**Another layout for one workspace** is set in Settings, under Workspaces, or with a workspace rule.

**After a restart** windows go back to the workspace, split and stack they had. After you log in again macOS gives every window a new
number, so Hyprcider goes by app and title, and waits three minutes for apps that open slowly. What it remembers is in
`~/Library/Application Support/Hyprcider/session`, without window titles.

## Overview, search, shortcuts and pause

All four are in the menu bar menu. To give them keys, use Settings > Keybindings, or your config:

```lua
hl.bind("SUPER + A",     hl.dsp.hyprcider.overview())    -- all workspaces; drag windows between them
hl.bind("SUPER + F",     hl.dsp.hyprcider.search())      -- type to jump to a window
hl.bind("SUPER + slash", hl.dsp.hyprcider.cheatsheet())  -- your shortcuts
hl.bind("SUPER + U",     hl.dsp.hyprcider.pause())       -- leave windows alone until pressed again
```

In `hyprland.conf` the dispatchers are `overview`, `windowsearch`, `cheatsheet` and `pausetiling` (`on`, `off` or nothing to toggle).

## Trackpad gestures

```lua
hl.gesture({ fingers = 3, direction = "horizontal", action = "workspace" })
hl.gesture({ fingers = 4, direction = "pinchin", action = hl.dsp.hyprcider.overview() })
```

Directions are `horizontal`, `vertical`, `left`, `right`, `up`, `down`, `swipe`, `pinch`, `pinchin` and `pinchout`. The action is
`workspace`, `special`, `close`, `fullscreen`, `float`, a dispatcher or a function. It happens once per swipe; windows don't follow your fingers.

macOS uses swipes with three or four fingers itself. While it does, Hyprcider leaves that swipe to macOS. To hand it over, open System Settings >
Trackpad > More Gestures and set *Swipe between full-screen applications* to another number of fingers or off.

## Rules for apps

The menu bar menu has a **For** entry for the app in front: always float it, never tile it, or always open it on this workspace. Settings > Apps has
more: a size and position, stacking, and rules that only apply to windows with certain words in their title. In the config, Hyprcider adds one
effect to Hyprland's: `unmanaged` leaves a window alone completely.

## Scripting with hyprctl

```sh
hyprctl clients -j
hyprctl dispatch 'hl.dsp.focus({ workspace = 2 })'   # with hyprland.lua
hyprctl dispatch workspace 2                         # works with either config
hyprctl getoption general:gaps_in
hyprctl rollinglog -f
```

It finds the running Hyprcider by itself, and programs Hyprcider starts have `HYPRLAND_INSTANCE_SIGNATURE` set. The event socket
(`.socket2.sock`) is where Hyprland puts it, under `$XDG_RUNTIME_DIR/hypr/`; macOS doesn't set that variable, so use
`/tmp/hypr-runtime-$(id -u)`. `hyprctl instances` shows the signature.

`hyprctl version` reports the Hyprland version your kind of config belongs to, so scripts pick the right syntax.
Hyprcider adds `settings`, `reserve`, `colors`, `quickzsh`, and `mac brightness`, `mac lock` and `mac media`.

`hyprctl reserve TOP BOTTOM LEFT RIGHT [PID [MONITOR]]` keeps windows clear of a bar of your own, in points. Without a monitor it counts for
every display. With the process ID of the bar, the space is given back when the bar quits or crashes. Four zeros give it back by hand. It
survives a config reload, and where your config reserves space too, the larger one counts.

`hyprctl -j colors` gives the border colours in use, also when they follow the wallpaper, and the event `bordercolors` says when they change.
In `clients` and `workspaces`, `urgent` is true while an app bounces in the Dock for attention, until you focus the window. macOS only names
the app, so the window of it you used last is the one that's marked. In `monitors`, `workArea` is where a bar can go. In `binds`, `macKeys` is the
shortcut in Mac signs, such as ⇧ ⌘ F.

## Bars and widgets with quickzsh

[quickzsh](https://github.com/1knth/quickzsh) draws status bars, docks and widgets from `.tsx` files. It doesn't tile windows, so the two go well
together. Install it, open it once, then click **Connect** under Settings > Bars, or run `hyprctl quickzsh connect`.

quickzsh's bars then show your workspaces and submap, and workspaces where an app wants attention stand out. A click or scroll switches
workspace, windows stay clear of bars at the bottom, bars hide while a window is fullscreen, and the Arrange menu of the Workspace dock theme
shows your own shortcuts. The files are kept up to date with Hyprcider. **Disconnect** takes them out again and keeps the themes you changed.

Connecting adds two themes to quickzsh's picker:

- **Imposter** puts a dynamic island and a bar on the menu bar of every display, either side of the notch if there is one. It has a control
  centre, launcher, workspace overview and more panels, widgets on the desktop, and colours from your wallpaper. Its
  [own README](integrations/quickzsh/imposter/README.md) has the shortcuts and settings.
- **Waybar** is there if you have a config in `~/.config/waybar`. It takes the modules, formats, icons and the main colours and fonts from
  it. Custom scripts, click commands, the tray and finer CSS are left out, and bars on the left or right move to the top. Icons need the same
  Nerd Font installed on the Mac. Run `quickzsh reload` after changing the Waybar files.

Imposter is a port of [Impasto](https://github.com/andreumassanet/impasto) by [andreumassanet](https://github.com/andreumassanet), a desktop for
Arch and Hyprland. The design is theirs; the port isn't an official version and they haven't endorsed it. Like Impasto, Imposter is
[GPL-3.0](integrations/quickzsh/imposter/LICENSE), not MIT like the rest of Hyprcider.

Imposter's settings are in `imposter.json`, and both themes are yours to change, in `themes/imposter.tsx` and `themes/waybar.tsx`, all under
`~/.config/quickzsh`. For a plain bar of your own, put a file like this in `themes`:

```tsx
import { HyprciderBar } from "../hyprcider/index";

export default () => <HyprciderBar
  position="bottom"
  height={32}
  left={["workspaces", { type: "window", maxLength: 60 }]}
  right={[{ type: "clock", format: "{:%a %H:%M}" }, "battery", MyOwnComponent]}
/>
```

The modules are `workspaces`, `scratchpad`, `layout`, `submap`, `window`, `cpu`, `memory`, `disk`, `network`, `volume`, `battery`, `clock`,
`overview`, `search`, `shortcuts` and `text`. Formats are written as in Waybar.

Your own widgets can use everything Hyprcider knows:

```tsx
import { useHyprcider, useHyprciderEvent, useReservedEdges } from "../hyprcider/index";

const { monitors, workspaces, windows, activeWindow, submap, colors, dispatch, request } = useHyprcider();
dispatch("togglespecialworkspace", "notes");           // any dispatcher
useHyprciderEvent((name, data) => {});                 // the event socket
useReservedEdges({ left: 48 }, monitors[0]?.name);     // space on one display
```

- **ring-wm is installed too.** quickzsh would pick it first, so connecting chooses Hyprcider. `setWindowManager("ring")` in `shell.tsx` changes
  it back. Don't run both: Settings > Problems says so when ring runs.
- **Option is your Super key.** Super + P is then also quickzsh's theme picker, Alt + P. Settings > Problems points it out. Change `hotkey` in
  `shell.tsx`.
- **quickzsh's own bars on several displays** show the workspaces of all of them, and the space is kept on every display. quickzsh doesn't tell
  bars which display they're on. Imposter and the Waybar theme don't have this limit.

## What carries over from Linux

| | |
|---|---|
| **Works** | Layouts, binds, dispatchers, window rules, workspace rules, special workspaces, groups, animations, borders, submaps, `exec` with `[rules]`, events, `hyprctl` |
| **Finds the Mac app** | `exec, firefox` opens Firefox.app; `kitty`, `dolphin`, `rofi` open that app or the Mac's equivalent |
| **Has a stand-in** | `grim`, `slurp`, `hyprshot`, `grimblast`, `swappy`, `hyprpicker`, `wl-copy`, `wl-paste`, `wpctl`, `pactl`, `pamixer`, `brightnessctl`, `playerctl`, `notify-send`, `xdg-open`, `hyprlock`, `rofi -dmenu` and a few more call what macOS has. If you install the real tool, that one is used |
| **Skipped with a note in the log** | Starting `waybar`, `hyprpaper`, `mako`, `hypridle` and other Linux desktop programs: the menu bar, Dock and Notification Center are there already |
| **Loads, but does nothing** | `hl.device`, `hl.permission`, `hl.layer_rule`, plugins, layouts written in Lua, `input` settings such as `kb_layout` and `sensitivity`, and a monitor's mode, scale and position. macOS's own settings are in charge of those. The gesture actions `move`, `resize`, `cursorZoom` and `scroll_move` are skipped too |

A volume, brightness or play key whose bind does what macOS does with it anyway is left to macOS, so its on-screen display still appears.

## Limits on macOS

Some of Hyprland can't be done from outside the window server. Hyprcider does the closest thing that works.

**With SIP on**

- **Smallest window sizes.** Apps set their own minimum and macOS won't go below it. Hyprcider learns each window's minimum and
  gives it that room. If the tiles can't all fit, windows overlap inside the screen with every title bar in reach.
- **Resize animations.** An app has to redraw itself at every size. Those that keep up are resized frame by frame; slower ones
  (many browsers and terminals) take their new size at once and glide into place.
- **Opacity, blur, shadows, dimming and rounding** of other apps' windows aren't available, nor are fades and closing animations.
- **Moving a window to a workspace on another Desktop.** Drag it there in Mission Control and Hyprcider tiles it.
- **Going to a workspace on another Desktop** needs *When switching to an application, switch to a Space with open windows*
  in System Settings > Desktop & Dock.
- **Workspace slides** need a free side. With a display next to this one, workspaces glide up instead.

**With SIP partly off** there is an experimental payload for the Dock that animates windows without waiting for the app. It is optional,
Hyprcider never changes SIP, and turning SIP off lowers your Mac's protection. See [docs/TESTING.md](docs/TESTING.md).

## Troubleshooting

- **Nothing tiles, or keys do nothing.** Check Accessibility. If Hyprcider is on in the list but was updated since, remove it and allow it again.
  Password fields and some password managers block shortcuts while they are active; that is macOS's secure input.
- **Start with Settings > Problems.** It lists mistakes in the config and whatever else gets in the way, with a button to fix each one.
- **A window is narrower than its column.** Some apps, like System Settings and the iOS Simulator, only grow so far. Hyprcider notices after the
  first try: the column shrinks to fit, and in the other layouts the window is centred in its tile.
- **A simulator has no border.** The iOS Simulator, iPhone Mirroring and the Android emulator draw their own device frame. A `border_size` window
  rule gives them one anyway.
- **A window won't tile.** Dialogs, palettes and windows that can't be resized float, as on Linux. `hyprctl clients` shows what Hyprcider sees.
- **Windows keep jumping.** Turn off Stage Manager and *Drag windows to screen edges to tile*, and quit other window managers.
- **A window is out of reach.** Quit Hyprcider from its menu or with Ctrl-C: every window comes back on screen. If Hyprcider crashes,
  a small helper process brings them back and offers to open it again.
- **Something in the config has no effect.** `hyprctl configerrors` lists mistakes, `hyprctl rollinglog` what was skipped and why.

## Contributing

Contributions are welcome and issues are open.

**Found a bug, or something that behaves differently from Hyprland?** Please open an issue with the file from *Save Diagnostics* in the menu
(it leaves out window titles and commands, but read it first), what you did, what
you expected, the output of `hyprctl systeminfo` and `hyprctl rollinglog`, and the part of your config it is about. The log can name
your apps, commands and folders, so read it before posting.

**Want to change something?** Open a pull request. For anything big, open an issue first so we can agree on the approach.

- Behaviour follows Hyprland. If you're unsure, its source and wiki decide.
- Logic goes into `src/core`, which knows nothing about macOS and is tested with a fake backend in `tests/main.cpp`.
  Please add a test for what you fix or add.
- `ctest --test-dir build` has to pass. The tests move no windows and change no settings.
- Keep to what works with SIP on. Anything that needs it off has to stay optional.

```
src/core/       config, Lua API, layouts, rules, groups, window manager, IPC, hyprctl (portable C++23)
src/macos/      the app: Accessibility, event tap, animations, borders, settings, welcome guide
src/linux/      stand-ins for Linux commands
src/hyprctl/    the hyprctl client
src/sa/         optional Dock payload (SIP partly off)
examples/       Hyprland's default config, and an older hyprland.conf
integrations/   the connector, bar and themes for quickzsh
tests/          what ctest runs
resources/      the icon and Info.plist of the app
scripts/        builds and installs the app; loads the Dock payload
third_party/    Lua, hyprlang, hyprutils, Hyprland's option table
```

## Licence and thanks

Hyprcider is [MIT licensed](LICENSE), except for the [Imposter theme](integrations/quickzsh/imposter), which is GPL-3.0. It includes hyprlang (LGPL-3.0, built as a replaceable shared library), Lua (MIT), and parts of
hyprutils and Hyprland (BSD-3-Clause); see [NOTICE.md](NOTICE.md).

Thanks to [Hyprland](https://github.com/hyprwm/Hyprland) and its contributors, whose design this follows, to andreumassanet for
[Impasto](https://github.com/andreumassanet/impasto), which Imposter is based on, and to [yabai](https://github.com/koekeishiya/yabai) and [AeroSpace](https://github.com/nikitabobko/AeroSpace) for showing what is possible on macOS.
