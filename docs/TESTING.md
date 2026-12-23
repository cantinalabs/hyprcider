# Testing Hyprcider

How to check a build by hand. For installing and using it, see the [README](../README.md).

## Automated tests

```sh
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
ctest --test-dir build --output-on-failure
```

They cover the portable core with a fake backend, the stand-ins for Linux commands with fake Mac tools, and the
config shown in the README. They move no windows, and leave the clipboard, volume and screen alone.

## By hand, with SIP on

`./build/hyprcider --only-pid PID` manages one app's windows only, which is a safe way to start.
Otherwise run `./build/hyprcider` and go through:

- Open three apps: they tile with your gaps. Close one: the others fill its space.
- Super + left drag carries a window to another tile. Super + right drag moves the nearest split.
- Super + 1 to 3 switch workspaces. Another macOS Desktop has its own.
- Save your config with a typo: a red bar appears. Fix it: the bar goes.
- Menu bar icon > Settings…: a change applies at once. Welcome Guide… opens the guide.
- Settings > Displays: choose *Only the MacBook's display* and the Scrolling layout. Plug a display in and out: the windows glide
  between both layouts, and the splits you made are back each time.
- With the scrolling layout and six windows, hold down the key that moves the focus sideways: the columns slide as one strip,
  without crossing each other or popping up.
- Drag a window by its title bar and drop it on the middle of another: tabs appear.
- `./build/hyprctl clients -j` lists the windows.
- Events stream while you switch (the two variables are printed when Hyprcider starts):
  ```sh
  nc -U "$XDG_RUNTIME_DIR/hypr/$HYPRLAND_INSTANCE_SIGNATURE/.socket2.sock"
  ```
- Quit with Ctrl-C: windows on hidden workspaces come back on screen.

The app itself, in a folder of its own so your installed copy stays as it is:

```sh
scripts/install.sh --to /tmp/hyprcider-test --no-open
codesign --verify --deep --strict /tmp/hyprcider-test/Hyprcider.app
```

- Quit your usual Hyprcider and open this one: the guide asks for Accessibility.
- Open it again while it runs: the settings appear, and there is still one copy.
- `hyprctl dispatch exec 'command -v slurp > /tmp/slurp'` writes a path inside the app.

To see the welcome guide again on the next start, delete `~/.config/hypr/.hyprcider-welcome-done`.

## The Dock payload (optional, experimental, SIP partly off)

Windows animate with SIP on. This is only for two further methods that move windows from inside the Dock.

Turning SIP partly off lowers your Mac's protection, and it is your step, from Recovery: Hyprcider never changes SIP or boot
arguments. `scripts/load-sa.sh` lists what is needed. A macOS update can break the payload.

```sh
scripts/load-sa.sh        # asks for your password; loads build/hyprcider-sa.dylib into the Dock
./build/hyprcider
```

The log should say `Dock payload is loaded: animating through Dock`. Choose the method with
`hl.config({ hyprcider = { animation_method = "live" } })` or `"snapshot"`, which also needs Screen Recording.
`killall Dock` unloads the payload.

## Measuring animations

Open six windows on one workspace, then:

```sh
./build/hyprctl animtest ax 10         # 10 retiles, 1.5 s apart; also: live, snapshot (with the payload)
./build/hyprctl animstats              # after about 16 s
```

| Field | Aim for |
|---|---|
| `dropped` | 0 |
| `endJumpPx` | 2 or less: no visible jump at the end |
| `hiddenMs` (live) | under 16, or the window blinks before it moves |
| `setupMs` | under 30, or the move feels late |

Runs are also appended to `~/Library/Logs/hyprcider/animations.jsonl`.
