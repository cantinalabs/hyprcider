#!/bin/sh
# puts Hyprcider.app together in the build folder
# cmake --build build --target app runs this
# HYPRCIDER_SIGN names a signing identity and the default is ad hoc
set -eu

SRC="$(cd "$(dirname "$0")/.." && pwd)"
BUILD="$(cd "${1:-$SRC/build}" && pwd)"
APP="$BUILD/Hyprcider.app"
SIGN="${HYPRCIDER_SIGN:--}"

rm -rf "$APP"
mkdir -p "$APP/Contents/MacOS" "$APP/Contents/Frameworks" "$APP/Contents/Resources/licenses"
cd "$APP/Contents"

cp "$BUILD/generated/Info.plist" Info.plist
cp "$BUILD/hyprcider" "$BUILD/hyprctl" MacOS/
cp -L "$BUILD/libhyprlang.2.dylib" Frameworks/
cp "$SRC/resources/AppIcon.icns" "$SRC/LICENSE" "$SRC/NOTICE.md" Resources/
cp -R "$BUILD/linux" Resources/linux
cp -R "$SRC/integrations" Resources/integrations
for l in hyprlang hyprutils lua hyprland-values; do
    cp "$SRC/third_party/$l/LICENSE" "Resources/licenses/$l.txt"
done
cp "$SRC/integrations/quickzsh/imposter/LICENSE" Resources/licenses/imposter.txt
[ ! -f "$SRC/third_party/hyprlang/COPYRIGHT" ] || cp "$SRC/third_party/hyprlang/COPYRIGHT" Resources/licenses/hyprlang-copyright.txt

# debug info and rpaths hold the build folder
strip -S MacOS/hyprcider MacOS/hyprctl Frameworks/libhyprlang.2.dylib 2> /dev/null
for f in MacOS/hyprcider MacOS/hyprctl Frameworks/libhyprlang.2.dylib; do
    otool -l "$f" | sed -n '/LC_RPATH/,/path/s/^ *path \(.*\) (offset [0-9]*)$/\1/p' | while IFS= read -r p; do
        install_name_tool -delete_rpath "$p" "$f" 2> /dev/null
    done
done
install_name_tool -add_rpath @executable_path/../Frameworks MacOS/hyprcider 2> /dev/null

# inside out
codesign --force --sign "$SIGN" Frameworks/libhyprlang.2.dylib 2> /dev/null
codesign --force --sign "$SIGN" --identifier io.github.cantinalabs.hyprcider.hyprctl MacOS/hyprctl 2> /dev/null
codesign --force --sign "$SIGN" "$APP"
codesign --verify --deep --strict "$APP"
echo "Built $APP"
