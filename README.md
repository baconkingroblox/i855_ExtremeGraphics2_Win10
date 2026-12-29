# Intel Extreme Graphics 2 (855GM) for Windows 10 x86

An open-source graphics driver and hardware-accelerated OpenGL 1.3 stack for the Intel 855GM (`PCI\VEN_8086&DEV_3582`) on 32-bit Windows 10. Built and tested on Windows 10 Enterprise 2015 LTSB (1507) x86 with WinPOPBit.

## How it works without DirectX 9

Intel Gen 2 graphics (830M, 845G, 852GM, 855GM, 865G) do not support DirectX 9 shaders, so they cannot run a full WDDM Direct3D 9 driver. This project works around that by splitting the work into two parts:

1. **Display driver (`i855kmdod`):**
   A WDDM 1.3 display-only driver that lets Windows handle desktop composition in software while still using the real 855GM hardware for:
   - Native display output, hardware VSync, hardware mouse cursor, and laptop backlight/panel power control.
   - `1024x768`, `800x600`, and `640x480` (32-bit) modes, with hardware 3D fullscreen scaling for lower-resolution games.
   - Direct GPU memory allocation, command submission, 2D blits, and hardware YUV video overlay playback for user-mode apps.

2. **Hardware OpenGL 1.3 (`i855gl`):**
   A drop-in `opengl32.dll` that talks directly to `i855kmdod`. Vertex transform and lighting run on the CPU (just like Intel's original XP driver, since Gen 2 has no hardware T&L), while rasterization, depth buffering, and texturing run on the 855GM GPU.

3. **Included tools and demos (`i855gl`):**
   - `i855info.exe`: prints live GPU ring, memory, VSync, and overlay status.
   - `i855play.exe` and `play_youtube.bat`: video player using the 855GM hardware YUV overlay (with `ffmpeg` and `yt-dlp`) so the CPU does not have to convert or scale video frames.
   - `hzdemo3d.exe`, `hzdemo.exe`, and `glbench.exe`: refresh rate demos and basic OpenGL benchmarks.

## Repository layout

- `i855kmdod/`: Kernel display driver source, INF file, build script (`build_kmdod.py`), rollback script, and small hardware test programs.
- `i855gl/`: OpenGL 1.3 DLL source, tools/demos, and build script (`build_gl.cmd`).
- `prebuilt/driver/`: Test-signed `i855kmdod.sys` (v1.3.0.8), INF, catalog, public test certificate (`i855kmdod_test.cer`), and `rollback_basicdisplay.bat`.
- `prebuilt/opengl_and_tools/`: Prebuilt `opengl32.dll` and helper tools.

## Installing the prebuilt driver (855GM)

1. Enable test-signing in an Administrator Command Prompt, then reboot:
   ```cmd
   bcdedit /set testsigning on
   ```
2. Install the public test certificate (`prebuilt\driver\i855kmdod_test.cer`) so Windows trusts the driver:
   ```cmd
   certutil -addstore Root i855kmdod_test.cer
   certutil -addstore TrustedPublisher i855kmdod_test.cer
   ```
3. Install the driver:
   ```cmd
   pnputil -i -a i855kmdod.inf
   ```
   If anything goes wrong, run `rollback_basicdisplay.bat` as Administrator to switch back to Microsoft Basic Display.
4. To use hardware OpenGL 1.3 in a game or app, copy `prebuilt\opengl_and_tools\opengl32.dll` into the same folder as the game executable (or Java/game working directory).

## Building from source

### Display driver (`i855kmdod`)
Requires Visual Studio 2022 (x86 tools), Windows 10 SDK/WDK headers, and Python 3. You can override the default tool paths with environment variables (`WDK_INC`, `SDK_INC`, `SDK_BIN`, `MSVC_BIN`, `MSVC_INC`, and optional `SYS1507` for import checking):
```cmd
python i855kmdod\build_kmdod.py
```

### OpenGL 1.3 DLL and tools (`i855gl`)
Requires Visual Studio 2022 (`vcvars32.bat`, overrideable via `VCVARS32`):
```cmd
i855gl\build_gl.cmd
```

## Notes for porting to other Extreme Graphics chips (830M / 845G / 852GM / 865G)

- **Device ID and display pipe:** Right now the driver targets `PCI\VEN_8086&DEV_3582` (855GM) and assumes the laptop's BIOS-initialized Pipe B (LVDS internal panel). Desktop 845G and 865G boards usually output on Pipe A (VGA/CRT), so porting requires detecting whichever pipe is active instead of assuming Pipe B.
- **Custom refresh rates (85 Hz / 100 Hz):** The timing values in `I855SetRefreshRateLocked()` are tuned specifically for the Toshiba SL10-117's `LP150X08-A3` panel. Disable `RefreshOcSupported` (set it to `FALSE`) before trying this driver on other screens.
- **32-bit modes only:** The driver only exposes 32-bit resolutions (`1024x768`, `800x600`, `640x480`), which is standard for WDDM 1.3 display-only drivers.

## Tested on

- Toshiba Satellite SL10-117 (Pentium M 735 / Celeron M 370, Intel 855GM, 1 GB DDR-266, 15.0" `1024x768` LVDS panel, Windows 10 Enterprise 2015 LTSB 1507 x86)
