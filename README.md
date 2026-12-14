<div align="center">

<img src="runtime/mtf.png" width="128" height="128" alt="MTF ShadowRacket" />

# SteelTemple · MTF ShadowRacket `v0.3.2`

**100% Pure-Rust Native PC Static Recompilation of *Mario Tennis Fever* (Nintendo Switch 2)**

[![Release](https://img.shields.io/badge/release-v0.3.2-a8f03a?style=flat-square)](https://github.com/STS78721/MTF-ShadowRacket/releases/tag/v0.3.2)
[![Toolchain](https://img.shields.io/badge/toolchain-100%25%20Pure%20Rust-orange?style=flat-square&logo=rust)](https://github.com/STS78721/MTF-ShadowRacket/releases)
[![Vulkan](https://img.shields.io/badge/Vulkan-1.4%20%2F%201.3-ac162c?style=flat-square&logo=vulkan)](https://github.com/STS78721/MTF-ShadowRacket/releases)
[![Platform](https://img.shields.io/badge/platform-Windows%20x64%20%7C%20Linux%20%2F%20Steam%20Deck-30d170?style=flat-square)](https://github.com/STS78721/MTF-ShadowRacket/releases)
[![License: GPL-3.0-or-later](https://img.shields.io/badge/license-GPL--3.0--or--later-blue?style=flat-square)](LICENSE)

</div>

**MTF ShadowRacket** statically recompiles *Mario Tennis Fever* v1.1.1 (Nintendo Switch 2, Title ID `0400D4201C6EA000`) into a native x86-64 executable (`mtf.exe` on Windows, `mtf` on Linux / Steam Deck) backed by a **Vulkan 1.4 / 1.3** renderer, our **100% Pure-Rust** toolchain (`MTFLauncher`, `st-recomp`, and offline shader compiler), and a complete multi-vendor upscaling, frame generation, and low-latency stack.

> [!IMPORTANT]
> **No game files, ROMs, assets, or cryptographic keys are included, and none ever will be.** You must supply your own legal dump of *Mario Tennis Fever* v1.1.1 from your own console. Everyone compiles `mtf.exe` locally from their own dump.

---

## What's New in `v0.3.2`

- **All-Court Shadow Glitch, Flicker & Tile Dropout Fixes (NVIDIA, AMD & Intel):**
  - Added exact clip-space viewport remapping (`spirv_vp_remap`) whenever *Mario Tennis Fever*'s Cascade-0 sun shadow viewport exceeds GPU `maxViewportDimensions` / `viewportBoundsRange`, eliminating court-wide shadow snapping and intro flickering on all courts.
  - Eliminated dark 6×4 deferred-lighting tile dropouts on cold court loads/intros (`fs_tile_wait` + default `pipe_skip = any`) and fixed shadow/non-shadow sampler compare compliance (`0` Vulkan validation errors).
- **Smooth 1440p VP9 Cutscene Playback (fixes [#5](https://github.com/STS78721/MTF-ShadowRacket/issues/5)):**
  - Eliminated audio/video stuttering during the `2560×1440` opening cutscene via SSE2-vectorized NV12 conversion (`x86-64-v2` safe), `O(1)` frame slot swaps (removing `330+ MB/s` of redundant per-frame copies), lock-free decode overlap off the NV12 reader mutex, and capped `libvpx` tile threads so audio/render threads are never starved.
- **Note on Frame Generation & Upscaling ([#4](https://github.com/STS78721/MTF-ShadowRacket/issues/4)):** Current temporal upscaling and frame generation use present-stage optical flow, which can still show ghosting/smearing on fast rallies and floating world-space prompts. We are actively building **native game-engine motion vectors** for DLSS, DLSS-G, FSR 4 / FSR-FG, and XeSS / XeSS-FG in an upcoming update.
- **Includes all `v0.3.1` & `v0.3.0` features:** Restored PBR metallic/reflection-probe cubemap lighting ([#3](https://github.com/STS78721/MTF-ShadowRacket/issues/3)), Native 4K (`3840×2160`), 100% Pure-Rust pipeline (`MTFLauncher`, `st-recomp`, offline `ns2_xlate`), NVIDIA DLSS 4.5 + DLSS-G 2×–6× + Reflex, AMD FSR 4.1.2/3.1.6 + Native Vulkan FSR-FG + Anti-Lag 2, Intel XeSS 2/3 + XeSS-FG + XeLL, Universal Optical-Flow FG, opt-in Experimental Frame Warp (off by default), tear-free `FIFO` default, Vulkan 1.4 fast-path, universal `x86-64-v2` runtime, Windows MSVC Setup Wizard & Linux/Steam Deck AppImage.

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
1. Download **`SteelTemple-MTF-ShadowRacket-0.3.2-Full-Setup-Wizard.exe`** (or **`Portable-StandAlone.zip`**) from [Releases](https://github.com/STS78721/MTF-ShadowRacket/releases/tag/v0.3.2).
2. Run the Setup Wizard (or extract the portable archive) and open **`MTFLauncher.exe`**.
3. In **Setup & Build**, select your *Mario Tennis Fever* v1.1.1 `.nup` or unpacked `exefs/` + `romfs/` dump folder and click **Build**.
4. Click **Play**, and press **`F1`** (or **`Back + Y`** on controller) anytime in-game to change resolution, upscaling, frame generation, low latency, and menu themes live.

### Linux & Steam Deck
1. Download **`SteelTemple-MTF-ShadowRacket-0.3.2-x86_64.AppImage`** from [Releases](https://github.com/STS78721/MTF-ShadowRacket/releases/tag/v0.3.2).
2. Make it executable and launch:
   ```bash
   chmod +x SteelTemple-MTF-ShadowRacket-0.3.2-x86_64.AppImage
   ./SteelTemple-MTF-ShadowRacket-0.3.2-x86_64.AppImage
   ```
3. Self-contained Steam Runtime 3 AppImage with native Steam Deck FSR 4.1.2 INT8 Lite / FSR 3.1.6 support.

---

## 🙏 Credits & licence

Part of the SteelTemple recomp family alongside **[SkywardTears](https://github.com/STS78721/SkywardTears)**, **[WildWinds](https://github.com/STS78721/WildWinds)**, **[MKW-THWOMP](https://github.com/STS78721/MKW-THWOMP)**, **[YATMB](https://github.com/STS78721/YATMB)**, **[SlowSeparation](https://github.com/STS78721/SlowSeparation)**, **[OOT-MASTERSWORD](https://github.com/STS78721/OOT-MASTERSWORD)**, **[dkb-BANANAS](https://github.com/STS78721/dkb-BANANAS)**, **[ORBIT](https://github.com/STS78721/ORBIT)**, **[SUNHOUND](https://github.com/STS78721/SUNHOUND)**, **[SMBWONDERBLOOM](https://github.com/STS78721/SMBWONDERBLOOM)**, **[BYEGUIDE](https://github.com/STS78721/BYEGUIDE)**, **[SteelTempleSanctum](https://github.com/STS78721/SteelTempleSanctum)**, and **[totk-pc-recomp-SteelTempleBuild](https://github.com/STS78721/totk-pc-recomp-SteelTempleBuild)**. Built on **SteelTemple-RS** (`st-recomp`, `st-sm86-spirv`, `st-launcher`), **Universal NS2 to PC**, **Eglantine** (Ampere SM86 shader lowering), **Ryujinx**, **SDL3**, **Dear ImGui**, **Vulkan Memory Allocator (VMA)**, **NVIDIA Streamline SDK** (DLSS 4.5 / DLSS-G / Reflex), **AMD FidelityFX SDK 2.4.0** (FSR 4.1.2 / FSR 3.1.6 / Native Vulkan FSR FG / `ffx-vk-linux`), **Intel XeSS SDK 3.0.2** (XeSS / XeSS-FG / XeLL), **MAKO Spatial Scaler**, **FFmpeg (LGPL)**, **libopus**, **libvpx**, **dav1d**, and **zstd**.

Licensed under the **GNU GPL v3 or later** (see [LICENSE](LICENSE)); permissive and third-party notices are preserved in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md). Independent, non-commercial project, not affiliated with or endorsed by Nintendo.
