# MW3 2011 Linux Fix — Windows build (no Wine online fix)

> **VAC / anti-cheat disclaimer:** `iw5mp.exe` (the separate multiplayer/PvP listing) is VAC-protected. Using this project or any of its files, hooks, memory patches, or modified DLLs with VAC-protected multiplayer may result in a permanent VAC ban. This project makes **no attempt to bypass, evade, or hide from VAC or any other anti-cheat**. Use it only with the non-VAC single-player listing (`iw5sp.exe`, campaign/Spec Ops), and do not load it in the multiplayer executable.

This folder contains docs and the config template for the **native Windows** build. The prebuilt DLL is published on the repo's Releases page as `winhttp-windows.dll`. It contains the same gameplay fixes as the Proton build but **not** Wine's winhttp implementation or the Wine online-fix patch.

## What is different from the Proton build

- The Proton `winhttp-proton.dll` release asset is a rebuilt Wine `winhttp.dll` with the online `REQUEST_RESPONSE_STATE_REPLY_RECEIVED` workaround.
- The Windows `winhttp-windows.dll` release asset is a lightweight **proxy** that forwards all 15 `WinHttp*` functions imported by MW3 to the real Microsoft `C:\Windows\System32\winhttp.dll`. Windows networking behaves exactly like stock Windows; there is no online fix to apply.
- All other features are included and identical:
  - FPS (`com_maxfps`)
  - World FOV (`cg_fov`)
  - Weapon/viewmodel FOV compensation (`weapon_fov`, via `cg_gun_x` viewmodel pullback)
  - Mouse sensitivity scaling (`m_yaw` / `m_pitch`)
  - Ultrawide / 21:9 aspect fix
  - Anisotropic filtering (`r_texFilterAnisoMax` / `r_texFilterAnisoMin`)
  - **Insert**-key ImGui menu to edit all settings live and save `mw3fix.ini`

## Install on Windows

1. Download `winhttp-windows.dll` from this repo's Releases page and rename it to `winhttp.dll`.
2. Copy the renamed `winhttp.dll` and `mw3fix.ini` into the Steam MW3 game folder next to `iw5sp.exe` (the single-player listing).
3. Launch the game from the **single-player listing** in Steam (campaign / Spec Ops). No launch options are required — Windows loads the local `winhttp.dll` automatically.
4. Press **Insert** in-game to open the menu.

The same `mw3fix.ini` keys apply:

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

## Uninstall

Delete the copied `winhttp.dll` (and optionally `mw3fix.ini` / `mw3fix.log`) from the game folder.

## Anti-cheat/Warning

`iw5mp.exe` (the multiplayer/PvP listing) is VAC-protected. Using this project in multiplayer may cause VAC bans — this project makes no attempt to bypass, evade, or hide from VAC or any other anti-cheat. Use only with the single-player listing (`iw5sp.exe`), including campaign and Spec Ops co-op. Do **not** use it in the separate PvP multiplayer listing (`iw5mp.exe`): that app is VAC-protected and modified DLLs / memory patches are bannable there.
