// SteelTemple Tier 1 Native Engine Motion Vectors, Real Depth & Pre-HUD HUDLessColor (vk_engine_mv.h).
// Captures the game's real 3D camera matrices (ViewProj/View/InvView/Proj/CamPos), full-resolution hardware scene
// depth (converted to Reverse-Z D32_SFLOAT + R32_SFLOAT), and zero-HUD post-processed 3D scene color (HUDLessColor)
// during command-buffer replay, then computes deterministic camera-reprojection + depth-gated dynamic-object
// pixel-space motion vectors (engine_mv.comp) for NVIDIA DLSS 4.5 / DLSS-G (2x-6x MFG), AMD FSR 4 / FSR 3.1 /
// Native Vulkan FSR-FG, Intel XeSS / XeSS-FG, and Universal Optical-Flow FG.
#pragma once
#include <stdint.h>
#include <vulkan/vulkan.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct VkCtx VkCtx;
typedef struct VkExec VkExec;

typedef struct VkEngineMvFrame {
    uint64_t frame_id;
    uint32_t w, h;

    // Reverse-Z depth (1.0 = near, 0.0 = far) in both D32_SFLOAT (DLSS / FSR 4 / XeSS) and R32_SFLOAT (FSR-FG / XeFG).
    VkImage depth_d32;
    VkImageView depth_d32_view;
    VkImage depth_r32;
    VkImageView depth_r32_view;

    // Pixel-space RG16F motion vectors (prev_px - cur_px); scale = (1/w, 1/h) for Streamline, (1, 1) for FFX/XeSS.
    VkImage mv;
    VkImageView mv_view;

    // Pre-HUD post-processed 3D scene color (RGBA8_UNORM, zero UI/HUD/"Toss"/scoreboards).
    VkImage hudless;
    VkImageView hudless_view;
    int has_hudless;

    // 1 on first frame, camera cut / teleport, FOV jump, or resolution change.
    int reset;

    // Exact camera constants (row-major 4x4 matrices in Reverse-Z clip space matching depth_d32 / depth_r32).
    float view_to_clip[16];
    float clip_to_view[16];
    float clip_to_prev_clip[16];
    float prev_clip_to_clip[16];
    float cam_pos[3];
    float cam_right[3];
    float cam_up[3];
    float cam_fwd[3];
    float fov;
    float aspect;
    float near_plane;
    float far_plane;
} VkEngineMvFrame;

// Replay-thread hooks (vk_exec.c & vk_backend.c).
void vk_engine_mv_pass_end(VkExec *ex);
void vk_engine_mv_commit_frame(uint64_t frame);

// Present-thread consumer: computes (once per `frame`, cached for subsequent callers on the same frame) deterministic
// camera + depth-gated dynamic-object MVs into out->mv and returns 1 when real 3D engine data is available for `frame`.
// dlss_hybrid: 1 when preparing for Streamline DLSS-G (enables 65504.0 invalid-MV handoff on unresolvable pixels).
// Leaves out->depth_d32, out->depth_r32, out->mv, and out->hudless ready for COMPUTE / TRANSFER / GENERAL reads.
int vk_engine_mv_prepare(VkCommandBuffer cb, uint64_t frame, int dlss_hybrid, VkEngineMvFrame *out);

// Records pre-HUD Super Resolution + crisp game HUD composite: mixes upscaled HUDLessColor (sr_view, out_w x out_h)
// with crisp game HUD pixels detected from (game_final_view - game_hudless_view) into out_view (out_w x out_h, GENERAL).
int vk_engine_mv_composite_hud(VkCommandBuffer cb, VkImageView sr_view, VkImageView game_final_view,
                               VkImageView game_hudless_view, VkImageView out_view, uint32_t out_w, uint32_t out_h);

// Optional upscaled HUDLessColor handoff from vk_temporal_present (SR output before HUD composite) so DLSS-G and
// AMD FSR-FG receive exact output-resolution HUDLessColor on the same frame.
void vk_engine_mv_set_upscaled_hudless(uint64_t frame, VkImage img, VkImageView view, uint32_t w, uint32_t h);
int vk_engine_mv_get_upscaled_hudless(uint64_t frame, VkImage *out_img, VkImageView *out_view,
                                      uint32_t *out_w, uint32_t *out_h);

void vk_engine_mv_shutdown(VkCtx *c);

#ifdef __cplusplus
}
#endif
