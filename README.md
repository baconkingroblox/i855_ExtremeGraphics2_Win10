# Intel Extreme Graphics 2 (855GM / Gen 2) for Windows 10 x86

Open-source **WDDM 1.3 Kernel-Mode Display-Only Driver (`i855kmdod` v1.3.0.8)** + **Hardware-Accelerated OpenGL 1.3 (`i855gl`)** + **Hardware YUV Video Overlay (`i855play`)** for Intel 855GM (`PCI\VEN_8086&DEV_3582`, Gen 2) on Windows 10 x86 (tested on Windows 10 Enterprise 2015 LTSB 1507 x86 via WinPOPBit).

---

## Why This Architecture Works Without DX9

Intel Gen 2 (830M / 845G / 852GM / 855GM / 865G) does not support Direct3D 9 / Shader Model 2.0, so it cannot implement a full WDDM D3D9 driver. Instead, this stack splits responsibilities cleanly:

1. **Kernel-Mode Display-Only Driver (`i855kmdod/i855kmdod.c`):**
   - Registers directly with `dxgkrnl.sys` (`IOCTL_DXGK_GET_KMDOD_INIT`, no `dispmprt.lib` version mismatch).
   - Takes over BIOS Pipe B + Plane B scanout (`BAR0` mapped `MmWriteCombined`), letting DWM composite normally via WARP (`PresentDisplayOnly`) without requiring DX9 on the GPU.
   - Implements real Pipe B VBlank IRQs (`PIPEBSTAT`/`PIPEBDSL`), a 64x64 ARGB hardware mouse cursor (`CURB*`), real LVDS panel power sequencing (`PP_CONTROL`/`LVDS`), and multi-resolution VidPN (`1024x768`, `800x600`, `640x480` 32-bit).
   - Leaves BIOS stolen memory (`0-32 MB`) untouched, initializes a 128 KB **Primary Ring Buffer 0 (`PRB0`)** + Hardware Status Page (`HWS`), and manages a ~96 MB dynamic **GTT** allocator (PTEs at MMIO `0x10000`) via `DxgkDdiEscape` (`i855_esc.h`):
     - `ALLOC_BO` / `FREE_BO` / `WRITE_BO` / `READ_BO`: GTT-mapped GPU buffers.
     - `EXEC_RING`: submits raw Gen 2 2D/3D command batches to `PRB0` with `MI_FLUSH` and HWS seqno retirement.
     - `PRESENT_BO`: hardware `XY_SRC_COPY_BLT` at native/centered resolution, or a **Gen 2 3D bilinear textured quad** to hardware-scale `640x480` / `800x600` fullscreen apps up to `1024x768`.
     - `OVERLAY_PUT` / `OVERLAY_OFF`: hardware YUV (`I420` / `YUY2`) video overlay via `MI_OVERLAY_FLIP` for zero-CPU color conversion and scaling.

2. **Hardware-Accelerated OpenGL 1.3 (`i855gl/`):**
   - Drop-in `opengl32.dll` built on `gdi32!D3DKMTEscape` -> `i855kmdod`.
   - CPU transform & lighting (`i855gl_tnl.c`, matching Gen 2 hardware capabilities) + full Gen 2 `_3DSTATE_*` / `_3DPRIMITIVE` hardware rasterizer and texture units (`i855gl_hw.c`).
   - Renders into GTT color + Z24S8 BOs and presents via `PRESENT_BO` (with automatic DWM-safe GDI fallback when occluded/backgrounded).

3. **Tools & Demos (`i855gl/`):**
   - `i855info.exe`: prints live `PRB0` ring, GTT usage, seqnos, `ESR`/`EIR`/`IPEIR`, VSync IRQ count, and overlay status.
   - `i855play.exe` (+ `play_youtube.bat`): drives the 855GM hardware YUV overlay using `ffmpeg` / `yt-dlp`.
   - `hzdemo3d.exe` / `hzdemo.exe` / `glbench.exe`: hardware OpenGL 1.3 benchmarks and refresh-rate demos.

---

## Package Contents

- `i855kmdod/` - Kernel driver source (`i855kmdod.c`, `i855_esc.h`, `i855kmdod.inf`, `build_kmdod.py`, `rollback_basicdisplay.bat`, plus standalone ring/overlay test tools `i855cube.c` and `i855yuv.c`).
- `i855gl/` - OpenGL 1.3 + WGL + ICD + tools source (`build_gl.cmd`).
- `prebuilt/driver/` - Test-signed `i855kmdod.sys` (v1.3.0.8), `i855kmdod.inf`, `i855kmdod.cat`, public test cert `i855kmdod_test.cer`, and `rollback_basicdisplay.bat`.
- `prebuilt/opengl_and_tools/` - Prebuilt `opengl32.dll`, `i855info.exe`, `i855play.exe`, `play_youtube.bat`, `hzdemo3d.exe`, `hzdemo.exe`, `glbench.exe`.

---

## Installing Prebuilt Binaries (855GM `DEV_3582`)

1. Enable test-signing (Admin CMD, then reboot):
   ```cmd
   bcdedit /set testsigning on
   ```
2. Trust the public test certificate (`prebuilt\driver\i855kmdod_test.cer`):
   ```cmd
   certutil -addstore Root i855kmdod_test.cer
   certutil -addstore TrustedPublisher i855kmdod_test.cer
   ```
3. Install the driver:
   ```cmd
   pnputil -i -a i855kmdod.inf
   ```
   (If you ever need to revert to `BasicDisplay`, run `rollback_basicdisplay.bat` as Administrator.)
4. For OpenGL 1.3 hardware acceleration in a game/app, place `prebuilt\opengl_and_tools\opengl32.dll` next to the game executable (or Java/game working directory).

---

## Building from Source

### Kernel Driver (`i855kmdod`)
Requires Visual Studio 2022 (x86 host/target tools), Windows 10 WDK/SDK headers, and Python 3 (`pefile` optional if verifying imports via `SYS1507`).
Set environment variables if your paths differ (`WDK_INC`, `SDK_INC`, `SDK_BIN`, `MSVC_BIN`, `MSVC_INC`, optional `SYS1507`), then run:
```cmd
python i855kmdod\build_kmdod.py
```

### OpenGL 1.3 DLL & Tools (`i855gl`)
Requires Visual Studio 2022 (`vcvars32.bat`, overrideable via `VCVARS32`):
```cmd
i855gl\build_gl.cmd
```

---

## Important Caveats for Porting to Other Extreme Graphics Hardware (830M / 845G / 852GM / 865G)

- **PCI ID & Pipe Assumption:** Currently targets `PCI\VEN_8086&DEV_3582` (855GM) and assumes active BIOS **Pipe B / Plane B (LVDS)**. Desktop 845G/865G boards typically scan out on **Pipe A / Plane A (CRT/VGA)** - porting requires detecting the active pipe (`PIPEACONF` vs `PIPEBCONF`) and reading `DSPA*`/`HTOTAL_A`/`VTOTAL_A`/`PIPEASTAT` instead of hardcoding Pipe B.
- **Panel Refresh-Rate Overclocking (`85 Hz` / `100 Hz`):** `I855SetRefreshRateLocked()` contains reduced-blanking PLL/timing values tuned specifically for the Toshiba SL10-117's `LP150X08-A3` `1024x768` LVDS panel. Disable `RefreshOcSupported` (force `FALSE`) before running on other panels/monitors.
- **32-bit Source Modes Only:** Only 32-bit modes (`1024x768`, `800x600`, `640x480`) are exposed in VidPN, matching WDDM 1.3 Display-Only requirements.

---

## Tested On

- **Toshiba Satellite SL10-117** - Pentium M 735 (and Celeron M 370), Intel 855GM (`PCI\VEN_8086&DEV_3582&CC_0300`), 1 GB DDR-266, 15.0" `1024x768` LVDS (`LP150X08-A3`), Windows 10 Enterprise 2015 LTSB (1507) x86 (WinPOPBit).
