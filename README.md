# MW3 2011 Linux Fix — single `winhttp.dll`

A single drop-in `winhttp.dll` for Call of Duty: Modern Warfare 3 (2011) on Linux/Proton. It merges:

- the online Play fix (`REQUEST_RESPONSE_STATE_REPLY_RECEIVED` winhttp state check)
- `com_maxfps` (FPS) patching
- `cg_fov` world FOV patching
- optional weapon/viewmodel FOV compensation (`weapon_fov`, via the game's `cg_gun_x` viewmodel pullback dvar)
- optional mouse sensitivity scaling via `m_yaw` / `m_pitch`
- ultrawide / 21:9 aspect-ratio fix (3440x1440 and other ratios wider than 16:9)
- an in-game ImGui menu (**Insert** key) to edit every setting live and save back to `mw3fix.ini`

Built on Proton 11.0's Wine `winhttp.dll`; intended for the single-player listing (`iw5sp.exe`).

> **VAC / anti-cheat disclaimer:** `iw5mp.exe` (the separate multiplayer/PvP listing) is VAC-protected. Using this project or any of its files, hooks, memory patches, or modified DLLs with VAC-protected multiplayer may result in a permanent VAC ban. This project makes **no attempt to bypass, evade, or hide from VAC or any other anti-cheat**. Use it only with the non-VAC single-player listing (`iw5sp.exe`, campaign/Spec Ops), and do not load it in the multiplayer executable.

## Files

| File | Purpose |
| --- | --- |
| `winhttp.dll` | The merged Proton/Wine DLL (place next to `iw5mp.exe` / `iw5sp.exe`) |
| `windows/` | Native Windows build: proxy `winhttp.dll` (no Wine online fix) + ini + install README |
| `mw3fix.ini` | Configuration file read from the same folder as `winhttp.dll` |
| `src/mw3fix.c` | Patcher/config/side-panel logic (C) |
| `src/mw3fix_overlay.cpp` | D3D9 EndScene hook + ImGui menu (C++) |
| `src/mw3fix_api.h` | Shared C/C++ config API |
| `src/mw3fix_compat.c` | Small CRT compatibility shims for the C++ ImGui objects |
| `src/winhttp_proxy.c` / `.def` | Native Windows proxy that forwards WinHttp* to system winhttp (no online fix) |
| `src/imgui/` | Vendored Dear ImGui 1.91.8 core + Win32/DX9 backends |

## Install

1. Copy `winhttp.dll` and `mw3fix.ini` into the game folder (next to `iw5sp.exe` / `iw5mp.exe`).
2. Keep this Steam launch option on the **single-player listing** so Wine loads the local DLL instead of its builtin one:

   ```
   WINEDLLOVERRIDES="winhttp=n,b" %command%
   ```

   The separate multiplayer listing does not share that launch option; without the override Proton uses its builtin `winhttp.dll` and this DLL is not loaded there.

3. For ultrawide / 21:9, set the game resolution to your monitor's native resolution (for example `2560x1080`, `3440x1440`, or `3840x1600`). Use the game's video options, or edit `players2/config_mp.cfg` for multiplayer / `players2/config.cfg` for single-player and Spec Ops:

   ```
   seta r_mode "<width>x<height>"
   seta r_aspectRatio "auto"
   ```

   The DLL also applies the aspect fix automatically whenever the current game resolution is wider than 16:9.

## In-game menu (ImGui)

Press **Insert** while the game window is focused to open/close the overlay. It is rendered through the game's own D3D9 device (EndScene hook, works under Proton/DXVK and native Windows D3D9) and supports mouse + keyboard navigation.

Controls:

- **Max FPS (0 = off)** — `com_maxfps` target
- **World FOV override** — enable checkbox + `cg_fov` slider (65–140°)
- **Weapon FOV** — viewmodel pullback compensation; `0` = follow world FOV (off), `65` = strongest pullback, `80` = moderate, lower values = gun appears larger/closer
- **Mouse sensitivity** — scales `m_yaw`/`m_pitch` from stock `0.022`; `0` disables
- **Ultrawide aspect fix** — auto applies when resolution ratio > 1.85 (16:9)
- **Manual aspect override** — checkbox + aspect ratio slider (e.g. `2.3889` for 3440x1440)
- **Debug log** — toggle verbose dvar logging
- **Save to mw3fix.ini** — writes the current live values to `mw3fix.ini`
- **Reload from mw3fix.ini** — re-reads the file without restarting
- **Defaults** — resets to the shipped defaults (144 FPS / 105 world FOV / 80 weapon FOV / 0.1 sensitivity / ultrawide on)

Changes apply immediately; no restart needed. Disabling world FOV, weapon FOV, mouse scaling or ultrawide restores the previous/default values (ultrawide restores the detected width/height aspect).

## `mw3fix.ini`

```ini
fps=144
fov=105
weapon_fov=80
sens_scale=0.1
ultrawide=1
aspect=0
debug=0
```

- `fps` — target `com_maxfps`; `0` disables. The allowed domain max is widened to 1000 like iwm-tool.py.
- `fov` — target world `cg_fov` in degrees; `0` disables. It is refreshed continuously because the game resets it.
- `weapon_fov` — target viewmodel/weapon FOV hint in degrees; `0` disables and lets the weapon follow world FOV.
  The engine has no separate weapon-FOV dvar, so the DLL pulls the viewmodel closer using the game's `cg_gun_x` dvar; the gun/arms stay visible while appearing larger and less "pushed forward" at wide world FOV.
  Lower values pull the gun closer; the effect saturates at roughly `-12` units of `cg_gun_x`.
- `sens_scale` — multiplies the default `m_yaw` / `m_pitch` (sign preserved for inverted mouse); `0` disables.
- `ultrawide` — `1` applies the true aspect ratio when resolution ratio > 1.85 (16:9); `0` disables.
- `aspect` — optional manual aspect ratio override (e.g. `2.3888889`); `0` = automatic.
- `debug` — `1` logs FOV/sensitivity/domain changes to `mw3fix.log`.

## Log

`mw3fix.log` is written next to `winhttp.dll`. It reports startup, signature resolution, hook installation, the overlay (`overlay D3D9 IAT hook installed`, `overlay ready ...`), applied aspect ratio, and any warnings. The overlay uses an in-place D3D9 vtable hook; no viewmodel code call sites are patched (weapon FOV uses only the `cg_gun_x` dvar).

## Known issue: mouse cursor after loading a map (Proton/Wayland)

On some Proton/Wayland setups MW3 can show its in-game cursor after loading a map until you click, then snap the camera from the accumulated mouse movement. This is not caused by the DLL's fixes (it happens with the DLL removed) and comes from the game's fullscreen mouse-capture behavior under Wine/Proton.

Workarounds to try:

- Use **Windowed (No Border)** instead of fullscreen (`seta r_displayMode "windowed (no border)"` in `players2/config.cfg`, or change Display Mode in the video options).
- Try forcing the X11/XWayland path with `PROTON_ENABLE_WAYLAND=0` in the launch options (keep the `WINEDLLOVERRIDES` option if using the DLL).
- If using gamescope, try `--force-grab-cursor`.

## Windows build (`windows/`)

For native Windows, use the `windows/` folder instead of the root DLL:

- `windows/winhttp.dll` is a native proxy DLL rebuilt with the same fixes and ImGui overlay (including the in-place D3D9 hook and `cg_gun_x` weapon FOV compensation), but forwards all WinHTTP calls to the real Microsoft `C:\Windows\System32\winhttp.dll`, so Windows networking behaves normally and **no Wine online fix is included**.
- Copy `windows/winhttp.dll` and `windows/mw3fix.ini` next to `iw5sp.exe`; no launch options are needed on Windows.
- Everything else (Insert menu, live ini edits, Save/Reload, weapon FOV, ultrawide) works the same.

See `windows/README.md` for full instructions.

## License

- **Original project code** (`src/mw3fix*`, `src/winhttp_proxy.*`, build scripts, docs) is **MIT** licensed; see `LICENSE`.
- **Root `winhttp.dll` / Proton build**: modified Wine `winhttp` code is **LGPL-2.1-or-later**; see `LICENSE.LGPL-2.1` and `THIRD_PARTY_NOTICES.md`. The patch, modified sources, and build instructions are included so the Wine-derived parts can be modified and rebuilt.
- **Dear ImGui** (`src/imgui/`) is MIT; see `src/imgui/LICENSE.txt`.
- **`windows/winhttp.dll`** contains only the MIT project code and ImGui.

## Anti-cheat/Warning

`iw5mp.exe` (the multiplayer/PvP listing) is VAC-protected. Using this project in multiplayer may cause VAC bans — this project makes no attempt to bypass, evade, or hide from VAC or any other anti-cheat. It is intended only for the single-player listing (`iw5sp.exe`, including campaign and Spec Ops co-op), which is not VAC-secured. Do not enable the `WINEDLLOVERRIDES` launch option on, or otherwise load this DLL into, the separate multiplayer listing (`iw5mp.exe`).
