# Testing hyprmac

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

`./build/hyprmac --only-pid PID` manages one app's windows only, which is a safe way to start.
Otherwise run `./build/hyprmac` and go through:

- Open three apps: they tile with your gaps. Close one: the others fill its space.
- Super + left drag carries a window to another tile. Super + right drag moves the nearest split.
- Super + 1 to 3 switch workspaces. Another macOS Desktop has its own.
- Save your config with a typo: a red bar appears. Fix it: the bar goes.
- Menu bar icon > Settings…: a change applies at once. Welcome Guide… opens the guide.
- With *Stack windows by dragging their title bar* on, drop one window on the middle of another: tabs appear.
- `./build/hyprctl clients -j` lists the windows.
- Events stream while you switch (the two variables are printed when hyprmac starts):
  ```sh
  nc -U "$XDG_RUNTIME_DIR/hypr/$HYPRLAND_INSTANCE_SIGNATURE/.socket2.sock"
  ```
- Quit with Ctrl-C: windows on hidden workspaces come back on screen.

To see the welcome guide again on the next start, delete `~/.config/hypr/.hyprmac-welcome-done`.

## The Dock payload (optional, experimental, SIP partly off)

Windows animate with SIP on. This is only for two further methods that move windows from inside the Dock.

Turning SIP partly off lowers your Mac's protection, and it is your step, from Recovery: hyprmac never changes SIP or boot
arguments. `scripts/load-sa.sh` lists what is needed. A macOS update can break the payload.

```sh
scripts/load-sa.sh        # asks for your password; loads build/hyprmac-sa.dylib into the Dock
./build/hyprmac
```

The log should say `Dock payload is loaded: animating through Dock`. Choose the method with
`hl.config({ hyprmac = { animation_method = "live" } })` or `"snapshot"`, which also needs Screen Recording.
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

Runs are also appended to `~/Library/Logs/hyprmac/animations.jsonl`.
