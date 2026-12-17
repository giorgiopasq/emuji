// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QByteArray>
#include <QImage>
#include <QString>
#include <QStringList>
#include <QVector>

#include <mutex>

#define VK_NO_PROTOTYPES
#include <vulkan/vulkan.h>

#include "libretro.h"
#include "libretro_vulkan.h"

namespace emuji {

// Vulkan rendering for libretro cores that ask for RETRO_HW_CONTEXT_VULKAN.
//
// Like HwRenderer (OpenGL), it runs in the core host process, which has no
// window: there is no swapchain. The frontend side of the libretro Vulkan
// interface is implemented with a single "sync index": every frame the image
// the core hands over with set_image is copied into a host-visible buffer,
// the copy is waited for, and the pixels go through the same shared-memory
// path as software frames. The core may reuse its image as soon as
// video_refresh returns.
//
// The loader (libvulkan.so.1) is opened at run time, so Emuji still starts
// on systems without Vulkan; the core is then told Vulkan isn't available
// and falls back to OpenGL where it can.
//
// EMUJI_VK_DEVICE=<n> picks the physical device (in vkEnumeratePhysicalDevices
// order); otherwise a discrete GPU first, then integrated, then anything else
// (Mesa's software lavapipe last).
class VkRenderer {
public:
    VkRenderer() = default;
    ~VkRenderer();

    VkRenderer(const VkRenderer &) = delete;
    VkRenderer &operator=(const VkRenderer &) = delete;

    // True when a Vulkan loader and at least one device can be found.
    static bool available();
    // The Vulkan devices this computer offers, one line each ("NVIDIA GeForce
    // RTX 5080 (discreta, Vulkan 1.4)"), for bug reports. Empty: no Vulkan.
    static QStringList deviceNames();

    // SET_HW_RENDER with RETRO_HW_CONTEXT_VULKAN. The device is created
    // later, in contextReset, once the core has had its chance to set a
    // negotiation interface.
    bool request(const retro_hw_render_callback *cb);
    // SET_HW_RENDER_CONTEXT_NEGOTIATION_INTERFACE.
    bool setNegotiation(const void *iface);

    bool requested() const { return m_requested; }
    bool active() const { return m_device != VK_NULL_HANDLE; }

    // After retro_load_game: creates instance and device, then calls the
    // core's context_reset. Returns false if Vulkan couldn't be set up.
    bool contextReset();
    void contextDestroy();
    void shutdown();

    // GET_HW_RENDER_INTERFACE.
    const retro_hw_render_interface_vulkan *interface() const { return active() ? &m_iface : nullptr; }

    // video_refresh with RETRO_HW_FRAME_BUFFER_VALID: copies the image the
    // core set into *out. Returns false on errors (see lastError).
    bool readFrame(unsigned width, unsigned height, QImage *out);
    // video_refresh with NULL (duplicated frame): still submits the command
    // buffers and signals the semaphore the core handed over.
    void dupedFrame();

    QString lastError() const { return m_error; }
    QString rendererName() const { return m_renderer; }

private:
    bool createInstance();
    bool pickDevice(VkPhysicalDevice *gpu);
    bool createDevice(VkPhysicalDevice gpu);
    bool ensureReadback(VkDeviceSize bytes);
    bool submit(VkCommandBuffer ours);
    void destroyReadback();

    // libretro callbacks (handle = this)
    static void setImage(void *handle, const retro_vulkan_image *image, uint32_t numSemaphores,
                         const VkSemaphore *semaphores, uint32_t srcQueueFamily);
    static uint32_t getSyncIndex(void *handle);
    static uint32_t getSyncIndexMask(void *handle);
    static void setCommandBuffers(void *handle, uint32_t num, const VkCommandBuffer *cmd);
    static void waitSyncIndex(void *handle);
    static void lockQueue(void *handle);
    static void unlockQueue(void *handle);
    static void setSignalSemaphore(void *handle, VkSemaphore semaphore);
    static VkInstance createInstanceWrapper(void *opaque, const VkInstanceCreateInfo *info);
    static VkDevice createDeviceWrapper(VkPhysicalDevice gpu, void *opaque, const VkDeviceCreateInfo *info);

    retro_hw_render_callback m_cb{};
    bool m_requested = false;
    const retro_hw_render_context_negotiation_interface_vulkan *m_negotiation = nullptr;
    bool m_contextAlive = false;
    bool m_coreMadeDevice = false;

    void *m_lib = nullptr;
    PFN_vkGetInstanceProcAddr m_gipa = nullptr;
    VkInstance m_instance = VK_NULL_HANDLE;
    VkPhysicalDevice m_gpu = VK_NULL_HANDLE;
    VkDevice m_device = VK_NULL_HANDLE;
    VkQueue m_queue = VK_NULL_HANDLE;
    uint32_t m_queueFamily = 0;
    retro_hw_render_interface_vulkan m_iface{};
    std::recursive_mutex m_queueLock;

    // What the core handed over for the current frame.
    retro_vulkan_image m_image{};
    bool m_haveImage = false;
    uint32_t m_srcQueueFamily = VK_QUEUE_FAMILY_IGNORED;
    QVector<VkSemaphore> m_waitSemaphores;
    QVector<VkCommandBuffer> m_coreCommands;
    VkSemaphore m_signalSemaphore = VK_NULL_HANDLE;

    // Readback
    VkCommandPool m_pool = VK_NULL_HANDLE;
    VkCommandBuffer m_cmd = VK_NULL_HANDLE;
    VkFence m_fence = VK_NULL_HANDLE;
    VkBuffer m_buffer = VK_NULL_HANDLE;
    VkDeviceMemory m_memory = VK_NULL_HANDLE;
    VkDeviceSize m_bufferSize = 0;
    void *m_mapped = nullptr;
    bool m_coherent = true;

    QString m_error;
    QString m_renderer;

    struct Functions;
    Functions *m_fn = nullptr;
};

} // namespace emuji
