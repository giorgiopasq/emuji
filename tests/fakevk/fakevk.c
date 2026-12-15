// SPDX-License-Identifier: GPL-3.0-or-later
// fakevk: a libretro core that draws with Vulkan, to test Emuji's Vulkan
// frontend without a real emulator (runs on Mesa's lavapipe).
//
// Each frame it uploads a known pattern into a 320x240 image (red follows x,
// blue follows y, green is the frame number), moves it to
// SHADER_READ_ONLY_OPTIMAL and hands it over with set_image. Odd frames are
// submitted by the core (lock_queue + fence), even frames are passed to the
// frontend with set_command_buffers: both paths of the interface get used.
//
// FAKEVK_NO_NEGOTIATION=1: no negotiation interface (the frontend makes the
// device). Otherwise create_device2 makes it, through the frontend's wrapper.
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define VK_NO_PROTOTYPES
#include <vulkan/vulkan.h>

#include "libretro.h"
#include "libretro_vulkan.h"

#define W 320
#define H 240

static retro_environment_t env;
static retro_video_refresh_t video;
static retro_audio_sample_batch_t audio_batch;
static retro_input_poll_t input_poll;
static struct retro_hw_render_callback hw;
static const struct retro_hw_render_interface_vulkan *vk;
static unsigned frame;

static PFN_vkGetDeviceProcAddr gdpa;
#define FN(name) static PFN_vk##name p##name;
FN(CreateImage) FN(GetImageMemoryRequirements) FN(AllocateMemory) FN(BindImageMemory) FN(CreateImageView)
FN(CreateBuffer) FN(GetBufferMemoryRequirements) FN(BindBufferMemory) FN(MapMemory) FN(CreateCommandPool)
FN(AllocateCommandBuffers) FN(BeginCommandBuffer) FN(EndCommandBuffer) FN(CmdPipelineBarrier)
FN(CmdCopyBufferToImage) FN(QueueSubmit) FN(CreateFence) FN(WaitForFences) FN(ResetFences)
FN(ResetCommandBuffer) FN(DestroyImage) FN(DestroyImageView) FN(DestroyBuffer) FN(FreeMemory)
FN(DestroyCommandPool) FN(DestroyFence) FN(DeviceWaitIdle) FN(GetPhysicalDeviceMemoryProperties)
FN(GetPhysicalDeviceQueueFamilyProperties)
#undef FN

static VkImage image;
static VkImageView view;
static VkDeviceMemory imageMem, bufMem;
static VkBuffer staging;
static uint8_t *mapped;
static VkCommandPool pool;
static VkCommandBuffer cmds[2];
static VkFence fence;
static VkImageLayout layout = VK_IMAGE_LAYOUT_UNDEFINED;
static struct retro_vulkan_image handoff;

static uint32_t memType(uint32_t bits, VkMemoryPropertyFlags want)
{
    VkPhysicalDeviceMemoryProperties mp;
    pGetPhysicalDeviceMemoryProperties(vk->gpu, &mp);
    for (uint32_t i = 0; i < mp.memoryTypeCount; ++i)
        if ((bits & (1u << i)) && (mp.memoryTypes[i].propertyFlags & want) == want)
            return i;
    return 0;
}

// --- negotiation ----------------------------------------------------------

static const VkApplicationInfo *app_info(void)
{
    static const VkApplicationInfo a = {VK_STRUCTURE_TYPE_APPLICATION_INFO, NULL, "fakevk", 1, "fakevk", 1,
                                        VK_API_VERSION_1_1};
    return &a;
}

static bool create_device2(struct retro_vulkan_context *ctx, VkInstance instance, VkPhysicalDevice gpu,
                           VkSurfaceKHR surface, PFN_vkGetInstanceProcAddr gipa,
                           retro_vulkan_create_device_wrapper_t wrapper, void *opaque)
{
    (void)surface;
    if (!gpu)
        return false;
    PFN_vkGetPhysicalDeviceQueueFamilyProperties qfp =
        (PFN_vkGetPhysicalDeviceQueueFamilyProperties)gipa(instance, "vkGetPhysicalDeviceQueueFamilyProperties");
    PFN_vkGetDeviceProcAddr gdpa0 = (PFN_vkGetDeviceProcAddr)gipa(instance, "vkGetDeviceProcAddr");
    uint32_t n = 0;
    qfp(gpu, &n, NULL);
    VkQueueFamilyProperties props[16];
    if (n > 16)
        n = 16;
    qfp(gpu, &n, props);
    int family = -1;
    for (uint32_t i = 0; i < n; ++i)
        if ((props[i].queueFlags & (VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT)) == (VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT)) {
            family = (int)i;
            break;
        }
    if (family < 0)
        return false;
    const float prio = 1.0f;
    VkDeviceQueueCreateInfo qi = {VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, NULL, 0, (uint32_t)family, 1, &prio};
    VkDeviceCreateInfo di = {VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, NULL, 0, 1, &qi, 0, NULL, 0, NULL, NULL};
    VkDevice dev = wrapper(gpu, opaque, &di);
    if (!dev)
        return false;
    PFN_vkGetDeviceQueue gq = (PFN_vkGetDeviceQueue)gdpa0(dev, "vkGetDeviceQueue");
    ctx->gpu = gpu;
    ctx->device = dev;
    gq(dev, (uint32_t)family, 0, &ctx->queue);
    ctx->queue_family_index = (uint32_t)family;
    ctx->presentation_queue = ctx->queue;
    ctx->presentation_queue_family_index = (uint32_t)family;
    fprintf(stderr, "fakevk: create_device2 made the device\n");
    return true;
}

static void destroy_device(void) {}

static const struct retro_hw_render_context_negotiation_interface_vulkan negotiation = {
    RETRO_HW_RENDER_CONTEXT_NEGOTIATION_INTERFACE_VULKAN, 2, app_info, NULL, destroy_device, NULL, create_device2,
};

// --- context --------------------------------------------------------------

static void context_reset(void)
{
    if (!env(RETRO_ENVIRONMENT_GET_HW_RENDER_INTERFACE, (void *)&vk) || !vk
        || vk->interface_type != RETRO_HW_RENDER_INTERFACE_VULKAN) {
        fprintf(stderr, "fakevk: no Vulkan interface\n");
        vk = NULL;
        return;
    }
    gdpa = vk->get_device_proc_addr;
    VkDevice d = vk->device;
#define LOAD(name) p##name = (PFN_vk##name)gdpa(d, "vk" #name);
    LOAD(CreateImage) LOAD(GetImageMemoryRequirements) LOAD(AllocateMemory) LOAD(BindImageMemory)
    LOAD(CreateImageView) LOAD(CreateBuffer) LOAD(GetBufferMemoryRequirements) LOAD(BindBufferMemory)
    LOAD(MapMemory) LOAD(CreateCommandPool) LOAD(AllocateCommandBuffers) LOAD(BeginCommandBuffer)
    LOAD(EndCommandBuffer) LOAD(CmdPipelineBarrier) LOAD(CmdCopyBufferToImage) LOAD(QueueSubmit)
    LOAD(CreateFence) LOAD(WaitForFences) LOAD(ResetFences) LOAD(ResetCommandBuffer) LOAD(DestroyImage)
    LOAD(DestroyImageView) LOAD(DestroyBuffer) LOAD(FreeMemory) LOAD(DestroyCommandPool) LOAD(DestroyFence)
    LOAD(DeviceWaitIdle)
#undef LOAD
    pGetPhysicalDeviceMemoryProperties = (PFN_vkGetPhysicalDeviceMemoryProperties)vk->get_instance_proc_addr(
        vk->instance, "vkGetPhysicalDeviceMemoryProperties");

    VkImageCreateInfo ii = {VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    ii.flags = VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT;
    ii.imageType = VK_IMAGE_TYPE_2D;
    ii.format = VK_FORMAT_R8G8B8A8_UNORM;
    ii.extent = (VkExtent3D){W, H, 1};
    ii.mipLevels = 1;
    ii.arrayLayers = 1;
    ii.samples = VK_SAMPLE_COUNT_1_BIT;
    ii.tiling = VK_IMAGE_TILING_OPTIMAL;
    ii.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    pCreateImage(d, &ii, NULL, &image);
    VkMemoryRequirements req;
    pGetImageMemoryRequirements(d, image, &req);
    VkMemoryAllocateInfo ai = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, NULL, req.size,
                               memType(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)};
    pAllocateMemory(d, &ai, NULL, &imageMem);
    pBindImageMemory(d, image, imageMem, 0);

    VkImageViewCreateInfo vi = {VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    vi.image = image;
    vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
    vi.format = VK_FORMAT_R8G8B8A8_UNORM;
    vi.components = (VkComponentMapping){VK_COMPONENT_SWIZZLE_R, VK_COMPONENT_SWIZZLE_G, VK_COMPONENT_SWIZZLE_B,
                                         VK_COMPONENT_SWIZZLE_A};
    vi.subresourceRange = (VkImageSubresourceRange){VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    pCreateImageView(d, &vi, NULL, &view);
    handoff.image_view = view;
    handoff.image_layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    handoff.create_info = vi;

    VkBufferCreateInfo bi = {VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, NULL, 0, W * H * 4, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                             VK_SHARING_MODE_EXCLUSIVE, 0, NULL};
    pCreateBuffer(d, &bi, NULL, &staging);
    pGetBufferMemoryRequirements(d, staging, &req);
    ai.allocationSize = req.size;
    ai.memoryTypeIndex =
        memType(req.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    pAllocateMemory(d, &ai, NULL, &bufMem);
    pBindBufferMemory(d, staging, bufMem, 0);
    pMapMemory(d, bufMem, 0, VK_WHOLE_SIZE, 0, (void **)&mapped);

    VkCommandPoolCreateInfo pi = {VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, NULL,
                                  VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT, vk->queue_index};
    pCreateCommandPool(d, &pi, NULL, &pool);
    VkCommandBufferAllocateInfo ci = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, NULL, pool,
                                      VK_COMMAND_BUFFER_LEVEL_PRIMARY, 2};
    pAllocateCommandBuffers(d, &ci, cmds);
    VkFenceCreateInfo fi = {VK_STRUCTURE_TYPE_FENCE_CREATE_INFO, NULL, 0};
    pCreateFence(d, &fi, NULL, &fence);
    layout = VK_IMAGE_LAYOUT_UNDEFINED;
    fprintf(stderr, "fakevk: context ready\n");
}

static void context_destroy(void)
{
    if (!vk)
        return;
    VkDevice d = vk->device;
    pDeviceWaitIdle(d);
    pDestroyFence(d, fence, NULL);
    pDestroyCommandPool(d, pool, NULL);
    pDestroyBuffer(d, staging, NULL);
    pFreeMemory(d, bufMem, NULL);
    pDestroyImageView(d, view, NULL);
    pDestroyImage(d, image, NULL);
    pFreeMemory(d, imageMem, NULL);
    vk = NULL;
}

// --- libretro -------------------------------------------------------------

void retro_set_environment(retro_environment_t cb) { env = cb; }
void retro_set_video_refresh(retro_video_refresh_t cb) { video = cb; }
void retro_set_audio_sample(retro_audio_sample_t cb) { (void)cb; }
void retro_set_audio_sample_batch(retro_audio_sample_batch_t cb) { audio_batch = cb; }
void retro_set_input_poll(retro_input_poll_t cb) { input_poll = cb; }
void retro_set_input_state(retro_input_state_t cb) { (void)cb; }
void retro_init(void) {}
void retro_deinit(void) {}
unsigned retro_api_version(void) { return RETRO_API_VERSION; }

void retro_get_system_info(struct retro_system_info *info)
{
    memset(info, 0, sizeof(*info));
    info->library_name = "fakevk";
    info->library_version = "1";
    info->valid_extensions = "gba";
    info->need_fullpath = true;
}

void retro_get_system_av_info(struct retro_system_av_info *info)
{
    memset(info, 0, sizeof(*info));
    info->geometry = (struct retro_game_geometry){W, H, W, H, 4.0f / 3.0f};
    info->timing = (struct retro_system_timing){60.0, 48000.0};
}

void retro_set_controller_port_device(unsigned port, unsigned device) { (void)port, (void)device; }
void retro_reset(void) { frame = 0; }

bool retro_load_game(const struct retro_game_info *game)
{
    (void)game;
    enum retro_pixel_format fmt = RETRO_PIXEL_FORMAT_XRGB8888;
    env(RETRO_ENVIRONMENT_SET_PIXEL_FORMAT, &fmt);
    memset(&hw, 0, sizeof(hw));
    hw.context_type = RETRO_HW_CONTEXT_VULKAN;
    hw.version_major = VK_API_VERSION_1_1;
    hw.context_reset = context_reset;
    hw.context_destroy = context_destroy;
    if (!env(RETRO_ENVIRONMENT_SET_HW_RENDER, &hw)) {
        fprintf(stderr, "fakevk: Vulkan refused\n");
        return false;
    }
    if (!getenv("FAKEVK_NO_NEGOTIATION")) {
        struct retro_hw_render_context_negotiation_interface q = {RETRO_HW_RENDER_CONTEXT_NEGOTIATION_INTERFACE_VULKAN, 0};
        if (env(RETRO_ENVIRONMENT_GET_HW_RENDER_CONTEXT_NEGOTIATION_INTERFACE_SUPPORT, &q) && q.interface_version >= 2)
            env(RETRO_ENVIRONMENT_SET_HW_RENDER_CONTEXT_NEGOTIATION_INTERFACE, (void *)&negotiation);
    }
    return true;
}

bool retro_load_game_special(unsigned t, const struct retro_game_info *i, size_t n)
{
    (void)t, (void)i, (void)n;
    return false;
}

void retro_unload_game(void) {}

void retro_run(void)
{
    input_poll();
    static int16_t silence[800 * 2];
    audio_batch(silence, 800);
    if (!vk) {
        video(NULL, W, H, 0);
        return;
    }
    // Pattern: R follows x, B follows y, G = frame.
    for (unsigned y = 0; y < H; ++y)
        for (unsigned x = 0; x < W; ++x) {
            uint8_t *p = mapped + (y * W + x) * 4;
            p[0] = (uint8_t)(x * 255 / (W - 1));
            p[1] = (uint8_t)frame;
            p[2] = (uint8_t)(y * 255 / (H - 1));
            p[3] = 255;
        }

    VkCommandBuffer cmd = cmds[frame & 1];
    pResetCommandBuffer(cmd, 0);
    VkCommandBufferBeginInfo bi = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, NULL,
                                   VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT, NULL};
    pBeginCommandBuffer(cmd, &bi);
    VkImageMemoryBarrier b = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    b.srcAccessMask = 0;
    b.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    b.oldLayout = layout;
    b.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = image;
    b.subresourceRange = (VkImageSubresourceRange){VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    pCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 1,
                        &b);
    VkBufferImageCopy c = {0, 0, 0, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {0, 0, 0}, {W, H, 1}};
    pCmdCopyBufferToImage(cmd, staging, image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &c);
    b.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    b.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    b.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    b.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    pCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0, NULL, 0, NULL,
                        1, &b);
    pEndCommandBuffer(cmd);
    layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

    if (frame & 1) {
        // The core submits, as most do.
        VkSubmitInfo si = {VK_STRUCTURE_TYPE_SUBMIT_INFO};
        si.commandBufferCount = 1;
        si.pCommandBuffers = &cmd;
        pResetFences(vk->device, 1, &fence);
        vk->lock_queue(vk->handle);
        pQueueSubmit(vk->queue, 1, &si, fence);
        vk->unlock_queue(vk->handle);
        pWaitForFences(vk->device, 1, &fence, VK_TRUE, UINT64_MAX);
    } else {
        // The frontend submits.
        vk->set_command_buffers(vk->handle, 1, &cmd);
    }
    vk->set_image(vk->handle, &handoff, 0, NULL, VK_QUEUE_FAMILY_IGNORED);
    video(RETRO_HW_FRAME_BUFFER_VALID, W, H, 0);
    vk->wait_sync_index(vk->handle);
    ++frame;
}

size_t retro_serialize_size(void) { return 4; }
bool retro_serialize(void *data, size_t size)
{
    if (size < 4)
        return false;
    memcpy(data, &frame, 4);
    return true;
}
bool retro_unserialize(const void *data, size_t size)
{
    if (size < 4)
        return false;
    memcpy(&frame, data, 4);
    return true;
}
void retro_cheat_reset(void) {}
void retro_cheat_set(unsigned i, bool e, const char *c) { (void)i, (void)e, (void)c; }
unsigned retro_get_region(void) { return RETRO_REGION_NTSC; }
void *retro_get_memory_data(unsigned id) { (void)id; return NULL; }
size_t retro_get_memory_size(unsigned id) { (void)id; return 0; }
