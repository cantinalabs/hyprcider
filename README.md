# hyprmac

Hyprland's tiling, config and IPC on macOS. Point it at your `hyprland.lua`
(Hyprland 0.57+) or `hyprland.conf` (older Hyprland) and your Mac apps tile with dwindle or master, your binds work, `hyprctl` and
`.socket2.sock` scripts work, and window moves animate along your own
animations, curves and springs.

This is **prototype M0** from the "Hyprland on macOS plan": tiling only, with
the macOS menu bar, Dock and Spotlight standing in for Waybar, Rofi and the rest.

Works with SIP fully on. What still needs SIP partly off is listed under
[Limits on macOS](#limits-on-macos).

## What's in M0

| Area | State |
|---|---|
| `hyprland.lua` (Hyprland 0.57+) on Lua 5.5 | `hl.config`, `hl.bind` (any Lua function or `hl.dsp.*` dispatcher), `hl.define_submap`, `hl.curve` (beziers and springs), `hl.animation`, `hl.window_rule`, `hl.env`, `hl.exec_cmd`, `hl.on("hyprland.start")`, `hl.load`, `require`; `hyprctl dispatch 'hl.dsp...'`. Other `hl.*` calls load and do nothing yet, with a warning |
| `hyprland.conf` through Hyprland's own parser (hyprlang 0.6.8) | All 406 Hyprland 0.56 and 0.57 options known; `source=`, variables, categories, `device{}`, `windowrule{}` blocks |
| Binds | `bind` + all flags (`e l r n m t i d o`), `unbind`, submaps; SUPER = Cmd (or Option/Control) |
| Layouts | dwindle (split ratio, preserve_split, force_split, togglesplit, swapsplit, resizeactive) and master (mfact, orientations, add/remove master, swap/cycle/roll) |
| Workspaces | emulated like AeroSpace: numbered, named, `e+1`/`previous`, special workspaces. Each macOS Desktop has its own |
| Window rules | 0.53+ `windowrule` syntax and `windowrulev2`; Linux class names (`kitty`, `firefox`, `code`...) match the Mac apps |
| IPC | `.socket.sock` with Hyprland's request grammar and JSON, `.socket2.sock` events, a compatible `hyprctl` |
| Feel at home | red config error bar, live reload on save, `exec, firefox` opens Firefox.app, Linux-only `exec-once` lines (waybar, rofi, hyprpaper...) skipped with a warning |
| Animations | your curves and springs for moves, resizes, opening windows and workspace switches, through Accessibility (SIP on), retargeted mid-flight. With the Dock payload (SIP partly off) also `live` and `snapshot` |
| Mouse | SUPER + left drag moves, SUPER + right drag resizes, tiled or floating (`hl.dsp.window.drag()/resize()`, `bindm`); wheel binds; `input:follow_mouse` |
| Settings | menu bar icon > Settings…: Super key, gaps, layouts, animations, keybindings, app rules. Saved in `hyprmac-settings.conf` on top of your config, which is never edited |
| First start | with no config, Hyprland's example `hyprland.lua` is written to `~/.config/hypr`, keybindings included |

Not there yet: borders, rounding, dimming and shadows, groups, the scrolling layout, gestures,
multi-monitor rules from `monitor=`, `hl.on` events other than start, `hl.get_*` queries, `hl.timer`.
`hyprctl dispatch` accepts the group dispatchers and a few others without doing anything.

## Limits on macOS

- **Minimum window sizes.** Apps enforce their own minimum, and macOS refuses to go below it even through
  Accessibility. hyprmac finds out each window's minimum and gives it that much room; if the tiles can't
  all fit, windows overlap inside the screen, with every title bar reachable. SIP partly off would let a
  window be *drawn* smaller, which hyprmac doesn't do; the app itself still wouldn't lay out any smaller.
- **Animations.** Accessibility asks the app to lay itself out again at every size. Apps that keep up are
  resized every frame. Browsers, terminals and other apps that don't get their new size at once and glide
  into place. Resizing those smoothly, fading, and closing animations need SIP partly off.
- **macOS Desktops.** `workspace N` goes to the Desktop that workspace is on, which macOS only does if
  "When switching to an application, switch to a Space with open windows" is on (System Settings, Desktop
  & Dock). Sending a window to a workspace on another Desktop needs SIP partly off: drag it over in
  Mission Control and hyprmac tiles it there.
- **Workspace slides** only run where no other display is in the way; otherwise workspaces glide up.
- **SUPER = Cmd** takes over Cmd+C, Cmd+V, Cmd+Q and Cmd+M with Hyprland's default binds. Settings can
  make Option the Super key instead.

## Layout

```
src/core/       portable C++23: config, layouts, window manager, IPC, hyprctl handler
src/macos/      Objective-C++ daemon: Accessibility, event tap, animators, settings window
src/sa/         payload loaded into Dock (SIP partly off)
src/hyprctl/    hyprctl-compatible client
src/common/     frame-timing stats shared by daemon and payload
third_party/    Lua 5.5 (MIT), hyprlang (LGPL-3.0), hyprutils strings (BSD-3), Hyprland option table (BSD-3)
tests/          portable tests; examples/hyprland.lua (Hyprland's own) and examples/hyprland.conf are fixtures
scripts/        load-sa.sh
```

## License

MIT, except `third_party/` (see [NOTICE.md](NOTICE.md)). hyprlang is LGPL-3.0
and is always built as a shared library.
