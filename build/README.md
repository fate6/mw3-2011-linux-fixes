# Building

## Windows proxy (`windows/winhttp.dll`)

```sh
./build/build-windows-proxy.sh
```

This cross-compiles from Linux with MinGW-w64 (`x86_64-w64-mingw32-gcc/g++`) and writes `build-out/windows/winhttp.dll`. Upload that file to GitHub Releases as `winhttp-windows.dll` (do not commit the binary to `main`).

## Proton/Linux `winhttp.dll`

The Proton build is published as the `winhttp-proton.dll` release asset. Locally it is built as `winhttp.dll` from a rebuilt Wine `winhttp` builtin from the **Proton 11.0 Wine source tree**, with:

1. `build/proton-winhttp.patch` applied to `dlls/winhttp/main.c`, `Makefile.in`, and `request.c` (the online reply-state fix).
2. These files copied into the Wine tree's `dlls/winhttp/`:
   - `src/mw3fix.c`
   - `src/mw3fix_api.h`
   - `src/mw3fix_compat.c`
   - `src/mw3fix_overlay.cpp`
3. The imgui objects built with `x86_64-w64-mingw32-g++` using:
   `-O2 -fno-exceptions -fno-rtti -D_UCRT -D__USE_MINGW_ANSI_STDIO=0 -DUNICODE -D_UNICODE -DWIN32_LEAN_AND_MEAN -DIMGUI_IMPL_WIN32_DISABLE_GAMEPAD`
   (core files `imgui.cpp`, `imgui_draw.cpp`, `imgui_tables.cpp`, `imgui_widgets.cpp`, backends `imgui_impl_win32.cpp`, `imgui_impl_dx9.cpp`, plus `mw3fix_overlay.cpp`).
4. Wine configured for x86_64 (`./configure --enable-archs=x86_64 --disable-tests --disable-win16 ...`) and `make dlls/winhttp/x86_64-windows/winhttp.dll`.
5. The resulting DLL stripped and its PE optional-header `"Wine builtin DLL"` build-id signature changed to `"MW3 winhttp fix"` so Wine loads the local DLL as a native override rather than substituting its builtin copy. Run with `WINEDLLOVERRIDES="winhttp=n,b" %command%` only on the single-player Steam listing.

See `src/` for the current patcher, overlay, and proxy sources. The root `mw3fix.ini` documents the runtime configuration.

## Release assets

GitHub Release assets (not committed to `main`):

- `winhttp-proton.dll` — built from `winhttp.dll` (Proton/Linux)
- `winhttp-windows.dll` — built from `windows/winhttp.dll` (native Windows proxy)
- `mw3fix.ini` — default configuration template

## Licensing note

The Proton build (`winhttp-proton.dll`) contains modified Wine code under LGPL-2.1-or-later. The patch and build instructions here provide the source needed to rebuild it; see `../LICENSE`, `../LICENSE.LGPL-2.1`, and `../THIRD_PARTY_NOTICES.md`. Project-specific helper sources are MIT licensed.
