# KytyPS5-zm-perf (Windows x64)

[![Latest Release](https://img.shields.io/github/v/release/Z0mbieee547/KytyPS5-zm-perf?label=Windows%20Release)](https://github.com/Z0mbieee547/KytyPS5-zm-perf/releases/latest)
[![Platform](https://img.shields.io/badge/platform-Windows%20x64%20%7C%20Linux%20x86__64%20%7C%20macOS%20x86__64-0078D4.svg)](#system-requirements)
[![License](https://img.shields.io/badge/license-GPL--2.0-blue.svg)](LICENSE)

**KytyPS5-zm-perf** is a Windows x64 performance-focused fork of [KytyPS5](https://github.com/KytyPS5/KytyPS5) and [Erlou93's KytyPS5-Erlou (Yōtei) fork](https://github.com/Erlou93/KytyPS5-Erlou), originally derived from [Kyty](https://github.com/InoriRus/Kyty). It ships **ThinLTO + PGO** Windows builds tuned for smooth frame pacing, lower RAM/VRAM pressure in heavy open-world areas, and minimal shader stutter.

> [!IMPORTANT]
> KytyPS5-zm-perf is not affiliated with Sony Interactive Entertainment or PlayStation. This project does not distribute games, keys, or copyrighted system software. Use only game dumps that you have legally obtained from your own console.

## Highlights in `zm-perf`

- **64 MiB VMA device heap blocks**: Shrinks default large-heap VRAM allocations from 256 MiB to 64 MiB so evicted textures actually release VRAM back to Windows before re-entering heavy areas.
- **Strictly capped, session-only Temp SSD Cache (`KYTY_SSD_TEMP_CACHE_MB`)**:
  - **Memory-mapped `PPSA26344.bin` saves**: Stages multi-GB pipeline cache saves on SSD instead of spiking host RAM by ~2–3 GB during saves.
  - **`ShaderReuse` overflow spill**: Spills translated shaders past the RAM limit to a temporary session file and reads them back on demand.
  - **Built-in SSD wear protection**: Enforces a hard `2×` cumulative per-session write fuse, skips redundant `FlushFileBuffers` on periodic background saves, trips a per-session circuit-breaker on I/O errors, and automatically deletes its `session-<pid>` folder on exit.
- **Hybrid CPU E-core pinning (`SHADER_BG_ECORES`)**: On hybrid CPUs with 8+ E-cores (e.g., Intel Core Ultra 7 270K Plus 8P+16E), pins in-game background shader compile workers to E-cores so P-cores stay dedicated to the game and GPU thread.
- **Thread-local mapping cache (`ProtectMappedUnlocked`)**: Reduces redundant `std::map` lookups during heavy `VirtualProtect` bursts with zero behavioral change.
- **Windows Defender-clean `launcher.exe`**: Built with proper PE `VERSIONINFO` metadata and new Launcher controls for Temp SSD Cache size and folder location.

## System Requirements

| Component | Minimum | Recommended |
|---|---|---|
| **OS** | Windows 10/11 (64-bit), Linux x86_64, or macOS (x86_64 / Apple Silicon via Rosetta 2) | Windows 11 64-bit (primary target, ThinLTO + PGO) |
| **CPU** | 6-core / 12-thread x86-64 CPU (AVX2) | 8+ core modern CPU (hybrid CPUs with 8+ E-cores automatically pin background shader workers to E-cores) |
| **GPU** | Vulkan 1.3 capable GPU with **8 GB VRAM** (NVIDIA / AMD) | **12–16 GB+ VRAM** GPU (RTX 40/50 series for optional DLSS Frame Generation) |
| **RAM** | **16 GB** (keep RAM Shader Cache at `1024–2048 MiB` + Windows pagefile enabled) | **32 GB+** (keeps ~4 GB pinned GPU memory + `2048–3072 MiB` shader store without paging) |
| **Storage** | SSD with at least **10 GB** free for `_PipelineCache` and temporary session cache | Fast **NVMe SSD** (optional dedicated drive for **Temp SSD Cache Folder**) |

## How to Use the Release & Play

### 1. Download & Extract
1. Open the [**Releases**](https://github.com/Z0mbieee547/KytyPS5-zm-perf/releases/latest) page and download **`KytyPS5-zm-perf-v5-windows-x64.zip`**.
2. Extract the archive into a **new, clean folder** on an NVMe/SSD drive (avoid `C:\Program Files` so the launcher can save settings and caches without elevation).
3. Copy your existing `_SaveData` folder into the new directory. If you already have a compatible `_PipelineCache` folder from `v0.1.6`+, you can copy that over as well to keep your compiled shaders.

### 2. Optional: Enable NVIDIA DLSS Frame Generation (RTX 40 / 50 Series)
1. Double-click **`Get-NVIDIA-DLSS.cmd`** in the extracted folder to download the official NVIDIA Streamline / DLSS Frame Generation DLLs into `streamline\`.
2. Restart `launcher.exe` and enable **DLSS Frame Generation (2×)** under **Graphics**.

### 3. Add Your Game & Precompile Shaders
1. Run **`launcher.exe`**.
2. Click **Add game** and select your legally dumped PS5 game folder (containing `eboot.bin`).
3. Go to the **Shaders** tab:
   - Click **Import hints…** and select the bundled `hints\PPSA26344_02.002.000.kyhints` (for *Ghost of Yōtei* v2.002) or a `.kyhints` file matching your game version.
   - Click **Precompile** and let it finish before your first play session — this eliminates the majority of in-game shader stutter. *(Note: Precompiling automatically defaults to your system's **max CPU threads** for maximum speed; you can lower **Precompile threads** on the Shaders tab if you need more CPU headroom while compiling.)*
4. Click **Play**. Use **`F2`** in-game to toggle the performance overlay and **`Shift+F2`** for detailed VRAM/frame-time telemetry.
## Graphics & Memory Tuning Tips

Start by clicking **Apply Recommended Settings** on **Launcher → Graphics** — it detects your GPU VRAM, system RAM, and CPU thread count automatically. Then fine-tune using the guide below:

### Recommended Budgets by Hardware

| Hardware Tier | VRAM Budget (`KYTY_VRAM_BUDGET_MB`) | VRAM Headroom (`KYTY_VRAM_HEADROOM_PCT`) | RAM Shader Cache (`KYTY_PERF_SHADER_REUSE_MB`) | Temp SSD Cache (`KYTY_SSD_TEMP_CACHE_MB`) |
|---|---|---|---|---|
| **8 GB GPU / 16 GB RAM** | `6400–7168 MiB` | `12–15%` | `1024–2048 MiB` | `4096 MiB` |
| **12 GB GPU / 32 GB RAM** | `9728–10752 MiB` | `6–10%` | `2048–3072 MiB` | `4096–6144 MiB` |
| **16 GB+ GPU / 32–64 GB RAM** | `13312–14336 MiB` (or `0 = Auto`) | `6–10%` | `3072–4096 MiB` (up to `8192` on 64 GB) | `6144–8192 MiB` |

### Practical Tips for Smooth Gameplay
- **Keep RAM Shader Cache lean on 32 GB PCs**: Setting **RAM Shader Cache Limit** to **`2048–3072 MiB`** (instead of `8192+ MiB`) leaves Windows and the GPU driver plenty of headroom and prevents paging lag when revisiting heavy areas.
- **Size Temp SSD Cache for long sessions**: For large pipeline caches (~3 GiB `PPSA26344.bin`), the default `4096 MiB` cap covers 2 mmap saves per session under the `2×` cumulative write fuse. For 15+ minute sessions with multiple periodic saves, bump **Temp SSD Cache Limit** to **`6144 MiB`** or **`8192 MiB`** (or set **`0`** to disable completely).
- **Point Temp SSD Cache Folder to a fast SSD**: Under **Launcher → Advanced → Folders → Temp SSD Cache Folder**, you can choose a fast secondary NVMe drive (e.g., `D:\TempCache`). Leave it blank to use `_TempCache` next to the emulator. Session folders (`session-<pid>`) are always deleted automatically on exit.
- **Display & Present Mode**: Use **1920×1080 Fullscreen** with **Mailbox** present mode for the lowest latency and cleanest frame pacing.
- **Enable Readback**: Keep **Enable readback** turned **ON** (default) so character faces and GPU-written linear textures render properly.
- **DLSS Frame Generation (RTX 40/50)**: Works best once base native performance is stable; pair with **Mailbox** present mode.
- **Checkered or pixelated shadows after a stutter/cutscene**: Known upstream behavior when a brand-new shader compiles mid-frame. Quit to the game's main menu and reload your save to clear it.
- **VRAM creeping up after very long sessions**: Watch **Vulkan budget** in `Shift+F2`. If VRAM stays pinned near 100% and frame times rise, save, exit cleanly, and relaunch.

## Key Environment Variables (`zm-perf`)

| Variable | Default | Description |
|---|---|---|
| `KYTY_SSD_TEMP_CACHE_MB` | `4096` | Per-session temporary SSD cache cap in MiB (`0–32768`; `0` disables completely). Cumulative session fuse is `2×` this cap. |
| `KYTY_SSD_TEMP_CACHE_DIR` | `_TempCache` | Optional custom root folder for temporary `session-<pid>` folders. |
| `KYTY_PERF_SHADER_REUSE_MB` | `4096` *(Launcher sets `2048–4096`)* | In-memory translated shader reuse budget in MiB. |
| `KYTY_SHADER_BG_ECORES` | `1` | Pins in-game background shader compile workers to E-cores on hybrid CPUs with 8+ E-cores (`0` disables). |
| `KYTY_PERF_DIRECT_RANGES` | `1` | Direct GPU range tracking for lower CPU overhead (`0` disables). |
| `KYTY_SCHEDULER_POP_NO_WAIT` | `0` | Opt-in non-sleeping scheduler pop (`1` enables; kept `0` by default so deferred VRAM frees aren't delayed when VRAM is tight). |

## Credits

- Based on [Kyty](https://github.com/InoriRus/Kyty) by **InoriRus** and [KytyPS5](https://github.com/KytyPS5/KytyPS5).
- Built on [KytyPS5-Erlou](https://github.com/Erlou93/KytyPS5-Erlou) by **Erlou93**, with parts from **chenxiao07**, **Senaxx**, **yumlevi**, **CarRamRod-963**, **nmzik**, and **superkeka**.
- See [`README-YOTEI.md`](README-YOTEI.md) for detailed *Ghost of Yōtei* technical notes and known workarounds.

## License

Licensed under the **GNU General Public License v2.0** — see [`LICENSE`](LICENSE) for details.