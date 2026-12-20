# MW3 2011 Toolkit — Windows build (no Wine online fix)

> **VAC / anti-cheat disclaimer:** `iw5mp.exe` (the separate multiplayer/PvP listing) is VAC-protected. Using this project or any of its files, hooks, memory patches, or modified DLLs with VAC-protected multiplayer may result in a permanent VAC ban. This project makes **no attempt to bypass, evade, or hide from VAC or any other anti-cheat**. Use it only with the non-VAC single-player listing (`iw5sp.exe`, campaign/Spec Ops), and do not load it in the multiplayer executable.

This folder contains docs and the config template for the **native Windows** build. Prebuilt DLLs are published on the repo's Releases page. They contain the same gameplay fixes as the Proton build but **not** Wine's winhttp implementation or the Wine online-fix patch.

## What is different from the Proton build

- The Proton `mw3-toolkit-proton.dll` release asset is a rebuilt Wine `winhttp.dll` with the online `REQUEST_RESPONSE_STATE_REPLY_RECEIVED` workaround.
- The Windows `mw3-toolkit-windows.dll` release asset is a lightweight **proxy** that forwards all 15 `WinHttp*` functions imported by MW3 to the real Microsoft `C:\Windows\System32\winhttp.dll`. Windows networking behaves exactly like stock Windows; there is no online fix to apply.
- Both platforms have two variants: fixes-only (`mw3-toolkit-proton.dll` / `mw3-toolkit-windows.dll`) and modloader (`mw3-toolkit-proton-modloader.dll` / `mw3-toolkit-windows-modloader.dll`).
- All fixes are included in both variants:
  - FPS (`com_maxfps`)
  - World FOV (`cg_fov`)
  - Weapon/viewmodel FOV compensation (`weapon_fov`, via `cg_gun_x` viewmodel pullback)
  - Mouse sensitivity scaling (`m_yaw` / `m_pitch`)
  - Ultrawide / 21:9 aspect fix
  - Anisotropic filtering (`r_texFilterAnisoMax` / `r_texFilterAnisoMin`)
  - **Insert**-key ImGui menu to edit all settings live and save `mw3toolkit.ini`

The modloader variants additionally load external mods from `mods/<modid>/` next to `winhttp.dll` (same layout as the Proton build). The fixes-only variants ignore that folder.

## Install on Windows

1. Download the Windows DLL you want from Releases:
   - fixes-only: `mw3-toolkit-windows.dll`
   - with mods: `mw3-toolkit-windows-modloader.dll`

   Rename it to `winhttp.dll`.
2. Copy `winhttp.dll` and `mw3toolkit.ini` into the Steam MW3 game folder next to `iw5sp.exe` (the single-player listing).

   If upgrading from an older build, the DLL renames a legacy `mw3fix.ini` to `mw3toolkit.ini` automatically on first run when the new file is missing.
3. For the modloader build, also download `mw3-toolkit-weapon-camo.zip` and extract its `mods/` folder into the game folder so the layout is:

   ```
   <game folder>/
     winhttp.dll
     mw3toolkit.ini
     mods/
       weapon_camo/
         mod.ini
         weapon_camo.dll
         weapon_camo.ini
       amethyst_camo/    (optional data-only custom camos from this repo:
       sapphire_camo/     mod.ini + camo.ini + DDS textures, no DLL)
       joono_wrap/
   ```

4. Launch the game from the **single-player listing** in Steam (campaign / Spec Ops). No launch options are required — Windows loads the local `winhttp.dll` automatically.
5. Press **Insert** in-game to open the menu. The modloader build shows loaded mods under a **Mods** section.

The same `mw3toolkit.ini` keys apply:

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

`debug=1` enables writing `mw3toolkit.log`; `debug=0` disables the log file entirely. `log_verbose=1` adds FOV/sensitivity/domain detail (requires `debug=1`).

Weapon Camo settings live in `mods/weapon_camo/weapon_camo.ini`:

```ini
weapon_camo=0
camo_iw5_acr_mp=11
camo_iw5_spas12_mp=11
```

`weapon_camo` is the default (`0` Off, `1` Classic, `2` Snow, `3` Multicam, `4` Digital Urban, `5` Hex, `6` Choco, `7` Snake, `8` Blue, `9` Red, `10` Autumn, `11` Gold, `12` Marine, `13` Winter, plus data-mod IDs `14` Amethyst, `15` Sapphire, `16` Joono when those data mods are installed); `camo_<weapon>` overrides per weapon. Handguns have no camo assets in MW3. Camos are client-side and per player: in co-op each player sees only their own selected camo on their own weapons. Stock/model camo changes update the held viewmodel after swapping weapons and back. Both co-op players should run the same version/build to avoid gameplay desync.

## Uninstall

Delete the copied `winhttp.dll` (and optionally `mw3toolkit.ini`, `mw3toolkit.log`, and the `mods/` folder) from the game folder.

## Anti-cheat/Warning

`iw5mp.exe` (the multiplayer/PvP listing) is VAC-protected. Using this project in multiplayer may cause VAC bans — this project makes no attempt to bypass, evade, or hide from VAC or any other anti-cheat. Use only with the single-player listing (`iw5sp.exe`), including campaign and Spec Ops co-op. Do **not** use it in the separate PvP multiplayer listing (`iw5mp.exe`): that app is VAC-protected and modified DLLs / memory patches are bannable there.
