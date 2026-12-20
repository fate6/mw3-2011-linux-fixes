# MW3 2011 Linux Fix — single `winhttp.dll`

A single drop-in `winhttp.dll` for Call of Duty: Modern Warfare 3 (2011) on Linux/Proton. It merges:

- the online Play fix (`REQUEST_RESPONSE_STATE_REPLY_RECEIVED` winhttp state check)
- `com_maxfps` (FPS) patching
- `cg_fov` world FOV patching
- optional weapon/viewmodel FOV compensation (`weapon_fov`, via the game's `cg_gun_x` viewmodel pullback dvar)
- optional mouse sensitivity scaling via `m_yaw` / `m_pitch`
- ultrawide / 21:9 aspect-ratio fix (3440x1440 and other ratios wider than 16:9)
- anisotropic filtering (`r_texFilterAnisoMax` / `r_texFilterAnisoMin`)
- an in-game ImGui menu (**Insert** key) to edit every setting live and save back to `mw3fix.ini`

Built on Proton 11.0's Wine `winhttp.dll`; intended for the single-player listing (`iw5sp.exe`).

> **VAC / anti-cheat disclaimer:** `iw5mp.exe` (the separate multiplayer/PvP listing) is VAC-protected. Using this project or any of its files, hooks, memory patches, or modified DLLs with VAC-protected multiplayer may result in a permanent VAC ban. This project makes **no attempt to bypass, evade, or hide from VAC or any other anti-cheat**. Use it only with the non-VAC single-player listing (`iw5sp.exe`, campaign/Spec Ops), and do not load it in the multiplayer executable.

## Prebuilt DLLs (GitHub Releases)

Prebuilt binaries are attached to the latest GitHub Release rather than committed to `main`:

- **Proton/Linux:** download `winhttp-proton.dll`, rename it to `winhttp.dll`.
- **Native Windows:** download `winhttp-windows.dll`, rename it to `winhttp.dll`.
- **Config:** download `mw3fix.ini`.

Source code and build instructions are in this repository.

## Files

| File | Purpose |
| --- | --- |
| GitHub Releases | Prebuilt `winhttp-proton.dll`, `winhttp-windows.dll`, and `mw3fix.ini` (not stored in `main`) |
| `windows/` | Native Windows build docs + config template |
| `mw3fix.ini` | Configuration file read from the same folder as `winhttp.dll` |
| `src/mw3fix.c` | Patcher/config/side-panel logic (C) |
| `src/mw3fix_overlay.cpp` | D3D9 EndScene hook + ImGui menu (C++) |
| `src/mw3fix_api.h` | Shared C/C++ config API |
| `src/mw3fix_compat.c` | Small CRT compatibility shims for the C++ ImGui objects |
| `src/winhttp_proxy.c` / `.def` | Native Windows proxy that forwards WinHttp* to system winhttp (no online fix) |
| `src/imgui/` | Vendored Dear ImGui 1.91.8 core + Win32/DX9 backends |

## Install

1. Download `winhttp-proton.dll` from Releases and rename it to `winhttp.dll`. Put it and `mw3fix.ini` in the game folder (next to `iw5sp.exe`).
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
- **Anisotropic filtering** — forces `r_texFilterAnisoMax`/`r_texFilterAnisoMin`; `0` restores game defaults, `16` = 16x
- **Ultrawide aspect fix** — auto applies when resolution ratio > 1.85 (16:9)
- **Manual aspect override** — checkbox + aspect ratio slider (e.g. `2.3889` for 3440x1440)
- **Debug log** — toggle verbose dvar logging
- **Save to mw3fix.ini** — writes the current live values to `mw3fix.ini`
- **Reload from mw3fix.ini** — re-reads the file without restarting
- **Defaults** — resets to the shipped defaults (144 FPS / 105 world FOV / 80 weapon FOV / 0.1 sensitivity / 16x anisotropic filtering / ultrawide on)

Changes apply immediately; no restart needed. Disabling world FOV, weapon FOV, mouse scaling or ultrawide restores the previous/default values (ultrawide restores the detected width/height aspect).

## `mw3fix.ini`

```ini
fps=144
fov=105
weapon_fov=80
sens_scale=0.1
ultrawide=1
aspect=0
aniso=16
debug=0
```

- `fps` — target `com_maxfps` (an upper FPS cap, not a minimum); `0` disables the cap. It does not change the game's V-Sync setting. The allowed domain max is widened to 1000 like iwm-tool.py.
- `fov` — target world `cg_fov` in degrees; `0` disables. It is refreshed continuously because the game resets it.
- `weapon_fov` — target viewmodel/weapon FOV hint in degrees; `0` disables and lets the weapon follow world FOV.
  The engine has no separate weapon-FOV dvar, so the DLL pulls the viewmodel closer using the game's `cg_gun_x` dvar; the gun/arms stay visible while appearing larger and less "pushed forward" at wide world FOV.
  Lower values pull the gun closer; the effect saturates at roughly `-12` units of `cg_gun_x`.
- `sens_scale` — multiplies the default `m_yaw` / `m_pitch` (sign preserved for inverted mouse); `0` disables.
- `ultrawide` — `1` applies the true aspect ratio when resolution ratio > 1.85 (16:9); `0` disables.
- `aspect` — optional manual aspect ratio override (e.g. `2.3888889`); `0` = automatic.
- `aniso` — anisotropic filtering: sets both `r_texFilterAnisoMax` and `r_texFilterAnisoMin` to this value (`1`–`16`; `16` = 16x). `0` restores the game defaults. May take effect on the next map load.
- `debug` — `1` logs FOV/sensitivity/domain changes to `mw3fix.log`.

## Log

`mw3fix.log` is written next to `winhttp.dll`. It reports startup, signature resolution, hook installation, the overlay (`overlay D3D9 IAT hook installed`, `overlay ready ...`), applied aspect ratio, and any warnings. The overlay uses an in-place D3D9 vtable hook; no viewmodel code call sites are patched (weapon FOV uses only the `cg_gun_x` dvar).

## Known issue: mouse cursor after loading a map (Proton/Wine)

On some Proton/Wine setups MW3 can show its in-game cursor after loading a map until you click once, then snap the camera from the accumulated mouse movement. This is a known MW3 mouse-capture quirk and is **not caused by this DLL**: it still happens with the DLL disabled and also with the game set to **Windowed (No Border)**.

It is harmless after the first click and the project does not attempt to work around it. Related Wine/Proton mouse-capture reports sometimes mention `PROTON_ENABLE_WAYLAND=0` or gamescope's `--force-grab-cursor`, but those are external runtime options and have not been verified as a fix here.

## Windows build (`windows/`)

For native Windows, use the `winhttp-windows.dll` release asset instead of the Proton DLL; `windows/` holds the config template and Windows notes:

- `winhttp-windows.dll` is a native proxy DLL built with the same fixes and ImGui overlay (including the in-place D3D9 hook and `cg_gun_x` weapon FOV compensation), but forwards all WinHTTP calls to the real Microsoft `C:\Windows\System32\winhttp.dll`, so Windows networking behaves normally and **no Wine online fix is included**.
- Download `winhttp-windows.dll` from Releases, rename it to `winhttp.dll`, and copy it plus `windows/mw3fix.ini` next to `iw5sp.exe`; no launch options are needed on Windows.
- Everything else (Insert menu, live ini edits, Save/Reload, weapon FOV, ultrawide) works the same.

See `windows/README.md` for full instructions.

## License

- **Original project code** (`src/mw3fix*`, `src/winhttp_proxy.*`, build scripts, docs) is **MIT** licensed; see `LICENSE`.
- **Proton/Linux `winhttp-proton.dll` release asset**: modified Wine `winhttp` code is **LGPL-2.1-or-later**; see `LICENSE.LGPL-2.1` and `THIRD_PARTY_NOTICES.md`. The patch, modified sources, and build instructions are included so the Wine-derived parts can be modified and rebuilt.
- **Dear ImGui** (`src/imgui/`) is MIT; see `src/imgui/LICENSE.txt`.
- **`winhttp-windows.dll`** contains only the MIT project code and ImGui.

## Anti-cheat/Warning

`iw5mp.exe` (the multiplayer/PvP listing) is VAC-protected. Using this project in multiplayer may cause VAC bans — this project makes no attempt to bypass, evade, or hide from VAC or any other anti-cheat. It is intended only for the single-player listing (`iw5sp.exe`, including campaign and Spec Ops co-op), which is not VAC-secured. Do not enable the `WINEDLLOVERRIDES` launch option on, or otherwise load this DLL into, the separate multiplayer listing (`iw5mp.exe`).
