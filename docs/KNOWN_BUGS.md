# Known Emulation Bugs & Compatibility Issues (ZSNES Legacy — 1.51 Base)

This document consolidates known bugs, freezes, graphical glitches, audio inaccuracies, and missing chip features documented in the ZSNES v1.51 source/docs and reported by active emulation communities.

> **Target Constraint:** Fixes should preserve **Pentium II 450 MHz** performance (max Pentium III 600 MHz) and keep Windows **98SE 7-DLL IAT** compatibility (`GDI32`, `KERNEL32`, `msvcrt`, `SHELL32`, `USER32`, `WINMM`, `WSOCK32`) alongside pure **MS-DOS**. Avoid blanket cycle-accurate rewrites when targeted, low-cost fixes solve the root cause.

---

## Active Investigation Queue

*(No active target currently queued — next candidates: `Kirby Super Star` / `Kirby's Dream Land 3` SA-1 smoke test, `src/zstate.c` chip savestate gaps, `Star Ocean`, `Der Langrisser`.)*

---

## Fixed Issues

### Killer Instinct (USA) — Combo's Stage Black Background
- **Status:** **FIXED & VERIFIED** (confirmed in-game with screenshot by user)
- **Category:** PPU / New Graphics Engine (`src/video/newgfx16.asm`)
- **Symptom:** Combo's gym stage rendered completely pure black behind Spinal/Jago and Combo across scanlines `y = 40..167` (only HUD and mat/floor visible).
- **Verified Root Cause:** On `y = 40..167`, HDMA `CH6` sets `TMW = 0x07` (hiding `BG1/BG2/BG3` on main screen, leaving only `OBJ` + black backdrop `CGRAM[0] = 0x0000`), `TSW = 0x10` (hiding only `OBJ` on subscreen, keeping `BG1/BG2/BG3` visible), `CGWSEL = 0x02`, and `CGADSUB = 0x20` (add subscreen to main backdrop). In `src/video/newgfx16.asm`, the `ngmsdraw` shortcut (`cgram[0] == 0 && (scaddtype & (TM | E0h)) == 20h`) set `FillSubScr[eax] = 0` and `clinemainsub = 1` unconditionally, disabling subscreen rendering/blending even when main/sub windows differed.
- **Fix (generic, ~0% overhead, no game hacks):** Guarded the `ngmsdraw`/`FillSubScr=0` shortcut in `src/video/newgfx16.asm` to require `winenabm == 0`, `winenabs == 0`, and `(scaddset & 30h) == 0`.
- **Verification:** Confirmed fixed in-game by user (full gym stage renders cleanly behind fighters). Both `zsnesw.exe` and `zsnes.exe` compiled cleanly; Win98SE 7-DLL IAT preserved.

### A.S.P. - Air Strike Patrol (USA) — Softlocks & Aircraft Shadow
- **Status:** **SOFTLOCKS & SHADOW FIXED & VERIFIED** (low-priority post-map hardlock `ZS4`/`ZS5` remains open)
- **Category:** CPU / NMI Timing (`src/cpu/irq.asm`, `src/cpu/regs.inc`, `src/cpu/regsw.inc`) + PPU mid-scanline `INIDISP` (`src/cpu/execute.asm`, `src/cpu/regsw.inc`, `src/video/procvid.asm`)
- **Symptoms:**
  1. Softlocks during gameplay (`ZS1`), after pressing Start (`ZS2`), and entering stage (`ZS3`).
  2. Missing aircraft shadow below the jet (used as bomb-drop reticle).
- **Verified Root Causes:**
  1. **Softlocks (`ZS1–ZS3`):** DMA/NMI queue-full spin loops (`80:D430–D447` / `80:D6BC–D6D0`) toggle `$4200.7` `0 -> 1` for only ~3 instructions. ZSNES only checked `INTEnab & 80h` at scanline 224 start, missing the NMI. Also, `reg4210r` skipped clearing `NMIEnab` back to `01h` while `curnmi == 1`, which would re-fire duplicate NMIs in the same VBlank after rising-edge detection.
  2. **Aircraft shadow:** `81:8F45..8F70` schedules an H+V IRQ (`VTIME = jet_y + 61`, `HTIME = (jet_x + 219) mod 339`) and `82:81C3..81D7` runs for 5 scanlines toggling `$2100` (`INIDISP`) from `$07` (brightness 7/15) back to `$0F` (15/15) ~9 dots later. ZSNES only applied one scalar `vidbright` value per scanline.
- **Fixes (generic, ~0% overhead when unused, no game hacks):**
  - Added `switchtonmiret` in `src/cpu/irq.asm` and rising-edge `$4200.7` NMI trigger (when `NMIEnab & 80h`) in `reg4200w` (`src/cpu/regsw.inc`).
  - Updated `reg4210r` (`src/cpu/regs.inc`) to always clear `NMIEnab = 01h` on read (matching hardware `RDNMI`).
  - Added generic mid-scanline `INIDISP` (`$2100`) brightness tracking (`MidBright*`, up to 4 events/scanline) with H-IRQ dot calculation (`execute.asm` + `regsw.inc`) and `ApplyMidLineBrightness` before `copyvid` in `src/video/procvid.asm` (fast `(px & [HalfTrans]) >> 1` path for `7/15` on RGB565/RGB555, generic `(b+1)/16` scale otherwise).
- **Remaining (Low Priority):** `ZS4`/`ZS5` post-map hardlock — CPU reaches `0F:8420` (`CMP $2140` waiting for SPC700 IPL `$BBAA`) after executing `80:8100` while `SPCRAM` still runs the in-game sound driver (`$F1 = 0x33`). The only `JMP $8000` in the ROM is the `80:CC22` IRQ watchdog check on `$0278 == 0` (zeroed by `82:95A2`). Deferred behind higher-priority games.
- **Verification:** Confirmed fixed in-game by user (aircraft shadow renders and gameplay softlocks resolved). Both `zsnesw.exe` and `zsnes.exe` compiled cleanly; Win98SE 7-DLL IAT preserved.

### Pseudo Hi-Res Translucency (`$2133` bit 3) — *Kirby's Dream Land 3*
- **Status:** **FIXED & VERIFIED** (live-tested with `.zst` and `.zs1` screenshots by user)
- **Category:** PPU / New Graphics Engine (`src/cpu/regsw.inc`, `src/video/newgfx16.asm`)
- **Symptom:** Water/mist layers using Pseudo Hi-Res (`TM=$17`, `TS=$13`, `CGWSEL=00`, `CGADSUB=00`, `SETINI=$08`) rendered completely solid/opaque; visual glitch under Waddle Dee in `.zst`.
- **Verified Root Cause:** `reg2133w` masked `interlval` with `41h`, discarding bit 3 (`08h` — Pseudo Hi-Res). `docs/readme.txt/readme.txt` previously stated *"no games are known to use this"*. Consequently `newgfx16.asm` disabled subscreen rendering (`FillSubScr=0`, `bh=0`) whenever `scaddtype == 0`.
- **Fix (0% overhead when unused, MMX + scalar, no hacks):**
  - Kept bit 3 in `reg2133w` (`and byte[interlval], 49h`).
  - Added per-scanline `PseudoHR[256]` flag in `src/video/newgfx16.asm` to enable subscreen rendering when `(interlval & 08h) && bgmode < 5` (using `CGRAM[0]` as subscreen backdrop if fixed color is off).
  - Added 50/50 `[HalfTrans]` main+sub blend in both `ProcessTransparencies` (scalar) and `TranspMMX` (MMX) when `PseudoHR[ebx] == 1 && (scadtng[ebx] & 3Fh) == 0`.
- **Verification:** Confirmed fixed in-game by user (water transparency and `.zst` scene clean). Both `zsnesw.exe` and `zsnes.exe` compiled cleanly; Win98SE 7-DLL IAT preserved.

### Chip Savestate Serialization (`src/zstate.c`, `src/chips/dsp3emu.c`, `src/chips/obc1emu.c`)
- **Status:** Built & IAT-verified (awaiting in-game test confirmation)
- **Fix:** Added a backwards-compatible `"ZLX1"` extension trailer (plus in-memory rewind support) serializing the previously missing chip states:
  - **Seta:** `SetaCmdEnable` (in addition to `setaramdata`)
  - **DSP-2:** buffer, enforcer queue/cursors, key bytes, state, input/temp, and `f0d` dimensions
  - **DSP-3:** all mutable globals + portable `SetDSP3` handler table ID (cross-platform/rebuild safe)
  - **OBC-1:** `OBC1_RAM` (`8 KB`) + registers (`Address`, `BasePtr`, `Shift`, `obc1_address`, `obc1_byte`)
  - **S-DD1:** bank registers (`SDD1BankA..D`) + `Sdd1Mode`/`Bank`/`Addr`/`NewAddr`
  - **S-RTC:** `RTCData` (`16 B`), `RTCPtr`, `RTCPtr2`, `RTCRest`
- **Compatibility:** Existing ZSNES v1.51 `.zst`/`.zs1` files (compressed/uncompressed, with/without thumbnails) remain 100% loadable.

### Super Mario RPG: Legend of the Seven Stars (SA-1)
- **Status:** **FIXED & VERIFIED (initial tests)** — softlocks, shaking dialog/black bar, and framerate issue confirmed fixed by user (full playthrough + other SA-1 games smoke test still recommended)
- **Category:** SA-1 coprocessor (`src/chips/sa1proc.asm`, `src/cpu/execute.asm`)
- **Symptoms:**
  1. Softlock (music/background scroll continue, inputs ignored) in Toad tutorial menu (`ZS1`), selecting an item in item menu (`ZS2` -> `ZS3`), and moving cursor to Mallow in equip menu (`ZS4` -> `ZS5`).
  2. Screen, text box, and bottom black bar shook while dialog text was drawn; degraded framerate.
- **Verified Root Cause (reproduced from `ZS1`, `ZS3`, `ZS5`):**
  1. All three softlocks stalled at the **exact same handshake**: SNES executes `C3:0651–066B` -> `7E:FA00` (`LDA $003002; BEQ $FA00`), waiting for SA-1 to finish `C3:0E78` and set `IRAM[$02] = 1`.
  2. All three `SA-1` states showed `X=$3320` (finished the 8-slot loop of `C3:0E78`), `SA1Ptr=C0:816F/8171`, and `IRAM[0..3]=00 01 00 01` — stuck waiting for `IRAM[$00] != 0`.
  3. On real hardware, the **10.74 MHz SA-1** finishes `C0:818C..C0:8169` (`STZ $00`) **long before** the 2.68/3.58 MHz SNES returns from `7E:FA00` and writes the next command (`STA $003000 = 1`).
  4. In ZSNES, `SA1Swap` executed only **1 SA-1 instruction** while granting `31` cycles (~8–10 instructions) to the SNES CPU — inverting the real clock ratio by ~30×, so the SNES wrote `IRAM[$00] = 1` and the lagging SA-1 immediately wiped it out with `C0:8169: STZ $00`, deadlocking both CPUs.
- **Fix (minimal CPU cost when idle, no game hacks):**
  - Updated `SA1Swap` in `src/chips/sa1proc.asm` to execute up to a **24-instruction burst** (~3:1 vs SNES) per swap, exiting immediately on the idle wait loop (`A5 00 F0 FC`), `SA1Control & 60h`, or pending `SA1DoIRQ`.
- **Verification:** Confirmed fixed in-game by user (softlocks in Toad tutorial, Item menu, and Equip menu resolved; text-box shaking, bottom black bar, and framerate resolved; *Booster Hill* also tested clean). *Kirby Super Star* (*The Great Cave Offensive*) also tested clean with no freezes, glitches, or lag. Both `zsnesw.exe` and `zsnes.exe` compiled cleanly; Win98SE 7-DLL IAT preserved.

### Speedy Gonzales: Los Gatos Bandidos (also affects *Sonic the Hedgehog 4* hack)
- **Status:** **FIXED & VERIFIED** (live-tested on *Sonic 4* `.zst`/`.zs1` and *Speedy Gonzales*)
- **Category:** No special chip — CPU Open Bus / MDR / HDMA timing
- **Symptom:** Pressing the green switch near the end of **Stage 6-1** (*Galactical Galaxies*) caused an indefinite freeze (background music kept playing).
- **Verified Root Cause (reproduced from *Sonic 4* `.zs1` save state):**
  1. Buggy game loop at `8D:9BE1–9BF1` does `TAX` over the loop index `X` while scanning `WRAM[$185D]` for object type `$000F`, so after reading slot 0 (`$09FD`), `INX; INX` sets `X=$09FF` and `LDA $185D,X` reads unmapped address **`$8D:225C`**.
  2. ZSNES's legacy `regINVALID` returned `ch` (high byte of address), trapping the loop in `$0000 -> $09FD -> $2222 -> $3A3A -> $5252 -> $0000 -> $0A59 -> $2222 -> ...` (exact `.zs1` state: `A=5252, X=5252, PC=8D:9BEA`).
  3. On real hardware, active **HDMA** channels (`CH2–CH6` in this scene; `CH3` outputs `$69` and `$01`, while the real sentinel `$1801` -> `$000F` lives at `WRAM[$18AB]`) drive the bus/MDR and break the loop.
- **Fix (0% normal CPU overhead, no game hacks):**
  - Added a 16-byte ring buffer (`hdma_ob_ring`, `hdma_ob_wr`, `hdma_ob_rd`, `hdma_ob_cnt`) populated by every HDMA byte transfer in `src/cpu/dma.asm` (`dohdma`, `hdmatype2`, `indirectaddr`, `hdmatype2indirect`) and cleared when HDMA is disabled.
  - Updated `regINVALID` in `src/cpu/regs.inc` to read from `hdma_ob_ring` when HDMA is active (keeping `mov al, ch` fallback when HDMA is inactive and preserving `SPC7110` handling).
- **Verification:** Exits cleanly to sentinel `X=$1801` (`$18AB` -> `$000F`) within 1 frame. Both `zsnesw.exe` and `zsnes.exe` compiled cleanly; Win98SE 7-DLL IAT preserved; confirmed working in-game by user.

---

## Individual Game Issues

| Game | Chip / Subsystem | Reported Issue | Source |
| :--- | :--- | :--- | :--- |
| **Super Mario RPG** | SA-1 | Freezes in multiple locations (equip menu, Croco/giant squid fights, star cutscenes); savestate/SRAM corruption risk | Emulation General Wiki, Emulator-Zone, Reddit, GameSpot |
| **Kirby Super Star** (*Fun Pak* / *Super Deluxe*) | SA-1 | Position/teleport glitches, falling through soft platforms, layer/logic glitches (e.g., Marx boss fight) | Community reports (Reddit / RetroGameTalk) |
| **Star Ocean** | S-DD1 / Timing | Incorrect battle speed, random freezes/crashes | `docs/readme.txt/games.txt`, Emulation General Wiki |
| **Der Langrisser** | Timing / CPU | Freezes after ~2–3 hours of play | Emulation General Wiki |
| **A.S.P. Air Strike Patrol** | PPU / IRQ / Timing | Aircraft shadow & `ZS1–ZS3` softlocks **FIXED**; post-map hardlock (`ZS4`/`ZS5`, `0F:8420` after `80:8100` soft reset) deferred (low priority) | User tests / byuu |
| **Killer Instinct** | PPU / Graphics | Combo's stage black background (`ngmsdraw` / `TMW`/`TSW` shortcut) — **FIXED** | User test / `docs/todo.txt` |
| **Final Fantasy III / VI** | PPU / Sprites | "Range Time Over" and sprite glitches | `docs/todo.txt` |
| **Tactics Ogre** | PPU / Graphics | Menu glitches | `docs/todo.txt` |
| **Super Aleste** (*Space Megaforce*) | PPU / Graphics | Incorrect offset-per-tile (OPT) in Stage 5 | `docs/todo.txt` |
| **Top Gear 3000** | DSP-4 | Graphics glitches *(tested clean through Track 3 in v1.6.0; 2P split-screen/branching check pending)* | `docs/todo.txt` / User test |
| **Guikuden 1** | Unknown / Core | Fails to run | `docs/todo.txt` |
| **Cu-On-Pa** | Unknown / Core | Fails to run | `docs/todo.txt` |
| **Mega Man X2 / X3** | C4 (HLE) | Vector/wireframe glitches, clipping, rare freezes when loading savestates mid-routine | Community reports |
| **Star Fox / Stunt Race FX / Vortex** | SuperFX | Polygon tearing/clipping, audio desync, occasional freezes | `docs/readme.txt/readme.txt`, NESdev/Reddit |

*Unverified / anecdote note:* Reports of Kirby Super Star triggering the Marx fight at the beginning of The Great Cave Offensive are not formally cataloged in official docs or wikis checked; likely related to memory/savestate corruption or older builds.

---

## Special Chips & Add-Ons Status

From `docs/readme.txt/readme.txt`, `docs/readme.txt/games.txt`, and `docs/todo.txt`:

| Chip / Add-On | `readme.txt` | `todo.txt` | Notes / Known Gaps |
| :--- | :---: | :---: | :--- |
| **C4** | 100% | — | Implemented via HLE shortcuts (*Mega Man X2 / X3*) |
| **DSP-1** | 100% | 95% | Supported (*Super Mario Kart*, *Pilotwings*, etc.) |
| **DSP-2** | 100% | — | Supported (*Dungeon Master*) |
| **DSP-3** | 80% | 50% | Partial (*SD Gundam GX*) |
| **DSP-4** | 95% | 95% | Visual glitches in *Top Gear 3000* |
| **OBC-1** | 100% | — | Supported (*Metal Combat*) |
| **SA-1** | 90% | 95% | Timing/IRQ/communication bugs & speed hacks (`src/cpu/execute.asm`) |
| **S-DD1** | 100% | — | Decompression supported; *Star Ocean* still unstable/wrong speed |
| **Seta ST010 (DSP-10)** | 99% | — | *F1 ROC II / Exhaust Heat II* |
| **Seta ST011 (DSP-11)** | 80% | 0% | Partial (*Hayazashi Nidan Morita Shougi*) |
| **Seta ST018 (RISC)** | 0% | 0% | **Not emulated** (*Hayazashi Nidan Morita Shougi 2*) |
| **SPC7110** | 100% (no decomp.) | Needs fixes | **No native decompression** — requires external `gpacks` |
| **S-RTC** | 95% | — | *Daikaijuu Monogatari II* |
| **SuperFX (GSU/GSU-2)** | 90% | done? | **Interleaved SuperFX ROMs unsupported** (must deinterleave externally) |
| **BS-X (Satellaview)** | 50% | 50% | Graphics glitches; several titles fail to boot |
| **Sufami Turbo** | 95% | — | Requires `STBIOS.BIN` |
| **Super Game Boy** | 0% | — | **Not emulated** |

---

## Savestate Serialization Gaps (`src/zstate.c`)

*Resolved via backwards-compatible `"ZLX1"` trailer + rewind serialization — see Fixed Issues above.*

---

## Core Architecture Bugs & Limitations

### CPU / Timing / DMA (`src/cpu/`)
- **65816 Timing:** Cycle counter conversion to 32-bit listed as pending in `docs/todo.txt`; 8-bit vs 16-bit mode and branch cycle differences are inaccurate.
- **IRQ / NMI / DMA / HDMA:** Coarse synchronization breaks tight mid-scanline raster effects and open-bus-dependent polling loops.
- **Hacks in core:**
  - `src/cpu/dma.asm` contains multiple `; bad hack _Demo_` entries (`mov bx, 2200h`).
  - `src/cpu/execute.asm` contains SA-1 speed hacks and sections marked `; Incorrect`.
- **ROM Hack Divergence (SMWCentral):** Loose memory/timing behavior lets broken ROM-hack code pass on ZSNES while failing on real hardware (and vice versa).

### PPU / Graphics (`src/video/`)
- **PPU / Graphics:** `src/video/newgfx16.asm` windowing and subscreen sprite issues listed in `docs/todo.txt`.
- **Missing PPU features (`docs/readme.txt/readme.txt`):** Pseudo 512 horizontal mode, some offset-per-tile modes, some direct color modes.
- **Mid-scanline effects:** Skipped/approximated (e.g., *Air Strike Patrol* shadow).

### Audio / SPC700 / DSP
- **Non-floating-point audio timer:** Causes subtle music timing drift (Emulation General Wiki).
- **ADSR release envelope:** Release values are not accurately emulated, making sustained/released notes sound wrong.
- **Pitch modulation / echo / FIR:** Approximated compared to real S-SMP/S-DSP hardware.
- **Coupling:** Disabling SPC emulation breaks many games (`docs/readme.txt/games.txt`).

### Community / Accuracy Notes
- **TASVideos / Speedrunning:** ZSNES is banned due to non-deterministic/inaccurate timing, RNG divergence, and input lag differences vs hardware.
- **TCRF:** Discouraged for research due to layer, Mode 7, and windowing inaccuracies.

---

## Suggested Fix Order (Performance-First)

1. **Chip Savestates (`src/zstate.c`)** — `SetaCmdEnable`, `DSP-2`, `DSP-3`, `OBC-1`, `S-DD1`, `S-RTC` (0% runtime FPS cost, very low risk).
2. **Super Mario RPG / SA-1 (`Kirby Super Star`)** — Active target: review IRQ/DMA/CPU sync and speed hacks.
3. **CPU / Timing / DMA** — 32-bit counter, *Der Langrisser*, *Star Ocean* stability/speed.
4. **SPC700 / DSP Audio** — Fix ADSR release envelope and timer precision cheaply.
5. **PPU / Mid-Scanline** — Pseudo Hi-Res, *Air Strike Patrol*, windowing/subscreen, *Killer Instinct* / *FF6*.
6. **Remaining Chips** — Native `SPC7110` decompression, `SuperFX` auto-deinterleave on load, `Seta ST011/ST018`.

---

## Bug Reproduction Checklist

For each game bug we investigate, collect:
1. **Pre-bug savestate (`.zst`)** — saved a few seconds *before* the freeze/glitch.
2. **Post-bug savestate (`.zst`)** — optional, if already locked.
3. **ROM info** — exact title, region, revision, checksum/header status (good dump).
4. **Repro steps** — short, exact sequence from the `.zst` slot.
5. **Reference comparison** — same sequence in a cycle-accurate emulator (e.g., `bsnes` / `Mesen`) to pinpoint the first diverging instruction, register read, or scanline event.
