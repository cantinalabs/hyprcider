# Third-party code

| Component | Where | License | Notes |
|---|---|---|---|
| hyprlang 0.6.8 | `third_party/hyprlang` | LGPL-3.0-only | Hyprland's config parser, vendored unmodified and built as a **shared library** (`libhyprlang.dylib`) so it can be replaced, as the LGPL requires. Upstream: github.com/hyprwm/hyprlang |
| hyprutils 0.14.5 (string + memory headers/sources only) | `third_party/hyprutils` | BSD-3-Clause | Needed by hyprlang. Upstream: github.com/hyprwm/hyprutils |
| Lua 5.5.1 | `third_party/lua` | MIT | Runs `hyprland.lua` (Hyprland 0.57 and newer). From github.com/lua/lua, core and standard libraries only. |
| Hyprland 0.57.2 + 0.56.0 option table | `third_party/hyprland-values/` | BSD-3-Clause | Names, types and defaults of every `hyprland.conf` option, generated from Hyprland's `src/config/values/ConfigValues.cpp` of both versions by `tools/gen_config_values.py`. |
| yabai | (no code copied) | MIT | The animation path (proxy capture, `SLSTransactionSetWindowTransform`, swapping proxies through Dock's connection) follows the approach in yabai's `window_manager.c` and `osax/payload.m`. |

Note: the plan page listed hyprlang as BSD-3. Upstream's `COPYRIGHT` file says **LGPL-3.0-only**. The rest of hyprmac stays MIT; hyprlang is only ever linked dynamically.
