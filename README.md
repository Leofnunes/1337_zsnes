# 1337 ZSNES (ZSNES 1.51 Enhanced for DOS & Windows)

An actively maintained fork of **ZSNES 1.51** focused on keeping **both MS-DOS (`zsnes.exe`) and Windows (`zsnesw.exe`)** as first-class targets while preserving the original x86 assembly optimizations.

Modern SNES emulators have long dropped MS-DOS support, leaving retro PCs, Windows 9x systems, and pure DOS setups stuck with unpatched 2007 binaries. This project keeps native MS-DOS and Windows builds alive, compilable with modern toolchains, and adapted aiming both classic CRT hardware and modern widescreen/4K displays.

---

## Key Features

### MS-DOS (`zsnes.exe`)
- **60 FPS on Real Hardware (DOS / Win9x):** Fixed timer IRQ0 (`handler8h`) `EDX`/`ES` register clobbering around GCC-compiled `Game60hzcall`, fixed `SPCRAM[65536]` buffer sizing, and unified `-DNO_DEBUGGER` compilation flags across C/ASM/PSR targets.
- **High-Resolution VESA 2.0 Scaled Modes (`19..24`):**
  - Classic modes `0..18` (ModeQ, ModeX, `320x240`, `512x384`, `640x480`, `800x600x16B`, etc.) remain unchanged for purists and CRT setups.
  - Added scaled 16-bit VESA2 modes:
    - `19`: `800x600x16S VESA2`
    - `20`: `1024x600x16 VESA2`
    - `21`: `1024x768x16 VESA2`
    - `22`: `1280x720x16 VESA2`
    - `23`: `1280x800x16 VESA2`
    - `24`: `1280x1024x16VESA2`
  - Fast 32-bit aligned LFB software scaler (`DosBlitVesa2Scaled16` using precomputed X/Y lookup tables, cached scanlines, and `rep movsl` in `ES`), preserving triple buffering (`Triplebufen`) and 15-bit VBE mode color conversion (`ConvertToAFormat`).
- **5 Aspect Ratios in DOS:** Unlocked `STRETCH`, `4:3`, `8:7`, `16:10`, and `16:9` (`Keep4_3Ratio`, hotkey `R` in the Video Filters tab) for scaled DOS modes with clean black pillarbox/letterbox borders.

### Windows (`zsnesw.exe`)
- **Modern Widescreen & 4K Resolutions:** Fixed DirectDraw crashes/failures above `1024x768` and expanded presets up to `3840x2160` (`1280x720`, `1280x800`, `1366x768`, `1440x900`, `1600x900`, `1680x1050`, `1920x1080`, `1920x1200`, `2560x1440`, `3840x2160`), plus `CUSTOM` resolution bounds up to `7680x4320` (`NumVideoModes = 83`).
- **5 Aspect Ratio Modes:** Replaced the binary 4:3 checkbox with `STRETCH`, `4:3`, `8:7`, `16:10`, and `16:9` in the Video Filters UI and `Keep4_3Ratio` config (hotkey `R`).
- **Modern GPU & High-DPI Compatibility:**
  - Dynamic runtime `SetProcessDPIAware()` lookup (zero hard dependency on Vista+ DLL exports so Windows 98SE/2000/XP compatibility is preserved).
  - Automatic 32bpp DirectDraw fallback and **Borderless Fullscreen** fallback whenever `IDirectDraw7::SetDisplayMode` fails on modern Windows / GPUs (e.g., Windows 10/11 + RX 6000 / RTX drivers).

### Core & Toolchain Modernization
- **Save State & Reset Hardening:** Hardened pointer provenance in `zstate.c` (`memcpyinc`/`memcpyrinc`, SA-1 `IRAM - 0x3000` pointer arithmetic) and `initc.c` so GCC 12/13 at `-O3` (`-fno-strict-aliasing`) never miscompiles Save States (`F2`/`F4`) or Rewind.
- **Reproducible Cross-Compilation:** Compiles cleanly on Linux/WSL using `i686-w64-mingw32-gcc` (Win32), `i586-pc-msdosdjgpp-gcc` (DOS), and NASM (`src/makefile.ms`).

---

## Building from Source

Both binaries can be built via [build.sh](build.sh) (Linux / WSL Ubuntu) or [build.bat](build.bat) (Windows calling WSL Ubuntu).

The build scripts expect the cross-toolchains under `/root/zsnes_env` inside WSL/Linux:
- **Win32:** `i686-w64-mingw32-gcc` / `g++` + zlib/libpng in `/root/zsnes_env/mingw32-prefix`
- **DOS:** DJGPP (`i586-pc-msdosdjgpp-gcc` / `g++`) in `/root/zsnes_env/djgpp/bin` + zlib/libpng in `/root/zsnes_env/djgpp-deps`
- **Assembler:** `nasm`

```bat
:: From Windows (CMD or PowerShell):
build.bat all
build.bat win
build.bat dos
build.bat clean
```

```bash
# From Linux / WSL:
./build.sh all
```

Output executables are placed in `dist/zsnesw.exe` and `dist/zsnes.exe`.

---

## License & Credits

- Licensed under the **GNU General Public License v2** — see [docs/license.txt](docs/license.txt).
- Based on **ZSNES 1.51** by the **ZSNES Team** (`zsKnight`, `_Demo_`, `pagefault`, `Nach`, and all contributors listed in [docs/authors.txt](docs/authors.txt)).
