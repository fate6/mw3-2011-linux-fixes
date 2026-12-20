# Building

## Windows proxy (`windows/winhttp.dll`)

```sh
# fixes-only
./build/build-windows-proxy.sh build-out/windows

# modloader (external mods in mods/<modid>/)
MW3TOOLKIT_MODLOADER=1 ./build/build-windows-proxy.sh build-out/windows-modloader
```

This cross-compiles from Linux with MinGW-w64 (`x86_64-w64-mingw32-gcc/g++`). The fixes-only build writes `build-out/windows/winhttp.dll`; the modloader build writes `build-out/windows-modloader/winhttp.dll` plus `mods/weapon_camo/` (mod DLL, manifest, default config). Upload the fixes-only DLL as `mw3-toolkit-windows.dll` and the modloader DLL as `mw3-toolkit-windows-modloader.dll` (do not commit binaries to `main`).

To build just the Weapon Camo mod DLL (it is a plain Windows x64 DLL and works with either platform's modloader build):

```sh
x86_64-w64-mingw32-gcc -O2 -shared -s -D_UCRT -D__USE_MINGW_ANSI_STDIO=0 \
  -DUNICODE -D_UNICODE -DWIN32_LEAN_AND_MEAN -Isrc \
  mods/weapon_camo/weapon_camo.c -o mods/weapon_camo/weapon_camo.dll \
  -lucrtbase -static-libgcc
```

## Proton/Linux `winhttp.dll`

The Proton builds are published as `mw3-toolkit-proton.dll` (fixes-only) and `mw3-toolkit-proton-modloader.dll`. Locally they are built as `winhttp.dll` from a rebuilt Wine `winhttp` builtin from the **Proton 11.0 Wine source tree**, with:

1. `build/proton-winhttp.patch` applied to `dlls/winhttp/main.c`, `Makefile.in`, and `request.c` (the online reply-state fix).
2. These files copied into the Wine tree's `dlls/winhttp/`:
   - `src/mw3toolkit.c`
   - `src/mw3toolkit_mods.c`
   - `src/mw3toolkit_api.h`
   - `src/mw3toolkit_host_api.h`
   - `src/mw3toolkit_ui.h`
   - `src/mw3toolkit_mods.h`
   - `src/mw3toolkit_compat.c`
   - `src/mw3toolkit_overlay.cpp`

   The Wine build uses the Wine make/header paths (`-Idlls/winhttp -Iinclude -Iinclude/msvcrt -D_UCRT -D__WINESRC__ ...`) so `snprintf`/`vsnprintf` resolve through `__stdio_common_*`; the `mw3toolkit_mods.c` loader is compiled with `-DMW3TOOLKIT_MODLOADER=1` in the modloader DLL and without it in the fixes-only DLL (the latter compiles no-op stubs and never scans `mods/`). The overlay object also needs `-I src/imgui -I src/imgui/backends -I src`.
3. The imgui objects built with `x86_64-w64-mingw32-g++` using:
   `-O2 -fno-exceptions -fno-rtti -D_UCRT -D__USE_MINGW_ANSI_STDIO=0 -DUNICODE -D_UNICODE -DWIN32_LEAN_AND_MEAN -DIMGUI_IMPL_WIN32_DISABLE_GAMEPAD`
   (core files `imgui.cpp`, `imgui_draw.cpp`, `imgui_tables.cpp`, `imgui_widgets.cpp`, backends `imgui_impl_win32.cpp`, `imgui_impl_dx9.cpp`, plus `mw3toolkit_overlay.cpp`).
4. Wine configured for x86_64 (`./configure --enable-archs=x86_64 --disable-tests --disable-win16 ...`) and built/linked as `dlls/winhttp/x86_64-windows/winhttp.dll` with `mw3toolkit_mods.o` in the object list.
5. The resulting DLL stripped and its PE optional-header `"Wine builtin DLL"` build-id signature changed to `"MW3 winhttp fix"` so Wine loads the local DLL as a native override rather than substituting its builtin copy. Run with `WINEDLLOVERRIDES="winhttp=n,b" %command%` only on the single-player Steam listing.

See `src/` for the current patcher, overlay, and proxy sources. The root `mw3toolkit.ini` documents the runtime configuration.

## Release assets

GitHub Release assets (not committed to `main`):

- `mw3-toolkit-proton.dll` — fixes-only Proton/Linux build
- `mw3-toolkit-proton-modloader.dll` — Proton/Linux build with external mod loader
- `mw3-toolkit-windows.dll` — fixes-only native Windows proxy
- `mw3-toolkit-windows-modloader.dll` — native Windows proxy with external mod loader
- `mw3-toolkit-weapon-camo.zip` — `mods/weapon_camo/{mod.ini,weapon_camo.dll,weapon_camo.ini}`
- `mw3toolkit.ini` — default core configuration template

For local modloader packaging, `build-out/windows-modloader/mods/weapon_camo/` is ready to include in the zip; the `mods/` folder is owned by the modloader layout and each mod's config lives beside its DLL.

## Licensing note

The Proton builds (`mw3-toolkit-proton*.dll`) contain modified Wine code under LGPL-2.1-or-later. The patch and build instructions here provide the source needed to rebuild them; see `../LICENSE`, `../LICENSE.LGPL-2.1`, and `../THIRD_PARTY_NOTICES.md`. Project-specific helper sources are MIT licensed.
