# ZSNES Legacy v1.6.0 (Enhanced for DOS & Windows)

An actively maintained fork of **ZSNES 1.51** focused on keeping **both MS-DOS (`zsnes.exe`) and Windows (`zsnesw.exe`)** as first-class targets while preserving the original x86 assembly optimizations.

Modern SNES emulators have long dropped MS-DOS support, leaving retro PCs, Windows 9x systems, and pure DOS setups stuck with unpatched 2007 binaries. This project keeps native MS-DOS and Windows builds alive, compilable with modern toolchains, and adapted aiming both classic CRT hardware and modern widescreen/4K displays.

---

## What's New in v1.6.0

- **Core & Game Compatibility Fixes (low/zero overhead, no game hacks):**
  - **Super Mario RPG & SA-1:** Fixed SA-1↔SNES synchronization in `SA1Swap` (24-instruction burst matching real 3:1 clock ratio with immediate idle exit), resolving Toad tutorial, Item menu, and Equip menu softlocks, dialog/black-bar shaking, Booster Hill, and framerate issues (also verified clean on *Kirby Super Star: The Great Cave Offensive*).
  - **Speedy Gonzales / Sonic 4 hack:** Added 16-byte HDMA open-bus ring buffer for `regINVALID`, resolving the Stage 6-1 switch freeze.
  - **Kirby's Dream Land 3 (Pseudo Hi-Res):** Implemented `$2133` bit 3 50/50 main+sub blending in both scalar and MMX paths, fixing opaque water/mist layers.
  - **A.S.P. - Air Strike Patrol:** Implemented rising-edge NMI trigger on `$4200.7` (`switchtonmiret`), fixed `reg4210r` to always clear `NMIEnab` on read, and added generic mid-scanline `INIDISP` (`$2100`) brightness rendering (`ApplyMidLineBrightness`) with H-IRQ dot tracking — fixing both the gameplay softlocks and the iconic missing aircraft shadow.
  - **Killer Instinct:** Fixed `ngmsdraw` shortcut skipping subscreen rendering when `TMW`/`TSW`/color-math windows differ, restoring Combo's gym stage background.
- **Chip Savestates & Rewind (`ZLX1` extension):** Added backwards-compatible serialization for **Seta**, **DSP-2**, **DSP-3**, **OBC-1**, **S-DD1**, and **S-RTC** (old v1.51 `.zst`/`.zs1` files remain 100% compatible).
- **Video Filters & Display:** Combinable viewport-aligned scanlines with all filters (`NTSC`, `2xSaI`, `SEagle`, `S2x`, `HQ2x/3x/4x`), `CropOverscan` (8px top/bottom), OpenGL 1.1 CRT mask (`NONE` / `APERTURE` / `SHADOW`, zero shaders), and DOS VESA2 scaled modes `19..36` integer horizontal interpolation.
- **GUI & Branding:** Updated About box to **ZSNES Legacy 1.6.0** and added plug-and-play joystick/gamepad GUI navigation (`JoyPad1Move = 1` by default, Win32 slot 0 fallback, safe around text input).

---

## Key Features

### MS-DOS (`zsnes.exe`)
- **60 FPS on Real Hardware (DOS / Win9x):** Fixed timer IRQ0 (`handler8h`) `EDX`/`ES` register clobbering around GCC-compiled `Game60hzcall`, fixed `SPCRAM[65536]` buffer sizing, and unified `-DNO_DEBUGGER` compilation flags across C/ASM/PSR targets.
- **High-Resolution VESA 2.0 Scaled Modes (`19..36`) & Viewport-Aligned Scanlines:**
  - Classic modes `0..18` (ModeQ, ModeX, `320x240`, `512x384`, `640x480`, `800x600x16B`, etc.) remain unchanged for purists and CRT setups.
  - Added scaled 16-bit VESA2 modes (`NumVideoModes = 37`) covering netbook, 4:3, 16:10, 16:9, and ultrawide monitors:
    - `19`: `800x600x16S VESA2`
    - `20`: `1024x600x16 VESA2`
    - `21`: `1024x768x16 VESA2`
    - `22`: `1280x720x16 VESA2`
    - `23`: `1280x800x16 VESA2`
    - `24`: `1280x1024x16VESA2`
    - `25..36`: `1152x864`, `1360x768`, `1366x768`, `1440x900`, `1600x900`, `1600x1200`, `1680x1050`, `1920x1080`, `1920x1200`, `2560x1080`, `2560x1440`, `3440x1440`
  - Fast 32-bit aligned LFB software scaler (`DosBlitVesa2Scaled16` using precomputed X/Y lookup tables, cached scanlines up to `4096px` wide, and `rep movsl` in `ES`), preserving triple buffering (`Triplebufen`) and 15-bit VBE mode color conversion (`ConvertToAFormat`), with SWAR 32-bit **25% / 50% / FULL** viewport-aligned scanlines.
- **5 Aspect Ratios in DOS:** Unlocked `STRETCH`, `4:3`, `8:7`, `16:10`, and `16:9` (`Keep4_3Ratio`, hotkey `R` in the Video Filters tab) for scaled DOS modes with clean black pillarbox/letterbox borders.
- **Sound Blaster IRQ & DMA Hardening:** Fixed swapped `0Ch`/`0D8h` DMA flip-flop clear ports in `GetCDMAPos`, added `sb_in_proc` re-entrancy guard and `fnsave`/`frstor` FPU/MMX protection around `ProcessSoundBuffer`, and expanded Sound Blaster DMA half-buffer sizes (`BufferSize`/`BufferSizes`) for smoother playback.
- **Native DOS UDP Netplay (Watt-32) + Auto-DHCP:** Built-in 5-player UDP Netplay over Packet Drivers (`INT 60h`) with automatic DHCP/BOOTP when `WATTCP.CFG` is absent, local IP display on Host, LAN discovery (`SCAN LAN`), full cross-play with Windows (`zsnesw.exe`), in-game `T` chat, receive-only IMA ADPCM voice chat (`DOS: LISTEN ONLY [RX]`), and clean exit (`BYE`) on shutdown.

### Windows (`zsnesw.exe`)
- **Selectable Video Renderer (`RENDER` Tab), Multi-Monitor & Clean Exit:** Choose between **DirectDraw 7** (low RAM footprint ~64 MB, ideal for Win9x/retro rigs) and **OpenGL** (hardware scaling + optional Bilinear Filter and **Integer Scaling**) with an in-GUI `RESTART NOW` prompt. Clean **`WINDOWED`** / **`FULLSCREEN`** (borderless) modes with full **multi-monitor** support (drag freely across displays via Virtual Screen clamping, `Win+Shift+←/→` and `Alt+Shift+←/→` monitor switching via dynamic `user32.dll` lookups — zero extra IAT imports), clean Alt+Tab handling, and proper Alt+F4 process termination (`WM_CLOSE`/`WM_DESTROY`/`WM_QUIT`).
- **Dynamic XInput Support & Audio Output Device Selector:**
  - Runtime-loaded **XInput** (`xinput1_4.dll` → `xinput1_3.dll` → `xinput9_1_0.dll`) with throttled hot-plug (1 Hz polling for disconnected slots), independent LT/RT triggers, dual sticks, and 10 buttons — zero extra IAT imports, keeping Win98SE compatibility intact.
  - Dynamic DirectSound **`OUTPUT DEVICE:`** selector in the `SOUND CONFIG` window via `DirectSoundEnumerateA`.
- **Redesigned `RESOLUTION` Tab & Viewport-Aligned Scanlines:** Unified resolution list (`Windowed`, `Borderless FS`, `Fullscreen`, and `Allow Filters` controls) up to `5120x2160` (`NumVideoModes = 127`) and `CUSTOM` up to `7680x4320`, with properly aligned scanlines across all windowed and fullscreen sizes.
- **5 Aspect Ratio Modes:** Replaced the binary 4:3 checkbox with `STRETCH`, `4:3`, `8:7`, `16:10`, and `16:9` in the Video Filters UI and `Keep4_3Ratio` config (hotkey `R`).
- **Windows 98SE & Modern Windows Compatibility:**
  - Runtime shims (`src/win/lib.c`) for GCC 13 `libstdc++` gthr/condition-variable imports (`GetThreadId`, `TryEnterCriticalSection`, `InitializeConditionVariable`, `SleepConditionVariableCS`, `WakeConditionVariable`, `WakeAllConditionVariable`) so `zsnesw.exe` runs natively on **Windows 98SE / XP** with zero Vista+ `KERNEL32.dll` IAT dependencies.
  - Dynamic runtime `SetProcessDPIAware()` lookup, `16bpp`-first fullscreen preference with 32bpp & **Borderless Fullscreen** fallbacks, software `16->32` fallback for `DD_CFB16`, and `DDSCAPS_SYSTEMMEMORY` drawing surfaces for fast CPU locks.
- **Audio & 60/50 FPS Pacing Fixes:**
  - Replaced legacy `double`/QPC bit-punning and `SemaphoreThread` contention with 64-bit `LARGE_INTEGER` QPC math, `timeBeginPeriod(1)` focus recovery (`EnsureTimerPeriod`), Win9x `Sleep()` bypass during active gameplay, and `1`-tick Auto Frame Rate jitter tolerance (`vcache.asm`) for steady 60 FPS NTSC / 50 FPS PAL.
  - Fixed DirectSound ring buffer wrap-around copy, expanded buffer sizing (~`250 ms`) with `45 ms` cushion above `WritePos`, and added `DSBSTATUS_BUFFERLOST` recovery.

### Core & Toolchain Modernization
- **BPS / UPS / IPS Soft-Patching:** Native `.BPS` and `.UPS` patch decoders (including `.ZIP` auto-detection, CRC32 validation, and `maxromspace` bounds checks) alongside hardened `.IPS` support.
- **DSP Accuracy & MMX Safety:** Fixed DSP echo FIR sign/accumulation and PMON pitch modulation interpolation, fixed `LPFstereo` buffer overrun, added calibrated **SNES RC** hardware-matched low-pass rolloff, and added missing `emms` in `DSPInterpolate_8` (`src/cpu/dspproc.asm`).
- **5-Player Cross-Platform LAN / UDP Netplay v2, Microphone & Chat (DOS ↔ Windows):** Deterministic star-topology UDP lockstep (`P1` Host + `P2..P5` Clients, Winsock 1.1 on Win32 / Watt-32 on DOS) organized into 3 dedicated **`NETPLAY`** menu windows:
  - **`LAN / UDP`:** Pre-game Lobby with ROM/CRC32/region verification, `READY`/`START`, **`SCAN LAN`** UDP broadcast discovery, live **`PING` (ms)** readout, on-demand zlib-compressed **`SYNC`** state resync, automatic Multitap (`3..5P`), synced cold Reset, SRAM protection, and menu-open heartbeats (`5 min` idle limit).
  - **`MICROPHONE`:** **8 kHz IMA ADPCM Voice Chat** with **`ENABLE VOICE CHAT`**, **`PRESS TO TALK`** with rebindable **`KEY:`**, **`DUCK GAME AUDIO`**, **`VOICE VOLUME` (`25%–200%`)**, WinMM microphone selector + live meter + TX AGC (`1×–8×`) on Windows (listen-only RX on DOS), and `[MIC P2]` speaker OSD during gameplay.
  - **`CHAT`:** Scrollable **32-message chat history** (11 visible rows with `^`/`V` scroll buttons), plus in-game `T` quick chat.
- **Save State, ROM Header & Reset Hardening:** Hardened bounds checks in `zstate.c` (compressed save states, SuperFX registers) and `initc.c` (ROM header bounds), plus pointer provenance fixes so GCC 12/13 at `-O3` (`-fno-strict-aliasing`) never miscompiles Save States (`F2`/`F4`) or Rewind. Defaulted `SRAMSave5Sec = 1`.
- **Reproducible Cross-Compilation:** Compiles cleanly on Linux/WSL using `i686-w64-mingw32-gcc` (Win32), `i586-pc-msdosdjgpp-gcc` (DOS), and NASM (`src/makefile.ms`).

---

## Building from Source

Both binaries can be built via [build.sh](build.sh) (Linux / WSL Ubuntu) or [build.bat](build.bat) (Windows calling WSL Ubuntu).

The build scripts expect the cross-toolchains under `/root/zsnes_env` inside WSL/Linux:
- **Win32:** `i686-w64-mingw32-gcc` / `g++` + zlib/libpng in `/root/zsnes_env/mingw32-prefix`
- **DOS:** DJGPP (`i586-pc-msdosdjgpp-gcc` / `g++`) in `/root/zsnes_env/djgpp/bin` + zlib/libpng/`libwatt.a` (Watt-32) in `/root/zsnes_env/djgpp-deps`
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
