/* One frame of Vulkan with everything a capture's reader should show: a
 * shadow pass (depth only), a scene pass (a textured ground, two triangles
 * from one index buffer), a compute dispatch, and a copy to the window.
 * Built and captured by make.sh beside it, on lavapipe under Xvfb. */
#define VK_USE_PLATFORM_XLIB_KHR
#include <X11/Xlib.h>
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vulkan/vulkan.h>
#include "renderdoc_app.h"
#include "scene.vert.h"
#include "scene.frag.h"
#include "shade.comp.h"
#define OK(x) do { VkResult r_ = (x); if (r_ != VK_SUCCESS) { fprintf(stderr, "%s: %d\n", #x, r_); exit(1); } } while (0)
enum { W = 192, H = 128, S = 64 };
static VkInstance inst; static VkPhysicalDevice phys; static VkDevice dev; static VkQueue queue; static VkCommandPool cpool;
static PFN_vkSetDebugUtilsObjectNameEXT set_name; static PFN_vkCmdBeginDebugUtilsLabelEXT begin_label; static PFN_vkCmdEndDebugUtilsLabelEXT end_label;
static void name(VkObjectType t, uint64_t h, const char* n) { VkDebugUtilsObjectNameInfoEXT i = {VK_STRUCTURE_TYPE_DEBUG_UTILS_OBJECT_NAME_INFO_EXT, 0, t, h, n}; set_name(dev, &i); }
#define NAME(t, h, n) name(VK_OBJECT_TYPE_##t, (uint64_t)(h), n)
static void label(VkCommandBuffer c, const char* n) { VkDebugUtilsLabelEXT l = {VK_STRUCTURE_TYPE_DEBUG_UTILS_LABEL_EXT, 0, n, {0.2f, 0.6f, 0.9f, 1}}; begin_label(c, &l); }
static VkDeviceMemory memory(VkMemoryRequirements r, VkMemoryPropertyFlags want) {
    VkPhysicalDeviceMemoryProperties p; vkGetPhysicalDeviceMemoryProperties(phys, &p);
    for (uint32_t i = 0; i < p.memoryTypeCount; ++i) if ((r.memoryTypeBits >> i & 1) && (p.memoryTypes[i].propertyFlags & want) == want) {
        VkMemoryAllocateInfo a = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, 0, r.size, i}; VkDeviceMemory m; OK(vkAllocateMemory(dev, &a, 0, &m)); return m; }
    exit(2);
}
static VkBuffer buffer(const void* data, VkDeviceSize n, VkBufferUsageFlags use, const char* called) {
    VkBufferCreateInfo i = {VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, 0, 0, n, use, VK_SHARING_MODE_EXCLUSIVE, 0, 0}; VkBuffer b; OK(vkCreateBuffer(dev, &i, 0, &b));
    VkMemoryRequirements r; vkGetBufferMemoryRequirements(dev, b, &r); VkDeviceMemory m = memory(r, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    OK(vkBindBufferMemory(dev, b, m, 0)); void* p; OK(vkMapMemory(dev, m, 0, n, 0, &p)); memcpy(p, data, n); vkUnmapMemory(dev, m); NAME(BUFFER, b, called); return b;
}
static VkImage image(uint32_t w, uint32_t h, VkFormat f, VkImageUsageFlags use, const char* called, VkImageView* view) {
    VkImageCreateInfo i = {VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, 0, 0, VK_IMAGE_TYPE_2D, f, {w, h, 1}, 1, 1, VK_SAMPLE_COUNT_1_BIT, VK_IMAGE_TILING_OPTIMAL, use, VK_SHARING_MODE_EXCLUSIVE, 0, 0, VK_IMAGE_LAYOUT_UNDEFINED};
    VkImage m; OK(vkCreateImage(dev, &i, 0, &m)); VkMemoryRequirements r; vkGetImageMemoryRequirements(dev, m, &r); OK(vkBindImageMemory(dev, m, memory(r, 0), 0));
    VkImageViewCreateInfo v = {VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, 0, 0, m, VK_IMAGE_VIEW_TYPE_2D, f, {0}, {f == VK_FORMAT_D32_SFLOAT ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
    OK(vkCreateImageView(dev, &v, 0, view)); NAME(IMAGE, m, called); return m;
}
static void barrier(VkCommandBuffer c, VkImage m, VkImageAspectFlags a, VkImageLayout from, VkImageLayout to) {
    VkImageMemoryBarrier b = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, 0, VK_ACCESS_MEMORY_WRITE_BIT, VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT, from, to, VK_QUEUE_FAMILY_IGNORED, VK_QUEUE_FAMILY_IGNORED, m, {a, 0, 1, 0, 1}};
    vkCmdPipelineBarrier(c, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, 0, 0, 0, 1, &b);
}
static VkCommandBuffer begin(void) {
    VkCommandBufferAllocateInfo a = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, 0, cpool, VK_COMMAND_BUFFER_LEVEL_PRIMARY, 1}; VkCommandBuffer c; OK(vkAllocateCommandBuffers(dev, &a, &c));
    VkCommandBufferBeginInfo b = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, 0, VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT, 0}; OK(vkBeginCommandBuffer(c, &b)); return c;
}
static void submit(VkCommandBuffer c) { OK(vkEndCommandBuffer(c)); VkSubmitInfo s = {VK_STRUCTURE_TYPE_SUBMIT_INFO}; s.commandBufferCount = 1; s.pCommandBuffers = &c; OK(vkQueueSubmit(queue, 1, &s, 0)); OK(vkQueueWaitIdle(queue)); }
static VkShaderModule module(const uint32_t* w, size_t n, const char* called) { VkShaderModuleCreateInfo i = {VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, 0, 0, n, w}; VkShaderModule m; OK(vkCreateShaderModule(dev, &i, 0, &m)); NAME(SHADER_MODULE, m, called); return m; }
static VkRenderPass pass(VkFormat f, int depth, VkImageLayout after) {
    VkAttachmentDescription a = {0, f, VK_SAMPLE_COUNT_1_BIT, VK_ATTACHMENT_LOAD_OP_CLEAR, VK_ATTACHMENT_STORE_OP_STORE, VK_ATTACHMENT_LOAD_OP_DONT_CARE, VK_ATTACHMENT_STORE_OP_DONT_CARE, VK_IMAGE_LAYOUT_UNDEFINED, after};
    VkAttachmentReference r = {0, depth ? VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL : VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    VkSubpassDescription s = {0}; if (depth) s.pDepthStencilAttachment = &r; else s.colorAttachmentCount = 1, s.pColorAttachments = &r;
    VkRenderPassCreateInfo i = {VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO, 0, 0, 1, &a, 1, &s, 0, 0}; VkRenderPass p; OK(vkCreateRenderPass(dev, &i, 0, &p)); return p;
}
static VkFramebuffer framebuffer(VkRenderPass p, VkImageView v, uint32_t w, uint32_t h) { VkFramebufferCreateInfo i = {VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO, 0, 0, p, 1, &v, w, h, 1}; VkFramebuffer f; OK(vkCreateFramebuffer(dev, &i, 0, &f)); return f; }
static VkPipeline pipeline(VkRenderPass p, VkPipelineLayout l, VkShaderModule vs, VkShaderModule fs, const char* called) {
    VkPipelineShaderStageCreateInfo st[2] = {{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, 0, 0, VK_SHADER_STAGE_VERTEX_BIT, vs, "main", 0}, {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, 0, 0, VK_SHADER_STAGE_FRAGMENT_BIT, fs, "main", 0}};
    VkVertexInputBindingDescription b = {0, 16, VK_VERTEX_INPUT_RATE_VERTEX}; VkVertexInputAttributeDescription a[2] = {{0, 0, VK_FORMAT_R32G32_SFLOAT, 0}, {1, 0, VK_FORMAT_R32G32_SFLOAT, 8}};
    VkPipelineVertexInputStateCreateInfo vi = {VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO, 0, 0, 1, &b, 2, a};
    VkPipelineInputAssemblyStateCreateInfo ia = {VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO, 0, 0, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, 0};
    VkPipelineViewportStateCreateInfo vp = {VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO, 0, 0, 1, 0, 1, 0};
    VkPipelineRasterizationStateCreateInfo rs = {VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO, 0, 0, 0, 0, VK_POLYGON_MODE_FILL, fs ? VK_CULL_MODE_NONE : VK_CULL_MODE_FRONT_BIT, VK_FRONT_FACE_COUNTER_CLOCKWISE, 0, 0, 0, 0, 1};
    VkPipelineMultisampleStateCreateInfo ms = {VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO, 0, 0, VK_SAMPLE_COUNT_1_BIT, 0, 0, 0, 0, 0};
    VkPipelineDepthStencilStateCreateInfo ds = {VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO, 0, 0, !fs, !fs, VK_COMPARE_OP_LESS_OR_EQUAL, 0, 0, {0}, {0}, 0, 1};
    VkPipelineColorBlendAttachmentState at = {1, VK_BLEND_FACTOR_SRC_ALPHA, VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA, VK_BLEND_OP_ADD, VK_BLEND_FACTOR_ONE, VK_BLEND_FACTOR_ZERO, VK_BLEND_OP_ADD, 15};
    VkPipelineColorBlendStateCreateInfo cb = {VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO, 0, 0, 0, 0, fs ? 1 : 0, &at, {0}};
    VkDynamicState dy[2] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR}; VkPipelineDynamicStateCreateInfo d = {VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO, 0, 0, 2, dy};
    VkGraphicsPipelineCreateInfo i = {VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, 0, 0, fs ? 2 : 1, st, &vi, &ia, 0, &vp, &rs, &ms, &ds, &cb, &d, l, p, 0, 0, -1};
    VkPipeline out; OK(vkCreateGraphicsPipelines(dev, 0, 1, &i, 0, &out)); NAME(PIPELINE, out, called); return out;
}
static void size(VkCommandBuffer c, uint32_t w, uint32_t h) { VkViewport v = {0, 0, (float)w, (float)h, 0, 1}; VkRect2D r = {{0, 0}, {w, h}}; vkCmdSetViewport(c, 0, 1, &v); vkCmdSetScissor(c, 0, 1, &r); }
int main(int argc, char** argv) {
    RENDERDOC_API_1_1_2* rd = 0; void* so = dlopen("librenderdoc.so", RTLD_NOW | RTLD_NOLOAD);
    if (so) ((pRENDERDOC_GetAPI)dlsym(so, "RENDERDOC_GetAPI"))(eRENDERDOC_API_Version_1_1_2, (void**)&rd);
    if (rd) rd->SetCaptureFilePathTemplate(argc > 1 ? argv[1] : "frame"), rd->SetCaptureOptionU32(eRENDERDOC_Option_RefAllResources, 0);
    Display* x = XOpenDisplay(0); Window win = XCreateSimpleWindow(x, DefaultRootWindow(x), 0, 0, W, H, 0, 0, 0); XMapWindow(x, win); XSync(x, 0);
    const char* ie[] = {"VK_KHR_surface", "VK_KHR_xlib_surface", "VK_EXT_debug_utils"}; VkApplicationInfo app = {VK_STRUCTURE_TYPE_APPLICATION_INFO, 0, "One frame", 1, "none", 1, VK_API_VERSION_1_1};
    VkInstanceCreateInfo ii = {VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, 0, 0, &app, 0, 0, 3, ie}; OK(vkCreateInstance(&ii, 0, &inst));
    uint32_t n = 1; vkEnumeratePhysicalDevices(inst, &n, &phys);
    float pri = 1; VkDeviceQueueCreateInfo qi = {VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, 0, 0, 0, 1, &pri}; const char* de[] = {"VK_KHR_swapchain"};
    VkDeviceCreateInfo di = {VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, 0, 0, 1, &qi, 0, 0, 1, de, 0}; OK(vkCreateDevice(phys, &di, 0, &dev)); vkGetDeviceQueue(dev, 0, 0, &queue);
    set_name = (PFN_vkSetDebugUtilsObjectNameEXT)vkGetDeviceProcAddr(dev, "vkSetDebugUtilsObjectNameEXT"); begin_label = (PFN_vkCmdBeginDebugUtilsLabelEXT)vkGetDeviceProcAddr(dev, "vkCmdBeginDebugUtilsLabelEXT"); end_label = (PFN_vkCmdEndDebugUtilsLabelEXT)vkGetDeviceProcAddr(dev, "vkCmdEndDebugUtilsLabelEXT");
    VkXlibSurfaceCreateInfoKHR si = {VK_STRUCTURE_TYPE_XLIB_SURFACE_CREATE_INFO_KHR, 0, 0, x, win}; VkSurfaceKHR surf; OK(vkCreateXlibSurfaceKHR(inst, &si, 0, &surf)); VkBool32 yes; vkGetPhysicalDeviceSurfaceSupportKHR(phys, 0, surf, &yes);
    VkSurfaceCapabilitiesKHR caps; vkGetPhysicalDeviceSurfaceCapabilitiesKHR(phys, surf, &caps);
    VkSwapchainCreateInfoKHR sc = {VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR, 0, 0, surf, 3, VK_FORMAT_B8G8R8A8_UNORM, 0, {W, H}, 1, VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT, 0, 0, 0, VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR, VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR, VK_PRESENT_MODE_FIFO_KHR, 1, 0};
    VkSwapchainKHR chain; OK(vkCreateSwapchainKHR(dev, &sc, 0, &chain)); VkImage out[8]; n = 8; vkGetSwapchainImagesKHR(dev, chain, &n, out);
    VkCommandPoolCreateInfo ci = {VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, 0, 0, 0}; OK(vkCreateCommandPool(dev, &ci, 0, &cpool));
    /* What is drawn with. */
    const float verts[] = {-1, -1, 0, 0, 1, -1, 4, 0, 1, 1, 4, 4, -1, 1, 0, 4, 0, -1, 0.5f, 0, 1, 1, 1, 1, -1, 1, 0, 1}; const uint16_t idx[] = {0, 1, 2, 0, 2, 3, 4, 5, 6};
    VkBuffer vb = buffer(verts, sizeof verts, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, "Shapes"), ib = buffer(idx, sizeof idx, VK_BUFFER_USAGE_INDEX_BUFFER_BIT, "Shapes' indices");
    static unsigned char px[S * S * 4]; for (int i = 0; i < S * S; ++i) { int on = ((i % S) / 16 + (i / S) / 16) & 1; px[i * 4] = on ? 230 : 40; px[i * 4 + 1] = on ? 160 : 60; px[i * 4 + 2] = on ? 40 : 90; px[i * 4 + 3] = 255; }
    VkBuffer up = buffer(px, sizeof px, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, "Upload"); VkImageView cv, sv, pv;
    VkImage checker = image(S, S, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, "Checker", &cv);
    VkImage shadow = image(S, S, VK_FORMAT_D32_SFLOAT, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT, "Shadow map", &sv); (void)shadow;
    VkImage picture = image(W, H, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, "Picture", &pv);
    VkCommandBuffer c = begin(); barrier(c, checker, 1, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL); VkBufferImageCopy bc = {0, 0, 0, {1, 0, 0, 1}, {0, 0, 0}, {S, S, 1}};
    vkCmdCopyBufferToImage(c, up, checker, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &bc); barrier(c, checker, 1, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL); submit(c);
    VkSamplerCreateInfo smi = {VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO, 0, 0, VK_FILTER_NEAREST, VK_FILTER_NEAREST}; VkSampler smp; OK(vkCreateSampler(dev, &smi, 0, &smp));
    VkDescriptorSetLayoutBinding sb = {0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, 0}, kb = {0, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, 0};
    VkDescriptorSetLayoutCreateInfo li = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, 0, 0, 1, &sb}; VkDescriptorSetLayout dl[2]; OK(vkCreateDescriptorSetLayout(dev, &li, 0, &dl[0])); li.pBindings = &kb; OK(vkCreateDescriptorSetLayout(dev, &li, 0, &dl[1]));
    VkDescriptorPoolSize ps[2] = {{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1}, {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1}}; VkDescriptorPoolCreateInfo pi = {VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, 0, 0, 2, 2, ps}; VkDescriptorPool dp; OK(vkCreateDescriptorPool(dev, &pi, 0, &dp));
    VkDescriptorSetAllocateInfo da = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, 0, dp, 2, dl}; VkDescriptorSet ds[2]; OK(vkAllocateDescriptorSets(dev, &da, ds));
    VkDescriptorImageInfo d0 = {smp, cv, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL}, d1 = {0, pv, VK_IMAGE_LAYOUT_GENERAL};
    VkWriteDescriptorSet ws[2] = {{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, 0, ds[0], 0, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &d0, 0, 0}, {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, 0, ds[1], 0, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &d1, 0, 0}}; vkUpdateDescriptorSets(dev, 2, ws, 0, 0);
    VkPushConstantRange pr = {VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, 32}; VkPipelineLayoutCreateInfo pl = {VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, 0, 0, 1, &dl[0], 1, &pr}; VkPipelineLayout lay[2]; OK(vkCreatePipelineLayout(dev, &pl, 0, &lay[0])); pl.pSetLayouts = &dl[1]; pl.pushConstantRangeCount = 0; OK(vkCreatePipelineLayout(dev, &pl, 0, &lay[1]));
    VkShaderModule vs = module(scene_vert, sizeof scene_vert, "scene.vert"), fs = module(scene_frag, sizeof scene_frag, "scene.frag"), cs = module(shade_comp, sizeof shade_comp, "shade.comp");
    VkRenderPass rp0 = pass(VK_FORMAT_D32_SFLOAT, 1, VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL), rp1 = pass(VK_FORMAT_R8G8B8A8_UNORM, 0, VK_IMAGE_LAYOUT_GENERAL); VkFramebuffer f0 = framebuffer(rp0, sv, S, S), f1 = framebuffer(rp1, pv, W, H);
    VkPipeline p0 = pipeline(rp0, lay[0], vs, 0, "Shadows"), p1 = pipeline(rp1, lay[0], vs, fs, "Textured"), p2;
    VkComputePipelineCreateInfo cp = {VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO, 0, 0, {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, 0, 0, VK_SHADER_STAGE_COMPUTE_BIT, cs, "main", 0}, lay[1], 0, -1}; OK(vkCreateComputePipelines(dev, 0, 1, &cp, 0, &p2)); NAME(PIPELINE, p2, "Shade");
    VkSemaphoreCreateInfo se = {VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO, 0, 0}; (void)se; VkFenceCreateInfo fe = {VK_STRUCTURE_TYPE_FENCE_CREATE_INFO, 0, 0}; VkFence fence; OK(vkCreateFence(dev, &fe, 0, &fence));
    const float push[4][8] = {{1, 1, 0, 0, 1, 1, 1, 1}, {0.35f, -0.6f, -0.4f, 0, 1, 0.5f, 0.5f, 1}, {0.35f, 0.6f, 0.4f, 0, 0.5f, 0.8f, 1, 0.75f}}; VkDeviceSize zero = 0; VkPipelineStageFlags sg = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    for (int frame = 0; frame < 3; ++frame) {
        if (rd && frame == 1) rd->TriggerCapture(); /* (the frame after the next present) */
        uint32_t at; OK(vkAcquireNextImageKHR(dev, chain, ~0ull, 0, fence, &at)); OK(vkWaitForFences(dev, 1, &fence, 1, ~0ull)); OK(vkResetFences(dev, 1, &fence));
        c = begin(); VkClearValue cl = {0}; cl.depthStencil.depth = 1; VkClearValue blue = {{{0.05f, 0.1f, 0.2f, 1}}};
        label(c, "Shadows"); VkRenderPassBeginInfo r0 = {VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, 0, rp0, f0, {{0, 0}, {S, S}}, 1, &cl}; vkCmdBeginRenderPass(c, &r0, VK_SUBPASS_CONTENTS_INLINE); size(c, S, S);
        vkCmdBindPipeline(c, VK_PIPELINE_BIND_POINT_GRAPHICS, p0); vkCmdBindVertexBuffers(c, 0, 1, &vb, &zero); vkCmdBindIndexBuffer(c, ib, 0, VK_INDEX_TYPE_UINT16); vkCmdPushConstants(c, lay[0], sg, 0, 32, push[1]); vkCmdDrawIndexed(c, 3, 1, 6, 0, 0); vkCmdEndRenderPass(c); end_label(c);
        label(c, "Scene"); VkRenderPassBeginInfo r1 = {VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, 0, rp1, f1, {{0, 0}, {W, H}}, 1, &blue}; vkCmdBeginRenderPass(c, &r1, VK_SUBPASS_CONTENTS_INLINE); size(c, W, H);
        vkCmdBindPipeline(c, VK_PIPELINE_BIND_POINT_GRAPHICS, p1); vkCmdBindDescriptorSets(c, VK_PIPELINE_BIND_POINT_GRAPHICS, lay[0], 0, 1, &ds[0], 0, 0);
        label(c, "Ground"); vkCmdPushConstants(c, lay[0], sg, 0, 32, push[0]); vkCmdDrawIndexed(c, 6, 1, 0, 0, 0); end_label(c);
        label(c, "Triangles"); for (int k = 1; k < 3; ++k) { vkCmdPushConstants(c, lay[0], sg, 0, 32, push[k]); if (k == 1) vkCmdDrawIndexed(c, 3, 1, 6, 0, 0); else vkCmdDraw(c, 3, 2, 4, 0); } end_label(c); vkCmdEndRenderPass(c); end_label(c);
        label(c, "Shade"); barrier(c, picture, 1, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL); vkCmdBindPipeline(c, VK_PIPELINE_BIND_POINT_COMPUTE, p2); vkCmdBindDescriptorSets(c, VK_PIPELINE_BIND_POINT_COMPUTE, lay[1], 0, 1, &ds[1], 0, 0); vkCmdDispatch(c, W / 8, H / 8, 1); end_label(c);
        barrier(c, picture, 1, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL); barrier(c, out[at], 1, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        VkImageBlit bl = {{1, 0, 0, 1}, {{0, 0, 0}, {W, H, 1}}, {1, 0, 0, 1}, {{0, 0, 0}, {W, H, 1}}}; vkCmdBlitImage(c, picture, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, out[at], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &bl, VK_FILTER_NEAREST);
        barrier(c, out[at], 1, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR); submit(c);
        VkPresentInfoKHR pn = {VK_STRUCTURE_TYPE_PRESENT_INFO_KHR, 0, 0, 0, 1, &chain, &at, 0}; vkQueuePresentKHR(queue, &pn);
    }
    vkDeviceWaitIdle(dev); if (rd) printf("captures: %u\n", rd->GetNumCaptures()); return 0;
}
