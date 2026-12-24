// A shader being tried, on Vulkan (shadergpu.h): SPIR-V, what it declares
// read out of it (spirvread.hpp), drawn into a picture of its own and read
// back. One thing at a time and nothing under way between two calls: each
// draw is waited for. A large or slow picture is drawn in strips, each
// handed to the GPU on its own, so that the GPU gets to blit's window (and
// everyone else's) between them.
#include "shadergpu.h"

#include <vulkan/vulkan.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <memory>
#include <string>
#include <vector>

#include "spirvread.hpp"
#include "vulkan_pick.hpp"

// (As gpu_vulkan.cpp: Vulkan's structures start at zero, and what is not named stays so.)
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"

namespace {

using blit::SpirvBinding;
using blit::SpirvKind;

constexpr VkFormat kFormat = VK_FORMAT_R8G8B8A8_UNORM;
constexpr VkDeviceSize kStorageBytes = 4u << 20;  // a storage buffer's (zeros: nothing fills one)
constexpr int kMostStrips = 64;
constexpr uint64_t kStripNs = 8'000'000;  // about how long a strip may take

uint64_t now() {
    timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return static_cast<uint64_t>(ts.tv_sec) * 1000000000ull + static_cast<uint64_t>(ts.tv_nsec);
}

struct Buffer {
    VkBuffer buf = VK_NULL_HANDLE;
    VkDeviceMemory mem = VK_NULL_HANDLE;
    uint8_t* map = nullptr;
    VkDeviceSize size = 0;
};
struct Image {
    VkImage img = VK_NULL_HANDLE;
    VkDeviceMemory mem = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;
    VkFormat format = VK_FORMAT_UNDEFINED;
    int w = 0, h = 0;
};

// SPIR-V's ImageFormat as Vulkan's (those of floats; Unknown: one wide
// enough for any colour).
VkFormat storage_format(uint32_t spirv) {
    switch (spirv) {
        case 0: case 2: return VK_FORMAT_R16G16B16A16_SFLOAT;
        case 1: return VK_FORMAT_R32G32B32A32_SFLOAT;
        case 3: return VK_FORMAT_R32_SFLOAT;
        case 4: return VK_FORMAT_R8G8B8A8_UNORM;
        case 5: return VK_FORMAT_R8G8B8A8_SNORM;
        case 6: return VK_FORMAT_R32G32_SFLOAT;
        case 7: return VK_FORMAT_R16G16_SFLOAT;
        case 8: return VK_FORMAT_B10G11R11_UFLOAT_PACK32;
        case 9: return VK_FORMAT_R16_SFLOAT;
        case 10: return VK_FORMAT_R16G16B16A16_UNORM;
        case 11: return VK_FORMAT_A2B10G10R10_UNORM_PACK32;
        case 12: return VK_FORMAT_R16G16_UNORM;
        case 13: return VK_FORMAT_R8G8_UNORM;
        case 14: return VK_FORMAT_R16_UNORM;
        case 15: return VK_FORMAT_R8_UNORM;
        default: return VK_FORMAT_UNDEFINED;
    }
}

VkDescriptorType descriptor(SpirvKind k) {
    switch (k) {
        case SpirvKind::kStorage: return VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        case SpirvKind::kSampled: return VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
        case SpirvKind::kSampler: return VK_DESCRIPTOR_TYPE_SAMPLER;
        case SpirvKind::kCombined: return VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        case SpirvKind::kImage: return VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
        default: return VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    }
}

// A shader taken: its pipeline, and a thing for each of its bindings.
struct Program {
    blit::SpirvShader has;
    bool compute = false;
    std::vector<Buffer> buffers;  // by binding (empty for what is no buffer)
    std::vector<Image> images;    // likewise: a picture given, or one it writes
    std::vector<uint8_t> push;
    std::vector<VkDescriptorSetLayout> layouts;
    std::vector<VkDescriptorSet> sets;
    VkDescriptorPool pool = VK_NULL_HANDLE;
    VkPipelineLayout layout = VK_NULL_HANDLE;
    VkPipeline pipeline = VK_NULL_HANDLE;
    int strips = 8;  // (the first draw's: nothing is known of how long it takes)
};

}  // namespace

struct BlitShaderGpu {
    VkInstance instance = VK_NULL_HANDLE;
    VkPhysicalDevice phys = VK_NULL_HANDLE;
    VkDevice dev = VK_NULL_HANDLE;
    uint32_t family = 0;
    VkQueue queue = VK_NULL_HANDLE;
    VkPhysicalDeviceMemoryProperties memory{};
    VkPhysicalDeviceLimits limits{};
    VkCommandPool commands = VK_NULL_HANDLE;
    VkCommandBuffer cb = VK_NULL_HANDLE;
    VkFence fence = VK_NULL_HANDLE;
    VkSampler sampler = VK_NULL_HANDLE;
    VkRenderPass pass = VK_NULL_HANDLE;
    VkFramebuffer frame = VK_NULL_HANDLE;
    Image target;
    Buffer readback;
    bool lost = false;
    std::unique_ptr<Program> program;
    char name[VK_MAX_PHYSICAL_DEVICE_NAME_SIZE + 16] = "";
};

namespace {

int fail(BlitShaderGpu* g, char* err, size_t size, const char* what, VkResult why = VK_SUCCESS) {
    if (why == VK_ERROR_DEVICE_LOST) g->lost = true;
    if (err && size) {
        if (why != VK_SUCCESS) std::snprintf(err, size, "%s (VkResult %d)", what, static_cast<int>(why));
        else std::snprintf(err, size, "%s", what);
    }
    return g->lost ? -1 : 0;
}

VkDeviceMemory allocate(BlitShaderGpu* g, const VkMemoryRequirements& req, VkMemoryPropertyFlags need, VkMemoryPropertyFlags want) {
    for (const VkMemoryPropertyFlags flags : {need | want, need})
        for (uint32_t i = 0; i < g->memory.memoryTypeCount; ++i) {
            if (!(req.memoryTypeBits & 1u << i) || (g->memory.memoryTypes[i].propertyFlags & flags) != flags) continue;
            VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
            ai.allocationSize = req.size;
            ai.memoryTypeIndex = i;
            VkDeviceMemory m = VK_NULL_HANDLE;
            if (vkAllocateMemory(g->dev, &ai, nullptr, &m) == VK_SUCCESS) return m;
        }
    return VK_NULL_HANDLE;
}

void drop(BlitShaderGpu* g, Buffer& b) {
    vkDestroyBuffer(g->dev, b.buf, nullptr);
    vkFreeMemory(g->dev, b.mem, nullptr);
    b = {};
}
void drop(BlitShaderGpu* g, Image& i) {
    vkDestroyImageView(g->dev, i.view, nullptr);
    vkDestroyImage(g->dev, i.img, nullptr);
    vkFreeMemory(g->dev, i.mem, nullptr);
    i = {};
}

// (Mapped and zeros. cached: read by the CPU.)
bool make(BlitShaderGpu* g, Buffer& b, VkDeviceSize size, VkBufferUsageFlags use, bool cached) {
    VkBufferCreateInfo bi{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    bi.size = size;
    bi.usage = use;
    if (vkCreateBuffer(g->dev, &bi, nullptr, &b.buf) != VK_SUCCESS) return false;
    VkMemoryRequirements req;
    vkGetBufferMemoryRequirements(g->dev, b.buf, &req);
    b.mem = allocate(g, req, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, cached ? VK_MEMORY_PROPERTY_HOST_CACHED_BIT : 0);
    void* map = nullptr;
    if (!b.mem || vkBindBufferMemory(g->dev, b.buf, b.mem, 0) != VK_SUCCESS || vkMapMemory(g->dev, b.mem, 0, VK_WHOLE_SIZE, 0, &map) != VK_SUCCESS) return drop(g, b), false;
    b.map = static_cast<uint8_t*>(map), b.size = size;
    std::memset(b.map, 0, static_cast<size_t>(size));
    return true;
}

bool make(BlitShaderGpu* g, Image& i, int w, int h, VkFormat format, VkImageUsageFlags use) {
    VkImageCreateInfo ii{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    ii.imageType = VK_IMAGE_TYPE_2D;
    ii.format = format;
    ii.extent = {static_cast<uint32_t>(w), static_cast<uint32_t>(h), 1};
    ii.mipLevels = ii.arrayLayers = 1;
    ii.samples = VK_SAMPLE_COUNT_1_BIT;
    ii.usage = use;
    if (vkCreateImage(g->dev, &ii, nullptr, &i.img) != VK_SUCCESS) return false;
    VkMemoryRequirements req;
    vkGetImageMemoryRequirements(g->dev, i.img, &req);
    i.mem = allocate(g, req, 0, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    vi.image = i.img;
    vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
    vi.format = format;
    vi.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    if (!i.mem || vkBindImageMemory(g->dev, i.img, i.mem, 0) != VK_SUCCESS || vkCreateImageView(g->dev, &vi, nullptr, &i.view) != VK_SUCCESS) return drop(g, i), false;
    i.w = w, i.h = h, i.format = format;
    return true;
}

VkResult begin(BlitShaderGpu* g) {
    VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    return vkBeginCommandBuffer(g->cb, &bi);
}
// (Waited for without an end: whoever started this program ends it.)
VkResult finish(BlitShaderGpu* g) {
    if (const VkResult r = vkEndCommandBuffer(g->cb); r != VK_SUCCESS) return r;
    VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    si.commandBufferCount = 1;
    si.pCommandBuffers = &g->cb;
    vkResetFences(g->dev, 1, &g->fence);
    if (const VkResult r = vkQueueSubmit(g->queue, 1, &si, g->fence); r != VK_SUCCESS) return r;
    return vkWaitForFences(g->dev, 1, &g->fence, VK_TRUE, UINT64_MAX);
}

void barrier(BlitShaderGpu* g, const Image& i, VkImageLayout from, VkImageLayout to) {
    VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    b.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT;
    b.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
    b.oldLayout = from, b.newLayout = to;
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = i.img;
    b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    vkCmdPipelineBarrier(g->cb, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0, nullptr, 1, &b);
}

// A picture for the shader to read, in the place of `i`.
bool upload(BlitShaderGpu* g, Image& i, const uint8_t* rgba, int w, int h) {
    Image made;
    Buffer from;
    const size_t bytes = static_cast<size_t>(w) * static_cast<size_t>(h) * 4;
    if (!make(g, from, bytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, false)) return false;
    std::memcpy(from.map, rgba, bytes);
    bool ok = make(g, made, w, h, kFormat, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT) && begin(g) == VK_SUCCESS;
    if (ok) {
        barrier(g, made, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        VkBufferImageCopy c{};
        c.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        c.imageExtent = {static_cast<uint32_t>(w), static_cast<uint32_t>(h), 1};
        vkCmdCopyBufferToImage(g->cb, from.buf, made.img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &c);
        barrier(g, made, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_GENERAL);
        ok = finish(g) == VK_SUCCESS;
    }
    drop(g, from);
    if (!ok) return drop(g, made), false;
    drop(g, i);
    i = made;
    return true;
}

void drop(BlitShaderGpu* g, std::unique_ptr<Program>& p) {
    if (!p) return;
    for (Buffer& b : p->buffers) drop(g, b);
    for (Image& i : p->images) drop(g, i);
    vkDestroyPipeline(g->dev, p->pipeline, nullptr);
    vkDestroyPipelineLayout(g->dev, p->layout, nullptr);
    vkDestroyDescriptorPool(g->dev, p->pool, nullptr);
    for (VkDescriptorSetLayout l : p->layouts) vkDestroyDescriptorSetLayout(g->dev, l, nullptr);
    p.reset();
}

VkShaderModule module(BlitShaderGpu* g, const uint32_t* words, size_t bytes) {
    VkShaderModuleCreateInfo mi{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    mi.codeSize = bytes, mi.pCode = words;
    VkShaderModule m = VK_NULL_HANDLE;
    vkCreateShaderModule(g->dev, &mi, nullptr, &m);
    return m;
}

// What each binding is, told to the sets (a picture changed, one made anew).
void write_set(BlitShaderGpu* g, Program& p, size_t at) {
    const SpirvBinding& b = p.has.bindings[at];
    if (b.kind == SpirvKind::kPush) return;
    const std::vector<VkDescriptorBufferInfo> buffers(b.count, {p.buffers[at].buf, 0, VK_WHOLE_SIZE});
    const std::vector<VkDescriptorImageInfo> images(b.count, {g->sampler, p.images[at].view, VK_IMAGE_LAYOUT_GENERAL});
    VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    w.dstSet = p.sets[b.set];
    w.dstBinding = b.binding;
    w.descriptorCount = b.count;
    w.descriptorType = descriptor(b.kind);
    w.pBufferInfo = buffers.data();
    w.pImageInfo = images.data();
    vkUpdateDescriptorSets(g->dev, 1, &w, 0, nullptr);
}

VkResult pipeline(BlitShaderGpu* g, Program& p, const std::vector<uint32_t>& words) {
    VkPipelineShaderStageCreateInfo st[2] = {};
    st[0].sType = st[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    st[0].module = module(g, words.data(), words.size() * 4);
    st[0].pName = p.has.entry.c_str();
    st[0].stage = p.compute ? VK_SHADER_STAGE_COMPUTE_BIT : VK_SHADER_STAGE_FRAGMENT_BIT;
    VkResult r = VK_ERROR_UNKNOWN;
    if (p.compute) {
        VkComputePipelineCreateInfo ci{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
        ci.stage = st[0];
        ci.layout = p.layout;
        if (st[0].module) r = vkCreateComputePipelines(g->dev, VK_NULL_HANDLE, 1, &ci, nullptr, &p.pipeline);
    } else {
        const std::vector<uint32_t> vertex = blit::spirv_vertex(p.has.in);
        st[1].module = module(g, vertex.data(), vertex.size() * 4);
        st[1].pName = "main";
        st[1].stage = VK_SHADER_STAGE_VERTEX_BIT;
        VkPipelineVertexInputStateCreateInfo vi{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
        VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
        ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        VkPipelineViewportStateCreateInfo vp{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
        vp.viewportCount = vp.scissorCount = 1;
        VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
        rs.frontFace = VK_FRONT_FACE_CLOCKWISE;
        rs.lineWidth = 1;
        VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
        ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
        VkPipelineColorBlendAttachmentState at{};
        at.colorWriteMask = 0xF;
        VkPipelineColorBlendStateCreateInfo cb{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
        cb.attachmentCount = 1, cb.pAttachments = &at;
        const VkDynamicState dynamic[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
        VkPipelineDynamicStateCreateInfo ds{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
        ds.dynamicStateCount = 2, ds.pDynamicStates = dynamic;
        VkGraphicsPipelineCreateInfo gi{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
        gi.stageCount = 2, gi.pStages = st;
        gi.pVertexInputState = &vi, gi.pInputAssemblyState = &ia, gi.pViewportState = &vp, gi.pRasterizationState = &rs, gi.pMultisampleState = &ms;
        gi.pColorBlendState = &cb, gi.pDynamicState = &ds;
        gi.layout = p.layout, gi.renderPass = g->pass;
        if (st[0].module && st[1].module) r = vkCreateGraphicsPipelines(g->dev, VK_NULL_HANDLE, 1, &gi, nullptr, &p.pipeline);
    }
    vkDestroyShaderModule(g->dev, st[0].module, nullptr);
    vkDestroyShaderModule(g->dev, st[1].module, nullptr);
    return r;
}

// The pictures drawn into, at this size.
bool sized(BlitShaderGpu* g, int w, int h) {
    if (g->target.w == w && g->target.h == h) return true;
    vkDestroyFramebuffer(g->dev, g->frame, nullptr);
    g->frame = VK_NULL_HANDLE;
    drop(g, g->target);
    drop(g, g->readback);
    if (!make(g, g->readback, static_cast<VkDeviceSize>(w) * static_cast<VkDeviceSize>(h) * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT, true) ||
        !make(g, g->target, w, h, kFormat, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT))
        return false;
    VkFramebufferCreateInfo fi{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
    fi.renderPass = g->pass;
    fi.attachmentCount = 1, fi.pAttachments = &g->target.view;
    fi.width = static_cast<uint32_t>(w), fi.height = static_cast<uint32_t>(h), fi.layers = 1;
    if (vkCreateFramebuffer(g->dev, &fi, nullptr, &g->frame) == VK_SUCCESS) return true;
    drop(g, g->target);
    return false;
}

}  // namespace

BlitShaderGpu* blit_shader_gpu_create(char* err, size_t err_size) {
    auto* const g = new BlitShaderGpu;
    const auto no = [&](const char* what, VkResult why = VK_SUCCESS) -> BlitShaderGpu* {
        fail(g, err, err_size, what, why);
        blit_shader_gpu_destroy(g);
        return nullptr;
    };
    uint32_t version = VK_API_VERSION_1_1;
    vkEnumerateInstanceVersion(&version);
    VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
    app.pApplicationName = app.pEngineName = "blit";
    app.apiVersion = std::min<uint32_t>(version, VK_API_VERSION_1_3);
    VkInstanceCreateInfo ici{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    ici.pApplicationInfo = &app;
    if (const VkResult r = vkCreateInstance(&ici, nullptr, &g->instance); r != VK_SUCCESS) return no("no Vulkan instance", r);
    g->phys = vulkan_pick(g->instance, VK_NULL_HANDLE, nullptr, &g->family);
    if (!g->phys) return no("no Vulkan device that can draw");
    VkPhysicalDeviceProperties props;
    vkGetPhysicalDeviceProperties(g->phys, &props);
    vkGetPhysicalDeviceMemoryProperties(g->phys, &g->memory);
    g->limits = props.limits;
    std::snprintf(g->name, sizeof g->name, "Vulkan (%s)", props.deviceName);

    // Everything the device can do is let be used: what a shader needs is
    // its own affair. (Reads past a buffer's end are kept inside it.)
    VkPhysicalDeviceVulkan11Features f11{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES};
    VkPhysicalDeviceVulkan12Features f12{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES};
    VkPhysicalDeviceVulkan13Features f13{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
    VkPhysicalDeviceFeatures2 features{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
    const uint32_t both = std::min(props.apiVersion, app.apiVersion);
    if (both >= VK_API_VERSION_1_2) features.pNext = &f11, f11.pNext = &f12;
    if (both >= VK_API_VERSION_1_3) f12.pNext = &f13;
    vkGetPhysicalDeviceFeatures2(g->phys, &features);
    const float priority = 0;
    VkDeviceQueueCreateInfo qi{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
    qi.queueFamilyIndex = g->family;
    qi.queueCount = 1;
    qi.pQueuePriorities = &priority;
    VkDeviceCreateInfo di{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
    di.pNext = &features;
    di.queueCreateInfoCount = 1, di.pQueueCreateInfos = &qi;
    if (const VkResult r = vkCreateDevice(g->phys, &di, nullptr, &g->dev); r != VK_SUCCESS) return no("the Vulkan device would not start", r);
    vkGetDeviceQueue(g->dev, g->family, 0, &g->queue);

    VkCommandPoolCreateInfo pi{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    pi.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    pi.queueFamilyIndex = g->family;
    VkCommandBufferAllocateInfo ai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    ai.commandBufferCount = 1;
    const VkFenceCreateInfo fi{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    VkSamplerCreateInfo si{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    si.magFilter = si.minFilter = VK_FILTER_LINEAR;
    si.addressModeU = si.addressModeV = si.addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    VkAttachmentDescription colour{};
    colour.format = kFormat;
    colour.samples = VK_SAMPLE_COUNT_1_BIT;
    colour.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;  // (a strip at a time)
    colour.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    colour.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE, colour.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    colour.initialLayout = colour.finalLayout = VK_IMAGE_LAYOUT_GENERAL;
    const VkAttachmentReference ref{0, VK_IMAGE_LAYOUT_GENERAL};
    VkSubpassDescription sub{};
    sub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    sub.colorAttachmentCount = 1, sub.pColorAttachments = &ref;
    VkRenderPassCreateInfo ri{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
    ri.attachmentCount = 1, ri.pAttachments = &colour;
    ri.subpassCount = 1, ri.pSubpasses = &sub;
    if (vkCreateCommandPool(g->dev, &pi, nullptr, &g->commands) != VK_SUCCESS || (ai.commandPool = g->commands, vkAllocateCommandBuffers(g->dev, &ai, &g->cb)) != VK_SUCCESS ||
        vkCreateFence(g->dev, &fi, nullptr, &g->fence) != VK_SUCCESS || vkCreateSampler(g->dev, &si, nullptr, &g->sampler) != VK_SUCCESS ||
        vkCreateRenderPass(g->dev, &ri, nullptr, &g->pass) != VK_SUCCESS)
        return no("the Vulkan device is out of memory");
    return g;
}

void blit_shader_gpu_destroy(BlitShaderGpu* g) {
    if (!g) return;
    if (g->dev) {
        if (!g->lost) vkDeviceWaitIdle(g->dev);
        drop(g, g->program);
        vkDestroyFramebuffer(g->dev, g->frame, nullptr);
        drop(g, g->target);
        drop(g, g->readback);
        vkDestroyRenderPass(g->dev, g->pass, nullptr);
        vkDestroySampler(g->dev, g->sampler, nullptr);
        vkDestroyFence(g->dev, g->fence, nullptr);
        vkDestroyCommandPool(g->dev, g->commands, nullptr);
        vkDestroyDevice(g->dev, nullptr);
    }
    if (g->instance) vkDestroyInstance(g->instance, nullptr);
    delete g;
}

const char* blit_shader_gpu_name(const BlitShaderGpu* g) { return g->name; }

int blit_shader_gpu_load(BlitShaderGpu* g, const void* code, size_t size, const char* entry, int compute, const uint32_t* /*group: the SPIR-V says*/, BlitShaderTell tell, void* to, char* err, size_t err_size) {
    std::vector<uint32_t> words(size / 4);
    std::memcpy(words.data(), code, words.size() * 4);
    auto p = std::make_unique<Program>();
    p->compute = compute != 0;
    std::string why;
    if (!blit::spirv_read(words, entry, p->compute, &p->has, &why)) return fail(g, err, err_size, why.c_str());
    const auto no = [&](const char* what, VkResult r = VK_SUCCESS) {
        drop(g, p);
        return fail(g, err, err_size, what, r);
    };
    auto& all = p->has.bindings;
    p->buffers.resize(all.size()), p->images.resize(all.size());

    // A thing for each binding, and the sets they are in.
    uint8_t checks[16 * 16 * 4];
    for (int i = 0; i < 16 * 16; ++i) {
        const uint8_t v = ((i / 16 / 4 + i % 16 / 4) & 1) != 0 ? 0xE0 : 0x60;
        checks[4 * i] = checks[4 * i + 1] = checks[4 * i + 2] = v, checks[4 * i + 3] = 255;
    }
    uint32_t sets = 0, pushed = 0;
    std::vector<VkDescriptorPoolSize> room;
    for (size_t i = 0; i < all.size(); ++i) {
        SpirvBinding& b = all[i];
        bool ok = true;
        if (b.kind == SpirvKind::kPush) {
            pushed = b.size;
            p->push.assign(b.size, 0);
            if (pushed > g->limits.maxPushConstantsSize) return no("its push constants are larger than this GPU takes");
            continue;
        }
        if (b.set >= g->limits.maxBoundDescriptorSets) return no("it uses more descriptor sets than this GPU has");
        if (i && all[i - 1].set == b.set && all[i - 1].binding == b.binding && all[i - 1].kind != SpirvKind::kPush) return no(("two of its inputs, " + all[i - 1].name + " and " + b.name + ", have one binding").c_str());
        sets = std::max(sets, b.set + 1);
        room.push_back({descriptor(b.kind), b.count});
        if (b.kind == SpirvKind::kUniforms) {
            if (!b.size || b.size > g->limits.maxUniformBufferRange) return no((b.name + " is a uniform block of a size this GPU does not take").c_str());
            ok = make(g, p->buffers[i], b.size, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, false);
        } else if (b.kind == SpirvKind::kStorage) {
            ok = make(g, p->buffers[i], kStorageBytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, false);
        } else if (b.kind == SpirvKind::kImage) {
            const VkFormat f = storage_format(b.format);
            VkFormatProperties fp{};
            if (f != VK_FORMAT_UNDEFINED) vkGetPhysicalDeviceFormatProperties(g->phys, f, &fp);
            constexpr VkFormatFeatureFlags kNeed = VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT | VK_FORMAT_FEATURE_BLIT_SRC_BIT;
            if ((fp.optimalTilingFeatures & kNeed) != kNeed) return no((b.name + " is of a format this GPU cannot write").c_str());
            p->images[i].format = f;  // (made at the picture's size as it is drawn)
        } else if (b.kind != SpirvKind::kSampler) {
            ok = upload(g, p->images[i], checks, 16, 16);
        }
        if (!ok) return no("the GPU is out of memory");
    }
    const VkShaderStageFlags stage = p->compute ? VK_SHADER_STAGE_COMPUTE_BIT : VK_SHADER_STAGE_FRAGMENT_BIT;
    for (uint32_t s = 0; s < sets; ++s) {
        std::vector<VkDescriptorSetLayoutBinding> in;
        for (const SpirvBinding& b : all)
            if (b.kind != SpirvKind::kPush && b.set == s) in.push_back({b.binding, descriptor(b.kind), b.count, stage, nullptr});
        VkDescriptorSetLayoutCreateInfo li{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        li.bindingCount = static_cast<uint32_t>(in.size()), li.pBindings = in.data();
        VkDescriptorSetLayout l = VK_NULL_HANDLE;
        if (const VkResult r = vkCreateDescriptorSetLayout(g->dev, &li, nullptr, &l); r != VK_SUCCESS) return no("this GPU does not take its inputs", r);
        p->layouts.push_back(l);
    }
    if (sets) {
        VkDescriptorPoolCreateInfo pi{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        pi.maxSets = sets;
        pi.poolSizeCount = static_cast<uint32_t>(room.size()), pi.pPoolSizes = room.data();
        if (const VkResult r = vkCreateDescriptorPool(g->dev, &pi, nullptr, &p->pool); r != VK_SUCCESS) return no("the GPU is out of memory", r);
        VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        ai.descriptorPool = p->pool;
        ai.descriptorSetCount = sets, ai.pSetLayouts = p->layouts.data();
        p->sets.resize(sets);
        if (const VkResult r = vkAllocateDescriptorSets(g->dev, &ai, p->sets.data()); r != VK_SUCCESS) return no("the GPU is out of memory", r);
        for (size_t i = 0; i < all.size(); ++i)
            if (all[i].kind != SpirvKind::kImage) write_set(g, *p, i);
    }
    VkPipelineLayoutCreateInfo li{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    const VkPushConstantRange range{stage, 0, pushed};
    li.setLayoutCount = sets, li.pSetLayouts = p->layouts.data();
    li.pushConstantRangeCount = pushed ? 1 : 0, li.pPushConstantRanges = &range;
    if (const VkResult r = vkCreatePipelineLayout(g->dev, &li, nullptr, &p->layout); r != VK_SUCCESS) return no("this GPU does not take its inputs", r);
    if (const VkResult r = pipeline(g, *p, words); r != VK_SUCCESS) return no("the GPU's driver refused the shader", r);

    for (size_t i = 0; i < all.size(); ++i) {
        const SpirvBinding& b = all[i];
        BlitShaderInput in{};
        in.slot = static_cast<int>(i);
        in.name = b.name.c_str();
        if (b.kind == SpirvKind::kUniforms || b.kind == SpirvKind::kPush) {
            in.kind = BLIT_SHADER_BLOCK, in.size = b.size;
            tell(to, &in);
            for (const blit::SpirvValue& v : b.values) {
                in.kind = BLIT_SHADER_VALUE, in.offset = v.offset, in.type = v.type, in.count = v.count, in.name = v.name.c_str();
                tell(to, &in);
            }
        } else if (b.kind == SpirvKind::kSampled || b.kind == SpirvKind::kCombined) {
            in.kind = BLIT_SHADER_PICTURE;
            tell(to, &in);
        }
    }
    drop(g, g->program);
    g->program = std::move(p);
    return 1;
}

int blit_shader_gpu_set(BlitShaderGpu* g, int block, uint32_t offset, const void* bytes, uint32_t size) {
    Program* const p = g->program.get();
    if (!p || block < 0 || static_cast<size_t>(block) >= p->buffers.size()) return 0;
    const SpirvBinding& b = p->has.bindings[static_cast<size_t>(block)];
    if ((b.kind != SpirvKind::kUniforms && b.kind != SpirvKind::kPush) || offset > b.size || size > b.size - offset) return 0;
    std::memcpy((b.kind == SpirvKind::kPush ? p->push.data() : p->buffers[static_cast<size_t>(block)].map) + offset, bytes, size);
    return 1;
}

int blit_shader_gpu_picture(BlitShaderGpu* g, int slot, const uint8_t* rgba, int w, int h) {
    Program* const p = g->program.get();
    if (!p || slot < 0 || static_cast<size_t>(slot) >= p->images.size() || w <= 0 || h <= 0) return 0;
    const size_t at = static_cast<size_t>(slot);
    const SpirvKind k = p->has.bindings[at].kind;
    const int most = static_cast<int>(g->limits.maxImageDimension2D);
    if ((k != SpirvKind::kSampled && k != SpirvKind::kCombined) || w > most || h > most || !upload(g, p->images[at], rgba, w, h)) return 0;
    write_set(g, *p, at);
    return 1;
}

int blit_shader_gpu_draw(BlitShaderGpu* g, int w, int h, uint8_t* rgba, char* err, size_t err_size) {
    Program* const p = g->program.get();
    if (!p) return fail(g, err, err_size, "there is no shader");
    if (!sized(g, w, h)) return fail(g, err, err_size, "the GPU is out of memory");
    const VkPipelineBindPoint point = p->compute ? VK_PIPELINE_BIND_POINT_COMPUTE : VK_PIPELINE_BIND_POINT_GRAPHICS;
    const VkShaderStageFlags stage = p->compute ? VK_SHADER_STAGE_COMPUTE_BIT : VK_SHADER_STAGE_FRAGMENT_BIT;
    const Image* shown = nullptr;
    std::vector<size_t> fresh;
    for (size_t i = 0; i < p->images.size(); ++i) {
        if (p->has.bindings[i].kind != SpirvKind::kImage) continue;
        Image& im = p->images[i];
        if (im.w != w || im.h != h) {
            const VkFormat f = im.format;
            drop(g, im);
            const bool ok = make(g, im, w, h, f, VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT);
            im.format = f;
            if (!ok) return fail(g, err, err_size, "the GPU is out of memory");
            write_set(g, *p, i);
            fresh.push_back(i);
        }
        if (!shown) shown = &im;
    }
    const auto bind = [&] {
        vkCmdBindPipeline(g->cb, point, p->pipeline);
        if (!p->sets.empty()) vkCmdBindDescriptorSets(g->cb, point, p->layout, 0, static_cast<uint32_t>(p->sets.size()), p->sets.data(), 0, nullptr);
        if (!p->push.empty()) vkCmdPushConstants(g->cb, p->layout, stage, 0, static_cast<uint32_t>(p->push.size()), p->push.data());
    };
    constexpr const char* kFailed = "the GPU could not draw it";
    const uint64_t began = now();
    if (p->compute) {
        if (const VkResult r = begin(g); r != VK_SUCCESS) return fail(g, err, err_size, kFailed, r);
        for (const size_t i : fresh) {
            const VkClearColorValue black{};
            const VkImageSubresourceRange all{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
            barrier(g, p->images[i], VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL);
            vkCmdClearColorImage(g->cb, p->images[i].img, VK_IMAGE_LAYOUT_GENERAL, &black, 1, &all);
            barrier(g, p->images[i], VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL);
        }
        bind();
        const auto groups = [](int n, uint32_t local) { return (static_cast<uint32_t>(n) + local - 1) / std::max(local, 1u); };
        vkCmdDispatch(g->cb, groups(w, p->has.local[0]), groups(h, p->has.local[1]), 1);
        barrier(g, *shown, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL);
        barrier(g, g->target, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL);
        VkImageBlit b{};
        b.srcSubresource = b.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        b.srcOffsets[1] = b.dstOffsets[1] = {w, h, 1};
        vkCmdBlitImage(g->cb, shown->img, VK_IMAGE_LAYOUT_GENERAL, g->target.img, VK_IMAGE_LAYOUT_GENERAL, 1, &b, VK_FILTER_NEAREST);
        if (const VkResult r = finish(g); r != VK_SUCCESS) return fail(g, err, err_size, kFailed, r);
    } else {
        const int strips = std::clamp(p->strips, 1, std::min(kMostStrips, h));
        for (int s = 0; s < strips; ++s) {
            if (const VkResult r = begin(g); r != VK_SUCCESS) return fail(g, err, err_size, kFailed, r);
            barrier(g, g->target, s ? VK_IMAGE_LAYOUT_GENERAL : VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL);
            const VkViewport view{0, 0, static_cast<float>(w), static_cast<float>(h), 0, 1};
            const int y0 = h * s / strips, y1 = h * (s + 1) / strips;
            const VkRect2D cut{{0, y0}, {static_cast<uint32_t>(w), static_cast<uint32_t>(y1 - y0)}};
            VkRenderPassBeginInfo ri{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
            ri.renderPass = g->pass, ri.framebuffer = g->frame, ri.renderArea = cut;
            vkCmdBeginRenderPass(g->cb, &ri, VK_SUBPASS_CONTENTS_INLINE);
            bind();
            vkCmdSetViewport(g->cb, 0, 1, &view);
            vkCmdSetScissor(g->cb, 0, 1, &cut);
            vkCmdDraw(g->cb, 3, 1, 0, 0);
            vkCmdEndRenderPass(g->cb);
            if (const VkResult r = finish(g); r != VK_SUCCESS) return fail(g, err, err_size, kFailed, r);
        }
        p->strips = static_cast<int>(std::clamp<uint64_t>((now() - began) / kStripNs + 1, 1, static_cast<uint64_t>(kMostStrips)));
    }
    if (const VkResult r = begin(g); r != VK_SUCCESS) return fail(g, err, err_size, kFailed, r);
    barrier(g, g->target, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    VkBufferImageCopy c{};
    c.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    c.imageExtent = {static_cast<uint32_t>(w), static_cast<uint32_t>(h), 1};
    vkCmdCopyImageToBuffer(g->cb, g->target.img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, g->readback.buf, 1, &c);
    if (const VkResult r = finish(g); r != VK_SUCCESS) return fail(g, err, err_size, kFailed, r);
    const size_t n = static_cast<size_t>(w) * static_cast<size_t>(h);
    std::memcpy(rgba, g->readback.map, n * 4);
    for (size_t i = 0; i < n; ++i) rgba[4 * i + 3] = 255;
    return 1;
}
