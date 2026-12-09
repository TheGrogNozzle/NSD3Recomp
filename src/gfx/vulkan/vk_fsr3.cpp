// AMD FidelityFX FSR 3 (the FSR 3.1 upscaler of AMD's FidelityFX SDK 1.1.4, MIT licence,
// fsr3/LICENSE-FidelityFX-SDK.txt) on the Vulkan renderer. See vk_fsr3.h.
//
// AMD's SDK runs its passes through a backend of its own; here they are run directly. The
// shaders are AMD's GLSL passes unchanged (fsr3/passes, fsr3/ffx), compiled ahead of time with
// the descriptor bindings each one uses (tools/fsr3_shaders.py, fsr3/fsr3_spirv.inc), and the
// order of the passes, their resources and their constants follow AMD's ffx_fsr3upscaler.cpp
// (fsr3upscalerDispatch). Before them our own pass (fsr3/inputs.comp) copies the 3D picture and
// its depth into images of exactly the render size and makes the motion vectors and reactive
// mask, which the game has not got.
//
// Every image stays in the GENERAL layout, with a full barrier between passes, as in
// nvn_vulkan.cpp. The renderer waits for each frame (SubmitAndWait), so descriptor sets and
// constants are simply reused once FrameDone says the GPU has finished.
#include "vk_fsr3.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <map>
#include <string>
#include <vector>

namespace d3fsr3 {
namespace {

enum Kind { kSampled, kStorage, kUniform, kPointSampler, kLinearSampler };
struct Fsr3Binding
{
    uint32_t binding;
    uint32_t kind;
    const char * name;
};
struct Fsr3Program
{
    const char * name;
    const uint32_t * code;
    size_t bytes;
    const Fsr3Binding * bindings;
    int count;
    uint32_t group[3];
};
#include "fsr3/fsr3_spirv.inc"

enum Pass { kInputs, kPrepareInputs, kLumaPyramid, kShadingChangePyramid, kShadingChange, kPrepareReactivity, kLumaInstability,
            kAccumulate, kPasses };
static_assert(sizeof kFsr3Programs / sizeof kFsr3Programs[0] == kPasses, "fsr3_spirv.inc's passes");

#define D3_FSR3_INSTANCE(X) X(vkGetPhysicalDeviceMemoryProperties) X(vkGetPhysicalDeviceProperties) \
    X(vkGetPhysicalDeviceFormatProperties) X(vkGetDeviceProcAddr)
#define D3_FSR3_DEVICE(X)                                                                                         \
    X(vkCreateShaderModule) X(vkDestroyShaderModule) X(vkCreateDescriptorSetLayout) X(vkDestroyDescriptorSetLayout) \
    X(vkCreatePipelineLayout) X(vkDestroyPipelineLayout) X(vkCreateComputePipelines) X(vkDestroyPipeline)         \
    X(vkCreateDescriptorPool) X(vkDestroyDescriptorPool) X(vkResetDescriptorPool) X(vkAllocateDescriptorSets)     \
    X(vkUpdateDescriptorSets) X(vkCreateSampler) X(vkDestroySampler) X(vkCreateImage) X(vkDestroyImage)          \
    X(vkGetImageMemoryRequirements) X(vkAllocateMemory) X(vkFreeMemory) X(vkBindImageMemory) X(vkCreateImageView) \
    X(vkDestroyImageView) X(vkCreateBuffer) X(vkDestroyBuffer) X(vkGetBufferMemoryRequirements)                   \
    X(vkBindBufferMemory) X(vkMapMemory) X(vkCmdPipelineBarrier) X(vkCmdBindPipeline) X(vkCmdBindDescriptorSets)  \
    X(vkCmdPushConstants) X(vkCmdDispatch) X(vkCmdClearColorImage) X(vkCmdBlitImage) X(vkCmdCopyBufferToImage)   \
    X(vkDeviceWaitIdle)

#define D3_FSR3_DECLARE(name) PFN_##name name;
D3_FSR3_INSTANCE(D3_FSR3_DECLARE)
D3_FSR3_DEVICE(D3_FSR3_DECLARE)

bool g_started, g_failed;
VkDevice g_device;
VkPhysicalDeviceMemoryProperties g_memory;
VkDeviceSize g_uniformAlign = 256;
VkSampler g_point, g_linear;
VkDescriptorPool g_pools[kSlots];
VkDescriptorPool g_pool;                // the slot being recorded's (FrameDone)
struct Program
{
    VkShaderModule module = VK_NULL_HANDLE;
    VkDescriptorSetLayout setLayout = VK_NULL_HANDLE;
    VkPipelineLayout layout = VK_NULL_HANDLE;
    VkPipeline pipeline = VK_NULL_HANDLE;
};
Program g_programs[kPasses];

// The constants: a mapped buffer with a part for each frame in flight, written from the start
// of the slot's part again each time the slot is reused.
VkBuffer g_constants = VK_NULL_HANDLE;
VkDeviceMemory g_constantsMemory = VK_NULL_HANDLE;
uint8_t * g_constantsMapped;
const VkDeviceSize kConstantsSize = 64 * 1024;
VkDeviceSize g_constantsUsed;
VkDeviceSize g_constantsBase;           // the slot being recorded's part

uint32_t MemoryType(uint32_t bits, VkMemoryPropertyFlags want)
{
    for (uint32_t i = 0; i < g_memory.memoryTypeCount; i++)
    {
        if ((bits & (1u << i)) && (g_memory.memoryTypes[i].propertyFlags & want) == want)
        {
            return i;
        }
    }
    return UINT32_MAX;
}

// An image of FSR's: one view of every level for reading, and one view per level for writing.
struct Owned
{
    VkImage image = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;
    std::vector<VkImageView> levels;
    VkFormat format = VK_FORMAT_UNDEFINED;
    int width = 0, height = 0, mips = 1;
};

void Drop(Owned & o)
{
    for (VkImageView v : o.levels)
    {
        if (v) vkDestroyImageView(g_device, v, nullptr);
    }
    if (o.view) vkDestroyImageView(g_device, o.view, nullptr);
    if (o.image) vkDestroyImage(g_device, o.image, nullptr);
    if (o.memory) vkFreeMemory(g_device, o.memory, nullptr);
    o = Owned{};
}

bool Make(Owned & o, VkFormat format, int w, int h, int mips = 1)
{
    Drop(o);
    w = w < 1 ? 1 : w;
    h = h < 1 ? 1 : h;
    VkImageCreateInfo ci = {VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    ci.imageType = VK_IMAGE_TYPE_2D;
    ci.format = format;
    ci.extent = {static_cast<uint32_t>(w), static_cast<uint32_t>(h), 1};
    ci.mipLevels = static_cast<uint32_t>(mips);
    ci.arrayLayers = 1;
    ci.samples = VK_SAMPLE_COUNT_1_BIT;
    ci.tiling = VK_IMAGE_TILING_OPTIMAL;
    ci.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    ci.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    if (vkCreateImage(g_device, &ci, nullptr, &o.image) != VK_SUCCESS)
    {
        o.image = VK_NULL_HANDLE;
        return false;
    }
    VkMemoryRequirements req;
    vkGetImageMemoryRequirements(g_device, o.image, &req);
    VkMemoryAllocateInfo ai = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    ai.allocationSize = req.size;
    ai.memoryTypeIndex = MemoryType(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (ai.memoryTypeIndex == UINT32_MAX || vkAllocateMemory(g_device, &ai, nullptr, &o.memory) != VK_SUCCESS)
    {
        o.memory = VK_NULL_HANDLE;
        Drop(o);
        return false;
    }
    vkBindImageMemory(g_device, o.image, o.memory, 0);
    VkImageViewCreateInfo vi = {VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    vi.image = o.image;
    vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
    vi.format = format;
    vi.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, static_cast<uint32_t>(mips), 0, 1};
    if (vkCreateImageView(g_device, &vi, nullptr, &o.view) != VK_SUCCESS)
    {
        o.view = VK_NULL_HANDLE;
        Drop(o);
        return false;
    }
    for (int i = 0; i < mips; i++)
    {
        vi.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, static_cast<uint32_t>(i), 1, 0, 1};
        VkImageView v = VK_NULL_HANDLE;
        if (vkCreateImageView(g_device, &vi, nullptr, &v) != VK_SUCCESS)
        {
            Drop(o);
            return false;
        }
        o.levels.push_back(v);
    }
    o.format = format;
    o.width = w;
    o.height = h;
    o.mips = mips;
    return true;
}

// FSR's images, sized for one render size and output size (AMD's internalSurfaceDesc, with the
// aliased ones kept apart and our inputs added).
struct Images
{
    int renderWidth = 0, renderHeight = 0, outWidth = 0, outHeight = 0;
    Owned color[2], motion, reactive, depth[2];                    // inputs.comp's
    Owned dilatedMotion, dilatedDepth, reconstructedDepth, farthestDepth, farthestDepthMip1;
    Owned luma[2], lumaHistory[2], lumaInstability, spdMips, spdAtomic, frameInfo;
    Owned shadingChange, dilatedReactive, accumulation[2], newLocks, upscaled[2], output;
    Owned lanczos, zero, exposure;
    bool fresh = true;                                          // nothing in them yet
};
Images g_images;

void DropImages()
{
    Images & m = g_images;
    Owned * all[] = {&m.color[0], &m.color[1], &m.motion, &m.reactive, &m.depth[0], &m.depth[1], &m.dilatedMotion, &m.dilatedDepth,
                     &m.reconstructedDepth, &m.farthestDepth, &m.farthestDepthMip1, &m.luma[0], &m.luma[1], &m.lumaHistory[0],
                     &m.lumaHistory[1], &m.lumaInstability, &m.spdMips, &m.spdAtomic, &m.frameInfo, &m.shadingChange,
                     &m.dilatedReactive, &m.accumulation[0], &m.accumulation[1], &m.newLocks, &m.upscaled[0], &m.upscaled[1],
                     &m.output, &m.lanczos, &m.zero, &m.exposure};
    for (Owned * o : all)
    {
        Drop(*o);
    }
    g_images = Images{};
}

bool MakeImages(int rw, int rh, int ow, int oh)
{
    DropImages();
    Images & m = g_images;
    const int hw = rw / 2 > 0 ? rw / 2 : 1, hh = rh / 2 > 0 ? rh / 2 : 1;
    int spdLevels = 1;
    while ((1 << spdLevels) <= (hw > hh ? hw : hh))
    {
        spdLevels++;
    }
    bool ok = Make(m.color[0], VK_FORMAT_R16G16B16A16_SFLOAT, rw, rh) && Make(m.color[1], VK_FORMAT_R16G16B16A16_SFLOAT, rw, rh) && Make(m.motion, VK_FORMAT_R16G16_SFLOAT, rw, rh) &&
              Make(m.reactive, VK_FORMAT_R8_UNORM, rw, rh) && Make(m.depth[0], VK_FORMAT_R32_SFLOAT, rw, rh) &&
              Make(m.depth[1], VK_FORMAT_R32_SFLOAT, rw, rh) && Make(m.dilatedMotion, VK_FORMAT_R16G16_SFLOAT, rw, rh) &&
              Make(m.dilatedDepth, VK_FORMAT_R32_SFLOAT, rw, rh) && Make(m.reconstructedDepth, VK_FORMAT_R32_UINT, rw, rh) &&
              Make(m.farthestDepth, VK_FORMAT_R16_SFLOAT, rw, rh) && Make(m.farthestDepthMip1, VK_FORMAT_R16_SFLOAT, hw, hh) &&
              Make(m.luma[0], VK_FORMAT_R16_SFLOAT, rw, rh) && Make(m.luma[1], VK_FORMAT_R16_SFLOAT, rw, rh) &&
              Make(m.lumaHistory[0], VK_FORMAT_R8G8B8A8_UNORM, rw, rh) && Make(m.lumaHistory[1], VK_FORMAT_R8G8B8A8_UNORM, rw, rh) &&
              Make(m.lumaInstability, VK_FORMAT_R16_SFLOAT, rw, rh) && Make(m.spdMips, VK_FORMAT_R16G16_SFLOAT, hw, hh, spdLevels) &&
              Make(m.spdAtomic, VK_FORMAT_R32_UINT, 1, 1) && Make(m.frameInfo, VK_FORMAT_R32G32B32A32_SFLOAT, 1, 1) &&
              Make(m.shadingChange, VK_FORMAT_R8_UNORM, hw, hh) && Make(m.dilatedReactive, VK_FORMAT_R8G8B8A8_UNORM, rw, rh) &&
              Make(m.accumulation[0], VK_FORMAT_R8_UNORM, rw, rh) && Make(m.accumulation[1], VK_FORMAT_R8_UNORM, rw, rh) &&
              Make(m.newLocks, VK_FORMAT_R8_UNORM, ow, oh) && Make(m.upscaled[0], VK_FORMAT_R16G16B16A16_SFLOAT, ow, oh) &&
              Make(m.upscaled[1], VK_FORMAT_R16G16B16A16_SFLOAT, ow, oh) && Make(m.output, VK_FORMAT_R16G16B16A16_SFLOAT, ow, oh) &&
              Make(m.lanczos, VK_FORMAT_R32_SFLOAT, 128, 1) && Make(m.zero, VK_FORMAT_R8_UNORM, 1, 1) &&
              Make(m.exposure, VK_FORMAT_R32G32_SFLOAT, 1, 1);
    if (!ok)
    {
        fprintf(stderr, "fsr3: could not make the images for %dx%d to %dx%d\n", rw, rh, ow, oh);
        DropImages();
        return false;
    }
    m.renderWidth = rw;
    m.renderHeight = rh;
    m.outWidth = ow;
    m.outHeight = oh;
    m.fresh = true;
    return true;
}

void Barrier(VkCommandBuffer cb)
{
    VkMemoryBarrier b = {VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    b.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT;
    b.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
    vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 1, &b, 0, nullptr, 0, nullptr);
}

void ToGeneral(VkCommandBuffer cb, const Owned & o)
{
    VkImageMemoryBarrier b = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    b.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
    b.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    b.newLayout = VK_IMAGE_LAYOUT_GENERAL;
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = o.image;
    b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, static_cast<uint32_t>(o.mips), 0, 1};
    vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0, nullptr, 1, &b);
}

void Clear(VkCommandBuffer cb, const Owned & o, float a, float b = 0, float c = 0, float d = 0)
{
    VkClearColorValue v;
    v.float32[0] = a;
    v.float32[1] = b;
    v.float32[2] = c;
    v.float32[3] = d;
    VkImageSubresourceRange all = {VK_IMAGE_ASPECT_COLOR_BIT, 0, static_cast<uint32_t>(o.mips), 0, 1};
    vkCmdClearColorImage(cb, o.image, VK_IMAGE_LAYOUT_GENERAL, &v, 1, &all);
}

void ClearUint(VkCommandBuffer cb, const Owned & o, uint32_t value)
{
    VkClearColorValue v = {};
    v.uint32[0] = v.uint32[1] = v.uint32[2] = v.uint32[3] = value;
    VkImageSubresourceRange all = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    vkCmdClearColorImage(cb, o.image, VK_IMAGE_LAYOUT_GENERAL, &v, 1, &all);
}

// Room for `bytes` in the constants buffer; its offset, or ~0 when it is full.
VkDeviceSize Constants(const void * data, size_t bytes)
{
    VkDeviceSize at = (g_constantsUsed + g_uniformAlign - 1) / g_uniformAlign * g_uniformAlign;
    if (at + bytes > kConstantsSize)
    {
        return ~VkDeviceSize(0);
    }
    memcpy(g_constantsMapped + g_constantsBase + at, data, bytes);
    g_constantsUsed = at + bytes;
    return g_constantsBase + at;
}

// What a binding of a pass reads or writes this frame, by the name the shader gives it.
struct Bound
{
    VkImageView view = VK_NULL_HANDLE;
    VkDeviceSize uniform = ~VkDeviceSize(0);
    VkDeviceSize uniformSize = 0;
};
typedef std::map<std::string, Bound> Bindings;

// inputs.comp's constants (every desktop GPU takes 256 bytes; Vulkan promises only 128).
const uint32_t kPushSize = 192;

// Two floats as half floats in one word, as GLSL's unpackHalf2x16 reads them (a first, in the low half).
uint32_t PackHalves(float a, float b)
{
    auto half = [](float v) -> uint32_t {
        uint32_t x;
        memcpy(&x, &v, sizeof x);
        const uint32_t sign = (x >> 16) & 0x8000u;
        const int exponent = static_cast<int>((x >> 23) & 0xff) - 127 + 15;
        uint32_t mantissa = x & 0x7fffffu;
        if (exponent <= 0)
        {
            return sign;    // too small: zero
        }
        if (exponent >= 31)
        {
            return sign | 0x7bffu;  // too big: the largest half
        }
        mantissa += 0x1000u;    // round to nearest
        if (mantissa & 0x800000u)
        {
            mantissa = 0;
            if (exponent + 1 >= 31)
            {
                return sign | 0x7bffu;
            }
            return sign | (static_cast<uint32_t>(exponent + 1) << 10);
        }
        return sign | (static_cast<uint32_t>(exponent) << 10) | (mantissa >> 13);
    };
    return half(a) | (half(b) << 16);
}

bool Dispatch(VkCommandBuffer cb, int pass, const Bindings & bound, uint32_t x, uint32_t y, const void * push = nullptr,
              uint32_t pushSize = 0)
{
    const Fsr3Program & prog = kFsr3Programs[pass];
    const Program & p = g_programs[pass];
    VkDescriptorSetAllocateInfo ai = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    ai.descriptorPool = g_pool;
    ai.descriptorSetCount = 1;
    ai.pSetLayouts = &p.setLayout;
    VkDescriptorSet set;
    if (vkAllocateDescriptorSets(g_device, &ai, &set) != VK_SUCCESS)
    {
        fprintf(stderr, "fsr3: out of descriptor sets\n");
        return false;
    }
    VkWriteDescriptorSet writes[32];
    VkDescriptorImageInfo images[32];
    VkDescriptorBufferInfo buffers[32];
    uint32_t n = 0;
    for (int i = 0; i < prog.count && n < 32; i++)
    {
        const Fsr3Binding & b = prog.bindings[i];
        if (b.kind == kPointSampler || b.kind == kLinearSampler)
        {
            continue;   // immutable
        }
        auto it = bound.find(b.name);
        if (it == bound.end() || (b.kind == kUniform ? it->second.uniform == ~VkDeviceSize(0) : !it->second.view))
        {
            fprintf(stderr, "fsr3: pass %s has nothing for %s\n", prog.name, b.name);
            return false;
        }
        writes[n] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        writes[n].dstSet = set;
        writes[n].dstBinding = b.binding;
        writes[n].descriptorCount = 1;
        if (b.kind == kUniform)
        {
            writes[n].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
            buffers[n] = {g_constants, it->second.uniform, it->second.uniformSize};
            writes[n].pBufferInfo = &buffers[n];
        }
        else
        {
            writes[n].descriptorType = b.kind == kSampled ? VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE : VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
            images[n] = {VK_NULL_HANDLE, it->second.view, VK_IMAGE_LAYOUT_GENERAL};
            writes[n].pImageInfo = &images[n];
        }
        n++;
    }
    vkUpdateDescriptorSets(g_device, n, writes, 0, nullptr);
    vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, p.pipeline);
    vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, p.layout, 0, 1, &set, 0, nullptr);
    if (push)
    {
        vkCmdPushConstants(cb, p.layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, pushSize, push);
    }
    vkCmdDispatch(cb, x ? x : 1, y ? y : 1, 1);
    Barrier(cb);
    return true;
}

// AMD's Fsr3UpscalerConstants (cbFSR3Upscaler in the shaders).
struct UpscalerConstants
{
    int32_t renderSize[2];
    int32_t previousFrameRenderSize[2];
    int32_t upscaleSize[2];
    int32_t previousFrameUpscaleSize[2];
    int32_t maxRenderSize[2];
    int32_t maxUpscaleSize[2];
    float deviceToViewDepth[4];
    float jitterOffset[2];
    float previousFrameJitterOffset[2];
    float motionVectorScale[2];
    float downscaleFactor[2];
    float motionVectorJitterCancellation[2];
    float tanHalfFOV;
    float jitterPhaseCount;
    float deltaTime;
    float deltaPreExposure;
    float viewSpaceToMetersFactor;
    float frameIndex;
    float velocityFactor;
    float reactivenessScale;
    float shadingChangeScale;
    float accumulationAddedPerFrame;
    float minDisocclusionAccumulation;
};
struct SpdConstants
{
    uint32_t mips;
    uint32_t numWorkGroups;
    uint32_t workGroupOffset[2];
    uint32_t renderSize[2];
};

UpscalerConstants g_c;
unsigned g_resourceFrame;       // which of each pair of images is this frame's
int g_debug;                    // D3_FSR3_DEBUG: 1 motion vectors, 2 reactive mask, drawn instead of the picture
float g_threshold = 0.02f, g_reactiveMost = 0.8f;

float Lanczos2(float x)
{
    const float pi = 3.14159265358979f;
    return fabsf(x) < 1e-6f ? 1.0f : (sinf(pi * x) / (pi * x)) * (sinf(0.5f * pi * x) / (0.5f * pi * x));
}

int PhaseCount(int renderWidth, int targetWidth)
{
    const float r = static_cast<float>(targetWidth) / static_cast<float>(renderWidth);
    return static_cast<int>(8.0f * r * r);
}

const VkFormat kStorageFormats[] = {VK_FORMAT_R16G16B16A16_SFLOAT, VK_FORMAT_R16G16_SFLOAT, VK_FORMAT_R8_UNORM, VK_FORMAT_R32_SFLOAT,
                                     VK_FORMAT_R32_UINT, VK_FORMAT_R16_SFLOAT, VK_FORMAT_R8G8B8A8_UNORM,
                                     VK_FORMAT_R32G32B32A32_SFLOAT};

}  // namespace

bool Supported(const VkPhysicalDeviceFeatures & have)
{
    return have.shaderStorageImageWriteWithoutFormat && have.shaderStorageImageExtendedFormats;
}

bool Start(PFN_vkGetInstanceProcAddr getInstanceProcAddr, VkInstance instance, VkPhysicalDevice gpu, VkDevice device)
{
    if (g_started || g_failed)
    {
        return g_started;
    }
    g_failed = true;
    g_device = device;
#define D3_FSR3_LOAD_INSTANCE(name) name = reinterpret_cast<PFN_##name>(getInstanceProcAddr(instance, #name));
    D3_FSR3_INSTANCE(D3_FSR3_LOAD_INSTANCE)
#define D3_FSR3_LOAD_DEVICE(name) name = reinterpret_cast<PFN_##name>(vkGetDeviceProcAddr(device, #name));
    D3_FSR3_DEVICE(D3_FSR3_LOAD_DEVICE)
#define D3_FSR3_CHECK(name) if (!name) { fprintf(stderr, "fsr3: no %s\n", #name); return false; }
    D3_FSR3_INSTANCE(D3_FSR3_CHECK)
    D3_FSR3_DEVICE(D3_FSR3_CHECK)
    vkGetPhysicalDeviceMemoryProperties(gpu, &g_memory);
    VkPhysicalDeviceProperties props;
    vkGetPhysicalDeviceProperties(gpu, &props);
    if (props.limits.maxPushConstantsSize < kPushSize)
    {
        fprintf(stderr, "fsr3: the GPU takes %u bytes of push constants, not %u\n", props.limits.maxPushConstantsSize, kPushSize);
        return false;
    }
    g_uniformAlign = props.limits.minUniformBufferOffsetAlignment > 0 ? props.limits.minUniformBufferOffsetAlignment : 256;
    for (VkFormat f : kStorageFormats)
    {
        VkFormatProperties fp;
        vkGetPhysicalDeviceFormatProperties(gpu, f, &fp);
        if (!(fp.optimalTilingFeatures & VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT))
        {
            fprintf(stderr, "fsr3: the GPU cannot write format %d from a shader\n", static_cast<int>(f));
            return false;
        }
    }
    {
        VkFormatProperties fp;
        vkGetPhysicalDeviceFormatProperties(gpu, VK_FORMAT_R16G16B16A16_SFLOAT, &fp);
        if (!(fp.optimalTilingFeatures & VK_FORMAT_FEATURE_BLIT_SRC_BIT))
        {
            fprintf(stderr, "fsr3: the GPU cannot copy the result across\n");
            return false;
        }
    }

    VkSamplerCreateInfo si = {VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    si.magFilter = si.minFilter = VK_FILTER_NEAREST;
    si.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    si.addressModeU = si.addressModeV = si.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    si.maxLod = VK_LOD_CLAMP_NONE;
    if (vkCreateSampler(g_device, &si, nullptr, &g_point) != VK_SUCCESS)
    {
        return false;
    }
    si.magFilter = si.minFilter = VK_FILTER_LINEAR;
    si.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
    if (vkCreateSampler(g_device, &si, nullptr, &g_linear) != VK_SUCCESS)
    {
        return false;
    }
    for (int i = 0; i < kPasses; i++)
    {
        const Fsr3Program & prog = kFsr3Programs[i];
        Program & p = g_programs[i];
        VkShaderModuleCreateInfo mi = {VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
        mi.codeSize = prog.bytes;
        mi.pCode = prog.code;
        if (vkCreateShaderModule(g_device, &mi, nullptr, &p.module) != VK_SUCCESS)
        {
            fprintf(stderr, "fsr3: pass %s was refused\n", prog.name);
            return false;
        }
        std::vector<VkDescriptorSetLayoutBinding> binds;
        for (int b = 0; b < prog.count; b++)
        {
            const Fsr3Binding & fb = prog.bindings[b];
            VkDescriptorSetLayoutBinding lb = {fb.binding, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
            switch (fb.kind)
            {
            case kStorage: lb.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE; break;
            case kUniform: lb.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER; break;
            case kPointSampler: lb.descriptorType = VK_DESCRIPTOR_TYPE_SAMPLER; lb.pImmutableSamplers = &g_point; break;
            case kLinearSampler: lb.descriptorType = VK_DESCRIPTOR_TYPE_SAMPLER; lb.pImmutableSamplers = &g_linear; break;
            default: break;
            }
            binds.push_back(lb);
        }
        VkDescriptorSetLayoutCreateInfo sl = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        sl.bindingCount = static_cast<uint32_t>(binds.size());
        sl.pBindings = binds.data();
        if (vkCreateDescriptorSetLayout(g_device, &sl, nullptr, &p.setLayout) != VK_SUCCESS)
        {
            return false;
        }
        VkPushConstantRange range = {VK_SHADER_STAGE_COMPUTE_BIT, 0, kPushSize};
        VkPipelineLayoutCreateInfo pl = {VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        pl.setLayoutCount = 1;
        pl.pSetLayouts = &p.setLayout;
        pl.pushConstantRangeCount = 1;
        pl.pPushConstantRanges = &range;
        if (vkCreatePipelineLayout(g_device, &pl, nullptr, &p.layout) != VK_SUCCESS)
        {
            return false;
        }
        VkComputePipelineCreateInfo ci = {VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
        ci.stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO};
        ci.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
        ci.stage.module = p.module;
        ci.stage.pName = "main";
        ci.layout = p.layout;
        if (vkCreateComputePipelines(g_device, VK_NULL_HANDLE, 1, &ci, nullptr, &p.pipeline) != VK_SUCCESS)
        {
            fprintf(stderr, "fsr3: could not make pass %s\n", prog.name);
            p.pipeline = VK_NULL_HANDLE;
            return false;
        }
    }
    VkDescriptorPoolSize sizes[] = {{VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1024}, {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1024},
                                    {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 256}, {VK_DESCRIPTOR_TYPE_SAMPLER, 256}};
    VkDescriptorPoolCreateInfo dp = {VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    dp.maxSets = 128;
    dp.poolSizeCount = 4;
    dp.pPoolSizes = sizes;
    for (VkDescriptorPool & pool : g_pools)
    {
        if (vkCreateDescriptorPool(g_device, &dp, nullptr, &pool) != VK_SUCCESS)
        {
            return false;
        }
    }
    g_pool = g_pools[0];
    g_constantsBase = 0;
    VkBufferCreateInfo bi = {VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    bi.size = kConstantsSize * kSlots;
    bi.usage = VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
    if (vkCreateBuffer(g_device, &bi, nullptr, &g_constants) != VK_SUCCESS)
    {
        g_constants = VK_NULL_HANDLE;
        return false;
    }
    VkMemoryRequirements req;
    vkGetBufferMemoryRequirements(g_device, g_constants, &req);
    VkMemoryAllocateInfo ai = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    ai.allocationSize = req.size;
    ai.memoryTypeIndex = MemoryType(req.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    if (ai.memoryTypeIndex == UINT32_MAX || vkAllocateMemory(g_device, &ai, nullptr, &g_constantsMemory) != VK_SUCCESS)
    {
        g_constantsMemory = VK_NULL_HANDLE;
        return false;
    }
    vkBindBufferMemory(g_device, g_constants, g_constantsMemory, 0);
    void * mapped = nullptr;
    if (vkMapMemory(g_device, g_constantsMemory, 0, kConstantsSize * kSlots, 0, &mapped) != VK_SUCCESS)
    {
        return false;
    }
    g_constantsMapped = static_cast<uint8_t *>(mapped);
    if (const char * debug = getenv("D3_FSR3_DEBUG"))
    {
        g_debug = strcmp(debug, "motion") == 0 ? 1 : strcmp(debug, "reactive") == 0 ? 2 : 0;
    }
    if (const char * t = getenv("D3_FSR3_THRESHOLD"))
    {
        g_threshold = static_cast<float>(atof(t));
    }
    if (const char * r = getenv("D3_FSR3_REACTIVE"))
    {
        g_reactiveMost = static_cast<float>(atof(r));
    }
    g_failed = false;
    g_started = true;
    return true;
}

void Stop()
{
    if (!g_started)
    {
        return;
    }
    vkDeviceWaitIdle(g_device);
    DropImages();
    for (Program & p : g_programs)
    {
        if (p.pipeline) vkDestroyPipeline(g_device, p.pipeline, nullptr);
        if (p.layout) vkDestroyPipelineLayout(g_device, p.layout, nullptr);
        if (p.setLayout) vkDestroyDescriptorSetLayout(g_device, p.setLayout, nullptr);
        if (p.module) vkDestroyShaderModule(g_device, p.module, nullptr);
        p = Program{};
    }
    for (VkDescriptorPool & pool : g_pools)
    {
        vkDestroyDescriptorPool(g_device, pool, nullptr);
        pool = VK_NULL_HANDLE;
    }
    vkDestroyBuffer(g_device, g_constants, nullptr);
    vkFreeMemory(g_device, g_constantsMemory, nullptr);
    vkDestroySampler(g_device, g_point, nullptr);
    vkDestroySampler(g_device, g_linear, nullptr);
    g_started = false;
}

void FrameDone(int slot)
{
    if (g_started && slot >= 0 && slot < kSlots)
    {
        vkResetDescriptorPool(g_device, g_pools[slot], 0);
        g_pool = g_pools[slot];
        g_constantsBase = kConstantsSize * static_cast<VkDeviceSize>(slot);
        g_constantsUsed = 0;
    }
}

bool Upscale(VkCommandBuffer cb, const Frame & f)
{
    const int rw = f.renderWidth, rh = f.renderHeight, ow = f.targetWidth, oh = f.targetHeight;
    // FSR 3's images are sized for the largest render size; the render size may move below it
    // from frame to frame (the game's dynamic resolution), as AMD's maxRenderSize allows.
    const int mw = f.maxRenderWidth > rw ? f.maxRenderWidth : rw, mh = f.maxRenderHeight > rh ? f.maxRenderHeight : rh;
    if (!g_started || rw <= 0 || rh <= 0 || ow <= 0 || oh <= 0 || rw > f.color.width || rh > f.color.height ||
        rw > f.depth.width || rh > f.depth.height || !f.color.view || !f.depth.view || !f.target)
    {
        return false;
    }
    bool reset = f.reset;
    Images & m = g_images;
    if (m.renderWidth != mw || m.renderHeight != mh || m.outWidth != ow || m.outHeight != oh)
    {
        vkDeviceWaitIdle(g_device);
        if (!MakeImages(mw, mh, ow, oh))
        {
            return false;
        }
        fprintf(stderr, "fsr3: up to %dx%d to %dx%d\n", mw, mh, ow, oh);
    }
    if (m.fresh)
    {
        // The images' first use: into the GENERAL layout, the lookup table filled in, and
        // what AMD's create and first dispatch clear.
        Owned * all[] = {&m.color[0], &m.color[1], &m.motion, &m.reactive, &m.depth[0], &m.depth[1], &m.dilatedMotion, &m.dilatedDepth,
                         &m.reconstructedDepth, &m.farthestDepth, &m.farthestDepthMip1, &m.luma[0], &m.luma[1], &m.lumaHistory[0],
                         &m.lumaHistory[1], &m.lumaInstability, &m.spdMips, &m.spdAtomic, &m.frameInfo, &m.shadingChange,
                         &m.dilatedReactive, &m.accumulation[0], &m.accumulation[1], &m.newLocks, &m.upscaled[0], &m.upscaled[1],
                         &m.output, &m.lanczos, &m.zero, &m.exposure};
        for (Owned * o : all)
        {
            ToGeneral(cb, *o);
        }
        float lut[128];
        for (int i = 0; i < 128; i++)
        {
            // AMD stores these as 16-bit signed normalised values; the same numbers, as floats.
            lut[i] = roundf(Lanczos2(2.0f * i / 127.0f) * 32767.0f) / 32767.0f;
        }
        const VkDeviceSize at = Constants(lut, sizeof lut);
        if (at == ~VkDeviceSize(0))
        {
            return false;
        }
        VkBufferImageCopy copy = {};
        copy.bufferOffset = at;
        copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        copy.imageExtent = {128, 1, 1};
        vkCmdCopyBufferToImage(cb, g_constants, m.lanczos.image, VK_IMAGE_LAYOUT_GENERAL, 1, &copy);
        Clear(cb, m.zero, 0);
        Clear(cb, m.exposure, 0);
        Clear(cb, m.accumulation[0], 0);
        Clear(cb, m.accumulation[1], 0);
        Clear(cb, m.luma[0], 0);
        Clear(cb, m.luma[1], 0);
        Clear(cb, m.lumaHistory[0], 0);
        Clear(cb, m.lumaHistory[1], 0);
        Clear(cb, m.newLocks, 0);
        Clear(cb, m.upscaled[0], 0);
        Clear(cb, m.upscaled[1], 0);
        Clear(cb, m.color[0], 0);
        Clear(cb, m.color[1], 0);
        Clear(cb, m.depth[0], 1);
        Clear(cb, m.depth[1], 1);
        m.fresh = false;
        reset = true;
        memset(&g_c, 0, sizeof g_c);
        g_c.velocityFactor = 1.0f;
        g_c.reactivenessScale = 1.0f;
        g_c.shadingChangeScale = 1.0f;
        g_c.accumulationAddedPerFrame = 1.0f / 3.0f;
        g_c.minDisocclusionAccumulation = -1.0f / 3.0f;
        g_resourceFrame = 0;
    }

    const bool odd = (g_resourceFrame & 1) != 0;
    const int cur = odd ? 1 : 0, prev = odd ? 0 : 1;

    // The constants, as fsr3upscalerDispatch works them out.
    UpscalerConstants & c = g_c;
    c.previousFrameJitterOffset[0] = c.jitterOffset[0];
    c.previousFrameJitterOffset[1] = c.jitterOffset[1];
    c.jitterOffset[0] = f.jitter[0];
    c.jitterOffset[1] = f.jitter[1];
    c.previousFrameRenderSize[0] = c.renderSize[0];
    c.previousFrameRenderSize[1] = c.renderSize[1];
    c.renderSize[0] = rw;
    c.renderSize[1] = rh;
    c.maxRenderSize[0] = mw;
    c.maxRenderSize[1] = mh;
    const float aspect = static_cast<float>(rw) / static_cast<float>(rh);
    const float fovY = f.fovY > 0 ? f.fovY : 1.0f;
    c.tanHalfFOV = tanf(atanf(tanf(fovY * 0.5f) * aspect));
    c.viewSpaceToMetersFactor = 1.0f;
    {
        // Not reversed, not infinite.
        const float n = f.nearPlane < f.farPlane ? f.nearPlane : f.farPlane;
        const float fa = f.nearPlane < f.farPlane ? f.farPlane : f.nearPlane;
        const float q = fa / (n - fa);
        c.deviceToViewDepth[0] = -1.0f * q;
        c.deviceToViewDepth[1] = q * n;
        const float cot = cosf(0.5f * fovY) / sinf(0.5f * fovY);
        c.deviceToViewDepth[2] = 1.0f / (cot / aspect);
        c.deviceToViewDepth[3] = 1.0f / cot;
    }
    c.previousFrameUpscaleSize[0] = c.upscaleSize[0];
    c.previousFrameUpscaleSize[1] = c.upscaleSize[1];
    c.upscaleSize[0] = c.maxUpscaleSize[0] = ow;
    c.upscaleSize[1] = c.maxUpscaleSize[1] = oh;
    c.downscaleFactor[0] = static_cast<float>(rw) / static_cast<float>(ow);
    c.downscaleFactor[1] = static_cast<float>(rh) / static_cast<float>(oh);
    c.deltaPreExposure = 1.0f;
    c.motionVectorScale[0] = 1.0f;  // inputs.comp's are in UV units already
    c.motionVectorScale[1] = 1.0f;
    c.motionVectorJitterCancellation[0] = c.motionVectorJitterCancellation[1] = 0;
    const int phases = PhaseCount(rw, ow);
    if (reset || c.jitterPhaseCount == 0)
    {
        c.jitterPhaseCount = static_cast<float>(phases);
    }
    else if (phases > c.jitterPhaseCount)
    {
        c.jitterPhaseCount++;
    }
    else if (phases < c.jitterPhaseCount)
    {
        c.jitterPhaseCount--;
    }
    const float dt = f.deltaMs / 1000.0f;
    c.deltaTime = dt < 0 ? 0 : dt > 1 ? 1 : dt;
    c.frameIndex = reset ? 0.0f : c.frameIndex + 1.0f;

    if (reset)
    {
        Clear(cb, m.accumulation[odd ? 1 : 0], 0);    // the one read this frame
        Clear(cb, m.spdMips, 0);
        Clear(cb, m.frameInfo, -1.0f, 1.0f, 0, 0);
    }
    uint32_t one;
    const float oneF = 1.0f;
    memcpy(&one, &oneF, sizeof one);
    ClearUint(cb, m.reconstructedDepth, one);       // AMD clears it to the float 1 (far)
    ClearUint(cb, m.spdAtomic, 0);
    Clear(cb, m.spdMips, 0);
    Barrier(cb);

    // SPD over the render size (ffxSpdSetup).
    uint32_t groups[2], offset[2] = {0, 0}, mips;
    groups[0] = (static_cast<uint32_t>(rw) - 1) / 64 + 1;
    groups[1] = (static_cast<uint32_t>(rh) - 1) / 64 + 1;
    {
        const int res = rw > rh ? rw : rh;
        mips = static_cast<uint32_t>(fminf(floorf(log2f(static_cast<float>(res))), 12.0f));
    }
    SpdConstants spd = {mips, groups[0] * groups[1], {offset[0], offset[1]}, {static_cast<uint32_t>(rw), static_cast<uint32_t>(rh)}};

    Bindings b;
    const VkDeviceSize cAt = Constants(&c, sizeof c);
    const VkDeviceSize spdAt = Constants(&spd, sizeof spd);
    if (cAt == ~VkDeviceSize(0) || spdAt == ~VkDeviceSize(0))
    {
        return false;
    }
    b["cbFSR3UPSCALER_t"] = {VK_NULL_HANDLE, cAt, sizeof c};
    b["cbSPD_t"] = {VK_NULL_HANDLE, spdAt, sizeof spd};
    auto view = [&](const char * name, const Owned & o) { b[name].view = o.view; };
    view("outColor", m.color[cur]);
    view("outDepth", m.depth[cur]);
    view("outMotion", m.motion);
    view("outReactive", m.reactive);
    b["gameColor"].view = f.color.view;
    b["gameDepth"].view = f.depth.view;
    view("previousDepth", m.depth[prev]);
    view("r_input_motion_vectors", m.motion);
    view("r_input_depth", m.depth[cur]);
    view("r_input_color_jittered", m.color[cur]);
    view("r_input_exposure", m.exposure);
    view("r_reactive_mask", m.reactive);
    view("r_transparency_and_composition_mask", m.zero);
    view("rw_dilated_motion_vectors", m.dilatedMotion);
    view("r_dilated_motion_vectors", m.dilatedMotion);
    view("rw_dilated_depth", m.dilatedDepth);
    view("r_dilated_depth", m.dilatedDepth);
    view("rw_reconstructed_previous_nearest_depth", m.reconstructedDepth);
    view("r_reconstructed_previous_nearest_depth", m.reconstructedDepth);
    view("rw_farthest_depth", m.farthestDepth);
    view("r_farthest_depth", m.farthestDepth);
    view("rw_farthest_depth_mip1", m.farthestDepthMip1);
    view("r_farthest_depth_mip1", m.farthestDepthMip1);
    view("rw_current_luma", m.luma[cur]);
    view("r_current_luma", m.luma[cur]);
    view("r_previous_luma", m.luma[prev]);
    view("rw_spd_global_atomic", m.spdAtomic);
    view("rw_frame_info", m.frameInfo);
    view("r_frame_info", m.frameInfo);
    view("r_spd_mips", m.spdMips);
    for (int i = 0; i < 6; i++)
    {
        const std::string name = "rw_spd_mip" + std::to_string(i);
        b[name].view = m.spdMips.levels[i < m.spdMips.mips ? i : m.spdMips.mips - 1];
    }
    view("rw_shading_change", m.shadingChange);
    view("r_shading_change", m.shadingChange);
    view("rw_dilated_reactive_masks", m.dilatedReactive);
    view("r_dilated_reactive_masks", m.dilatedReactive);
    view("rw_new_locks", m.newLocks);
    // The accumulation, luma history and upscaled picture: read from one of each pair, written to the other.
    view("r_accumulation", m.accumulation[odd ? 1 : 0]);
    view("rw_accumulation", m.accumulation[odd ? 0 : 1]);
    view("r_luma_history", m.lumaHistory[odd ? 1 : 0]);
    view("rw_luma_history", m.lumaHistory[odd ? 0 : 1]);
    view("rw_luma_instability", m.lumaInstability);
    view("r_luma_instability", m.lumaInstability);
    view("r_internal_upscaled_color", m.upscaled[odd ? 1 : 0]);
    view("rw_internal_upscaled_color", m.upscaled[odd ? 0 : 1]);
    view("r_lanczos_lut", m.lanczos);
    view("rw_upscaled_output", m.output);

    struct
    {
        float reproject[16];
        float hero[16];
        float a[4], b[4];
        int32_t c[4];
        float e[4];
    } push;
    memcpy(push.hero, f.heroLocal, sizeof push.hero);
    memcpy(push.reproject, f.reproject, sizeof push.reproject);
    push.a[0] = 2.0f * f.jitter[0] / static_cast<float>(rw);
    push.a[1] = -2.0f * f.jitter[1] / static_cast<float>(rh);
    push.a[2] = f.nearPlane;
    push.a[3] = f.farPlane;
    push.b[0] = static_cast<float>(rw);
    push.b[1] = static_cast<float>(rh);
    push.b[2] = f.hero ? f.heroMotion[0] : 0.0f;
    push.b[3] = f.hero ? f.heroMotion[1] : 0.0f;
    push.c[0] = (reset ? 0 : 1) | (f.hero ? 2 : 0);
    push.c[1] = g_debug;
    push.c[2] = static_cast<int32_t>(PackHalves(g_threshold, g_reactiveMost));
    push.c[3] = 0;
    push.e[0] = f.heroFloor;
    push.e[1] = push.e[2] = push.e[3] = 0.0f;
    static_assert(sizeof push <= kPushSize, "push constants");

    const uint32_t sx = (static_cast<uint32_t>(rw) + 7) / 8, sy = (static_cast<uint32_t>(rh) + 7) / 8;
    const uint32_t dx = (static_cast<uint32_t>(ow) + 7) / 8, dy = (static_cast<uint32_t>(oh) + 7) / 8;
    const uint32_t hx = (static_cast<uint32_t>(rw / 2) + 7) / 8, hy = (static_cast<uint32_t>(rh / 2) + 7) / 8;
    const bool ok = Dispatch(cb, kInputs, b, sx, sy, &push, sizeof push) && Dispatch(cb, kPrepareInputs, b, sx, sy) &&
                    Dispatch(cb, kLumaPyramid, b, groups[0], groups[1]) &&
                    Dispatch(cb, kShadingChangePyramid, b, groups[0], groups[1]) && Dispatch(cb, kShadingChange, b, hx, hy) &&
                    Dispatch(cb, kPrepareReactivity, b, sx, sy) && Dispatch(cb, kLumaInstability, b, sx, sy) &&
                    Dispatch(cb, kAccumulate, b, dx, dy);
    g_resourceFrame = (g_resourceFrame + 1) % 16;
    if (!ok)
    {
        m.fresh = true;     // start again next time
        return false;
    }
    VkImageBlit blit = {};
    blit.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    blit.srcOffsets[1] = {ow, oh, 1};
    blit.dstSubresource = blit.srcSubresource;
    blit.dstOffsets[1] = {ow, oh, 1};
    vkCmdBlitImage(cb, m.output.image, VK_IMAGE_LAYOUT_GENERAL, f.target, VK_IMAGE_LAYOUT_GENERAL, 1, &blit, VK_FILTER_NEAREST);
    Barrier(cb);
    return true;
}

}  // namespace d3fsr3
