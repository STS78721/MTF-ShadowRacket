<div align="center">

<img src="runtime/mtf.png" width="128" height="128" alt="MTF ShadowRacket" />

# SteelTemple · MTF ShadowRacket `v0.3.0`

**100% Pure-Rust Native PC Static Recompilation of *Mario Tennis Fever* (Nintendo Switch 2)**

[![Release](https://img.shields.io/badge/release-v0.3.0-a8f03a?style=flat-square)](https://github.com/STS78721/MTF-ShadowRacket/releases)
[![Toolchain](https://img.shields.io/badge/toolchain-100%25%20Pure%20Rust-orange?style=flat-square&logo=rust)](https://github.com/STS78721/MTF-ShadowRacket/releases)
[![Vulkan](https://img.shields.io/badge/Vulkan-1.4%20%2F%201.3-ac162c?style=flat-square&logo=vulkan)](https://github.com/STS78721/MTF-ShadowRacket/releases)
[![Platform](https://img.shields.io/badge/platform-Windows%20x64%20%7C%20Linux%20%2F%20Steam%20Deck-30d170?style=flat-square)](https://github.com/STS78721/MTF-ShadowRacket/releases)
[![License: GPL-3.0-or-later](https://img.shields.io/badge/license-GPL--3.0--or--later-blue?style=flat-square)](LICENSE)

</div>

**MTF ShadowRacket** statically recompiles *Mario Tennis Fever* v1.1.1 (Nintendo Switch 2, Title ID `0400D4201C6EA000`) into a native x86-64 executable (`mtf.exe` on Windows, `mtf` on Linux / Steam Deck) backed by a **Vulkan 1.4 / 1.3** renderer, our **100% Pure-Rust** toolchain (`MTFLauncher`, `st-recomp`, and offline shader compiler), and a complete multi-vendor upscaling, frame generation, and low-latency stack.

> [!IMPORTANT]
> **No game files, ROMs, assets, or cryptographic keys are included, and none ever will be.** You must supply your own legal dump of *Mario Tennis Fever* v1.1.1 from your own console. Everyone compiles `mtf.exe` locally from their own dump.

---

## What's New in `v0.3.0`

- **100% Pure-Rust Toolchain & Native Setup Wizard:** Zero Python and zero `.NET` required. Ships native `MTFLauncher.exe` (with 1-click Auto-Updater), fast local game compilation, direct `.nup` support, and a native Championship Turf Setup Wizard.
- **Restored Court Lighting & Sun Shadows (NVIDIA & AMD Radeon):** Fixed missing sun shadows and eliminated the blue/cyan 3D tint across both NVIDIA and AMD Radeon GPUs.
- **True Native 4K (`3840×2160`) Rendering:** Unlocked full native 4K internal rendering (`2160p`) alongside `Original`, `720p`, `900p`, `1080p`, and `1440p`.
- **Full Multi-Vendor Upscaling, Frame Generation & Low Latency:**
  - **Upscalers:** NVIDIA DLSS 4 / 4.5 (Transformer 2 `M/L`, Transformer `K`, CNN `F`, DLAA), AMD FSR 4.1.2 ML & FSR 3.1.6 (Windows + native Linux / Steam Deck), Intel XeSS 2 / 3, AMD FSR 1.0 (default), NVIDIA NIS, MAKO Spatial Scaler, and Bilinear.
  - **Frame Generation:** NVIDIA DLSS-G 2×/3×/4×/6× MFG, AMD Native Vulkan FSR Frame Generation 2×, Intel XeSS-FG / MFG, and Universal GPU Optical-Flow FG (2×/3×/4× across all Vulkan GPUs & Steam Deck).
  - **Low Latency:** NVIDIA Reflex, AMD Anti-Lag 2, Intel Xe Low Latency (XeLL), and Experimental Frame Warp (opt-in, off by default).
- **Tear-Free V-Sync Default & Broad Hardware Support:** Defaults cleanly to tear-free `FIFO` V-Sync, automatic Vulkan 1.4 fast-path (clean Vulkan 1.3 fallback), and universal SSE4.2 (`x86-64-v2`) CPU compatibility.

---

## Feature Matrix

| Subsystem | Support |
| --- | --- |
| **Game Version** | *Mario Tennis Fever* v1.1.1 (`0400D4201C6EA000`) |
| **Platforms** | Windows 10/11 x64 (`Full-Setup-Wizard.exe`, `Portable-StandAlone.zip`, `Update.zip`) · Linux / Steam Deck (`AppImage`) |
| **Renderer** | Vulkan 1.4 fast-path (automatic Vulkan 1.3 fallback), Graphics Pipeline Libraries, single-file shader cache |
| **Resolution** | `Original` (default), `720p`, `900p`, `1080p`, `1440p`, **Native 4K (`2160p`)** |
| **Upscaling** | **DLSS 4.5 / 4 / DLAA**, **FSR 4.1.2 ML / 3.1.6**, **XeSS 2 / 3**, **FSR 1.0 (default)**, **NIS**, **MAKO**, Bilinear, Off |
| **Frame Generation** | **DLSS-G 2×–6× MFG**, **AMD Native Vulkan FSR FG 2×**, **Intel XeSS-FG / MFG**, **Universal Optical-Flow FG 2×–4×**, Off (default) |
| **Low Latency** | **NVIDIA Reflex**, **AMD Anti-Lag 2**, **Intel XeLL**, Experimental Frame Warp (Off by default) |
| **In-Game Menu** | Live overlay (`F1` / `Back + Y`) with Tennis Court, Light, and Dark themes + built-in Switch button prompts |
| **Languages** | 14 languages (`en-US`, `en-GB`, `ja`, `fr`, `fr-CA`, `de`, `it`, `es`, `es-419`, `nl`, `pt-BR`, `ko`, `zh-Hans`, `zh-Hant`) with automatic OS detection |
| **Clean Defaults** | `1920×1080` Windowed, `FIFO` V-Sync, `FSR 1.0`, Frame Gen `Off`, Low Latency `Off`, Frame Warp `Off` |

---

## Quick Start

### Windows (Zero Prerequisites)
1. Download **`SteelTemple-MTF-ShadowRacket-0.3.0-Full-Setup-Wizard.exe`** (or **`Portable-StandAlone.zip`**) from [Releases](https://github.com/STS78721/MTF-ShadowRacket/releases).
2. Run the Setup Wizard (or extract the portable archive) and open **`MTFLauncher.exe`**.
3. In **Setup & Build**, select your *Mario Tennis Fever* v1.1.1 `.nup` or unpacked `exefs/` + `romfs/` dump folder and click **Build**.
4. Click **Play**, and press **`F1`** (or **`Back + Y`** on controller) anytime in-game to change resolution, upscaling, frame generation, low latency, and menu themes live.

### Linux & Steam Deck
1. Download **`SteelTemple-MTF-ShadowRacket-0.3.0-x86_64.AppImage`** from [Releases](https://github.com/STS78721/MTF-ShadowRacket/releases).
2. Make it executable and launch:
   ```bash
   chmod +x SteelTemple-MTF-ShadowRacket-0.3.0-x86_64.AppImage
   ./SteelTemple-MTF-ShadowRacket-0.3.0-x86_64.AppImage
   ```
3. Self-contained Steam Runtime 3 AppImage with native Steam Deck FSR 4.1.2 INT8 Lite / FSR 3.1.6 support.

---

## 🙏 Credits & License

Built with **SteelTemple-RS** (`st-recomp`, `st-sm86-spirv`, `st-launcher`), **SDL3**, **Dear ImGui**, **Vulkan Memory Allocator (VMA)**, **NVIDIA Streamline SDK** (DLSS 4.5 / DLSS-G / Reflex), **AMD FidelityFX SDK 2.4.0** (FSR 4.1.2 / FSR 3.1.6 / Native Vulkan FSR FG / `ffx-vk-linux`), **Intel XeSS SDK 3.0.2** (XeSS / XeSS-FG / XeLL), **libopus**, **libvpx**, **dav1d**, **zstd**, **FFmpeg (LGPL)**, and **MAKO Spatial Scaler**.

Licensed under the **GNU GPL v3 or later** (see [LICENSE](LICENSE)); permissive and third-party notices are preserved in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md). Independent, non-commercial project, not affiliated with or endorsed by Nintendo.
