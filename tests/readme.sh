#!/bin/sh
# the config in the readme has to match the example
cd "$1" || exit 1
t=$(mktemp -d); trap 'rm -rf "$t"' EXIT
sed -n '/^<summary>Show the whole file/,/^<\/details>/p' README.md | sed -n '/^```lua$/,/^```$/p' | sed '1d;$d' > "$t/readme"
tail -n +3 examples/hyprland.lua > "$t/example"
diff "$t/readme" "$t/example" && [ -s "$t/readme" ]
