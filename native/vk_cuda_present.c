// Pelagic Native Zero-Copy CUDA <-> Vulkan Wayland Presenter + CUDA Green Contexts
//
// Provides:
//   1. Native Wayland/X11 window via GLFW3 + Vulkan 1.2 swapchain
//   2. Zero-copy VRAM framebuffer shared between Vulkan (`VK_KHR_external_memory_fd`)
//      and CUDA (`cuImportExternalMemory` + `cuExternalMemoryGetMappedBuffer`)
//   3. Zero-copy GPU-to-GPU synchronization via external binary semaphores
//      (`VK_KHR_external_semaphore_fd` <-> `cuImportExternalSemaphore`)
//   4. Hardware SM partitioning via CUDA 13 Green Contexts (`cuDevSmResourceSplitByCount`
//      + `cuGreenCtxCreate` + `cuGreenCtxStreamCreate`): dedicated SM partition for
//      simulation + dedicated SM partition for 120 FPS PTX compute-rendering!

#define GLFW_INCLUDE_VULKAN
#include <GLFW/glfw3.h>
#include <vulkan/vulkan.h>
#include <cuda.h>

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "pelagic_tree.h"

#define MAX_SWAP_IMAGES 8

typedef struct PelagicPresenter {
    GLFWwindow* window;
    uint32_t width;
    uint32_t height;
    int headless;
    int is_bgra;

    // Vulkan state
    VkInstance instance;
    VkSurfaceKHR surface;
    VkPhysicalDevice phys_dev;
    VkDevice device;
    uint32_t queue_family;
    VkQueue queue;
    VkSwapchainKHR swapchain;
    VkFormat swap_format;
    uint32_t swap_count;
    VkImage swap_images[MAX_SWAP_IMAGES];
    VkCommandPool cmd_pool;
    VkCommandBuffer cmd_bufs[MAX_SWAP_IMAGES];
    VkFence in_flight[MAX_SWAP_IMAGES];
    VkSemaphore img_avail_sem;
    VkSemaphore render_done_sem;

    // Zero-copy shared VRAM framebuffer (Vulkan -> CUDA)
    VkBuffer fb_buf;
    VkDeviceMemory fb_mem;
    size_t fb_bytes;
    int fb_fd;
    CUexternalMemory cu_ext_mem;
    CUdeviceptr cu_fb_dptr;

    // Zero-copy external semaphores (CUDA <-> Vulkan)
    VkSemaphore vk_cu_done_sem;   // signaled by CUDA when PTX render finishes
    VkSemaphore vk_copy_done_sem; // signaled by Vulkan when copy-to-swapchain finishes
    CUexternalSemaphore cu_done_sem;
    CUexternalSemaphore cu_copy_done_sem;
    int first_frame;

    // CUDA Green Contexts / Streams (backed by Device Primary Context!)
    CUdevice cu_dev;
    CUcontext primary_ctx;
    CUgreenCtx sim_gctx;
    CUgreenCtx render_gctx;
    CUstream sim_stream;
    CUstream render_stream;
    int green_ctx_active;
    uint32_t sim_sms;
    uint32_t render_sms;

    // Input & window resize state
    uint32_t key_edges;     // bitmask of newly-pressed primary keys
    uint32_t key_held;      // bitmask of held primary keys
    uint32_t key_edges_ext; // bitmask of newly-pressed extended keys
    uint32_t key_held_ext;  // bitmask of held extended keys
    double mouse_x;
    double mouse_y;
    double prev_mouse_x;
    double prev_mouse_y;
    double mouse_dx;
    double mouse_dy;
    double scroll_dy;
    uint32_t mouse_buttons;
    uint32_t prev_mouse_buttons;
    uint32_t mouse_click_edges;
    uint32_t mouse_release_edges;
    int should_close;
    int is_fullscreen;
    int saved_wx, saved_wy, saved_ww, saved_wh;
    int resize_pending;
    int did_resize;
    int vsync_mode;       // 0 = FIFO (VSync smooth), 1 = MAILBOX (low-latency), 2 = IMMEDIATE
    VkColorSpaceKHR swap_color_space;

    // Custom GLFW tool cursors
    GLFWcursor* cursor_arrow;
    GLFWcursor* cursor_hand;
    GLFWcursor* cursor_crosshair;
    GLFWcursor* cursor_hresize;
    int32_t cursor_mode;  // 0 = arrow, 1 = hand/pan, 2 = crosshair/brush, 3 = hresize
} PelagicPresenter;

// Primary key bits exposed to Glorious (bits 0..30 preserved for ABI compatibility)
enum {
    KEY_BIT_SPACE     = 1u << 0,
    KEY_BIT_UP        = 1u << 1,  // Speed up (Up / = / Numpad +)
    KEY_BIT_DOWN      = 1u << 2,  // Speed down (Down / - / Numpad -)
    KEY_BIT_LEFT      = 1u << 3,
    KEY_BIT_RIGHT     = 1u << 4,
    KEY_BIT_V         = 1u << 5,
    KEY_BIT_M         = 1u << 6,
    KEY_BIT_T         = 1u << 7,
    KEY_BIT_R         = 1u << 8,
    KEY_BIT_S         = 1u << 9,  // Screenshot (F12 / PrintScreen; S moved to KEY_EXT_S)
    KEY_BIT_ESC       = 1u << 10,
    KEY_BIT_H         = 1u << 11, // Help menu (H / F1 / /)
    KEY_BIT_P         = 1u << 12, // Plasticity toggle
    KEY_BIT_F5        = 1u << 13, // Save snapshot bookmark
    KEY_BIT_F9        = 1u << 14, // Rewind snapshot (F9 / Backspace)
    KEY_BIT_F10       = 1u << 15, // Step forward snapshot
    KEY_BIT_LBRACK    = 1u << 16, // Lower upkeep tax
    KEY_BIT_RBRACK    = 1u << 17, // Raise upkeep tax
    KEY_BIT_HOME      = 1u << 18, // Reset camera zoom/pan
    KEY_BIT_I         = 1u << 19, // Toggle inspector / clear selection
    KEY_BIT_1         = 1u << 20, // God Tool 1: Inspect / Follow
    KEY_BIT_2         = 1u << 21, // God Tool 2: Stir Fluid
    KEY_BIT_3         = 1u << 22, // God Tool 3: Brush Algae
    KEY_BIT_4         = 1u << 23, // God Tool 4: Drop Meat/Blood
    KEY_BIT_5         = 1u << 24, // God Tool 5: Spawn / Nudge
    KEY_BIT_F         = 1u << 25, // Toggle smooth Follow-Cam
    KEY_BIT_G         = 1u << 26, // Toggle Live Evolution Charts
    KEY_BIT_TAB       = 1u << 27, // Pure Aquarium Mode (hide UI)
    KEY_BIT_F11       = 1u << 28, // Fullscreen toggle
    KEY_BIT_L         = 1u << 29, // Toggle Lab Settings & Physics Drawer
    KEY_BIT_Y         = 1u << 30  // Toggle Phylogenetic Tree of Life Modal
};

// Extended key bits exposed via pelagic_key_edges_ext() / pelagic_key_held_ext()
enum {
    KEY_EXT_W         = 1u << 0,  // Pan up (W)
    KEY_EXT_A         = 1u << 1,  // Pan left (A)
    KEY_EXT_S         = 1u << 2,  // Pan down (S)
    KEY_EXT_D         = 1u << 3,  // Pan right (D)
    KEY_EXT_6         = 1u << 4,  // God Tool 6: Sculpt
    KEY_EXT_7         = 1u << 5,  // God Tool 7: Mutagen
    KEY_EXT_8         = 1u << 6,  // God Tool 8: Grab
    KEY_EXT_B         = 1u << 7,  // Designer / Zoo modal
    KEY_EXT_O         = 1u << 8,  // Runs / Milestones modal
    KEY_EXT_N         = 1u << 9,  // Minimap toggle
    KEY_EXT_F12       = 1u << 10, // Screenshot (F12 / PrintScreen)
    KEY_EXT_Q         = 1u << 11, // Q
    KEY_EXT_E         = 1u << 12  // E
};

static PelagicPresenter g_pres;

static void glfw_error_cb(int code, const char* desc) {
    fprintf(stderr, "[pelagic] GLFW error %d: %s\n", code, desc ? desc : "(null)");
}

static void monitor_cb(GLFWmonitor* monitor, int event) {
    (void)monitor;
    if (event == GLFW_CONNECTED || event == GLFW_DISCONNECTED) {
        g_pres.resize_pending = 1;
    }
}

static void window_focus_cb(GLFWwindow* win, int focused) {
    (void)win;
    if (!focused) {
        g_pres.key_held = 0;
        g_pres.key_held_ext = 0;
    }
}

static void scroll_cb(GLFWwindow* win, double dx, double dy) {
    (void)win; (void)dx;
    g_pres.scroll_dy += dy;
}

static void fb_size_cb(GLFWwindow* win, int w, int h) {
    (void)win;
    if (w > 0 && h > 0) g_pres.resize_pending = 1;
}

static uint32_t map_glfw_key(int key) {
    switch (key) {
        case GLFW_KEY_SPACE:         return KEY_BIT_SPACE;
        case GLFW_KEY_UP:
        case GLFW_KEY_EQUAL:
        case GLFW_KEY_KP_ADD:        return KEY_BIT_UP;
        case GLFW_KEY_DOWN:
        case GLFW_KEY_MINUS:
        case GLFW_KEY_KP_SUBTRACT:   return KEY_BIT_DOWN;
        case GLFW_KEY_LEFT:          return KEY_BIT_LEFT;
        case GLFW_KEY_RIGHT:         return KEY_BIT_RIGHT;
        case GLFW_KEY_V:             return KEY_BIT_V;
        case GLFW_KEY_M:             return KEY_BIT_M;
        case GLFW_KEY_T:             return KEY_BIT_T;
        case GLFW_KEY_R:             return KEY_BIT_R;
        case GLFW_KEY_F12:
        case GLFW_KEY_PRINT_SCREEN:  return KEY_BIT_S;
        case GLFW_KEY_ESCAPE:        return KEY_BIT_ESC;
        case GLFW_KEY_H:
        case GLFW_KEY_F1:
        case GLFW_KEY_SLASH:         return KEY_BIT_H;
        case GLFW_KEY_P:             return KEY_BIT_P;
        case GLFW_KEY_F5:            return KEY_BIT_F5;
        case GLFW_KEY_F9:
        case GLFW_KEY_BACKSPACE:     return KEY_BIT_F9;
        case GLFW_KEY_F10:           return KEY_BIT_F10;
        case GLFW_KEY_LEFT_BRACKET:  return KEY_BIT_LBRACK;
        case GLFW_KEY_RIGHT_BRACKET: return KEY_BIT_RBRACK;
        case GLFW_KEY_HOME:
        case GLFW_KEY_0:             return KEY_BIT_HOME;
        case GLFW_KEY_I:             return KEY_BIT_I;
        case GLFW_KEY_1:             return KEY_BIT_1;
        case GLFW_KEY_2:             return KEY_BIT_2;
        case GLFW_KEY_3:             return KEY_BIT_3;
        case GLFW_KEY_4:             return KEY_BIT_4;
        case GLFW_KEY_5:             return KEY_BIT_5;
        case GLFW_KEY_F:             return KEY_BIT_F;
        case GLFW_KEY_G:             return KEY_BIT_G;
        case GLFW_KEY_TAB:
        case GLFW_KEY_U:             return KEY_BIT_TAB;
        case GLFW_KEY_F11:           return KEY_BIT_F11;
        case GLFW_KEY_L:             return KEY_BIT_L;
        case GLFW_KEY_Y:             return KEY_BIT_Y;
        default:                     return 0;
    }
}

static uint32_t map_glfw_key_ext(int key) {
    switch (key) {
        case GLFW_KEY_W:             return KEY_EXT_W;
        case GLFW_KEY_A:             return KEY_EXT_A;
        case GLFW_KEY_S:             return KEY_EXT_S;
        case GLFW_KEY_D:             return KEY_EXT_D;
        case GLFW_KEY_6:             return KEY_EXT_6;
        case GLFW_KEY_7:             return KEY_EXT_7;
        case GLFW_KEY_8:             return KEY_EXT_8;
        case GLFW_KEY_B:             return KEY_EXT_B;
        case GLFW_KEY_O:             return KEY_EXT_O;
        case GLFW_KEY_N:             return KEY_EXT_N;
        case GLFW_KEY_F12:
        case GLFW_KEY_PRINT_SCREEN:  return KEY_EXT_F12;
        case GLFW_KEY_Q:             return KEY_EXT_Q;
        case GLFW_KEY_E:             return KEY_EXT_E;
        default:                     return 0;
    }
}

static void key_cb(GLFWwindow* win, int key, int scancode, int action, int mods) {
    (void)win; (void)scancode; (void)mods;
    uint32_t bit = map_glfw_key(key);
    if (bit) {
        if (action == GLFW_PRESS) {
            g_pres.key_edges |= bit;
            g_pres.key_held |= bit;
        } else if (action == GLFW_RELEASE) {
            g_pres.key_held &= ~bit;
        }
    }
    uint32_t ext_bit = map_glfw_key_ext(key);
    if (ext_bit) {
        if (action == GLFW_PRESS) {
            g_pres.key_edges_ext |= ext_bit;
            g_pres.key_held_ext |= ext_bit;
        } else if (action == GLFW_RELEASE) {
            g_pres.key_held_ext &= ~ext_bit;
        }
    }
}

static uint32_t find_mem_type(VkPhysicalDevice pd, uint32_t bits, VkMemoryPropertyFlags props) {
    VkPhysicalDeviceMemoryProperties mp;
    vkGetPhysicalDeviceMemoryProperties(pd, &mp);
    for (uint32_t i = 0; i < mp.memoryTypeCount; i++) {
        if ((bits & (1u << i)) && ((mp.memoryTypes[i].propertyFlags & props) == props)) {
            return i;
        }
    }
    return UINT32_MAX;
}

static int init_green_contexts(CUdevice dev) {
    g_pres.cu_dev = dev;
    g_pres.green_ctx_active = 0;
    g_pres.sim_sms = 0;
    g_pres.render_sms = 0;

    CUdevResource all_sm;
    memset(&all_sm, 0, sizeof(all_sm));
    CUresult rc = cuDeviceGetDevResource(dev, &all_sm, CU_DEV_RESOURCE_TYPE_SM);
    if (rc == CUDA_SUCCESS && all_sm.sm.smCount >= 16) {
        // Reserve a small dedicated SM partition (e.g. 4 or 8 SMs) for 120 FPS PTX rendering
        // and give the remaining 60+ SMs to the persistent evolution megakernel!
        CUdevResource render_res;
        CUdevResource sim_res;
        memset(&render_res, 0, sizeof(render_res));
        memset(&sim_res, 0, sizeof(sim_res));
        unsigned int nb = 1;
        // 60 tiles -> give 60 SMs to sim and 8 SMs to render on 68-SM RTX 3080 (2x 4K/dual-4K FPS for free!)
        unsigned int req_render_sms = (all_sm.sm.smCount >= 68) ? 8 : 4;
        rc = cuDevSmResourceSplitByCount(&render_res, &nb, &all_sm, &sim_res, 0, req_render_sms);
        if (rc == CUDA_SUCCESS && nb == 1 && sim_res.sm.smCount >= 8) {
            CUdevResourceDesc sim_desc = NULL, ren_desc = NULL;
            if (cuDevResourceGenerateDesc(&sim_desc, &sim_res, 1) == CUDA_SUCCESS &&
                cuDevResourceGenerateDesc(&ren_desc, &render_res, 1) == CUDA_SUCCESS) {
                if (cuGreenCtxCreate(&g_pres.sim_gctx, sim_desc, dev, CU_GREEN_CTX_DEFAULT_STREAM) == CUDA_SUCCESS &&
                    cuGreenCtxCreate(&g_pres.render_gctx, ren_desc, dev, CU_GREEN_CTX_DEFAULT_STREAM) == CUDA_SUCCESS) {
                    if (cuGreenCtxStreamCreate(&g_pres.sim_stream, g_pres.sim_gctx, CU_STREAM_NON_BLOCKING, 0) == CUDA_SUCCESS &&
                        cuGreenCtxStreamCreate(&g_pres.render_stream, g_pres.render_gctx, CU_STREAM_NON_BLOCKING, -1) == CUDA_SUCCESS) {
                        g_pres.green_ctx_active = 1;
                        g_pres.sim_sms = sim_res.sm.smCount;
                        g_pres.render_sms = render_res.sm.smCount;
                        fprintf(stderr, "[pelagic] CUDA Green Contexts ACTIVE: sim=%u SMs, render=%u SMs (total %u SMs)\n",
                                g_pres.sim_sms, g_pres.render_sms, all_sm.sm.smCount);
                        return 0;
                    }
                }
            }
        }
    }

    // Graceful fallback: two non-blocking async CUDA streams (high priority for render)
    if (cuStreamCreate(&g_pres.sim_stream, CU_STREAM_NON_BLOCKING) != CUDA_SUCCESS) return -1;
    if (cuStreamCreate(&g_pres.render_stream, CU_STREAM_NON_BLOCKING) != CUDA_SUCCESS) return -2;
    fprintf(stderr, "[pelagic] CUDA Async Streams fallback active (Green Contexts unavailable)\n");
    return 0;
}

static int create_export_sem(VkDevice dev, PFN_vkGetSemaphoreFdKHR pfn_get_fd,
                             VkSemaphore* out_vk, CUexternalSemaphore* out_cu) {
    VkExportSemaphoreCreateInfo esci = {
        .sType = VK_STRUCTURE_TYPE_EXPORT_SEMAPHORE_CREATE_INFO,
        .handleTypes = VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_OPAQUE_FD_BIT
    };
    VkSemaphoreCreateInfo sci = {
        .sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO,
        .pNext = &esci
    };
    if (vkCreateSemaphore(dev, &sci, NULL, out_vk) != VK_SUCCESS) return -1;

    VkSemaphoreGetFdInfoKHR gfi = {
        .sType = VK_STRUCTURE_TYPE_SEMAPHORE_GET_FD_INFO_KHR,
        .semaphore = *out_vk,
        .handleType = VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_OPAQUE_FD_BIT
    };
    int fd = -1;
    if (pfn_get_fd(dev, &gfi, &fd) != VK_SUCCESS || fd < 0) return -2;

    CUDA_EXTERNAL_SEMAPHORE_HANDLE_DESC desc;
    memset(&desc, 0, sizeof(desc));
    desc.type = CU_EXTERNAL_SEMAPHORE_HANDLE_TYPE_OPAQUE_FD;
    desc.handle.fd = fd;
    if (cuImportExternalSemaphore(out_cu, &desc) != CUDA_SUCCESS) {
        close(fd);
        return -3;
    }
    return 0;
}

static void pelagic_destroy_swapchain_internal(void) {
    if (!g_pres.device) return;
    if (g_pres.render_stream) cuStreamSynchronize(g_pres.render_stream);
    if (g_pres.sim_stream) cuStreamSynchronize(g_pres.sim_stream);
    vkDeviceWaitIdle(g_pres.device);
    if (g_pres.cu_fb_dptr) {
        cuMemFree(g_pres.cu_fb_dptr);
        g_pres.cu_fb_dptr = 0;
    }
    if (g_pres.cu_ext_mem) {
        cuDestroyExternalMemory(g_pres.cu_ext_mem);
        g_pres.cu_ext_mem = NULL;
    }
    if (g_pres.cu_done_sem) { cuDestroyExternalSemaphore(g_pres.cu_done_sem); g_pres.cu_done_sem = NULL; }
    if (g_pres.cu_copy_done_sem) { cuDestroyExternalSemaphore(g_pres.cu_copy_done_sem); g_pres.cu_copy_done_sem = NULL; }
    if (g_pres.vk_cu_done_sem) { vkDestroySemaphore(g_pres.device, g_pres.vk_cu_done_sem, NULL); g_pres.vk_cu_done_sem = VK_NULL_HANDLE; }
    if (g_pres.vk_copy_done_sem) { vkDestroySemaphore(g_pres.device, g_pres.vk_copy_done_sem, NULL); g_pres.vk_copy_done_sem = VK_NULL_HANDLE; }
    if (g_pres.img_avail_sem) { vkDestroySemaphore(g_pres.device, g_pres.img_avail_sem, NULL); g_pres.img_avail_sem = VK_NULL_HANDLE; }
    if (g_pres.render_done_sem) { vkDestroySemaphore(g_pres.device, g_pres.render_done_sem, NULL); g_pres.render_done_sem = VK_NULL_HANDLE; }
    if (g_pres.fb_buf) { vkDestroyBuffer(g_pres.device, g_pres.fb_buf, NULL); g_pres.fb_buf = VK_NULL_HANDLE; }
    if (g_pres.fb_mem) { vkFreeMemory(g_pres.device, g_pres.fb_mem, NULL); g_pres.fb_mem = VK_NULL_HANDLE; }
    g_pres.fb_fd = -1;
    for (uint32_t i = 0; i < g_pres.swap_count; i++) {
        if (g_pres.in_flight[i]) {
            vkDestroyFence(g_pres.device, g_pres.in_flight[i], NULL);
            g_pres.in_flight[i] = VK_NULL_HANDLE;
        }
    }
    if (g_pres.cmd_pool && g_pres.swap_count > 0) {
        vkFreeCommandBuffers(g_pres.device, g_pres.cmd_pool, g_pres.swap_count, g_pres.cmd_bufs);
    }
    g_pres.swap_count = 0;
    if (g_pres.swapchain) {
        vkDestroySwapchainKHR(g_pres.device, g_pres.swapchain, NULL);
        g_pres.swapchain = VK_NULL_HANDLE;
    }
}

static int pelagic_recreate_swapchain_internal(uint32_t req_w, uint32_t req_h) {
    VkSurfaceCapabilitiesKHR caps;
    if (vkGetPhysicalDeviceSurfaceCapabilitiesKHR(g_pres.phys_dev, g_pres.surface, &caps) != VK_SUCCESS) {
        return -27;
    }
    if (caps.maxImageExtent.width == 0 || caps.maxImageExtent.height == 0) {
        return -27;
    }

    pelagic_destroy_swapchain_internal();

    uint32_t img_count = caps.minImageCount + 1;
    if (caps.maxImageCount > 0 && img_count > caps.maxImageCount) img_count = caps.maxImageCount;
    if (img_count > MAX_SWAP_IMAGES) img_count = MAX_SWAP_IMAGES;

    uint32_t pm_count = 0;
    vkGetPhysicalDeviceSurfacePresentModesKHR(g_pres.phys_dev, g_pres.surface, &pm_count, NULL);
    VkPresentModeKHR pms[16];
    if (pm_count > 16) pm_count = 16;
    vkGetPhysicalDeviceSurfacePresentModesKHR(g_pres.phys_dev, g_pres.surface, &pm_count, pms);

    VkPresentModeKHR chosen_pm = VK_PRESENT_MODE_FIFO_KHR; // vsync_mode == 0 (rock-solid VSync)
    if (g_pres.vsync_mode == 1) {
        for (uint32_t i = 0; i < pm_count; i++) {
            if (pms[i] == VK_PRESENT_MODE_MAILBOX_KHR) { chosen_pm = VK_PRESENT_MODE_MAILBOX_KHR; break; }
        }
    } else if (g_pres.vsync_mode == 2) {
        for (uint32_t i = 0; i < pm_count; i++) {
            if (pms[i] == VK_PRESENT_MODE_IMMEDIATE_KHR) { chosen_pm = VK_PRESENT_MODE_IMMEDIATE_KHR; break; }
        }
    }

    VkExtent2D extent = { req_w, req_h };
    if (caps.currentExtent.width != UINT32_MAX && caps.currentExtent.width > 0 && caps.currentExtent.height > 0) {
        extent = caps.currentExtent;
    } else {
        if (extent.width < caps.minImageExtent.width) extent.width = caps.minImageExtent.width;
        if (extent.width > caps.maxImageExtent.width) extent.width = caps.maxImageExtent.width;
        if (extent.height < caps.minImageExtent.height) extent.height = caps.minImageExtent.height;
        if (extent.height > caps.maxImageExtent.height) extent.height = caps.maxImageExtent.height;
    }
    if (extent.width < 320) extent.width = 320;
    if (extent.height < 240) extent.height = 240;

    g_pres.width = extent.width;
    g_pres.height = extent.height;
    g_pres.fb_bytes = (size_t)g_pres.width * (size_t)g_pres.height * 4u;

    VkSwapchainCreateInfoKHR sc = {
        .sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR,
        .surface = g_pres.surface,
        .minImageCount = img_count,
        .imageFormat = g_pres.swap_format,
        .imageColorSpace = g_pres.swap_color_space,
        .imageExtent = extent,
        .imageArrayLayers = 1,
        .imageUsage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT,
        .imageSharingMode = VK_SHARING_MODE_EXCLUSIVE,
        .preTransform = caps.currentTransform,
        .compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR,
        .presentMode = chosen_pm,
        .clipped = VK_TRUE
    };
    if (vkCreateSwapchainKHR(g_pres.device, &sc, NULL, &g_pres.swapchain) != VK_SUCCESS) {
        fprintf(stderr, "[pelagic] vkCreateSwapchainKHR failed (%ux%u)\n", extent.width, extent.height);
        return -27;
    }
    vkGetSwapchainImagesKHR(g_pres.device, g_pres.swapchain, &g_pres.swap_count, NULL);
    if (g_pres.swap_count > MAX_SWAP_IMAGES) g_pres.swap_count = MAX_SWAP_IMAGES;
    vkGetSwapchainImagesKHR(g_pres.device, g_pres.swapchain, &g_pres.swap_count, g_pres.swap_images);

    VkCommandBufferAllocateInfo cbai = {
        .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
        .commandPool = g_pres.cmd_pool,
        .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
        .commandBufferCount = g_pres.swap_count
    };
    if (vkAllocateCommandBuffers(g_pres.device, &cbai, g_pres.cmd_bufs) != VK_SUCCESS) return -29;

    VkFenceCreateInfo fci = { .sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO, .flags = VK_FENCE_CREATE_SIGNALED_BIT };
    for (uint32_t i = 0; i < g_pres.swap_count; i++) {
        if (vkCreateFence(g_pres.device, &fci, NULL, &g_pres.in_flight[i]) != VK_SUCCESS) return -30;
    }

    // Zero-Copy Exportable VRAM Buffer sized exactly to new swapchain extent
    VkExternalMemoryBufferCreateInfo embci = {
        .sType = VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_BUFFER_CREATE_INFO,
        .handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_FD_BIT
    };
    VkBufferCreateInfo bci = {
        .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
        .pNext = &embci,
        .size = g_pres.fb_bytes,
        .usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE
    };
    if (vkCreateBuffer(g_pres.device, &bci, NULL, &g_pres.fb_buf) != VK_SUCCESS) return -40;

    VkMemoryRequirements mr;
    vkGetBufferMemoryRequirements(g_pres.device, g_pres.fb_buf, &mr);
    uint32_t mem_idx = find_mem_type(g_pres.phys_dev, mr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (mem_idx == UINT32_MAX) return -41;

    VkExportMemoryAllocateInfo emai = {
        .sType = VK_STRUCTURE_TYPE_EXPORT_MEMORY_ALLOCATE_INFO,
        .handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_FD_BIT
    };
    VkMemoryDedicatedAllocateInfo mdai = {
        .sType = VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO,
        .pNext = &emai,
        .buffer = g_pres.fb_buf
    };
    VkMemoryAllocateInfo mai = {
        .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
        .pNext = &mdai,
        .allocationSize = mr.size,
        .memoryTypeIndex = mem_idx
    };
    if (vkAllocateMemory(g_pres.device, &mai, NULL, &g_pres.fb_mem) != VK_SUCCESS) return -42;
    if (vkBindBufferMemory(g_pres.device, g_pres.fb_buf, g_pres.fb_mem, 0) != VK_SUCCESS) return -43;

    PFN_vkGetMemoryFdKHR pfn_get_mem_fd =
        (PFN_vkGetMemoryFdKHR)vkGetDeviceProcAddr(g_pres.device, "vkGetMemoryFdKHR");
    if (!pfn_get_mem_fd) return -44;
    VkMemoryGetFdInfoKHR mgfi = {
        .sType = VK_STRUCTURE_TYPE_MEMORY_GET_FD_INFO_KHR,
        .memory = g_pres.fb_mem,
        .handleType = VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_FD_BIT
    };
    if (pfn_get_mem_fd(g_pres.device, &mgfi, &g_pres.fb_fd) != VK_SUCCESS || g_pres.fb_fd < 0) return -45;

    CUDA_EXTERNAL_MEMORY_HANDLE_DESC emhd;
    memset(&emhd, 0, sizeof(emhd));
    emhd.type = CU_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_FD;
    emhd.handle.fd = g_pres.fb_fd;
    emhd.size = mr.size;
    if (cuImportExternalMemory(&g_pres.cu_ext_mem, &emhd) != CUDA_SUCCESS) return -46;

    CUDA_EXTERNAL_MEMORY_BUFFER_DESC embd;
    memset(&embd, 0, sizeof(embd));
    embd.offset = 0;
    embd.size = g_pres.fb_bytes;
    if (cuExternalMemoryGetMappedBuffer(&g_pres.cu_fb_dptr, g_pres.cu_ext_mem, &embd) != CUDA_SUCCESS) return -47;

    // Fresh unsignaled binary semaphores for rock-solid zero-copy CUDA<->Vulkan sync after resize!
    VkSemaphoreCreateInfo sci = { .sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO };
    if (vkCreateSemaphore(g_pres.device, &sci, NULL, &g_pres.img_avail_sem) != VK_SUCCESS) return -31;
    if (vkCreateSemaphore(g_pres.device, &sci, NULL, &g_pres.render_done_sem) != VK_SUCCESS) return -32;
    PFN_vkGetSemaphoreFdKHR pfn_get_sem_fd =
        (PFN_vkGetSemaphoreFdKHR)vkGetDeviceProcAddr(g_pres.device, "vkGetSemaphoreFdKHR");
    if (!pfn_get_sem_fd) return -44;
    if (create_export_sem(g_pres.device, pfn_get_sem_fd, &g_pres.vk_cu_done_sem, &g_pres.cu_done_sem) != 0) return -48;
    if (create_export_sem(g_pres.device, pfn_get_sem_fd, &g_pres.vk_copy_done_sem, &g_pres.cu_copy_done_sem) != 0) return -49;

    g_pres.first_frame = 1;
    g_pres.resize_pending = 0;
    fprintf(stderr, "[pelagic] Swapchain ready (%ux%u, VSync=%d, dptr=0x%llx)\n",
            g_pres.width, g_pres.height, g_pres.vsync_mode, (unsigned long long)g_pres.cu_fb_dptr);
    return 0;
}

// Initialize headless OR windowed zero-copy CUDA <-> Vulkan presenter.
// Assumes CUDA context is already current on this thread!
int32_t pelagic_present_init(uint32_t width, uint32_t height, int32_t headless) {
    memset(&g_pres, 0, sizeof(g_pres));
    g_pres.width = width;
    g_pres.height = height;
    g_pres.headless = headless;
    g_pres.fb_bytes = (size_t)width * (size_t)height * 4u;
    g_pres.fb_fd = -1;
    g_pres.first_frame = 1;

    if (cuInit(0) != CUDA_SUCCESS) {
        fprintf(stderr, "[pelagic] cuInit failed\n");
        return -9;
    }
    CUdevice dev = 0;
    if (cuDeviceGet(&dev, 0) != CUDA_SUCCESS) {
        fprintf(stderr, "[pelagic] cuDeviceGet failed\n");
        return -10;
    }
    if (cuDevicePrimaryCtxRetain(&g_pres.primary_ctx, dev) != CUDA_SUCCESS ||
        cuCtxSetCurrent(g_pres.primary_ctx) != CUDA_SUCCESS) {
        fprintf(stderr, "[pelagic] cuDevicePrimaryCtxRetain failed\n");
        return -10;
    }
    if (init_green_contexts(dev) != 0) {
        fprintf(stderr, "[pelagic] stream/green-context init failed\n");
        return -11;
    }

    if (headless) {
        // Pure CUDA VRAM framebuffer for headless benchmarking / PPM dumps
        if (cuMemAlloc(&g_pres.cu_fb_dptr, g_pres.fb_bytes) != CUDA_SUCCESS) return -12;
        g_pres.is_bgra = 0;
        return 0;
    }

    glfwSetErrorCallback(glfw_error_cb);

#ifdef GLFW_PLATFORM
    {
        // Prefer X11/XWayland on Linux when DISPLAY is available to avoid the
        // libwayland-client wl_proxy_get_tag SIGSEGV on monitor DPMS sleep/hotplug,
        // unless the user explicitly opts into native Wayland (PELAGIC_WAYLAND=1)
        // or sets GLFW_PLATFORM directly.
        const char* env_plat = getenv("GLFW_PLATFORM");
        const char* force_wl = getenv("PELAGIC_WAYLAND");
        int want_wayland = (force_wl && force_wl[0] != '\0' && strcmp(force_wl, "0") != 0);
        if (!env_plat || env_plat[0] == '\0') {
            if (want_wayland && glfwPlatformSupported(GLFW_PLATFORM_WAYLAND)) {
                glfwInitHint(GLFW_PLATFORM, GLFW_PLATFORM_WAYLAND);
                fprintf(stderr, "[pelagic] GLFW platform: Wayland (PELAGIC_WAYLAND set)\n");
            } else if (!want_wayland && getenv("DISPLAY") != NULL && glfwPlatformSupported(GLFW_PLATFORM_X11)) {
                glfwInitHint(GLFW_PLATFORM, GLFW_PLATFORM_X11);
                fprintf(stderr, "[pelagic] GLFW platform: X11/XWayland (DPMS-safe; set PELAGIC_WAYLAND=1 for native Wayland)\n");
            }
        }
    }
#endif

    if (!glfwInit()) {
#ifdef GLFW_PLATFORM
        glfwInitHint(GLFW_PLATFORM, GLFW_ANY_PLATFORM);
        if (!glfwInit()) {
            fprintf(stderr, "[pelagic] glfwInit failed\n");
            return -20;
        }
#else
        fprintf(stderr, "[pelagic] glfwInit failed\n");
        return -20;
#endif
    }
    glfwSetMonitorCallback(monitor_cb);

    glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
    glfwWindowHint(GLFW_RESIZABLE, GLFW_TRUE);
    g_pres.window = glfwCreateWindow((int)width, (int)height, "Pelagic — Living Ocean Observatory", NULL, NULL);
    if (!g_pres.window) {
        fprintf(stderr, "[pelagic] glfwCreateWindow failed\n");
        return -21;
    }
    glfwSetKeyCallback(g_pres.window, key_cb);
    glfwSetScrollCallback(g_pres.window, scroll_cb);
    glfwSetFramebufferSizeCallback(g_pres.window, fb_size_cb);
    glfwSetWindowFocusCallback(g_pres.window, window_focus_cb);

    // Initialize standard tool cursors
    g_pres.cursor_arrow     = glfwCreateStandardCursor(GLFW_ARROW_CURSOR);
    g_pres.cursor_hand      = glfwCreateStandardCursor(GLFW_HAND_CURSOR);
    g_pres.cursor_crosshair = glfwCreateStandardCursor(GLFW_CROSSHAIR_CURSOR);
    g_pres.cursor_hresize   = glfwCreateStandardCursor(GLFW_HRESIZE_CURSOR);
    g_pres.cursor_mode      = 0;
    if (g_pres.cursor_arrow) {
        glfwSetCursor(g_pres.window, g_pres.cursor_arrow);
    }

    uint32_t glfw_ext_count = 0;
    const char** glfw_exts = glfwGetRequiredInstanceExtensions(&glfw_ext_count);
    const char* inst_exts[16];
    uint32_t inst_ext_count = 0;
    for (uint32_t i = 0; i < glfw_ext_count && inst_ext_count < 14; i++) {
        inst_exts[inst_ext_count++] = glfw_exts[i];
    }
    inst_exts[inst_ext_count++] = VK_KHR_EXTERNAL_MEMORY_CAPABILITIES_EXTENSION_NAME;
    inst_exts[inst_ext_count++] = VK_KHR_EXTERNAL_SEMAPHORE_CAPABILITIES_EXTENSION_NAME;

    VkApplicationInfo app = {
        .sType = VK_STRUCTURE_TYPE_APPLICATION_INFO,
        .pApplicationName = "Pelagic",
        .apiVersion = VK_API_VERSION_1_2
    };
    VkInstanceCreateInfo ici = {
        .sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,
        .pApplicationInfo = &app,
        .enabledExtensionCount = inst_ext_count,
        .ppEnabledExtensionNames = inst_exts
    };
    if (vkCreateInstance(&ici, NULL, &g_pres.instance) != VK_SUCCESS) {
        fprintf(stderr, "[pelagic] vkCreateInstance failed\n");
        return -22;
    }
    if (glfwCreateWindowSurface(g_pres.instance, g_pres.window, NULL, &g_pres.surface) != VK_SUCCESS) {
        fprintf(stderr, "[pelagic] glfwCreateWindowSurface failed\n");
        return -23;
    }

    // Match CUDA device 0 UUID so Vulkan & CUDA share the exact same NVIDIA GPU
    CUuuid cu_uuid;
    int have_uuid = (cuDeviceGetUuid(&cu_uuid, dev) == CUDA_SUCCESS);

    uint32_t pd_count = 0;
    vkEnumeratePhysicalDevices(g_pres.instance, &pd_count, NULL);
    VkPhysicalDevice pds[16];
    if (pd_count > 16) pd_count = 16;
    vkEnumeratePhysicalDevices(g_pres.instance, &pd_count, pds);

    g_pres.phys_dev = VK_NULL_HANDLE;
    for (uint32_t i = 0; i < pd_count; i++) {
        VkPhysicalDeviceIDProperties idp = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ID_PROPERTIES };
        VkPhysicalDeviceProperties2 p2 = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, .pNext = &idp };
        vkGetPhysicalDeviceProperties2(pds[i], &p2);
        if (have_uuid && memcmp(idp.deviceUUID, cu_uuid.bytes, 16) == 0) {
            g_pres.phys_dev = pds[i];
            fprintf(stderr, "[pelagic] Vulkan matched CUDA GPU: %s\n", p2.properties.deviceName);
            break;
        }
        if (p2.properties.vendorID == 0x10DE && g_pres.phys_dev == VK_NULL_HANDLE) {
            g_pres.phys_dev = pds[i];
        }
    }
    if (g_pres.phys_dev == VK_NULL_HANDLE && pd_count > 0) g_pres.phys_dev = pds[0];
    if (g_pres.phys_dev == VK_NULL_HANDLE) return -24;

    uint32_t qf_count = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(g_pres.phys_dev, &qf_count, NULL);
    VkQueueFamilyProperties qfs[32];
    if (qf_count > 32) qf_count = 32;
    vkGetPhysicalDeviceQueueFamilyProperties(g_pres.phys_dev, &qf_count, qfs);
    g_pres.queue_family = UINT32_MAX;
    for (uint32_t i = 0; i < qf_count; i++) {
        VkBool32 sup = VK_FALSE;
        vkGetPhysicalDeviceSurfaceSupportKHR(g_pres.phys_dev, i, g_pres.surface, &sup);
        if ((qfs[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) && sup) {
            g_pres.queue_family = i;
            break;
        }
    }
    if (g_pres.queue_family == UINT32_MAX) return -25;

    float qprio = 1.0f;
    VkDeviceQueueCreateInfo qci = {
        .sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
        .queueFamilyIndex = g_pres.queue_family,
        .queueCount = 1,
        .pQueuePriorities = &qprio
    };
    const char* dev_exts[] = {
        VK_KHR_SWAPCHAIN_EXTENSION_NAME,
        VK_KHR_EXTERNAL_MEMORY_EXTENSION_NAME,
        VK_KHR_EXTERNAL_MEMORY_FD_EXTENSION_NAME,
        VK_KHR_EXTERNAL_SEMAPHORE_EXTENSION_NAME,
        VK_KHR_EXTERNAL_SEMAPHORE_FD_EXTENSION_NAME
    };
    VkDeviceCreateInfo dci = {
        .sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,
        .queueCreateInfoCount = 1,
        .pQueueCreateInfos = &qci,
        .enabledExtensionCount = 5,
        .ppEnabledExtensionNames = dev_exts
    };
    if (vkCreateDevice(g_pres.phys_dev, &dci, NULL, &g_pres.device) != VK_SUCCESS) {
        fprintf(stderr, "[pelagic] vkCreateDevice failed\n");
        return -26;
    }
    vkGetDeviceQueue(g_pres.device, g_pres.queue_family, 0, &g_pres.queue);

    // Pick swapchain format
    uint32_t fmt_count = 0;
    vkGetPhysicalDeviceSurfaceFormatsKHR(g_pres.phys_dev, g_pres.surface, &fmt_count, NULL);
    VkSurfaceFormatKHR fmts[32];
    if (fmt_count > 32) fmt_count = 32;
    vkGetPhysicalDeviceSurfaceFormatsKHR(g_pres.phys_dev, g_pres.surface, &fmt_count, fmts);
    VkSurfaceFormatKHR chosen = fmts[0];
    for (uint32_t i = 0; i < fmt_count; i++) {
        if (fmts[i].format == VK_FORMAT_B8G8R8A8_UNORM || fmts[i].format == VK_FORMAT_R8G8B8A8_UNORM) {
            chosen = fmts[i];
            break;
        }
    }
    g_pres.swap_format = chosen.format;
    g_pres.swap_color_space = chosen.colorSpace;
    g_pres.is_bgra = (chosen.format == VK_FORMAT_B8G8R8A8_UNORM || chosen.format == VK_FORMAT_B8G8R8A8_SRGB) ? 1 : 0;
    g_pres.vsync_mode = 0; // Default: FIFO (VSync smooth, zero tearing, zero frame judder!)

    // Command pool (semaphores & swapchain created in recreate helper!)
    VkCommandPoolCreateInfo cpci = {
        .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
        .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT,
        .queueFamilyIndex = g_pres.queue_family
    };
    if (vkCreateCommandPool(g_pres.device, &cpci, NULL, &g_pres.cmd_pool) != VK_SUCCESS) return -28;

    int sc_rc = pelagic_recreate_swapchain_internal(width, height);
    if (sc_rc != 0) return sc_rc;

    fprintf(stderr, "[pelagic] Zero-Copy CUDA<->Vulkan Interop READY (%ux%u, BGRA=%d, VSync=FIFO, dptr=0x%llx)\n",
            g_pres.width, g_pres.height, g_pres.is_bgra, (unsigned long long)g_pres.cu_fb_dptr);
    return 0;
}

uint64_t pelagic_fb_dptr(void) { return (uint64_t)g_pres.cu_fb_dptr; }
uint32_t pelagic_fb_width(void) { return g_pres.width; }
uint32_t pelagic_fb_height(void) { return g_pres.height; }
int32_t  pelagic_fb_is_bgra(void) { return g_pres.is_bgra; }
uint64_t pelagic_sim_stream(void) { return (uint64_t)(uintptr_t)g_pres.sim_stream; }
uint64_t pelagic_render_stream(void) { return (uint64_t)(uintptr_t)g_pres.render_stream; }
uint32_t pelagic_sim_sms(void) { return g_pres.sim_sms; }
uint32_t pelagic_render_sms(void) { return g_pres.render_sms; }

// Wait on Vulkan copy completion on `render_stream` before PTX overwrites the framebuffer.
int32_t pelagic_begin_render(void) {
    if (g_pres.headless || g_pres.first_frame) return 0;
    CUDA_EXTERNAL_SEMAPHORE_WAIT_PARAMS wp;
    memset(&wp, 0, sizeof(wp));
    CUresult rc = cuWaitExternalSemaphoresAsync(&g_pres.cu_copy_done_sem, &wp, 1, g_pres.render_stream);
    return (rc == CUDA_SUCCESS) ? 0 : -(int32_t)rc;
}

// Signal CUDA render completion, copy VRAM buffer -> swapchain image on GPU, and present!
int32_t pelagic_end_and_present(void) {
    if (g_pres.headless) {
        return (cuStreamSynchronize(g_pres.render_stream) == CUDA_SUCCESS) ? 0 : -1;
    }
    if (!g_pres.swapchain) {
        g_pres.resize_pending = 1;
        return 0;
    }

    // Acquire swapchain image FIRST so OUT_OF_DATE never orphans a signaled binary semaphore!
    uint32_t img_idx = 0;
    VkResult vr = vkAcquireNextImageKHR(g_pres.device, g_pres.swapchain, UINT64_MAX,
                                        g_pres.img_avail_sem, VK_NULL_HANDLE, &img_idx);
    if (vr == VK_ERROR_OUT_OF_DATE_KHR) {
        cuStreamSynchronize(g_pres.render_stream);
        g_pres.resize_pending = 1;
        return 0;
    }
    if (vr != VK_SUCCESS && vr != VK_SUBOPTIMAL_KHR) return -11;
    if (vr == VK_SUBOPTIMAL_KHR) g_pres.resize_pending = 1;

    CUDA_EXTERNAL_SEMAPHORE_SIGNAL_PARAMS sp;
    memset(&sp, 0, sizeof(sp));
    if (cuSignalExternalSemaphoresAsync(&g_pres.cu_done_sem, &sp, 1, g_pres.render_stream) != CUDA_SUCCESS) {
        return -10;
    }

    vkWaitForFences(g_pres.device, 1, &g_pres.in_flight[img_idx], VK_TRUE, UINT64_MAX);
    vkResetFences(g_pres.device, 1, &g_pres.in_flight[img_idx]);

    VkCommandBuffer cb = g_pres.cmd_bufs[img_idx];
    vkResetCommandBuffer(cb, 0);
    VkCommandBufferBeginInfo bi = {
        .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
        .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT
    };
    vkBeginCommandBuffer(cb, &bi);

    VkImageMemoryBarrier to_dst = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
        .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED,
        .newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .image = g_pres.swap_images[img_idx],
        .subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 },
        .srcAccessMask = 0,
        .dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT
    };
    vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                         0, 0, NULL, 0, NULL, 1, &to_dst);

    VkBufferImageCopy region = {
        .bufferOffset = 0,
        .bufferRowLength = 0,
        .bufferImageHeight = 0,
        .imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 },
        .imageOffset = { 0, 0, 0 },
        .imageExtent = { g_pres.width, g_pres.height, 1 }
    };
    vkCmdCopyBufferToImage(cb, g_pres.fb_buf, g_pres.swap_images[img_idx],
                           VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);

    VkImageMemoryBarrier to_pres = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
        .oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
        .newLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .image = g_pres.swap_images[img_idx],
        .subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 },
        .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
        .dstAccessMask = 0
    };
    vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,
                         0, 0, NULL, 0, NULL, 1, &to_pres);
    vkEndCommandBuffer(cb);

    VkSemaphore wait_sems[2] = { g_pres.img_avail_sem, g_pres.vk_cu_done_sem };
    VkPipelineStageFlags wait_stages[2] = { VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT };
    VkSemaphore sig_sems[2] = { g_pres.render_done_sem, g_pres.vk_copy_done_sem };
    VkSubmitInfo si = {
        .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
        .waitSemaphoreCount = 2,
        .pWaitSemaphores = wait_sems,
        .pWaitDstStageMask = wait_stages,
        .commandBufferCount = 1,
        .pCommandBuffers = &cb,
        .signalSemaphoreCount = 2,
        .pSignalSemaphores = sig_sems
    };
    if (vkQueueSubmit(g_pres.queue, 1, &si, g_pres.in_flight[img_idx]) != VK_SUCCESS) return -12;

    VkPresentInfoKHR pi = {
        .sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR,
        .waitSemaphoreCount = 1,
        .pWaitSemaphores = &g_pres.render_done_sem,
        .swapchainCount = 1,
        .pSwapchains = &g_pres.swapchain,
        .pImageIndices = &img_idx
    };
    vr = vkQueuePresentKHR(g_pres.queue, &pi);
    g_pres.first_frame = 0;
    if (vr == VK_ERROR_OUT_OF_DATE_KHR || vr == VK_SUBOPTIMAL_KHR) {
        g_pres.resize_pending = 1;
        return 0;
    }
    return (vr == VK_SUCCESS) ? 0 : -13;
}

uint64_t pelagic_cu_load_ptx(const char* ptx, size_t len) {
    char* copy = (char*)malloc(len + 1);
    if (!copy) return 0;
    memcpy(copy, ptx, len);
    copy[len] = '\0';
    char err_log[4096];
    memset(err_log, 0, sizeof(err_log));
    CUjit_option opts[2] = { CU_JIT_ERROR_LOG_BUFFER, CU_JIT_ERROR_LOG_BUFFER_SIZE_BYTES };
    void* vals[2] = { (void*)err_log, (void*)(uintptr_t)sizeof(err_log) };
    CUmodule mod = NULL;
    CUresult rc = cuModuleLoadDataEx(&mod, copy, 2, opts, vals);
    free(copy);
    if (rc != CUDA_SUCCESS) {
        fprintf(stderr, "[pelagic] cuModuleLoadDataEx failed (rc=%d): %s\n", (int)rc, err_log);
        return 0;
    }
    return (uint64_t)(uintptr_t)mod;
}

uint64_t pelagic_cu_get_func(uint64_t mod_h, const char* name) {
    CUfunction fn = NULL;
    CUresult rc = cuModuleGetFunction(&fn, (CUmodule)(uintptr_t)mod_h, name);
    if (rc != CUDA_SUCCESS) {
        fprintf(stderr, "[pelagic] cuModuleGetFunction(%s) failed (rc=%d)\n", name, (int)rc);
        return 0;
    }
    return (uint64_t)(uintptr_t)fn;
}

void pelagic_cu_unload_module(uint64_t mod_h) {
    if (mod_h) cuModuleUnload((CUmodule)(uintptr_t)mod_h);
}

// Launch any Glorious `CudaFunc` handle on an explicit CUDA stream (sim_stream or render_stream).
int32_t pelagic_cu_launch(
    uint64_t stream_h,
    uint64_t func_h,
    uint32_t gx, uint32_t gy, uint32_t gz,
    uint32_t bx, uint32_t by, uint32_t bz,
    uint32_t smem_bytes,
    const uint64_t* params,
    uint32_t nparams
) {
    void* ptrs[32];
    if (nparams > 32) return -1;
    for (uint32_t i = 0; i < nparams; i++) ptrs[i] = (void*)&params[i];
    CUresult rc = cuLaunchKernel(
        (CUfunction)(uintptr_t)func_h,
        gx, gy, gz, bx, by, bz, smem_bytes,
        (CUstream)(uintptr_t)stream_h,
        ptrs, NULL
    );
    return (rc == CUDA_SUCCESS) ? 0 : -(int32_t)rc;
}

int32_t pelagic_cu_stream_query(uint64_t stream_h) {
    CUresult rc = cuStreamQuery((CUstream)(uintptr_t)stream_h);
    if (rc == CUDA_SUCCESS) return 1;      // done!
    if (rc == CUDA_ERROR_NOT_READY) return 0; // still running!
    return -(int32_t)rc;
}

int32_t pelagic_cu_stream_sync(uint64_t stream_h) {
    CUresult rc = cuStreamSynchronize((CUstream)(uintptr_t)stream_h);
    return (rc == CUDA_SUCCESS) ? 0 : -(int32_t)rc;
}

int32_t pelagic_cu_upload_async(uint64_t dst_dptr, uint64_t src_host, uint64_t bytes, uint64_t stream_h) {
    CUresult rc = cuMemcpyHtoDAsync(
        (CUdeviceptr)dst_dptr,
        (const void*)(uintptr_t)src_host,
        (size_t)bytes,
        (CUstream)(uintptr_t)stream_h
    );
    return (rc == CUDA_SUCCESS) ? 0 : -(int32_t)rc;
}

int32_t pelagic_cu_copy_d2d_async(uint64_t dst_dptr, uint64_t src_dptr, uint64_t bytes, uint64_t stream_h) {
    CUresult rc = cuMemcpyDtoDAsync(
        (CUdeviceptr)dst_dptr,
        (CUdeviceptr)src_dptr,
        (size_t)bytes,
        (CUstream)(uintptr_t)stream_h
    );
    return (rc == CUDA_SUCCESS) ? 0 : -(int32_t)rc;
}

int32_t pelagic_cu_download_async(uint64_t dst_host, uint64_t src_dptr, uint64_t bytes, uint64_t stream_h) {
    CUresult rc = cuMemcpyDtoHAsync(
        (void*)(uintptr_t)dst_host,
        (CUdeviceptr)src_dptr,
        (size_t)bytes,
        (CUstream)(uintptr_t)stream_h
    );
    return (rc == CUDA_SUCCESS) ? 0 : -(int32_t)rc;
}

int32_t pelagic_cu_zero_async(uint64_t dst_dptr, uint64_t bytes, uint64_t stream_h) {
    if (!dst_dptr || bytes == 0u) return 0;
    CUresult rc = cuMemsetD8Async(
        (CUdeviceptr)dst_dptr,
        0u,
        (size_t)bytes,
        (CUstream)(uintptr_t)stream_h
    );
    return (rc == CUDA_SUCCESS) ? 0 : -(int32_t)rc;
}

int32_t pelagic_hall_jump_info(int32_t cat, uint32_t* out_uid, float* out_wx, float* out_wy) {
    const PelagicHallRecord* r = pelagic_hall_get(cat);
    if (!r || !r->valid) return 0;
    if (out_uid) *out_uid = r->entity_uid;
    if (out_wx)  *out_wx  = r->wx;
    if (out_wy)  *out_wy  = r->wy;
    return 1;
}

uint64_t pelagic_cu_event_create(void) {
    CUevent ev = NULL;
    if (cuEventCreate(&ev, CU_EVENT_DISABLE_TIMING) != CUDA_SUCCESS) return 0;
    return (uint64_t)(uintptr_t)ev;
}

void pelagic_cu_event_destroy(uint64_t ev_h) {
    if (ev_h) cuEventDestroy((CUevent)(uintptr_t)ev_h);
}

int32_t pelagic_cu_event_record(uint64_t ev_h, uint64_t stream_h) {
    CUresult rc = cuEventRecord((CUevent)(uintptr_t)ev_h, (CUstream)(uintptr_t)stream_h);
    return (rc == CUDA_SUCCESS) ? 0 : -(int32_t)rc;
}

int32_t pelagic_cu_event_query(uint64_t ev_h) {
    CUresult rc = cuEventQuery((CUevent)(uintptr_t)ev_h);
    if (rc == CUDA_SUCCESS) return 1;
    if (rc == CUDA_ERROR_NOT_READY) return 0;
    fprintf(stderr, "[pelagic] CUDA event query error: %d\n", (int)rc);
    return -(int32_t)rc;
}

int32_t pelagic_cu_stream_wait_event(uint64_t stream_h, uint64_t ev_h) {
    CUresult rc = cuStreamWaitEvent((CUstream)(uintptr_t)stream_h, (CUevent)(uintptr_t)ev_h, 0);
    return (rc == CUDA_SUCCESS) ? 0 : -(int32_t)rc;
}

uint64_t pelagic_cu_event_create_timed(void) {
    CUevent ev = NULL;
    if (cuEventCreate(&ev, CU_EVENT_DEFAULT) != CUDA_SUCCESS) return 0;
    return (uint64_t)(uintptr_t)ev;
}

float pelagic_cu_event_elapsed_ms(uint64_t start_ev, uint64_t end_ev) {
    if (!start_ev || !end_ev) return 0.0f;
    float ms = 0.0f;
    if (cuEventElapsedTime(&ms, (CUevent)(uintptr_t)start_ev, (CUevent)(uintptr_t)end_ev) != CUDA_SUCCESS) {
        return 0.0f;
    }
    static int prof_init = 0, prof_on = 0, prof_n = 0;
    static double prof_sum = 0.0;
    if (!prof_init) { prof_init = 1; prof_on = (getenv("PELAGIC_PROF") != NULL); }
    if (prof_on) {
        prof_sum += (double)ms;
        prof_n++;
        if ((prof_n % 60) == 0) {
            fprintf(stderr, "[prof] sim batch avg=%.3f ms (last=%.3f ms, n=%d)\n",
                    prof_sum / (double)prof_n, ms, prof_n);
        }
    }
    return ms;
}

// Configure preferred L1/SMEM carveout for `pelagic_sim_burst` to maximize Ampere 2-block/SM occupancy!
int32_t pelagic_cu_set_sim_prefs(uint64_t func_h, uint32_t block_threads) {
    if (!func_h) return -1;
    CUfunction fn = (CUfunction)(uintptr_t)func_h;
    int blocks = 0;
    // On sm_86 (128 KB unified L1/SMEM), 64 KB SMEM + 64 KB L1 fits 2 x 32 KB blocks/SM AND keeps 64 KB L1!
    (void)cuFuncSetAttribute(fn, CU_FUNC_ATTRIBUTE_PREFERRED_SHARED_MEMORY_CARVEOUT, 65);
    if (cuOccupancyMaxActiveBlocksPerMultiprocessor(&blocks, fn, (int)block_threads, 0) == CUDA_SUCCESS && blocks < 2) {
        (void)cuFuncSetAttribute(fn, CU_FUNC_ATTRIBUTE_PREFERRED_SHARED_MEMORY_CARVEOUT, CU_SHAREDMEM_CARVEOUT_MAX_SHARED);
        (void)cuOccupancyMaxActiveBlocksPerMultiprocessor(&blocks, fn, (int)block_threads, 0);
    }
    fprintf(stderr, "[pelagic] pelagic_sim_burst occupancy: %d active blocks/SM (%d threads/SM)\n",
            blocks, blocks * (int)block_threads);
    return (int32_t)blocks;
}

// Cached CUDA Graph for zero-bubble GPU-chained ping-pong simulation bursts!
typedef struct PelagicSimGraphCache {
    CUgraph graph;
    CUgraphExec exec;
    CUgraphNode nodes[64];
    uint64_t func_h;
    uint32_t num_basins;
    uint32_t block_threads;
    uint32_t n_launches;
    uint32_t ticks_per_launch;
    uint32_t nparams;
    uint64_t params[32];
    int active;
    int disabled;
} PelagicSimGraphCache;

static PelagicSimGraphCache g_sim_graphs[2];
static uint32_t g_sim_graph_slot = 0u;

static void pelagic_sim_graph_reset_slot(PelagicSimGraphCache* gc) {
    if (gc->exec)  { cuGraphExecDestroy(gc->exec);  gc->exec = NULL; }
    if (gc->graph) { cuGraphDestroy(gc->graph);     gc->graph = NULL; }
    gc->active = 0;
}

static void pelagic_sim_graph_reset(void) {
    pelagic_sim_graph_reset_slot(&g_sim_graphs[0]);
    pelagic_sim_graph_reset_slot(&g_sim_graphs[1]);
    g_sim_graph_slot = 0u;
}

// Zero-allocation C ping-pong batch launcher for `pelagic_sim_burst` with double-buffered CUDA Graph chaining!
int32_t pelagic_cu_launch_sim_batch(
    uint64_t stream_h,
    uint64_t func_h,
    uint32_t num_basins,
    uint32_t block_threads,
    uint32_t n_launches,
    uint32_t ticks_per_launch,
    uint64_t fluid_bytes,
    uint64_t ev_start_h,
    uint64_t ev_end_h,
    const uint64_t* base_params,
    uint32_t nparams
) {
    if (!func_h || !base_params || nparams < 15u || nparams > 32u || n_launches == 0u) return -1;
    CUstream stream = (CUstream)(uintptr_t)stream_h;
    CUfunction fn = (CUfunction)(uintptr_t)func_h;
    uint64_t p[32];
    void* ptrs[32];
    for (uint32_t i = 0; i < nparams; i++) {
        p[i] = base_params[i];
        ptrs[i] = (void*)&p[i];
    }
    const uint64_t fluid_a = base_params[0];
    const uint64_t fluid_b = base_params[1];
    const uint64_t tick0   = base_params[14];
    p[13] = (uint64_t)ticks_per_launch;

    if (ev_start_h) {
        (void)cuEventRecord((CUevent)(uintptr_t)ev_start_h, stream);
    }

    // Use double-buffered CUDA Graph chaining (safe for 2-deep async sim queue!) for even batches (4..64 launches)
    int launched_via_graph = 0;
    PelagicSimGraphCache* gc = &g_sim_graphs[g_sim_graph_slot & 1u];
    g_sim_graph_slot ^= 1u;
    if (!gc->disabled && n_launches >= 4u && n_launches <= 64u && (n_launches & 1u) == 0u) {
        int match = gc->active
            && gc->func_h == func_h
            && gc->num_basins == num_basins
            && gc->block_threads == block_threads
            && gc->n_launches == n_launches
            && gc->ticks_per_launch == ticks_per_launch
            && gc->nparams == nparams;
        if (match) {
            for (uint32_t i = 0; i < nparams; i++) {
                if (i == 14u) continue;
                if (gc->params[i] != p[i]) { match = 0; break; }
            }
        }
        CUDA_KERNEL_NODE_PARAMS kparams;
        memset(&kparams, 0, sizeof(kparams));
        kparams.func = fn;
        kparams.gridDimX = num_basins; kparams.gridDimY = 1u; kparams.gridDimZ = 1u;
        kparams.blockDimX = block_threads; kparams.blockDimY = 1u; kparams.blockDimZ = 1u;
        kparams.sharedMemBytes = 0u;
        kparams.kernelParams = ptrs;
        kparams.extra = NULL;

        if (!match) {
            pelagic_sim_graph_reset_slot(gc);
            CUresult grc = cuGraphCreate(&gc->graph, 0u);
            CUgraphNode prev = NULL;
            for (uint32_t pi = 0; grc == CUDA_SUCCESS && pi < n_launches; pi++) {
                p[0]  = ((pi & 1u) == 0u) ? fluid_a : fluid_b;
                p[1]  = ((pi & 1u) == 0u) ? fluid_b : fluid_a;
                p[14] = (tick0 + (uint64_t)pi * (uint64_t)ticks_per_launch) & 0xFFFFFFFFull;
                grc = cuGraphAddKernelNode(
                    &gc->nodes[pi], gc->graph,
                    prev ? &prev : NULL, prev ? 1u : 0u, &kparams
                );
                prev = gc->nodes[pi];
            }
            if (grc == CUDA_SUCCESS) {
                grc = cuGraphInstantiate(&gc->exec, gc->graph, 0ull);
            }
            if (grc == CUDA_SUCCESS) {
                gc->func_h = func_h;
                gc->num_basins = num_basins;
                gc->block_threads = block_threads;
                gc->n_launches = n_launches;
                gc->ticks_per_launch = ticks_per_launch;
                gc->nparams = nparams;
                for (uint32_t i = 0; i < nparams; i++) gc->params[i] = (i == 0u) ? fluid_a : (i == 1u) ? fluid_b : p[i];
                gc->active = 1;
                if (cuGraphLaunch(gc->exec, stream) == CUDA_SUCCESS) {
                    launched_via_graph = 1;
                } else {
                    pelagic_sim_graph_reset_slot(gc);
                    gc->disabled = 1;
                }
            } else {
                pelagic_sim_graph_reset_slot(gc);
                gc->disabled = 1;
            }
        } else {
            CUresult urc = CUDA_SUCCESS;
            for (uint32_t pi = 0; urc == CUDA_SUCCESS && pi < n_launches; pi++) {
                p[0]  = ((pi & 1u) == 0u) ? fluid_a : fluid_b;
                p[1]  = ((pi & 1u) == 0u) ? fluid_b : fluid_a;
                p[14] = (tick0 + (uint64_t)pi * (uint64_t)ticks_per_launch) & 0xFFFFFFFFull;
                urc = cuGraphExecKernelNodeSetParams(gc->exec, gc->nodes[pi], &kparams);
            }
            if (urc == CUDA_SUCCESS && cuGraphLaunch(gc->exec, stream) == CUDA_SUCCESS) {
                launched_via_graph = 1;
            } else {
                pelagic_sim_graph_reset_slot(gc);
                gc->disabled = 1;
            }
        }
    }

    if (!launched_via_graph) {
        for (uint32_t pi = 0; pi < n_launches; pi++) {
            p[0] = ((pi & 1u) == 0u) ? fluid_a : fluid_b;
            p[1] = ((pi & 1u) == 0u) ? fluid_b : fluid_a;
            p[14] = (tick0 + (uint64_t)pi * (uint64_t)ticks_per_launch) & 0xFFFFFFFFull;
            CUresult rc = cuLaunchKernel(
                fn, num_basins, 1u, 1u, block_threads, 1u, 1u, 0u, stream, ptrs, NULL
            );
            if (rc != CUDA_SUCCESS) return -(int32_t)rc;
        }
        if ((n_launches & 1u) != 0u && fluid_bytes > 0u) {
            CUresult rc = cuMemcpyDtoDAsync((CUdeviceptr)fluid_a, (CUdeviceptr)fluid_b, (size_t)fluid_bytes, stream);
            if (rc != CUDA_SUCCESS) return -(int32_t)rc;
        }
    }
    if (ev_end_h) {
        (void)cuEventRecord((CUevent)(uintptr_t)ev_end_h, stream);
    }
    static int lp_init = 0, lp_on = 0, lp_n = 0;
    if (!lp_init) { lp_init = 1; lp_on = (getenv("PELAGIC_PROF") != NULL); }
    if (lp_on && ((++lp_n) % 60) == 0) {
        fprintf(stderr, "[prof] launch batch #%d: n_launches=%u ticks_per_launch=%u basins=%u\n",
                lp_n, n_launches, ticks_per_launch, num_basins);
    }
    return (int32_t)(n_launches * ticks_per_launch);
}

void pelagic_set_vsync(int32_t mode) {
    if (mode < 0 || mode > 2) mode = 0;
    if (g_pres.vsync_mode != mode) {
        g_pres.vsync_mode = mode;
        if (!g_pres.headless) g_pres.resize_pending = 1;
    }
}

int32_t pelagic_get_vsync(void) { return g_pres.vsync_mode; }
int32_t pelagic_is_fullscreen(void) { return g_pres.is_fullscreen; }
int32_t pelagic_did_resize(void) {
    int r = g_pres.did_resize;
    g_pres.did_resize = 0;
    return r;
}

void pelagic_toggle_fullscreen(void) {
    if (g_pres.headless || !g_pres.window) return;
    if (!g_pres.is_fullscreen) {
        glfwGetWindowPos(g_pres.window, &g_pres.saved_wx, &g_pres.saved_wy);
        glfwGetWindowSize(g_pres.window, &g_pres.saved_ww, &g_pres.saved_wh);
        GLFWmonitor* mon = glfwGetPrimaryMonitor();
        if (!mon) {
            int mon_count = 0;
            GLFWmonitor** mons = glfwGetMonitors(&mon_count);
            if (mons && mon_count > 0) mon = mons[0];
        }
        if (mon) {
            const GLFWvidmode* mode = glfwGetVideoMode(mon);
            if (mode && mode->width > 0 && mode->height > 0) {
                glfwSetWindowMonitor(g_pres.window, mon, 0, 0, mode->width, mode->height, mode->refreshRate);
                g_pres.is_fullscreen = 1;
                g_pres.resize_pending = 1;
            }
        }
    } else {
        int ww = (g_pres.saved_ww > 320) ? g_pres.saved_ww : 1440;
        int wh = (g_pres.saved_wh > 240) ? g_pres.saved_wh : 864;
        glfwSetWindowMonitor(g_pres.window, NULL, g_pres.saved_wx, g_pres.saved_wy, ww, wh, 0);
        g_pres.is_fullscreen = 0;
        g_pres.resize_pending = 1;
    }
}

// Switch active GLFW cursor cleanly without redundant calls:
//   0 = arrow, 1 = hand/pan, 2 = crosshair/brush, 3 = horizontal resize
void pelagic_set_cursor_mode(int32_t mode) {
    if (g_pres.headless || !g_pres.window) return;
    if (mode < 0 || mode > 3) mode = 0;
    if (g_pres.cursor_mode == mode) return;
    GLFWcursor* cur = NULL;
    switch (mode) {
        case 1:  cur = g_pres.cursor_hand;      break;
        case 2:  cur = g_pres.cursor_crosshair; break;
        case 3:  cur = g_pres.cursor_hresize;   break;
        default: cur = g_pres.cursor_arrow;     break;
    }
    glfwSetCursor(g_pres.window, cur);
    g_pres.cursor_mode = mode;
}

// Poll GLFW events; handles dynamic resize/fullscreen & returns newly pressed primary key bitmask.
uint32_t pelagic_poll_events(void) {
    if (g_pres.headless) return 0;
    g_pres.key_edges = 0;
    g_pres.key_edges_ext = 0;
    g_pres.scroll_dy = 0.0;
    glfwPollEvents();
    g_pres.should_close = glfwWindowShouldClose(g_pres.window);

    // Handle live window resize, maximize, F11 fullscreen, or VSync change!
    int fbw = 0, fbh = 0;
    glfwGetFramebufferSize(g_pres.window, &fbw, &fbh);
    if (fbw > 0 && fbh > 0 && (g_pres.resize_pending || (uint32_t)fbw != g_pres.width || (uint32_t)fbh != g_pres.height)) {
        if (pelagic_recreate_swapchain_internal((uint32_t)fbw, (uint32_t)fbh) == 0) {
            g_pres.did_resize = 1;
        }
    }

    int ww = 1, wh = 1;
    glfwGetWindowSize(g_pres.window, &ww, &wh);
    double sx = (ww > 0) ? ((double)g_pres.width / (double)ww) : 1.0;
    double sy = (wh > 0) ? ((double)g_pres.height / (double)wh) : 1.0;
    double raw_x = 0.0, raw_y = 0.0;
    glfwGetCursorPos(g_pres.window, &raw_x, &raw_y);
    g_pres.prev_mouse_x = g_pres.mouse_x;
    g_pres.prev_mouse_y = g_pres.mouse_y;
    g_pres.mouse_x = raw_x * sx;
    g_pres.mouse_y = raw_y * sy;
    g_pres.mouse_dx = g_pres.mouse_x - g_pres.prev_mouse_x;
    g_pres.mouse_dy = g_pres.mouse_y - g_pres.prev_mouse_y;
    uint32_t mb = 0;
    if (glfwGetMouseButton(g_pres.window, GLFW_MOUSE_BUTTON_LEFT) == GLFW_PRESS) mb |= 1u;
    if (glfwGetMouseButton(g_pres.window, GLFW_MOUSE_BUTTON_RIGHT) == GLFW_PRESS) mb |= 2u;
    if (glfwGetMouseButton(g_pres.window, GLFW_MOUSE_BUTTON_MIDDLE) == GLFW_PRESS) mb |= 4u;
    g_pres.mouse_click_edges = mb & ~g_pres.prev_mouse_buttons;
    g_pres.mouse_release_edges = g_pres.prev_mouse_buttons & ~mb;
    g_pres.prev_mouse_buttons = mb;
    g_pres.mouse_buttons = mb;
    return g_pres.key_edges;
}

int32_t  pelagic_should_close(void) { return g_pres.should_close; }
uint32_t pelagic_key_held(void) { return g_pres.key_held; }
uint32_t pelagic_key_edges_ext(void) { return g_pres.key_edges_ext; }
uint32_t pelagic_key_held_ext(void) { return g_pres.key_held_ext; }
float    pelagic_mouse_x(void) { return (float)g_pres.mouse_x; }
float    pelagic_mouse_y(void) { return (float)g_pres.mouse_y; }
float    pelagic_mouse_dx(void) { return (float)g_pres.mouse_dx; }
float    pelagic_mouse_dy(void) { return (float)g_pres.mouse_dy; }
float    pelagic_scroll_dy(void) { return (float)g_pres.scroll_dy; }
uint32_t pelagic_mouse_buttons(void) { return g_pres.mouse_buttons; }
uint32_t pelagic_mouse_click_edges(void) { return g_pres.mouse_click_edges; }
uint32_t pelagic_mouse_release_edges(void) { return g_pres.mouse_release_edges; }

void pelagic_set_title(const char* title) {
    if (!g_pres.headless && g_pres.window && title) {
        glfwSetWindowTitle(g_pres.window, title);
    }
}

// One-shot PPM screenshot dump directly from the VRAM framebuffer (for visual inspection!)
int32_t pelagic_dump_ppm(const char* path) {
    if (!path || !g_pres.cu_fb_dptr) return -1;
    cuStreamSynchronize(g_pres.render_stream);
    uint8_t* raw = (uint8_t*)malloc(g_pres.fb_bytes);
    if (!raw) return -2;
    if (cuMemcpyDtoH(raw, g_pres.cu_fb_dptr, g_pres.fb_bytes) != CUDA_SUCCESS) {
        free(raw);
        return -3;
    }
    FILE* f = fopen(path, "wb");
    if (!f) { free(raw); return -4; }
    fprintf(f, "P6\n%u %u\n255\n", g_pres.width, g_pres.height);
    size_t npix = (size_t)g_pres.width * (size_t)g_pres.height;
    uint8_t* rgb = (uint8_t*)malloc(npix * 3u);
    if (!rgb) { fclose(f); free(raw); return -5; }
    for (size_t i = 0; i < npix; i++) {
        if (g_pres.is_bgra) {
            rgb[i * 3 + 0] = raw[i * 4 + 2];
            rgb[i * 3 + 1] = raw[i * 4 + 1];
            rgb[i * 3 + 2] = raw[i * 4 + 0];
        } else {
            rgb[i * 3 + 0] = raw[i * 4 + 0];
            rgb[i * 3 + 1] = raw[i * 4 + 1];
            rgb[i * 3 + 2] = raw[i * 4 + 2];
        }
    }
    fwrite(rgb, 1, npix * 3u, f);
    fclose(f);
    free(rgb);
    free(raw);
    return 0;
}

void pelagic_present_shutdown(void) {
    if (g_pres.sim_stream) cuStreamSynchronize(g_pres.sim_stream);
    if (g_pres.render_stream) cuStreamSynchronize(g_pres.render_stream);
    pelagic_sim_graph_reset();
    if (!g_pres.headless && g_pres.device) {
        pelagic_destroy_swapchain_internal();
        if (g_pres.cmd_pool) vkDestroyCommandPool(g_pres.device, g_pres.cmd_pool, NULL);
        vkDestroyDevice(g_pres.device, NULL);
        if (g_pres.surface) vkDestroySurfaceKHR(g_pres.instance, g_pres.surface, NULL);
        if (g_pres.instance) vkDestroyInstance(g_pres.instance, NULL);
        if (g_pres.window) glfwSetCursor(g_pres.window, NULL);
        if (g_pres.cursor_arrow)     { glfwDestroyCursor(g_pres.cursor_arrow);     g_pres.cursor_arrow = NULL; }
        if (g_pres.cursor_hand)      { glfwDestroyCursor(g_pres.cursor_hand);      g_pres.cursor_hand = NULL; }
        if (g_pres.cursor_crosshair) { glfwDestroyCursor(g_pres.cursor_crosshair); g_pres.cursor_crosshair = NULL; }
        if (g_pres.cursor_hresize)   { glfwDestroyCursor(g_pres.cursor_hresize);   g_pres.cursor_hresize = NULL; }
        if (g_pres.window) glfwDestroyWindow(g_pres.window);
        glfwSetMonitorCallback(NULL);
        glfwTerminate();
    } else if (g_pres.headless && g_pres.cu_fb_dptr) {
        cuMemFree(g_pres.cu_fb_dptr);
    }
    if (g_pres.sim_stream) cuStreamDestroy(g_pres.sim_stream);
    if (g_pres.render_stream) cuStreamDestroy(g_pres.render_stream);
    if (g_pres.sim_gctx) cuGreenCtxDestroy(g_pres.sim_gctx);
    if (g_pres.render_gctx) cuGreenCtxDestroy(g_pres.render_gctx);
    if (g_pres.primary_ctx) cuDevicePrimaryCtxRelease(g_pres.cu_dev);
    memset(&g_pres, 0, sizeof(g_pres));
}
