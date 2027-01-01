# KytyPS5-zm-perf

[![Latest Release](https://img.shields.io/github/v/release/Z0mbieee547/KytyPS5-zm-perf?label=Latest%20Release)](https://github.com/Z0mbieee547/KytyPS5-zm-perf/releases/latest)
[![Platform](https://img.shields.io/badge/platform-Windows%20x64%20%7C%20Linux%20x86__64%20%7C%20macOS%20x86__64-0078D4.svg)](#system-requirements)
[![License](https://img.shields.io/badge/license-GPL--2.0-blue.svg)](LICENSE)

**KytyPS5-zm-perf** is a performance-focused fork of [KytyPS5](https://github.com/KytyPS5/KytyPS5) and [Erlou93's KytyPS5-Erlou (Yōtei) fork](https://github.com/Erlou93/KytyPS5-Erlou), originally derived from [Kyty](https://github.com/InoriRus/Kyty). It ships **ThinLTO + PGO** Windows builds tuned for smooth frame pacing, lower RAM/VRAM pressure in heavy open-world areas, fast shader precompiling, optional NVIDIA DLSS Frame Generation, AMD FSR Frame Generation (FSR 3.1/4), NVIDIA Reflex Low Latency, PC-style graphics presets, and automatic in-place updates.

> [!IMPORTANT]
> KytyPS5-zm-perf is not affiliated with Sony Interactive Entertainment or PlayStation. This project does not distribute games, keys, or copyrighted system software. Use only game dumps that you have legally obtained from your own console.

## Latest Stable Release — v9 (`stable-2026-12-21-v9`)

- **Major CPU & GPU Performance Gains (ThinLTO + PGO-v10):** Async caller-driven buffer downloads, fast buffer-write & BDA dirty-page filtering, local 4 MiB region buffer proofs (`+4–7%` FPS in heavy open-world spin/standing), shared-lock repeat render-target acquisition, and compute shader wave-pair optimizations cutting top compute shader times by up to 49%.
- **Native Vulkan AMD FSR Frame Generation (FSR 3.1 / 4):** Works on AMD, Intel, and NVIDIA GPUs with async compute workloads, real frame-delta timing, dedicated Vulkan queues, `F2` overlay stats, and zero overhead when Off (fetch official DLLs via **`Get-AMD-FSR.cmd`**).
- **NVIDIA Reflex Low Latency & 2×–4× DLSS Frame Generation:** Native `VK_NV_low_latency2` and Streamline Reflex (`Off` / `On` / `On + Boost`) alongside RTX 40/50 DLSS Frame Generation (**`Get-NVIDIA-DLSS.cmd`**), clean native **Screen + Render resolution** controls, and a Win32 guest-VA guard fix resolving the RTX 5090 / 32 GB+ GPU DLSS FG startup/frame-49 crash.
- **3-Tier Vulkan GPL Monolithic Upgrade (`KYTY_GPL=1`):** Cache-first monolithic probe, fast-link on miss to prevent stutter, and E-core background promotion to full-speed monolithic pipelines (zero overhead when GPL is Off).
- **Automatic zstd Pipeline Cache Compression:** Transparently compresses `_PipelineCache/<title>.bin` on disk (`KYTY_PIPELINE_CACHE_ZSTD=1` default) to save disk space with zero startup penalty.
- **PC-Style Graphics Launcher & Live VRAM Meter:** Redesigned Graphics tab with `Low` / `Medium` / `High` / `Ultra` / `Custom` presets, a pinned live VRAM usage bar in the header banner, **Skip Sony Intro** toggle, and Cross-CPU Startup Scheduling (`Auto` / `Intel P-Core` / `AMD X3D V-Cache` / `Off`).

## Beginner's Quick Start (First-Time Setup)

Follow these steps in order — it takes just a few minutes and avoids almost every common setup error:

### Step 1 — Download & Extract to a Short Folder Path
1. Go to the [**Latest Release**](https://github.com/Z0mbieee547/KytyPS5-zm-perf/releases/latest) page and download **`KytyPS5-zm-perf.zip`**.
2. Right-click the ZIP and extract it into a **clean, short folder path** on an SSD (for example, `C:\Games\KytyPS5\`).
   - Avoid `C:\Program Files` (Windows blocks saving settings there) and avoid deeply nested folder names (Windows has a 260-character path limit that can cause black-screen loading loops).
3. *(Upgrading from an older build?)* Copy your existing `_SaveData` folder and `_PipelineCache` into the new folder (warm shader caches from `v6`/`v6.1`/`v7` remain 100% compatible). The launcher can update itself automatically in place whenever a newer release is published.

### Step 2 — Optional: Enable Frame Generation (NVIDIA DLSS FG or AMD FSR FG)
- **NVIDIA RTX 40/50 (DLSS Frame Generation):**
  1. Double-click **`Get-NVIDIA-DLSS.cmd`** inside the extracted folder. It downloads the official NVIDIA Streamline DLLs into `streamline\`.
  2. *(Optional)* Point to a custom folder under **Launcher → Advanced → Folders → DLSS Streamline Folder**.
- **AMD / Intel / NVIDIA GPUs (AMD FSR 3.1 / 4 Frame Generation):**
  1. Double-click **`Get-AMD-FSR.cmd`** inside the extracted folder. It downloads the official AMD FidelityFX SDK DLLs into `fsr\`.
- Both options have **zero overhead when Off**, and you can switch between them anytime in **Launcher → Graphics**.

### Step 3 — Open the Launcher & Add Your Game
1. Run **`launcher.exe`**.
2. Click **Add game** and pick your legally dumped PS5 game folder (containing `eboot.bin`) or `.zar` archive.
   - Keep your game folder on a short path too (e.g., `C:\Games\PPSA26344\`).
   - For *Ghost of Yōtei*, make sure your dump is **version `02.002.000` (v2.002)**.

### Step 4 — First-Time Display & Graphics Setup (Auto-Recommended Settings)
1. Click the **Display** tab in the left sidebar to set your **Screen resolution**, **Full screen**, **Overlay**, and **Skip Sony intro**.
2. Click the **Graphics** tab in the left sidebar.
3. Select **Normal (Safe)** under **Recommended settings** and click **Apply Recommended Settings**.
   - The launcher automatically checks your **GPU VRAM**, **System RAM**, **CPU cores/threads**, and whether **DLSS** DLLs are installed, then sets safe high-performance values for your PC.
   - From there you can pick a **Graphics quality** preset (`Low`, `Medium`, `High`, `Ultra`, or `Custom`) and tune **Render resolution**, **Frame Generation** (`Off`, `NVIDIA DLSS FG`, `AMD FSR FG`), **NVIDIA Reflex Low Latency**, **Texture quality**, **Anisotropic filtering**, **Sun shadows (CSM)**, and **Ray-Traced GI (RTGI)** while watching the pinned **ESTIMATED VRAM USAGE** bar at the top.
   - Any manual changes you make afterward are saved to `Kyty.ini` and will **not** be overwritten on future launches.

### Step 5 — Import Shader Hints & Precompile (Do Not Skip!)
1. Click the **Shaders** tab in the left sidebar.
2. Click **Import hints…** and choose the bundled **`hints\PPSA26344_02.002.000.kyhints`** file (included in the release).
3. Click **Precompile** and wait until it finishes before starting the game.
   - **Note:** Precompiling automatically uses your CPU's **max threads** for maximum speed. Do not crank it higher than your CPU's thread count (e.g., 64 on a 24-thread CPU slows it down). If you want your PC to stay more responsive while compiling, lower **Precompile threads** slightly.

### Step 6 — Play!
- Click **Play**!
- Press **`F2`** in-game to show/hide the FPS overlay, or **`Shift+F2`** for detailed VRAM and frame-time telemetry.

> [!IMPORTANT]
> **Touchpad & Hammer / Forging Controls (*Ghost of Yōtei*):**
> - **Touchpad (Swiping, Painting, Shamisen, Guiding Wind):** Press **`F6`** on your keyboard to enter **Touchpad Mode**, then **hold Left-Click and draw/swipe on screen with your mouse**. Press **`F6`** again to exit Touchpad Mode. *(DualSense touchpads work natively.)*
> - **Blacksmithing / Hammer (Lift & Strike):**
>   - **DualSense / DualShock 4:** Lift and swing the controller normally (native gyro).
>   - **Xbox / non-gyro controllers:** Press **`Back` / `View`** to toggle Emulated Gyro mode, push **Right Stick Up** to lift and **Right Stick Down** to hammer, then press **`Back` / `View`** again to exit.
>   - **Keyboard:** Use **`T`** (lift) and **`G`** (hammer/strike) while Emulated Gyro is enabled (bind `GyroToggle` in input settings), or switch forging to button controls in the game's Accessibility menu (**`C`** = `R2`).

## System Requirements

| Component | Minimum | Recommended |
|---|---|---|
| **OS** | Windows 10/11 (64-bit), Linux x86_64, or macOS (x86_64 / Apple Silicon via Rosetta 2) | Windows 11 64-bit (primary target, ThinLTO + PGO) |
| **CPU** | 6-core / 12-thread x86-64 CPU (AVX2) | 8+ core modern CPU (auto-tuned for Intel hybrid P/E-cores and AMD X3D V-Cache) |
| **GPU** | Vulkan 1.3 capable GPU with **8 GB VRAM** (NVIDIA / AMD) | **12–16 GB+ VRAM** GPU (RTX 40/50 for DLSS Frame Generation; AMD/Intel/NVIDIA for FSR Frame Generation) |
| **RAM** | **16 GB** (keep RAM Shader Cache at `1024–2048 MiB` + Windows pagefile enabled) | **32 GB+** (keeps ~4 GB pinned GPU memory + `2048–3072 MiB` shader store without paging) |
| **Storage** | SSD with at least **10 GB** free for `_PipelineCache` and temporary session cache | Fast **NVMe SSD** (optional dedicated drive for **Temp SSD Cache Folder**) |

## Tuning Your Graphics Settings (Plain-English Guide)

Start by clicking **Apply Recommended Settings** in **Launcher → Graphics** — it auto-detects your GPU VRAM, RAM, and CPU and picks safe defaults. After that, use the **Display**, **Graphics**, and **Advanced** tabs to dial in your FPS vs. visuals:

### 1. Display Tab (`Launcher → Display`)
- **Screen resolution & Full screen:** Set **Screen resolution** to your monitor's native resolution (`1080p` / `1440p` / `4K`) and keep **Full screen** enabled for the cleanest frame pacing and lowest input lag. Windowed mode automatically fits inside your usable desktop area on scaled displays.
- **Overlay:** Choose the on-screen telemetry level (or toggle in-game with **`F2`** / **`Shift+F2`**).
- **Skip Sony intro:** Turn **On** to skip the intro logos and jump straight to the title screen.

### 2. Graphics Tab (`Launcher → Graphics`) — Presets & Live VRAM Bar
The pinned **ESTIMATED VRAM USAGE** bar at the top of the **Graphics** tab updates live as you change settings. Keep the estimate **at least 1–1.5 GB below your GPU's VRAM** so Windows and Frame Generation have breathing room:

| Graphics quality preset | Render resolution | Texture quality | Ray-Traced GI (RTGI) | Sun shadows (CSM) | Anisotropic filtering | Best For |
|---|---|---|---|---|---|---|
| **Low** | `900p` | Low | Off | On | `4×` | **8 GB GPUs** or maximum raw FPS |
| **Medium** | `1080p` | Medium | Off | On | `8×` | **8–12 GB GPUs** (best balance with Frame Gen on) |
| **High** | `1440p` | High | On | On | `16×` | **12–16 GB GPUs** |
| **Ultra** | `Dynamic` (PS5 native) | Ultra | On | On | `16×` | **16–32 GB GPUs** |
| **Custom** | Your choice | Your choice | Your choice | Your choice | Your choice | Any mix (e.g., High textures + `1080p` + RTGI Off) |

### 3. Key Graphics Settings for Higher FPS & Smoothness
- **Frame Generation (Biggest Smoothness Boost):**
  - **NVIDIA RTX 40 / 50 series:** Run **`Get-NVIDIA-DLSS.cmd`**, select **NVIDIA DLSS** under **Frame Generation** (`2×`, or `3×`/`4×` on RTX 50), and set **NVIDIA Reflex Low Latency** to **`On`** (or **`On + Boost`**).
  - **AMD / Intel / RTX 20–30 GPUs:** Run **`Get-AMD-FSR.cmd`** and select **AMD FSR** under **Frame Generation** (FSR 3.1 / 4). RTX 20/30 users can also pair AMD FSR FG with **NVIDIA Reflex Low Latency** (`On` / `On + Boost`).
  - *VRAM tip:* Frame Generation uses roughly `450 MiB` at 1080p, `700 MiB` at 1440p, and `1200 MiB` at 4K — lower **Texture quality** or **Render resolution** one step if the VRAM bar gets tight.
- **Ray-Traced GI (RTGI):** Setting **RTGI** to **`Off`** saves ~1.1 GB of VRAM and gives a big GPU FPS boost on 8–12 GB cards.
- **Render resolution:** Independent from **Screen resolution** — drop **Render resolution** (`900p` / `1080p` / `1440p`) if you are GPU-bound while keeping your crisp native **Screen resolution**.
- **Sun shadows (CSM):** Keep **On** for accurate outdoor lighting; turning it **Off** saves ~350 MiB VRAM on tight 8 GB GPUs.

### 4. Advanced Tab (`Launcher → Advanced`) — Memory, Cache & CPU Scheduling
If **Apply Recommended Settings** already runs smoothly, you don't need to touch these. If you want to fine-tune for your PC:

| Hardware Tier | VRAM Threshold Limit | Headroom | RAM Shader Cache Limit | Temp SSD Cache Limit |
|---|---|---|---|---|
| **8 GB GPU / 16 GB RAM** | `6400–7168 MiB` | `12–15%` | `1024–2048 MiB` | `4096 MiB` |
| **12 GB GPU / 32 GB RAM** | `9728–10752 MiB` | `6–10%` | `2048–3072 MiB` | `4096–6144 MiB` |
| **16 GB+ GPU / 32–64 GB RAM** | `13312–14336 MiB` (or `0 = Auto`) | `6–10%` | `3072–4096 MiB` (up to `8192` on 64 GB) | `6144–8192 MiB` |

- **VRAM Threshold Limit & Headroom:** Tells the emulator when to start freeing old textures before your GPU fills up and stutters. Leaving `6–12%` headroom prevents sudden Windows VRAM paging cliffs.
- **RAM Shader Cache Limit:** How much system RAM holds translated shaders during play. On 32 GB PCs, keeping this at **`2048–3072 MiB`** (instead of `8192+ MiB`) prevents Windows paging lag when revisiting heavy areas.
- **Temp SSD Cache Limit & Folder:** A strictly capped, **session-only** temporary SSD area (auto-deleted when you close the game) that avoids ~2–3 GB RAM spikes when saving your shader cache. For 15+ minute sessions with ~3 GiB caches, **`6144–8192 MiB`** works best (set **`0`** to turn off). You can point **Temp SSD Cache Folder** to any fast secondary NVMe SSD (e.g., `D:\TempCache`).
- **CPU Thread Scheduling:** Leave on **`Auto`** (auto-tunes for Intel hybrid P/E-cores and AMD X3D V-Cache), or pick **`Intel P-Core`**, **`AMD X3D V-Cache`**, or **`Off`** explicitly.
- **0 Debug Mode:** Leave **On** for maximum performance (disables debug overhead during play).
- **Updates:** **Check for updates on startup** is enabled by default under **Advanced → Updates** (you can also click **Check for updates** manually).

## Quick Troubleshooting

- **Stuck on a black screen at startup?**
  1. Check that your game dump is **v2.002** (`02.002.000`).
  2. Move the game folder to a short path like `C:\Games\PPSA26344\`.
  3. Temporarily disable any `_Patches\*.json` patches and retry.
- **Checkered or pixelated shadows after a brief stutter or cutscene?** Known upstream behavior when a new shader compiles mid-frame — quit to the game's main menu and reload your save.
- **Slowdown after a very long session?** Press `Shift+F2` and check **Vulkan budget**; if VRAM is pinned near 100%, save, exit cleanly, and relaunch.
- **Reporting a bug?** Use **Launcher → Advanced → Export bug report** and attach the generated ZIP to a [GitHub Issue](https://github.com/Z0mbieee547/KytyPS5-zm-perf/issues/new).

## Key Environment Variables (`zm-perf`)

| Variable | Default | Description |
|---|---|---|
| `KYTY_CPU_SCHEDULING` | `auto` | Startup CPU thread affinity mode (`auto`, `intel_pcore`, `amd_x3d`, `off`). |
| `KYTY_DLSS_FG` | `0` | Opt-in NVIDIA Streamline DLSS Frame Generation (`1` enables on RTX 40/50). |
| `KYTY_STREAMLINE_DIR` | `streamline` | Optional custom folder for NVIDIA Streamline / DLSS DLLs. |
| `KYTY_FSR_FG` | `0` | Opt-in native Vulkan AMD FSR 3.1/4 Frame Generation (`1` enables; zero overhead when `0`). |
| `KYTY_FSR_DIR` | `fsr` | Optional custom folder for AMD FidelityFX SDK DLLs. |
| `KYTY_NVIDIA_REFLEX` | `off` | NVIDIA Reflex Low Latency mode (`off`, `on`, `boost`) via `VK_NV_low_latency2` / Streamline. |
| `KYTY_GPL` | `0` | Opt-in 3-tier Vulkan Graphics Pipeline Library (cache-first monolithic probe + E-core monolithic upgrade). |
| `KYTY_PIPELINE_CACHE_ZSTD` | `1` | Automatic transparent zstd compression for `_PipelineCache/<title>.bin` (`0` disables). |
| `KYTY_RT_SKIP_AABBS` | `0` | Opt-in Ray Tracing triangle-only fast path (`RayFlagSkipAABBsKHR`, `1` enables). |
| `KYTY_SSD_TEMP_CACHE_MB` | `4096` | Per-session temporary SSD cache cap in MiB (`0–32768`; `0` disables). Cumulative session fuse is `2×` this cap. |
| `KYTY_SSD_TEMP_CACHE_DIR` | `_TempCache` | Optional custom root folder for temporary `session-<pid>` folders. |
| `KYTY_PERF_SHADER_REUSE_MB` | `2048–4096` | In-memory translated shader reuse budget in MiB. |
| `KYTY_SHADER_BG_ECORES` | Auto (`1` on 8+ E-core hybrid CPUs, `0` otherwise) | Pins in-game background shader compile workers to E-cores. |
| `KYTY_PERF_DIRECT_RANGES` | `1` | Direct GPU range tracking for lower CPU overhead (`0` disables). |
| `KYTY_STALL_WATCHDOG_S` | `15` | Contended-lock stall watchdog timeout in seconds (`0` disables). |
| `KYTY_SCHEDULER_POP_NO_WAIT` | `0` | Opt-in non-sleeping scheduler pop (`1` enables). |

## Building from Source

Clone the repository **with all submodules**:

```bash
git clone --recursive https://github.com/Z0mbieee547/KytyPS5-zm-perf.git
cd KytyPS5-zm-perf
```

> [!TIP]
> Building the `launcher` target automatically builds both the launcher and `kyty_emulator`. Install outputs are placed into `_Build/<platform>/install/`.

### Windows (x64)

**Prerequisites**
- **Visual Studio 2022 / Build Tools** with the **Desktop development with C++** workload and **C++ Clang Compiler for Windows (`clang-cl`)**.
- **CMake** (3.24+), **Ninja**, and **Git**.
- **Qt 6** (`6.10.3` recommended, `win64_msvc2022_64`). Set `Qt6_DIR` to your Qt CMake directory (e.g., `C:\Qt\6.10.3\msvc2022_64\lib\cmake\Qt6`).
- **glslang** (`glslangValidator` on `PATH`) — install via [Vulkan SDK](https://vulkan.lunarg.com/) or `vcpkg`:
  ```bat
  vcpkg install glslang[tools,opt]:x64-windows
  ```

**Configure, Build & Install** (from an **x64 Native Tools Command Prompt for VS**, or after running `vcvars64.bat`):

```bat
cmake -S . -B _Build/windows ^
  -G Ninja ^
  -DCMAKE_BUILD_TYPE=Release ^
  -DCMAKE_INTERPROCEDURAL_OPTIMIZATION=ON ^
  -DCMAKE_C_COMPILER=clang-cl ^
  -DCMAKE_CXX_COMPILER=clang-cl ^
  -DCMAKE_PREFIX_PATH="%Qt6_DIR%"

cmake --build _Build/windows --target launcher --parallel
cmake --install _Build/windows --prefix _Build/windows/install
```

Run `_Build\windows\install\launcher.exe` (and optionally run `Get-NVIDIA-DLSS.cmd` for RTX 40/50 DLSS Frame Generation).

### macOS (x86_64 / Apple Silicon via Rosetta 2)

**Prerequisites**
- **Xcode** (with Command Line Tools selected via `xcode-select`).
- **Homebrew** dependencies:
  ```bash
  brew install cmake ninja glslang
  ```
- **Qt 6** (`6.10.3` recommended, `clang_64`). Export `QT_ROOT_DIR` to your Qt prefix (e.g., `~/Qt/6.10.3/macos`).
- **MoltenVK** (required at runtime for Vulkan on macOS; download `MoltenVK-macos.tar` from [KhronosGroup/MoltenVK](https://github.com/KhronosGroup/MoltenVK/releases) or install via `brew install molten-vk`).

**Configure, Build & Install** (targets `x86_64` — runs natively on Intel Macs and via Rosetta 2 on Apple Silicon):

```bash
cmake -S . -B _Build/macos \
  -G Ninja \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_INTERPROCEDURAL_OPTIMIZATION=ON \
  -DCMAKE_OSX_ARCHITECTURES=x86_64 \
  -DCMAKE_C_COMPILER=clang \
  -DCMAKE_CXX_COMPILER=clang++ \
  -DCMAKE_PREFIX_PATH="$QT_ROOT_DIR"

cmake --build _Build/macos --target launcher --parallel
cmake --install _Build/macos --prefix _Build/macos/install
```

**Bundle MoltenVK** into `_Build/macos/install/KytyPS5.app`:

```bash
mkdir -p _Build/macos/install/KytyPS5.app/Contents/Frameworks
cp /path/to/libMoltenVK.dylib _Build/macos/install/libMoltenVK.dylib
cp /path/to/libMoltenVK.dylib _Build/macos/install/KytyPS5.app/Contents/Frameworks/libMoltenVK.dylib
codesign --force --sign - --timestamp=none _Build/macos/install/libMoltenVK.dylib
codesign --force --sign - --timestamp=none _Build/macos/install/KytyPS5.app
```

Open `_Build/macos/install/KytyPS5.app`.

### Linux (x86_64)

**Prerequisites (Ubuntu 24.04 / Debian)**

```bash
sudo apt-get update
sudo apt-get install --no-install-recommends -y \
  clang lld cmake ninja-build pkg-config glslang-tools \
  libasound2-dev libdbus-1-dev libgl1-mesa-dev libjxr-dev libpulse-dev \
  libudev-dev libwayland-dev libx11-dev libxcursor-dev \
  libxext-dev libxfixes-dev libxi-dev libxkbcommon-dev \
  libxrandr-dev libxss-dev libxtst-dev wayland-protocols
```

- On Arch / CachyOS, also install `jxrlib` (`sudo pacman -S jxrlib`) for `libjpegxr.so` / `libjxrglue.so`.

- **Qt 6** (`6.10.3` recommended, `linux_gcc_64`). Set `Qt6_DIR` to your Qt CMake directory (e.g., `~/Qt/6.10.3/gcc_64/lib/cmake/Qt6`).

**Configure, Build & Install**:

```bash
cmake -S . -B _Build/linux \
  -G Ninja \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_INTERPROCEDURAL_OPTIMIZATION=ON \
  -DCMAKE_C_COMPILER=clang \
  -DCMAKE_CXX_COMPILER=clang++ \
  -DCMAKE_PREFIX_PATH="$Qt6_DIR"

cmake --build _Build/linux --target launcher --parallel
cmake --install _Build/linux --prefix _Build/linux/install
```

Launch with `./_Build/linux/install/kyty_launcher`.

## Credits

- Based on [Kyty](https://github.com/InoriRus/Kyty) by **InoriRus** and [KytyPS5](https://github.com/KytyPS5/KytyPS5).
- Built on [KytyPS5-Erlou](https://github.com/Erlou93/KytyPS5-Erlou) by **Erlou93**, with parts from **chenxiao07**, **Senaxx**, **yumlevi**, **CarRamRod-963**, **nmzik**, and **superkeka**.
- See [`README-YOTEI.md`](README-YOTEI.md) for detailed *Ghost of Yōtei* technical notes and known workarounds.

## License

Licensed under the **GNU General Public License v2.0** — see [`LICENSE`](LICENSE) for details.