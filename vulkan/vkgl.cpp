// wiikit runtime — the renderer drawn with Vulkan.
//
// video.cpp is written against OpenGL 4.5's functions, called through pointers (gl.h). gles.cpp
// puts OpenGL ES under them; this file puts Vulkan under them: every pointer the renderer calls
// is a function here that records Vulkan commands. The renderer itself (the GX record, the
// shader generator, the shader list, frames in between) is the same code on both, so a fix to
// one is a fix to the other, and the choice between them is a setting ("renderer").
//
// How the OpenGL ideas map:
//   programs       the generated GLSL is rewritten for Vulkan (sets, locations, push
//                  constants) and compiled to SPIR-V with glslang on worker threads: a link
//                  started is a compile running, as with GL_KHR_parallel_shader_compile
//   GL state       blend, depth, cull, colour mask, primitive and program make a pipeline,
//                  made the first time a draw needs it and kept (a VkPipelineCache on disk)
//   uniforms       each draw's blocks go to fresh room in a ring, bound by dynamic offset
//   framebuffers   render passes, begun when a draw or a clear needs one and ended by
//                  anything that must happen outside one (copies, uploads to a used texture)
//   textures       uploads go in a command buffer that runs before the frame's drawing; a
//                  texture the frame has drawn with already gets new storage instead
//   sync objects   a fence is the number of the batch of commands it was made in
//   the window     a swapchain; SDL_GL_SwapWindow becomes vkgl_swap
//
// Not the same as OpenGL:
//   logic ops      where the device has none (most phones), the nearest blend, as on ES
//   dual-source    where the device has no dual-source blending, the alpha written to the EFB
//   blending       is the one blended with (differs only with the destination alpha constant)
#include "gl.h"
#include "menu.h"
#include "rt.h"
#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>
#ifndef VK_NO_PROTOTYPES
#define VK_NO_PROTOTYPES
#endif
#include <vulkan/vulkan.h>
#ifdef __ANDROID__
#include <vulkan/vulkan_android.h>
#endif
#ifdef WIIKIT_ADRENOTOOLS
#include <adrenotools/driver.h>
#include <dlfcn.h>
#endif
#include <glslang/Public/ResourceLimits.h>
#include <glslang/Public/ShaderLang.h>
#include <SPIRV/GlslangToSpv.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

bool g_vulkan = false;

// The setting, in the menu on a PC (the Android app has it in its own settings screen)
static MenuAdd m_renderer({"renderer", "Graphics", "Vulkan draws with less work for the processor. OpenGL is the older way, kept to compare.",
                           {{"vulkan", "Vulkan"}, {"gl", "OpenGL"}}, "vulkan"});

namespace {

// ---- Vulkan's functions, loaded through SDL ----------------------------------------------------
#define VK_INSTANCE_FUNCS(X)                                                                        \
    X(vkDestroyInstance) X(vkEnumeratePhysicalDevices) X(vkGetPhysicalDeviceProperties)             \
    X(vkGetPhysicalDeviceFeatures) X(vkGetPhysicalDeviceQueueFamilyProperties)                      \
    X(vkGetPhysicalDeviceMemoryProperties) X(vkGetPhysicalDeviceFormatProperties)                   \
    X(vkCreateDevice) X(vkGetDeviceProcAddr) X(vkEnumerateDeviceExtensionProperties)                \
    X(vkGetPhysicalDeviceSurfaceSupportKHR) X(vkGetPhysicalDeviceSurfaceCapabilitiesKHR)            \
    X(vkGetPhysicalDeviceSurfaceFormatsKHR) X(vkGetPhysicalDeviceSurfacePresentModesKHR)            \
    X(vkDestroySurfaceKHR)
#define VK_DEVICE_FUNCS(X)                                                                          \
    X(vkDestroyDevice) X(vkGetDeviceQueue) X(vkDeviceWaitIdle) X(vkQueueSubmit) X(vkQueueWaitIdle)  \
    X(vkCreateCommandPool) X(vkAllocateCommandBuffers) X(vkResetCommandPool)                        \
    X(vkBeginCommandBuffer) X(vkEndCommandBuffer) X(vkCreateFence) X(vkWaitForFences)               \
    X(vkResetFences) X(vkCreateSemaphore) X(vkDestroySemaphore)                                     \
    X(vkAllocateMemory) X(vkFreeMemory) X(vkMapMemory)                                              \
    X(vkCreateBuffer) X(vkDestroyBuffer) X(vkGetBufferMemoryRequirements) X(vkBindBufferMemory)     \
    X(vkCreateImage) X(vkDestroyImage) X(vkGetImageMemoryRequirements) X(vkBindImageMemory)         \
    X(vkCreateImageView) X(vkDestroyImageView) X(vkCreateSampler)                                   \
    X(vkCreateRenderPass) X(vkCreateFramebuffer) X(vkDestroyFramebuffer)                            \
    X(vkCreateShaderModule) X(vkDestroyShaderModule) X(vkCreatePipelineCache)                       \
    X(vkGetPipelineCacheData) X(vkCreateGraphicsPipelines) X(vkCreatePipelineLayout)                \
    X(vkCreateDescriptorSetLayout) X(vkCreateDescriptorPool) X(vkResetDescriptorPool)               \
    X(vkAllocateDescriptorSets) X(vkUpdateDescriptorSets)                                           \
    X(vkCmdBeginRenderPass) X(vkCmdEndRenderPass) X(vkCmdBindPipeline) X(vkCmdBindDescriptorSets)   \
    X(vkCmdBindVertexBuffers) X(vkCmdBindIndexBuffer) X(vkCmdDraw) X(vkCmdDrawIndexed)              \
    X(vkCmdSetViewport) X(vkCmdSetScissor) X(vkCmdPushConstants) X(vkCmdPipelineBarrier)            \
    X(vkCmdCopyBuffer) X(vkCmdCopyBufferToImage) X(vkCmdCopyImageToBuffer) X(vkCmdBlitImage) X(vkCmdClearAttachments)  \
    X(vkCreateSwapchainKHR) X(vkDestroySwapchainKHR) X(vkGetSwapchainImagesKHR)                     \
    X(vkAcquireNextImageKHR) X(vkQueuePresentKHR)                                                   \
    X(vkCreateQueryPool) X(vkCmdResetQueryPool) X(vkCmdWriteTimestamp) X(vkGetQueryPoolResults)

#define VK_DECLARE(n) PFN_##n n = nullptr;
VK_INSTANCE_FUNCS(VK_DECLARE)
VK_DEVICE_FUNCS(VK_DECLARE)
#undef VK_DECLARE
PFN_vkGetInstanceProcAddr vkGetInstanceProcAddr_ = nullptr;
PFN_vkCreateInstance vkCreateInstance_ = nullptr;

SDL_Window* win = nullptr;
VkInstance inst = VK_NULL_HANDLE;
VkSurfaceKHR surface = VK_NULL_HANDLE;
VkPhysicalDevice phys = VK_NULL_HANDLE;
VkDevice dev = VK_NULL_HANDLE;
VkQueue queue = VK_NULL_HANDLE;
uint32_t qfamily = 0;
VkPhysicalDeviceProperties props{};
VkPhysicalDeviceFeatures feats{};                    // the ones turned on
VkPhysicalDeviceMemoryProperties memprops{};
std::string renderer_name, version_name;
std::string cache_dir;

void check(VkResult r, const char* what) {
    if (r != VK_SUCCESS) rt_die("vulkan: %s failed (%d)", what, (int)r);
}

// ---- memory: large blocks, handed out in pieces -----------------------------------------------
// Some drivers allow only a few thousand allocations, and the game has thousands of textures.
struct Block { VkDeviceMemory mem; VkDeviceSize size; uint8_t* map; std::vector<std::pair<VkDeviceSize, VkDeviceSize>> free; };
struct Alloc { VkDeviceMemory mem = VK_NULL_HANDLE; VkDeviceSize off = 0, size = 0; uint8_t* map = nullptr; int block = -1; uint32_t type = 0; };
std::unordered_map<uint32_t, std::vector<Block>> blocks;      // by memory type
constexpr VkDeviceSize BLOCK = 64ull << 20;

uint32_t mem_type(uint32_t bits, VkMemoryPropertyFlags want) {
    for (uint32_t i = 0; i < memprops.memoryTypeCount; ++i)
        if ((bits >> i & 1) && (memprops.memoryTypes[i].propertyFlags & want) == want) return i;
    return UINT32_MAX;
}

Alloc mem_alloc(const VkMemoryRequirements& req, VkMemoryPropertyFlags want, VkMemoryPropertyFlags fallback = 0) {
    uint32_t t = mem_type(req.memoryTypeBits, want);
    if (t == UINT32_MAX && fallback) t = mem_type(req.memoryTypeBits, fallback);
    if (t == UINT32_MAX) rt_die("vulkan: no memory of the kind needed");
    bool host = memprops.memoryTypes[t].propertyFlags & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT;
    VkDeviceSize align = std::max<VkDeviceSize>(req.alignment, props.limits.bufferImageGranularity);
    auto& list = blocks[t];
    if (req.size <= BLOCK / 4) {
        for (size_t b = 0; b < list.size(); ++b) {
            auto& fr = list[b].free;
            for (size_t i = 0; i < fr.size(); ++i) {
                VkDeviceSize at = (fr[i].first + align - 1) / align * align, end = fr[i].first + fr[i].second;
                if (at + req.size > end) continue;
                Alloc a{list[b].mem, at, req.size, list[b].map ? list[b].map + at : nullptr, (int)b, t};
                VkDeviceSize before = at - fr[i].first, after = end - (at + req.size);
                VkDeviceSize start = fr[i].first;
                fr.erase(fr.begin() + (long)i);
                if (after) fr.insert(fr.begin() + (long)i, {at + req.size, after});
                if (before) fr.insert(fr.begin() + (long)i, {start, before});
                return a;
            }
        }
    }
    VkDeviceSize size = req.size <= BLOCK / 4 ? BLOCK : req.size;
    VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, nullptr, size, t};
    Block b{};
    b.size = size;
    check(vkAllocateMemory(dev, &ai, nullptr, &b.mem), "vkAllocateMemory");
    if (host) { void* p; check(vkMapMemory(dev, b.mem, 0, VK_WHOLE_SIZE, 0, &p), "vkMapMemory"); b.map = (uint8_t*)p; }
    if (size > req.size) b.free.push_back({req.size, size - req.size});
    list.push_back(b);
    return Alloc{b.mem, 0, req.size, b.map, (int)list.size() - 1, t};
}

void mem_free(const Alloc& a) {
    if (a.block < 0) return;
    auto& fr = blocks[a.type][(size_t)a.block].free;
    auto it = std::lower_bound(fr.begin(), fr.end(), std::make_pair(a.off, (VkDeviceSize)0));
    it = fr.insert(it, {a.off, a.size});
    if (it + 1 != fr.end() && it->first + it->second == (it + 1)->first) { it->second += (it + 1)->second; fr.erase(it + 1); }
    if (it != fr.begin() && (it - 1)->first + (it - 1)->second == it->first) { (it - 1)->second += it->second; fr.erase(it); }
}

// ---- batches: the commands between two submissions ----------------------------------------------
// Three in turn. A batch's number is what an OpenGL fence made during it waits for.
constexpr int NB = 3;
struct Batch {
    VkCommandPool pool = VK_NULL_HANDLE;
    VkCommandBuffer up = VK_NULL_HANDLE, cmd = VK_NULL_HANDLE;   // uploads, then the drawing
    VkFence fence = VK_NULL_HANDLE;
    VkSemaphore acquired = VK_NULL_HANDLE;
    std::vector<VkDescriptorPool> dpools;
    size_t dpool_at = 0;
    std::vector<std::function<void()>> trash;                    // freed once the GPU is done with the batch
    uint64_t serial = 0;
    bool submitted = false, uploads = false;
    VkQueryPool stamps = VK_NULL_HANDLE;                         // WIIKIT_PERF: the GPU's time, by kind of work
    uint32_t nstamps = 0;
    uint8_t stamp_kind[256];
} batches[NB];
uint64_t serial = 1;                                             // the batch being recorded
uint64_t done_serial = 0;                                        // every batch up to this one is finished
Batch& cur() { return batches[serial % NB]; }

void submit(bool present = false);
void wait_serial(uint64_t s);
// WIIKIT_PERF: where the renderer's time goes, once a second (counts, and ns spent waiting)
struct VkPerf { uint64_t passes = 0, submits = 0, ring_full = 0, reads = 0, fence_waits = 0, fence_ns = 0, sync_waits = 0, sync_ns = 0,
                         acquire_ns = 0, present_ns = 0, barriers = 0, frames = 0, draws = 0, ubo_bytes = 0, pipe_binds = 0, set_binds = 0;
               // the GPU's time (timestamps): 0 the batch's start, 1 passes with depth (the EFB), 2 the window or
               // screen, 3 other passes (EFB copies to textures), 4 blits, 5 read-backs, 6 the rest
               double gpu_ns[7] = {}; } vperf;
bool gpu_stamps = false;
enum { ST_START, ST_EFB, ST_SCREEN, ST_PASS, ST_BLIT, ST_READ, ST_REST };
const char* const stamp_names[7] = {"", "EFB passes", "window and screen", "copies to textures", "blits", "read-backs", "the rest"};
inline uint64_t now_ns() { return (uint64_t)std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

// A buffer mapped once, in three parts: one for each batch. A batch that fills its part is submitted.
struct Ring {
    VkBuffer buf = VK_NULL_HANDLE;
    uint8_t* p = nullptr;
    size_t part = 0, off = 0;
    uint64_t at_serial = 0;
    void init(size_t each, VkBufferUsageFlags usage);
    size_t take(size_t n, size_t align) {
        if (at_serial != serial) { at_serial = serial; off = 0; }
        off = (off + align - 1) / align * align;
        if (off + n > part) {
            if (n > part) rt_die("vulkan: %zu bytes do not fit a ring of %zu", n, part);
            ++vperf.ring_full;
            submit();
            at_serial = serial;
            off = 0;
        }
        size_t at = (serial % NB) * part + off;
        off += n;
        return at;
    }
};

// host: 0 the GPU's own memory, 1 written by the processor, 2 read back by it
VkBuffer make_buffer(VkDeviceSize size, VkBufferUsageFlags usage, int host, Alloc& a) {
    VkBufferCreateInfo bi{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    bi.size = size;
    bi.usage = usage;
    VkBuffer b;
    check(vkCreateBuffer(dev, &bi, nullptr, &b), "vkCreateBuffer");
    VkMemoryRequirements req;
    vkGetBufferMemoryRequirements(dev, b, &req);
    const VkMemoryPropertyFlags hv = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    a = host == 2 ? mem_alloc(req, hv | VK_MEMORY_PROPERTY_HOST_CACHED_BIT, hv)
      : host == 1 ? mem_alloc(req, hv)
                  : mem_alloc(req, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, hv);
    check(vkBindBufferMemory(dev, b, a.mem, a.off), "vkBindBufferMemory");
    return b;
}

void Ring::init(size_t each, VkBufferUsageFlags usage) {
    part = each;
    Alloc a;
    // written by the processor, read once by the GPU: write-combined memory is best, not cached
    VkBufferCreateInfo bi{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    bi.size = each * NB;
    bi.usage = usage;
    check(vkCreateBuffer(dev, &bi, nullptr, &buf), "vkCreateBuffer");
    VkMemoryRequirements req;
    vkGetBufferMemoryRequirements(dev, buf, &req);
    a = mem_alloc(req, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    check(vkBindBufferMemory(dev, buf, a.mem, a.off), "vkBindBufferMemory");
    p = a.map;
}
Ring uniforms, staging;

// ---- images -----------------------------------------------------------------------------------------
struct Image {
    VkImage img = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;
    Alloc mem;
    VkFormat fmt = VK_FORMAT_UNDEFINED;
    int w = 0, h = 0, levels = 1;
    bool depth = false, owned = true;
    VkImageLayout layout = VK_IMAGE_LAYOUT_UNDEFINED;
    uint64_t used = 0;                               // the last batch whose drawing used it
    uint64_t uploaded = 0;                           // the last batch that uploaded to it
};
struct Texture {
    std::unique_ptr<Image> im;
    GLint min_filter = GL_NEAREST_MIPMAP_LINEAR, mag_filter = GL_LINEAR;
};
std::unordered_map<GLuint, Texture> textures;
GLuint next_name = 1;
std::unique_ptr<Image> dummy;                         // what an unbound texture unit reads: black
std::vector<Image*> uploaded_now;                     // the uploads of the batch being recorded

void forget_views(VkImageView v);

Image* make_image(int w, int h, int levels, VkFormat fmt) {
    auto* im = new Image;
    im->w = w; im->h = h; im->levels = levels; im->fmt = fmt;
    im->depth = fmt == VK_FORMAT_D32_SFLOAT;
    VkImageCreateInfo ci{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    ci.imageType = VK_IMAGE_TYPE_2D;
    ci.format = fmt;
    ci.extent = {(uint32_t)w, (uint32_t)h, 1};
    ci.mipLevels = (uint32_t)levels;
    ci.arrayLayers = 1;
    ci.samples = VK_SAMPLE_COUNT_1_BIT;
    ci.tiling = VK_IMAGE_TILING_OPTIMAL;
    ci.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT |
               (im->depth ? VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT : VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT);
    ci.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    check(vkCreateImage(dev, &ci, nullptr, &im->img), "vkCreateImage");
    VkMemoryRequirements req;
    vkGetImageMemoryRequirements(dev, im->img, &req);
    im->mem = mem_alloc(req, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    check(vkBindImageMemory(dev, im->img, im->mem.mem, im->mem.off), "vkBindImageMemory");
    VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    vi.image = im->img;
    vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
    vi.format = fmt;
    vi.subresourceRange = {(VkImageAspectFlags)(im->depth ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT), 0, (uint32_t)levels, 0, 1};
    check(vkCreateImageView(dev, &vi, nullptr, &im->view), "vkCreateImageView");
    return im;
}

// destroyed when the batch being recorded is done with
void retire(Image* im) {
    if (!im) return;
    forget_views(im->view);
    uploaded_now.erase(std::remove(uploaded_now.begin(), uploaded_now.end(), im), uploaded_now.end());
    cur().trash.push_back([im] {
        if (im->owned) {
            vkDestroyImageView(dev, im->view, nullptr);
            vkDestroyImage(dev, im->img, nullptr);
            mem_free(im->mem);
        }
        delete im;
    });
}

VkImageAspectFlags aspect(const Image* im) { return im->depth ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT; }

// Every barrier is a full one: simple, and the renderer changes an image's use only a few dozen
// times a frame (EFB copies).
// WIIKIT_VK_LEAN=1 (testing): an attachment drawn to again in the same layout gets no barrier of its own,
// the render pass's dependencies order it (each one here waits for all the work before it)
const bool lean_barriers = std::getenv("WIIKIT_VK_LEAN") != nullptr;
void barrier(VkCommandBuffer cb, Image* im, VkImageLayout to) {
    if (im->layout == to && to != VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL &&
        (lean_barriers || (to != VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL && to != VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL)))
        return;
    ++vperf.barriers;
    VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    b.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT;
    b.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
    b.oldLayout = im->layout;
    b.newLayout = to;
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = im->img;
    b.subresourceRange = {aspect(im), 0, (uint32_t)im->levels, 0, 1};
    vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0, nullptr, 1, &b);
    im->layout = to;
}

// ---- samplers -----------------------------------------------------------------------------------------
struct SamplerState { GLint wrap_s = GL_REPEAT, wrap_t = GL_REPEAT, min = GL_NEAREST_MIPMAP_LINEAR, mag = GL_LINEAR;
                      float aniso = 1, bias = 0, min_lod = -1000, max_lod = 1000; };
std::unordered_map<GLuint, SamplerState> samplers;
std::unordered_map<std::string, VkSampler> vk_samplers;

VkSampler get_sampler(const SamplerState& s) {
    static SamplerState last[4];                      // the last few asked for: most draws ask for the same
    static VkSampler last_v[4] = {};
    for (int i = 0; i < 4; ++i)
        if (last_v[i] && !std::memcmp(&last[i], &s, sizeof s)) return last_v[i];
    static int next = 0;
    std::string key((const char*)&s, sizeof s);
    auto remember = [&](VkSampler v) { last[next] = s; last_v[next] = v; next = (next + 1) & 3; return v; };
    auto it = vk_samplers.find(key);
    if (it != vk_samplers.end()) return remember(it->second);
    auto addr = [](GLint w) {
        return w == GL_CLAMP_TO_EDGE ? VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE
             : w == GL_MIRRORED_REPEAT ? VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT : VK_SAMPLER_ADDRESS_MODE_REPEAT;
    };
    VkSamplerCreateInfo ci{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    ci.magFilter = s.mag == GL_NEAREST ? VK_FILTER_NEAREST : VK_FILTER_LINEAR;
    bool mip = s.min != GL_NEAREST && s.min != GL_LINEAR;
    ci.minFilter = (s.min == GL_NEAREST || s.min == GL_NEAREST_MIPMAP_NEAREST || s.min == GL_NEAREST_MIPMAP_LINEAR)
                       ? VK_FILTER_NEAREST : VK_FILTER_LINEAR;
    ci.mipmapMode = (s.min == GL_NEAREST_MIPMAP_LINEAR || s.min == GL_LINEAR_MIPMAP_LINEAR) ? VK_SAMPLER_MIPMAP_MODE_LINEAR
                                                                                          : VK_SAMPLER_MIPMAP_MODE_NEAREST;
    ci.addressModeU = addr(s.wrap_s);
    ci.addressModeV = addr(s.wrap_t);
    ci.addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    ci.mipLodBias = std::clamp(s.bias, -props.limits.maxSamplerLodBias, props.limits.maxSamplerLodBias);
    ci.anisotropyEnable = feats.samplerAnisotropy && s.aniso > 1 && mip;
    ci.maxAnisotropy = std::min(s.aniso, props.limits.maxSamplerAnisotropy);
    ci.minLod = mip ? std::max(0.0f, s.min_lod) : 0.0f;
    ci.maxLod = mip ? std::max(ci.minLod, s.max_lod) : 0.25f;     // no mipmaps: the first level only
    ci.borderColor = VK_BORDER_COLOR_FLOAT_TRANSPARENT_BLACK;
    VkSampler v;
    check(vkCreateSampler(dev, &ci, nullptr, &v), "vkCreateSampler");
    vk_samplers.emplace(key, v);
    return remember(v);
}

// ---- buffers -------------------------------------------------------------------------------------------
// The vertex ring (mapped persistently) and the quads' indices are Vulkan buffers. The uniform
// blocks are kept here and copied to the uniform ring by the draws that need them.
struct Buffer {
    size_t size = 0;
    VkBuffer buf = VK_NULL_HANDLE;
    Alloc mem;
    std::vector<uint8_t> data;                       // a uniform block
    uint64_t version = 1;
};
std::unordered_map<GLuint, Buffer> buffers;
GLuint ubo_bound[3] = {};

// The XF memory has a hole, words 0x680-0xFFF, that the shaders never read: left out (as on ES).
constexpr size_t XF_LOW = 0x680 * 4, XF_HIGH = 0x1000 * 4, XF_SIZE = 0x1058 * 4, XF_PACKED = XF_LOW + (XF_SIZE - XF_HIGH);
constexpr size_t UBO_RANGE[3] = {XF_PACKED, 1024, 1024};   // binding 1's is set from its buffer

// ---- vertex arrays -----------------------------------------------------------------------------------------
struct Attr { GLuint loc; GLint n; GLenum type; bool norm, integer; GLuint off; };
struct VertexArray { std::vector<Attr> attrs; GLuint buf = 0, elements = 0; GLsizei stride = 0; };
std::unordered_map<GLuint, VertexArray> vaos;
GLuint vao_bound = 0;

// ---- programs ---------------------------------------------------------------------------------------------
// A shader is compiled to SPIR-V on a worker thread as soon as glCompileShader is called; a draw
// that needs it before it is done compiles it on the renderer's thread itself, if no worker has begun.
struct Shader {
    GLenum type;
    std::string src;
    std::vector<uint32_t> spv;
    std::string log;
    std::vector<std::string> uniforms;               // plain uniforms: push constants, in order
    std::atomic<int> state{0};                       // 0 queued, 1 compiling, 2 done
    bool ok = false;
};
std::mutex job_mx;
std::condition_variable job_cv, job_done;
std::deque<std::shared_ptr<Shader>> jobs;

struct Program {
    std::shared_ptr<Shader> vs, fs;
    std::vector<uint32_t> vs_spv, fs_spv;
    std::vector<std::string> uniforms;
    VkShaderModule vsm = VK_NULL_HANDLE, fsm = VK_NULL_HANDLE;
    bool linked = false, ok = false, dual = false;
    int32_t pc[8][4] = {};
    uint32_t id = 0;                                  // for pipeline keys, never reused
    std::string log;
};
std::unordered_map<GLuint, std::shared_ptr<Shader>> shaders;
std::unordered_map<GLuint, Program> programs;
uint32_t next_program_id = 1;
GLuint prog_bound = 0;
bool dual_source = false;
bool clip_by_hand = false;                           // depth clamp, with the near and far planes in the shader
// The uniform blocks, new for nearly every draw (XF 7 KB, PS and BP 1 KB each), as read-only storage
// buffers: Adreno loads all of a uniform block into its constants for each draw, which cost the Thor
// ~0.09 ms a draw with XF as one (40% of the GPU's time went with it as a storage buffer).
// WIIKIT_VK_BLOCKS=xf (the default): XF only; all: all three; uniform: none.
const unsigned ssbo_mask = [] {
    const char* e = std::getenv("WIIKIT_VK_BLOCKS");
    if (e && !std::strcmp(e, "all")) return 7u;
    if (e && !std::strcmp(e, "uniform")) return 0u;
    return 1u;
}();
inline bool ssbo(unsigned i) { return ssbo_mask >> i & 1; }

void replace_all(std::string& s, const std::string& from, const std::string& to) {
    for (size_t i = 0; (i = s.find(from, i)) != std::string::npos; i += to.size()) s.replace(i, from.size(), to);
}

// The renderer's GLSL (desktop 4.5) for Vulkan.
std::string vk_source(GLenum type, const std::string& src, std::vector<std::string>& uniforms) {
    std::string out = "#version 450\n";
    if (!dual_source && type == GL_FRAGMENT_SHADER) out += "vec4 o_blend;\n";
    std::string pc;
    int in_loc = 0, out_loc = 0;
    size_t at = src.find('\n') + 1;                   // past "#version 450 core"
    while (at < src.size()) {
        size_t end = src.find('\n', at);
        if (end == std::string::npos) end = src.size();
        std::string line = src.substr(at, end - at);
        at = end + 1;
        char t[64], n[64];
        if (line.rfind("uniform ", 0) == 0 && std::sscanf(line.c_str(), "uniform %63s %63[^;];", t, n) == 2) {
            uniforms.push_back(n);
            pc += std::string("    ") + t + " " + n + ";\n";
            continue;
        }
        // in and out without a location: in order, an array taking one for each element
        auto slots = [](const std::string& l) {
            size_t b = l.find('[');
            return b == std::string::npos ? 1 : std::max(1, std::atoi(l.c_str() + b + 1));
        };
        if (line.rfind("in ", 0) == 0 && type == GL_FRAGMENT_SHADER) {
            line = "layout(location = " + std::to_string(in_loc) + ") " + line;
            in_loc += slots(line);
        } else if (line.rfind("out ", 0) == 0) {
            line = "layout(location = " + std::to_string(out_loc) + ") " + line;
            out_loc += slots(line);
        }
        if (line.find("uniform sampler2D") != std::string::npos) replace_all(line, "layout(binding", "layout(set = 1, binding");
        if (line.find("index = 1) out vec4 o_blend") != std::string::npos && !dual_source) continue;
        if (!dual_source) replace_all(line, "layout(location = 0, index = 0)", "layout(location = 0)");
        replace_all(line, "layout(std140, binding", "layout(std140, set = 0, binding");
        for (unsigned i = 0; i < 3; ++i) {
            std::string from = "layout(std140, set = 0, binding = " + std::to_string(i) + ") uniform ";
            if (ssbo(i)) replace_all(line, from, "layout(std140, set = 0, binding = " + std::to_string(i) + ") readonly buffer ");
        }
        out += line + "\n";
    }
    if (!pc.empty()) {
        size_t v = out.find('\n') + 1;
        out.insert(v, "layout(push_constant) uniform PushConstants {\n" + pc + "};\n");
    }
    replace_all(out, "gl_VertexID", "gl_VertexIndex");
    if (type == GL_VERTEX_SHADER) replace_all(out, "gl_Position = clip;", "gl_Position = clip; gl_PointSize = 1.0;");
    // 2D draws put their depth exactly on the near plane (clip z 0). Adreno's rounding lands some just
    // outside, and Vulkan clips them away: the UI, logos and movies vanish. Depth is clamped instead, and
    // the planes are kept here with a little room (1e-5 of w), so what is really past them still goes.
    if (type == GL_VERTEX_SHADER && clip_by_hand)
        replace_all(out, "gl_Position = clip;", "gl_Position = clip; gl_ClipDistance[0] = clip.z + 1e-5 * abs(clip.w); "
                                                "gl_ClipDistance[1] = clip.w - clip.z + 1e-5 * abs(clip.w);");
    auto swap = [&](const char* from, const char* to) {
        size_t i = out.find(from);
        if (i != std::string::npos) out.replace(i, std::strlen(from), to);
    };
    swap("uvec4 xf4[0x416];", "uvec4 xf4[0x1B6];");
    swap("uint XU(uint a) { return", "uint XW(uint a) { return a < 0x1000u ? a : a - 0x980u; }\nuint XU(uint a) { a = XW(a); return");
    swap("vec4 R(uint a) { return vec4(X(a), X(a + 1u), X(a + 2u), X(a + 3u)); }",
         "vec4 R(uint a) { return uintBitsToFloat(xf4[XW(a) >> 2]); }");
    return out;
}

void compile(Shader& s) {
    EShLanguage stage = s.type == GL_VERTEX_SHADER ? EShLangVertex : EShLangFragment;
    std::string src = vk_source(s.type, s.src, s.uniforms);
    glslang::TShader sh(stage);
    const char* c = src.c_str();
    sh.setStrings(&c, 1);
    sh.setEnvInput(glslang::EShSourceGlsl, stage, glslang::EShClientVulkan, 100);
    sh.setEnvClient(glslang::EShClientVulkan, glslang::EShTargetVulkan_1_0);
    sh.setEnvTarget(glslang::EShTargetSpv, glslang::EShTargetSpv_1_0);
    const EShMessages msg = (EShMessages)(EShMsgSpvRules | EShMsgVulkanRules);
    if (!sh.parse(GetDefaultResources(), 450, false, msg)) {
        s.log = std::string(sh.getInfoLog()) + "\n" + src;
        return;
    }
    glslang::TProgram p;
    p.addShader(&sh);
    if (!p.link(msg)) { s.log = p.getInfoLog(); return; }
    glslang::SpvOptions o;
    o.disableOptimizer = true;
    o.generateDebugInfo = false;
    glslang::GlslangToSpv(*p.getIntermediate(stage), s.spv, &o);
    s.ok = !s.spv.empty();
}

// runs a queued shader's compile here (true), or waits for the worker that has it
void finish(const std::shared_ptr<Shader>& s) {
    if (s->state.load() == 2) return;
    {
        std::unique_lock<std::mutex> lk(job_mx);
        auto it = std::find(jobs.begin(), jobs.end(), s);
        if (it != jobs.end()) {
            jobs.erase(it);
            s->state = 1;
        } else {
            job_done.wait(lk, [&] { return s->state.load() == 2; });
            return;
        }
    }
    compile(*s);
    s->state = 2;
    std::lock_guard<std::mutex> lk(job_mx);
    job_done.notify_all();
}

void worker() {
    for (;;) {
        std::shared_ptr<Shader> s;
        {
            std::unique_lock<std::mutex> lk(job_mx);
            job_cv.wait(lk, [] { return !jobs.empty(); });
            s = std::move(jobs.front());
            jobs.pop_front();
            s->state = 1;
        }
        compile(*s);
        s->state = 2;
        std::lock_guard<std::mutex> lk(job_mx);
        job_done.notify_all();
    }
}

VkShaderModule module(const std::vector<uint32_t>& spv) {
    VkShaderModuleCreateInfo ci{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    ci.codeSize = spv.size() * 4;
    ci.pCode = spv.data();
    VkShaderModule m;
    check(vkCreateShaderModule(dev, &ci, nullptr, &m), "vkCreateShaderModule");
    return m;
}

// both stages compiled: the modules
void link_done(Program& p) {
    if (p.linked) return;
    p.linked = true;
    if (p.vs) finish(p.vs);
    if (p.fs) finish(p.fs);
    if (!p.vs || !p.fs || !p.vs->ok || !p.fs->ok) {
        p.log = (p.vs ? p.vs->log : "no vertex shader") + (p.fs ? p.fs->log : "no fragment shader");
        return;
    }
    p.vs_spv = p.vs->spv;
    p.fs_spv = p.fs->spv;
    p.uniforms = p.vs->uniforms;
    for (auto& u : p.fs->uniforms)
        if (std::find(p.uniforms.begin(), p.uniforms.end(), u) == p.uniforms.end()) p.uniforms.push_back(u);
    p.vsm = module(p.vs_spv);
    p.fsm = module(p.fs_spv);
    p.ok = true;
    p.vs.reset();
    p.fs.reset();
}

// ---- GL state that becomes a pipeline -----------------------------------------------------------------------
struct State {
    bool blend = false, depth_test = false, cull = false, scissor = false, logic = false;
    GLenum eq = GL_FUNC_ADD, sc = GL_ONE, dc = GL_ZERO, sa = GL_ONE, da = GL_ZERO, logic_op = GL_COPY;
    GLenum depth_func = GL_LESS, cull_face = GL_BACK;
    bool depth_write = true, mask[4] = {true, true, true, true};
    float clear_color[4] = {0, 0, 0, 0};
    float clear_depth = 1;
    float vp[4] = {0, 0, 0, 0};
    int sc_rect[4] = {0, 0, 0, 0};
} st;

// ---- framebuffers and render passes ----------------------------------------------------------------------------
struct Framebuffer { GLuint color = 0, depth = 0; };
std::unordered_map<GLuint, Framebuffer> fbos;
GLuint draw_fb = 0, read_fb = 0;

// the swapchain: framebuffer 0
VkSwapchainKHR swapchain = VK_NULL_HANDLE;
VkFormat swap_fmt = VK_FORMAT_UNDEFINED;
VkExtent2D swap_ext{};
std::vector<std::unique_ptr<Image>> swap_images;
std::vector<VkSemaphore> swap_ready;                   // per image: drawn, may be shown
uint32_t swap_index = UINT32_MAX;                      // the image acquired for this frame
bool swap_can_read = false;
bool acquire_wait = false;                             // the next submission waits for the acquire
// Android with the screen turned: the swapchain takes the panel's own shape and the system's turn
// (pre-rotation), so the compositor has nothing to turn; turning it there made the pictures queue and
// come out unevenly on the Thor. Framebuffer 0 is then an image of the window's shape, turned into
// the swapchain's image as it is shown. rot_mode: 0 none, 1 90, 2 180, 3 270 degrees clockwise.
bool pre_rotate = false;
int rot_mode = 0;
GLuint win_tex = 0;                                    // framebuffer 0's image, when pre_rotate
constexpr GLuint FB_SWAP = 0xFFFFFF00u;                // internal: the swapchain's own image

std::unordered_map<uint64_t, VkRenderPass> render_passes;   // by colour and depth format
struct FbKey { VkRenderPass rp; VkImageView c, d; bool operator==(const FbKey& o) const { return rp == o.rp && c == o.c && d == o.d; } };
struct FbHash { size_t operator()(const FbKey& k) const { return std::hash<void*>()((void*)k.c) ^ std::hash<void*>()((void*)k.d) * 31; } };
std::unordered_map<FbKey, VkFramebuffer, FbHash> vk_fbs;

bool in_pass = false;
GLuint pass_fb = UINT32_MAX;                            // the framebuffer the pass draws to
VkRenderPass pass_rp = VK_NULL_HANDLE;
int pass_w = 0, pass_h = 0;
// what is bound in the command buffer (reset with each new one)
VkPipeline bound_pipe = VK_NULL_HANDLE;
VkDescriptorSet bound_set1 = VK_NULL_HANDLE;
uint32_t bound_offs[3] = {UINT32_MAX, UINT32_MAX, UINT32_MAX};
bool set0_bound = false;
VkBuffer bound_vb = VK_NULL_HANDLE, bound_ib = VK_NULL_HANDLE;
VkViewport bound_vp{};
VkRect2D bound_sc{};
bool dyn_set = false;

void forget_views(VkImageView v) {
    for (auto it = vk_fbs.begin(); it != vk_fbs.end();) {
        if (it->first.c == v || it->first.d == v) {
            VkFramebuffer f = it->second;
            cur().trash.push_back([f] { vkDestroyFramebuffer(dev, f, nullptr); });
            it = vk_fbs.erase(it);
        } else {
            ++it;
        }
    }
}

VkRenderPass render_pass(VkFormat color, VkFormat depth) {
    uint64_t key = (uint64_t)color << 32 | (uint32_t)depth;
    auto it = render_passes.find(key);
    if (it != render_passes.end()) return it->second;
    VkAttachmentDescription a[2]{};
    a[0].format = color;
    a[0].samples = VK_SAMPLE_COUNT_1_BIT;
    a[0].loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
    a[0].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    a[0].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    a[0].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    a[0].initialLayout = a[0].finalLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    a[1] = a[0];
    a[1].format = depth;
    a[1].initialLayout = a[1].finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
    VkAttachmentReference cr{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL}, dr{1, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL};
    VkSubpassDescription sp{};
    sp.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    sp.colorAttachmentCount = 1;
    sp.pColorAttachments = &cr;
    sp.pDepthStencilAttachment = depth ? &dr : nullptr;
    // one pass after another on the same images: the last one's writes before this one's
    const VkPipelineStageFlags stages = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT |
                                        VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
    const VkAccessFlags access = VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT |
                                 VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    VkSubpassDependency dep[2]{};
    dep[0] = {VK_SUBPASS_EXTERNAL, 0, stages, stages | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, access, access, 0};
    dep[1] = {0, VK_SUBPASS_EXTERNAL, stages, stages, access, access, 0};
    VkRenderPassCreateInfo ci{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
    ci.attachmentCount = depth ? 2 : 1;
    ci.pAttachments = a;
    ci.subpassCount = 1;
    ci.pSubpasses = &sp;
    ci.dependencyCount = 2;
    ci.pDependencies = dep;
    VkRenderPass rp;
    check(vkCreateRenderPass(dev, &ci, nullptr, &rp), "vkCreateRenderPass");
    render_passes.emplace(key, rp);
    return rp;
}

Image* tex_image(GLuint name) {
    auto it = textures.find(name);
    return it == textures.end() ? nullptr : it->second.im.get();
}

void acquire();
Image* make_image(int w, int h, int levels, VkFormat fmt);
void retire(Image* im);

// framebuffer 0's image when pre-rotating: the window's size, made again when that changes
Image* win_image() {
    int ww = 0, wh = 0;
    SDL_GetWindowSizeInPixels(win, &ww, &wh);
    if (ww <= 0 || wh <= 0) return nullptr;
    Texture& t = textures[win_tex];
    if (!t.im || t.im->w != ww || t.im->h != wh || t.im->fmt != swap_fmt) {
        if (t.im) retire(t.im.release());
        t.im.reset(make_image(ww, wh, 1, swap_fmt));
        t.min_filter = t.mag_filter = GL_NEAREST;
    }
    return t.im.get();
}

// the images a framebuffer draws to
void fb_images(GLuint fb, Image*& c, Image*& d) {
    c = d = nullptr;
    if (fb == 0 && pre_rotate) {
        c = win_image();
        return;
    }
    if (fb == 0 || fb == FB_SWAP) {
        acquire();
        c = swap_index < swap_images.size() ? swap_images[swap_index].get() : nullptr;
        return;
    }
    auto it = fbos.find(fb);
    if (it == fbos.end()) return;
    c = tex_image(it->second.color);
    d = tex_image(it->second.depth);
}

int pass_kind = ST_PASS;
void stamp(int kind) {
    Batch& b = cur();
    if (!gpu_stamps || !b.stamps || b.nstamps >= 256) return;
    vkCmdWriteTimestamp(b.cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, b.stamps, b.nstamps);
    b.stamp_kind[b.nstamps++] = (uint8_t)kind;
}
void end_pass() {
    if (!in_pass) return;
    vkCmdEndRenderPass(cur().cmd);
    in_pass = false;
    pass_fb = UINT32_MAX;
    stamp(pass_kind);
}

bool begin_pass(GLuint fb) {
    if (in_pass && pass_fb == fb) return true;
    end_pass();
    Image *c, *d;
    fb_images(fb, c, d);
    if (!c) return false;
    VkCommandBuffer cb = cur().cmd;
    barrier(cb, c, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    if (d) barrier(cb, d, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL);
    c->used = serial;
    if (d) d->used = serial;
    VkRenderPass rp = render_pass(c->fmt, d ? d->fmt : VK_FORMAT_UNDEFINED);
    FbKey key{rp, c->view, d ? d->view : VK_NULL_HANDLE};
    VkFramebuffer f;
    if (auto it = vk_fbs.find(key); it != vk_fbs.end()) f = it->second;
    else {
        VkImageView views[2] = {c->view, key.d};
        VkFramebufferCreateInfo ci{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
        ci.renderPass = rp;
        ci.attachmentCount = d ? 2 : 1;
        ci.pAttachments = views;
        ci.width = (uint32_t)c->w;
        ci.height = (uint32_t)c->h;
        ci.layers = 1;
        check(vkCreateFramebuffer(dev, &ci, nullptr, &f), "vkCreateFramebuffer");
        vk_fbs.emplace(key, f);
    }
    VkRenderPassBeginInfo bi{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
    bi.renderPass = rp;
    bi.framebuffer = f;
    bi.renderArea = {{0, 0}, {(uint32_t)c->w, (uint32_t)c->h}};
    vkCmdBeginRenderPass(cb, &bi, VK_SUBPASS_CONTENTS_INLINE);
    pass_kind = d ? ST_EFB : (fb == 0 || fb == FB_SWAP) ? ST_SCREEN : ST_PASS;
    ++vperf.passes;
    in_pass = true;
    pass_fb = fb;
    pass_rp = rp;
    pass_w = c->w;
    pass_h = c->h;
    return true;
}

// ---- pipelines -------------------------------------------------------------------------------------------------------
VkDescriptorSetLayout set_layout[2];
VkPipelineLayout pipe_layout;
VkDescriptorPool set0_pool;
VkDescriptorSet set0 = VK_NULL_HANDLE;
VkPipelineCache pipe_cache = VK_NULL_HANDLE;
size_t pipes_saved = 0;

struct PipeKey {
    uint32_t prog, vao, topo, rp_lo, rp_hi;
    uint8_t blend, eq, sc, dc, sa, da, logic, logic_op, mask, depth_test, depth_func, depth_write, cull;
    bool operator==(const PipeKey& o) const { return !std::memcmp(this, &o, sizeof *this); }
};
struct PipeHash {
    size_t operator()(const PipeKey& k) const {
        const uint8_t* p = (const uint8_t*)&k;
        size_t h = 0xCBF29CE484222325ull;
        for (size_t i = 0; i < sizeof k; ++i) h = (h ^ p[i]) * 0x100000001B3ull;
        return h;
    }
};
std::unordered_map<PipeKey, VkPipeline, PipeHash> pipelines;

VkBlendFactor factor(GLenum f) {
    switch (f) {
    case GL_ZERO: return VK_BLEND_FACTOR_ZERO;
    case GL_ONE: return VK_BLEND_FACTOR_ONE;
    case GL_SRC_COLOR: return VK_BLEND_FACTOR_SRC_COLOR;
    case GL_ONE_MINUS_SRC_COLOR: return VK_BLEND_FACTOR_ONE_MINUS_SRC_COLOR;
    case GL_DST_COLOR: return VK_BLEND_FACTOR_DST_COLOR;
    case GL_ONE_MINUS_DST_COLOR: return VK_BLEND_FACTOR_ONE_MINUS_DST_COLOR;
    case GL_SRC_ALPHA: return VK_BLEND_FACTOR_SRC_ALPHA;
    case GL_ONE_MINUS_SRC_ALPHA: return VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    case GL_DST_ALPHA: return VK_BLEND_FACTOR_DST_ALPHA;
    case GL_ONE_MINUS_DST_ALPHA: return VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA;
    case GL_SRC1_COLOR: return dual_source ? VK_BLEND_FACTOR_SRC1_COLOR : VK_BLEND_FACTOR_SRC_COLOR;
    case GL_ONE_MINUS_SRC1_COLOR: return dual_source ? VK_BLEND_FACTOR_ONE_MINUS_SRC1_COLOR : VK_BLEND_FACTOR_ONE_MINUS_SRC_COLOR;
    case GL_SRC1_ALPHA: return dual_source ? VK_BLEND_FACTOR_SRC1_ALPHA : VK_BLEND_FACTOR_SRC_ALPHA;
    case GL_ONE_MINUS_SRC1_ALPHA: return dual_source ? VK_BLEND_FACTOR_ONE_MINUS_SRC1_ALPHA : VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    default: return VK_BLEND_FACTOR_ONE;
    }
}
// small numbers for the key
uint8_t fcode(GLenum f) {
    static const GLenum all[] = {GL_ZERO, GL_ONE, GL_SRC_COLOR, GL_ONE_MINUS_SRC_COLOR, GL_DST_COLOR, GL_ONE_MINUS_DST_COLOR,
                                 GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_DST_ALPHA, GL_ONE_MINUS_DST_ALPHA, GL_SRC1_COLOR,
                                 GL_ONE_MINUS_SRC1_COLOR, GL_SRC1_ALPHA, GL_ONE_MINUS_SRC1_ALPHA};
    for (uint8_t i = 0; i < sizeof all / sizeof *all; ++i) if (all[i] == f) return i;
    return 1;
}
GLenum fdecode(uint8_t c) {
    static const GLenum all[] = {GL_ZERO, GL_ONE, GL_SRC_COLOR, GL_ONE_MINUS_SRC_COLOR, GL_DST_COLOR, GL_ONE_MINUS_DST_COLOR,
                                 GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_DST_ALPHA, GL_ONE_MINUS_DST_ALPHA, GL_SRC1_COLOR,
                                 GL_ONE_MINUS_SRC1_COLOR, GL_SRC1_ALPHA, GL_ONE_MINUS_SRC1_ALPHA};
    return all[c];
}

VkFormat attr_format(const Attr& a) {
    if (a.type == GL_FLOAT)
        return a.n == 1 ? VK_FORMAT_R32_SFLOAT : a.n == 2 ? VK_FORMAT_R32G32_SFLOAT : a.n == 3 ? VK_FORMAT_R32G32B32_SFLOAT
                                                                                            : VK_FORMAT_R32G32B32A32_SFLOAT;
    if (a.type == GL_UNSIGNED_BYTE && a.integer) return VK_FORMAT_R8G8B8A8_UINT;
    if (a.type == GL_UNSIGNED_BYTE) return a.norm ? VK_FORMAT_R8G8B8A8_UNORM : VK_FORMAT_R8G8B8A8_USCALED;
    return VK_FORMAT_R32G32B32A32_SFLOAT;
}

void save_pipeline_cache(bool force);

VkPipeline make_pipeline(const PipeKey& k, const Program& p) {
    VkPipelineShaderStageCreateInfo stages[2]{};
    stages[0] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_VERTEX_BIT, p.vsm, "main", nullptr};
    stages[1] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_FRAGMENT_BIT, p.fsm, "main", nullptr};
    std::vector<VkVertexInputAttributeDescription> attrs;
    VkVertexInputBindingDescription binding{0, 0, VK_VERTEX_INPUT_RATE_VERTEX};
    auto va = vaos.find(k.vao);
    if (va != vaos.end()) {
        for (const Attr& a : va->second.attrs) attrs.push_back({a.loc, 0, attr_format(a), a.off});
        binding.stride = (uint32_t)va->second.stride;
    }
    VkPipelineVertexInputStateCreateInfo vi{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    vi.vertexBindingDescriptionCount = attrs.empty() ? 0 : 1;
    vi.pVertexBindingDescriptions = &binding;
    vi.vertexAttributeDescriptionCount = (uint32_t)attrs.size();
    vi.pVertexAttributeDescriptions = attrs.data();
    VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
    ia.topology = (VkPrimitiveTopology)k.topo;
    VkPipelineViewportStateCreateInfo vp{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
    vp.viewportCount = vp.scissorCount = 1;
    VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    rs.depthClampEnable = feats.depthClamp;
    rs.polygonMode = VK_POLYGON_MODE_FILL;
    rs.cullMode = !k.cull ? VK_CULL_MODE_NONE : k.cull == 1 ? VK_CULL_MODE_BACK_BIT : k.cull == 2 ? VK_CULL_MODE_FRONT_BIT
                                                                                                   : VK_CULL_MODE_FRONT_AND_BACK;
    // The same window coordinates as OpenGL's (row 0 is the image's first): Vulkan counts the
    // turning the other way round, so OpenGL's counter-clockwise front is Vulkan's clockwise.
    rs.frontFace = VK_FRONT_FACE_CLOCKWISE;
    rs.lineWidth = 1;
    VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    VkPipelineDepthStencilStateCreateInfo ds{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
    ds.depthTestEnable = k.depth_test;
    ds.depthWriteEnable = k.depth_test && k.depth_write;    // as in OpenGL: no test, no writes
    ds.depthCompareOp = (VkCompareOp)k.depth_func;
    VkPipelineColorBlendAttachmentState cb{};
    cb.colorWriteMask = k.mask;
    VkPipelineColorBlendStateCreateInfo bs{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    if (k.logic && feats.logicOp) {
        bs.logicOpEnable = VK_TRUE;
        bs.logicOp = (VkLogicOp)k.logic_op;
    } else if (k.logic) {
        // no logic ops on this device: the nearest blend (as on OpenGL ES)
        VkBlendFactor s = VK_BLEND_FACTOR_ONE, d = VK_BLEND_FACTOR_ZERO;
        bool copy = false;
        switch (k.logic_op) {
        case VK_LOGIC_OP_CLEAR: s = VK_BLEND_FACTOR_ZERO; break;
        case VK_LOGIC_OP_AND: s = VK_BLEND_FACTOR_DST_COLOR; break;
        case VK_LOGIC_OP_AND_REVERSE: s = VK_BLEND_FACTOR_ONE_MINUS_DST_COLOR; break;
        case VK_LOGIC_OP_AND_INVERTED: s = VK_BLEND_FACTOR_ZERO; d = VK_BLEND_FACTOR_ONE_MINUS_SRC_COLOR; break;
        case VK_LOGIC_OP_NO_OP: s = VK_BLEND_FACTOR_ZERO; d = VK_BLEND_FACTOR_ONE; break;
        case VK_LOGIC_OP_XOR: s = VK_BLEND_FACTOR_ONE_MINUS_DST_COLOR; d = VK_BLEND_FACTOR_ONE_MINUS_SRC_COLOR; break;
        case VK_LOGIC_OP_OR: d = VK_BLEND_FACTOR_ONE_MINUS_SRC_COLOR; break;
        case VK_LOGIC_OP_INVERT: s = VK_BLEND_FACTOR_ONE_MINUS_DST_COLOR; break;
        default: copy = true; break;
        }
        if (!copy) {
            cb.blendEnable = VK_TRUE;
            cb.srcColorBlendFactor = cb.srcAlphaBlendFactor = s;
            cb.dstColorBlendFactor = cb.dstAlphaBlendFactor = d;
            cb.colorBlendOp = cb.alphaBlendOp = VK_BLEND_OP_ADD;
        }
    } else if (k.blend) {
        cb.blendEnable = VK_TRUE;
        cb.srcColorBlendFactor = factor(fdecode(k.sc));
        cb.dstColorBlendFactor = factor(fdecode(k.dc));
        cb.srcAlphaBlendFactor = factor(fdecode(k.sa));
        cb.dstAlphaBlendFactor = factor(fdecode(k.da));
        cb.colorBlendOp = cb.alphaBlendOp = (VkBlendOp)k.eq;
    }
    bs.attachmentCount = 1;
    bs.pAttachments = &cb;
    VkDynamicState dyn[2] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dy{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    dy.dynamicStateCount = 2;
    dy.pDynamicStates = dyn;
    VkGraphicsPipelineCreateInfo ci{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
    ci.stageCount = 2;
    ci.pStages = stages;
    ci.pVertexInputState = &vi;
    ci.pInputAssemblyState = &ia;
    ci.pViewportState = &vp;
    ci.pRasterizationState = &rs;
    ci.pMultisampleState = &ms;
    ci.pDepthStencilState = &ds;
    ci.pColorBlendState = &bs;
    ci.pDynamicState = &dy;
    ci.layout = pipe_layout;
    ci.renderPass = (VkRenderPass)((uint64_t)k.rp_hi << 32 | k.rp_lo);
    VkPipeline pipe = VK_NULL_HANDLE;
    VkResult r = vkCreateGraphicsPipelines(dev, pipe_cache, 1, &ci, nullptr, &pipe);
    if (r != VK_SUCCESS) { rt_log("vulkan: a pipeline was not made (%d)", (int)r); return VK_NULL_HANDLE; }
    save_pipeline_cache(false);
    return pipe;
}

// ---- the window ---------------------------------------------------------------------------------------------------------
void drop_swapchain() {
    if (!swapchain) return;
    vkDeviceWaitIdle(dev);
    for (auto& im : swap_images) forget_views(im->view), vkDestroyImageView(dev, im->view, nullptr);
    for (VkSemaphore s : swap_ready) vkDestroySemaphore(dev, s, nullptr);
    swap_images.clear();
    swap_ready.clear();
    vkDestroySwapchainKHR(dev, swapchain, nullptr);
    swapchain = VK_NULL_HANDLE;
}

// The window's surface anew: Android gives the app a new one each time it comes back to the front.
std::atomic<bool> surface_lost{false};
bool SDLCALL on_event(void*, SDL_Event* e) {
    if (e->type == SDL_EVENT_DID_ENTER_FOREGROUND) surface_lost = true;
    return true;
}
// A driver of the app's own choosing (Android, libadrenotools): SDL's Vulkan library is the
// device's, so the window's surface is made here, with the chosen driver's functions.
bool own_driver = false;
bool create_surface() {
#ifdef __ANDROID__
    if (own_driver) {
        void* w = SDL_GetPointerProperty(SDL_GetWindowProperties(win), SDL_PROP_WINDOW_ANDROID_WINDOW_POINTER, nullptr);
        auto make = reinterpret_cast<PFN_vkCreateAndroidSurfaceKHR>(vkGetInstanceProcAddr_(inst, "vkCreateAndroidSurfaceKHR"));
        VkAndroidSurfaceCreateInfoKHR ci{VK_STRUCTURE_TYPE_ANDROID_SURFACE_CREATE_INFO_KHR};
        ci.window = static_cast<ANativeWindow*>(w);
        if (w && make && make(inst, &ci, nullptr, &surface) == VK_SUCCESS) return true;
        SDL_SetError("the window (%p) or vkCreateAndroidSurfaceKHR (%p)", w, (void*)make);
        return false;
    }
#endif
    return SDL_Vulkan_CreateSurface(win, inst, nullptr, &surface);
}
void new_surface() {
    drop_swapchain();
    if (surface) vkDestroySurfaceKHR(inst, surface, nullptr);
    surface = VK_NULL_HANDLE;
    if (!create_surface()) rt_log("vulkan: no surface: %s", SDL_GetError());
    else rt_log("vulkan: a new surface for the window");
}

void make_swapchain() {
    if (!surface) return;
    VkSurfaceCapabilitiesKHR caps;
    VkResult cr = vkGetPhysicalDeviceSurfaceCapabilitiesKHR(phys, surface, &caps);
    if (cr == VK_ERROR_SURFACE_LOST_KHR) { new_surface(); if (!surface) return; cr = vkGetPhysicalDeviceSurfaceCapabilitiesKHR(phys, surface, &caps); }
    if (cr != VK_SUCCESS) { rt_log("vulkan: the window's surface cannot be read (%d)", (int)cr); return; }
    int ww = 0, wh = 0;
    SDL_GetWindowSizeInPixels(win, &ww, &wh);
    VkExtent2D ext = caps.currentExtent;
    bool turned = caps.currentTransform & (VK_SURFACE_TRANSFORM_ROTATE_90_BIT_KHR | VK_SURFACE_TRANSFORM_ROTATE_270_BIT_KHR);
    VkSurfaceTransformFlagBitsKHR pre = (caps.supportedTransforms & VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR)
                                            ? VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR : caps.currentTransform;
    const bool want_rot = !std::getenv("WIIKIT_VK_NO_PREROTATE");
    pre_rotate = false;
    rot_mode = 0;
    if (want_rot && ext.width != UINT32_MAX && caps.currentTransform != VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR &&
        (caps.supportedTransforms & caps.currentTransform) &&
        (caps.currentTransform & (VK_SURFACE_TRANSFORM_ROTATE_90_BIT_KHR | VK_SURFACE_TRANSFORM_ROTATE_180_BIT_KHR |
                                  VK_SURFACE_TRANSFORM_ROTATE_270_BIT_KHR))) {
        pre = caps.currentTransform;                   // currentExtent is the panel's own shape
        pre_rotate = true;
        rot_mode = pre == VK_SURFACE_TRANSFORM_ROTATE_90_BIT_KHR ? 1 : pre == VK_SURFACE_TRANSFORM_ROTATE_180_BIT_KHR ? 2 : 3;
    } else if (std::getenv("WIIKIT_VK_PREROTATE")) {   // testing: the same path with no turn
        pre_rotate = true;
    }
    if (const char* m = std::getenv("WIIKIT_VK_ROTATE"); m && pre_rotate) rot_mode = std::atoi(m) & 3;
    if (pre_rotate) {}
    else if (ext.width == UINT32_MAX) ext = {(uint32_t)std::max(1, ww), (uint32_t)std::max(1, wh)};
    // The system turns the picture (no pre-rotation): the images are the window's own shape, the size
    // video.cpp works in. Android may give currentExtent in the panel's own (portrait) shape.
    else if (turned && pre == VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR && ww > 0 && wh > 0) ext = {(uint32_t)ww, (uint32_t)wh};
    else if (turned) std::swap(ext.width, ext.height);
    ext.width = std::clamp(ext.width, caps.minImageExtent.width, std::max(caps.minImageExtent.width, caps.maxImageExtent.width));
    ext.height = std::clamp(ext.height, caps.minImageExtent.height, std::max(caps.minImageExtent.height, caps.maxImageExtent.height));
    if (!ext.width || !ext.height) return;            // minimised
    uint32_t n = 0;
    vkGetPhysicalDeviceSurfaceFormatsKHR(phys, surface, &n, nullptr);
    std::vector<VkSurfaceFormatKHR> fmts(n);
    vkGetPhysicalDeviceSurfaceFormatsKHR(phys, surface, &n, fmts.data());
    VkSurfaceFormatKHR fmt = fmts.empty() ? VkSurfaceFormatKHR{VK_FORMAT_B8G8R8A8_UNORM, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR} : fmts[0];
    for (auto want : {VK_FORMAT_B8G8R8A8_UNORM, VK_FORMAT_R8G8B8A8_UNORM})
        for (auto& f : fmts)
            if (f.format == want && f.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) { fmt = f; goto found; }
found:
    vkGetPhysicalDeviceSurfacePresentModesKHR(phys, surface, &n, nullptr);
    std::vector<VkPresentModeKHR> modes(n);
    vkGetPhysicalDeviceSurfacePresentModesKHR(phys, surface, &n, modes.data());
    // VI paces the pictures: the swap must not wait for the screen (OpenGL's swap interval 0)
    VkPresentModeKHR mode = VK_PRESENT_MODE_FIFO_KHR;
    for (auto want : {VK_PRESENT_MODE_IMMEDIATE_KHR, VK_PRESENT_MODE_MAILBOX_KHR})
        if (std::find(modes.begin(), modes.end(), want) != modes.end()) mode = want;
    if (const char* m = std::getenv("WIIKIT_VK_PRESENT")) mode = (VkPresentModeKHR)std::atoi(m);
    VkSwapchainCreateInfoKHR ci{VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR};
    ci.surface = surface;
    ci.minImageCount = std::max(caps.minImageCount, 3u);
    if (caps.maxImageCount) ci.minImageCount = std::min(ci.minImageCount, caps.maxImageCount);
    ci.imageFormat = fmt.format;
    ci.imageColorSpace = fmt.colorSpace;
    ci.imageExtent = ext;
    ci.imageArrayLayers = 1;
    ci.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    swap_can_read = caps.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    if (swap_can_read) ci.imageUsage |= VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    if (!(caps.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_DST_BIT)) { rt_log("vulkan: the window cannot be copied to"); return; }
    ci.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
    ci.preTransform = pre;
    ci.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    if (!(caps.supportedCompositeAlpha & ci.compositeAlpha))
        for (auto a : {VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR, VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR, VK_COMPOSITE_ALPHA_POST_MULTIPLIED_BIT_KHR})
            if (caps.supportedCompositeAlpha & a) { ci.compositeAlpha = a; break; }
    ci.presentMode = mode;
    ci.clipped = VK_TRUE;
    ci.oldSwapchain = swapchain;
    VkSwapchainKHR sc;
    VkResult r = vkCreateSwapchainKHR(dev, &ci, nullptr, &sc);
    VkSwapchainKHR old = swapchain;
    swapchain = old;
    drop_swapchain();                                  // the old one, once the new one is made from it
    if (r != VK_SUCCESS) { rt_log("vulkan: no swapchain (%d)", (int)r); return; }
    swapchain = sc;
    swap_fmt = fmt.format;
    swap_ext = ext;
    vkGetSwapchainImagesKHR(dev, sc, &n, nullptr);
    std::vector<VkImage> imgs(n);
    vkGetSwapchainImagesKHR(dev, sc, &n, imgs.data());
    swap_images.clear();
    swap_ready.clear();
    for (VkImage i : imgs) {
        auto im = std::make_unique<Image>();
        im->img = i;
        im->fmt = fmt.format;
        im->w = (int)ext.width;
        im->h = (int)ext.height;
        im->owned = false;
        VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        vi.image = i;
        vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
        vi.format = fmt.format;
        vi.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        check(vkCreateImageView(dev, &vi, nullptr, &im->view), "vkCreateImageView");
        swap_images.push_back(std::move(im));
        VkSemaphoreCreateInfo si{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
        VkSemaphore s;
        check(vkCreateSemaphore(dev, &si, nullptr, &s), "vkCreateSemaphore");
        swap_ready.push_back(s);
    }
    static const char* names[] = {"immediate", "mailbox", "fifo", "fifo relaxed"};
    rt_log("vulkan: window %u x %u, %s pictures%s", ext.width, ext.height, mode < 4 ? names[mode] : "other",
           pre_rotate ? (rot_mode ? " (the screen is turned: turned here, before showing)" : " (through an image of its own)")
           : turned ? " (the screen is turned: the system turns the picture)" : "");
}

void acquire() {
    if (swap_index != UINT32_MAX) return;
    if (surface_lost.exchange(false)) { end_pass(); new_surface(); }
    int ww = 0, wh = 0;
    SDL_GetWindowSizeInPixels(win, &ww, &wh);
    // a new size: a new swapchain (once for each size: one the surface will not take stays as it is)
    static int tried_w = 0, tried_h = 0;
    uint32_t ew = swap_ext.width, eh = swap_ext.height;
    if (pre_rotate && rot_mode % 2) std::swap(ew, eh);
    if (!swapchain || (ww > 0 && wh > 0 && ((uint32_t)ww != ew || (uint32_t)wh != eh) &&
                       (ww != tried_w || wh != tried_h))) {
        tried_w = ww;
        tried_h = wh;
        end_pass();
        make_swapchain();
    }
    if (!swapchain) return;
    for (int k = 0; k < 2; ++k) {
        uint64_t t = now_ns();
        VkResult r = vkAcquireNextImageKHR(dev, swapchain, UINT64_MAX, cur().acquired, VK_NULL_HANDLE, &swap_index);
        vperf.acquire_ns += now_ns() - t;
        if (r == VK_SUCCESS || r == VK_SUBOPTIMAL_KHR) {
            swap_images[swap_index]->layout = VK_IMAGE_LAYOUT_UNDEFINED;
            acquire_wait = true;
            return;
        }
        swap_index = UINT32_MAX;
        end_pass();
        if (r == VK_ERROR_SURFACE_LOST_KHR) new_surface();
        else if (r != VK_ERROR_OUT_OF_DATE_KHR) { rt_log("vulkan: no picture from the window (%d)", (int)r); return; }
        make_swapchain();
        if (!swapchain) return;
    }
}

// ---- batches -----------------------------------------------------------------------------------------------------------
void begin_batch() {
    Batch& b = cur();
    if (b.submitted) {
        uint64_t t = now_ns();
        check(vkWaitForFences(dev, 1, &b.fence, VK_TRUE, UINT64_MAX), "vkWaitForFences");
        ++vperf.fence_waits;
        vperf.fence_ns += now_ns() - t;
        done_serial = std::max(done_serial, b.serial);
        b.submitted = false;
        if (b.nstamps > 1) {
            uint64_t ts[256];
            if (vkGetQueryPoolResults(dev, b.stamps, 0, b.nstamps, sizeof ts, ts, 8, VK_QUERY_RESULT_64_BIT) == VK_SUCCESS)
                for (uint32_t i = 1; i < b.nstamps; ++i)
                    if (ts[i] >= ts[i - 1]) vperf.gpu_ns[b.stamp_kind[i]] += (double)(ts[i] - ts[i - 1]) * props.limits.timestampPeriod;
        }
    }
    b.nstamps = 0;
    for (auto& f : b.trash) f();
    b.trash.clear();
    vkResetFences(dev, 1, &b.fence);
    vkResetCommandPool(dev, b.pool, 0);
    for (VkDescriptorPool p : b.dpools) vkResetDescriptorPool(dev, p, 0);
    b.dpool_at = 0;
    b.serial = serial;
    b.uploads = false;
    VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vkBeginCommandBuffer(b.up, &bi);
    vkBeginCommandBuffer(b.cmd, &bi);
    if (gpu_stamps && b.stamps) {
        vkCmdResetQueryPool(b.cmd, b.stamps, 0, 256);
        stamp(ST_START);
    }
    bound_pipe = VK_NULL_HANDLE;
    bound_set1 = VK_NULL_HANDLE;
    set0_bound = false;
    bound_vb = bound_ib = VK_NULL_HANDLE;
    dyn_set = false;
    for (auto& o : bound_offs) o = UINT32_MAX;
}

void submit(bool present) {
    end_pass();
    Batch& b = cur();
    for (Image* im : uploaded_now) {                   // what the drawing finds (im->layout says so already)
        VkImageLayout now = im->layout;
        im->layout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        barrier(b.up, im, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        im->layout = now;
    }
    uploaded_now.clear();
    if (b.uploads) {                                   // buffers copied to (the quads' indices)
        VkMemoryBarrier mb{VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_MEMORY_READ_BIT};
        vkCmdPipelineBarrier(b.up, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 1, &mb, 0, nullptr, 0, nullptr);
    }
    bool show = present && swap_index != UINT32_MAX;
    if (show) barrier(b.cmd, swap_images[swap_index].get(), VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
    stamp(ST_REST);
    vkEndCommandBuffer(b.up);
    vkEndCommandBuffer(b.cmd);
    VkCommandBuffer cbs[2] = {b.up, b.cmd};
    VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    VkPipelineStageFlags wait_stage = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
    si.commandBufferCount = b.uploads ? 2 : 1;
    si.pCommandBuffers = b.uploads ? cbs : cbs + 1;
    if (acquire_wait) {
        si.waitSemaphoreCount = 1;
        si.pWaitSemaphores = &b.acquired;
        si.pWaitDstStageMask = &wait_stage;
        acquire_wait = false;
    }
    if (show) {
        si.signalSemaphoreCount = 1;
        si.pSignalSemaphores = &swap_ready[swap_index];
    }
    check(vkQueueSubmit(queue, 1, &si, b.fence), "vkQueueSubmit");
    ++vperf.submits;
    b.submitted = true;
    if (show) {
        VkPresentInfoKHR pi{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
        pi.waitSemaphoreCount = 1;
        pi.pWaitSemaphores = &swap_ready[swap_index];
        pi.swapchainCount = 1;
        pi.pSwapchains = &swapchain;
        pi.pImageIndices = &swap_index;
        uint64_t t = now_ns();
        VkResult r = vkQueuePresentKHR(queue, &pi);
        vperf.present_ns += now_ns() - t;
        if (r == VK_ERROR_SURFACE_LOST_KHR) new_surface();
        if (r == VK_ERROR_OUT_OF_DATE_KHR || r == VK_ERROR_SURFACE_LOST_KHR) make_swapchain();
        swap_index = UINT32_MAX;
    }
    ++serial;
    begin_batch();
}

void wait_serial(uint64_t s) {
    if (s <= done_serial) return;
    if (s >= serial) submit();
    Batch& b = batches[s % NB];
    if (b.serial == s && b.submitted) {
        uint64_t t = now_ns();
        check(vkWaitForFences(dev, 1, &b.fence, VK_TRUE, UINT64_MAX), "vkWaitForFences");
        ++vperf.sync_waits;
        vperf.sync_ns += now_ns() - t;
        done_serial = std::max(done_serial, s);
    }
}

// ---- descriptor sets ------------------------------------------------------------------------------------------------------
std::unordered_map<std::string, VkDescriptorSet> sets_now;      // this batch's, by what they hold
uint64_t sets_serial = 0;

VkDescriptorSet sampler_set(const VkDescriptorImageInfo (&info)[8]) {
    static VkDescriptorImageInfo last[8];
    static VkDescriptorSet last_set = VK_NULL_HANDLE;
    if (sets_serial != serial) { sets_now.clear(); sets_serial = serial; last_set = VK_NULL_HANDLE; }
    if (last_set && !std::memcmp(last, info, sizeof last)) return last_set;   // as the draw before
    std::memcpy(last, info, sizeof last);
    std::string key((const char*)info, sizeof info);
    if (auto it = sets_now.find(key); it != sets_now.end()) return last_set = it->second;
    Batch& b = cur();
    VkDescriptorSet s = VK_NULL_HANDLE;
    for (;;) {
        if (b.dpool_at == b.dpools.size()) {
            VkDescriptorPoolSize ps{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 8 * 2048};
            VkDescriptorPoolCreateInfo ci{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
            ci.maxSets = 2048;
            ci.poolSizeCount = 1;
            ci.pPoolSizes = &ps;
            VkDescriptorPool p;
            check(vkCreateDescriptorPool(dev, &ci, nullptr, &p), "vkCreateDescriptorPool");
            b.dpools.push_back(p);
        }
        VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        ai.descriptorPool = b.dpools[b.dpool_at];
        ai.descriptorSetCount = 1;
        ai.pSetLayouts = &set_layout[1];
        if (vkAllocateDescriptorSets(dev, &ai, &s) == VK_SUCCESS) break;
        ++b.dpool_at;
    }
    VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    w.dstSet = s;
    w.dstBinding = 0;
    w.descriptorCount = 8;
    w.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    w.pImageInfo = info;
    vkUpdateDescriptorSets(dev, 1, &w, 0, nullptr);
    sets_now.emplace(std::move(key), s);
    return last_set = s;
}

// ---- texture units --------------------------------------------------------------------------------------------------------
GLuint unit_tex[16] = {}, unit_sampler[16] = {};

// ---- draws ----------------------------------------------------------------------------------------------------------------
uint64_t ubo_sent[3] = {};                            // the version of each block the ring has for this batch
uint64_t ubo_sent_serial = 0;
uint32_t ubo_off[3] = {};
uint32_t internal_clear_prog = 0;

VkCompareOp compare(GLenum f) { return (VkCompareOp)(f - GL_NEVER); }

// Everything a draw needs, ready in the command buffer. False: nothing can be drawn.
bool prepare(GLuint prog_name, VkPrimitiveTopology topo, bool indexed) {
    auto pit = programs.find(prog_name);
    if (pit == programs.end()) return false;
    Program& p = pit->second;
    link_done(p);
    if (!p.ok) return false;
    // textures first: a texture still being drawn to must be done before the pass begins
    Image *tc, *td;
    fb_images(draw_fb, tc, td);
    if (!tc) return false;
    VkDescriptorImageInfo info[8];
    std::memset(info, 0, sizeof info);                // the padding too: the set is looked up by these bytes
    for (int u = 0; u < 8; ++u) {
        Image* im = unit_tex[u] ? tex_image(unit_tex[u]) : nullptr;
        if (!im || im == tc || im == td) im = dummy.get();
        if (im->layout != VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL) {
            if (in_pass) end_pass();
            barrier(cur().cmd, im, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        }
        im->used = serial;
        SamplerState s;
        if (unit_sampler[u]) s = samplers[unit_sampler[u]];
        else if (auto t = textures.find(unit_tex[u]); t != textures.end()) { s.min = t->second.min_filter; s.mag = t->second.mag_filter; }
        info[u] = {get_sampler(s), im->view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    }
    if (!begin_pass(draw_fb)) return false;
    VkCommandBuffer cb = cur().cmd;
    PipeKey k;
    std::memset(&k, 0, sizeof k);                     // the padding too: the key is hashed as bytes
    k.prog = p.id;
    k.vao = vao_bound;
    k.topo = (uint32_t)topo;
    k.rp_lo = (uint32_t)(uint64_t)pass_rp;
    k.rp_hi = (uint32_t)((uint64_t)pass_rp >> 32);
    k.blend = st.blend;
    if (st.blend) {
        k.eq = st.eq == GL_FUNC_REVERSE_SUBTRACT ? VK_BLEND_OP_REVERSE_SUBTRACT : st.eq == GL_FUNC_SUBTRACT ? VK_BLEND_OP_SUBTRACT : VK_BLEND_OP_ADD;
        k.sc = fcode(st.sc); k.dc = fcode(st.dc); k.sa = fcode(st.sa); k.da = fcode(st.da);
    }
    k.logic = st.logic && !st.blend;
    if (k.logic) k.logic_op = (uint8_t)(st.logic_op - GL_CLEAR);   // GL_CLEAR..GL_SET in Vulkan's order
    k.mask = (st.mask[0] ? 1 : 0) | (st.mask[1] ? 2 : 0) | (st.mask[2] ? 4 : 0) | (st.mask[3] ? 8 : 0);
    Image *c, *d;
    fb_images(draw_fb, c, d);
    k.depth_test = st.depth_test && d;
    if (k.depth_test) { k.depth_func = (uint8_t)compare(st.depth_func); k.depth_write = st.depth_write; }
    if (st.cull) k.cull = st.cull_face == GL_BACK ? 1 : st.cull_face == GL_FRONT ? 2 : 3;
    VkPipeline pipe;
    if (auto it = pipelines.find(k); it != pipelines.end()) pipe = it->second;
    else pipelines.emplace(k, pipe = make_pipeline(k, p));
    if (!pipe) return false;
    if (pipe != bound_pipe) { vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe); bound_pipe = pipe; ++vperf.pipe_binds; }
    ++vperf.draws;

    // the uniform blocks: those that changed, to the ring
    if (ubo_sent_serial != serial) { ubo_sent_serial = serial; std::memset(ubo_sent, 0, sizeof ubo_sent); }
    bool offs_changed = !set0_bound;
    for (int i = 0; i < 3; ++i) {
        auto bit = buffers.find(ubo_bound[i]);
        if (bit == buffers.end() || bit->second.data.empty()) {
            if (ubo_off[i] != 0 || bound_offs[i] == UINT32_MAX) { ubo_off[i] = 0; offs_changed = true; }
            continue;
        }
        Buffer& bb = bit->second;
        if (ubo_sent[i] == bb.version) continue;
        ubo_sent[i] = bb.version;
        size_t n = bb.size == XF_SIZE ? XF_PACKED : bb.size;
        size_t at = uniforms.take(n, (size_t)std::max(props.limits.minUniformBufferOffsetAlignment, props.limits.minStorageBufferOffsetAlignment));
        vperf.ubo_bytes += n;
        if (ubo_sent_serial != serial) return prepare(prog_name, topo, indexed);   // the ring filled: a new batch, all again
        if (bb.size == XF_SIZE) {
            std::memcpy(uniforms.p + at, bb.data.data(), XF_LOW);
            std::memcpy(uniforms.p + at + XF_LOW, bb.data.data() + XF_HIGH, XF_SIZE - XF_HIGH);
        } else {
            std::memcpy(uniforms.p + at, bb.data.data(), n);
        }
        ubo_off[i] = (uint32_t)at;
        offs_changed = true;
    }
    if (offs_changed || std::memcmp(bound_offs, ubo_off, sizeof ubo_off)) {
        vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe_layout, 0, 1, &set0, 3, ubo_off);
        std::memcpy(bound_offs, ubo_off, sizeof ubo_off);
        set0_bound = true;
    }
    VkDescriptorSet s1 = sampler_set(info);
    if (s1 != bound_set1) {
        vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe_layout, 1, 1, &s1, 0, nullptr);
        ++vperf.set_binds;
        bound_set1 = s1;
    }
    if (!p.uniforms.empty()) vkCmdPushConstants(cb, pipe_layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                                                (uint32_t)(16 * p.uniforms.size()), p.pc);

    // viewport and scissor; for the window, OpenGL's rows count from the bottom
    VkViewport v{st.vp[0], st.vp[1], st.vp[2], st.vp[3], 0, 1};
    VkRect2D r{{0, 0}, {(uint32_t)pass_w, (uint32_t)pass_h}};
    if (st.scissor) {
        int x0 = std::clamp(st.sc_rect[0], 0, pass_w), y0 = std::clamp(st.sc_rect[1], 0, pass_h);
        int x1 = std::clamp(st.sc_rect[0] + st.sc_rect[2], 0, pass_w), y1 = std::clamp(st.sc_rect[1] + st.sc_rect[3], 0, pass_h);
        r = {{x0, y0}, {(uint32_t)(x1 - x0), (uint32_t)(y1 - y0)}};
    }
    if (draw_fb == 0) {
        v.y = (float)pass_h - v.y - v.height;
        r.offset.y = pass_h - r.offset.y - (int)r.extent.height;
    }
    if (v.width <= 0 || v.height <= 0 || !r.extent.width || !r.extent.height) return false;
    if (!dyn_set || std::memcmp(&v, &bound_vp, sizeof v)) { vkCmdSetViewport(cb, 0, 1, &v); bound_vp = v; }
    if (!dyn_set || std::memcmp(&r, &bound_sc, sizeof r)) { vkCmdSetScissor(cb, 0, 1, &r); bound_sc = r; }
    dyn_set = true;

    auto va = vaos.find(vao_bound);
    if (va != vaos.end() && !va->second.attrs.empty()) {
        auto b = buffers.find(va->second.buf);
        if (b == buffers.end() || !b->second.buf) return false;
        if (b->second.buf != bound_vb) {
            VkDeviceSize off = 0;
            vkCmdBindVertexBuffers(cb, 0, 1, &b->second.buf, &off);
            bound_vb = b->second.buf;
        }
        if (indexed) {
            auto e = buffers.find(va->second.elements);
            if (e == buffers.end() || !e->second.buf) return false;
            if (e->second.buf != bound_ib) { vkCmdBindIndexBuffer(cb, e->second.buf, 0, VK_INDEX_TYPE_UINT32); bound_ib = e->second.buf; }
        }
    } else if (indexed) {
        return false;
    }
    return true;
}

VkPrimitiveTopology topology(GLenum m) {
    switch (m) {
    case GL_POINTS: return VK_PRIMITIVE_TOPOLOGY_POINT_LIST;
    case GL_LINES: return VK_PRIMITIVE_TOPOLOGY_LINE_LIST;
    case GL_LINE_STRIP: return VK_PRIMITIVE_TOPOLOGY_LINE_STRIP;
    case GL_TRIANGLE_STRIP: return VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP;
    case GL_TRIANGLE_FAN: return VK_PRIMITIVE_TOPOLOGY_TRIANGLE_FAN;
    default: return VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    }
}

// a list's pieces, one after another in the buffer, are one draw
bool contiguous(GLenum m, const GLint* first, const GLsizei* count, GLsizei n) {
    int per = m == GL_TRIANGLES ? 3 : m == GL_LINES ? 2 : m == GL_POINTS ? 1 : 0;
    if (!per) return false;
    for (GLsizei i = 0; i < n; ++i) {
        if (count[i] % per) return false;
        if (i && first[i] != first[i - 1] + count[i - 1]) return false;
    }
    return true;
}

// ---- the OpenGL functions ------------------------------------------------------------------------------------------------
GLenum APIENTRY v_GetError() { return GL_NO_ERROR; }
const GLubyte* APIENTRY v_GetString(GLenum n) {
    return (const GLubyte*)(n == GL_RENDERER ? renderer_name.c_str() : n == GL_VERSION ? version_name.c_str() : n == GL_VENDOR ? "Vulkan" : "");
}
void set_cap(GLenum c, bool on) {
    switch (c) {
    case GL_BLEND: st.blend = on; break;
    case GL_DEPTH_TEST: st.depth_test = on; break;
    case GL_CULL_FACE: st.cull = on; break;
    case GL_SCISSOR_TEST: st.scissor = on; break;
    case GL_COLOR_LOGIC_OP: st.logic = on; break;
    default: break;
    }
}
void APIENTRY v_Enable(GLenum c) { set_cap(c, true); }
void APIENTRY v_Disable(GLenum c) { set_cap(c, false); }
void APIENTRY v_Viewport(GLint x, GLint y, GLsizei w, GLsizei h) { st.vp[0] = (float)x; st.vp[1] = (float)y; st.vp[2] = (float)w; st.vp[3] = (float)h; }
void APIENTRY v_ViewportIndexedf(GLuint, GLfloat x, GLfloat y, GLfloat w, GLfloat h) { st.vp[0] = x; st.vp[1] = y; st.vp[2] = w; st.vp[3] = h; }
void APIENTRY v_Scissor(GLint x, GLint y, GLsizei w, GLsizei h) { st.sc_rect[0] = x; st.sc_rect[1] = y; st.sc_rect[2] = w; st.sc_rect[3] = h; }
void APIENTRY v_ClearColor(GLfloat r, GLfloat g, GLfloat b, GLfloat a) { st.clear_color[0] = r; st.clear_color[1] = g; st.clear_color[2] = b; st.clear_color[3] = a; }
void APIENTRY v_ClearDepth(GLdouble d) { st.clear_depth = (float)d; }
void APIENTRY v_ColorMask(GLboolean r, GLboolean g, GLboolean b, GLboolean a) { st.mask[0] = r; st.mask[1] = g; st.mask[2] = b; st.mask[3] = a; }
void APIENTRY v_DepthMask(GLboolean m) { st.depth_write = m; }
void APIENTRY v_DepthFunc(GLenum f) { st.depth_func = f; }
void APIENTRY v_BlendFuncSeparate(GLenum sc, GLenum dc, GLenum sa, GLenum da) { st.sc = sc; st.dc = dc; st.sa = sa; st.da = da; }
void APIENTRY v_BlendEquation(GLenum e) { st.eq = e; }
void APIENTRY v_LogicOp(GLenum op) { st.logic_op = op; }
void APIENTRY v_CullFace(GLenum f) { st.cull_face = f; }
void APIENTRY v_FrontFace(GLenum) {}
void APIENTRY v_PixelStorei(GLenum, GLint) {}
void APIENTRY v_ClipControl(GLenum, GLenum) {}
void APIENTRY v_DebugMessageCallback(GLDEBUGPROC, const void*) {}

void APIENTRY v_Clear(GLbitfield mask) {
    bool color = mask & GL_COLOR_BUFFER_BIT, depth = (mask & GL_DEPTH_BUFFER_BIT) && st.depth_write;
    bool some = st.mask[0] || st.mask[1] || st.mask[2] || st.mask[3];
    bool all = st.mask[0] && st.mask[1] && st.mask[2] && st.mask[3];
    if (!(color && some) && !depth) return;
    if (!begin_pass(draw_fb)) return;
    Image *c, *d;
    fb_images(draw_fb, c, d);
    VkRect2D r{{0, 0}, {(uint32_t)pass_w, (uint32_t)pass_h}};
    if (st.scissor) {
        int x0 = std::clamp(st.sc_rect[0], 0, pass_w), y0 = std::clamp(st.sc_rect[1], 0, pass_h);
        int x1 = std::clamp(st.sc_rect[0] + st.sc_rect[2], 0, pass_w), y1 = std::clamp(st.sc_rect[1] + st.sc_rect[3], 0, pass_h);
        r = {{x0, y0}, {(uint32_t)(x1 - x0), (uint32_t)(y1 - y0)}};
        if (draw_fb == 0) r.offset.y = pass_h - r.offset.y - (int)r.extent.height;
    }
    if (!r.extent.width || !r.extent.height) return;
    VkClearAttachment at[2];
    uint32_t n = 0;
    if (color && all) {
        at[n].aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        at[n].colorAttachment = 0;
        std::memcpy(at[n].clearValue.color.float32, st.clear_color, 16);
        ++n;
    }
    if (depth && d) {
        at[n].aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
        at[n].colorAttachment = 0;
        at[n].clearValue.depthStencil = {st.clear_depth, 0};
        ++n;
    }
    VkClearRect cr{r, 0, 1};
    if (n) vkCmdClearAttachments(cur().cmd, n, at, 1, &cr);
    if (color && some && !all) {
        // some channels only: drawn, with the colour mask
        State keep = st;
        st.blend = st.logic = st.depth_test = st.cull = false;
        st.vp[0] = 0; st.vp[1] = 0; st.vp[2] = (float)pass_w; st.vp[3] = (float)pass_h;
        GLuint vao = vao_bound;
        vao_bound = 0;
        Program& p = programs[internal_clear_prog];
        std::memcpy(p.pc[0], st.clear_color, 16);
        if (prepare(internal_clear_prog, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, false)) vkCmdDraw(cur().cmd, 3, 1, 0, 0);
        vao_bound = vao;
        st = keep;
    }
}

void APIENTRY v_DrawArrays(GLenum m, GLint first, GLsizei n) {
    if (n <= 0 || !prepare(prog_bound, topology(m), false)) return;
    vkCmdDraw(cur().cmd, (uint32_t)n, 1, (uint32_t)first, 0);
}
void APIENTRY v_MultiDrawArrays(GLenum m, const GLint* first, const GLsizei* count, GLsizei n) {
    if (n <= 0 || !prepare(prog_bound, topology(m), false)) return;
    VkCommandBuffer cb = cur().cmd;
    if (contiguous(m, first, count, n)) {
        uint32_t all = 0;
        for (GLsizei i = 0; i < n; ++i) all += (uint32_t)count[i];
        vkCmdDraw(cb, all, 1, (uint32_t)first[0], 0);
        return;
    }
    for (GLsizei i = 0; i < n; ++i)
        if (count[i] > 0) vkCmdDraw(cb, (uint32_t)count[i], 1, (uint32_t)first[i], 0);
}
// indices are the quads' (video.cpp): always from the start of the index buffer
void APIENTRY v_DrawElementsBaseVertex(GLenum m, GLsizei n, GLenum, const void* at, GLint base) {
    if (n <= 0 || !prepare(prog_bound, topology(m), true)) return;
    vkCmdDrawIndexed(cur().cmd, (uint32_t)n, 1, (uint32_t)((uintptr_t)at / 4), base, 0);
}
void APIENTRY v_MultiDrawElementsBaseVertex(GLenum m, const GLsizei* count, GLenum, const void* const* at, GLsizei n, const GLint* base) {
    if (n <= 0 || !prepare(prog_bound, topology(m), true)) return;
    VkCommandBuffer cb = cur().cmd;
    // quads one after another: their indices go on (four vertices, six indices each)
    bool joined = true;
    for (GLsizei i = 1; i < n && joined; ++i)
        joined = at[i] == at[0] && count[i - 1] % 6 == 0 && base[i] == base[i - 1] + count[i - 1] / 6 * 4;
    if (joined && !at[0]) {
        uint32_t all = 0;
        for (GLsizei i = 0; i < n; ++i) all += (uint32_t)count[i];
        auto va = vaos.find(vao_bound);
        size_t have = va == vaos.end() ? 0 : buffers[va->second.elements].size / 4;
        if (all <= have) { vkCmdDrawIndexed(cb, all, 1, 0, base[0], 0); return; }
    }
    for (GLsizei i = 0; i < n; ++i)
        if (count[i] > 0) vkCmdDrawIndexed(cb, (uint32_t)count[i], 1, (uint32_t)((uintptr_t)at[i] / 4), base[i], 0);
}

// shaders and programs
GLuint APIENTRY v_CreateShader(GLenum type) {
    GLuint n = next_name++;
    auto s = std::make_shared<Shader>();
    s->type = type;
    shaders.emplace(n, s);
    return n;
}
void APIENTRY v_ShaderSource(GLuint sh, GLsizei count, const GLchar* const* str, const GLint* len) {
    auto& s = shaders[sh];
    s->src.clear();
    for (GLsizei i = 0; i < count; ++i) s->src += len && len[i] >= 0 ? std::string(str[i], (size_t)len[i]) : std::string(str[i]);
}
void APIENTRY v_CompileShader(GLuint sh) {
    auto it = shaders.find(sh);
    if (it == shaders.end()) return;
    std::lock_guard<std::mutex> lk(job_mx);
    jobs.push_back(it->second);
    job_cv.notify_one();
}
void APIENTRY v_GetShaderiv(GLuint sh, GLenum what, GLint* v) {
    auto it = shaders.find(sh);
    *v = 0;
    if (it == shaders.end()) return;
    if (what == GL_COMPILE_STATUS) { finish(it->second); *v = it->second->ok; }
}
void APIENTRY v_GetShaderInfoLog(GLuint sh, GLsizei size, GLsizei* len, GLchar* log) {
    auto it = shaders.find(sh);
    std::string t = it == shaders.end() ? "" : it->second->log;
    if (size > 0) { std::snprintf(log, (size_t)size, "%s", t.c_str()); if (len) *len = (GLsizei)std::strlen(log); }
}
void APIENTRY v_DeleteShader(GLuint sh) { shaders.erase(sh); }
GLuint APIENTRY v_CreateProgram() {
    GLuint n = next_name++;
    programs[n].id = next_program_id++;
    return n;
}
void APIENTRY v_AttachShader(GLuint p, GLuint sh) {
    auto it = shaders.find(sh);
    if (it == shaders.end()) return;
    (it->second->type == GL_VERTEX_SHADER ? programs[p].vs : programs[p].fs) = it->second;
}
void APIENTRY v_LinkProgram(GLuint) {}
void APIENTRY v_ProgramParameteri(GLuint, GLenum, GLint) {}
constexpr GLenum BINARY_FORMAT = 0x564B4731;          // "VKG1": SPIR-V for this layer

void APIENTRY v_GetProgramiv(GLuint pn, GLenum what, GLint* v) {
    auto it = programs.find(pn);
    *v = 0;
    if (it == programs.end()) return;
    Program& p = it->second;
    if (what == GL_COMPLETION_STATUS_KHR) {
        *v = p.linked || ((!p.vs || p.vs->state.load() == 2) && (!p.fs || p.fs->state.load() == 2));
    } else if (what == GL_LINK_STATUS) {
        link_done(p);
        *v = p.ok;
    } else if (what == GL_PROGRAM_BINARY_LENGTH) {
        link_done(p);
        size_t n = 12 + 4 * (p.vs_spv.size() + p.fs_spv.size());
        for (auto& u : p.uniforms) n += u.size() + 1;
        *v = p.ok ? (GLint)n : 0;
    }
}
void APIENTRY v_GetProgramInfoLog(GLuint pn, GLsizei size, GLsizei* len, GLchar* log) {
    std::string t = programs.count(pn) ? programs[pn].log : "";
    if (size > 0) { std::snprintf(log, (size_t)size, "%s", t.c_str()); if (len) *len = (GLsizei)std::strlen(log); }
}
void APIENTRY v_DeleteProgram(GLuint pn) {
    auto it = programs.find(pn);
    if (it == programs.end()) return;
    VkShaderModule a = it->second.vsm, b = it->second.fsm;
    if (a) vkDestroyShaderModule(dev, a, nullptr);
    if (b) vkDestroyShaderModule(dev, b, nullptr);
    programs.erase(it);
}
void APIENTRY v_GetProgramBinary(GLuint pn, GLsizei size, GLsizei* len, GLenum* fmt, void* out) {
    Program& p = programs[pn];
    std::vector<uint8_t> d;
    auto u32 = [&](uint32_t x) { d.insert(d.end(), (uint8_t*)&x, (uint8_t*)&x + 4); };
    u32((uint32_t)p.vs_spv.size());
    u32((uint32_t)p.fs_spv.size());
    u32((uint32_t)p.uniforms.size());
    d.insert(d.end(), (uint8_t*)p.vs_spv.data(), (uint8_t*)(p.vs_spv.data() + p.vs_spv.size()));
    d.insert(d.end(), (uint8_t*)p.fs_spv.data(), (uint8_t*)(p.fs_spv.data() + p.fs_spv.size()));
    for (auto& u : p.uniforms) d.insert(d.end(), u.c_str(), u.c_str() + u.size() + 1);
    size_t n = std::min(d.size(), (size_t)size);
    std::memcpy(out, d.data(), n);
    if (len) *len = (GLsizei)n;
    *fmt = BINARY_FORMAT;
}
void APIENTRY v_ProgramBinary(GLuint pn, GLenum fmt, const void* data, GLsizei size) {
    Program& p = programs[pn];
    p.linked = true;
    p.ok = false;
    const uint8_t* d = (const uint8_t*)data;
    if (fmt != BINARY_FORMAT || size < 12) return;
    uint32_t nv, nf, nu;
    std::memcpy(&nv, d, 4); std::memcpy(&nf, d + 4, 4); std::memcpy(&nu, d + 8, 4);
    if (12 + 4 * ((size_t)nv + nf) > (size_t)size || !nv || !nf) return;
    p.vs_spv.assign((const uint32_t*)(d + 12), (const uint32_t*)(d + 12) + nv);
    p.fs_spv.resize(nf);
    std::memcpy(p.fs_spv.data(), d + 12 + 4 * (size_t)nv, 4 * (size_t)nf);
    const char* s = (const char*)d + 12 + 4 * ((size_t)nv + nf);
    const char* end = (const char*)d + size;
    for (uint32_t i = 0; i < nu && s < end; ++i) { p.uniforms.emplace_back(s); s += p.uniforms.back().size() + 1; }
    if (p.vs_spv[0] != 0x07230203 || p.fs_spv[0] != 0x07230203) return;   // SPIR-V's magic number
    p.vsm = module(p.vs_spv);
    p.fsm = module(p.fs_spv);
    p.ok = true;
}
void APIENTRY v_UseProgram(GLuint p) { prog_bound = p; }
GLint APIENTRY v_GetUniformLocation(GLuint pn, const GLchar* name) {
    Program& p = programs[pn];
    link_done(p);
    for (size_t i = 0; i < p.uniforms.size(); ++i) if (p.uniforms[i] == name) return (GLint)i;
    return -1;
}
void APIENTRY v_ProgramUniform1i(GLuint pn, GLint loc, GLint x) { if (loc >= 0 && loc < 8) programs[pn].pc[loc][0] = x; }
void APIENTRY v_ProgramUniform4i(GLuint pn, GLint loc, GLint x, GLint y, GLint z, GLint w) {
    if (loc < 0 || loc >= 8) return;
    int32_t* v = programs[pn].pc[loc];
    v[0] = x; v[1] = y; v[2] = z; v[3] = w;
}

// buffers
void APIENTRY v_CreateBuffers(GLsizei n, GLuint* b) { for (GLsizei i = 0; i < n; ++i) { b[i] = next_name++; buffers[b[i]]; } }
void APIENTRY v_NamedBufferStorage(GLuint name, GLsizeiptr size, const void* data, GLbitfield flags) {
    Buffer& b = buffers[name];
    b.size = (size_t)size;
    if (flags & GL_DYNAMIC_STORAGE_BIT) {             // a uniform block
        b.data.assign((size_t)size, 0);
        if (data) std::memcpy(b.data.data(), data, (size_t)size);
        return;
    }
    int host = (flags & GL_MAP_PERSISTENT_BIT) ? 1 : 0;
    b.buf = make_buffer((VkDeviceSize)size, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT |
                                                VK_BUFFER_USAGE_TRANSFER_DST_BIT, host, b.mem);
    if (data) {
        if (b.mem.map) std::memcpy(b.mem.map, data, (size_t)size);
        else {                                         // through the staging ring
            Alloc a;
            VkBuffer tmp = make_buffer((VkDeviceSize)size, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, 1, a);
            std::memcpy(a.map, data, (size_t)size);
            VkCommandBuffer cb = cur().up;
            VkBufferCopy region{0, 0, (VkDeviceSize)size};
            vkCmdCopyBuffer(cb, tmp, b.buf, 1, &region);
            cur().uploads = true;
            cur().trash.push_back([tmp, a] { vkDestroyBuffer(dev, tmp, nullptr); mem_free(a); });
        }
    }
}
void APIENTRY v_NamedBufferSubData(GLuint name, GLintptr off, GLsizeiptr size, const void* data) {
    Buffer& b = buffers[name];
    if (b.data.empty() || (size_t)(off + size) > b.data.size()) return;
    std::memcpy(b.data.data() + off, data, (size_t)size);
    ++b.version;
}
void APIENTRY v_BindBufferBase(GLenum, GLuint i, GLuint b) { if (i < 3) ubo_bound[i] = b; }
void APIENTRY v_InvalidateBufferData(GLuint) {}
void* APIENTRY v_MapNamedBufferRange(GLuint name, GLintptr off, GLsizeiptr, GLbitfield) {
    Buffer& b = buffers[name];
    return b.mem.map ? b.mem.map + off : nullptr;
}

// sync objects: the batch they were made in
GLsync APIENTRY v_FenceSync(GLenum, GLbitfield) { return reinterpret_cast<GLsync>((uintptr_t)serial); }
GLenum APIENTRY v_ClientWaitSync(GLsync s, GLbitfield, GLuint64) {
    wait_serial((uint64_t)reinterpret_cast<uintptr_t>(s));
    return GL_CONDITION_SATISFIED;
}
void APIENTRY v_DeleteSync(GLsync) {}

// vertex arrays
void APIENTRY v_CreateVertexArrays(GLsizei n, GLuint* a) { for (GLsizei i = 0; i < n; ++i) { a[i] = next_name++; vaos[a[i]]; } }
void APIENTRY v_BindVertexArray(GLuint a) { vao_bound = a; }
void APIENTRY v_VertexArrayVertexBuffer(GLuint a, GLuint, GLuint b, GLintptr, GLsizei stride) { vaos[a].buf = b; vaos[a].stride = stride; }
void APIENTRY v_VertexArrayElementBuffer(GLuint a, GLuint b) { vaos[a].elements = b; }
void APIENTRY v_EnableVertexArrayAttrib(GLuint, GLuint) {}
void APIENTRY v_VertexArrayAttribFormat(GLuint a, GLuint i, GLint n, GLenum t, GLboolean norm, GLuint off) {
    vaos[a].attrs.push_back({i, n, t, (bool)norm, false, off});
}
void APIENTRY v_VertexArrayAttribIFormat(GLuint a, GLuint i, GLint n, GLenum t, GLuint off) {
    vaos[a].attrs.push_back({i, n, t, false, true, off});
}
void APIENTRY v_VertexArrayAttribBinding(GLuint, GLuint, GLuint) {}

// textures
void APIENTRY v_CreateTextures(GLenum, GLsizei n, GLuint* t) { for (GLsizei i = 0; i < n; ++i) { t[i] = next_name++; textures[t[i]]; } }
void APIENTRY v_TextureStorage2D(GLuint t, GLsizei levels, GLenum fmt, GLsizei w, GLsizei h) {
    Texture& tx = textures[t];
    retire(tx.im.release());
    tx.im.reset(make_image(w, h, levels, fmt == GL_DEPTH_COMPONENT32F ? VK_FORMAT_D32_SFLOAT : VK_FORMAT_R8G8B8A8_UNORM));
}
void APIENTRY v_TextureSubImage2D(GLuint t, GLint level, GLint x, GLint y, GLsizei w, GLsizei h, GLenum, GLenum, const void* px) {
    Texture& tx = textures[t];
    Image* im = tx.im.get();
    if (!im || w <= 0 || h <= 0) return;
    if (im->used == serial) {
        // drawn with in this batch already: those draws keep the old picture, the rest get new storage
        Image* fresh = make_image(im->w, im->h, im->levels, im->fmt);
        retire(tx.im.release());
        tx.im.reset(im = fresh);
    }
    size_t n = (size_t)w * h * 4;
    VkBuffer src;
    size_t at = 0;
    if (n <= staging.part / 4) {
        at = staging.take(n, 16);
        src = staging.buf;
        std::memcpy(staging.p + at, px, n);
    } else {                                           // larger than the ring takes: a buffer of its own
        Alloc a;
        src = make_buffer(n, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, 1, a);
        std::memcpy(a.map, px, n);
        cur().trash.push_back([src, a] { vkDestroyBuffer(dev, src, nullptr); mem_free(a); });
    }
    Batch& b = cur();
    if (im->uploaded != serial) {
        barrier(b.up, im, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        im->uploaded = serial;
        uploaded_now.push_back(im);
    }
    VkBufferImageCopy c{};
    c.bufferOffset = at;
    c.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, (uint32_t)level, 0, 1};
    c.imageOffset = {x, y, 0};
    c.imageExtent = {(uint32_t)w, (uint32_t)h, 1};
    vkCmdCopyBufferToImage(b.up, src, im->img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &c);
    b.uploads = true;
    im->layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;   // where it is when the drawing starts (submit)
}
void APIENTRY v_TextureParameteri(GLuint t, GLenum p, GLint v) {
    Texture& tx = textures[t];
    if (p == GL_TEXTURE_MIN_FILTER) tx.min_filter = v;
    if (p == GL_TEXTURE_MAG_FILTER) tx.mag_filter = v;
}
void APIENTRY v_BindTextureUnit(GLuint u, GLuint t) { if (u < 16) unit_tex[u] = t; }
void APIENTRY v_DeleteTextures(GLsizei n, const GLuint* t) {
    for (GLsizei i = 0; i < n; ++i) {
        auto it = textures.find(t[i]);
        if (it == textures.end()) continue;
        retire(it->second.im.release());
        textures.erase(it);
    }
}

// samplers
void APIENTRY v_CreateSamplers(GLsizei n, GLuint* s) { for (GLsizei i = 0; i < n; ++i) { s[i] = next_name++; samplers[s[i]]; } }
void APIENTRY v_SamplerParameteri(GLuint s, GLenum p, GLint v) {
    SamplerState& x = samplers[s];
    if (p == GL_TEXTURE_WRAP_S) x.wrap_s = v;
    else if (p == GL_TEXTURE_WRAP_T) x.wrap_t = v;
    else if (p == GL_TEXTURE_MIN_FILTER) x.min = v;
    else if (p == GL_TEXTURE_MAG_FILTER) x.mag = v;
}
void APIENTRY v_SamplerParameterf(GLuint s, GLenum p, GLfloat v) {
    SamplerState& x = samplers[s];
    if (p == 0x84FE) x.aniso = v;                     // GL_TEXTURE_MAX_ANISOTROPY
    else if (p == GL_TEXTURE_LOD_BIAS) x.bias = v;
    else if (p == GL_TEXTURE_MIN_LOD) x.min_lod = v;
    else if (p == GL_TEXTURE_MAX_LOD) x.max_lod = v;
}
void APIENTRY v_BindSampler(GLuint u, GLuint s) { if (u < 16) unit_sampler[u] = s; }

// framebuffers
void APIENTRY v_CreateFramebuffers(GLsizei n, GLuint* f) { for (GLsizei i = 0; i < n; ++i) { f[i] = next_name++; fbos[f[i]]; } }
void APIENTRY v_NamedFramebufferTexture(GLuint f, GLenum at, GLuint t, GLint) {
    if (in_pass && pass_fb == f) end_pass();
    (at == GL_DEPTH_ATTACHMENT ? fbos[f].depth : fbos[f].color) = t;
}
void APIENTRY v_BindFramebuffer(GLenum target, GLuint f) {
    if (target != GL_READ_FRAMEBUFFER) draw_fb = f;
    if (target != GL_DRAW_FRAMEBUFFER) read_fb = f;
}
GLenum APIENTRY v_CheckNamedFramebufferStatus(GLuint f, GLenum) {
    Image *c, *d;
    fb_images(f, c, d);
    return c ? GL_FRAMEBUFFER_COMPLETE : GL_FRAMEBUFFER_INCOMPLETE_MISSING_ATTACHMENT;
}
void APIENTRY v_BlitNamedFramebuffer(GLuint from, GLuint to, GLint sx0, GLint sy0, GLint sx1, GLint sy1, GLint dx0, GLint dy0,
                                     GLint dx1, GLint dy1, GLbitfield, GLenum filter) {
    end_pass();
    Image *s, *sd, *d, *dd;
    fb_images(from, s, sd);
    fb_images(to, d, dd);
    if (!s || !d || s == d) return;
    VkCommandBuffer cb = cur().cmd;
    barrier(cb, s, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    barrier(cb, d, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    s->used = d->used = serial;
    auto clip = [](int v, int hi) { return std::clamp(v, 0, hi); };
    if (from == 0) { sy0 = s->h - sy0; sy1 = s->h - sy1; }
    if (to == 0) { dy0 = d->h - dy0; dy1 = d->h - dy1; }
    VkImageBlit b{};
    b.srcSubresource = b.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    b.srcOffsets[0] = {clip(sx0, s->w), clip(sy0, s->h), 0};
    b.srcOffsets[1] = {clip(sx1, s->w), clip(sy1, s->h), 1};
    b.dstOffsets[0] = {clip(dx0, d->w), clip(dy0, d->h), 0};
    b.dstOffsets[1] = {clip(dx1, d->w), clip(dy1, d->h), 1};
    if (b.srcOffsets[0].x == b.srcOffsets[1].x || b.srcOffsets[0].y == b.srcOffsets[1].y ||
        b.dstOffsets[0].x == b.dstOffsets[1].x || b.dstOffsets[0].y == b.dstOffsets[1].y) return;
    vkCmdBlitImage(cb, s->img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, d->img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &b,
                   filter == GL_LINEAR ? VK_FILTER_LINEAR : VK_FILTER_NEAREST);
    stamp(ST_BLIT);
}

// reading back: everything so far drawn, then copied out
void read_image(Image* im, int x, int y, int w, int h, bool depth, void* out) {
    if (!im || w <= 0 || h <= 0) return;
    end_pass();
    VkCommandBuffer cb = cur().cmd;
    size_t n = (size_t)w * h * 4;
    Alloc a;
    VkBuffer buf = make_buffer(n, VK_BUFFER_USAGE_TRANSFER_DST_BIT, 2, a);
    barrier(cb, im, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    im->used = serial;
    VkBufferImageCopy c{};
    c.imageSubresource = {(VkImageAspectFlags)(depth ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT), 0, 0, 1};
    c.imageOffset = {x, y, 0};
    c.imageExtent = {(uint32_t)w, (uint32_t)h, 1};
    vkCmdCopyImageToBuffer(cb, im->img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, buf, 1, &c);
    VkMemoryBarrier mb{VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT};
    vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &mb, 0, nullptr, 0, nullptr);
    stamp(ST_READ);
    uint64_t s = serial;
    ++vperf.reads;
    submit();
    wait_serial(s);
    bool bgr = im->fmt == VK_FORMAT_B8G8R8A8_UNORM;
    std::memcpy(out, a.map, n);
    if (bgr)
        for (size_t i = 0; i < n; i += 4) std::swap(((uint8_t*)out)[i], ((uint8_t*)out)[i + 2]);
    vkDestroyBuffer(dev, buf, nullptr);
    mem_free(a);
}
void APIENTRY v_ReadPixels(GLint x, GLint y, GLsizei w, GLsizei h, GLenum f, GLenum, void* p) {
    Image *c, *d;
    if (read_fb == 0 && !pre_rotate && !swap_can_read) { std::memset(p, 0, (size_t)w * h * 4); return; }
    fb_images(read_fb, c, d);
    bool depth = f == GL_DEPTH_COMPONENT;
    Image* im = depth ? d : c;
    if (!im) { std::memset(p, 0, (size_t)w * h * 4); return; }
    if (read_fb == 0) {                               // OpenGL's rows from the bottom
        read_image(im, x, im->h - y - h, w, h, false, p);
        std::vector<uint8_t> row((size_t)w * 4);
        for (int r = 0; r < h / 2; ++r) {
            uint8_t* a = (uint8_t*)p + (size_t)r * w * 4;
            uint8_t* b = (uint8_t*)p + (size_t)(h - 1 - r) * w * 4;
            std::memcpy(row.data(), a, row.size()); std::memcpy(a, b, row.size()); std::memcpy(b, row.data(), row.size());
        }
        return;
    }
    read_image(im, x, y, w, h, depth, p);
}
void APIENTRY v_GetTextureImage(GLuint t, GLint level, GLenum, GLenum, GLsizei, void* p) {
    Image* im = tex_image(t);
    if (!im || level) return;
    read_image(im, 0, 0, im->w, im->h, im->depth, p);
}

const char* CLEAR_VS = "#version 450 core\nvoid main() {\n    vec2 p = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2);\n"
                       "    gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);\n}\n";
const char* CLEAR_FS = "#version 450 core\nuniform vec4 u_color;\nout vec4 o;\nvoid main() { o = u_color; }\n";
// framebuffer 0's image into the swapchain's, turned (u_info: 1 / size, the turn)
const char* TURN_FS = "#version 450 core\nlayout(binding = 0) uniform sampler2D s0;\nuniform vec4 u_info;\nout vec4 o;\n"
                      "void main() {\n    vec2 uv = gl_FragCoord.xy * u_info.xy;\n    int m = int(u_info.z + 0.5);\n"
                      "    vec2 src = m == 1 ? vec2(uv.y, 1.0 - uv.x) : m == 2 ? vec2(1.0 - uv.x, 1.0 - uv.y) : m == 3 ? vec2(1.0 - uv.y, uv.x) : uv;\n"
                      "    o = texture(s0, src);\n}\n";
uint32_t internal_turn_prog = 0;

void turn_into_swapchain() {
    auto t = textures.find(win_tex);
    if (t == textures.end() || !t->second.im || swap_index == UINT32_MAX) return;
    State keep = st;
    GLuint vao = vao_bound, fb = draw_fb, u0 = unit_tex[0], s0 = unit_sampler[0];
    st.blend = st.logic = st.depth_test = st.cull = st.scissor = false;
    for (bool& m : st.mask) m = true;
    st.vp[0] = 0; st.vp[1] = 0; st.vp[2] = (float)swap_ext.width; st.vp[3] = (float)swap_ext.height;
    draw_fb = FB_SWAP;
    vao_bound = 0;
    unit_tex[0] = win_tex;
    unit_sampler[0] = 0;
    Program& p = programs[internal_turn_prog];
    float info[4] = {1.0f / (float)swap_ext.width, 1.0f / (float)swap_ext.height, (float)rot_mode, 0};
    std::memcpy(p.pc[0], info, 16);
    if (prepare(internal_turn_prog, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, false)) vkCmdDraw(cur().cmd, 3, 1, 0, 0);
    end_pass();
    st = keep;
    draw_fb = fb; vao_bound = vao; unit_tex[0] = u0; unit_sampler[0] = s0;
}

// ---- the pipeline cache on disk -------------------------------------------------------------------------------------------
std::string pipe_cache_path() { return cache_dir.empty() ? "" : cache_dir + "/vulkan-pipelines.bin"; }
void save_pipeline_cache(bool force) {
    static auto last = std::chrono::steady_clock::now();
    if (pipe_cache_path().empty() || pipes_saved == pipelines.size() + 1) return;
    auto now = std::chrono::steady_clock::now();
    if (!force && now - last < std::chrono::seconds(20)) return;
    last = now;
    size_t n = 0;
    if (vkGetPipelineCacheData(dev, pipe_cache, &n, nullptr) != VK_SUCCESS || !n) return;
    std::vector<uint8_t> d(n);
    if (vkGetPipelineCacheData(dev, pipe_cache, &n, d.data()) != VK_SUCCESS) return;
    std::error_code ec;
    std::filesystem::create_directories(cache_dir, ec);
    std::string tmp = pipe_cache_path() + ".new";
    if (FILE* f = std::fopen(tmp.c_str(), "wb")) {
        bool ok = std::fwrite(d.data(), 1, n, f) == n;
        ok = std::fclose(f) == 0 && ok;
        if (ok) std::filesystem::rename(tmp, pipe_cache_path(), ec);
    }
    pipes_saved = pipelines.size() + 1;
}

// ---- starting -----------------------------------------------------------------------------------------------------------------
bool pick_device(const std::string& want_gpu) {
    uint32_t n = 0;
    vkEnumeratePhysicalDevices(inst, &n, nullptr);
    std::vector<VkPhysicalDevice> all(n);
    vkEnumeratePhysicalDevices(inst, &n, all.data());
    int best = -1, best_score = -1;
    const char* pick = std::getenv("WIIKIT_VK_GPU");
    for (uint32_t i = 0; i < n; ++i) {
        VkPhysicalDeviceProperties p;
        vkGetPhysicalDeviceProperties(all[i], &p);
        uint32_t qn = 0;
        vkGetPhysicalDeviceQueueFamilyProperties(all[i], &qn, nullptr);
        std::vector<VkQueueFamilyProperties> qs(qn);
        vkGetPhysicalDeviceQueueFamilyProperties(all[i], &qn, qs.data());
        int fam = -1;
        for (uint32_t q = 0; q < qn && fam < 0; ++q) {
            VkBool32 present = VK_FALSE;
            vkGetPhysicalDeviceSurfaceSupportKHR(all[i], q, surface, &present);
            if ((qs[q].queueFlags & VK_QUEUE_GRAPHICS_BIT) && present) fam = (int)q;
        }
        rt_log("vulkan: graphics card %u: %s%s", i, p.deviceName, fam < 0 ? " (cannot draw to the window)" : "");
        if (fam < 0) continue;
        int score = 1;
        bool nvidia = p.vendorID == 0x10DE;
        if (want_gpu == "nvidia") score += nvidia ? 4 : 0;
        else if (want_gpu == "default") score += p.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU ? 4 : 0;
        if (p.deviceType == VK_PHYSICAL_DEVICE_TYPE_CPU) score = 0;   // a software renderer: only if nothing else
        if (pick) score = (std::atoi(pick) == (int)i) ? 100 : 0;
        if (score > best_score) { best = (int)i; best_score = score; qfamily = (uint32_t)fam; }
    }
    if (best < 0) return false;
    phys = all[(size_t)best];
    return true;
}

template <class T> bool load_instance(T& f, const char* name) {
    f = reinterpret_cast<T>(vkGetInstanceProcAddr_(inst, name));
    return f != nullptr;
}

}  // namespace

// Sets up Vulkan on the window (made with SDL_WINDOW_VULKAN) and puts this file's functions in
// the renderer's OpenGL pointers. False, with the reason logged: the renderer uses OpenGL.
bool vkgl_install(SDL_Window* window, const std::string& shader_cache, const std::string& want_gpu) {
    win = window;
    cache_dir = shader_cache;
#ifdef WIIKIT_ADRENOTOOLS
    // the app's driver setting (GameActivity): a folder in the app's own storage holding the
    // driver's library, and the folder of the app's libraries, where adrenotools' hooks are
    const char* ddir = std::getenv("WIIKIT_VK_DRIVER_DIR");
    const char* dname = std::getenv("WIIKIT_VK_DRIVER_NAME");
    const char* hooks = std::getenv("WIIKIT_VK_HOOK_DIR");
    if (ddir && *ddir && dname && *dname && hooks && *hooks) {
        void* lib = adrenotools_open_libvulkan(RTLD_NOW, ADRENOTOOLS_DRIVER_CUSTOM, nullptr, hooks, ddir, dname, nullptr, nullptr);
        void* gipa = lib ? dlsym(lib, "vkGetInstanceProcAddr") : nullptr;
        if (gipa) {
            vkGetInstanceProcAddr_ = reinterpret_cast<PFN_vkGetInstanceProcAddr>(gipa);
            own_driver = true;
            rt_log("vulkan: the driver %s from %s", dname, ddir);
        } else {
            const char* why = dlerror();
            rt_log("vulkan: the driver %s from %s does not load (%s): the device's own instead", dname, ddir, why ? why : "no reason given");
        }
    }
#endif
    if (!vkGetInstanceProcAddr_)
        vkGetInstanceProcAddr_ = reinterpret_cast<PFN_vkGetInstanceProcAddr>(SDL_Vulkan_GetVkGetInstanceProcAddr());
    if (!vkGetInstanceProcAddr_) { rt_log("vulkan: no Vulkan library: %s", SDL_GetError()); return false; }
    vkCreateInstance_ = reinterpret_cast<PFN_vkCreateInstance>(vkGetInstanceProcAddr_(VK_NULL_HANDLE, "vkCreateInstance"));
    Uint32 next = 0;
    const char* const* sdl_ext = SDL_Vulkan_GetInstanceExtensions(&next);
    if (!sdl_ext) { rt_log("vulkan: %s", SDL_GetError()); return false; }
    std::vector<const char*> ext(sdl_ext, sdl_ext + next);
    VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
    app.pApplicationName = "wiikit";
    app.apiVersion = VK_API_VERSION_1_0;
    VkInstanceCreateInfo ici{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    ici.pApplicationInfo = &app;
    ici.enabledExtensionCount = (uint32_t)ext.size();
    ici.ppEnabledExtensionNames = ext.data();
    const char* layer = "VK_LAYER_KHRONOS_validation";
    if (std::getenv("WIIKIT_VK_VALIDATE")) { ici.enabledLayerCount = 1; ici.ppEnabledLayerNames = &layer; }
    if (!vkCreateInstance_ || vkCreateInstance_(&ici, nullptr, &inst) != VK_SUCCESS) { rt_log("vulkan: no instance"); return false; }
    bool ok = true;
#define VK_LOAD(n) ok = load_instance(n, #n) && ok;
    VK_INSTANCE_FUNCS(VK_LOAD)
#undef VK_LOAD
    if (!ok) { rt_log("vulkan: functions missing"); return false; }
    if (!create_surface()) { rt_log("vulkan: no surface: %s", SDL_GetError()); return false; }
    if (!pick_device(want_gpu)) { rt_log("vulkan: no graphics card can draw to the window"); return false; }
    vkGetPhysicalDeviceProperties(phys, &props);
    vkGetPhysicalDeviceMemoryProperties(phys, &memprops);
    VkPhysicalDeviceFeatures has;
    vkGetPhysicalDeviceFeatures(phys, &has);
    // WIIKIT_VK_NO_DUAL=1, WIIKIT_VK_NO_LOGIC=1: as on a device without them (to compare)
    feats.dualSrcBlend = has.dualSrcBlend && !std::getenv("WIIKIT_VK_NO_DUAL");
    feats.logicOp = has.logicOp && !std::getenv("WIIKIT_VK_NO_LOGIC");
    feats.samplerAnisotropy = has.samplerAnisotropy;
    // WIIKIT_VK_NO_DEPTH_CLAMP=1: depth past the planes clipped by Vulkan itself, as before (to compare)
    feats.depthClamp = has.depthClamp && has.shaderClipDistance && !std::getenv("WIIKIT_VK_NO_DEPTH_CLAMP");
    feats.shaderClipDistance = feats.depthClamp;
    clip_by_hand = feats.depthClamp;
    dual_source = feats.dualSrcBlend;
    VkFormatProperties fp;
    vkGetPhysicalDeviceFormatProperties(phys, VK_FORMAT_D32_SFLOAT, &fp);
    if (!(fp.optimalTilingFeatures & VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT) ||
        !(fp.optimalTilingFeatures & VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT)) {
        rt_log("vulkan: the card cannot draw to and read a 32-bit depth buffer");
        return false;
    }
    float prio = 1;
    VkDeviceQueueCreateInfo qi{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
    qi.queueFamilyIndex = qfamily;
    qi.queueCount = 1;
    qi.pQueuePriorities = &prio;
    const char* dext[] = {VK_KHR_SWAPCHAIN_EXTENSION_NAME};
    VkDeviceCreateInfo dci{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
    dci.queueCreateInfoCount = 1;
    dci.pQueueCreateInfos = &qi;
    dci.enabledExtensionCount = 1;
    dci.ppEnabledExtensionNames = dext;
    dci.pEnabledFeatures = &feats;
    if (vkCreateDevice(phys, &dci, nullptr, &dev) != VK_SUCCESS) { rt_log("vulkan: no device"); return false; }
#define VK_LOAD(n) n = reinterpret_cast<PFN_##n>(vkGetDeviceProcAddr(dev, #n)); ok = n && ok;
    VK_DEVICE_FUNCS(VK_LOAD)
#undef VK_LOAD
    if (!ok) { rt_log("vulkan: device functions missing"); return false; }
    vkGetDeviceQueue(dev, qfamily, 0, &queue);
    char ver[96];
    std::snprintf(ver, sizeof ver, "Vulkan %u.%u.%u, driver %08x", VK_VERSION_MAJOR(props.apiVersion), VK_VERSION_MINOR(props.apiVersion),
                  VK_VERSION_PATCH(props.apiVersion), props.driverVersion);
    renderer_name = std::string(props.deviceName) + " (Vulkan)";
    version_name = ver;
    rt_log("vulkan: %s; dual-source blending %s, logic ops %s%s", props.deviceName, dual_source ? "yes" : "no", feats.logicOp ? "yes" : "no (blends)",
           feats.depthClamp ? ", depth clamped (planes in the shader)" : ", no depth clamp");

    gpu_stamps = std::getenv("WIIKIT_PERF") && !std::getenv("WIIKIT_VK_NO_STAMPS") && props.limits.timestampComputeAndGraphics &&
                 props.limits.timestampPeriod > 0;
    for (Batch& b : batches) {
        VkCommandPoolCreateInfo pci{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
        pci.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;
        pci.queueFamilyIndex = qfamily;
        check(vkCreateCommandPool(dev, &pci, nullptr, &b.pool), "vkCreateCommandPool");
        VkCommandBufferAllocateInfo ai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        ai.commandPool = b.pool;
        ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        ai.commandBufferCount = 2;
        VkCommandBuffer cbs[2];
        check(vkAllocateCommandBuffers(dev, &ai, cbs), "vkAllocateCommandBuffers");
        b.up = cbs[0];
        b.cmd = cbs[1];
        VkFenceCreateInfo fi{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        check(vkCreateFence(dev, &fi, nullptr, &b.fence), "vkCreateFence");
        VkSemaphoreCreateInfo si{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
        check(vkCreateSemaphore(dev, &si, nullptr, &b.acquired), "vkCreateSemaphore");
        if (gpu_stamps) {
            VkQueryPoolCreateInfo qi{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
            qi.queryType = VK_QUERY_TYPE_TIMESTAMP;
            qi.queryCount = 256;
            if (vkCreateQueryPool(dev, &qi, nullptr, &b.stamps) != VK_SUCCESS) b.stamps = VK_NULL_HANDLE;
        }
    }
    // a batch that fills its part is submitted early (a 7 KB XF block a draw: some 4 500 draws)
    uniforms.init(32u << 20, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT | (ssbo_mask ? VK_BUFFER_USAGE_STORAGE_BUFFER_BIT : 0));
    staging.init(16u << 20, VK_BUFFER_USAGE_TRANSFER_SRC_BIT);

    // set 0: the three uniform blocks (XF, PS, BP), at dynamic offsets in the ring; set 1: eight textures
    VkDescriptorSetLayoutBinding b0[3], b1[8];
    for (uint32_t i = 0; i < 3; ++i)
        b0[i] = {i, ssbo(i) ? VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC : VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 1,
                 VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
    for (uint32_t i = 0; i < 8; ++i)                     // s0..s7, one binding each
        b1[i] = {i, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
    VkDescriptorSetLayoutCreateInfo lci{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    lci.bindingCount = 3;
    lci.pBindings = b0;
    check(vkCreateDescriptorSetLayout(dev, &lci, nullptr, &set_layout[0]), "set layout");
    lci.bindingCount = 8;
    lci.pBindings = b1;
    check(vkCreateDescriptorSetLayout(dev, &lci, nullptr, &set_layout[1]), "set layout");
    VkPushConstantRange pcr{VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, 128};
    VkPipelineLayoutCreateInfo pli{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    pli.setLayoutCount = 2;
    pli.pSetLayouts = set_layout;
    pli.pushConstantRangeCount = 1;
    pli.pPushConstantRanges = &pcr;
    check(vkCreatePipelineLayout(dev, &pli, nullptr, &pipe_layout), "pipeline layout");
    VkDescriptorPoolSize ps[2] = {{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 3}, {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC, 3}};
    VkDescriptorPoolCreateInfo dpi{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    dpi.maxSets = 1;
    dpi.poolSizeCount = 2;
    dpi.pPoolSizes = ps;
    check(vkCreateDescriptorPool(dev, &dpi, nullptr, &set0_pool), "descriptor pool");
    VkDescriptorSetAllocateInfo dai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    dai.descriptorPool = set0_pool;
    dai.descriptorSetCount = 1;
    dai.pSetLayouts = &set_layout[0];
    check(vkAllocateDescriptorSets(dev, &dai, &set0), "descriptor set");
    // binding 1 (the PS block) is smaller than 1024 bytes: its range is the block's
    VkDescriptorBufferInfo bis[3];
    VkWriteDescriptorSet ws[3];
    for (uint32_t i = 0; i < 3; ++i) {
        bis[i] = {uniforms.buf, 0, UBO_RANGE[i]};
        ws[i] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, set0, i, 0, 1,
                 ssbo(i) ? VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC : VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, nullptr, &bis[i], nullptr};
    }
    vkUpdateDescriptorSets(dev, 3, ws, 0, nullptr);

    // the pipeline cache from the last run
    std::vector<uint8_t> saved;
    if (FILE* f = pipe_cache_path().empty() ? nullptr : std::fopen(pipe_cache_path().c_str(), "rb")) {
        uint8_t buf[65536];
        for (size_t k; (k = std::fread(buf, 1, sizeof buf, f)) > 0;) saved.insert(saved.end(), buf, buf + k);
        std::fclose(f);
    }
    VkPipelineCacheCreateInfo pcci{VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO};
    pcci.initialDataSize = saved.size();
    pcci.pInitialData = saved.empty() ? nullptr : saved.data();
    if (vkCreatePipelineCache(dev, &pcci, nullptr, &pipe_cache) != VK_SUCCESS) {
        pcci.initialDataSize = 0;
        pcci.pInitialData = nullptr;
        check(vkCreatePipelineCache(dev, &pcci, nullptr, &pipe_cache), "pipeline cache");
    }
    if (!saved.empty()) rt_log("vulkan: pipeline cache: %zu KB from the last run", saved.size() / 1024);

    glslang::InitializeProcess();
    int nthreads = std::clamp((int)std::thread::hardware_concurrency() - 2, 1, 6);
    for (int i = 0; i < nthreads; ++i) std::thread(worker).detach();

    begin_batch();
    make_swapchain();
    if (!swapchain) { rt_log("vulkan: no swapchain for the window"); return false; }
    SDL_AddEventWatch(on_event, nullptr);
    dummy.reset(make_image(1, 1, 1, VK_FORMAT_R8G8B8A8_UNORM));
    {
        const uint8_t black[4] = {0, 0, 0, 255};
        size_t at = staging.take(4, 16);
        std::memcpy(staging.p + at, black, 4);
        barrier(cur().up, dummy.get(), VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        VkBufferImageCopy c{};
        c.bufferOffset = at;
        c.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        c.imageExtent = {1, 1, 1};
        vkCmdCopyBufferToImage(cur().up, staging.buf, dummy->img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &c);
        cur().uploads = true;
        uploaded_now.push_back(dummy.get());
        dummy->layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    }

    // the program that clears some channels only
    GLuint vs = v_CreateShader(GL_VERTEX_SHADER), fs = v_CreateShader(GL_FRAGMENT_SHADER);
    const char* a = CLEAR_VS;
    const char* b = CLEAR_FS;
    v_ShaderSource(vs, 1, &a, nullptr);
    v_ShaderSource(fs, 1, &b, nullptr);
    v_CompileShader(vs);
    v_CompileShader(fs);
    internal_clear_prog = v_CreateProgram();
    v_AttachShader(internal_clear_prog, vs);
    v_AttachShader(internal_clear_prog, fs);
    GLint linked = 0;
    v_GetProgramiv(internal_clear_prog, GL_LINK_STATUS, &linked);
    if (!linked) { rt_log("vulkan: the clearing program does not build: %s", programs[internal_clear_prog].log.c_str()); return false; }
    {
        GLuint tfs = v_CreateShader(GL_FRAGMENT_SHADER);
        const char* c = TURN_FS;
        v_ShaderSource(tfs, 1, &c, nullptr);
        v_CompileShader(tfs);
        internal_turn_prog = v_CreateProgram();
        v_AttachShader(internal_turn_prog, vs);
        v_AttachShader(internal_turn_prog, tfs);
        v_GetProgramiv(internal_turn_prog, GL_LINK_STATUS, &linked);
        if (!linked) { rt_log("vulkan: the turning program does not build: %s", programs[internal_turn_prog].log.c_str()); return false; }
        win_tex = next_name++;
    }
    // the renderer's OpenGL pointers
    glGetError = v_GetError; glGetString = v_GetString; glEnable = v_Enable; glDisable = v_Disable;
    glViewport = v_Viewport; glViewportIndexedf = v_ViewportIndexedf; glScissor = v_Scissor; glClear = v_Clear;
    glClearColor = v_ClearColor; glClearDepth = v_ClearDepth; glColorMask = v_ColorMask; glDepthMask = v_DepthMask;
    glDepthFunc = v_DepthFunc; glBlendFuncSeparate = v_BlendFuncSeparate; glBlendEquation = v_BlendEquation;
    glLogicOp = v_LogicOp; glCullFace = v_CullFace; glFrontFace = v_FrontFace; glPixelStorei = v_PixelStorei;
    glDrawArrays = v_DrawArrays; glDrawElementsBaseVertex = v_DrawElementsBaseVertex; glMultiDrawArrays = v_MultiDrawArrays;
    glMultiDrawElementsBaseVertex = v_MultiDrawElementsBaseVertex; glClipControl = v_ClipControl;
    glDebugMessageCallback = v_DebugMessageCallback; glCreateShader = v_CreateShader; glShaderSource = v_ShaderSource;
    glCompileShader = v_CompileShader; glGetShaderiv = v_GetShaderiv; glGetShaderInfoLog = v_GetShaderInfoLog;
    glDeleteShader = v_DeleteShader; glCreateProgram = v_CreateProgram; glAttachShader = v_AttachShader;
    glLinkProgram = v_LinkProgram; glGetProgramiv = v_GetProgramiv; glGetProgramInfoLog = v_GetProgramInfoLog;
    glProgramParameteri = v_ProgramParameteri; glDeleteProgram = v_DeleteProgram; glGetProgramBinary = v_GetProgramBinary;
    glProgramBinary = v_ProgramBinary; glUseProgram = v_UseProgram; glGetUniformLocation = v_GetUniformLocation;
    glProgramUniform1i = v_ProgramUniform1i; glProgramUniform4i = v_ProgramUniform4i; glCreateBuffers = v_CreateBuffers;
    glNamedBufferStorage = v_NamedBufferStorage; glNamedBufferSubData = v_NamedBufferSubData; glBindBufferBase = v_BindBufferBase;
    glInvalidateBufferData = v_InvalidateBufferData; glMapNamedBufferRange = v_MapNamedBufferRange; glFenceSync = v_FenceSync;
    glClientWaitSync = v_ClientWaitSync; glDeleteSync = v_DeleteSync; glCreateVertexArrays = v_CreateVertexArrays;
    glBindVertexArray = v_BindVertexArray; glVertexArrayVertexBuffer = v_VertexArrayVertexBuffer;
    glVertexArrayElementBuffer = v_VertexArrayElementBuffer; glEnableVertexArrayAttrib = v_EnableVertexArrayAttrib;
    glVertexArrayAttribFormat = v_VertexArrayAttribFormat; glVertexArrayAttribIFormat = v_VertexArrayAttribIFormat;
    glVertexArrayAttribBinding = v_VertexArrayAttribBinding; glCreateTextures = v_CreateTextures;
    glTextureStorage2D = v_TextureStorage2D; glTextureSubImage2D = v_TextureSubImage2D; glTextureParameteri = v_TextureParameteri;
    glBindTextureUnit = v_BindTextureUnit; glDeleteTextures = v_DeleteTextures; glGetTextureImage = v_GetTextureImage;
    glReadPixels = v_ReadPixels; glCreateSamplers = v_CreateSamplers; glSamplerParameteri = v_SamplerParameteri;
    glSamplerParameterf = v_SamplerParameterf; glBindSampler = v_BindSampler; glCreateFramebuffers = v_CreateFramebuffers;
    glNamedFramebufferTexture = v_NamedFramebufferTexture; glBindFramebuffer = v_BindFramebuffer;
    glBlitNamedFramebuffer = v_BlitNamedFramebuffer; glCheckNamedFramebufferStatus = v_CheckNamedFramebufferStatus;

    g_vulkan = true;
    return true;
}

// The picture is done: shown.
void vkgl_swap() {
    // the frame's drawing goes to the GPU first: it need not wait for the screen to hand back a picture,
    // only the turn into that picture does (WIIKIT_VK_ONE_SUBMIT=1: one submission, all of it waiting)
    static const bool one = std::getenv("WIIKIT_VK_ONE_SUBMIT") != nullptr;
    if (pre_rotate && !one && swap_index == UINT32_MAX) submit();
    acquire();
    if (pre_rotate) turn_into_swapchain();
    submit(true);
    ++vperf.frames;
    static const bool tell = std::getenv("WIIKIT_PERF") != nullptr;
    static uint64_t since = now_ns();
    if (tell && now_ns() - since > 1000000000ull) {
        double f = std::max<uint64_t>(1, vperf.frames);
        rt_log("vkperf: a frame: %.1f passes, %.1f submits (%.2f for a full ring, %.2f readbacks), %.2f syncs waited %.1f ms, "
               "batch fences %.1f ms, acquire %.1f ms, present %.1f ms, %.0f barriers",
               vperf.passes / f, vperf.submits / f, vperf.ring_full / f, vperf.reads / f, vperf.sync_waits / f, vperf.sync_ns / f / 1e6,
               vperf.fence_ns / f / 1e6, vperf.acquire_ns / f / 1e6, vperf.present_ns / f / 1e6, vperf.barriers / f);
        if (gpu_stamps) {
            double all = 0;
            for (int k = 1; k < 7; ++k) all += vperf.gpu_ns[k];
            std::string line;
            char part[64];
            for (int k = 1; k < 7; ++k) {
                std::snprintf(part, sizeof part, ", %s %.1f", stamp_names[k], vperf.gpu_ns[k] / f / 1e6);
                line += part;
            }
            rt_log("vkgpu: a frame: %.1f ms busy%s (ms); %.0f draws, %.0f KB of uniform blocks, %.0f pipelines and %.0f texture sets bound%s",
                   all / f / 1e6, line.c_str(), vperf.draws / f, vperf.ubo_bytes / f / 1024, vperf.pipe_binds / f, vperf.set_binds / f,
                   ssbo_mask == 7 ? " (all blocks as storage buffers)" : ssbo_mask ? " (XF as a storage buffer)" : " (uniform blocks)");
        }
        vperf = VkPerf{};
        since = now_ns();
    }
    save_pipeline_cache(false);
}

const char* vkgl_variant() {
    static std::string v;
    v = dual_source ? (clip_by_hand ? "vulkan 2 clamp" : "vulkan 1") : (clip_by_hand ? "vulkan 2 single-source clamp" : "vulkan 1 single-source");
    if (ssbo_mask) v += ssbo_mask == 7 ? " ssbo3" : " ssbo";
    return v.c_str();
}
