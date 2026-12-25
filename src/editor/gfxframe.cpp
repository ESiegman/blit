// A captured frame's events, resources and state (gfxframe.hpp). Vulkan and
// Direct3D 12 write commands into lists that are done where they are
// submitted, so a list's calls are kept as they come and put in order at
// the submit; OpenGL and Direct3D 11 do each call as it comes. State is
// worked out for the one event it is asked for, from the calls that came
// before it.
#include "gfxframe.hpp"

#include <algorithm>
#include <bit>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <map>
#include <utility>

#include "amount.hpp"
#include "sizemap.hpp"

namespace blit {

namespace {

constexpr size_t kOrderMost = 4'000'000;  // (calls of a frame)
constexpr size_t kListMost = 64;          // (a list's values shown)
constexpr const char* kTimes = " \xC3\x97 ";
constexpr const char* kMore = "\xE2\x80\xA6";

enum class Role : u8 {
    kDraw, kDispatch, kClear, kCopy, kPresent,
    kPassBegin, kPassEnd, kPassNext, kPush, kPop, kMarker,
    kRecord,   // a command list starts
    kSubmit,   // lists done
    kName,     // a resource named
    kBind,     // state set: `slot` says which, `show` in which part
    kWrite,    // a descriptor set written
    kUnit,     // OpenGL's texture unit chosen
};

struct Rule {
    std::string_view api;   // the start of the API's name ("D3D": both)
    std::string_view call;  // the call without its class, "*" at the end: anything after
    Role role;
    std::string_view show;  // text with {fields}; of a group its name's field
    std::string_view slot;  // text with {fields}: what a kBind sets, the last of each kept
};

// The parts the state is shown in, by a slot's first word.
constexpr std::string_view kParts[] = {"Targets", "Shaders", "Inputs", "Resources", "Settings"};

// The first row that fits is a call's.
constexpr Rule kRules[] = {
    // --- Vulkan
    {"Vulkan", "vkCmdDrawIndexed", Role::kDraw, "{indexCount} indices \xC3\x97 {instanceCount}", ""},
    {"Vulkan", "vkCmdDraw", Role::kDraw, "{vertexCount} vertices \xC3\x97 {instanceCount}", ""},
    {"Vulkan", "vkCmdDrawMeshTasks*", Role::kDraw, "{groupCountX} \xC3\x97 {groupCountY} \xC3\x97 {groupCountZ} mesh groups", ""},
    {"Vulkan", "vkCmdDrawIndirect", Role::kDraw, "up to {count} from {buffer}", ""},
    {"Vulkan", "vkCmdDrawIndexedIndirect", Role::kDraw, "up to {count} from {buffer}", ""},
    {"Vulkan", "vkCmdDraw*", Role::kDraw, "up to {maxDrawCount} from {buffer}", ""},
    {"Vulkan", "vkCmdDispatch", Role::kDispatch, "{x} \xC3\x97 {y} \xC3\x97 {z} groups", ""},
    {"Vulkan", "vkCmdDispatch*", Role::kDispatch, "from {buffer}", ""},
    {"Vulkan", "vkCmdTraceRaysKHR", Role::kDispatch, "{width} \xC3\x97 {height} \xC3\x97 {depth} rays", ""},
    {"Vulkan", "vkCmdTraceRays*", Role::kDispatch, "", ""},
    {"Vulkan", "vkCmdBuildAccelerationStructures*", Role::kDispatch, "", ""},
    {"Vulkan", "vkCmdClearColorImage", Role::kClear, "{image}", ""},
    {"Vulkan", "vkCmdClearDepthStencilImage", Role::kClear, "{image}", ""},
    {"Vulkan", "vkCmdClear*", Role::kClear, "", ""},
    {"Vulkan", "vkCmdFillBuffer", Role::kClear, "{destBuffer}", ""},
    {"Vulkan", "vkCmdUpdateBuffer", Role::kCopy, "{destBuffer}", ""},
    {"Vulkan", "vkCmdCopyBuffer", Role::kCopy, "{srcBuffer} \xE2\x86\x92 {destBuffer}", ""},
    {"Vulkan", "vkCmdCopyBufferToImage", Role::kCopy, "{srcBuffer} \xE2\x86\x92 {destImage}", ""},
    {"Vulkan", "vkCmdCopyImageToBuffer", Role::kCopy, "{srcImage} \xE2\x86\x92 {destBuffer}", ""},
    {"Vulkan", "vkCmdCopyImage", Role::kCopy, "{srcImage} \xE2\x86\x92 {destImage}", ""},
    {"Vulkan", "vkCmdBlitImage", Role::kCopy, "{srcImage} \xE2\x86\x92 {destImage}", ""},
    {"Vulkan", "vkCmdResolveImage", Role::kCopy, "{srcImage} \xE2\x86\x92 {destImage}", ""},
    {"Vulkan", "vkCmdCopy*2", Role::kCopy, "{CopyInfo.srcImage}{CopyInfo.srcBuffer} \xE2\x86\x92 {CopyInfo.dstImage}{CopyInfo.dstBuffer}", ""},
    {"Vulkan", "vkCmdBlitImage2", Role::kCopy, "{BlitInfo.srcImage} \xE2\x86\x92 {BlitInfo.dstImage}", ""},
    {"Vulkan", "vkCmdResolveImage2", Role::kCopy, "{ResolveInfo.srcImage} \xE2\x86\x92 {ResolveInfo.dstImage}", ""},
    {"Vulkan", "vkCmdCopy*", Role::kCopy, "", ""},
    {"Vulkan", "vkQueuePresentKHR", Role::kPresent, "{PresentedImage}", ""},
    {"Vulkan", "vkCmdBeginRenderPass*", Role::kPassBegin, "RenderPassBegin.renderPass", "Targets Render pass"},
    {"Vulkan", "vkCmdBeginRendering*", Role::kPassBegin, "", "Targets Rendering"},
    {"Vulkan", "vkCmdEndRender*", Role::kPassEnd, "", ""},
    {"Vulkan", "vkCmdNextSubpass*", Role::kPassNext, "", ""},
    {"Vulkan", "vkCmdBeginDebugUtilsLabelEXT", Role::kPush, "Label.pLabelName", ""},
    {"Vulkan", "vkQueueBeginDebugUtilsLabelEXT", Role::kPush, "Label.pLabelName", ""},
    {"Vulkan", "vkCmdDebugMarkerBeginEXT", Role::kPush, "pMarker.pMarkerName", ""},
    {"Vulkan", "vkCmdEndDebugUtilsLabelEXT", Role::kPop, "", ""},
    {"Vulkan", "vkQueueEndDebugUtilsLabelEXT", Role::kPop, "", ""},
    {"Vulkan", "vkCmdDebugMarkerEndEXT", Role::kPop, "", ""},
    {"Vulkan", "vkCmdInsertDebugUtilsLabelEXT", Role::kMarker, "Label.pLabelName", ""},
    {"Vulkan", "vkQueueInsertDebugUtilsLabelEXT", Role::kMarker, "Label.pLabelName", ""},
    {"Vulkan", "vkCmdDebugMarkerInsertEXT", Role::kMarker, "pMarker.pMarkerName", ""},
    {"Vulkan", "vkBeginCommandBuffer", Role::kRecord, "", ""},
    {"Vulkan", "vkQueueSubmit*", Role::kSubmit, "", ""},
    {"Vulkan", "vkCmdExecuteCommands", Role::kSubmit, "", ""},
    {"Vulkan", "vkSetDebugUtilsObjectNameEXT", Role::kName, "", ""},
    {"Vulkan", "vkDebugMarkerSetObjectNameEXT", Role::kName, "", ""},
    {"Vulkan", "vkCmdBindPipeline", Role::kBind, "{pipeline}", "Shaders Pipeline {pipelineBindPoint}"},
    {"Vulkan", "vkCmdBindShadersEXT", Role::kBind, "", "Shaders Shader objects {pStages}"},
    {"Vulkan", "vkCmdBindVertexBuffers*", Role::kBind, "", "Inputs Vertex buffers from {firstBinding}"},
    {"Vulkan", "vkCmdBindIndexBuffer*", Role::kBind, "", "Inputs Index buffer"},
    {"Vulkan", "vkCmdBindTransformFeedbackBuffers*", Role::kBind, "", "Targets Transform feedback buffers from {firstBinding}"},
    {"Vulkan", "vkCmdBindDescriptorSets", Role::kBind, "", "Resources Descriptor sets {pipelineBindPoint} from {firstSet}"},
    {"Vulkan", "vkCmdBindDescriptorSets2", Role::kBind, "", "Resources Descriptor sets {BindDescriptorSetsInfo.stageFlags} from {BindDescriptorSetsInfo.firstSet}"},
    {"Vulkan", "vkCmdBindDescriptorBuffer*", Role::kBind, "", "Resources Descriptor buffers"},
    {"Vulkan", "vkCmdPushDescriptorSet", Role::kBind, "", "Resources Pushed descriptors {pipelineBindPoint} in set {set}"},
    {"Vulkan", "vkCmdPushDescriptorSet*", Role::kBind, "", "Resources Pushed descriptors {set}"},
    {"Vulkan", "vkCmdPushConstants", Role::kBind, "", "Resources Push constants from {start}"},
    {"Vulkan", "vkCmdPushConstants*", Role::kBind, "", "Resources Push constants"},
    {"Vulkan", "vkCmdSetEvent*", Role::kMarker, "", ""},
    {"Vulkan", "vkCmdSet*", Role::kBind, "", "Settings *"},
    {"Vulkan", "vkUpdateDescriptorSets", Role::kWrite, "", ""},
    // --- OpenGL, and OpenGL ES
    {"OpenGL", "glDrawElementsInstanced*", Role::kDraw, "{count} indices \xC3\x97 {instancecount}", ""},
    {"OpenGL", "glDrawArraysInstanced*", Role::kDraw, "{count} vertices \xC3\x97 {instancecount}", ""},
    {"OpenGL", "glDraw*Indirect*", Role::kDraw, "from the indirect buffer", ""},
    {"OpenGL", "glDrawElements*", Role::kDraw, "{count} indices", ""},
    {"OpenGL", "glDrawRangeElements*", Role::kDraw, "{count} indices", ""},
    {"OpenGL", "glDrawArrays*", Role::kDraw, "{count} vertices", ""},
    {"OpenGL", "glDrawTransformFeedback*", Role::kDraw, "", ""},
    {"OpenGL", "glMultiDraw*", Role::kDraw, "{drawcount} draws", ""},
    {"OpenGL", "glDispatchCompute", Role::kDispatch, "{num_groups_x} \xC3\x97 {num_groups_y} \xC3\x97 {num_groups_z} groups", ""},
    {"OpenGL", "glDispatchCompute*", Role::kDispatch, "", ""},
    {"OpenGL", "glClearColor*", Role::kBind, "", "Settings Clear colour"},
    {"OpenGL", "glClearDepth*", Role::kBind, "", "Settings Clear depth"},
    {"OpenGL", "glClearStencil", Role::kBind, "", "Settings Clear stencil"},
    {"OpenGL", "glClear", Role::kClear, "{mask}", ""},
    {"OpenGL", "glClear*", Role::kClear, "{buffer}{texture}", ""},
    {"OpenGL", "glBlit*Framebuffer*", Role::kCopy, "{readFramebuffer} \xE2\x86\x92 {drawFramebuffer}", ""},
    {"OpenGL", "glCopyImageSubData*", Role::kCopy, "{srcName} \xE2\x86\x92 {dstName}", ""},
    {"OpenGL", "glCopy*", Role::kCopy, "", ""},
    {"OpenGL", "glPushDebugGroup*", Role::kPush, "message", ""},
    {"OpenGL", "glPushGroupMarkerEXT", Role::kPush, "message", ""},
    {"OpenGL", "glPopDebugGroup*", Role::kPop, "", ""},
    {"OpenGL", "glPopGroupMarkerEXT", Role::kPop, "", ""},
    {"OpenGL", "glInsertEventMarkerEXT", Role::kMarker, "marker", ""},
    {"OpenGL", "glStringMarkerGREMEDY", Role::kMarker, "marker", ""},
    {"OpenGL", "glDebugMessageInsert*", Role::kMarker, "message", ""},
    {"OpenGL", "*SwapBuffers*", Role::kPresent, "", ""},
    {"OpenGL", "CGLFlushDrawable", Role::kPresent, "", ""},
    {"OpenGL", "eglPostSubBufferNV", Role::kPresent, "", ""},
    {"OpenGL", "glObjectLabel*", Role::kName, "", ""},
    {"OpenGL", "glLabelObjectEXT", Role::kName, "", ""},
    {"OpenGL", "glObjectPtrLabel*", Role::kName, "", ""},
    {"OpenGL", "glActiveTexture*", Role::kUnit, "", ""},
    {"OpenGL", "glUseProgram", Role::kBind, "{program}", "Shaders Program"},
    {"OpenGL", "glBindProgramPipeline*", Role::kBind, "{pipeline}", "Shaders Program pipeline"},
    {"OpenGL", "glUniform*", Role::kBind, "", "Resources Uniform {location}"},
    {"OpenGL", "glProgramUniform*", Role::kBind, "", "Resources Uniform {location} of {Program}"},
    {"OpenGL", "glBindFramebuffer*", Role::kBind, "{framebuffer}", "Targets Framebuffer {target}"},
    {"OpenGL", "glBindVertexArray*", Role::kBind, "{vaobj}", "Inputs Vertex array"},
    {"OpenGL", "glBindTexture", Role::kBind, "{texture}", "Resources Texture {target} in unit {unit}"},
    {"OpenGL", "glBindTextureUnit", Role::kBind, "{texture}", "Resources Texture in unit {texunit}"},
    {"OpenGL", "glBindMultiTextureEXT", Role::kBind, "{texture}", "Resources Texture {target} in unit {texunit}"},
    {"OpenGL", "glBindTextures", Role::kBind, "", "Resources Textures from unit {first}"},
    {"OpenGL", "glBindSampler*", Role::kBind, "", "Resources Sampler in unit {unit}{first}"},
    {"OpenGL", "glBindImageTexture*", Role::kBind, "", "Resources Image {unit}{first}"},
    {"OpenGL", "glBindBufferBase*", Role::kBind, "{buffer}", "Resources Buffer {target} {index}"},
    {"OpenGL", "glBindBufferRange*", Role::kBind, "", "Resources Buffer {target} {index}"},
    {"OpenGL", "glBindBuffers*", Role::kBind, "", "Resources Buffers {target} from {first}"},
    {"OpenGL", "glBindBuffer*", Role::kBind, "{buffer}", "Inputs Buffer {target}"},
    {"OpenGL", "glEnable", Role::kBind, "on", "Settings {cap}"},
    {"OpenGL", "glDisable", Role::kBind, "off", "Settings {cap}"},
    {"OpenGL", "glEnablei*", Role::kBind, "on", "Settings {cap} {index}"},
    {"OpenGL", "glDisablei*", Role::kBind, "off", "Settings {cap} {index}"},
    {"OpenGL", "glPixelStore*", Role::kBind, "{param}", "Settings {pname}"},
    {"OpenGL", "glHint", Role::kBind, "{mode}", "Settings {target}"},
    {"OpenGL", "glBlend*", Role::kBind, "", "Settings *"},
    {"OpenGL", "glStencil*", Role::kBind, "", "Settings *"},
    {"OpenGL", "glPolygon*", Role::kBind, "", "Settings *"},
    {"OpenGL", "glDepth*", Role::kBind, "", "Settings *"},
    {"OpenGL", "glColorMask*", Role::kBind, "", "Settings *"},
    {"OpenGL", "glCullFace", Role::kBind, "", "Settings *"},
    {"OpenGL", "glFrontFace", Role::kBind, "", "Settings *"},
    {"OpenGL", "glViewport*", Role::kBind, "", "Settings *"},
    {"OpenGL", "glScissor*", Role::kBind, "", "Settings *"},
    {"OpenGL", "glLineWidth", Role::kBind, "", "Settings *"},
    {"OpenGL", "glPointSize", Role::kBind, "", "Settings *"},
    {"OpenGL", "glLogicOp", Role::kBind, "", "Settings *"},
    {"OpenGL", "glPatchParameter*", Role::kBind, "", "Settings *"},
    {"OpenGL", "glPrimitiveRestartIndex", Role::kBind, "", "Settings *"},
    {"OpenGL", "glSampleCoverage*", Role::kBind, "", "Settings *"},
    {"OpenGL", "glMinSampleShading*", Role::kBind, "", "Settings *"},
    // --- Direct3D 11 and 12
    {"D3D", "DrawIndexedInstanced", Role::kDraw, "{IndexCountPerInstance} indices \xC3\x97 {InstanceCount}", ""},
    {"D3D", "DrawInstanced", Role::kDraw, "{VertexCountPerInstance} vertices \xC3\x97 {InstanceCount}", ""},
    {"D3D", "DrawIndexed", Role::kDraw, "{IndexCount} indices", ""},
    {"D3D", "Draw", Role::kDraw, "{VertexCount} vertices", ""},
    {"D3D", "Draw*", Role::kDraw, "", ""},
    {"D3D", "DispatchMesh", Role::kDraw, "{ThreadGroupCountX} \xC3\x97 {ThreadGroupCountY} \xC3\x97 {ThreadGroupCountZ} mesh groups", ""},
    {"D3D", "Dispatch", Role::kDispatch, "{ThreadGroupCountX} \xC3\x97 {ThreadGroupCountY} \xC3\x97 {ThreadGroupCountZ} groups", ""},
    {"D3D", "Dispatch*", Role::kDispatch, "", ""},
    {"D3D", "ExecuteIndirect*", Role::kDraw, "up to {MaxCommandCount}", ""},
    {"D3D", "BuildRaytracingAccelerationStructure", Role::kDispatch, "", ""},
    {"D3D", "Clear*View*", Role::kClear, "{pRenderTargetView}{pDepthStencilView}{pUnorderedAccessView}", ""},
    {"D3D", "Copy*", Role::kCopy, "", ""},
    {"D3D", "Resolve*", Role::kCopy, "", ""},
    {"D3D", "UpdateSubresource*", Role::kCopy, "{pDstResource}", ""},
    {"D3D", "GenerateMips", Role::kCopy, "", ""},
    {"D3D", "Present*", Role::kPresent, "", ""},
    {"D3D", "SwapchainPresent", Role::kPresent, "", ""},
    {"D3D", "BeginRenderPass", Role::kPassBegin, "", "Targets Render pass"},
    {"D3D", "EndRenderPass", Role::kPassEnd, "", ""},
    {"D3D", "PushMarker", Role::kPush, "MarkerText", ""},
    {"D3D", "BeginEvent", Role::kPush, "MarkerText", ""},
    {"D3D", "PopMarker", Role::kPop, "", ""},
    {"D3D", "EndEvent", Role::kPop, "", ""},
    {"D3D", "SetMarker", Role::kMarker, "MarkerText", ""},
    {"D3D", "Reset", Role::kRecord, "", ""},
    {"D3D", "ExecuteCommandLists", Role::kSubmit, "", ""},
    {"D3D", "ExecuteBundle", Role::kSubmit, "", ""},
    {"D3D", "SetDebugName", Role::kName, "", ""},
    {"D3D", "SetName", Role::kName, "", ""},
    {"D3D", "SetPipelineState*", Role::kBind, "", "Shaders Pipeline"},
    {"D3D", "OMSetRenderTargets*", Role::kBind, "", "Targets Render targets"},
    {"D3D", "SO*", Role::kBind, "", "Targets *"},
    {"D3D", "IA*", Role::kBind, "", "Inputs *"},
    {"D3D", "SetGraphicsRoot*", Role::kBind, "", "Resources * {RootParameterIndex}"},
    {"D3D", "SetComputeRoot*", Role::kBind, "", "Resources * {RootParameterIndex}"},
    {"D3D", "SetDescriptorHeaps", Role::kBind, "", "Resources *"},
    {"D3D", "??SetShader", Role::kBind, "", "Shaders *"},
    {"D3D", "??SetShaderResources", Role::kBind, "", "Resources * from {StartSlot}"},
    {"D3D", "??SetConstantBuffers*", Role::kBind, "", "Resources * from {StartSlot}"},
    {"D3D", "??SetSamplers", Role::kBind, "", "Resources * from {StartSlot}"},
    {"D3D", "??Set*", Role::kBind, "", "Settings *"},
};

bool fits(std::string_view call, std::string_view pattern) {
    if (pattern.empty()) return call.empty();
    if (pattern[0] == '*') {
        for (size_t i = 0; i <= call.size(); ++i)
            if (fits(call.substr(i), pattern.substr(1))) return true;
        return false;
    }
    return !call.empty() && (pattern[0] == '?' || pattern[0] == call[0]) && fits(call.substr(1), pattern.substr(1));
}

// "ID3D11DeviceContext::Draw" without its class.
std::string_view bare(std::string_view call) {
    const size_t c = call.rfind("::");
    return c == std::string_view::npos ? call : call.substr(c + 2);
}

// Each call's row, found once for each name.
struct Rules {
    std::string_view api;
    std::unordered_map<std::string_view, const Rule*> seen;
    const Rule* of(std::string_view call) {
        const auto [it, fresh] = seen.try_emplace(call, nullptr);
        if (fresh)
            for (const Rule& r : kRules)
                if (api.starts_with(r.api) && fits(bare(call), r.call)) {
                    it->second = &r;
                    break;
                }
        return it->second;
    }
};

// "VK_FORMAT_R8G8B8A8_UNORM" -> "R8G8B8A8_UNORM".
std::string short_word(std::string_view w) {
    if (const size_t bar = w.find(" | "); bar != std::string_view::npos) return short_word(w.substr(0, bar)) + " | " + short_word(w.substr(bar + 3));
    for (const std::string_view p : {"VK_FORMAT_", "DXGI_FORMAT_", "VK_PIPELINE_BIND_POINT_", "VK_DESCRIPTOR_TYPE_", "VK_ATTACHMENT_LOAD_OP_", "VK_ATTACHMENT_STORE_OP_", "VK_SHADER_STAGE_", "VK_INDEX_TYPE_", "VK_PRIMITIVE_TOPOLOGY_", "D3D_PRIMITIVE_TOPOLOGY_", "D3D11_PRIMITIVE_TOPOLOGY_", "GL_"})
        if (w.starts_with(p)) return std::string(w.substr(p.size()));
    return std::string(w);
}

// "vkCmdSetDepthBias", "glBlendFunc" as words: "Depth bias", "Blend func".
std::string as_words(std::string_view call) {
    for (const std::string_view p : {"vkCmdSet", "vkCmd", "vk", "gl", "Set"})
        if (call.starts_with(p) && call.size() > p.size()) {
            call.remove_prefix(p.size());
            break;
        }
    for (const std::string_view e : {"EXT", "KHR", "NV", "ARB", "AMD", "OES"})
        if (call.ends_with(e) && call.size() > e.size()) call.remove_suffix(e.size());
    std::string out;
    const auto up = [](char c) { return std::isupper(static_cast<unsigned char>(c)) != 0; };
    for (size_t i = 0; i < call.size(); ++i) {
        const char c = call[i];
        const bool start = i && up(c) && (!up(call[i - 1]) || (i + 1 < call.size() && std::islower(static_cast<unsigned char>(call[i + 1]))));
        if (start) out += ' ';
        const bool alone = up(c) && ((i && up(call[i - 1])) || (i + 1 < call.size() && up(call[i + 1])));  // ("OM", "RGB")
        out += i && !alone ? static_cast<char>(std::tolower(static_cast<unsigned char>(c))) : c;
    }
    if (!out.empty()) out[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(out[0])));
    return out;
}

// What a resource is, by its type's name ("VkImage", "ID3D11Texture2D *") or, OpenGL's, by its parameter's.
std::string kind_of(std::string_view type, std::string_view name) {
    if (name == "FBO") return "Framebuffer";
    if (type.empty() || type == "id" || type == "ResourceId") return "Resource";
    if (type == "GLResource") {
        std::string k(name);
        if (k == "array" || k == "vaobj") return "Vertex array";
        if (k == "pipeline") return "Program pipeline";
        if (k == "id" || k == "Resource" || k == "obj") return "Resource";
        if (!k.empty()) k[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(k[0])));
        return k;
    }
    for (const std::string_view p : {"ID3D11", "ID3D12", "IDXGI", "Vk", "ID3D"})
        if (type.starts_with(p)) {
            type.remove_prefix(p.size());
            break;
        }
    while (!type.empty() && (type.back() == '*' || type.back() == ' ')) type.remove_suffix(1);
    if (type == "DeviceChild") return "Resource";  // (what all of Direct3D's are)
    std::string k = as_words(type);
    if (k.size() > 3 && k.ends_with(" d") && k[k.size() - 3] >= '1' && k[k.size() - 3] <= '3') k.replace(k.size() - 2, 2, "D");  // ("Texture2D")
    return k;
}

void each_resource(const GfxValue& v, const auto& f) {
    if (v.kind == GfxValue::Kind::kResource) return v.u ? f(v) : void();
    for (const GfxValue& k : v.kids) each_resource(k, f);
}

// The parameter that says what a call is recorded on: the same for all of them.
bool is_on(std::string_view name) { return name == "commandBuffer" || name == "pCommandList" || name == "pContext"; }
bool is_list(std::string_view type) { return type == "VkCommandBuffer" || type.starts_with("ID3D12GraphicsCommandList") || type.starts_with("ID3D12CommandList"); }

// The command list a call is written into, 0 if it is done at once.
u64 list_of(const GfxValue& call) {
    for (const GfxValue& k : call.kids)
        if (k.kind == GfxValue::Kind::kResource && is_list(k.type)) return k.u;
    return 0;
}

std::string filled(const GfxFrame& f, std::string_view text, const GfxValue& call, u64 unit = 0) {
    std::string out;
    while (!text.empty()) {
        const size_t b = text.find('{');
        out += text.substr(0, b);
        if (b == std::string_view::npos) break;
        const size_t e = text.find('}', b);
        const std::string_view field = text.substr(b + 1, e - b - 1);
        text.remove_prefix(e + 1);
        if (field == "unit" && !call.kid("unit")) {
            out += std::to_string(unit);
        } else if (const GfxValue* v = call.at(field)) {
            out += v->kind == GfxValue::Kind::kResource ? (v->u ? f.name_of(v->u) : "none") : v->kind == GfxValue::Kind::kEnum ? short_word(v->line()) : v->line(60);
        }
    }
    return out;
}

// ---------------------------------------------------------------- the frame

struct Builder {
    GfxFrame* f;
    Rules rules;
    std::unordered_map<u64, std::vector<u32>> lists;  // (each command list's calls, as it stands)
    struct Open {
        GfxWhat what;
        u32 event;
    };
    std::vector<Open> open;
    u32 depth = 0;

    GfxResource& resource(u64 id, const GfxValue& v) {
        const auto [it, fresh] = f->resources.try_emplace(id);
        GfxResource& r = it->second;
        if (fresh) {
            r.id = id;
            f->listed.push_back(id);
        }
        if (r.kind.empty() || r.kind == "Resource") r.kind = kind_of(v.type, v.name);
        return r;
    }

    void note(u32 call, const GfxValue& v, const Rule* r) {
        const GfxCall& c = f->of->calls[call];
        if (c.id == 3) {  // (what it held as the frame started)
            const GfxValue* id = v.kid("id");
            if (id && id->u) {
                resource(id->u, *id).held = call;
                if (const GfxValue* t = v.kid("Type"); t && f->resources[id->u].kind == "Resource") f->resources[id->u].kind = t->text;
            }
            return;
        }
        if (c.id < 1000 && f->started == ~0u && v.kid("state")) f->started = call;
        if (c.id < 1000 && c.id != 1) return;
        if (r && r->role == Role::kName) {
            const GfxValue *id = nullptr, *name = nullptr;
            for (const GfxValue& k : v.kids) {
                if (k.kind == GfxValue::Kind::kResource && !id) id = &k;
                if (k.kind == GfxValue::Kind::kText) name = &k;
            }
            if (id && name && id->u) resource(id->u, *id).name = name->text;
            return;
        }
        // A resource a call names at its top that was not there before is what it made.
        for (const GfxValue& k : v.kids) {
            if (k.kind != GfxValue::Kind::kResource || !k.u) continue;
            const bool fresh = !f->resources.contains(k.u);
            GfxResource& x = resource(k.u, k);
            if (fresh) x.made = call;
        }
        each_resource(v, [&](const GfxValue& k) {
            GfxResource& x = resource(k.u, k);
            if (x.made != call && (x.calls.empty() || x.calls.back() != call)) x.calls.push_back(call);
        });
    }

    u32 event(GfxWhat what, std::string name, std::string about, u32 at) {
        GfxEvent e;
        e.what = what;
        e.name = std::move(name);
        e.about = std::move(about);
        e.at = at;
        e.parent = open.empty() ? -1 : static_cast<i32>(open.back().event);
        const u32 i = static_cast<u32>(f->events.size());
        e.end = i + 1;
        f->events.push_back(std::move(e));
        return i;
    }
    void close(size_t to) {
        while (open.size() > to) {
            f->events[open.back().event].end = static_cast<u32>(f->events.size());
            open.pop_back();
        }
    }
    void close_last(GfxWhat what) {  // (the last open one of a kind, and what was left open in it)
        for (size_t i = open.size(); i-- > 0;)
            if (open[i].what == what) return close(i);
            else if (open[i].what == GfxWhat::kCommands) return;
    }

    void run(const std::vector<u32>& list, std::string title) {
        if (depth > 8) return;
        ++depth;
        const size_t outside = open.size();
        const u32 start = static_cast<u32>(f->order.size());
        if (!title.empty()) open.push_back({GfxWhat::kCommands, event(GfxWhat::kCommands, std::move(title), "", start)});
        for (const u32 c : list) one(c, start);
        close(outside);
        --depth;
    }

    void one(u32 call, u32 start) {
        if (f->order.size() >= kOrderMost) return f->cut = true, void();
        const u32 at = static_cast<u32>(f->order.size());
        f->order.push_back(call);
        f->scope.push_back(start);
        const GfxCall& c = f->of->calls[call];
        const Rule* r = rules.of(c.name);
        if (!r) return;
        GfxValue v;
        std::string why;
        f->of->read(call, &v, &why);
        const std::string name(bare(c.name));
        const auto action = [&](GfxWhat what, u32* n) {
            const u32 e = event(what, name, filled(*f, r->show, v), at);
            ++*n;
            f->events[e].number = f->draws + f->dispatches + f->clears + f->copies;
            if (what == GfxWhat::kDraw || what == GfxWhat::kDispatch)
                for (const Open& o : open) ++f->events[o.event].draws;
        };
        switch (r->role) {
            case Role::kDraw: return action(GfxWhat::kDraw, &f->draws);
            case Role::kDispatch: return action(GfxWhat::kDispatch, &f->dispatches);
            case Role::kClear: return action(GfxWhat::kClear, &f->clears);
            case Role::kCopy: return action(GfxWhat::kCopy, &f->copies);
            case Role::kPresent: return close(0), event(GfxWhat::kPresent, name, filled(*f, r->show, v), at), void();
            case Role::kPassBegin: {
                const u64 id = r->show.empty() ? 0 : v.num(r->show);
                ++f->passes;
                open.push_back({GfxWhat::kPass, event(GfxWhat::kPass, id ? f->name_of(id) : "Render pass", "", at)});
                return;
            }
            case Role::kPassEnd: return close_last(GfxWhat::kPass);
            case Role::kPassNext: event(GfxWhat::kMarker, "Next subpass", "", at); return;
            case Role::kPush: open.push_back({GfxWhat::kGroup, event(GfxWhat::kGroup, v.at(r->show) ? v.word(r->show) : name, "", at)}); return;
            case Role::kPop: return close_last(GfxWhat::kGroup);
            case Role::kMarker: event(GfxWhat::kMarker, v.at(r->show) && !r->show.empty() ? v.word(r->show) : name, "", at); return;
            case Role::kSubmit: {
                std::vector<u64> ids;
                for (const GfxValue& k : v.kids)
                    if (k.kind != GfxValue::Kind::kResource || list_of(v) != k.u)
                        each_resource(k, [&](const GfxValue& x) {
                            if (is_list(x.type)) ids.push_back(x.u);
                        });
                for (const u64 id : ids)
                    if (const auto l = lists.find(id); l != lists.end()) run(std::vector(l->second), f->name_of(id));
                return;
            }
            default: return;
        }
    }
};

void count_groups(GfxFrame* f) {
    for (GfxEvent& e : f->events)
        if (e.what == GfxWhat::kGroup || e.what == GfxWhat::kPass || e.what == GfxWhat::kCommands) e.about = std::to_string(e.draws) + (e.draws == 1 ? " draw" : " draws");
}

// ---------------------------------------------------------------- state

// A resource's name and what it is, "Checker  (64 × 64 R8G8B8A8_UNORM)": a view's with no name of its own, its image's.
std::string titled(const GfxFrame& f, u64 id) {
    if (!id) return "none";
    const auto it = f.resources.find(id);
    if (const u64 i = gfx_image_of(f, id); i != id && it != f.resources.end() && it->second.name.empty()) id = i;
    const std::string a = f.about(id);
    return f.name_of(id) + (a.empty() ? "" : "  (" + a + ")");
}

GfxNode node_of(const GfxFrame& f, const GfxValue& v, u32 depth = 0) {
    using K = GfxValue::Kind;
    GfxNode n;
    n.name = v.name;
    n.open = depth < 1;
    if (v.kind == K::kResource) {
        n.resource = v.u;
        n.value = titled(f, v.u);
        return n;
    }
    if (v.kind == K::kStruct || v.kind == K::kArray) {
        const bool plain = v.kids.size() <= 4 && std::ranges::none_of(v.kids, [](const GfxValue& k) { return k.kind == K::kStruct || k.kind == K::kArray || k.kind == K::kResource || k.kind == K::kText || k.kind == K::kBytes; });
        n.value = plain ? v.line(120) : v.kind == K::kArray ? std::to_string(v.kids.size()) + (v.kids.size() == 1 ? " item" : " items") : "";
        if (plain && (v.kind == K::kArray || v.kids.empty())) return n;
        // (A list of one is that one.)
        if (v.kind == K::kArray && v.kids.size() == 1) {
            GfxNode one = node_of(f, v.kids[0], depth + 1);
            one.name = v.name;
            if (one.value.empty()) one.value = "1 item";
            return one;
        }
        for (size_t i = 0; i < v.kids.size(); ++i) {
            const GfxValue& k = v.kids[i];
            if (i == kListMost) {
                n.add(kMore, std::to_string(v.kids.size() - i) + " more");
                break;
            }
            // (What says nothing: Vulkan's structures' types, counts of what is listed, nothing said by the driver.)
            if (k.name == "sType" || k.name == "pNextType" || (k.name == "pNext" && k.kind == K::kNull)) continue;
            if (k.name == "DebugMessages" && k.kids.empty()) continue;
            GfxNode x = node_of(f, k, depth + 1);
            if (v.kind == K::kArray) x.name = "[" + std::to_string(i) + "]";
            n.kids.push_back(std::move(x));
        }
        return n;
    }
    n.value = v.line(200);
    if (v.kind == K::kText && v.text.find('\n') != std::string::npos) n.value = std::to_string(std::ranges::count(v.text, '\n') + 1) + " lines";
    return n;
}

bool read(const GfxFrame& f, u32 call, GfxValue* v) {
    std::string why;
    return call != ~0u && f.of->read(call, v, &why);
}

GfxNode call_node(const GfxFrame& f, u32 call) {
    GfxValue v;
    std::string why;
    const bool good = f.of->read(call, &v, &why);
    GfxNode n = node_of(f, v);
    n.name = bare(f.of->calls[call].name);
    n.value.clear();
    if (!good) n.add("Not read", why);
    return n;
}

// How a resource was made, under its line.
void made_under(const GfxFrame& f, u64 id, GfxNode* n) {
    const auto it = f.resources.find(id);
    if (it == f.resources.end() || it->second.made == ~0u) return;
    GfxNode m = call_node(f, it->second.made);
    // (The device it was asked of, and its own number again, say nothing.)
    std::erase_if(m.kids, [&](const GfxNode& k) { return k.resource == id || k.name == "device" || k.name == "pAllocator"; });
    for (GfxNode& k : m.kids) {
        if (k.name == "CreateInfo")
            for (GfxNode& x : k.kids) n->kids.push_back(std::move(x));
        else
            n->kids.push_back(std::move(k));
    }
}

std::string bytes_as_numbers(std::string_view b) {
    std::string out;
    for (size_t i = 0; i + 4 <= b.size() && i < 64; i += 4) {
        u32 w;
        std::memcpy(&w, b.data() + i, 4);
        const float x = std::bit_cast<float>(w);
        const float a = x < 0 ? -x : x;
        char s[48];
        // (A push constant's kinds are the shader's to know: what reads as a likely float is shown as one.)
        if (!w || (a >= 1e-6F && a <= 1e9F))
            std::snprintf(s, sizeof s, "%s%g", i ? ", " : "", static_cast<double>(x));
        else
            std::snprintf(s, sizeof s, "%s%u", i ? ", " : "", w);
        out += s;
    }
    return b.size() > 64 ? out + ", " + kMore : out;
}

struct Flat {
    u32 binding = 0, index = 0, count = 1;
};
// A Vulkan descriptor set's descriptors, as they lie one after another: by its layout.
std::vector<Flat> layout_of(const GfxFrame& f, u64 set, size_t many) {
    std::vector<Flat> out;
    GfxValue made, layout;
    const auto s = f.resources.find(set);
    if (s == f.resources.end() || !read(f, s->second.made, &made)) return out;
    const auto l = f.resources.find(made.num("AllocateInfo.pSetLayouts.0"));
    if (l == f.resources.end() || !read(f, l->second.made, &layout)) return out;
    const GfxValue* b = layout.at("CreateInfo.pBindings");
    if (!b) return out;
    std::map<u32, u32> counts;
    for (const GfxValue& k : b->kids) counts[static_cast<u32>(k.num("binding"))] = static_cast<u32>(std::min<u64>(k.num("descriptorCount"), 1u << 24));
    for (const auto& [binding, n] : counts)
        for (u32 i = 0; i < n && out.size() < many; ++i) out.push_back({binding, i, n});
    return out;
}

struct Stater {
    const GfxFrame& f;
    Rules rules;
    std::vector<u64> into, reads;  // images, for their pictures

    void image(std::vector<u64>* to, u64 id) {
        const u64 i = gfx_image_of(f, id);
        const auto it = f.resources.find(i);
        if (it == f.resources.end() || (it->second.kind != "Image" && it->second.kind != "Texture" && !it->second.kind.starts_with("Texture2D"))) return;
        if (std::ranges::find(*to, i) == to->end()) to->push_back(i);
    }

    void descriptor(GfxNode* under, const Flat& at, std::string_view type, u64 resource, u64 sampler, std::string more) {
        GfxNode& n = under->add("Binding " + std::to_string(at.binding) + (at.count > 1 ? "[" + std::to_string(at.index) + "]" : ""));
        n.resource = resource ? resource : sampler;
        n.value = short_word(type) + "  " + titled(f, n.resource);
        if (resource && sampler) n.value += ", " + f.name_of(sampler);
        n.value += more;
        if (resource) image(&reads, resource);
    }

    void write(GfxNode* under, const GfxValue& w) {  // (a VkWriteDescriptorSet)
        const std::string type = w.word("descriptorType");
        for (const std::string_view list : {"pImageInfo", "pBufferInfo", "pTexelBufferView"}) {
            const GfxValue* l = w.kid(list);
            for (size_t i = 0; l && i < l->kids.size() && i < kListMost; ++i) {
                const GfxValue& k = l->kids[i];
                const Flat at{static_cast<u32>(w.num("dstBinding")), static_cast<u32>(w.num("dstArrayElement") + i), static_cast<u32>(l->kids.size() + w.num("dstArrayElement"))};
                const u64 r = k.kind == GfxValue::Kind::kResource ? k.u : list == "pImageInfo" ? k.num("imageView") : k.num("buffer");
                std::string more;
                if (list == "pBufferInfo") more = range(k.num("offset"), k.num("range"));
                descriptor(under, at, type, r, k.num("sampler"), more);
            }
        }
    }
    static std::string range(u64 offset, u64 size) {
        std::string s = offset ? ", from " + std::to_string(offset) : "";
        return size != ~0ull && size ? s + ", " + size_text(size) : s;
    }

    // What a descriptor set held at a place in the order: as the frame started, and what was written since.
    void set(GfxNode* under, u64 id, u32 until) {
        const auto r = f.resources.find(id);
        if (r == f.resources.end()) return;
        std::map<std::pair<u32, u32>, GfxNode> at;
        GfxValue held;
        if (read(f, r->second.held, &held)) {
            const GfxValue* b = held.kid("Bindings");
            const std::vector<Flat> flat = layout_of(f, id, b ? b->kids.size() : 0);
            for (size_t i = 0; b && i < b->kids.size() && i < kListMost * 4; ++i) {
                const GfxValue& k = b->kids[i];
                const Flat where = i < flat.size() ? flat[i] : Flat{static_cast<u32>(i), 0, 1};
                GfxNode one;
                const u64 res = k.kid("bufferInfo") ? (k.num("texelBufferView") ? k.num("texelBufferView") : k.num("bufferInfo.buffer") ? k.num("bufferInfo.buffer") : k.num("imageInfo.imageView")) : k.num("resource");
                const u64 samp = k.kid("imageInfo") ? k.num("imageInfo.sampler") : k.num("sampler");
                if (!res && !samp) continue;
                descriptor(&one, where, k.word("type"), res, samp, k.kid("range") ? range(k.num("offset"), k.num("range")) : "");
                at[{where.binding, where.index}] = std::move(one.kids[0]);
            }
        }
        for (const u32 c : r->second.calls) {
            if (rules.of(f.of->calls[c].name) == nullptr || rules.of(f.of->calls[c].name)->role != Role::kWrite) continue;
            if (until < f.order.size() && c > f.order[until]) break;
            GfxValue v;
            if (!read(f, c, &v)) continue;
            const GfxValue* w = v.kid("pDescriptorWrites");
            for (size_t i = 0; w && i < w->kids.size(); ++i) {
                if (w->kids[i].num("dstSet") != id) continue;
                GfxNode some;
                write(&some, w->kids[i]);
                u32 n = static_cast<u32>(w->kids[i].num("dstArrayElement"));
                for (GfxNode& k : some.kids) at[{static_cast<u32>(w->kids[i].num("dstBinding")), n++}] = std::move(k);
            }
        }
        for (auto& [k, n] : at) under->kids.push_back(std::move(n));
        if (at.empty()) under->add("Nothing written");
    }

    void attachment(GfxNode* under, const std::string& name, u64 view, const GfxValue* about) {
        GfxNode& n = under->add(name);
        n.resource = gfx_image_of(f, view);
        n.value = titled(f, view ? n.resource : 0);
        if (about && about->at("loadOp")) n.value += ", load: " + short_word(about->word("loadOp")) + ", store: " + short_word(about->word("storeOp"));
        if (view) image(&into, view);
    }

    void pass(GfxNode* under, const GfxValue& v) {
        if (const GfxValue* r = v.kid("pRenderingInfo")) {
            const GfxValue* c = r->kid("pColorAttachments");
            for (size_t i = 0; c && i < c->kids.size(); ++i) attachment(under, "Colour " + std::to_string(i), c->kids[i].num("imageView"), &c->kids[i]);
            if (const GfxValue* d = r->kid("pDepthAttachment"); d && !d->kids.empty()) attachment(under, "Depth", d->num("imageView"), d);
            if (const GfxValue* s = r->kid("pStencilAttachment"); s && !s->kids.empty()) attachment(under, "Stencil", s->num("imageView"), s);
            if (const GfxValue* a = r->at("renderArea.extent")) under->add("Area", a->line());
            return;
        }
        const GfxValue* b = v.kid("RenderPassBegin");
        if (!b) return;
        GfxValue pass, buffer;
        const auto made = [&](u64 id, GfxValue* to) {
            const auto it = f.resources.find(id);
            return it != f.resources.end() && read(f, it->second.made, to);
        };
        made(b->num("renderPass"), &pass);
        made(b->num("framebuffer"), &buffer);
        const GfxValue* views = buffer.at("CreateInfo.pAttachments");
        if (!views || views->kids.empty()) {  // (a framebuffer without images: they come with the pass)
            const GfxValue* next = b->kid("pNext");
            if (next && next->kid("pAttachments")) views = next->kid("pAttachments");
        }
        const GfxValue* ops = pass.at("CreateInfo.pAttachments");
        for (size_t i = 0; views && i < views->kids.size(); ++i) attachment(under, "Attachment " + std::to_string(i), views->kids[i].u, ops && i < ops->kids.size() ? &ops->kids[i] : nullptr);
        if (const GfxValue* a = b->at("renderArea.extent")) under->add("Area", a->line());
        if (const GfxValue* c = b->kid("pClearValues"); c && !c->kids.empty()) {
            GfxNode n = node_of(f, *c, 1);
            n.name = "Clear values";
            under->kids.push_back(std::move(n));
        }
    }

    // An OpenGL framebuffer's attachments: as the frame started, and what was attached since.
    void framebuffer(GfxNode* under, u64 id, u32 until) {
        const auto r = f.resources.find(id);
        if (r == f.resources.end()) return;
        std::map<std::string, std::pair<u64, std::string>> at;
        GfxValue held;
        static constexpr std::string_view kPlaces[] = {"COLOR_ATTACHMENT0", "COLOR_ATTACHMENT1", "COLOR_ATTACHMENT2", "COLOR_ATTACHMENT3", "COLOR_ATTACHMENT4", "COLOR_ATTACHMENT5", "COLOR_ATTACHMENT6", "COLOR_ATTACHMENT7", "DEPTH_ATTACHMENT", "STENCIL_ATTACHMENT"};
        if (read(f, r->second.held, &held))
            if (const GfxValue* a = held.at("FramebufferState.Attachments"))
                for (size_t i = 0; i < a->kids.size() && i < std::size(kPlaces); ++i)
                    if (const u64 o = a->kids[i].num("obj")) at[std::string(kPlaces[i])] = {o, ""};
        for (const u32 c : r->second.calls) {
            if (until < f.order.size() && c > f.order[until]) break;
            const std::string_view name = f.of->calls[c].name;
            if (name.find("Framebuffer") == std::string_view::npos || (name.find("Texture") == std::string_view::npos && name.find("Renderbuffer") == std::string_view::npos)) continue;
            GfxValue v;
            if (!read(f, c, &v) || !v.kid("attachment")) continue;
            const GfxValue* o = v.kid("texture") ? v.kid("texture") : v.kid("renderbuffer");
            const std::string place = short_word(v.word("attachment"));
            if (o && o->u)
                at[place] = {o->u, v.num("level") ? ", level " + std::to_string(v.num("level")) : ""};
            else
                at.erase(place);
        }
        for (const auto& [place, o] : at) {
            attachment(under, place, o.first, nullptr);
            under->kids.back().value += o.second;
        }
        if (at.empty()) under->add("Attachments", "the window's own");
    }

    // An OpenGL program: its shaders, and its uniforms' values.
    void program(GfxNode* under, u64 id, const std::map<std::string, std::pair<u32, u64>>& set) {
        const auto r = f.resources.find(id);
        if (r == f.resources.end()) return;
        for (const u32 c : r->second.calls) {
            if (f.of->calls[c].name != "glAttachShader") continue;
            GfxValue v;
            if (!read(f, c, &v)) continue;
            const u64 s = v.num("shader");
            GfxNode& n = under->add("Shader", titled(f, s));
            n.resource = s;
        }
        GfxValue held;
        if (!read(f, r->second.held, &held)) return;
        GfxNode uniforms;
        uniforms.name = "Uniforms";
        const GfxValue* u = held.at("ProgramUniforms.ValueUniforms");
        for (size_t i = 0; u && i < u->kids.size(); ++i) {
            const GfxValue* vs = u->kids[i].kid("Values");
            for (size_t j = 0; vs && j < vs->kids.size() && j < kListMost; ++j) {
                const GfxValue& one = vs->kids[j];
                std::string name = u->kids[i].word("Basename");
                if (u->kids[i].num("IsArray")) name += "[" + std::to_string(j) + "]";
                const GfxValue* data = one.kid("data");
                std::string value = data ? data->line() : "";
                const std::string place = one.kid("Location") ? one.kid("Location")->line() : "";
                for (const std::string& key : {"Resources Uniform " + place, "Resources Uniform " + place + " of " + f.name_of(id)})
                    if (const auto it = set.find(key); it != set.end()) {
                        GfxValue v;
                        if (read(f, it->second.first, &v) && v.num("Program") == id && v.kid("values")) value = v.kid("values")->line();
                    }
                uniforms.add(name, value + (one.kid("Type") ? "  " + short_word(one.word("Type")) : ""));
            }
        }
        if (!uniforms.kids.empty()) under->kids.push_back(std::move(uniforms));
    }

    // A pipeline: its shaders, a line each, then how it was made.
    void pipeline(GfxNode* under, u64 id) {
        const auto r = f.resources.find(id);
        GfxValue v;
        if (r == f.resources.end() || !read(f, r->second.made, &v)) return;
        const auto stage = [&](const GfxValue& s) {
            std::string name = short_word(s.word("stage"));
            if (const size_t bit = name.find("_BIT"); bit != std::string::npos) name.resize(bit);
            for (size_t i = 1; i < name.size(); ++i) name[i] = name[i] == '_' ? ' ' : static_cast<char>(std::tolower(static_cast<unsigned char>(name[i])));
            GfxNode& n = under->add(name + " shader", titled(f, s.num("module")) + ", " + s.word("pName"));
            n.resource = s.num("module");
            if (const GfxValue* k = s.kid("pSpecializationInfo"); k && !k->kids.empty()) n.kids.push_back(node_of(f, *k, 1));
        };
        if (const GfxValue* all = v.at("CreateInfo.pStages"))
            for (const GfxValue& s : all->kids) stage(s);
        if (const GfxValue* s = v.at("CreateInfo.stage")) stage(*s);
        const size_t shaders = under->kids.size();
        made_under(f, id, under);
        size_t i = 0;
        std::erase_if(under->kids, [&](const GfxNode& k) {
            if (i++ < shaders) return false;
            for (const std::string_view no : {"pStages", "stage", "stageCount", "count", "pipelineCache", "InlineShaderIDs", "InlineShaderID", "basePipelineHandle", "basePipelineIndex"})
                if (k.name == no) return true;
            return k.name == "flags" && k.value == "0";
        });
    }

    // An OpenGL vertex array: as the frame started, and what was set in it since.
    void vertices(GfxNode* under, u64 id, u32 until) {
        const auto r = f.resources.find(id);
        if (r == f.resources.end()) return;
        GfxValue v;
        if (read(f, r->second.held, &v) && v.kid("VAOState")) {
            GfxNode n = node_of(f, *v.kid("VAOState"), 1);
            n.name = "As the frame started";
            under->kids.push_back(std::move(n));
        }
        std::map<std::string, GfxNode> at;
        for (const u32 c : r->second.calls) {
            if (until < f.order.size() && c > f.order[until]) break;
            const std::string_view name = f.of->calls[c].name;
            if (name.starts_with("glBindVertexArray") || name.starts_with("glObjectLabel") || !read(f, c, &v)) continue;
            GfxNode n;
            n.name = as_words(name);
            for (const std::string_view k : {"index", "attribindex", "bindingindex", "first"})
                if (const GfxValue* i = v.kid(k)) n.name += " " + i->line();
            for (const GfxValue& k : v.kids) {
                if (k.kind == GfxValue::Kind::kResource && k.u == id) continue;
                if (k.kind == GfxValue::Kind::kResource) n.resource = k.u;
                if (k.name == "index" || k.name == "attribindex" || k.name == "bindingindex" || k.name == "first") continue;
                n.value += (n.value.empty() ? "" : ", ") + std::string(k.name) + " " + (k.kind == GfxValue::Kind::kResource ? k.u ? f.name_of(k.u) : "none" : short_word(k.line(60)));
            }
            const std::string key = n.name;
            at[key] = std::move(n);
        }
        for (auto& [k, n] : at) under->kids.push_back(std::move(n));
    }

    // One thing set, as its lines.
    GfxNode slot(const std::string& key, u32 call, u64 unit, u32 at, const std::map<std::string, std::pair<u32, u64>>& all) {
        const Rule* r = rules.of(f.of->calls[call].name);
        GfxValue v;
        std::string why;
        const bool good = f.of->read(call, &v, &why);
        GfxNode n;
        n.name = key.substr(key.find(' ') + 1);
        n.open = !key.starts_with("Settings");
        n.value = filled(f, r->show, v, unit);
        if (!good) return n.add("Not read", why), n;
        const std::string_view name = bare(f.of->calls[call].name);
        if (r->role == Role::kPassBegin) {
            if (const u64 p = r->show.empty() ? 0 : v.num(r->show)) n.value = f.name_of(p), n.resource = p;
            pass(&n, v);
            return n;
        }
        if (const GfxValue* sets = v.at("pDescriptorSets") ? v.at("pDescriptorSets") : v.at("BindDescriptorSetsInfo.pDescriptorSets")) {
            const u64 first = v.kid("firstSet") ? v.num("firstSet") : v.num("BindDescriptorSetsInfo.firstSet");
            for (size_t i = 0; i < sets->kids.size(); ++i) {
                GfxNode& s = n.add("Set " + std::to_string(first + i), sets->kids[i].u ? f.name_of(sets->kids[i].u) : "none");
                s.resource = sets->kids[i].u;
                set(&s, sets->kids[i].u, at);
            }
            return n;
        }
        if (const GfxValue* w = v.kid("pDescriptorWrites") ? v.kid("pDescriptorWrites") : v.kid("Decoded Writes")) {
            for (const GfxValue& k : w->kids) write(&n, k);
            return n;
        }
        if (name == "vkCmdPushConstants" && v.kid("values")) {
            n.value = bytes_as_numbers(v.kid("values")->bytes) + "  " + short_word(v.word("stageFlags"));
            return n;
        }
        // The one resource it sets, and how that was made.
        const GfxValue* only = nullptr;
        for (const GfxValue& k : v.kids)
            if (k.kind == GfxValue::Kind::kResource && !is_list(k.type)) only = only ? &v : &k;
        if (only && only != &v && !r->show.empty()) {
            n.resource = only->u;
            if (r->show.starts_with("{")) n.value = titled(f, only->u);
            if (key.starts_with("Shaders")) {
                if (f.of->api.starts_with("OpenGL"))
                    program(&n, only->u, all);
                else
                    pipeline(&n, only->u);
            } else if (key.starts_with("Targets Framebuffer")) {
                if (only->u) framebuffer(&n, only->u, at);
                else n.value = "the window's own";
            } else if (key == "Inputs Vertex array") {
                vertices(&n, only->u, at);
            } else if (key.starts_with("Resources Texture")) {
                image(&reads, only->u);
            }
            return n;
        }
        GfxNode whole = node_of(f, v);
        std::erase_if(whole.kids, [&](const GfxNode& k) { return is_on(k.name); });
        if (whole.kids.size() == 1 && n.value.empty() && whole.kids[0].kids.empty()) {
            n.value = whole.kids[0].value;
            n.resource = whole.kids[0].resource;
        } else if (r->show.empty()) {
            std::string line;
            if (std::ranges::all_of(whole.kids, [](const GfxNode& k) { return k.kids.empty() && k.value.size() < 40; }) && whole.kids.size() <= 6)
                for (const GfxNode& k : whole.kids) line += (line.empty() ? "" : ", ") + k.name + " " + k.value;
            if (line.empty())
                n.kids = std::move(whole.kids);
            else
                n.value = line;
        }
        for (const GfxValue& k : v.kids) each_resource(k, [&](const GfxValue& x) { image(key.starts_with("Targets") ? &into : &reads, x.u); });
        return n;
    }

    // OpenGL's state as the frame started, but what was set since; the bindings it had are shown as set.
    void started(GfxNode* root, std::map<std::string, std::pair<u32, u64>>* all, std::vector<GfxNode> parts[]) {
        GfxValue v;
        if (!read(f, f.started, &v)) return;
        const GfxValue* s = v.kid("state");
        if (!s) return;
        struct Was {
            std::string_view field, slot;
        };
        static constexpr Was kWas[] = {{"GL_CURRENT_PROGRAM", "Shaders Program"}, {"GL_PROGRAM_PIPELINE_BINDING", "Shaders Program pipeline"}, {"GL_DRAW_FRAMEBUFFER_BINDING", "Targets Framebuffer FRAMEBUFFER"}, {"GL_VERTEX_ARRAY_BINDING", "Inputs Vertex array"}};
        for (const Was& w : kWas) {
            const u64 id = s->num(w.field);
            if (!id || all->contains(std::string(w.slot)) || (w.slot.starts_with("Targets") && std::ranges::any_of(*all, [](const auto& k) { return k.first.starts_with("Targets Framebuffer"); }))) continue;
            GfxNode n;
            n.name = w.slot.substr(w.slot.find(' ') + 1);
            n.resource = id;
            n.value = f.name_of(id);
            if (w.slot == "Inputs Vertex array") vertices(&n, id, 0);
            if (w.slot == "Shaders Program") program(&n, id, *all);
            if (w.slot.starts_with("Targets")) framebuffer(&n, id, 0);
            parts[w.slot[0] == 'S' ? 1 : w.slot[0] == 'T' ? 0 : 2].push_back(std::move(n));
        }
        // (Textures left bound, a unit each.)
        for (const std::string_view t : {"2D", "3D", "2D_ARRAY", "CUBE_MAP", "CUBE_MAP_ARRAY", "2D_MULTISAMPLE", "1D", "BUFFER", "RECTANGLE"}) {
            const GfxValue* b = s->kid("GL_TEXTURE_BINDING_" + std::string(t));
            for (size_t i = 0; b && i < b->kids.size(); ++i) {
                const std::string slot = "Texture TEXTURE_" + std::string(t) + " in unit " + std::to_string(i);
                if (!b->kids[i].u || all->contains("Resources " + slot)) continue;
                GfxNode n;
                n.name = slot;
                n.resource = b->kids[i].u;
                n.value = titled(f, n.resource);
                image(&reads, n.resource);
                parts[3].push_back(std::move(n));
            }
        }
        GfxNode was = node_of(f, *s, 1);
        was.name = "As the frame started";
        was.value = "what was set before it";
        was.open = false;
        root->kids.push_back(std::move(was));
    }
};

std::string size_of_picture(u64 w, u64 h, u64 d) {
    std::string s = std::to_string(w);
    if (h) s += kTimes + std::to_string(h);
    if (d > 1) s += kTimes + std::to_string(d);
    return s;
}

}  // namespace

std::string GfxFrame::name_of(u64 id) const {
    const auto it = resources.find(id);
    if (it == resources.end()) return "Resource " + std::to_string(id);
    if (!it->second.name.empty()) return it->second.name;
    return (it->second.kind.empty() ? "Resource" : it->second.kind) + " " + std::to_string(id);
}

std::string GfxFrame::about(u64 id) const {
    const auto it = resources.find(id);
    if (it == resources.end()) return {};
    const GfxResource& r = it->second;
    GfxValue v;
    const bool made = read(*this, r.made, &v);
    if (r.kind == "Texture") {  // (OpenGL's: its size comes after it)
        GfxValue held;
        if (read(*this, r.held, &held))
            if (const GfxValue* t = held.kid("TextureState")) return size_of_picture(t->num("width"), t->num("height"), t->num("depth")) + " " + short_word(t->word("internalformat"));
        for (const u32 c : r.calls)
            if (GfxValue x; of->calls[c].name.find("Tex") != std::string_view::npos && read(*this, c, &x) && x.kid("internalformat") && x.kid("width") && !x.num("level")) return size_of_picture(x.num("width"), x.num("height"), x.num("depth")) + " " + short_word(x.word("internalformat"));
        return {};
    }
    if (r.kind == "Buffer" && of->api.starts_with("OpenGL")) {
        for (size_t i = r.calls.size(); i-- > 0;)
            if (GfxValue x; read(*this, r.calls[i], &x) && x.kid("bytesize")) return size_text(x.num("bytesize"));
        return {};
    }
    if (r.kind == "Program") {
        std::string out;
        for (const u32 c : r.calls)
            if (GfxValue x; of->calls[c].name == "glAttachShader" && read(*this, c, &x)) out += (out.empty() ? "" : ", ") + name_of(x.num("shader"));
        return out;
    }
    if (!made) return {};
    if (r.kind == "Shader") return short_word(v.word("type"));
    const GfxValue* c = v.kid("CreateInfo");
    if (r.kind == "Image" && c) {
        std::string s = size_of_picture(c->num("extent.width"), c->num("extent.height"), c->num("extent.depth")) + " " + short_word(c->word("format"));
        if (c->num("mipLevels") > 1) s += ", " + std::to_string(c->num("mipLevels")) + " mips";
        if (c->num("arrayLayers") > 1) s += ", " + std::to_string(c->num("arrayLayers")) + " layers";
        return s;
    }
    if (r.kind == "Image" && v.kid("SwapchainImage")) {  // (the window's: its swapchain says)
        GfxValue chain;
        const auto sc = resources.find(v.num("Swapchain"));
        if (sc == resources.end() || !read(*this, sc->second.made, &chain)) return {};
        return size_of_picture(chain.num("CreateInfo.imageExtent.width"), chain.num("CreateInfo.imageExtent.height"), 1) + " " + short_word(chain.word("CreateInfo.imageFormat")) + ", the window's";
    }
    if (r.kind == "Image view" && c) return "of " + name_of(c->num("image"));
    if (r.kind == "Buffer view" && c) return "of " + name_of(c->num("buffer"));
    if (r.kind == "Buffer" && c) return size_text(c->num("size"));
    if (r.kind == "Device memory") return size_text(v.num("AllocateInfo.allocationSize"));
    if (r.kind == "Shader module" && c) return size_text(c->num("codeSize"));
    if (r.kind == "Pipeline" && c) {
        std::string s;
        const GfxValue* st = c->kid("pStages");
        for (size_t i = 0; st && i < st->kids.size(); ++i) s += (i ? ", " : "") + name_of(st->kids[i].num("module"));
        if (c->at("stage.module")) s = name_of(c->num("stage.module"));
        return s;
    }
    // Direct3D's textures and buffers.
    if (const GfxValue* d = v.kid("Descriptor") ? v.kid("Descriptor") : v.kid("pDesc") ? v.kid("pDesc") : v.kid("desc")) {
        if (d->kid("Width") && d->kid("Format")) return size_of_picture(d->num("Width"), d->num("Height"), 1) + " " + short_word(d->word("Format"));
        if (d->kid("ByteWidth")) return size_text(d->num("ByteWidth"));
    }
    return {};
}

u64 gfx_image_of(const GfxFrame& f, u64 id) {
    const auto it = f.resources.find(id);
    if (it == f.resources.end() || !it->second.kind.contains("iew")) return id;
    GfxValue v;
    return read(f, it->second.made, &v) ? v.num("CreateInfo.image", v.num("pResource", id)) : id;
}

bool gfx_frame(std::shared_ptr<const GfxCapture> of, GfxFrame* out, std::string* why, std::stop_token stop) {
    out->of = of;
    Builder b;
    b.f = out;
    b.rules.api = of->api;
    size_t from = 0;  // the frame's first call
    for (size_t i = 0; i < of->calls.size(); ++i)
        if (of->calls[i].id == 4) from = i + 1;
    // The resources first (a name can come after its use), and what each command list holds as each submit is reached.
    std::vector<u32> now;
    std::vector<std::pair<u32, u64>> into(of->calls.size() - from);  // (a frame's call: whether it is a list's, and which)
    for (u32 i = 0; i < of->calls.size(); ++i) {
        if (i % 4096 == 0 && stop.stop_requested()) return *why = "stopped", false;
        GfxValue v;
        std::string bad;
        if (!of->read(i, &v, &bad) && !out->unread++) out->unread_why = std::string(bare(of->calls[i].name)) + ": " + bad;
        const Rule* r = b.rules.of(of->calls[i].name);
        b.note(i, v, r);
        if (i >= from) into[i - from] = {r && r->role == Role::kRecord, list_of(v)};
    }
    for (u32 i = static_cast<u32>(from); i < of->calls.size(); ++i) {
        if (i % 4096 == 0 && stop.stop_requested()) return *why = "stopped", false;
        if (of->calls[i].id < 1000) continue;
        const auto [starts, list] = into[i - from];
        if (list) {
            std::vector<u32>& l = b.lists[list];
            if (starts) l.clear();
            l.push_back(i);
        } else {
            b.one(i, 0);
        }
    }
    b.close(0);
    count_groups(out);
    std::ranges::stable_sort(out->listed, {}, [&](u64 id) -> const std::string& { return out->resources[id].kind; });
    return true;
}

GfxNode gfx_state(const GfxFrame& f, u32 event) {
    GfxNode root;
    if (event >= f.events.size()) return root;
    const GfxEvent& e = f.events[event];
    root.name = e.name;
    root.value = e.about;
    Stater s{f, {f.of->api, {}}, {}, {}};
    const u32 start = f.scope[e.at];

    GfxNode call = call_node(f, f.order[e.at]);
    call.heading = true;
    std::erase_if(call.kids, [](const GfxNode& k) { return is_on(k.name); });
    root.kids.push_back(std::move(call));

    // The last of each thing set before it. What a pass set ends with the pass.
    std::map<std::string, std::pair<u32, u64>> set;
    u64 unit = 0;
    {
        GfxValue v;
        if (read(f, f.started, &v)) unit = v.num("state.GL_ACTIVE_TEXTURE") - (v.num("state.GL_ACTIVE_TEXTURE") >= 0x84C0 ? 0x84C0 : 0);
    }
    for (u32 i = start; i <= e.at; ++i) {
        if (f.scope[i] != start) continue;  // (another list's, done in between)
        const u32 c = f.order[i];
        const Rule* r = s.rules.of(f.of->calls[c].name);
        if (!r) continue;
        if (r->role == Role::kPassEnd) std::erase_if(set, [](const auto& k) { return k.first.starts_with("Targets Render"); });
        if (r->role != Role::kBind && r->role != Role::kPassBegin && r->role != Role::kUnit) continue;
        GfxValue v;
        std::string why;
        f.of->read(c, &v, &why);
        if (r->role == Role::kUnit) {
            const u64 t = v.kids.empty() ? 0 : v.kids[0].u;
            unit = t >= 0x84C0 ? t - 0x84C0 : t;
            continue;
        }
        std::string key = filled(f, r->slot, v, unit);
        if (const size_t star = key.find('*'); star != std::string::npos) key.replace(star, 1, as_words(bare(f.of->calls[c].name)));
        set[key] = {c, unit};
    }
    // A draw has no use for what a dispatch reads, nor the other way.
    const bool draw = e.what == GfxWhat::kDraw, compute = e.what == GfxWhat::kDispatch;
    std::erase_if(set, [&](const auto& k) { return (draw && k.first.find(" COMPUTE") != std::string::npos) || (compute && (k.first.find(" GRAPHICS") != std::string::npos || k.first.starts_with("Targets") || k.first.starts_with("Inputs"))); });

    std::vector<GfxNode> parts[std::size(kParts)];
    for (const auto& [key, at] : set)
        for (size_t p = 0; p < std::size(kParts); ++p)
            if (key.starts_with(kParts[p])) {
                if (key.starts_with("Resources Uniform")) break;  // (among its program's)
                parts[p].push_back(s.slot(key, at.first, at.second, e.at, set));
            }
    GfxNode last;
    s.started(&last, &set, parts);

    const auto pictures = [&](GfxNode* under, const std::vector<u64>& of) {
        for (const u64 id : of) {
            GfxNode& p = under->add("");
            p.picture = id;
        }
    };
    for (size_t p = 0; p < std::size(kParts); ++p) {
        if (parts[p].empty()) continue;
        GfxNode& n = root.add(std::string(kParts[p]));
        n.heading = true;
        n.kids = std::move(parts[p]);
        if (p == 0) pictures(&n, s.into);
        if (p == 3) pictures(&n, s.reads);
    }
    for (GfxNode& n : last.kids) root.kids.push_back(std::move(n));

    // What came between this event and the one before it.
    GfxNode since;
    since.name = "Calls since the event before";
    since.open = false;
    const u32 before = event ? f.events[event - 1].at + 1 : 0;
    for (u32 i = std::max(before, start); i < e.at && since.kids.size() < 1000; ++i) {
        GfxNode n = call_node(f, f.order[i]);
        n.open = false;
        since.kids.push_back(std::move(n));
    }
    since.value = std::to_string(since.kids.size());
    if (!since.kids.empty()) root.kids.push_back(std::move(since));
    return root;
}

GfxNode gfx_resource(const GfxFrame& f, u64 id) {
    GfxNode root;
    const auto it = f.resources.find(id);
    if (it == f.resources.end()) return root;
    const GfxResource& r = it->second;
    root.name = f.name_of(id);
    root.value = r.kind + (r.name.empty() ? "" : " " + std::to_string(id));
    if (const std::string a = f.about(id); !a.empty()) root.value += ", " + a;
    if (const u64 i = gfx_image_of(f, id); f.resources.contains(i) && (f.resources.at(i).kind == "Image" || f.resources.at(i).kind == "Texture")) root.add("").picture = i;
    if (r.made != ~0u) {
        GfxNode n = call_node(f, r.made);
        n.name = "Made by " + n.name;
        n.heading = true;
        root.kids.push_back(std::move(n));
    }
    if (r.held != ~0u) {
        GfxNode n = call_node(f, r.held);
        n.name = "As the frame started";
        n.heading = true;
        std::erase_if(n.kids, [](const GfxNode& k) { return k.name == "id" || k.name == "type" || k.name == "Type"; });
        root.kids.push_back(std::move(n));
    }
    // Where the frame uses it: by the event each call is before, or is.
    GfxNode used, other;
    used.name = "Used in the frame";
    other.name = "Other calls with it";
    used.heading = other.heading = true;
    other.open = false;
    std::unordered_map<u32, u32> place;
    if (!r.calls.empty())
        for (u32 i = 0; i < f.order.size(); ++i) place.try_emplace(f.order[i], i);
    for (const u32 c : r.calls) {
        const auto p = place.find(c);
        GfxNode n;
        n.name = bare(f.of->calls[c].name);
        if (p == place.end()) {
            if (other.kids.size() < 200) {
                n = call_node(f, c);
                n.open = false;
                other.kids.push_back(std::move(n));
            }
            continue;
        }
        const auto e = std::ranges::lower_bound(f.events, p->second, {}, &GfxEvent::at);
        if (e == f.events.end() || used.kids.size() >= 1000) continue;
        n.event = static_cast<u32>(e - f.events.begin());
        n.value = e->at == p->second ? e->about : "before " + (e->number ? std::to_string(e->number) + "  " : std::string()) + e->name;
        used.kids.push_back(std::move(n));
    }
    used.value = std::to_string(used.kids.size());
    other.value = std::to_string(other.kids.size());
    if (!used.kids.empty()) root.kids.push_back(std::move(used));
    if (!other.kids.empty()) root.kids.push_back(std::move(other));
    return root;
}

namespace {

// The source a SPIR-V module carries, where it was compiled with it (glslang -g, dxc -Zi): OpSource's text.
std::string spirv_source(std::string_view b) {
    const auto word = [&](size_t i) {
        u32 v = 0;
        std::memcpy(&v, b.data() + i * 4, 4);
        return v;
    };
    const size_t words = b.size() / 4;
    std::string out;
    if (words < 5 || word(0) != 0x07230203) return out;
    const auto text = [&](size_t from, size_t to) {
        std::string_view s = b.substr(from * 4, (to - from) * 4);
        out += s.substr(0, std::min(s.find('\0'), s.size()));
    };
    for (size_t i = 5; i < words;) {
        const size_t n = word(i) >> 16, op = word(i) & 0xffff;
        if (!n || n > words - i || op == 54) break;  // (OpFunction: the sources come before)
        if (op == 3 && n > 4) text(i + 4, i + n);
        if (op == 2 && !out.empty()) text(i + 1, i + n);
        i += n;
    }
    return out;
}

}  // namespace

bool gfx_shader(const GfxFrame& f, u64 id, std::string* text, std::string* bytes) {
    const auto it = f.resources.find(id);
    if (it == f.resources.end()) return false;
    const auto look = [&](u32 call) {
        GfxValue v;
        if (!read(f, call, &v)) return false;
        if (const GfxValue* s = v.kid("sources"); s && f.of->calls[call].name.starts_with("glShaderSource")) {
            text->clear();
            for (const GfxValue& k : s->kids) *text += k.text;
            return !text->empty();
        }
        for (const std::string_view p : {"CreateInfo.pCode", "pShaderBytecode"})
            if (const GfxValue* b = v.at(p); b && !b->bytes.empty()) return *bytes = b->bytes, *text = spirv_source(*bytes), true;
        return false;
    };
    if (look(it->second.made)) return true;
    return std::ranges::any_of(it->second.calls, look);
}

}  // namespace blit
