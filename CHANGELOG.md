# Changelog

All notable changes to **SteelTemple MTF-ShadowRacket** (*Mario Tennis Fever* PC Static Recompilation) are documented in this file.

---

## [0.4.2] - 2026-12-20

### Supersampled Tier 1 AMD FSR-FG (#4), Zero-Drop 1440p VP9 Cutscenes & 2D Video FG Pause (#5), Character Select Freeze Fix (#7) & `TOTKRFS3` Loose RomFS

- **Fixed Supersampled Tier 1 AMD FSR Frame Generation & `HUDLessColor` Rejection (fixes [#4](https://github.com/STS78721/MTF-ShadowRacket/issues/4)):**
  - Removed the `emv.w <= w && emv.h <= h` block in `runtime/vk_fsr_fg.cpp` and added reusable `emv_ds_depth` (`R32_SFLOAT`, `NEAREST`) and `emv_ds_mv` (`R16G16_SFLOAT`, `LINEAR`) downscale targets scaled to the swapchain rect with matching `motionVectorScale = {gw / emv.w, gh / emv.h}`.
  - Verified at `1920×1080` swapchain + `2160p` / `DLSS Quality` (`2560×1440` internal) + `AMD FSR-FG 2x`: Tier 1 stays active (`ds=1, hudless=1, errors=0`) instead of falling back to blurry post-HUD optical flow.
- **Fixed 1440p VP9 Packet Drops & Paused Frame Generation During Fullscreen 2D Video (fixes [#5](https://github.com/STS78721/MTF-ShadowRacket/issues/5)):**
  - Expanded the VP9 decoder input queue (`QUEUED = 64`, high watermark `4`) with mutex-serialized `SubmissionReadyEvent` signal/clear (`ready_mu`) in `runtime/ov_codec.c`, eliminating `R_NOT_READY` packet drops and cascading `Decode failed. Frame data is corrupted.` errors during the `2560×1440` opening cutscene.
  - Added `codec_video_active()` (`>= 1280×720`, 1 s hold, cleared on decoder teardown) and wired `fg_paused = menu_is_open() || codec_video_active()` across DLSS-G, AMD FSR-FG, and Optical-Flow FG in `runtime/gfx_present.c`, pausing FG cleanly during fullscreen 2D cutscenes and resuming with a fresh history reset when gameplay starts.
- **Fixed Character Select Preview Freeze (fixes [#7](https://github.com/STS78721/MTF-ShadowRacket/issues/7)):**
  - Added `dec_free_collect()` in `runtime/ov_codec.c` so `vp9_init()`, `h264_init()`, and `ov_vp9_fini()` collect and signal all pending `nn::syncpt::sdk` waiters outside the decoder mutexes instead of deadlocking rapid preview switches; expanded `event_tab` capacity from `64` to `256`.
- **Cross-Title Runtime & Storage Parity:**
  - Added direct in-place loose-folder (`romfs/`) reading (`TOTKRFS3`) in `runtime/romfs.c` and `MTFLauncher` (`crates/st-launcher/src/pipeline.rs`).
  - Added `spirv_fmz()` `NoContraction` propagation + capped `FMZ rewrite` log spam (`runtime/vk_pipeline.c`), compressed texture view compatibility (`runtime/vk_exec_draw.c`), `bin\` Streamline DLL fallback (`runtime/sl_shim.cpp`), and `ENGINE_MV` / `ENGINE_MV_DEBUG` table rows (`runtime/cfg.c`, `0` config warnings).
  - Verified Linux x86-64 fiber stack alignment (`top - 11`), `x86-64-v2` runtime (`0` unguarded AVX/AVX2), `--selftest`, and `--probe-gfx-abi`.

---

## [0.4.1] - 2026-12-15

### Automatic Runtime NRO → `subsdk0` Setup Synthesis (#6) & Incremental Shader Prewarm Packing

- **Fixed `FAIL subsdk0: Missing` on Fresh `.nup` & Loose Dumps (fixes [#6](https://github.com/STS78721/MTF-ShadowRacket/issues/6)):**
  - *Mario Tennis Fever* v1.1.1's retail ExeFS ships 4 files (`main`, `main.npdm`, `rtld`, `sdk`), while Camelot's `basic.nrs` (`subsdk0`) resides compressed inside RomFS archive `42` and is loaded at boot via `nn::ro::LoadModule`.
  - Added automatic Pure-Rust runtime NRO capture (`st-launcher` + `st-recomp nro-to-nso`): whenever Setup verifies the 4 retail ExeFS files without a pre-extracted `subsdk0`, it automatically runs a quick headless bootstrap pass (`TOTK_GPU=null` + `NS2_DUMP_NRO`), converts the captured `NRO0` into an exact SHA-256-verified `exefs/subsdk0`, and completes the full 3-module (`main`, `subsdk0`, `sdk`) build seamlessly across Windows and Linux / Steam Deck.
- **Incremental Per-Batch Shader Prewarm Packing & O(1) Watchdog:**
  - `st-recomp prewarm-shaders` now folds each batch's loose cache files into a temporary batch pack immediately after completion (preventing large loose-file buildup on NTFS/Defender), replaces recursive directory polling with an O(1) timestamp check, and streams live packing progress during final `shader-cache.pack` assembly.

---

## [0.4.0] - 2026-12-14

### Tier 1 Native Engine Motion Vectors, Real Reverse-Z Depth & Pre-HUD `HUDLessColor` (#4), Native Internal Resolution & Render Scale

- **Tier 1 Native Engine Motion Vectors, Real Reverse-Z Depth & Pre-HUD `HUDLessColor` (fixes [#4](https://github.com/STS78721/MTF-ShadowRacket/issues/4)):**
  - Captures Camelot's real 3D camera matrices (`ViewProj` / `View` / `InvView` / `Proj` / camera vectors), converts hardware scene depth to Reverse-Z (`D32_SFLOAT` + `R32_SFLOAT`), and extracts clean pre-HUD 3D scene color (`HUDLessColor`) right before UI passes (`runtime/vk_engine_mv.c`, `engine_depth.comp`, `engine_mv.comp`, `hud_composite.comp`).
  - Feeds deterministic camera-reprojection + depth-gated dynamic-object motion vectors, real depth, and pre-HUD color directly into **NVIDIA DLSS 4.5 + DLSS-G (2×–6× MFG)**, **AMD FSR 4.1.2 / 3.1 + Native Vulkan FSR-FG**, and **Intel XeSS 2 + XeSS-FG** — delivering crisp, zero-wobble HUDs (scoreboards, Talking Flower, "Toss" prompts) and locked 2× frame generation, with seamless automatic fallback to present-stage optical flow during 2D menus and VP9 cutscenes.
  - Applies custom Color Presets (`brightness` / `contrast` / `saturation` / `gamma`) identically to `HUDLessColor` (`vk_color_grade_view`) so upscaling, frame generation, and HUD compositing match bit-for-bit across all color presets.
- **Native Internal Resolution + Temporal Upscaler Presets & Custom Render Scale (`runtime/resolution.c`, `runtime/ov_gfx.c`, `runtime/ui/menu.cpp`, `titles/mtf.json`, `mtf.ini.example`):**
  - `NS2_RESOLUTION` (`720p`, `900p`, `1080p`, `1440p`, `2160p`), `NS2_UPSCALER_PRESET` (`Native`, `Ultra Quality`, `Quality`, `Balanced`, `Performance`, `Ultra Performance`), and custom `NS2_RENDER_SCALE` (`33%`–`150%`, default `game`) now drive exact Camelot internal render-target sizing and smart backing framebuffer allocation.
  - Added float32-exact dimension snapping (`mtf_snap_f32_exact`) so swapchain crops and 3D G-buffer/depth targets align to the exact pixel at every preset and render scale, keeping Tier 1 Native Engine Motion Vectors active across every mode.
  - Exposed **Render Scale** in both the in-game `F1` Menu and `MTFLauncher` (keeping clean `resolution = original` and `render_scale = game` fresh-install defaults).
- **Runtime Stability (`runtime/platform/win32.c`, `runtime/platform/linux.c`):**
  - Added 64-bit integer wraparound and region-progress guards in `plat_mem_readable` and `plat_mem_readable_span` on both Windows and Linux.

---

## [0.3.2] - 2026-12-14

### All-Court Shadow & Flicker Fixes, Smooth 1440p VP9 Cutscene Playback (#5)

- **Fixed All-Court Shadow Glitches, Flashing & Deferred Tile Dropouts (NVIDIA, AMD & Intel):**
  - **Oversized Cascade-0 Shadow Viewport Clip-Space Remap (`runtime/vk_exec_draw.c`, `runtime/vk_pipeline.c`, `runtime/vk.h`, `runtime/vk_exec.h`):** *Mario Tennis Fever*'s dynamic Cascade-0 sun shadow viewport zooms past Vulkan's `maxViewportDimensions` / `viewportBoundsRange` (`54391×61388 px` vs `32768` on NVIDIA / `16384` on AMD & Intel), causing shadow cascades to snap and flicker across courts and character intros. The runtime now clamps the hardware viewport to the render-pass extent and applies an exact `{sx, sy, bx, by}` clip-space transform to `gl_Position` in both vertex/tessellation and multicast geometry shaders (`spirv_vp_remap`).
  - **Zero Dark Deferred-Lighting Tile Dropouts (`runtime/vk_exec_draw.c`, `runtime/cfg.c`, `mtf.ini.example`):** Added a dedicated deferred-tile cold-pipeline wait path (`fs_tile_wait`) and changed the default `pipe_skip` policy from `fullscreen` to `any` so 6×4 screen-space deferred lighting tiles never drop for a frame during first-time court loads or intros.
  - **Clean Shadow & Non-Shadow Sampler Compliance (`runtime/vk_texture.c`, `runtime/vk_exec_draw.c`):** Forced `compareEnable = VK_FALSE` on non-shadow sampler lookups (`s_nocmp`), guarded `NVN_COMPARE_FUNC_NEVER` shadow samplers, and bound a 1×1 `D32_SFLOAT` dummy depth image whenever an unbound or non-depth color slot aliases a depth-compare sampler (`0` Vulkan `VUID-06479` validation errors).
- **Fixed 1440p VP9 Opening Cutscene Audio/Video Stuttering (fixes [#5](https://github.com/STS78721/MTF-ShadowRacket/issues/5)):**
  - Optimized the host `libvpx` VP9 decoder (`runtime/ov_codec.c`) with SSE2-vectorized UV interleaving (`x86-64-v2` safe), contiguous `memcpy` NV12 plane reads, `O(1)` pointer-swap slot retention (eliminating `5.53 MB/frame` eager copies on `2560×1440` cutscenes), unlocked decode/interleave off the NV12 consumer mutex (`dec_mu`), and capped tile worker threads (`<= 6`) so VP9 decoding never starves Horizon OS audio or render threads.
- **Upcoming:** Native game-engine camera and object motion vectors are in active development to replace present-stage optical flow for cleaner, lower-ghosting DLSS / DLSS-G / FSR 4 / FSR-FG / XeSS / XeSS-FG.

---

## [0.3.1] - 2026-12-14

### PBR Metallic & Reflection-Probe Lighting Fix (#3), Zero-Wobble Frame Generation & Streamline External-Present Bridge (#4)

- **Restored PBR Metallic & Reflection-Probe Lighting (fixes [#3](https://github.com/STS78721/MTF-ShadowRacket/issues/3)):**
  - *Mario Tennis Fever*'s Camelot Engine allocates 6-layer PBR reflection probes (`256×256 R11G11B10F`, 7 mips) and environment cubemaps (`512×512 BC1`, 10 mips) as `NVN_TEXTURE_TARGET_2D_ARRAY` and samples them via `CUBEMAP` views.
  - Enabled `VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT` on square 6-layer `2D_ARRAY` images (`runtime/vk.h`, `runtime/vk_texture.c`, preserving the AMD >6-layer array guard) and permitted `VK_IMAGE_VIEW_TYPE_CUBE` / `CUBE_ARRAY` views in `runtime/vk_exec_draw.c:get_view()`, restoring bright specular reflections on rackets, umpire stands, umbrella frames, ball carts, light poles, and fences with `0` Vulkan validation errors.
- **Zero-Wobble Frame Generation & Streamline External-Present Bridge (fixes [#4](https://github.com/STS78721/MTF-ShadowRacket/issues/4)):**
  - Upgraded GPU optical-flow motion estimation (`runtime/shaders/temporal_mv.comp` v2.1 & `runtime/shaders/fg_interp.comp` v2) with 4×4 tile search (`±32 px`), 5-tap median filtering, **dual-scale periodicity/aperture-ambiguity detection (`20 px` + `8 px`)** eliminating false motion across repeating tennis nets/fences/court lines, tight static-scene pass-through (zero blur or duplication when stationary), and DLSS 4 Secondary AI OFA `65504.0` invalid-MV handoff.
  - Added `sl_shim_notify_external_present()` (`runtime/sl_shim.cpp`, `vk_dlss.c`, `gfx_present.c`), invoking Streamline's `slHookVkPresent` / `slHookVkAfterPresent` around AMD FSR-FG and Intel XeSS-FG presents to completely eliminate `Streamline presentCommon() was not observed` errors when pairing **NVIDIA DLSS Super Resolution** with **AMD FSR-FG** or **Intel XeSS-FG**.
  - Added AMD Native Vulkan FSR-FG 4-slot committed frame ring, exact viewport `generationRect`, F1 menu pause, pre-ImGui `HUDLessColor` snapshot for the FPS overlay, and render-res 2D HUD protection gate (`runtime/shaders/fsr_fg_hud_gate.comp`).
  - Added GPU-timestamp-compensated `8.333 ms` half-frame Optical-Flow FG cadence pacing (`vk_backend.c`), `nvn2_ever` + `vk_present_drain()` + `vk_queue_lock()` upscaler safety (`vk_fsr4.cpp`, `vk_xess.cpp`), synchronous fullscreen startup swapchain guards (`gfx_window_win.c`), and clean Windows exit (`TerminateProcess` preventing `0xc0000005` Streamline teardown crashes).
  - Verified universal `x86-64-v2` `libmtfrt.a` (`0` unguarded AVX/AVX2 instructions) and full Linux / Steam Deck AppImage parity.

---

## [0.3.0] - 2026-12-13

### 100% Pure-Rust Toolchain, Multi-Vendor Upscaling & Frame Gen, Restored Court Lighting & Native 4K

- **100% Pure-Rust Pipeline & Native MSVC Setup Wizard:**
  - Replaced all legacy Python / `.NET` build and shader-translation steps with native Rust binaries: `MTFLauncher.exe` (built-in 1-click GitHub Auto-Updater, automatic `ns2_xlate` ID sync, theme selector, and fast relink), `bin/st-recomp.exe` (ExeFS verifier, direct `.nup` RomFS support, ARM64→C lifter, Ninja builder, and `TKSPACK1` single-file shader cache packer), and `bin/ns2_xlate.exe` (`st-sm86-spirv`, Pure-Rust Ampere SM86→SPIR-V compiler with SSA optimizer).
  - Ships a standalone native MSVC animated Setup Wizard (`Full-Setup-Wizard.exe`) with the Championship Turf Green & Optic Tennis Ball theme, safe in-place Alpha 0.1.x upgrades (preserving saves, `mtf.ini`, `exefs/`, and `romfs/`), and clean uninstall support.
  - Added Pure-Rust Linux / Steam Deck AppImage CI build (`tools/build_mtf_linux.py` + `.github/workflows/release-linux.yml`) bundling Steam Runtime 3 Sniper (`glibc 2.31`), SDL3, LGPL FFmpeg H.264, and native `libffx_vk_linux.so` + AMD FidelityFX SDK 2.4.0 for Steam Deck FSR 4.1.2 INT8 Lite.

- **Blue Tint Fix & Restored Sun Shadows (NVIDIA & AMD Radeon):**
  - Fixed 16-invocation passthrough geometry shader multicast (`AST [0x3a0]` `ViewportMask`) in `st-sm86-spirv`, restoring multi-cascade sun shadow maps (`7168x7168` / `1024x1024`).
  - Fixed the 64-slice 3D volumetric fog LUT pass by accepting `NVN_DRAW_PRIMITIVE_QUADS` on `GFX_GEOMETRY_PASSTHROUGH_VERSION` draws (`runtime/vk_exec_draw.c`, `runtime/vk_pipeline.c`) and re-storing explicit `gl_Layer` (`AST [0x064]`) before every `OpEmitVertex` in `st-sm86-spirv`.
  - Verified 100% portable core Vulkan 1.0 SPIR-V output (`0` NVIDIA-only extensions, `0` subgroup ops) so the blue-tint and shadow fixes apply identically on AMD Radeon (Windows AMDVLK/Proprietary and Linux RADV), NVIDIA RTX, and Intel Arc GPUs.

- **True Native 4K (`3840x2160`) Framebuffer Unlock (`runtime/resolution.c`, `runtime/nvn_api_obj.c`):**
  - Enabled the engine's native `3840x2160` internal framebuffer mode when `resolution = 2160` is selected (lifting the `2560x1440` ceiling) and clamped present crops to the actual rendered framebuffer bounds to eliminate corner-boxing and black borders at all resolutions.

- **Complete Multi-Vendor Upscaling, Frame Generation & Low-Latency Stack:**
  - **Temporal & Spatial Upscalers:** Added present-stage GPU optical-flow motion-vector bridge (`runtime/vk_temporal.c`, `temporal_mv.comp`) driving genuine **NVIDIA Streamline DLSS 4 / 4.5 + DLAA** (`sl.dlss.dll`, Transformer 2 `M/L`, Transformer `K`, CNN `F`), **AMD FSR 4.1.2 ML / INT8 Lite & FSR 3.1.6** (FidelityFX SDK 2.4.0), and **Intel XeSS 2 / 3** (`libxess.dll`), alongside **AMD FSR 1.0 (default)**, **NVIDIA NIS**, **MAKO Spatial Scaler**, and **Bilinear**. Added NGX dead-zone pre-fit & even alignment (`0` NGX errors across all aspect/DRS ratios).
  - **All-Vendor Frame Generation:** Added **NVIDIA Streamline DLSS-G 2×/3×/4×/6× MFG** (`sl.dlss_g.dll`), **AMD Native Vulkan FSR Frame Generation 2×** (`runtime/vk_fsr_fg.cpp`, FidelityFX SDK 2.4.0 `amd_fidelityfx_framegeneration_vk.dll`), **Intel XeSS-FG / MFG** (`runtime/vk_xefg.cpp`, XeSS SDK 3.0.2 `libxess_fg.dll` via zero-link-dep Vulkan→DX12 interop), and **Universal GPU Compute Optical-Flow FG 2×/3×/4×** (`runtime/vk_fg.c`, runs on every Vulkan GPU & Steam Deck).
  - **All-Vendor Low Latency & Experimental Frame Warp:** Added **NVIDIA Reflex** (`VK_NV_low_latency2` + Streamline PCL), **AMD Anti-Lag 2** (`VK_AMD_anti_lag`), **Intel Xe Low Latency** (`libxell.dll`, works both standalone and with XeSS-FG), and **Experimental Pure-Vulkan Frame Warp** (`runtime/vk_framewarp.c`, strictly opt-in and Off by default).

- **OLED VRR Brightness/Darkness Flicker & Tear-Free `FIFO` V-Sync Fixes (`runtime/sl_shim.cpp`, `runtime/vk_dlss.c`, `runtime/gfx_present.c`):**
  - Disabled NGX `useAutoExposure` on SDR (`hdr == 0`) present-stage frames to eliminate OLED brightness/darkness histogram pumping.
  - Defaulted `vk_present` to tear-free `fifo`, preserved `FIFO` when Streamline DLSS-G is active, and gated the Reflex VRR-ceiling cap so `60 × 2 = 120` under `FIFO` runs flat at `120.0 fps` without `58/60 Hz` beat spikes that trigger OLED VRR flicker (while keeping the VRR ceiling cap active for `3×/4×` MFG, unlocked FPS, and `MAILBOX`).
  - Populated Streamline `bb_rect` extent cleanly (`0` `sanitizeResourceExtent` warnings).

- **Vulkan 1.4 Fast-Path, Stability & Hardware Compatibility:**
  - Enabled Vulkan 1.4 core `maintenance5` / `maintenance6` / `pushDescriptor` / `indexTypeUint8` with strict `identicalMemoryTypeRequirements && rebar >= 512 MiB` `host_image_copy` guards so non-ReBAR discrete GPUs never spill VRAM over PCIe.
  - Added long-session Render Target View OOM eviction recovery (`vk_exec_target_view`), discrete-GPU `memory = auto` (`mirror`) default, and verified `0` unguarded AVX/AVX2 instructions in shipped `libmtfrt.a` (`x86-64-v2` universal SSE4.2 compatibility).
  - Shipped clean, hardware-agnostic defaults (`1920x1080` windowed, `vk_present = fifo`, `upscaler = fsr`, `fg_mode = off`, `reflex/antilag2/xell = off`, `framewarp = 0`, `lang = auto` validated across all 14 supported languages).

---

## [Alpha 0.1.4] - 2026-11-15

- Improved NVN 2 deferred court lighting, `DirtyTileMap`, and `MultiDrawElementsIndirectCount` handling.
- Added clean-room synthesized `FontNintendoExtended` Switch button prompts (zero firmware font dump required).
- Added Championship Turf Green (`tennis`), Light, and Dark themes to the `F1` in-game Dear ImGui overlay.
- Improved 6-core Horizon OS synchronization, audio (`nn::audio`), controller rumble, and VP9 `nn::movie` playback.

---

## [Alpha 0.1.3] - 2026-11-10

- Initial public Alpha of *Mario Tennis Fever* v1.1.1 (`0400D4201C6EA000`) static recompilation (`main`, `subsdk0`, `sdk`).
- Playable Practice drills and 3D Court matches at 60 FPS with Vulkan 1.3 renderer and `F1` overlay.
