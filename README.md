# MW3 2011 Toolkit — single `winhttp.dll`

A single drop-in `winhttp.dll` for Call of Duty: Modern Warfare 3 (2011) on Linux/Proton and Windows. It merges:

- the online Play fix (`REQUEST_RESPONSE_STATE_REPLY_RECEIVED` winhttp state check)
- `com_maxfps` (FPS) patching
- `cg_fov` world FOV patching
- optional weapon/viewmodel FOV compensation (`weapon_fov`, via the game's `cg_gun_x` viewmodel pullback dvar)
- optional mouse sensitivity scaling via `m_yaw` / `m_pitch`
- ultrawide / 21:9 aspect-ratio fix (3440x1440 and other ratios wider than 16:9)
- anisotropic filtering (`r_texFilterAnisoMax` / `r_texFilterAnisoMin`)
- an in-game ImGui menu (**Insert** key) to edit every setting live and save back to `mw3toolkit.ini`
- optional external mod loader (`mods/` folder) in the modloader build, starting with the client-side Weapon Camo mod

Built on Proton 11.0's Wine `winhttp.dll` for Linux/Proton, with a native Windows proxy using the real system `winhttp.dll`; intended for the single-player listing (`iw5sp.exe`).

> **VAC / anti-cheat disclaimer:** `iw5mp.exe` (the separate multiplayer/PvP listing) is VAC-protected. Using this project or any of its files, hooks, memory patches, or modified DLLs with VAC-protected multiplayer may result in a permanent VAC ban. This project makes **no attempt to bypass, evade, or hide from VAC or any other anti-cheat**. Use it only with the non-VAC single-player listing (`iw5sp.exe`, campaign/Spec Ops), and do not load it in the multiplayer executable.

## Prebuilt DLLs (GitHub Releases)

Prebuilt binaries are attached to the latest GitHub Release rather than committed to `main` (release assets from v1.4 onward use these `mw3-toolkit-*` names; older releases used the former `winhttp-*` names):

- **Fixes-only:** `mw3-toolkit-proton.dll` (Proton/Linux) and `mw3-toolkit-windows.dll` (native Windows). Rename the one you need to `winhttp.dll`.
- **Modloader:** `mw3-toolkit-proton-modloader.dll` (Proton/Linux) and `mw3-toolkit-windows-modloader.dll` (native Windows). Rename the one you need to `winhttp.dll`.
- **Weapon Camo mod:** `mw3-toolkit-weapon-camo.zip` — extract its `mods/weapon_camo/` folder next to `winhttp.dll`. Works with both modloader builds (the mod DLL is a plain Windows x64 DLL).
- **Config:** `mw3toolkit.ini`.

The fixes-only builds include every gameplay fix and the overlay menu but ignore the `mods/` folder. The modloader builds include the same fixes plus the mod loader; external mods live in `mods/<modid>/` next to `winhttp.dll`.

Source code and build instructions are in this repository.

## Files

| File | Purpose |
| --- | --- |
| GitHub Releases | Prebuilt fixes-only and modloader DLLs, `mw3-toolkit-weapon-camo.zip`, and `mw3toolkit.ini` (not stored in `main`) |
| `windows/` | Native Windows build docs + config template |
| `mods/weapon_camo/` | Weapon Camo mod sources/templates (`mod.ini`, `weapon_camo.c`, `weapon_camo.ini`) |
| `mods/amethyst_camo/`, `mods/sapphire_camo/`, `mods/joono_wrap/` | Example data-only custom camo mods (DDS textures + `camo.ini`) |
| `mw3toolkit.ini` | Core configuration file read from the same folder as `winhttp.dll` |
| `src/mw3toolkit.c` | Patcher/core config/dvar worker (C) |
| `src/mw3toolkit_mods.c` | External mod loader (`mods/<modid>/mod.ini`) |
| `src/mw3toolkit_host_api.h` | Mod host API header shipped in the docs/source for mod authors |
| `src/mw3toolkit_ui.h` | UI wrapper prototypes used by the host API |
| `src/mw3toolkit_overlay.cpp` | D3D9 EndScene hook + ImGui menu + host UI wrappers (C++) |
| `src/mw3toolkit_gfx.h` | Host API header for render-thread D3D9 texture creation from data mods |
| `src/mw3toolkit_api.h` | Shared C/C++ config API |
| `src/mw3toolkit_compat.c` | Small CRT compatibility shims for the C++ ImGui objects |
| `src/winhttp_proxy.c` / `.def` | Native Windows proxy that forwards WinHttp* to system winhttp (no online fix) |
| `src/imgui/` | Vendored Dear ImGui 1.91.8 core + Win32/DX9 backends |

## Install

1. Download the Proton DLL from Releases (fixes-only `mw3-toolkit-proton.dll`, or `mw3-toolkit-proton-modloader.dll` if you want mods) and rename it to `winhttp.dll`. Put it and `mw3toolkit.ini` in the game folder (next to `iw5sp.exe`).
   - For the modloader build, also extract `mw3-toolkit-weapon-camo.zip` into the same folder so you have `mods/weapon_camo/mod.ini`, `weapon_camo.dll`, and `weapon_camo.ini`. A fixes-only build does not need a `mods/` folder.
2. Keep this Steam launch option on the **single-player listing** so Wine loads the local DLL instead of its builtin one:

   ```
   WINEDLLOVERRIDES="winhttp=n,b" %command%
   ```

   The separate multiplayer listing does not share that launch option; without the override Proton uses its builtin `winhttp.dll` and this DLL is not loaded there.

   **Upgrading from an older build:** if `mw3toolkit.ini` is missing next to `winhttp.dll` and the legacy `mw3fix.ini` exists, the DLL renames it to `mw3toolkit.ini` automatically on first run (copying if a rename is not possible). The old `mw3fix.log` is left untouched, and an existing `mods/weapon_camo/weapon_camo.ini` keeps working unchanged. With `debug=1` the migration is logged as `mw3toolkit: migrated legacy mw3fix.ini to mw3toolkit.ini`.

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
- **Debug log** — master switch for `mw3toolkit.log`; when off, the DLL writes no log file
- **Verbose log** — sub-option (only active with Debug log on) adding FOV/sensitivity/domain detail
- **Mods** (modloader build only) — each loaded mod is listed by name and draws its own section; the Weapon Camo mod adds **Default weapon camo**, **Per-weapon camo** combos, and **Reset per-weapon camos**
- **Save to mw3toolkit.ini** — writes the current live values to `mw3toolkit.ini` and saves each loaded mod's own config (for Weapon Camo: `mods/weapon_camo/weapon_camo.ini`)
- **Reload from mw3toolkit.ini** — re-reads `mw3toolkit.ini` and each mod's config without restarting
- **Defaults** — resets to the shipped defaults (144 FPS / 105 world FOV / 80 weapon FOV / 0.1 sensitivity / 16x anisotropic filtering / ultrawide on) and resets loaded mods to their defaults

Changes apply immediately; no restart needed. Disabling world FOV, weapon FOV, mouse scaling or ultrawide restores the previous/default values (ultrawide restores the detected width/height aspect).

## `mw3toolkit.ini`

```ini
fps=144
fov=105
weapon_fov=80
sens_scale=0.1
ultrawide=1
aspect=0
aniso=16
debug=0
log_verbose=0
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
- `debug` — `1` enables writing `mw3toolkit.log`; `0` (default) disables the log file entirely (no file writes).
- `log_verbose` — `1` adds verbose FOV/sensitivity/domain messages to the log; requires `debug=1`.

Camo settings are no longer core `mw3toolkit.ini` keys; they live in `mods/weapon_camo/weapon_camo.ini` (see below). If the mod's own config file is missing, the Weapon Camo mod falls back to reading old `weapon_camo=` / `camo_*=` lines from `mw3toolkit.ini` (including a legacy `mw3fix.ini` that was renamed during upgrade).

## Mods (`mods/` folder, modloader build only)

The modloader build scans `mods/<modid>/mod.ini` next to `winhttp.dll` (the game folder) at startup and loads enabled mods. A mod directory is self-contained (its own DLL, manifest, and per-mod config):

```
mods/
  weapon_camo/
    mod.ini            manifest (name, version, dll, enabled, config)
    weapon_camo.dll    native x64 Windows DLL exporting the mod API
    weapon_camo.ini    per-mod configuration
```

Example `mod.ini`:

```ini
name=Weapon Camo
version=1.0.0
dll=weapon_camo.dll
enabled=1
config=weapon_camo.ini
```

- `enabled=0` keeps the mod installed but unloaded. `dll` and `config` default to `<modid>.dll` and `<modid>.ini` if omitted.
- A mod DLL exports `mw3_mod_init` (required) and optionally `mw3_mod_tick`, `mw3_mod_draw_ui`, `mw3_mod_save_config`, `mw3_mod_reload_config`, `mw3_mod_reset_defaults`. The host passes a `mw3_host_api_t` (`src/mw3toolkit_host_api.h`) with logging, UTF-8 file read/write, and ImGui control callbacks. Mods are loaded into the same process as the game, so only use mods you trust.
- Mods are loaded in mod-directory order; a missing `mod.ini`, missing DLL, failed init, or missing `mw3_mod_init` is logged (when `debug=1`) and that mod is skipped without blocking the others.
- The Weapon Camo mod is client-side rendering only: it validates the local weapon definitions and points each camo-capable weapon's viewmodel slot at the selected camo model already shipped by the game. It does not patch game code, does not inject camo bits into networked weapon variants, and does not ship `.ff` files or textures. Each player sees their own selected camo on their own purchased/picked-up weapons; camos are not shared visually between co-op clients.
- Weapon Camo config (`mods/weapon_camo/weapon_camo.ini`): `weapon_camo=<0..16>` default and `camo_<weapon>=<0..16>` per-weapon overrides. Stock camo indices: 0=Off, 1=Classic, 2=Snow, 3=Multicam, 4=Digital Urban, 5=Hex, 6=Choco, 7=Snake, 8=Blue, 9=Red, 10=Autumn, 11=Gold, 12=Marine, 13=Winter. Data-mod camo IDs follow: 14=Amethyst, 15=Sapphire, 16=Joono (when their data mods are installed). Handguns have no camo assets in MW3 and are skipped.
- Stock camo pointer changes update the held first-person viewmodel after swapping weapons and back; data-mod camos and menus use the same client-side viewmodel-only behavior. Each player sees only their own selected camo.

### Data-only custom camo mods (`type=data`)

A data mod has **no DLL**: `mod.ini` sets `type=data`, usually `config=camo.ini`, and `camo.ini` defines a custom camo ID, display name, base material, and DDS textures. The host scans data mods first so the Weapon Camo code mod can enumerate them; they appear in the overlay camo menus after Winter.

```ini
# mods/amethyst_camo/mod.ini
name=Amethyst Camo
version=1.0.0
type=data
enabled=1
config=camo.ini

# mods/amethyst_camo/camo.ini
id=14
name=Amethyst
base_camo=11
color_texture=textures/amethyst_col.dds
spec_texture=textures/amethyst_spec.dds
```

- `id` must be 14..31 and unique; `name` is the menu label; `base_camo` selects the stock material (0 = plain/off material, 1 = Classic, 11 = Gold; custom textures are patched onto that model/material).
- `color_texture` and `spec_texture` are uncompressed 32-bit BGRA DDS files (up to 4096×4096; Joono uses 1024×1024). `keep_spec=1` leaves the base material's stock specular map instead of replacing it; `keep_detail=1` leaves the stock detail layer instead of using the neutral mid-gray detail texture.
- Bundled examples: `mods/amethyst_camo/` (id 14, purple metallic on Gold), `mods/sapphire_camo/` (id 15, blue metallic on Gold), and `mods/joono_wrap/` (id 16, 8×8 repeat sticker wrap on Classic with neutral gray detail and matte spec). Copy the folders into the game's `mods/` directory (the modloader build loads them automatically).
- Data mods are loaded before code mods and are purely client-side rendering; they ship no `.ff`/game assets and never touch networked weapon variants.

## Log

`mw3toolkit.log` is written next to `winhttp.dll` only while `debug=1`. It reports startup, signature resolution, hook installation, the overlay (`overlay D3D9 IAT hook installed`, `overlay ready ...`), applied aspect ratio, and any warnings; `log_verbose=1` adds per-tick dvar detail. The overlay uses an in-place D3D9 vtable hook; no viewmodel code call sites are patched (weapon FOV uses only the `cg_gun_x` dvar).

## Known issue: mouse cursor after loading a map (Proton/Wine)

On some Proton/Wine setups MW3 can show its in-game cursor after loading a map until you click once, then snap the camera from the accumulated mouse movement. This is a known MW3 mouse-capture quirk and is **not caused by this DLL**: it still happens with the DLL disabled and also with the game set to **Windowed (No Border)**.

It is harmless after the first click and the project does not attempt to work around it. Related Wine/Proton mouse-capture reports sometimes mention `PROTON_ENABLE_WAYLAND=0` or gamescope's `--force-grab-cursor`, but those are external runtime options and have not been verified as a fix here.

## Windows build (`windows/`)

For native Windows, use the `mw3-toolkit-windows.dll` release asset instead of the Proton DLL; `windows/` holds the config template and Windows notes:

- `mw3-toolkit-windows.dll` (fixes-only) and `mw3-toolkit-windows-modloader.dll` (with external mod loader) are native proxy DLLs built with the same fixes and ImGui overlay (including the in-place D3D9 hook and `cg_gun_x` weapon FOV compensation), but forward all WinHTTP calls to the real Microsoft `C:\Windows\System32\winhttp.dll`, so Windows networking behaves normally and **no Wine online fix is included**.
- Download the Windows DLL you want, rename it to `winhttp.dll`, and copy it plus `windows/mw3toolkit.ini` next to `iw5sp.exe`; no launch options are needed on Windows. For the modloader build, also extract `mods/weapon_camo/` next to it.
- Everything else (Insert menu, live ini edits, Save/Reload, weapon FOV, ultrawide, and the mod loader in the modloader build) works the same.

See `windows/README.md` for full instructions.

## License

- **Original project code** (`src/mw3toolkit*`, `src/winhttp_proxy.*`, build scripts, docs) is **MIT** licensed; see `LICENSE`.
- **Proton/Linux `mw3-toolkit-proton.dll` release asset**: modified Wine `winhttp` code is **LGPL-2.1-or-later**; see `LICENSE.LGPL-2.1` and `THIRD_PARTY_NOTICES.md`. The patch, modified sources, and build instructions are included so the Wine-derived parts can be modified and rebuilt.
- **Dear ImGui** (`src/imgui/`) is MIT; see `src/imgui/LICENSE.txt`.
- **`mw3-toolkit-windows.dll`** contains only the MIT project code and ImGui.

## Anti-cheat/Warning

`iw5mp.exe` (the multiplayer/PvP listing) is VAC-protected. Using this project in multiplayer may cause VAC bans — this project makes no attempt to bypass, evade, or hide from VAC or any other anti-cheat. It is intended only for the single-player listing (`iw5sp.exe`, including campaign and Spec Ops co-op), which is not VAC-secured. Do not enable the `WINEDLLOVERRIDES` launch option on, or otherwise load this DLL into, the separate multiplayer listing (`iw5mp.exe`).
