# hyprmac

Hyprland's tiling, config and IPC on macOS. Point it at your `hyprland.conf`
and your Mac apps tile with dwindle or master, your binds work, `hyprctl` and
`.socket2.sock` scripts work, and window moves animate along your own
`animation=` and `bezier=` lines.

This is **prototype M0** from the "Hyprland on macOS plan": tiling only, with
the macOS menu bar, Dock and Spotlight standing in for Waybar, Rofi and the rest.

> Status: the portable core is built and tested on Linux (89 checks). The macOS
> daemon and Dock payload are written but have **not been compiled yet**: they
> were written on a Linux machine. Expect a few compile fixes on the first build.
> See [docs/TESTING.md](docs/TESTING.md).

## What's in M0

| Area | State |
|---|---|
| `hyprland.conf` through Hyprland's own parser (hyprlang 0.6.8) | All 400 Hyprland 0.56 and 0.57 options known; `source=`, variables, categories, `device{}`, `windowrule{}` blocks |
| Binds | `bind` + all flags (`e l r n m t i d o`), `unbind`, submaps; SUPER = Cmd (or Option/Control) |
| Layouts | dwindle (split ratio, preserve_split, force_split, togglesplit, swapsplit, resizeactive) and master (mfact, orientations, add/remove master, swap/cycle/roll) |
| Workspaces | emulated like AeroSpace: numbered, named, `e+1`/`previous`, special workspaces |
| Window rules | 0.53+ `windowrule` syntax and `windowrulev2`; Linux class names (`kitty`, `firefox`, `code`...) match the Mac apps |
| IPC | `.socket.sock` with Hyprland's request grammar and JSON, `.socket2.sock` events, a compatible `hyprctl` |
| Feel at home | red config error bar, live reload on save, `exec, firefox` opens Firefox.app, Linux-only `exec-once` lines (waybar, rofi, hyprpaper...) skipped with a warning |
| Animations | one animated retile, built two ways (`live` and `snapshot`), measured per run; needs the Dock payload (SIP partly off). Without it windows snap. |

Not in M0 (planned for M1+): mouse move/resize binds, workspace slide animations,
borders/dimming/shadows, groups, pseudotiling, multi-monitor rules from `monitor=`,
retargeting an animation mid-flight, Hyprland's newer Lua config.

## Layout

```
src/core/       portable C++23: config, layouts, window manager, IPC, hyprctl handler
src/macos/      Objective-C++ daemon: Accessibility, event tap, animator, error bar
src/sa/         payload loaded into Dock (SIP partly off)
src/hyprctl/    hyprctl-compatible client
src/common/     frame-timing stats shared by daemon and payload
third_party/    hyprlang (LGPL-3.0), hyprutils strings (BSD-3), Hyprland 0.56 option table (BSD-3)
tests/          portable tests; examples/hyprland.conf is the fixture
scripts/        load-sa.sh
```

## License

MIT, except `third_party/` (see [NOTICE.md](NOTICE.md)). hyprlang is LGPL-3.0
and is always built as a shared library.
