// SteelTemple Tier 1 Native Engine Motion Vectors, Real Depth & Pre-HUD HUDLessColor (vk_engine_mv.c).
// Runs with zero overhead when no temporal upscaler or frame generator is active.
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "cfg.h"
#include "engine_depth_spv.h"
#include "engine_mv_spv.h"
#include "host.h"
#include "hud_composite_spv.h"
#include "nvn_api.h"
#include "platform/platform.h"
#include "vk.h"
#include "vk_dlss.h"
#include "vk_engine_mv.h"
#include "vk_exec.h"
#include "vk_fg.h"
#include "vk_fsr_fg.h"
#include "vk_rec.h"
#include "vk_xefg.h"

#define ENG_SLOTS 4

typedef struct {
    double vp_rev[16];      // row-major 4x4 ViewProj in Reverse-Z [0,1] (1=near, 0=far)
    double inv_vp_rev[16];  // row-major 4x4 inverse(vp_rev)
    double proj_rev[16];    // row-major 4x4 Proj in Reverse-Z
    double inv_proj_rev[16];
    float cam_pos[3];
    float cam_right[3];
    float cam_up[3];
    float cam_fwd[3];
    float fov;
    float aspect;
    float near_plane;
    float far_plane;
    float proj_a;           // linZ(d_rev) = proj_b / max(d_rev - proj_a, 1e-6)
    float proj_b;
    uint32_t vp_flip;
    uint32_t near_minus_w;
    int valid;
} EngCam;

typedef struct {
    uint64_t frame_id;
    uint32_t w, h;
    int has_cam;
    int has_depth;
    int has_hudless;
    int hudless_locked;
    EngCam cam;

    VkImage depth_r32;
    VmaAllocation depth_r32_alloc;
    VkImageView depth_r32_view;

    VkImage depth_d32;
    VmaAllocation depth_d32_alloc;
    VkImageView depth_d32_view;

    VkImage hudless;
    VmaAllocation hudless_alloc;
    VkImageView hudless_view;
} EngSlot;

typedef struct {
    float c2p_row[4][4];
    uint32_t width;
    uint32_t height;
    uint32_t mode;
    uint32_t vp_flip;
    float proj_a;
    float proj_b;
    float flow_scale;
    float pad0;
} EngineMvUbo;

static struct {
    PlatMutex mu;
    int mu_init;

    int tried, ok;
    int enabled_checked, enabled;
    int debug_checked, debug;

    PFN_vkCmdPushDescriptorSetKHR push;
    VkSampler sampler_lin;
    VkSampler sampler_near;

    // engine_depth.comp pipeline
    VkDescriptorSetLayout d_dsl;
    VkPipelineLayout d_layout;
    VkPipeline d_pipe;

    // engine_mv.comp pipeline
    VkDescriptorSetLayout mv_dsl;
    VkPipelineLayout mv_layout;
    VkPipeline mv_pipe;

    // hud_composite.comp pipeline
    VkDescriptorSetLayout hc_dsl;
    VkPipelineLayout hc_layout;
    VkPipeline hc_pipe;

    // Scratch device-local buffer for R32 -> D32 depth transfer (replay thread)
    VkBuffer depth_xfer_buf;
    VmaAllocation depth_xfer_alloc;
    VkDeviceSize depth_xfer_size;

    // 4-slot ring written by replay thread (slots[pending_idx]) and read by present thread
    EngSlot slots[ENG_SLOTS];
    uint32_t commit_seq;
    int pending_idx;

    // Present-thread output MV image & UBO ring (indexed by present_seq & 3)
    VkImage mv_img;
    VmaAllocation mv_alloc;
    VkImageView mv_view;
    uint32_t mv_w, mv_h;

    // Lazy color-graded HUDLessColor copies (allocated only when custom TOTK_COLOR_* grading is active)
    VkImage hl_f16, hl_graded;
    VmaAllocation hl_f16_alloc, hl_graded_alloc;
    VkImageView hl_f16_view, hl_graded_view;
    uint32_t hl_grad_w, hl_grad_h;

    VkBuffer ubo_buf[ENG_SLOTS];
    VmaAllocation ubo_alloc[ENG_SLOTS];
    void *ubo_map[ENG_SLOTS];
    uint32_t present_seq;

    // Last prepared present state (so multiple consumers on the same frame reuse MVs without re-dispatching)
    int prev_slot;
    uint64_t prev_frame_id;
    uint64_t cached_frame_id;
    int cached_dlss_hybrid;
    VkEngineMvFrame cached_out;
    uint64_t active_frames;

    // Optional upscaled HUDLessColor written by vk_temporal_present for the current frame
    uint64_t up_hl_frame;
    VkImage up_hl_img;
    VkImageView up_hl_view;
    uint32_t up_hl_w, up_hl_h;
} E;

static void ensure_mutex(void) {
    if (!E.mu_init) {
        plat_mutex_init(&E.mu);
        E.mu_init = 1;
        E.prev_slot = -1;
    }
}

static int engine_mv_enabled(void) {
    if (!E.enabled_checked) {
        const char *v = cfg_value("TOTK_ENGINE_MV");
        E.enabled = (!v || !*v || atoi(v) != 0) ? 1 : 0;
        E.enabled_checked = 1;
    }
    return E.enabled;
}

static int engine_mv_debug(void) {
    if (!E.debug_checked) {
        const char *v = cfg_value("TOTK_ENGINE_MV_DEBUG");
        E.debug = (v && atoi(v) != 0) ? 1 : 0;
        E.debug_checked = 1;
    }
    return E.debug;
}

static int engine_mv_needed(void) {
    if (!engine_mv_enabled()) return 0;
    if (vk_dlssg_frames() > 0 || vk_fsr_fg_active() || vk_xefg_active() || vk_fg_active_multiplier() > 1) return 1;
    const char *up = cfg_value("NS2_UPSCALER");
    if (up && (!strcmp(up, "dlss") || !strcmp(up, "fsr4") || !strcmp(up, "fsr3") || !strcmp(up, "xess"))) return 1;
    return 0;
}

static void img_barrier(VkCommandBuffer cb, VkImage img, VkImageAspectFlags asp, VkImageLayout from, VkImageLayout to,
                        VkPipelineStageFlags2 ss, VkAccessFlags2 sa, VkPipelineStageFlags2 ds, VkAccessFlags2 da) {
    VkImageMemoryBarrier2 b = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
        .srcStageMask = ss, .srcAccessMask = sa,
        .dstStageMask = ds, .dstAccessMask = da,
        .oldLayout = from, .newLayout = to,
        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .image = img,
        .subresourceRange = {asp, 0, 1, 0, 1},
    };
    VkDependencyInfo d = {.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO, .imageMemoryBarrierCount = 1,
                          .pImageMemoryBarriers = &b};
    vkCmdPipelineBarrier2(cb, &d);
}

static void mem_barrier(VkCommandBuffer cb, VkPipelineStageFlags2 ss, VkAccessFlags2 sa,
                        VkPipelineStageFlags2 ds, VkAccessFlags2 da) {
    VkMemoryBarrier2 b = {.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2,
                          .srcStageMask = ss, .srcAccessMask = sa, .dstStageMask = ds, .dstAccessMask = da};
    VkDependencyInfo d = {.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO, .memoryBarrierCount = 1, .pMemoryBarriers = &b};
    vkCmdPipelineBarrier2(cb, &d);
}

// ---- Double-precision 4x4 row-major matrix math ----

static void mat4_mul_d(const double a[16], const double b[16], double out[16]) {
    double r[16];
    for (int i = 0; i < 4; i++) {
        for (int j = 0; j < 4; j++) {
            double s = 0.0;
            for (int k = 0; k < 4; k++) s += a[i * 4 + k] * b[k * 4 + j];
            r[i * 4 + j] = s;
        }
    }
    memcpy(out, r, sizeof r);
}

static int mat4_inv_d(const double m[16], double inv[16]) {
    double a[4][8];
    for (int i = 0; i < 4; i++) {
        for (int j = 0; j < 4; j++) {
            a[i][j] = m[i * 4 + j];
            a[i][j + 4] = (i == j) ? 1.0 : 0.0;
        }
    }
    for (int col = 0; col < 4; col++) {
        int piv = col;
        double best = fabs(a[col][col]);
        for (int r = col + 1; r < 4; r++) {
            double v = fabs(a[r][col]);
            if (v > best) { best = v; piv = r; }
        }
        if (best < 1e-12 || !isfinite(best)) return 0;
        if (piv != col) {
            for (int j = 0; j < 8; j++) {
                double tmp = a[col][j]; a[col][j] = a[piv][j]; a[piv][j] = tmp;
            }
        }
        double d = a[col][col];
        for (int j = 0; j < 8; j++) a[col][j] /= d;
        for (int r = 0; r < 4; r++) {
            if (r == col) continue;
            double f = a[r][col];
            if (f == 0.0) continue;
            for (int j = 0; j < 8; j++) a[r][j] -= f * a[col][j];
        }
    }
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 4; j++)
            inv[i * 4 + j] = a[i][j + 4];
    return 1;
}

static void mat4_d_to_f(const double d[16], float f[16]) {
    for (int i = 0; i < 16; i++) f[i] = (float)d[i];
}

// Validates Camelot / NS2 camera UBO c5 (first 16 vec4s = 256 bytes):
//   c5[0..3]   = row-major ViewProj
//   c5[8]      = cameraPos (xyz, 1.0)
//   c5[9..11]  = row-major 3x4 View (World -> Camera)
//   c5[12..14] = row-major 3x4 InvView (Camera -> World, col 3 == cameraPos)
static int parse_camelot_camera(const float c5[64], uint32_t w, uint32_t h, uint32_t near_minus_w, uint32_t vp_flip,
                                EngCam *out) {
    for (int i = 0; i < 64; i++) {
        if (!isfinite(c5[i])) return 0;
    }
    // c5[8].w must be ~1.0 (homogeneous world camera position)
    if (fabsf(c5[8 * 4 + 3] - 1.0f) > 0.02f) return 0;

    // Validate 3x3 rotation block in c5[9..11] is orthonormal
    const float *v0 = &c5[9 * 4];
    const float *v1 = &c5[10 * 4];
    const float *v2 = &c5[11 * 4];
    float len0 = v0[0]*v0[0] + v0[1]*v0[1] + v0[2]*v0[2];
    float len1 = v1[0]*v1[0] + v1[1]*v1[1] + v1[2]*v1[2];
    float len2 = v2[0]*v2[0] + v2[1]*v2[1] + v2[2]*v2[2];
    if (fabsf(len0 - 1.0f) > 0.03f || fabsf(len1 - 1.0f) > 0.03f || fabsf(len2 - 1.0f) > 0.03f) return 0;
    float d01 = v0[0]*v1[0] + v0[1]*v1[1] + v0[2]*v1[2];
    float d02 = v0[0]*v2[0] + v0[1]*v2[1] + v0[2]*v2[2];
    float d12 = v1[0]*v2[0] + v1[1]*v2[1] + v1[2]*v2[2];
    if (fabsf(d01) > 0.03f || fabsf(d02) > 0.03f || fabsf(d12) > 0.03f) return 0;

    // Validate c5[12..14] is InvView: col 3 == cameraPos (c5[8].xyz) and 3x3 == transpose(View)
    const float *iv0 = &c5[12 * 4];
    const float *iv1 = &c5[13 * 4];
    const float *iv2 = &c5[14 * 4];
    const float *cp = &c5[8 * 4];
    if (fabsf(iv0[3] - cp[0]) > 0.05f || fabsf(iv1[3] - cp[1]) > 0.05f || fabsf(iv2[3] - cp[2]) > 0.05f) return 0;
    if (fabsf(iv0[0] - v0[0]) > 0.03f || fabsf(iv0[1] - v1[0]) > 0.03f || fabsf(iv0[2] - v2[0]) > 0.03f) return 0;

    // Reject orthographic projections (row 3 of perspective ViewProj has |xyz| ~ 1.0)
    const float *vp3 = &c5[3 * 4];
    float vp3_len = sqrtf(vp3[0]*vp3[0] + vp3[1]*vp3[1] + vp3[2]*vp3[2]);
    if (vp3_len < 0.5f || vp3_len > 2.0f) return 0;

    // Build Reverse-Z ViewProj: d_rev = 1.0 - d_buf (1 = near, 0 = far).
    // When near_minus_w == 1 (OpenGL z_ndc in [-1, 1], z_buf = 0.5*z_ndc + 0.5):
    //   d_rev = 0.5 * (w - z_gl) / w -> row2_rev = 0.5 * (row3 - row2)
    // When near_minus_w == 0 (Vulkan z_buf in [0, 1]):
    //   d_rev = (w - z_vk) / w -> row2_rev = row3 - row2
    double vp_rev[16];
    for (int i = 0; i < 16; i++) vp_rev[i] = (double)c5[i];
    if (near_minus_w) {
        for (int j = 0; j < 4; j++) vp_rev[2 * 4 + j] = 0.5 * ((double)c5[3 * 4 + j] - (double)c5[2 * 4 + j]);
    } else {
        for (int j = 0; j < 4; j++) vp_rev[2 * 4 + j] = (double)c5[3 * 4 + j] - (double)c5[2 * 4 + j];
    }

    double inv_vp_rev[16];
    if (!mat4_inv_d(vp_rev, inv_vp_rev)) return 0;

    double inv_v[16] = {
        iv0[0], iv0[1], iv0[2], iv0[3],
        iv1[0], iv1[1], iv1[2], iv1[3],
        iv2[0], iv2[1], iv2[2], iv2[3],
        0.0,    0.0,    0.0,    1.0,
    };
    double proj_rev[16], inv_proj_rev[16];
    mat4_mul_d(vp_rev, inv_v, proj_rev);
    if (!mat4_inv_d(proj_rev, inv_proj_rev)) return 0;

    // Extract vertical FOV, aspect, and linear depth constants from Proj_rev.
    double py = fabs(proj_rev[1 * 4 + 1]);
    double px = fabs(proj_rev[0 * 4 + 0]);
    if (py < 0.1 || py > 50.0 || px < 0.1 || px > 50.0) return 0;
    float fov = (float)(2.0 * atan(1.0 / py));
    float aspect = (float)(py / px);
    if (aspect < 0.5f || aspect > 4.5f) aspect = (float)w / (float)h;

    // Linear depth relation: proj_rev * (0, 0, -z, 1) -> z_clip = -A*z + B, w_clip = z (assuming w_clip = -z_view).
    // Check sign of proj_rev[3][2] (-1 for standard right-handed view space).
    double sgn = (proj_rev[3 * 4 + 2] < 0.0) ? -1.0 : 1.0;
    double proj_a = sgn * proj_rev[2 * 4 + 2];   // 0 for infinite far
    double proj_b = proj_rev[2 * 4 + 3];         // +near_eff (e.g. 0.1 for MTF near=0.2, near_minus_w=1)
    if (proj_b <= 1e-5 || proj_b > 100.0) return 0;

    float near_p = (float)(proj_b / (1.0 - proj_a > 1e-4 ? (1.0 - proj_a) : 1.0));
    float far_p = (fabs(proj_a) > 1e-6) ? (float)fabs(proj_b / proj_a) : 10000.0f;
    if (far_p < near_p + 1.0f || far_p > 100000.0f) far_p = 10000.0f;

    memset(out, 0, sizeof *out);
    memcpy(out->vp_rev, vp_rev, sizeof vp_rev);
    memcpy(out->inv_vp_rev, inv_vp_rev, sizeof inv_vp_rev);
    memcpy(out->proj_rev, proj_rev, sizeof proj_rev);
    memcpy(out->inv_proj_rev, inv_proj_rev, sizeof inv_proj_rev);
    out->cam_pos[0] = cp[0]; out->cam_pos[1] = cp[1]; out->cam_pos[2] = cp[2];
    out->cam_right[0] = v0[0]; out->cam_right[1] = v0[1]; out->cam_right[2] = v0[2];
    out->cam_up[0] = v1[0]; out->cam_up[1] = v1[1]; out->cam_up[2] = v1[2];
    // View forward in world space: -row2 of View (points along +w_clip)
    out->cam_fwd[0] = (float)(sgn * v2[0]);
    out->cam_fwd[1] = (float)(sgn * v2[1]);
    out->cam_fwd[2] = (float)(sgn * v2[2]);
    out->fov = fov;
    out->aspect = aspect;
    out->near_plane = near_p;
    out->far_plane = far_p;
    out->proj_a = (float)proj_a;
    out->proj_b = (float)proj_b;
    out->vp_flip = vp_flip;
    out->near_minus_w = near_minus_w;
    out->valid = 1;
    return 1;
}

// ---- Vulkan resource & pipeline helpers ----

static int make_img(const VkCtx *c, uint32_t w, uint32_t h, VkFormat fmt, VkImageUsageFlags usage,
                    VkImageAspectFlags asp, VkImage *img, VmaAllocation *alloc, VkImageView *view) {
    VkImageCreateInfo ci = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .imageType = VK_IMAGE_TYPE_2D,
        .format = fmt, .extent = {w, h, 1}, .mipLevels = 1, .arrayLayers = 1,
        .samples = VK_SAMPLE_COUNT_1_BIT, .tiling = VK_IMAGE_TILING_OPTIMAL,
        .usage = usage, .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
    };
    VmaAllocationCreateInfo ai = {.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE};
    if (vmaCreateImage(c->vma, &ci, &ai, img, alloc, NULL) != VK_SUCCESS) return 0;
    VkImageViewCreateInfo vi = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .image = *img,
        .viewType = VK_IMAGE_VIEW_TYPE_2D, .format = fmt,
        .subresourceRange = {asp, 0, 1, 0, 1},
    };
    if (vkCreateImageView(c->device, &vi, NULL, view) != VK_SUCCESS) {
        vmaDestroyImage(c->vma, *img, *alloc);
        *img = VK_NULL_HANDLE;
        *alloc = NULL;
        return 0;
    }
    return 1;
}

static void free_slot_imgs(const VkCtx *c, EngSlot *s) {
    if (!c || !c->device) return;
    if (s->depth_r32_view) vkDestroyImageView(c->device, s->depth_r32_view, NULL);
    if (s->depth_r32) vmaDestroyImage(c->vma, s->depth_r32, s->depth_r32_alloc);
    if (s->depth_d32_view) vkDestroyImageView(c->device, s->depth_d32_view, NULL);
    if (s->depth_d32) vmaDestroyImage(c->vma, s->depth_d32, s->depth_d32_alloc);
    if (s->hudless_view) vkDestroyImageView(c->device, s->hudless_view, NULL);
    if (s->hudless) vmaDestroyImage(c->vma, s->hudless, s->hudless_alloc);
    s->depth_r32 = VK_NULL_HANDLE; s->depth_r32_alloc = NULL; s->depth_r32_view = VK_NULL_HANDLE;
    s->depth_d32 = VK_NULL_HANDLE; s->depth_d32_alloc = NULL; s->depth_d32_view = VK_NULL_HANDLE;
    s->hudless = VK_NULL_HANDLE; s->hudless_alloc = NULL; s->hudless_view = VK_NULL_HANDLE;
    s->w = s->h = 0;
    s->frame_id = 0;
    s->has_cam = s->has_depth = s->has_hudless = s->hudless_locked = 0;
}

typedef struct {
    VkDevice dev;
    VmaAllocator vma;
    VkImage img[3];
    VmaAllocation alloc[3];
    VkImageView view[3];
    VkBuffer buf;
    VmaAllocation buf_alloc;
} DeferredFreeJob;

static void free_deferred_res(void *arg) {
    DeferredFreeJob *j = (DeferredFreeJob *)arg;
    if (!j) return;
    if (j->dev) {
        for (int i = 0; i < 3; i++) {
            if (j->view[i]) vkDestroyImageView(j->dev, j->view[i], NULL);
            if (j->img[i] && j->vma) vmaDestroyImage(j->vma, j->img[i], j->alloc[i]);
        }
        if (j->buf && j->vma) vmaDestroyBuffer(j->vma, j->buf, j->buf_alloc);
    }
    free(j);
}

static int ensure_slot_imgs_locked(const VkCtx *c, EngSlot *s, uint32_t w, uint32_t h, uint64_t fence) {
    if (s->depth_r32 && s->depth_d32 && s->hudless && s->w == w && s->h == h) return 1;
    if (s->depth_r32 || s->depth_d32 || s->hudless) {
        if (E.prev_slot == (int)(s - E.slots)) E.prev_slot = -1;
        DeferredFreeJob *j = (DeferredFreeJob *)calloc(1, sizeof *j);
        if (j) {
            j->dev = c->device;
            j->vma = c->vma;
            j->img[0] = s->depth_r32; j->alloc[0] = s->depth_r32_alloc; j->view[0] = s->depth_r32_view;
            j->img[1] = s->depth_d32; j->alloc[1] = s->depth_d32_alloc; j->view[1] = s->depth_d32_view;
            j->img[2] = s->hudless;   j->alloc[2] = s->hudless_alloc;   j->view[2] = s->hudless_view;
            vk_completion_add(fence, free_deferred_res, j);
            s->depth_r32 = VK_NULL_HANDLE; s->depth_r32_alloc = NULL; s->depth_r32_view = VK_NULL_HANDLE;
            s->depth_d32 = VK_NULL_HANDLE; s->depth_d32_alloc = NULL; s->depth_d32_view = VK_NULL_HANDLE;
            s->hudless = VK_NULL_HANDLE; s->hudless_alloc = NULL; s->hudless_view = VK_NULL_HANDLE;
            s->w = s->h = 0;
        } else {
            free_slot_imgs(c, s);
        }
    }
    VkImageUsageFlags r32u = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    VkImageUsageFlags d32u = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT |
                             VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    VkImageUsageFlags hlu  = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT |
                             VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    if (!make_img(c, w, h, VK_FORMAT_R32_SFLOAT, r32u, VK_IMAGE_ASPECT_COLOR_BIT, &s->depth_r32, &s->depth_r32_alloc, &s->depth_r32_view) ||
        !make_img(c, w, h, VK_FORMAT_D32_SFLOAT, d32u, VK_IMAGE_ASPECT_DEPTH_BIT, &s->depth_d32, &s->depth_d32_alloc, &s->depth_d32_view) ||
        !make_img(c, w, h, VK_FORMAT_R8G8B8A8_UNORM, hlu, VK_IMAGE_ASPECT_COLOR_BIT, &s->hudless, &s->hudless_alloc, &s->hudless_view)) {
        free_slot_imgs(c, s);
        return 0;
    }
    s->w = w;
    s->h = h;
    return 1;
}

static int ensure_depth_xfer_buf_locked(const VkCtx *c, uint32_t w, uint32_t h, uint64_t fence) {
    VkDeviceSize need = (VkDeviceSize)w * (VkDeviceSize)h * sizeof(float);
    const VkDeviceSize min_4k = (VkDeviceSize)3840 * 2160 * sizeof(float);
    if (need < min_4k) need = min_4k;
    if (E.depth_xfer_buf && E.depth_xfer_size >= need) return 1;
    if (E.depth_xfer_buf) {
        DeferredFreeJob *j = (DeferredFreeJob *)calloc(1, sizeof *j);
        if (j) {
            j->dev = c->device;
            j->vma = c->vma;
            j->buf = E.depth_xfer_buf;
            j->buf_alloc = E.depth_xfer_alloc;
            vk_completion_add(fence, free_deferred_res, j);
        } else {
            vmaDestroyBuffer(c->vma, E.depth_xfer_buf, E.depth_xfer_alloc);
        }
        E.depth_xfer_buf = VK_NULL_HANDLE;
        E.depth_xfer_alloc = NULL;
        E.depth_xfer_size = 0;
    }
    VkBufferCreateInfo bi = {
        .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = need,
        .usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
    };
    VmaAllocationCreateInfo ai = {.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE};
    if (vmaCreateBuffer(c->vma, &bi, &ai, &E.depth_xfer_buf, &E.depth_xfer_alloc, NULL) != VK_SUCCESS) return 0;
    E.depth_xfer_size = need;
    return 1;
}

static int ensure_graded_hl_locked(const VkCtx *c, uint32_t w, uint32_t h) {
    if (E.hl_f16 && E.hl_graded && E.hl_grad_w == w && E.hl_grad_h == h) return 1;
    if (E.hl_f16 || E.hl_graded) {
        vk_queue_lock();
        vkDeviceWaitIdle(c->device);
        vk_queue_unlock();
        if (E.hl_f16_view) vkDestroyImageView(c->device, E.hl_f16_view, NULL);
        if (E.hl_f16) vmaDestroyImage(c->vma, E.hl_f16, E.hl_f16_alloc);
        if (E.hl_graded_view) vkDestroyImageView(c->device, E.hl_graded_view, NULL);
        if (E.hl_graded) vmaDestroyImage(c->vma, E.hl_graded, E.hl_graded_alloc);
        E.hl_f16 = VK_NULL_HANDLE; E.hl_f16_alloc = NULL; E.hl_f16_view = VK_NULL_HANDLE;
        E.hl_graded = VK_NULL_HANDLE; E.hl_graded_alloc = NULL; E.hl_graded_view = VK_NULL_HANDLE;
        E.hl_grad_w = E.hl_grad_h = 0;
    }
    VkImageUsageFlags f16u = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    VkImageUsageFlags hlu  = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT |
                             VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    if (!make_img(c, w, h, VK_FORMAT_R16G16B16A16_SFLOAT, f16u, VK_IMAGE_ASPECT_COLOR_BIT,
                  &E.hl_f16, &E.hl_f16_alloc, &E.hl_f16_view) ||
        !make_img(c, w, h, VK_FORMAT_R8G8B8A8_UNORM, hlu, VK_IMAGE_ASPECT_COLOR_BIT,
                  &E.hl_graded, &E.hl_graded_alloc, &E.hl_graded_view)) {
        return 0;
    }
    E.hl_grad_w = w;
    E.hl_grad_h = h;
    return 1;
}

static int ensure_mv_out_locked(const VkCtx *c, uint32_t w, uint32_t h) {
    if (E.mv_img && E.mv_w == w && E.mv_h == h) return 1;
    if (E.mv_img) {
        vk_queue_lock();
        vkDeviceWaitIdle(c->device);
        vk_queue_unlock();
        if (E.mv_view) vkDestroyImageView(c->device, E.mv_view, NULL);
        vmaDestroyImage(c->vma, E.mv_img, E.mv_alloc);
        E.mv_img = VK_NULL_HANDLE; E.mv_alloc = NULL; E.mv_view = VK_NULL_HANDLE;
        E.mv_w = E.mv_h = 0;
    }
    VkImageUsageFlags mu = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    if (!make_img(c, w, h, VK_FORMAT_R16G16_SFLOAT, mu, VK_IMAGE_ASPECT_COLOR_BIT, &E.mv_img, &E.mv_alloc, &E.mv_view))
        return 0;
    E.mv_w = w;
    E.mv_h = h;
    return 1;
}

static int make_compute_pipe(const VkCtx *c, const VkDescriptorSetLayoutBinding *binds, uint32_t nbinds,
                             uint32_t pc_bytes, const uint32_t *spv, size_t spv_bytes,
                             VkDescriptorSetLayout *out_dsl, VkPipelineLayout *out_pl, VkPipeline *out_pipe) {
    VkDescriptorSetLayoutCreateInfo dci = {
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
        .flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT_KHR,
        .bindingCount = nbinds, .pBindings = binds,
    };
    if (vkCreateDescriptorSetLayout(c->device, &dci, NULL, out_dsl) != VK_SUCCESS) return 0;
    VkPushConstantRange pr = {VK_SHADER_STAGE_COMPUTE_BIT, 0, pc_bytes};
    VkPipelineLayoutCreateInfo li = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
        .setLayoutCount = 1, .pSetLayouts = out_dsl,
        .pushConstantRangeCount = pc_bytes ? 1u : 0u,
        .pPushConstantRanges = pc_bytes ? &pr : NULL,
    };
    if (vkCreatePipelineLayout(c->device, &li, NULL, out_pl) != VK_SUCCESS) return 0;
    VkShaderModuleCreateInfo mi = {.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, .codeSize = spv_bytes, .pCode = spv};
    VkShaderModule mod = VK_NULL_HANDLE;
    if (vkCreateShaderModule(c->device, &mi, NULL, &mod) != VK_SUCCESS) return 0;
    VkComputePipelineCreateInfo ci = {
        .sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO,
        .stage = {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                  .stage = VK_SHADER_STAGE_COMPUTE_BIT, .module = mod, .pName = "main"},
        .layout = *out_pl,
    };
    VkResult r = vkCreateComputePipelines(c->device, VK_NULL_HANDLE, 1, &ci, NULL, out_pipe);
    vkDestroyShaderModule(c->device, mod, NULL);
    return r == VK_SUCCESS;
}

static int init_pipelines_locked(const VkCtx *c) {
    if (E.tried) return E.ok;
    E.tried = 1;
    E.push = (PFN_vkCmdPushDescriptorSetKHR)vkGetDeviceProcAddr(c->device, "vkCmdPushDescriptorSetKHR");
    if (!E.push) {
        rt_log("engine_mv: disabled (no VK_KHR_push_descriptor)");
        return 0;
    }
    VkSamplerCreateInfo si_lin = {
        .sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
        .magFilter = VK_FILTER_LINEAR, .minFilter = VK_FILTER_LINEAR, .mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST,
        .addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
        .addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
        .addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
        .maxLod = 0.0f,
    };
    VkSamplerCreateInfo si_near = si_lin;
    si_near.magFilter = VK_FILTER_NEAREST;
    si_near.minFilter = VK_FILTER_NEAREST;
    if (vkCreateSampler(c->device, &si_lin, NULL, &E.sampler_lin) != VK_SUCCESS ||
        vkCreateSampler(c->device, &si_near, NULL, &E.sampler_near) != VK_SUCCESS) {
        rt_log("engine_mv: sampler creation failed");
        return 0;
    }

    // 1. engine_depth.comp
    VkDescriptorSetLayoutBinding db[3] = {
        {0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL},
        {1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL},
        {2, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL},
    };
    if (!make_compute_pipe(c, db, 3, 16, engine_depth_spv, sizeof engine_depth_spv, &E.d_dsl, &E.d_layout, &E.d_pipe)) {
        rt_log("engine_mv: engine_depth pipeline failed");
        return 0;
    }

    // 2. engine_mv.comp
    VkDescriptorSetLayoutBinding mvb[6] = {
        {0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL},
        {1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL},
        {2, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL},
        {3, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL},
        {4, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL},
        {5, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL},
    };
    if (!make_compute_pipe(c, mvb, 6, 0, engine_mv_spv, sizeof engine_mv_spv, &E.mv_dsl, &E.mv_layout, &E.mv_pipe)) {
        rt_log("engine_mv: engine_mv pipeline failed");
        return 0;
    }

    // 3. hud_composite.comp
    VkDescriptorSetLayoutBinding hcb[4] = {
        {0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL},
        {1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL},
        {2, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL},
        {3, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL},
    };
    if (!make_compute_pipe(c, hcb, 4, 16, hud_composite_spv, sizeof hud_composite_spv, &E.hc_dsl, &E.hc_layout, &E.hc_pipe)) {
        rt_log("engine_mv: hud_composite pipeline failed");
        return 0;
    }

    // Persistent mapped UBO ring for EngineMvUbo
    for (int i = 0; i < ENG_SLOTS; i++) {
        VkBufferCreateInfo bi = {
            .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
            .size = sizeof(EngineMvUbo),
            .usage = VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
        };
        VmaAllocationCreateInfo ai = {
            .usage = VMA_MEMORY_USAGE_AUTO,
            .flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT,
        };
        VmaAllocationInfo info;
        if (vmaCreateBuffer(c->vma, &bi, &ai, &E.ubo_buf[i], &E.ubo_alloc[i], &info) != VK_SUCCESS || !info.pMappedData) {
            rt_log("engine_mv: UBO ring creation failed");
            return 0;
        }
        E.ubo_map[i] = info.pMappedData;
    }

    rt_log("engine_mv: Tier 1 Native Engine Motion Vector + Real Depth + HUDLessColor pipeline ready");
    E.ok = 1;
    return 1;
}

typedef struct {
    VkDevice dev;
    VkImageView view;
} TempViewJob;

static void free_temp_view(void *arg) {
    TempViewJob *j = (TempViewJob *)arg;
    if (j) {
        if (j->dev && j->view) vkDestroyImageView(j->dev, j->view, NULL);
        free(j);
    }
}

// ---- Replay-thread pass-end capture ----

void vk_engine_mv_pass_end(VkExec *ex) {
    if (!ex || !ex->cb || !engine_mv_needed()) return;
    if (ex->pass_samples != 1 || ex->pass_layers != 1) return;
    if (ex->pass_w < 640 || ex->pass_h < 360) return;

    VkCtx *c = vk_ctx();
    if (!c || !c->device) return;
    ensure_mutex();

    const VkPipelineStageFlags2 ALL = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    const VkPipelineStageFlags2 CS  = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
    const VkPipelineStageFlags2 XF  = VK_PIPELINE_STAGE_2_TRANSFER_BIT;
    const VkAccessFlags2 RW = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT;

    // Case 1: Main 3D Scene Pass (G-Buffer with >= 3 color targets, OR HDR Deferred/Forward pass with R11G11B10F/RGBA16F)
    int is_gbuf = (ex->depth.image != VK_NULL_HANDLE && ex->pass_ncolor >= 3 && ex->pass_draws >= 4);
    int is_hdr  = (ex->depth.image != VK_NULL_HANDLE && ex->pass_ncolor == 1 && ex->pass_draws >= 1 &&
                   (ex->color[0].format == VK_FORMAT_B10G11R11_UFLOAT_PACK32 ||
                    ex->color[0].format == VK_FORMAT_R16G16B16A16_SFLOAT));
    if (is_gbuf || is_hdr) {
        // Try to parse Camelot camera UBO c5 (NVN user UBO slot c5 = index 5 - 3 = 2; VS stage 0 preferred, FS stage 1 fallback).
        EngCam cam = {0};
        int got_cam = 0;
        const p_bind_buf *cbs[2] = {&ex->ubo[0][2], &ex->ubo[1][2]};
        for (int k = 0; k < 2 && !got_cam; k++) {
            VkMemSpan ms;
            if (cbs[k]->addr && cbs[k]->size >= 256 && vk_mem_resolve(cbs[k]->addr, 256, &ms)) {
                const uint8_t *sb = vk_usnap_bytes(cbs[k]->addr, 256);
                float raw[64];
                memcpy(raw, sb ? (const void *)sb : (const void *)(uintptr_t)cbs[k]->addr, sizeof raw);
                uint32_t nmw = (uint32_t)(nvn_depth_minus_w() ? 1 : 0);
                uint32_t vpf = (uint32_t)(!nvn_viewport_y_negate() ? 1 : 0);
                if (parse_camelot_camera(raw, ex->pass_w, ex->pass_h, nmw, vpf, &cam)) {
                    got_cam = 1;
                }
            }
        }

        plat_mutex_lock(&E.mu);
        if (!init_pipelines_locked(c)) { plat_mutex_unlock(&E.mu); return; }
        EngSlot *s = &E.slots[E.pending_idx];
        // Update camera if parsed (overwrite if resolution changed or not yet captured this frame).
        if (got_cam) {
            if (s->w != ex->pass_w || s->h != ex->pass_h) {
                s->has_depth = 0;
                s->has_hudless = 0;
                s->hudless_locked = 0;
            }
            s->cam = cam;
            s->has_cam = 1;
        }
        // Snapshot depth whenever we have a valid camera for this resolution (including forward HDR pass so transparent
        // depth writes are included too, while strictly staying before post-processing / UI passes!).
        int do_depth = (s->has_cam && !s->has_hudless &&
                        (s->w == 0 || (s->w == ex->pass_w && s->h == ex->pass_h)) &&
                        ex->depth.width == ex->pass_w && ex->depth.height == ex->pass_h &&
                        (ex->depth.aspect & VK_IMAGE_ASPECT_DEPTH_BIT));
        if (do_depth && (!ensure_slot_imgs_locked(c, s, ex->pass_w, ex->pass_h, ex->fence) ||
                         !ensure_depth_xfer_buf_locked(c, ex->pass_w, ex->pass_h, ex->fence))) {
            do_depth = 0;
        }
        VkImage dst_r32 = do_depth ? s->depth_r32 : VK_NULL_HANDLE;
        VkImageView dst_r32_v = do_depth ? s->depth_r32_view : VK_NULL_HANDLE;
        VkImage dst_d32 = do_depth ? s->depth_d32 : VK_NULL_HANDLE;
        VkBuffer xfer_buf = do_depth ? E.depth_xfer_buf : VK_NULL_HANDLE;
        if (do_depth) s->has_depth = 1;
        plat_mutex_unlock(&E.mu);

        if (do_depth && dst_r32 && dst_d32 && xfer_buf) {
            VkImageViewCreateInfo dvi = {
                .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
                .image = ex->depth.image,
                .viewType = VK_IMAGE_VIEW_TYPE_2D,
                .format = ex->depth.format,
                .subresourceRange = {VK_IMAGE_ASPECT_DEPTH_BIT, ex->depth.level, 1, ex->depth.base_layer, 1},
            };
            VkImageView src_dv = VK_NULL_HANDLE;
            if (vkCreateImageView(c->device, &dvi, NULL, &src_dv) == VK_SUCCESS) {
                TempViewJob *tj = (TempViewJob *)malloc(sizeof *tj);
                if (tj) {
                    tj->dev = c->device;
                    tj->view = src_dv;
                    vk_completion_add(ex->fence, free_temp_view, tj);
                } else {
                    vkDestroyImageView(c->device, src_dv, NULL);
                    src_dv = VK_NULL_HANDLE;
                }
            }
            if (src_dv) {
                rec_drain();
                VkImageLayout src_lay = (ex->fbl_mask & (1u << 8))
                                            ? VK_IMAGE_LAYOUT_ATTACHMENT_FEEDBACK_LOOP_OPTIMAL_EXT
                                            : VK_IMAGE_LAYOUT_GENERAL;
                mem_barrier(ex->cb, ALL, VK_ACCESS_2_MEMORY_WRITE_BIT, CS, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
                img_barrier(ex->cb, dst_r32, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED,
                            VK_IMAGE_LAYOUT_GENERAL, ALL, RW, CS, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT);

                VkDescriptorImageInfo si = {E.sampler_near, src_dv, src_lay};
                VkDescriptorImageInfo oi = {VK_NULL_HANDLE, dst_r32_v, VK_IMAGE_LAYOUT_GENERAL};
                VkDescriptorBufferInfo bi = {xfer_buf, 0, (VkDeviceSize)ex->pass_w * ex->pass_h * sizeof(float)};
                VkWriteDescriptorSet wr[3] = {
                    {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstBinding = 0, .descriptorCount = 1,
                     .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .pImageInfo = &si},
                    {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstBinding = 1, .descriptorCount = 1,
                     .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, .pImageInfo = &oi},
                    {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstBinding = 2, .descriptorCount = 1,
                     .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .pBufferInfo = &bi},
                };
                struct { uint32_t w, h, invert, pad0; } pc = {ex->pass_w, ex->pass_h, 1u, 0u};
                vkCmdBindPipeline(ex->cb, VK_PIPELINE_BIND_POINT_COMPUTE, E.d_pipe);
                rec_push(E.push, ex->cb, VK_PIPELINE_BIND_POINT_COMPUTE, E.d_layout, 0, 3, wr);
                vkCmdPushConstants(ex->cb, E.d_layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof pc, &pc);
                vkCmdDispatch(ex->cb, (ex->pass_w + 15u) / 16u, (ex->pass_h + 15u) / 16u, 1);
                vk_exec_draw_invalidate_compute();

                // Copy packed reverse-Z floats from device-local buffer into D32_SFLOAT depth image.
                mem_barrier(ex->cb, CS, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT, XF, VK_ACCESS_2_TRANSFER_READ_BIT);
                img_barrier(ex->cb, dst_r32, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_GENERAL,
                            VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, CS, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
                            ALL, RW);
                img_barrier(ex->cb, dst_d32, VK_IMAGE_ASPECT_DEPTH_BIT, VK_IMAGE_LAYOUT_UNDEFINED,
                            VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, ALL, RW, XF, VK_ACCESS_2_TRANSFER_WRITE_BIT);
                VkBufferImageCopy bic = {
                    .bufferOffset = 0, .bufferRowLength = 0, .bufferImageHeight = 0,
                    .imageSubresource = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 0, 1},
                    .imageOffset = {0, 0, 0},
                    .imageExtent = {ex->pass_w, ex->pass_h, 1},
                };
                vkCmdCopyBufferToImage(ex->cb, xfer_buf, dst_d32, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &bic);
                img_barrier(ex->cb, dst_d32, VK_IMAGE_ASPECT_DEPTH_BIT, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                            VK_IMAGE_LAYOUT_GENERAL, XF, VK_ACCESS_2_TRANSFER_WRITE_BIT, ALL, RW);
                ex->recorded += 10;
            }
        }
        return;
    }

    // Case 2: Pre-HUD Post-Processing / FXAA Pass (HUDLessColor capture!)
    // Matches Tonemap (pass 0102, rgba8srgb) and locks on FXAA (pass 0103, rgba8 unorm) right before UI passes run.
    if (ex->depth.image == VK_NULL_HANDLE && ex->pass_ncolor == 1 && ex->pass_draws == 1 &&
        ex->color[0].image != VK_NULL_HANDLE &&
        (ex->color[0].format == VK_FORMAT_R8G8B8A8_UNORM || ex->color[0].format == VK_FORMAT_R8G8B8A8_SRGB)) {
        plat_mutex_lock(&E.mu);
        EngSlot *s = &E.slots[E.pending_idx];
        int do_hl = (E.ok && s->has_cam && s->has_depth && !s->hudless_locked &&
                     s->w == ex->pass_w && s->h == ex->pass_h &&
                     ex->color[0].width == ex->pass_w && ex->color[0].height == ex->pass_h &&
                     s->hudless != VK_NULL_HANDLE);
        VkImage dst_hl = do_hl ? s->hudless : VK_NULL_HANDLE;
        if (do_hl) {
            s->has_hudless = 1;
            // FXAA pass writes VK_FORMAT_R8G8B8A8_UNORM directly into the present swapchain target before any UI pass;
            // locking on UNORM keeps Tonemap (SRGB) as automatic fallback while preventing later passes from overwriting.
            if (ex->color[0].format == VK_FORMAT_R8G8B8A8_UNORM) s->hudless_locked = 1;
        }
        plat_mutex_unlock(&E.mu);

        if (do_hl && dst_hl) {
            rec_drain();
            int fbl0 = (ex->fbl_mask & 1u) != 0;
            VkImage src_img = ex->color[0].image;
            if (fbl0) {
                img_barrier(ex->cb, src_img, VK_IMAGE_ASPECT_COLOR_BIT,
                            VK_IMAGE_LAYOUT_ATTACHMENT_FEEDBACK_LOOP_OPTIMAL_EXT, VK_IMAGE_LAYOUT_GENERAL,
                            ALL, VK_ACCESS_2_MEMORY_WRITE_BIT, XF, VK_ACCESS_2_TRANSFER_READ_BIT);
            } else {
                mem_barrier(ex->cb, ALL, VK_ACCESS_2_MEMORY_WRITE_BIT, XF, VK_ACCESS_2_TRANSFER_READ_BIT);
            }
            img_barrier(ex->cb, dst_hl, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED,
                        VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, ALL, RW, XF, VK_ACCESS_2_TRANSFER_WRITE_BIT);
            VkImageCopy cp = {
                .srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, ex->color[0].level, ex->color[0].base_layer, 1},
                .dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
                .extent = {ex->pass_w, ex->pass_h, 1},
            };
            vkCmdCopyImage(ex->cb, src_img, VK_IMAGE_LAYOUT_GENERAL, dst_hl, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &cp);
            img_barrier(ex->cb, dst_hl, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, XF, VK_ACCESS_2_TRANSFER_WRITE_BIT, ALL, RW);
            if (fbl0) {
                img_barrier(ex->cb, src_img, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_GENERAL,
                            VK_IMAGE_LAYOUT_ATTACHMENT_FEEDBACK_LOOP_OPTIMAL_EXT, XF, VK_ACCESS_2_TRANSFER_READ_BIT,
                            ALL, RW);
            }
            ex->recorded += 4;
        }
    }
}

void vk_engine_mv_commit_frame(uint64_t frame) {
    if (!E.mu_init) return;
    plat_mutex_lock(&E.mu);
    EngSlot *s = &E.slots[E.pending_idx];
    if (s->has_cam && s->has_depth && s->has_hudless) {
        s->frame_id = frame;
        E.commit_seq++;
        E.pending_idx = (int)(E.commit_seq & (ENG_SLOTS - 1));
        EngSlot *nxt = &E.slots[E.pending_idx];
        nxt->frame_id = 0;
        nxt->has_cam = 0;
        nxt->has_depth = 0;
        nxt->has_hudless = 0;
        nxt->hudless_locked = 0;
    } else {
        // Non-3D frame (menu / VP9 cutscene): reset pending slot cleanly so stale half-data never leaks.
        s->frame_id = 0;
        s->has_cam = 0;
        s->has_depth = 0;
        s->has_hudless = 0;
        s->hudless_locked = 0;
    }
    plat_mutex_unlock(&E.mu);
}

// ---- Present-thread engine MV dispatch & HUD composite ----

static int detect_camera_cut(const EngCam *prev, const EngCam *cur) {
    if (!prev || !prev->valid || !cur || !cur->valid) return 1;
    float dx = cur->cam_pos[0] - prev->cam_pos[0];
    float dy = cur->cam_pos[1] - prev->cam_pos[1];
    float dz = cur->cam_pos[2] - prev->cam_pos[2];
    if (dx*dx + dy*dy + dz*dz > 64.0f) return 1;   // > 8m teleport / camera cut
    float fdot = cur->cam_fwd[0]*prev->cam_fwd[0] + cur->cam_fwd[1]*prev->cam_fwd[1] + cur->cam_fwd[2]*prev->cam_fwd[2];
    if (fdot < 0.85f) return 1;                    // > ~31 deg instantaneous snap
    if (fabsf(cur->fov - prev->fov) > 0.15f) return 1;
    if (cur->vp_flip != prev->vp_flip || cur->near_minus_w != prev->near_minus_w) return 1;
    return 0;
}

int vk_engine_mv_prepare(VkCommandBuffer cb, uint64_t frame, int dlss_hybrid, VkEngineMvFrame *out) {
    if (!cb || !out || !frame || !E.mu_init || !engine_mv_enabled()) return 0;
    VkCtx *c = vk_ctx();
    if (!c || !c->device) return 0;

    plat_mutex_lock(&E.mu);
    if (!E.ok) { plat_mutex_unlock(&E.mu); return 0; }

    // Reuse cached dispatch if another consumer (e.g. DLSS SR then AMD FSR-FG) already prepared this exact frame.
    if (E.cached_frame_id == frame && E.cached_out.mv != VK_NULL_HANDLE &&
        E.cached_dlss_hybrid == (dlss_hybrid ? 1 : 0)) {
        *out = E.cached_out;
        plat_mutex_unlock(&E.mu);
        return 1;
    }

    int cur_idx = -1;
    for (int i = 0; i < ENG_SLOTS; i++) {
        if (i == E.pending_idx) continue;
        if (E.slots[i].frame_id == frame && E.slots[i].has_cam && E.slots[i].has_depth && E.slots[i].has_hudless) {
            cur_idx = i;
            break;
        }
    }
    if (cur_idx < 0) {
        // Non-3D frame (2D menu / cutscene): invalidate history so resuming 3D gameplay triggers a clean reset!
        E.prev_slot = -1;
        E.prev_frame_id = 0;
        E.cached_frame_id = 0;
        plat_mutex_unlock(&E.mu);
        return 0;
    }

    EngSlot *cur = &E.slots[cur_idx];
    uint32_t w = cur->w, h = cur->h;
    if (!ensure_mv_out_locked(c, w, h)) {
        plat_mutex_unlock(&E.mu);
        return 0;
    }

    int prev_idx = E.prev_slot;
    int prev_ok = (prev_idx >= 0 && prev_idx != cur_idx && prev_idx != E.pending_idx &&
                   E.slots[prev_idx].has_cam && E.slots[prev_idx].has_depth && E.slots[prev_idx].has_hudless &&
                   E.slots[prev_idx].w == w && E.slots[prev_idx].h == h &&
                   E.prev_frame_id > 0 && frame > E.prev_frame_id && (frame - E.prev_frame_id) <= 2);

    int is_reset = (!prev_ok) || detect_camera_cut(&E.slots[prev_idx].cam, &cur->cam);
    EngSlot *prev = prev_ok ? &E.slots[prev_idx] : cur;

    double c2p_d[16], p2c_d[16];
    if (!is_reset) {
        mat4_mul_d(prev->cam.vp_rev, cur->cam.inv_vp_rev, c2p_d);
        mat4_mul_d(cur->cam.vp_rev, prev->cam.inv_vp_rev, p2c_d);
    } else {
        memset(c2p_d, 0, sizeof c2p_d);
        memset(p2c_d, 0, sizeof p2c_d);
        c2p_d[0] = c2p_d[5] = c2p_d[10] = c2p_d[15] = 1.0;
        p2c_d[0] = p2c_d[5] = p2c_d[10] = p2c_d[15] = 1.0;
    }

    uint32_t ubo_idx = E.present_seq & (ENG_SLOTS - 1);
    E.present_seq++;
    EngineMvUbo u;
    memset(&u, 0, sizeof u);
    for (int r = 0; r < 4; r++)
        for (int j = 0; j < 4; j++)
            u.c2p_row[r][j] = (float)c2p_d[r * 4 + j];
    u.width = w;
    u.height = h;
    u.mode = is_reset ? 1u : (dlss_hybrid ? 2u : 0u);
    u.vp_flip = cur->cam.vp_flip;
    u.proj_a = cur->cam.proj_a;
    u.proj_b = cur->cam.proj_b;
    u.flow_scale = (float)h / 1080.0f;
    memcpy(E.ubo_map[ubo_idx], &u, sizeof u);

    const VkPipelineStageFlags2 ALL = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    const VkPipelineStageFlags2 CS  = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
    const VkAccessFlags2 RW = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT;

    img_barrier(cb, E.mv_img, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL,
                ALL, RW, CS, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT);

    VkDescriptorImageInfo i_pcol = {E.sampler_lin, prev->hudless_view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkDescriptorImageInfo i_ccol = {E.sampler_lin, cur->hudless_view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkDescriptorImageInfo i_pdep = {E.sampler_near, prev->depth_r32_view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkDescriptorImageInfo i_cdep = {E.sampler_near, cur->depth_r32_view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkDescriptorImageInfo i_mv   = {VK_NULL_HANDLE, E.mv_view, VK_IMAGE_LAYOUT_GENERAL};
    VkDescriptorBufferInfo b_ubo = {E.ubo_buf[ubo_idx], 0, sizeof(EngineMvUbo)};
    VkWriteDescriptorSet wr[6] = {
        {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstBinding = 0, .descriptorCount = 1,
         .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .pImageInfo = &i_pcol},
        {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstBinding = 1, .descriptorCount = 1,
         .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .pImageInfo = &i_ccol},
        {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstBinding = 2, .descriptorCount = 1,
         .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .pImageInfo = &i_pdep},
        {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstBinding = 3, .descriptorCount = 1,
         .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .pImageInfo = &i_cdep},
        {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstBinding = 4, .descriptorCount = 1,
         .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, .pImageInfo = &i_mv},
        {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstBinding = 5, .descriptorCount = 1,
         .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, .pBufferInfo = &b_ubo},
    };
    vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, E.mv_pipe);
    rec_push(E.push, cb, VK_PIPELINE_BIND_POINT_COMPUTE, E.mv_layout, 0, 6, wr);
    vkCmdDispatch(cb, (w + 15u) / 16u, (h + 15u) / 16u, 1);

    img_barrier(cb, E.mv_img, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL,
                CS, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT, ALL, RW);

    // If custom color grading (brightness/contrast/saturation/gamma) is active, apply the exact same color_grade.comp
    // curve to cur->hudless so DLSS/FSR4/XeSS, HUDLessColor, and hud_composite.comp match present_color bit-for-bit.
    VkImage out_hl = cur->hudless;
    VkImageView out_hl_view = cur->hudless_view;
    if (cur->has_hudless && vk_color_adjusting() && ensure_graded_hl_locked(c, w, h)) {
        const VkPipelineStageFlags2 XF = VK_PIPELINE_STAGE_2_TRANSFER_BIT;
        img_barrier(cb, E.hl_f16, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL,
                    ALL, RW, CS, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT);
        if (vk_color_grade_view(cb, cur->hudless_view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, E.hl_f16_view, w, h)) {
            img_barrier(cb, E.hl_f16, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_GENERAL,
                        VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, CS, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
                        XF, VK_ACCESS_2_TRANSFER_READ_BIT);
            img_barrier(cb, E.hl_graded, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED,
                        VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, ALL, RW, XF, VK_ACCESS_2_TRANSFER_WRITE_BIT);
            VkImageBlit gb = {
                .srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
                .srcOffsets = {{0, 0, 0}, {(int32_t)w, (int32_t)h, 1}},
                .dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
                .dstOffsets = {{0, 0, 0}, {(int32_t)w, (int32_t)h, 1}},
            };
            vkCmdBlitImage(cb, E.hl_f16, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, E.hl_graded,
                           VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &gb, VK_FILTER_NEAREST);
            img_barrier(cb, E.hl_graded, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, XF, VK_ACCESS_2_TRANSFER_WRITE_BIT, ALL, RW);
            out_hl = E.hl_graded;
            out_hl_view = E.hl_graded_view;
        }
    }

    memset(out, 0, sizeof *out);
    out->frame_id = frame;
    out->w = w;
    out->h = h;
    out->depth_d32 = cur->depth_d32;
    out->depth_d32_view = cur->depth_d32_view;
    out->depth_r32 = cur->depth_r32;
    out->depth_r32_view = cur->depth_r32_view;
    out->mv = E.mv_img;
    out->mv_view = E.mv_view;
    out->hudless = out_hl;
    out->hudless_view = out_hl_view;
    out->has_hudless = cur->has_hudless;
    out->reset = is_reset;
    mat4_d_to_f(cur->cam.proj_rev, out->view_to_clip);
    mat4_d_to_f(cur->cam.inv_proj_rev, out->clip_to_view);
    mat4_d_to_f(c2p_d, out->clip_to_prev_clip);
    mat4_d_to_f(p2c_d, out->prev_clip_to_clip);
    memcpy(out->cam_pos, cur->cam.cam_pos, sizeof out->cam_pos);
    memcpy(out->cam_right, cur->cam.cam_right, sizeof out->cam_right);
    memcpy(out->cam_up, cur->cam.cam_up, sizeof out->cam_up);
    memcpy(out->cam_fwd, cur->cam.cam_fwd, sizeof out->cam_fwd);
    out->fov = cur->cam.fov;
    out->aspect = cur->cam.aspect;
    out->near_plane = cur->cam.near_plane;
    out->far_plane = cur->cam.far_plane;

    E.prev_slot = cur_idx;
    E.prev_frame_id = frame;
    E.cached_frame_id = frame;
    E.cached_dlss_hybrid = dlss_hybrid ? 1 : 0;
    E.cached_out = *out;
    E.active_frames++;

    if (E.active_frames == 1 || (E.active_frames % 600) == 0 || (engine_mv_debug() && (is_reset || (E.active_frames % 30) == 0))) {
        rt_log("engine_mv: Tier 1 Native Engine MVs active (%ux%u, frames=%llu, reset=%d, fov=%.1f deg, cam=(%.2f,%.2f,%.2f), hudless=%d)",
               w, h, (unsigned long long)E.active_frames, is_reset, out->fov * 57.29578f,
               out->cam_pos[0], out->cam_pos[1], out->cam_pos[2], out->has_hudless);
    }

    plat_mutex_unlock(&E.mu);
    return 1;
}

int vk_engine_mv_composite_hud(VkCommandBuffer cb, VkImageView sr_view, VkImageView game_final_view,
                               VkImageView game_hudless_view, VkImageView out_view, uint32_t out_w, uint32_t out_h) {
    if (!cb || !sr_view || !game_final_view || !game_hudless_view || !out_view || !E.ok) return 0;
    VkDescriptorImageInfo i0 = {E.sampler_lin, sr_view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkDescriptorImageInfo i1 = {E.sampler_lin, game_final_view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkDescriptorImageInfo i2 = {E.sampler_lin, game_hudless_view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkDescriptorImageInfo i3 = {VK_NULL_HANDLE, out_view, VK_IMAGE_LAYOUT_GENERAL};
    VkWriteDescriptorSet wr[4] = {
        {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstBinding = 0, .descriptorCount = 1,
         .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .pImageInfo = &i0},
        {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstBinding = 1, .descriptorCount = 1,
         .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .pImageInfo = &i1},
        {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstBinding = 2, .descriptorCount = 1,
         .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .pImageInfo = &i2},
        {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstBinding = 3, .descriptorCount = 1,
         .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, .pImageInfo = &i3},
    };
    struct { uint32_t w, h, p0, p1; } pc = {out_w, out_h, 0u, 0u};
    vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, E.hc_pipe);
    rec_push(E.push, cb, VK_PIPELINE_BIND_POINT_COMPUTE, E.hc_layout, 0, 4, wr);
    vkCmdPushConstants(cb, E.hc_layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof pc, &pc);
    vkCmdDispatch(cb, (out_w + 15u) / 16u, (out_h + 15u) / 16u, 1);
    return 1;
}

void vk_engine_mv_set_upscaled_hudless(uint64_t frame, VkImage img, VkImageView view, uint32_t w, uint32_t h) {
    if (!E.mu_init) return;
    plat_mutex_lock(&E.mu);
    E.up_hl_frame = frame;
    E.up_hl_img = img;
    E.up_hl_view = view;
    E.up_hl_w = w;
    E.up_hl_h = h;
    plat_mutex_unlock(&E.mu);
}

int vk_engine_mv_get_upscaled_hudless(uint64_t frame, VkImage *out_img, VkImageView *out_view,
                                      uint32_t *out_w, uint32_t *out_h) {
    if (!E.mu_init || !frame) return 0;
    plat_mutex_lock(&E.mu);
    int ok = (E.up_hl_frame == frame && E.up_hl_img != VK_NULL_HANDLE && E.up_hl_w > 0 && E.up_hl_h > 0);
    if (ok) {
        if (out_img) *out_img = E.up_hl_img;
        if (out_view) *out_view = E.up_hl_view;
        if (out_w) *out_w = E.up_hl_w;
        if (out_h) *out_h = E.up_hl_h;
    }
    plat_mutex_unlock(&E.mu);
    return ok;
}

void vk_engine_mv_shutdown(VkCtx *c) {
    if (!c || !c->device || !E.mu_init) return;
    plat_mutex_lock(&E.mu);
    for (int i = 0; i < ENG_SLOTS; i++) {
        free_slot_imgs(c, &E.slots[i]);
        if (E.ubo_buf[i]) vmaDestroyBuffer(c->vma, E.ubo_buf[i], E.ubo_alloc[i]);
        E.ubo_buf[i] = VK_NULL_HANDLE; E.ubo_alloc[i] = NULL; E.ubo_map[i] = NULL;
    }
    if (E.depth_xfer_buf) vmaDestroyBuffer(c->vma, E.depth_xfer_buf, E.depth_xfer_alloc);
    if (E.mv_view) vkDestroyImageView(c->device, E.mv_view, NULL);
    if (E.mv_img) vmaDestroyImage(c->vma, E.mv_img, E.mv_alloc);
    if (E.hl_f16_view) vkDestroyImageView(c->device, E.hl_f16_view, NULL);
    if (E.hl_f16) vmaDestroyImage(c->vma, E.hl_f16, E.hl_f16_alloc);
    if (E.hl_graded_view) vkDestroyImageView(c->device, E.hl_graded_view, NULL);
    if (E.hl_graded) vmaDestroyImage(c->vma, E.hl_graded, E.hl_graded_alloc);
    if (E.d_pipe) vkDestroyPipeline(c->device, E.d_pipe, NULL);
    if (E.d_layout) vkDestroyPipelineLayout(c->device, E.d_layout, NULL);
    if (E.d_dsl) vkDestroyDescriptorSetLayout(c->device, E.d_dsl, NULL);
    if (E.mv_pipe) vkDestroyPipeline(c->device, E.mv_pipe, NULL);
    if (E.mv_layout) vkDestroyPipelineLayout(c->device, E.mv_layout, NULL);
    if (E.mv_dsl) vkDestroyDescriptorSetLayout(c->device, E.mv_dsl, NULL);
    if (E.hc_pipe) vkDestroyPipeline(c->device, E.hc_pipe, NULL);
    if (E.hc_layout) vkDestroyPipelineLayout(c->device, E.hc_layout, NULL);
    if (E.hc_dsl) vkDestroyDescriptorSetLayout(c->device, E.hc_dsl, NULL);
    if (E.sampler_lin) vkDestroySampler(c->device, E.sampler_lin, NULL);
    if (E.sampler_near) vkDestroySampler(c->device, E.sampler_near, NULL);
    E.depth_xfer_buf = VK_NULL_HANDLE; E.depth_xfer_alloc = NULL; E.depth_xfer_size = 0;
    E.mv_img = VK_NULL_HANDLE; E.mv_alloc = NULL; E.mv_view = VK_NULL_HANDLE; E.mv_w = E.mv_h = 0;
    E.hl_f16 = VK_NULL_HANDLE; E.hl_f16_alloc = NULL; E.hl_f16_view = VK_NULL_HANDLE;
    E.hl_graded = VK_NULL_HANDLE; E.hl_graded_alloc = NULL; E.hl_graded_view = VK_NULL_HANDLE;
    E.hl_grad_w = E.hl_grad_h = 0;
    E.d_pipe = VK_NULL_HANDLE; E.d_layout = VK_NULL_HANDLE; E.d_dsl = VK_NULL_HANDLE;
    E.mv_pipe = VK_NULL_HANDLE; E.mv_layout = VK_NULL_HANDLE; E.mv_dsl = VK_NULL_HANDLE;
    E.hc_pipe = VK_NULL_HANDLE; E.hc_layout = VK_NULL_HANDLE; E.hc_dsl = VK_NULL_HANDLE;
    E.sampler_lin = VK_NULL_HANDLE; E.sampler_near = VK_NULL_HANDLE;
    E.ok = E.tried = 0;
    E.prev_slot = -1;
    E.cached_frame_id = 0;
    plat_mutex_unlock(&E.mu);
}
