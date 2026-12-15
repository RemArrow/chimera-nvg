#!/bin/sh
# build.sh            builds build/Chimera.dll and build/Assets
# build.sh install    and copies them into the game (not while it runs)
# Needs: flatpak Blender, zig in $ZIG, the GML include folder in $GML_SDK. Nothing is read from the game.
cd "$(dirname "$0")" || exit 1
ZIG="${ZIG:-$HOME/.cache/patches-job/zigenv/bin/python -m ziglang}"
GML_SDK="${GML_SDK:-$HOME/geronimo-revolver/ref/geronimo-mod-loader/include}"
GAME="$HOME/.var/app/com.valvesoftware.Steam/.local/share/Steam/steamapps/common/GERONIMO/Geronimo"
B="$PWD/build"
mkdir -p "$B/Assets" || exit 1
flatpak run org.blender.Blender -b "$PWD/../chimera_nvg.blend" --factory-startup -P "$PWD/export.py" -- "$B/Assets" | grep EXPORT || exit 1
flatpak run org.blender.Blender -b "$PWD/../chimera_nvg.blend" --factory-startup -P "$PWD/icon.py" -- "$B/Assets/icon.png" >/dev/null || exit 1
python3 -I parts.py "$B/Assets" || exit 1
$ZIG c++ -target x86_64-windows-gnu -std=c++20 -O2 -shared -s -DUNICODE -D_UNICODE -I "$GML_SDK" Chimera.cpp -o "$B/Chimera.dll" || exit 1
rm -f "$B"/*.lib
[ "$1" = install ] || exit 0
pgrep -f '[G]eronimo-Win64-Shipping' >/dev/null && { echo "game is running"; exit 1; }
P="$GAME/Binaries/Win64/GML/plugins/Chimera"
mkdir -p "$P/Assets" && cp "$B/Chimera.dll" "$P/" && cp "$B"/Assets/* "$P/Assets/" && echo "installed to $P"
