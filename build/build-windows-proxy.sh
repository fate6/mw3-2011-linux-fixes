#!/usr/bin/env bash
# Build the native Windows proxy windows/winhttp.dll from src/.
# Requires MinGW-w64 (x86_64-w64-mingw32-gcc / g++) and make.
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
OUT="${1:-$ROOT/build-out/windows}"
mkdir -p "$OUT"
OUT="$(cd "$OUT" && pwd)"

CC=x86_64-w64-mingw32-gcc
CXX=x86_64-w64-mingw32-g++
INC="-I$ROOT/src/imgui -I$ROOT/src/imgui/backends -I$ROOT/src"
MODFLAG=""
if [ "${MW3TOOLKIT_MODLOADER:-0}" = "1" ]; then MODFLAG="-DMW3TOOLKIT_MODLOADER=1"; fi
CFLAGS="-O2 $MODFLAG -D_UCRT -D__USE_MINGW_ANSI_STDIO=0 -DUNICODE -D_UNICODE -DWIN32_LEAN_AND_MEAN -DMW3TOOLKIT_WINDOWS_PROXY $INC"
CXXFLAGS="-O2 $MODFLAG -fno-exceptions -fno-rtti -D_UCRT -D__USE_MINGW_ANSI_STDIO=0 -DUNICODE -D_UNICODE -DWIN32_LEAN_AND_MEAN -DIMGUI_IMPL_WIN32_DISABLE_GAMEPAD -DMW3TOOLKIT_WINDOWS_PROXY $INC"

$CC $CFLAGS -c "$ROOT/src/mw3toolkit.c" -o "$OUT/mw3toolkit.o"
$CC $CFLAGS -c "$ROOT/src/mw3toolkit_mods.c" -o "$OUT/mw3toolkit_mods.o"
$CC $CFLAGS -c "$ROOT/src/mw3toolkit_compat.c" -o "$OUT/mw3toolkit_compat.o"
$CC $CFLAGS -c "$ROOT/src/winhttp_proxy.c" -o "$OUT/winhttp_proxy.o"
$CXX $CXXFLAGS -c "$ROOT/src/mw3toolkit_overlay.cpp" -o "$OUT/mw3toolkit_overlay.o"

for f in imgui.cpp imgui_draw.cpp imgui_tables.cpp imgui_widgets.cpp; do
    $CXX $CXXFLAGS -c "$ROOT/src/imgui/$f" -o "$OUT/${f%.cpp}.o"
done
$CXX $CXXFLAGS -c "$ROOT/src/imgui/backends/imgui_impl_win32.cpp" -o "$OUT/imgui_impl_win32.o"
$CXX $CXXFLAGS -c "$ROOT/src/imgui/backends/imgui_impl_dx9.cpp" -o "$OUT/imgui_impl_dx9.o"

cd "$OUT"
$CXX -shared -s -o winhttp.dll \
    winhttp_proxy.o mw3toolkit.o mw3toolkit_mods.o mw3toolkit_overlay.o mw3toolkit_compat.o \
    imgui.o imgui_draw.o imgui_tables.o imgui_widgets.o \
    imgui_impl_win32.o imgui_impl_dx9.o \
    "$ROOT/src/winhttp_proxy.def" \
    -ld3d9 -luser32 -lgdi32 -lshell32 -ldwmapi -lucrtbase \
    -static-libgcc -static-libstdc++

if [ "${MW3TOOLKIT_MODLOADER:-0}" = "1" ]; then
    mkdir -p "$OUT/mods/weapon_camo"
    $CC -O2 -shared -s -D_UCRT -D__USE_MINGW_ANSI_STDIO=0 -DUNICODE -D_UNICODE \
        -DWIN32_LEAN_AND_MEAN -I"$ROOT/src" \
        "$ROOT/mods/weapon_camo/weapon_camo.c" -o "$OUT/mods/weapon_camo/weapon_camo.dll" \
        -lucrtbase -static-libgcc
    cp "$ROOT/mods/weapon_camo/mod.ini" "$OUT/mods/weapon_camo/mod.ini"
    cp "$ROOT/mods/weapon_camo/weapon_camo.ini" "$OUT/mods/weapon_camo/weapon_camo.ini"
fi

echo "Built $OUT/winhttp.dll"
