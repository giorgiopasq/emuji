// SPDX-License-Identifier: GPL-3.0-or-later
#include "VkRenderer.h"
#include "Platform.h"

#include <QLoggingCategory>

#include <algorithm>
#include <cmath>
#include <cstring>

// Vulkan structs are written {sType} and filled field by field.
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"

Q_LOGGING_CATEGORY(lcVk, "emuji.vulkan", QtInfoMsg)

namespace emuji {

// Entry points we use, loaded through vkGetInstanceProcAddr / vkGetDeviceProcAddr.
struct VkRenderer::Functions {
#define VKFN(name) PFN_vk##name name = nullptr;
    // global
    VKFN(CreateInstance)
    VKFN(EnumerateInstanceVersion)
    // instance
    VKFN(DestroyInstance)
    VKFN(EnumeratePhysicalDevices)
    VKFN(GetPhysicalDeviceProperties)
    VKFN(GetPhysicalDeviceQueueFamilyProperties)
    VKFN(GetPhysicalDeviceMemoryProperties)
    VKFN(CreateDevice)
    VKFN(GetDeviceProcAddr)
    // device
    VKFN(DestroyDevice)
    VKFN(GetDeviceQueue)
    VKFN(DeviceWaitIdle)
    VKFN(CreateCommandPool)
    VKFN(DestroyCommandPool)
    VKFN(AllocateCommandBuffers)
    VKFN(ResetCommandBuffer)
    VKFN(BeginCommandBuffer)
    VKFN(EndCommandBuffer)
    VKFN(CmdPipelineBarrier)
    VKFN(CmdCopyImageToBuffer)
    VKFN(QueueSubmit)
    VKFN(CreateFence)
    VKFN(DestroyFence)
    VKFN(WaitForFences)
    VKFN(ResetFences)
    VKFN(CreateBuffer)
    VKFN(DestroyBuffer)
    VKFN(GetBufferMemoryRequirements)
    VKFN(AllocateMemory)
    VKFN(FreeMemory)
    VKFN(BindBufferMemory)
    VKFN(MapMemory)
    VKFN(UnmapMemory)
    VKFN(InvalidateMappedMemoryRanges)
#undef VKFN
};

namespace {

void *openLoader()
{
#ifdef _WIN32
    for (const char *name : {"vulkan-1.dll"}) {
#elif defined(__APPLE__)
    // MoltenVK (Vulkan on Metal), which Emuji.app carries and the emulators
    // that link it find too: the one copy.
    for (const char *name : {"@rpath/libMoltenVK.dylib", "libMoltenVK.dylib"}) {
#else
    for (const char *name : {"libvulkan.so.1", "libvulkan.so"}) {
#endif
        if (void *lib = platform::openLibrary(QString::fromLatin1(name)))
            return lib;
    }
    return nullptr;
}

const char *physicalTypeName(VkPhysicalDeviceType t)
{
    switch (t) {
    case VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU: return "discreta";
    case VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU: return "integrata";
    case VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU: return "virtuale";
    case VK_PHYSICAL_DEVICE_TYPE_CPU: return "software";
    default: return "altro";
    }
}

int deviceRank(VkPhysicalDeviceType t)
{
    switch (t) {
    case VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU: return 0;
    case VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU: return 1;
    case VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU: return 2;
    case VK_PHYSICAL_DEVICE_TYPE_CPU: return 4;
    default: return 3;
    }
}

const VkApplicationInfo *defaultAppInfo()
{
    static const VkApplicationInfo info = {
        VK_STRUCTURE_TYPE_APPLICATION_INFO, nullptr, "Emuji", 1, "Emuji", 1, VK_API_VERSION_1_1,
    };
    return &info;
}

} // namespace

VkRenderer::~VkRenderer()
{
    shutdown();
}

bool VkRenderer::available()
{
    // Cheap probe for SET_HW_RENDER: a loader that can make an instance and
    // sees at least one device. Cached: the answer doesn't change.
    static int cached = -1;
    if (cached >= 0)
        return cached == 1;
    cached = 0;
    void *lib = openLoader();
    if (!lib) {
        qCWarning(lcVk) << "Vulkan not available: the Vulkan loader can't be loaded";
        return false;
    }
    auto gipa = reinterpret_cast<PFN_vkGetInstanceProcAddr>(platform::librarySymbol(lib, "vkGetInstanceProcAddr"));
    auto create = gipa ? reinterpret_cast<PFN_vkCreateInstance>(gipa(VK_NULL_HANDLE, "vkCreateInstance")) : nullptr;
    if (create) {
        VkInstanceCreateInfo ci{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
        ci.pApplicationInfo = defaultAppInfo();
        VkInstance inst = VK_NULL_HANDLE;
        if (create(&ci, nullptr, &inst) == VK_SUCCESS) {
            auto enumerate = reinterpret_cast<PFN_vkEnumeratePhysicalDevices>(gipa(inst, "vkEnumeratePhysicalDevices"));
            uint32_t n = 0;
            if (enumerate && enumerate(inst, &n, nullptr) == VK_SUCCESS && n > 0)
                cached = 1;
            if (auto destroy = reinterpret_cast<PFN_vkDestroyInstance>(gipa(inst, "vkDestroyInstance")))
                destroy(inst, nullptr);
        }
    }
    platform::closeLibrary(lib);
    if (cached != 1)
        qCWarning(lcVk) << "Vulkan not available: no Vulkan graphics card";
    return cached == 1;
}

QStringList VkRenderer::deviceNames()
{
    QStringList names;
    void *lib = openLoader();
    if (!lib)
        return names;
    auto gipa = reinterpret_cast<PFN_vkGetInstanceProcAddr>(platform::librarySymbol(lib, "vkGetInstanceProcAddr"));
    auto create = gipa ? reinterpret_cast<PFN_vkCreateInstance>(gipa(VK_NULL_HANDLE, "vkCreateInstance")) : nullptr;
    VkInstanceCreateInfo ci{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    ci.pApplicationInfo = defaultAppInfo();
    VkInstance inst = VK_NULL_HANDLE;
    if (create && create(&ci, nullptr, &inst) == VK_SUCCESS) {
        auto enumerate = reinterpret_cast<PFN_vkEnumeratePhysicalDevices>(gipa(inst, "vkEnumeratePhysicalDevices"));
        auto props = reinterpret_cast<PFN_vkGetPhysicalDeviceProperties>(gipa(inst, "vkGetPhysicalDeviceProperties"));
        uint32_t n = 0;
        if (enumerate && props && enumerate(inst, &n, nullptr) == VK_SUCCESS && n > 0) {
            QVector<VkPhysicalDevice> devices(static_cast<int>(n));
            if (enumerate(inst, &n, devices.data()) >= 0)
                for (uint32_t i = 0; i < n; ++i) {
                    VkPhysicalDeviceProperties p{};
                    props(devices[int(i)], &p);
                    // In English: the list goes into bug reports.
                    const char *type = p.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU     ? "discrete"
                                       : p.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU ? "integrated"
                                       : p.deviceType == VK_PHYSICAL_DEVICE_TYPE_CPU            ? "software"
                                                                                                  : "other";
                    names << QStringLiteral("%1 (%2, Vulkan %3.%4)")
                                 .arg(QString::fromUtf8(p.deviceName), QLatin1String(type))
                                 .arg(VK_API_VERSION_MAJOR(p.apiVersion))
                                 .arg(VK_API_VERSION_MINOR(p.apiVersion));
                }
        }
        if (auto destroy = reinterpret_cast<PFN_vkDestroyInstance>(gipa(inst, "vkDestroyInstance")))
            destroy(inst, nullptr);
    }
    platform::closeLibrary(lib);
    return names;
}

bool VkRenderer::request(const retro_hw_render_callback *cb)
{
    if (!cb || cb->context_type != RETRO_HW_CONTEXT_VULKAN || !available())
        return false;
    m_cb = *cb;
    m_requested = true;
    return true;
}

bool VkRenderer::setNegotiation(const void *iface)
{
    const auto *n = static_cast<const retro_hw_render_context_negotiation_interface_vulkan *>(iface);
    if (!n || n->interface_type != RETRO_HW_RENDER_CONTEXT_NEGOTIATION_INTERFACE_VULKAN)
        return false;
    m_negotiation = n;
    return true;
}

// ---------------------------------------------------------------------------
// Instance and device
// ---------------------------------------------------------------------------

VkInstance VkRenderer::createInstanceWrapper(void *opaque, const VkInstanceCreateInfo *info)
{
    auto *self = static_cast<VkRenderer *>(opaque);
    // Headless: no surface extensions to add.
    VkInstance inst = VK_NULL_HANDLE;
    if (self->m_fn->CreateInstance(info, nullptr, &inst) != VK_SUCCESS)
        return VK_NULL_HANDLE;
    return inst;
}

VkDevice VkRenderer::createDeviceWrapper(VkPhysicalDevice gpu, void *opaque, const VkDeviceCreateInfo *info)
{
    auto *self = static_cast<VkRenderer *>(opaque);
    VkDevice dev = VK_NULL_HANDLE;
    if (self->m_fn->CreateDevice(gpu, info, nullptr, &dev) != VK_SUCCESS)
        return VK_NULL_HANDLE;
    return dev;
}

bool VkRenderer::createInstance()
{
    m_lib = openLoader();
    if (!m_lib) {
        m_error = QStringLiteral("Vulkan loader not found");
        return false;
    }
    m_gipa = reinterpret_cast<PFN_vkGetInstanceProcAddr>(platform::librarySymbol(m_lib, "vkGetInstanceProcAddr"));
    if (!m_gipa) {
        m_error = QStringLiteral("vkGetInstanceProcAddr missing");
        return false;
    }
    m_fn = new Functions;
    m_fn->CreateInstance = reinterpret_cast<PFN_vkCreateInstance>(m_gipa(VK_NULL_HANDLE, "vkCreateInstance"));
    m_fn->EnumerateInstanceVersion =
        reinterpret_cast<PFN_vkEnumerateInstanceVersion>(m_gipa(VK_NULL_HANDLE, "vkEnumerateInstanceVersion"));

    const VkApplicationInfo *app = nullptr;
    if (m_negotiation && m_negotiation->get_application_info)
        app = m_negotiation->get_application_info();
    if (!app)
        app = defaultAppInfo();

    if (m_negotiation && m_negotiation->interface_version >= 2 && m_negotiation->create_instance)
        m_instance = m_negotiation->create_instance(m_gipa, app, &VkRenderer::createInstanceWrapper, this);
    if (m_instance == VK_NULL_HANDLE) {
        VkInstanceCreateInfo ci{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
        ci.pApplicationInfo = app;
        if (m_fn->CreateInstance(&ci, nullptr, &m_instance) != VK_SUCCESS) {
            m_error = QStringLiteral("vkCreateInstance failed");
            m_instance = VK_NULL_HANDLE;
            return false;
        }
    }
#define INST(name) m_fn->name = reinterpret_cast<PFN_vk##name>(m_gipa(m_instance, "vk" #name));
    INST(DestroyInstance)
    INST(EnumeratePhysicalDevices)
    INST(GetPhysicalDeviceProperties)
    INST(GetPhysicalDeviceQueueFamilyProperties)
    INST(GetPhysicalDeviceMemoryProperties)
    INST(CreateDevice)
    INST(GetDeviceProcAddr)
#undef INST
    return m_fn->EnumeratePhysicalDevices && m_fn->CreateDevice && m_fn->GetDeviceProcAddr;
}

bool VkRenderer::pickDevice(VkPhysicalDevice *gpu)
{
    uint32_t n = 0;
    m_fn->EnumeratePhysicalDevices(m_instance, &n, nullptr);
    QVector<VkPhysicalDevice> devices(static_cast<int>(n));
    if (n == 0 || m_fn->EnumeratePhysicalDevices(m_instance, &n, devices.data()) < 0) {
        m_error = QStringLiteral("No Vulkan device");
        return false;
    }
    devices.resize(int(n));
    int best = -1, bestRank = 99;
    bool forcedOk = false;
    const int forced = qEnvironmentVariableIntValue("EMUJI_VK_DEVICE", &forcedOk);
    for (int i = 0; i < devices.size(); ++i) {
        VkPhysicalDeviceProperties p{};
        m_fn->GetPhysicalDeviceProperties(devices[i], &p);
        qCInfo(lcVk).noquote() << QStringLiteral("Device %1: %2 (%3, Vulkan %4.%5)")
                                      .arg(i)
                                      .arg(QString::fromUtf8(p.deviceName))
                                      .arg(QLatin1String(physicalTypeName(p.deviceType)))
                                      .arg(VK_API_VERSION_MAJOR(p.apiVersion))
                                      .arg(VK_API_VERSION_MINOR(p.apiVersion));
        if (forcedOk) {
            if (i == forced)
                best = i;
            continue;
        }
        if (deviceRank(p.deviceType) < bestRank) {
            bestRank = deviceRank(p.deviceType);
            best = i;
        }
    }
    if (best < 0) {
        m_error = QStringLiteral("EMUJI_VK_DEVICE=%1: no such device").arg(forced);
        return false;
    }
    *gpu = devices[best];
    return true;
}

bool VkRenderer::createDevice(VkPhysicalDevice gpu)
{
    // 1. The core's own device creation (v2, then v1), so it gets the
    //    features and extensions it needs.
    retro_vulkan_context ctx{};
    if (m_negotiation && m_negotiation->interface_version >= 2 && m_negotiation->create_device2) {
        m_coreMadeDevice = m_negotiation->create_device2(&ctx, m_instance, gpu, VK_NULL_HANDLE, m_gipa,
                                                          &VkRenderer::createDeviceWrapper, this);
        if (!m_coreMadeDevice) {
            // The spec's fallback: let the core pick the GPU.
            ctx = {};
            m_coreMadeDevice = m_negotiation->create_device2(&ctx, m_instance, VK_NULL_HANDLE, VK_NULL_HANDLE, m_gipa,
                                                              &VkRenderer::createDeviceWrapper, this);
        }
    } else if (m_negotiation && m_negotiation->create_device) {
        m_coreMadeDevice = m_negotiation->create_device(&ctx, m_instance, gpu, VK_NULL_HANDLE, m_gipa, nullptr, 0,
                                                         nullptr, 0, nullptr);
    }
    if (m_coreMadeDevice) {
        m_gpu = ctx.gpu;
        m_device = ctx.device;
        m_queue = ctx.queue;
        m_queueFamily = ctx.queue_family_index;
    } else {
        // 2. Ours: one queue that does graphics and compute.
        uint32_t nq = 0;
        m_fn->GetPhysicalDeviceQueueFamilyProperties(gpu, &nq, nullptr);
        QVector<VkQueueFamilyProperties> families(static_cast<int>(nq));
        m_fn->GetPhysicalDeviceQueueFamilyProperties(gpu, &nq, families.data());
        int family = -1;
        for (int i = 0; i < families.size(); ++i) {
            const auto want = VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT;
            if ((families[i].queueFlags & want) == want) {
                family = i;
                break;
            }
        }
        if (family < 0) {
            m_error = QStringLiteral("No graphics+compute queue");
            return false;
        }
        const float priority = 1.0f;
        VkDeviceQueueCreateInfo qi{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
        qi.queueFamilyIndex = uint32_t(family);
        qi.queueCount = 1;
        qi.pQueuePriorities = &priority;
        VkDeviceCreateInfo di{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
        di.queueCreateInfoCount = 1;
        di.pQueueCreateInfos = &qi;
        if (m_fn->CreateDevice(gpu, &di, nullptr, &m_device) != VK_SUCCESS) {
            m_error = QStringLiteral("vkCreateDevice failed");
            m_device = VK_NULL_HANDLE;
            return false;
        }
        m_gpu = gpu;
        m_queueFamily = uint32_t(family);
    }
    if (m_device == VK_NULL_HANDLE) {
        m_error = QStringLiteral("The core created no Vulkan device");
        return false;
    }

#define DEV(name) m_fn->name = reinterpret_cast<PFN_vk##name>(m_fn->GetDeviceProcAddr(m_device, "vk" #name));
    DEV(DestroyDevice)
    DEV(GetDeviceQueue)
    DEV(DeviceWaitIdle)
    DEV(CreateCommandPool)
    DEV(DestroyCommandPool)
    DEV(AllocateCommandBuffers)
    DEV(ResetCommandBuffer)
    DEV(BeginCommandBuffer)
    DEV(EndCommandBuffer)
    DEV(CmdPipelineBarrier)
    DEV(CmdCopyImageToBuffer)
    DEV(QueueSubmit)
    DEV(CreateFence)
    DEV(DestroyFence)
    DEV(WaitForFences)
    DEV(ResetFences)
    DEV(CreateBuffer)
    DEV(DestroyBuffer)
    DEV(GetBufferMemoryRequirements)
    DEV(AllocateMemory)
    DEV(FreeMemory)
    DEV(BindBufferMemory)
    DEV(MapMemory)
    DEV(UnmapMemory)
    DEV(InvalidateMappedMemoryRanges)
#undef DEV
    if (m_queue == VK_NULL_HANDLE)
        m_fn->GetDeviceQueue(m_device, m_queueFamily, 0, &m_queue);

    VkPhysicalDeviceProperties p{};
    m_fn->GetPhysicalDeviceProperties(m_gpu, &p);
    m_renderer = QStringLiteral("Vulkan %1.%2 (%3)")
                     .arg(VK_API_VERSION_MAJOR(p.apiVersion))
                     .arg(VK_API_VERSION_MINOR(p.apiVersion))
                     .arg(QString::fromUtf8(p.deviceName));
    qCInfo(lcVk).noquote() << "Vulkan:" << QString::fromUtf8(p.deviceName)
                           << (m_coreMadeDevice ? "(device created by the core)" : "");

    VkCommandPoolCreateInfo pi{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    pi.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    pi.queueFamilyIndex = m_queueFamily;
    VkCommandBufferAllocateInfo ai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    ai.commandBufferCount = 1;
    VkFenceCreateInfo fi{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    if (m_fn->CreateCommandPool(m_device, &pi, nullptr, &m_pool) != VK_SUCCESS
        || (ai.commandPool = m_pool, m_fn->AllocateCommandBuffers(m_device, &ai, &m_cmd)) != VK_SUCCESS
        || m_fn->CreateFence(m_device, &fi, nullptr, &m_fence) != VK_SUCCESS) {
        m_error = QStringLiteral("Vulkan command pool, buffer or fence failed");
        return false;
    }

    m_iface = {};
    m_iface.interface_type = RETRO_HW_RENDER_INTERFACE_VULKAN;
    m_iface.interface_version = RETRO_HW_RENDER_INTERFACE_VULKAN_VERSION;
    m_iface.handle = this;
    m_iface.instance = m_instance;
    m_iface.gpu = m_gpu;
    m_iface.device = m_device;
    m_iface.get_device_proc_addr = m_fn->GetDeviceProcAddr;
    m_iface.get_instance_proc_addr = m_gipa;
    m_iface.queue = m_queue;
    m_iface.queue_index = m_queueFamily;
    m_iface.set_image = &VkRenderer::setImage;
    m_iface.get_sync_index = &VkRenderer::getSyncIndex;
    m_iface.get_sync_index_mask = &VkRenderer::getSyncIndexMask;
    m_iface.set_command_buffers = &VkRenderer::setCommandBuffers;
    m_iface.wait_sync_index = &VkRenderer::waitSyncIndex;
    m_iface.lock_queue = &VkRenderer::lockQueue;
    m_iface.unlock_queue = &VkRenderer::unlockQueue;
    m_iface.set_signal_semaphore = &VkRenderer::setSignalSemaphore;
    return true;
}

bool VkRenderer::contextReset()
{
    if (!m_requested || m_contextAlive)
        return m_contextAlive;
    if (!active()) {
        VkPhysicalDevice gpu = VK_NULL_HANDLE;
        if (!createInstance() || !pickDevice(&gpu) || !createDevice(gpu)) {
            qCWarning(lcVk).noquote() << "Vulkan not available:" << m_error;
            shutdown();
            return false;
        }
    }
    if (m_cb.context_reset)
        m_cb.context_reset();
    m_contextAlive = true;
    return true;
}

void VkRenderer::contextDestroy()
{
    if (!m_contextAlive)
        return;
    if (m_device && m_fn->DeviceWaitIdle)
        m_fn->DeviceWaitIdle(m_device);
    if (m_cb.context_destroy)
        m_cb.context_destroy();
    m_contextAlive = false;
}

void VkRenderer::destroyReadback()
{
    if (!m_device)
        return;
    if (m_mapped)
        m_fn->UnmapMemory(m_device, m_memory);
    if (m_buffer)
        m_fn->DestroyBuffer(m_device, m_buffer, nullptr);
    if (m_memory)
        m_fn->FreeMemory(m_device, m_memory, nullptr);
    m_mapped = nullptr;
    m_buffer = VK_NULL_HANDLE;
    m_memory = VK_NULL_HANDLE;
    m_bufferSize = 0;
}

void VkRenderer::shutdown()
{
    contextDestroy();
    if (m_device) {
        m_fn->DeviceWaitIdle(m_device);
        destroyReadback();
        if (m_fence)
            m_fn->DestroyFence(m_device, m_fence, nullptr);
        if (m_pool)
            m_fn->DestroyCommandPool(m_device, m_pool, nullptr);
        m_fence = VK_NULL_HANDLE;
        m_pool = VK_NULL_HANDLE;
        m_cmd = VK_NULL_HANDLE;
    }
    // The core frees what it made besides the device (spec: before the
    // instance goes, and only if it created the device).
    if (m_coreMadeDevice && m_negotiation && m_negotiation->destroy_device)
        m_negotiation->destroy_device();
    if (m_device) {
        m_fn->DestroyDevice(m_device, nullptr);
        m_device = VK_NULL_HANDLE;
    }
    if (m_instance) {
        m_fn->DestroyInstance(m_instance, nullptr);
        m_instance = VK_NULL_HANDLE;
    }
    delete m_fn;
    m_fn = nullptr;
    if (m_lib) {
        platform::closeLibrary(m_lib);
        m_lib = nullptr;
    }
    m_coreMadeDevice = false;
    m_queue = VK_NULL_HANDLE;
    m_gpu = VK_NULL_HANDLE;
    m_iface = {};
    m_haveImage = false;
    m_waitSemaphores.clear();
    m_coreCommands.clear();
    m_signalSemaphore = VK_NULL_HANDLE;
}

// ---------------------------------------------------------------------------
// The interface the core calls
// ---------------------------------------------------------------------------

void VkRenderer::setImage(void *handle, const retro_vulkan_image *image, uint32_t numSemaphores,
                          const VkSemaphore *semaphores, uint32_t srcQueueFamily)
{
    auto *self = static_cast<VkRenderer *>(handle);
    if (!image) {
        self->m_haveImage = false;
        return;
    }
    // The struct is valid until video_refresh returns; its pNext isn't used.
    self->m_image = *image;
    self->m_image.create_info.pNext = nullptr;
    self->m_haveImage = true;
    self->m_srcQueueFamily = srcQueueFamily;
    self->m_waitSemaphores.clear();
    for (uint32_t i = 0; i < numSemaphores && semaphores; ++i)
        self->m_waitSemaphores.append(semaphores[i]);
}

uint32_t VkRenderer::getSyncIndex(void *)
{
    return 0; // one frame in flight, always finished before the next
}

uint32_t VkRenderer::getSyncIndexMask(void *)
{
    return 1;
}

void VkRenderer::setCommandBuffers(void *handle, uint32_t num, const VkCommandBuffer *cmd)
{
    auto *self = static_cast<VkRenderer *>(handle);
    for (uint32_t i = 0; i < num && cmd; ++i)
        self->m_coreCommands.append(cmd[i]);
}

void VkRenderer::waitSyncIndex(void *)
{
    // Every submission of ours is waited for before video_refresh returns.
}

void VkRenderer::lockQueue(void *handle)
{
    static_cast<VkRenderer *>(handle)->m_queueLock.lock();
}

void VkRenderer::unlockQueue(void *handle)
{
    static_cast<VkRenderer *>(handle)->m_queueLock.unlock();
}

void VkRenderer::setSignalSemaphore(void *handle, VkSemaphore semaphore)
{
    static_cast<VkRenderer *>(handle)->m_signalSemaphore = semaphore;
}

// ---------------------------------------------------------------------------
// Readback
// ---------------------------------------------------------------------------

bool VkRenderer::ensureReadback(VkDeviceSize bytes)
{
    if (m_buffer && m_bufferSize >= bytes)
        return true;
    destroyReadback();
    VkBufferCreateInfo bi{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    bi.size = bytes;
    bi.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    bi.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    if (m_fn->CreateBuffer(m_device, &bi, nullptr, &m_buffer) != VK_SUCCESS) {
        m_error = QStringLiteral("vkCreateBuffer failed");
        m_buffer = VK_NULL_HANDLE;
        return false;
    }
    VkMemoryRequirements req{};
    m_fn->GetBufferMemoryRequirements(m_device, m_buffer, &req);
    VkPhysicalDeviceMemoryProperties mp{};
    m_fn->GetPhysicalDeviceMemoryProperties(m_gpu, &mp);
    // Host-visible, cached if possible (we read it), coherent if possible.
    int chosen = -1, chosenScore = -1;
    for (uint32_t i = 0; i < mp.memoryTypeCount; ++i) {
        const auto f = mp.memoryTypes[i].propertyFlags;
        if (!(req.memoryTypeBits & (1u << i)) || !(f & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT))
            continue;
        const int score = ((f & VK_MEMORY_PROPERTY_HOST_CACHED_BIT) ? 2 : 0)
            + ((f & VK_MEMORY_PROPERTY_HOST_COHERENT_BIT) ? 1 : 0);
        if (score > chosenScore) {
            chosen = int(i);
            chosenScore = score;
        }
    }
    if (chosen < 0) {
        m_error = QStringLiteral("No host-visible Vulkan memory");
        destroyReadback();
        return false;
    }
    m_coherent = mp.memoryTypes[chosen].propertyFlags & VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    VkMemoryAllocateInfo mi{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    mi.allocationSize = req.size;
    mi.memoryTypeIndex = uint32_t(chosen);
    if (m_fn->AllocateMemory(m_device, &mi, nullptr, &m_memory) != VK_SUCCESS
        || m_fn->BindBufferMemory(m_device, m_buffer, m_memory, 0) != VK_SUCCESS
        || m_fn->MapMemory(m_device, m_memory, 0, VK_WHOLE_SIZE, 0, &m_mapped) != VK_SUCCESS) {
        m_error = QStringLiteral("Vulkan readback memory failed");
        destroyReadback();
        return false;
    }
    m_bufferSize = bytes;
    return true;
}

// Submits the core's pending command buffers (first), then ours, waiting for
// the core's semaphores and signalling its semaphore; waits for completion.
bool VkRenderer::submit(VkCommandBuffer ours)
{
    QVector<VkCommandBuffer> cmds = m_coreCommands;
    if (ours)
        cmds.append(ours);
    // Semaphores are ignored when the core passed command buffers (spec).
    const bool waitSems = m_coreCommands.isEmpty() && !m_waitSemaphores.isEmpty();
    QVector<VkPipelineStageFlags> stages(m_waitSemaphores.size(), VK_PIPELINE_STAGE_ALL_COMMANDS_BIT);
    VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    si.commandBufferCount = uint32_t(cmds.size());
    si.pCommandBuffers = cmds.constData();
    if (waitSems) {
        si.waitSemaphoreCount = uint32_t(m_waitSemaphores.size());
        si.pWaitSemaphores = m_waitSemaphores.constData();
        si.pWaitDstStageMask = stages.constData();
    }
    if (m_signalSemaphore) {
        si.signalSemaphoreCount = 1;
        si.pSignalSemaphores = &m_signalSemaphore;
    }
    m_coreCommands.clear();
    m_waitSemaphores.clear(); // waited for once (spec)
    m_signalSemaphore = VK_NULL_HANDLE;

    if (si.commandBufferCount == 0 && si.waitSemaphoreCount == 0 && si.signalSemaphoreCount == 0)
        return true;
    m_fn->ResetFences(m_device, 1, &m_fence);
    VkResult r;
    {
        std::lock_guard<std::recursive_mutex> lock(m_queueLock);
        r = m_fn->QueueSubmit(m_queue, 1, &si, m_fence);
    }
    if (r != VK_SUCCESS) {
        m_error = QStringLiteral("vkQueueSubmit failed (%1)").arg(int(r));
        return false;
    }
    r = m_fn->WaitForFences(m_device, 1, &m_fence, VK_TRUE, 5'000'000'000ull);
    if (r != VK_SUCCESS) {
        m_error = QStringLiteral("Vulkan frame not finished (%1)").arg(int(r));
        return false;
    }
    return true;
}

void VkRenderer::dupedFrame()
{
    if (active() && (!m_coreCommands.isEmpty() || m_signalSemaphore))
        submit(VK_NULL_HANDLE);
}

bool VkRenderer::readFrame(unsigned width, unsigned height, QImage *out)
{
    if (!active() || !m_haveImage || width == 0 || height == 0) {
        m_error = QStringLiteral("No Vulkan image for this frame");
        dupedFrame();
        return false;
    }
    const VkImage image = m_image.create_info.image;
    const VkFormat format = m_image.create_info.format;
    int bpp = 4;
    switch (format) {
    case VK_FORMAT_R8G8B8A8_UNORM:
    case VK_FORMAT_R8G8B8A8_SRGB:
    case VK_FORMAT_B8G8R8A8_UNORM:
    case VK_FORMAT_B8G8R8A8_SRGB:
    case VK_FORMAT_A8B8G8R8_UNORM_PACK32:
    case VK_FORMAT_A8B8G8R8_SRGB_PACK32:
    case VK_FORMAT_A2B10G10R10_UNORM_PACK32:
    case VK_FORMAT_A2R10G10B10_UNORM_PACK32:
        break;
    case VK_FORMAT_R16G16B16A16_SFLOAT:
    case VK_FORMAT_R16G16B16A16_UNORM:
        bpp = 8;
        break;
    default:
        m_error = QStringLiteral("Unsupported Vulkan image format %1").arg(int(format));
        dupedFrame();
        return false;
    }
    if (!ensureReadback(VkDeviceSize(width) * height * bpp)) {
        dupedFrame();
        return false;
    }

    const auto &range = m_image.create_info.subresourceRange;
    const VkImageLayout layout = m_image.image_layout;
    const bool general = layout == VK_IMAGE_LAYOUT_GENERAL;
    const bool transfer = m_srcQueueFamily != VK_QUEUE_FAMILY_IGNORED && m_srcQueueFamily != m_queueFamily;

    m_fn->ResetCommandBuffer(m_cmd, 0);
    VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    m_fn->BeginCommandBuffer(m_cmd, &bi);

    VkImageMemoryBarrier to{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    to.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT;
    to.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    to.oldLayout = layout;
    to.newLayout = general ? VK_IMAGE_LAYOUT_GENERAL : VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    to.srcQueueFamilyIndex = transfer ? m_srcQueueFamily : VK_QUEUE_FAMILY_IGNORED;
    to.dstQueueFamilyIndex = transfer ? m_queueFamily : VK_QUEUE_FAMILY_IGNORED;
    to.image = image;
    to.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, range.baseMipLevel, 1, range.baseArrayLayer, 1};
    m_fn->CmdPipelineBarrier(m_cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0,
                             nullptr, 1, &to);

    VkBufferImageCopy copy{};
    copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, range.baseMipLevel, range.baseArrayLayer, 1};
    copy.imageExtent = {width, height, 1};
    m_fn->CmdCopyImageToBuffer(m_cmd, image, to.newLayout, m_buffer, 1, &copy);

    // Back to the core's layout (and queue family, if it was elsewhere).
    VkImageMemoryBarrier back = to;
    back.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    back.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    back.oldLayout = to.newLayout;
    back.newLayout = layout;
    back.srcQueueFamilyIndex = to.dstQueueFamilyIndex;
    back.dstQueueFamilyIndex = to.srcQueueFamilyIndex;
    VkBufferMemoryBarrier host{VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER};
    host.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    host.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
    host.srcQueueFamilyIndex = host.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    host.buffer = m_buffer;
    host.size = VK_WHOLE_SIZE;
    m_fn->CmdPipelineBarrier(m_cmd, VK_PIPELINE_STAGE_TRANSFER_BIT,
                             VK_PIPELINE_STAGE_ALL_COMMANDS_BIT | VK_PIPELINE_STAGE_HOST_BIT, 0, 0, nullptr, 1, &host,
                             1, &back);
    m_fn->EndCommandBuffer(m_cmd);

    if (!submit(m_cmd))
        return false;
    if (!m_coherent) {
        VkMappedMemoryRange mr{VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE};
        mr.memory = m_memory;
        mr.size = VK_WHOLE_SIZE;
        m_fn->InvalidateMappedMemoryRanges(m_device, 1, &mr);
    }

    if (out->width() != int(width) || out->height() != int(height) || out->format() != QImage::Format_RGB32)
        *out = QImage(int(width), int(height), QImage::Format_RGB32);
    const auto *src = static_cast<const uint8_t *>(m_mapped);
    for (unsigned y = 0; y < height; ++y) {
        auto *dst = reinterpret_cast<uint32_t *>(out->scanLine(int(y)));
        const uint8_t *line = src + size_t(y) * width * bpp;
        for (unsigned x = 0; x < width; ++x) {
            const uint8_t *p = line + size_t(x) * bpp;
            uint32_t r, g, b;
            switch (format) {
            case VK_FORMAT_B8G8R8A8_UNORM:
            case VK_FORMAT_B8G8R8A8_SRGB:
                b = p[0], g = p[1], r = p[2];
                break;
            case VK_FORMAT_A2B10G10R10_UNORM_PACK32: {
                uint32_t v;
                std::memcpy(&v, p, 4);
                r = (v & 0x3FF) >> 2, g = ((v >> 10) & 0x3FF) >> 2, b = ((v >> 20) & 0x3FF) >> 2;
                break;
            }
            case VK_FORMAT_A2R10G10B10_UNORM_PACK32: {
                uint32_t v;
                std::memcpy(&v, p, 4);
                b = (v & 0x3FF) >> 2, g = ((v >> 10) & 0x3FF) >> 2, r = ((v >> 20) & 0x3FF) >> 2;
                break;
            }
            case VK_FORMAT_R16G16B16A16_UNORM:
                r = p[1], g = p[3], b = p[5]; // high bytes
                break;
            case VK_FORMAT_R16G16B16A16_SFLOAT: {
                auto half = [](const uint8_t *h) {
                    uint16_t v;
                    std::memcpy(&v, h, 2);
                    const int e = (v >> 10) & 0x1F;
                    const float m = float(v & 0x3FF);
                    const float f = e == 0 ? m / 1024.f / 16384.f : (1.f + m / 1024.f) * std::ldexp(1.f, e - 15);
                    return uint32_t(std::clamp(f, 0.f, 1.f) * 255.f + 0.5f);
                };
                r = half(p), g = half(p + 2), b = half(p + 4);
                break;
            }
            default: // RGBA8 and ABGR8 packed: bytes R, G, B, A
                r = p[0], g = p[1], b = p[2];
                break;
            }
            dst[x] = 0xFF000000u | (r << 16) | (g << 8) | b;
        }
    }
    return true;
}

} // namespace emuji
