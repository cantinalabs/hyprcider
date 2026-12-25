# Third-party code

| Component | Where | License | Notes |
|---|---|---|---|
| hyprlang 0.6.8 | `third_party/hyprlang` | LGPL-3.0-only | Hyprland's config parser, vendored unmodified and built as a **shared library** (`libhyprlang.dylib`) so it can be replaced, as the LGPL requires. Upstream: github.com/hyprwm/hyprlang |
| hyprutils 0.14.5 (string + memory headers/sources only) | `third_party/hyprutils` | BSD-3-Clause | Needed by hyprlang. Upstream: github.com/hyprwm/hyprutils |
| Lua 5.5.1 | `third_party/lua` | MIT | Runs `hyprland.lua` (Hyprland 0.57 and newer). From github.com/lua/lua, core and standard libraries only. |
| Hyprland 0.57.2 + 0.56.0 option table | `third_party/hyprland-values/` | BSD-3-Clause | Names, types and defaults of every `hyprland.conf` option, generated from Hyprland's `src/config/values/ConfigValues.cpp` of both versions by `tools/gen_config_values.py`. |
| Hyprland 0.57.2 example config | `examples/hyprland.lua` | BSD-3-Clause | Hyprland's default config, written out on first start; also shown in the README. Licence text: `third_party/hyprland-values/LICENSE`. |
| Imposter, a port of Impasto (commit `311b808`) | `integrations/quickzsh/imposter`, `integrations/quickzsh/themes/imposter.tsx`, `tests/imposter` | GPL-3.0 | A theme for quickzsh, rewritten from QML to TSX and changed for macOS in December 2026. Impasto is Copyright (C) andreumassanet. Upstream: github.com/andreumassanet/impasto. Licence text: `integrations/quickzsh/imposter/LICENSE`. |
| yabai | (no code copied) | MIT | The animation path (proxy capture, `SLSTransactionSetWindowTransform`, swapping proxies through Dock's connection) follows the approach in yabai's `window_manager.c` and `osax/payload.m`. |

hyprlang is **LGPL-3.0-only**, as its `COPYRIGHT` file says. hyprlang is only ever linked dynamically.

Imposter is **GPL-3.0**. It is a separate program that quickzsh runs: Hyprcider only copies its files and none of its code is part of the app's
binaries. The rest of Hyprcider is MIT.
