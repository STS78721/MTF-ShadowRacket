<div align="center">

<img src="runtime/mtf.png" width="128" height="128" alt="MTF ShadowRacket" />

# SteelTemple · MTF ShadowRacket `v0.3.0`

**100% Pure-Rust Native PC Static Recompilation of *Mario Tennis Fever* (Nintendo Switch 2)**

[![Release](https://img.shields.io/badge/release-v0.3.0-a8f03a?style=flat-square)](https://github.com/STS78721/MTF-ShadowRacket/releases)
[![Toolchain](https://img.shields.io/badge/toolchain-100%25%20Pure%20Rust-orange?style=flat-square&logo=rust)](Cargo.toml)
[![Vulkan](https://img.shields.io/badge/Vulkan-1.4%20%2F%201.3-ac162c?style=flat-square&logo=vulkan)](runtime/vk_device.c)
[![Platform](https://img.shields.io/badge/platform-Windows%20x64%20%7C%20Linux%20%2F%20Steam%20Deck-30d170?style=flat-square)](.github/workflows/release-linux.yml)
[![License: GPL-3.0-or-later](https://img.shields.io/badge/license-GPL--3.0--or--later-blue?style=flat-square)](LICENSE)
[![Content guard](https://github.com/STS78721/MTF-ShadowRacket/actions/workflows/content-guard.yml/badge.svg?branch=main)](https://github.com/STS78721/MTF-ShadowRacket/actions/workflows/content-guard.yml)

</div>

**MTF ShadowRacket** statically recompiles *Mario Tennis Fever* v1.1.1 (Nintendo Switch 2, Title ID `0400D4201C6EA000`) into a native x86-64 executable (`mtf.exe` on Windows, `mtf` on Linux / Steam Deck) backed by a **Vulkan 1.4 / 1.3** renderer, our **100% Pure-Rust** toolchain (`MTFLauncher`, `st-recomp`, and offline Ampere SM86→SPIR-V compiler `st-sm86-spirv`), and the full multi-vendor upscaling, frame generation, and low-latency stack.

> [!IMPORTANT]
> **No game files, ROMs, assets, or cryptographic keys are included, and none ever will be.** You must supply your own legal dump of *Mario Tennis Fever* v1.1.1 dumped from your own console. Everyone compiles `mtf.exe` locally from their own dump.

---

## What's New in `v0.3.0`

- **100% Pure-Rust Toolchain & Native MSVC Setup Wizard:** Zero Python, zero `.NET` / Ryujinx dependencies. Ships native `MTFLauncher.exe` (with 1-click GitHub Auto-Updater), `st-recomp` (direct `.nup` RomFS support, ARM64→C lifter, Ninja builder, single-file `TKSPACK1` shader cache), and `st-sm86-spirv` (native Rust Ampere SM86→SPIR-V compiler with SSA optimizer).
- **Restored Court Lighting & Sun Shadows (NVIDIA & AMD):** Fixed both the 16-invocation passthrough geometry shader sun shadow cascades (`ViewportMask`) and the 64-slice 3D volumetric fog LUT (`NVN_DRAW_PRIMITIVE_QUADS` + per-vertex `gl_Layer`), completely eliminating the blue/cyan 3D tint across both NVIDIA and AMD Radeon GPUs using 100% portable core Vulkan 1.0 SPIR-V.
- **True Native 4K (`3840x2160`) Rendering:** Promoted the engine's internal framebuffer cap from `2560x1440` to native `3840x2160` (`resolution = 2160`) with edge-to-edge present cropping.
- **Full Multi-Vendor Upscaling, Frame Generation & Low-Latency Parity:**
  - **Upscalers:** NVIDIA Streamline DLSS 4 / 4.5 (Transformer 2 `M/L`, Transformer `K`, CNN `F`, DLAA), AMD FSR 4.1.2 ML / INT8 Lite & FSR 3.1.6 (Windows + native Linux / Steam Deck via `libffx_vk_linux.so`), Intel XeSS 2 / 3 (`libxess.dll`), AMD FSR 1.0 (default), NVIDIA NIS, MAKO Spatial Scaler, and Bilinear.
  - **Frame Generation:** NVIDIA Streamline DLSS-G 2×/3×/4×/6× MFG, AMD Native Vulkan FSR Frame Generation 2× (`amd_fidelityfx_framegeneration_vk.dll`), Intel XeSS-FG / MFG (`libxess_fg.dll` via Vulkan→DX12 interop), and Universal GPU Compute Optical-Flow FG (2×/3×/4× on every Vulkan GPU & Steam Deck).
  - **Low Latency:** NVIDIA Reflex (`VK_NV_low_latency2` + Streamline PCL), AMD Anti-Lag 2 (`VK_AMD_anti_lag`), Intel Xe Low Latency (`libxell.dll`), and Experimental Reflex 2–style Pure-Vulkan Frame Warp (opt-in, off by default).
- **Tear-Free `FIFO` V-Sync & OLED VRR Flicker Fix:** Defaults cleanly to tear-free `vk_present = fifo`, disables NGX HDR auto-exposure pumping on SDR frames, and eliminates `58/60 Hz` Reflex beat spikes under `FIFO` on 120 Hz OLED VRR displays.
- **Vulkan 1.4 Fast-Path & Universal `x86-64-v2` Compatibility:** Enables Vulkan 1.4 core features (`maintenance5`, `maintenance6`, `pushDescriptor`, `indexTypeUint8`) with strict non-ReBAR `host_image_copy` guards, long-session RTV OOM recovery, and `0` unguarded AVX/AVX2 instructions in prebuilt `libmtfrt.a` (runs on every SSE4.2+ CPU).

---

## Feature Matrix

| Subsystem | Support |
| --- | --- |
| **Game Version** | *Mario Tennis Fever* v1.1.1 (`0400D4201C6EA000`) — `main`, `subsdk0`, `sdk` |
| **Platforms** | Windows 10/11 x64 (`Full-Setup-Wizard.exe`, `Portable-StandAlone.zip`, `Update.zip`) · Linux / Steam Deck (`AppImage`) |
| **Renderer** | Vulkan 1.4 fast-path (clean Vulkan 1.3 fallback), VMA pooling, Graphics Pipeline Libraries, `TKSPACK1` single-file shader cache |
| **Resolution** | `original` (Switch 2 baseline, default), `720p`, `900p`, `1080p`, `1440p`, **Native 4K (`2160p`)** |
| **Upscaling** | **DLSS 4.5 / 4 / DLAA**, **FSR 4.1.2 ML / 3.1.6**, **XeSS 2 / 3**, **FSR 1.0 (default)**, **NIS**, **MAKO**, Bilinear, Off |
| **Frame Generation** | **DLSS-G 2×–6× MFG**, **AMD Native Vulkan FSR FG 2×**, **Intel XeSS-FG / MFG**, **Universal Optical-Flow FG 2×–4×**, Off (default) |
| **Low Latency** | **NVIDIA Reflex**, **AMD Anti-Lag 2**, **Intel XeLL**, Experimental Pure-Vulkan Frame Warp (Off by default) |
| **Overlay & UI** | Live Dear ImGui menu (`F1` / `Back + Y`) with Tennis Court, Light, and Dark themes + synthesized Switch button glyphs (no firmware font dump needed) |
| **Languages** | 14 native languages (`en-US`, `en-GB`, `ja`, `fr`, `fr-CA`, `de`, `it`, `es`, `es-419`, `nl`, `pt-BR`, `ko`, `zh-Hans`, `zh-Hant`) with safe `auto` fallback |
| **Clean Fresh Defaults** | `1920x1080` Windowed, `vk_present = fifo`, `upscaler = fsr`, `fg_mode = off`, `reflex/antilag2/xell = off`, `framewarp = 0`, `memory = auto` |

---

## Architecture

```mermaid
flowchart LR
    subgraph build["Local PC Setup (100% Pure Rust — Zero Python / Zero .NET)"]
        dump["Your v1.1.1 Dump<br/>.nup or exefs/ + romfs/"] --> recomp["st-recomp<br/>Verify · Lift ARM64→C · Direct RomFS"]
        recomp --> clang["Bundled LLVM Clang + Ninja<br/>links prebuilt libmtfrt.a"]
        clang --> exe["Native mtf.exe / mtf"]
    end
    subgraph runtime["Runtime (Vulkan 1.4 / 1.3)"]
        exe --> hos["6-Core Horizon OS Host<br/>Async Preempt · Saves · Audio · Rumble · Synthesized Glyphs"]
        exe --> nvn["NVN 2 Front End + Multi-Vendor Present Bridge<br/>DLSS 4.5 · FSR 4.1.2 · XeSS 3 · DLSS-G · FSR FG · XeSS-FG · XeLL"]
        sass["Ampere SM86 Shaders"] --> spirv["st-sm86-spirv (ns2_xlate)<br/>Pure-Rust SM86→SPIR-V + SSA Opt"] --> vk["Vulkan 1.4 / 1.3 Renderer + F1 Menu"]
    end
```

---

## Quick Start

### Windows (Recommended — Zero Prerequisites)
1. Download **`SteelTemple-MTF-ShadowRacket-0.3.0-Full-Setup-Wizard.exe`** (or **`Portable-StandAlone.zip`**) from [Releases](https://github.com/STS78721/MTF-ShadowRacket/releases).
2. Run the Setup Wizard (or extract the portable archive) and launch **`MTFLauncher.exe`**.
3. In **Setup & Build**, point the launcher to your *Mario Tennis Fever* v1.1.1 `.nup` container or unpacked `exefs/` + `romfs/` folder and click **Build**.
4. Press **Play**, and press **`F1`** (or **`Back + Y`** on controller) anytime in-game to adjust resolution, upscalers, frame generation, low latency, and themes live.

### Linux & Steam Deck
1. Download **`SteelTemple-MTF-ShadowRacket-0.3.0-x86_64.AppImage`** from [Releases](https://github.com/STS78721/MTF-ShadowRacket/releases).
2. `chmod +x SteelTemple-MTF-ShadowRacket-0.3.0-x86_64.AppImage && ./SteelTemple-MTF-ShadowRacket-0.3.0-x86_64.AppImage`
3. Bundles Steam Runtime 3 Sniper sysroot (`glibc 2.31`), LLVM Clang, Ninja, SDL3, LGPL FFmpeg H.264, `st-recomp`, `st-sm86-spirv`, and AMD FidelityFX SDK 2.4.0 + `libffx_vk_linux.so` for native Steam Deck FSR 4.1.2 INT8 Lite / FSR 3.1.6.

---

## Contributing & Content Guard

Before opening a pull request, read [CONTRIBUTING.md](CONTRIBUTING.md). Nothing from the game (binaries, assets, shaders, font dumps, or keys) may ever enter the repository, issues, or pull requests. Always run:

```powershell
python tools\check_content.py
```

before committing; GitHub Actions enforces the same check on every push and pull request.

## Credits & License

MTF ShadowRacket is licensed under the [GNU GPL v3 or later](LICENSE). Files retaining MIT licensing remain under [LICENSE-MIT](LICENSE-MIT); third-party libraries and redistributable SDK notices are listed in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md). Independent, non-commercial research project, not affiliated with or endorsed by Nintendo.
