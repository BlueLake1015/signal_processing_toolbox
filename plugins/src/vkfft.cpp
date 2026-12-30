// Fourier transform on the GPU. Worth it from about 100000 samples; smaller ones are faster without copying them.
#include <XvSignal/XvSigPlugin.hpp>

#include <cstdlib>
#include <cstring>
#include <mutex>
#include <unordered_set>

// VkFFT 1.3.4 loses 40 to 70 kB with every transform that is created. It is compiled here, so that its
// memory functions can be replaced: these ones remember what a transform allocates, and what it did
// not free itself is freed after it.
namespace {
thread_local std::unordered_set<void *> *blocks = nullptr;
void *remember(void *p)
{
    if (p && blocks)
        blocks->insert(p);
    return p;
}
void *forget(void *p)
{
    if (blocks)
        blocks->erase(p);
    return p;
}
struct Watch {
    explicit Watch(std::unordered_set<void *> &own) { blocks = &own; }
    ~Watch() { blocks = nullptr; }
};
} // namespace

#include <vulkan/vulkan.h>
#include <glslang_c_interface.h>
#define malloc(size) remember(std::malloc(size))
#define calloc(count, size) remember(std::calloc(count, size))
#define realloc(p, size) remember(std::realloc(forget(p), size))
#define free(p) std::free(forget(p))
#define VKFFT_BACKEND 0
#include <vkFFT.h>
#undef malloc
#undef calloc
#undef realloc
#undef free

namespace {

struct Gpu {
    std::mutex mutex;
    VkInstance instance = VK_NULL_HANDLE;
    VkPhysicalDevice physical = VK_NULL_HANDLE;
    VkDevice device = VK_NULL_HANDLE;
    VkQueue queue = VK_NULL_HANDLE;
    VkCommandPool pool = VK_NULL_HANDLE;
    uint32_t family = 0;
    bool ready = false;

    static Gpu &get()
    {
        static Gpu *gpu = new Gpu;
        return *gpu;
    }

private:
    Gpu()
    {
        VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
        app.apiVersion = VK_API_VERSION_1_1;
        VkInstanceCreateInfo info{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
        info.pApplicationInfo = &app;
        if (vkCreateInstance(&info, nullptr, &instance) != VK_SUCCESS)
            return;
        uint32_t count = 0;
        vkEnumeratePhysicalDevices(instance, &count, nullptr);
        std::vector<VkPhysicalDevice> devices(count);
        vkEnumeratePhysicalDevices(instance, &count, devices.data());
        int best = -1;
        for (VkPhysicalDevice candidate : devices) {
            VkPhysicalDeviceProperties p;
            vkGetPhysicalDeviceProperties(candidate, &p);
            const int rank = p.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU ? 3 : p.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU ? 2 : 1;
            uint32_t families = 0;
            vkGetPhysicalDeviceQueueFamilyProperties(candidate, &families, nullptr);
            std::vector<VkQueueFamilyProperties> queues(families);
            vkGetPhysicalDeviceQueueFamilyProperties(candidate, &families, queues.data());
            for (uint32_t i = 0; i < families; ++i) {
                if (rank > best && (queues[i].queueFlags & VK_QUEUE_COMPUTE_BIT))
                    best = rank, physical = candidate, family = i;
            }
        }
        if (best < 0)
            return;
        const float priority = 1;
        VkDeviceQueueCreateInfo queueInfo{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
        queueInfo.queueFamilyIndex = family, queueInfo.queueCount = 1, queueInfo.pQueuePriorities = &priority;
        VkDeviceCreateInfo deviceInfo{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
        deviceInfo.queueCreateInfoCount = 1, deviceInfo.pQueueCreateInfos = &queueInfo;
        if (vkCreateDevice(physical, &deviceInfo, nullptr, &device) != VK_SUCCESS)
            return;
        vkGetDeviceQueue(device, family, 0, &queue);
        VkCommandPoolCreateInfo poolInfo{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
        poolInfo.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT, poolInfo.queueFamilyIndex = family;
        ready = vkCreateCommandPool(device, &poolInfo, nullptr, &pool) == VK_SUCCESS;
    }
};

void check(VkResult result, const char *what)
{
    if (result != VK_SUCCESS)
        xvsig::fail(std::string(what) + ": Vulkan error " + std::to_string(int(result)));
}

class Fourier : public xvsig::Instance {
public:
    ~Fourier() override
    {
        Gpu &gpu = Gpu::get();
        std::lock_guard<std::mutex> lock(gpu.mutex);
        if (m_started) {
            Watch watch(m_blocks);
            deleteVkFFT(&m_app);
        }
        for (void *p : m_blocks)
            std::free(p);
        if (m_mapped)
            vkUnmapMemory(gpu.device, m_memory);
        vkDestroyBuffer(gpu.device, m_buffer, nullptr);
        vkFreeMemory(gpu.device, m_memory, nullptr);
        vkDestroyFence(gpu.device, m_fence, nullptr);
        if (m_commands)
            vkFreeCommandBuffers(gpu.device, gpu.pool, 1, &m_commands);
    }
    void start() override
    {
        Gpu &gpu = Gpu::get();
        std::lock_guard<std::mutex> lock(gpu.mutex);
        m_size = (uint64_t(task().size) / 2 + 1) * 2 * sizeof(float);
        VkBufferCreateInfo info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        info.size = m_size, info.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
        check(vkCreateBuffer(gpu.device, &info, nullptr, &m_buffer), "buffer");
        VkMemoryRequirements needs;
        vkGetBufferMemoryRequirements(gpu.device, m_buffer, &needs);
        VkPhysicalDeviceMemoryProperties memory;
        vkGetPhysicalDeviceMemoryProperties(gpu.physical, &memory);
        const VkMemoryPropertyFlags wanted = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
        VkMemoryAllocateInfo allocate{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        allocate.allocationSize = needs.size;
        for (uint32_t i = 0; i < memory.memoryTypeCount; ++i) {
            if ((needs.memoryTypeBits >> i & 1) && (memory.memoryTypes[i].propertyFlags & wanted) == wanted) {
                allocate.memoryTypeIndex = i;
                break;
            }
        }
        check(vkAllocateMemory(gpu.device, &allocate, nullptr, &m_memory), "memory");
        check(vkBindBufferMemory(gpu.device, m_buffer, m_memory, 0), "memory");
        check(vkMapMemory(gpu.device, m_memory, 0, m_size, 0, &m_mapped), "memory");
        VkFenceCreateInfo fence{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        check(vkCreateFence(gpu.device, &fence, nullptr, &m_fence), "fence");
        VkCommandBufferAllocateInfo commands{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        commands.commandPool = gpu.pool, commands.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY, commands.commandBufferCount = 1;
        check(vkAllocateCommandBuffers(gpu.device, &commands, &m_commands), "commands");
        VkFFTConfiguration config{};
        config.FFTdim = 1;
        config.size[0] = uint64_t(task().size);
        config.performR2C = 1;
        config.physicalDevice = &gpu.physical, config.device = &gpu.device, config.queue = &gpu.queue, config.commandPool = &gpu.pool, config.fence = &m_fence;
        config.buffer = &m_buffer, config.bufferSize = &m_size;
        const VkFFTResult result = [&] {
            Watch watch(m_blocks);
            return initializeVkFFT(&m_app, config);
        }();
        if (result != VKFFT_SUCCESS)
            xvsig::fail(std::string("VkFFT: ") + getVkFFTErrorString(result));
        m_started = true;
    }
    void fft(const float *in, float *out, bool inverse) override
    {
        Gpu &gpu = Gpu::get();
        std::lock_guard<std::mutex> lock(gpu.mutex);
        const size_t real = size_t(task().size) * sizeof(float);
        std::memcpy(m_mapped, in, inverse ? m_size : real);
        VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        check(vkBeginCommandBuffer(m_commands, &begin), "commands");
        VkFFTLaunchParams launch{};
        launch.commandBuffer = &m_commands;
        const VkFFTResult result = [&] {
            Watch watch(m_blocks);
            return VkFFTAppend(&m_app, inverse ? 1 : -1, &launch);
        }();
        check(vkEndCommandBuffer(m_commands), "commands");
        if (result != VKFFT_SUCCESS)
            xvsig::fail(std::string("VkFFT: ") + getVkFFTErrorString(result));
        VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        submit.commandBufferCount = 1, submit.pCommandBuffers = &m_commands;
        check(vkQueueSubmit(gpu.queue, 1, &submit, m_fence), "submit");
        check(vkWaitForFences(gpu.device, 1, &m_fence, VK_TRUE, UINT64_MAX), "wait");
        vkResetFences(gpu.device, 1, &m_fence);
        std::memcpy(out, m_mapped, inverse ? real : m_size);
    }

private:
    VkFFTApplication m_app{};
    std::unordered_set<void *> m_blocks;
    VkBuffer m_buffer = VK_NULL_HANDLE;
    VkDeviceMemory m_memory = VK_NULL_HANDLE;
    VkFence m_fence = VK_NULL_HANDLE;
    VkCommandBuffer m_commands = VK_NULL_HANDLE;
    uint64_t m_size = 0;
    void *m_mapped = nullptr;
    bool m_started = false;
};

int32_t available()
{
    return Gpu::get().ready;
}

} // namespace

XVSIG_PLUGIN("vkfft", "1.3", "MIT", "Fourier transform on the GPU, for very long signals", {xvsig::fftOp<Fourier>(10)}, available)
