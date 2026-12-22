#!/bin/sh
# The hyprland.lua shown in the README is the one hyprmac writes (examples/hyprland.lua, less its two-line header).
cd "$1" || exit 1
t=$(mktemp -d); trap 'rm -rf "$t"' EXIT
sed -n '/^<summary>Show the whole file/,/^<\/details>/p' README.md | sed -n '/^```lua$/,/^```$/p' | sed '1d;$d' > "$t/readme"
tail -n +3 examples/hyprland.lua > "$t/example"
diff "$t/readme" "$t/example" && [ -s "$t/readme" ]
