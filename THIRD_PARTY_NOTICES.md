# License and third-party notices

## Project code — MIT

The original code and documentation in this repository are licensed under the
MIT License; see `LICENSE`. This covers the helper/overlay/proxy sources
(`src/mw3toolkit*`, `src/winhttp_proxy.*`), the Weapon Camo mod (`mods/`), the
build scripts and the README files, except where noted below.

## Wine — LGPL-2.1-or-later

The Proton `mw3-toolkit-proton.dll` / `mw3-toolkit-proton-modloader.dll` release assets are modified builds of Wine's
`winhttp` builtin DLL from the Proton 11.0 Wine source tree (Wine 11.0 code).
Wine is licensed under the GNU Lesser General Public License, version 2.1 or
later; the full license text is in `LICENSE.LGPL-2.1`.

The following are Wine-derived / LGPL-2.1-or-later material, not MIT:

- `build/proton-winhttp.patch` — modifications to Wine's `dlls/winhttp/`
- `mw3-toolkit-proton.dll` / `mw3-toolkit-proton-modloader.dll` — compiled modified Wine DLLs (distributed as a whole
  under LGPL-2.1-or-later because it contains Wine code)
- Any Wine source files or modified Wine binaries you build from the patch

Corresponding source: the upstream Proton 11.0 Wine source tree plus
`build/proton-winhttp.patch`, the files in `src/` copied into
`dlls/winhttp/`, and the build instructions in `build/README.md`. The patch,
helper sources, and build instructions are published here so recipients can
modify and rebuild the Wine parts.

## Dear ImGui — MIT

`src/imgui/` is Dear ImGui 1.91.8, licensed under the MIT License. See
`src/imgui/LICENSE.txt` for its copyright and license text.

## Windows proxy

The `mw3-toolkit-windows.dll` / `mw3-toolkit-windows-modloader.dll` release assets and the
`mw3-toolkit-weapon-camo.zip` mod DLL contain the project's original MIT-licensed
proxy/mod/helper code plus Dear ImGui (MIT). They do not contain Wine code.

## References and credits

Implementation ideas and reverse-engineering references came from the public
MW3 modding community:

- `iwm-tool.py` by sperm
- Flawless Widescreen's MW3 module
- Widescreen Fixer
- BetterCOD
- MW32011NCP reverse-engineering notes

The original third-party reference archives (`flawlesswidescreen_x64.zip`,
`WidescreenFixer-r737.7z`) are not redistributed in this repository.
