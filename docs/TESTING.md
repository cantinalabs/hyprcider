# Testing hyprmac on your Mac

Nothing here installs anything system-wide: you build in the project folder and
run from there. The one system change, turning SIP partly off, is
yours to make and is optional.

## 0. What you need

- macOS 14, 15 or 26, Apple Silicon or Intel
- Xcode 16 or newer (for C++23 and `<print>`), with its command line tools
- CMake 3.24+ (if you don't have it, Homebrew has it as `cmake`)

## 1. Get the code

The repo is in your project folder as `hyprmac/`, and as a single file
`hyprmac.bundle`. With the bundle:

```sh
git clone hyprmac.bundle hyprmac && cd hyprmac
```

## 2. Build and run the tests

```sh
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
ctest --test-dir build --output-on-failure
```

This builds `build/hyprmac`, `build/hyprctl`, `build/libhyprlang.dylib` and
`build/hyprmac-sa.dylib`.

If linking fails on `-framework SkyLight`, your SDK lacks SkyLight's stub file.
Send me the error and I'll switch those calls to be looked up at run time.

## 3. Tiling with SIP on (the plan's acceptance test)

1. Before you start: in System Settings, turn off Stage Manager and Desktop &
   Dock > "Drag windows to screen edges to tile", so macOS doesn't fight hyprmac.
2. Copy your Arch machine's `~/.config/hypr` folder (hyprland.lua and any files it
   loads) to `~/.config/hypr` on the Mac, then run:
   ```sh
   ./build/hyprmac
   ```
   It reads `~/.config/hypr/hyprland.lua` (or `hyprland.conf` if there's no .lua).
   Use `-c PATH` to point at another file.
   The first run asks for Accessibility access (for Terminal, or whatever runs
   it). Allow it, also under Input Monitoring if keys don't work, and run again.
   It prints two `export` lines; paste them into a second terminal so `hyprctl`
   and scripts find the sockets.
3. Check:
   - Open three apps. They tile in dwindle with your gaps.
   - `SUPER+1..3` switch workspaces (SUPER is Cmd).
   - Your submaps work (`hl.define_submap`).
   - Anything your config calls that hyprmac doesn't do yet (for example `hl.gesture`,
     `hl.device`) is listed as a warning in the log; the rest still loads.
   - `./build/hyprctl -j clients` lists the windows; `./build/hyprctl dispatch 'hl.dsp.focus({ workspace = 2 })'` switches.
   - Events stream as you switch:
     ```sh
     nc -U "$XDG_RUNTIME_DIR/hypr/$HYPRLAND_INSTANCE_SIGNATURE/.socket2.sock"
     ```
     You should see `workspace>>2` and `activewindow>>...` lines.
   - Save your config with a typo: a red bar appears at the top. Fix it and save: the bar goes away.
   - SUPER + left drag carries a window to another tile; SUPER + right drag moves the nearest split line.
   - The menu bar icon opens Settings; a change there applies at once.
4. Stop with Ctrl-C. Windows parked on hidden workspaces come back on screen.

To try things on a single app and leave the rest alone: `./build/hyprmac --only-pid PID`.

**About Cmd shortcuts:** only combos your config binds are taken. Hyprland's default config, which is
written on first start if you have none, binds `SUPER+C` (close window), `SUPER+V` (float), `SUPER+Q`
(terminal) and `SUPER+M` (quit hyprmac), so those Mac shortcuts stop working while hyprmac runs. To keep
them, set Super to Option in Settings, or in hyprland.lua:
```lua
if tostring(hl.version()):find("hyprmac") then
    hl.config({ hyprmac = { super_key = "option" } })
end
```

## 4. Animations through Dock (optional, needs SIP partly off)

Windows already animate with SIP on. This step is only for the Dock payload's two methods.

Turning SIP partly off is your step, from Recovery. The commands and the costs
(an Apple repair turns it back on; macOS updates can break the payload) are in
the plan's **"Cost of SIP off"** section. hyprmac never changes SIP or boot
arguments for you.

Once that's done:

```sh
scripts/load-sa.sh        # asks for your password; loads build/hyprmac-sa.dylib into Dock
./build/hyprmac -c ~/path/to/your/hyprland.conf
```

The log should say `Dock payload is loaded: animating through Dock`. For the `snapshot`
method, also allow Screen Recording for the app that runs hyprmac.
`killall Dock` unloads the payload.

## 5. Measure smoothness

Open six windows on one workspace, then:

```sh
./build/hyprctl animtest ax 10         # with SIP on; results under "accessibility"
./build/hyprctl animtest live 10       # 10 retiles, 1.5 s apart
./build/hyprctl animstats              # wait ~16 s first
./build/hyprctl animtest snapshot 10
./build/hyprctl animstats
```

Each run is also appended to `~/Library/Logs/hyprmac/animations.jsonl`.

The plan's targets, per run:

| Field | Target |
|---|---|
| `dropped` | 0 at 120 Hz on the built-in ProMotion display, and 0 at 60 Hz on an external one |
| `endJumpPx` | 2 or less (no visible jump when the real window takes over) |
| `hiddenMs` (live only) | as low as possible; above ~16 ms the window blinks once before moving |
| `setupMs` | under ~30 ms, or the move feels late |

Run it once on each display. Then also watch it: set `animation = windows, 1, 30, default`
in your config (`hl.animation({ leaf = "windows", enabled = true, speed = 30, bezier = "default" })`; saving reloads it) so each move takes 3 seconds, and look for
stutter, blurry stretched content (snapshot) or a blink at the start (live).

Pick whichever method looks better with `hl.config({ hyprmac = { animation_method = "live" } })`
(or `"snapshot"`, inside the same macOS-only block), and send me `animations.jsonl` plus what you saw.

## If something goes wrong

- A window is stuck off-screen: stop hyprmac with Ctrl-C, or `hyprctl dispatch exit`; both bring windows back.
- A window stayed invisible or stretched after a crash: start hyprmac again (it resets every window), or `killall Dock`.
- Keys don't trigger binds: allow the app running hyprmac under Accessibility and Input Monitoring.
