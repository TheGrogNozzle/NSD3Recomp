// SPDX-License-Identifier: GPL-3.0-or-later
// The wrong-draw checker's GPU half (tools/shader_check/check.py writes its job file): runs
// pairs of pixel shaders on the same made-up inputs and says where their results differ.
//
// Side a of a test is the translation our setup made of a PS4 program; side b is
// Blizzard-Shaders' reconstruction of the PC program it should match. Each side is drawn as
// one point per pixel of a size x size RGBA32F target cleared to a sentinel, so a pixel the
// shader discards keeps it. Every point gets random values per input (by a key check.py gives,
// such as TEXCOORD3), placed at each side's own location and components; both sides read the
// same textures, constant buffer bytes and sampler state at their own bindings.
//
// Job file, one item per line (# starts a comment):
//   size N                                 the target is N x N points (default 64)
//   seed S                                 the inputs' random seed (default 1)
//   test NAME                              starts a test; then `side a` and `side b`, each:
//   side a|b
//   frag PATH                              the pixel shader's SPIR-V
//   push BYTES                             the size of its push constant block (zeros)
//   cb SET BINDING ubo|ssbo SIZE FILL      a constant buffer: FILL is main (random floats,
//                                          the same for both sides), zero, or hex:BYTES
//   tex SET BINDING 2d|2darray|cube|cubearray|3d CONTENT   CONTENT: rand:K[@w2y], white or flatnormal
//                                          (2darray: six layers, a cube as the PS4's are read;
//                                          a cube's rand content changes smoothly with direction,
//                                          so the PS4's own face maths and a cube lookup agree)
//   samp SET BINDING plain|nearest|cmp     plain filters linearly; nearest for a texel fetch
//   in LOCATION MASK KEY                   location's MASK components (xyzw order) get the
//                                          first components of input KEY; the key @fragcoord
//                                          gives the pixel's position as gl_FragCoord has it
//   end                                    runs the test
// Output, one line per test: NAME ok|differs|discard|untested|failed PIXELS-DIFFERING MAX-ERROR [why]
// (untested: both sides discarded every pixel).
// When side a never leaves [0, 1] (the PS4 compiler clamps a pass that writes a UNORM target),
// side b is clamped too before comparing, and the line says clamped=1.
// D3_CHECK_DUMP=TEXT prints the first differing pixels of the tests whose name holds TEXT.
//
// Build: c++ -std=c++17 -O2 tools/shader_check/harness.cpp -o shader_check_harness (-ldl on
// Linux). Any Vulkan 1.3 driver will do, Mesa's lavapipe included.
#define VK_NO_PROTOTYPES
#include <vulkan/vulkan.h>

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace {

#include "feed_spirv.inc"

PFN_vkGetInstanceProcAddr gipa;
#define D3_FUNCS(X)                                                                                                      \
    X(vkEnumeratePhysicalDevices) X(vkGetPhysicalDeviceQueueFamilyProperties) X(vkCreateDevice) X(vkGetDeviceProcAddr)   \
    X(vkGetPhysicalDeviceMemoryProperties) X(vkGetPhysicalDeviceProperties) X(vkGetDeviceQueue) X(vkCreateCommandPool)   \
    X(vkAllocateCommandBuffers) X(vkBeginCommandBuffer) X(vkEndCommandBuffer) X(vkQueueSubmit) X(vkQueueWaitIdle)       \
    X(vkCreateImage) X(vkDestroyImage) X(vkGetImageMemoryRequirements) X(vkAllocateMemory) X(vkFreeMemory)              \
    X(vkBindImageMemory) X(vkCreateImageView) X(vkDestroyImageView) X(vkCreateBuffer) X(vkDestroyBuffer)                \
    X(vkGetBufferMemoryRequirements) X(vkBindBufferMemory) X(vkMapMemory) X(vkCmdPipelineBarrier)                       \
    X(vkCmdCopyBufferToImage) X(vkCmdCopyImageToBuffer) X(vkCmdClearColorImage) X(vkResetCommandBuffer)                 \
    X(vkCreateShaderModule) X(vkDestroyShaderModule) X(vkCreateDescriptorSetLayout) X(vkDestroyDescriptorSetLayout)     \
    X(vkCreatePipelineLayout) X(vkDestroyPipelineLayout) X(vkCreateGraphicsPipelines) X(vkDestroyPipeline)              \
    X(vkCreateDescriptorPool) X(vkResetDescriptorPool) X(vkAllocateDescriptorSets) X(vkUpdateDescriptorSets)            \
    X(vkCreateSampler) X(vkDestroySampler) X(vkCmdBeginRendering) X(vkCmdEndRendering) X(vkCmdBindPipeline)             \
    X(vkCmdBindDescriptorSets) X(vkCmdPushConstants) X(vkCmdSetViewport) X(vkCmdSetScissor) X(vkCmdDraw)
#define D3_DECLARE(name) PFN_##name name;
D3_FUNCS(D3_DECLARE)
PFN_vkCreateInstance vkCreateInstance_;

VkInstance instance;
VkPhysicalDevice gpu;
VkDevice device;
VkQueue queue;
VkCommandBuffer cb;
VkPhysicalDeviceMemoryProperties memory;

uint32_t MemoryType(uint32_t bits, VkMemoryPropertyFlags want)
{
    for (uint32_t i = 0; i < memory.memoryTypeCount; i++)
        if ((bits & (1u << i)) && (memory.memoryTypes[i].propertyFlags & want) == want) return i;
    fprintf(stderr, "no memory type\n");
    exit(2);
}

struct Buf
{
    VkBuffer buffer = VK_NULL_HANDLE;
    VkDeviceMemory mem = VK_NULL_HANDLE;
    uint8_t * mapped = nullptr;
    size_t size = 0;
};

Buf MakeBuf(size_t size, VkBufferUsageFlags usage)
{
    Buf b;
    b.size = size;
    VkBufferCreateInfo ci = {VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    ci.size = size;
    ci.usage = usage;
    vkCreateBuffer(device, &ci, nullptr, &b.buffer);
    VkMemoryRequirements req;
    vkGetBufferMemoryRequirements(device, b.buffer, &req);
    VkMemoryAllocateInfo ai = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    ai.allocationSize = req.size;
    ai.memoryTypeIndex = MemoryType(req.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    vkAllocateMemory(device, &ai, nullptr, &b.mem);
    vkBindBufferMemory(device, b.buffer, b.mem, 0);
    vkMapMemory(device, b.mem, 0, size, 0, reinterpret_cast<void **>(&b.mapped));
    return b;
}

void FreeBuf(Buf & b)
{
    if (b.buffer) vkDestroyBuffer(device, b.buffer, nullptr);
    if (b.mem) vkFreeMemory(device, b.mem, nullptr);
    b = Buf();
}

struct Img
{
    VkImage image = VK_NULL_HANDLE;
    VkDeviceMemory mem = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;
};

void Barrier()
{
    VkMemoryBarrier b = {VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    b.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT;
    b.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
    vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 1, &b, 0, nullptr, 0,
                         nullptr);
}

void ToGeneral(VkImage image, uint32_t layers)
{
    VkImageMemoryBarrier b = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    b.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
    b.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    b.newLayout = VK_IMAGE_LAYOUT_GENERAL;
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = image;
    b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, layers};
    vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0, nullptr, 1, &b);
}

void BeginCb()
{
    vkResetCommandBuffer(cb, 0);
    VkCommandBufferBeginInfo bi = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    vkBeginCommandBuffer(cb, &bi);
}

void SubmitCb()
{
    vkEndCommandBuffer(cb);
    VkSubmitInfo si = {VK_STRUCTURE_TYPE_SUBMIT_INFO};
    si.commandBufferCount = 1;
    si.pCommandBuffers = &cb;
    vkQueueSubmit(queue, 1, &si, VK_NULL_HANDLE);
    vkQueueWaitIdle(queue);
}

// A deterministic random number in [0, 1) for (a, b, c).
float Rand(uint32_t a, uint32_t b, uint32_t c)
{
    uint32_t h = a * 0x9E3779B1u ^ (b + 0x7F4A7C15u) * 0x85EBCA77u ^ (c + 0x165667B1u) * 0xC2B2AE3Du;
    h ^= h >> 15;
    h *= 0x2C1B3C6Du;
    h ^= h >> 12;
    h *= 0x297A2D39u;
    h ^= h >> 15;
    return (h >> 8) * (1.0f / 16777216.0f);
}

uint32_t KeyId(const std::string & key)
{
    uint32_t h = 2166136261u;
    for (char c : key) h = (h ^ static_cast<uint8_t>(c)) * 16777619u;
    return h;
}

// A texture: 32 x 32 RGBA8, 2D, cube (6 layers), or 3D (32 deep).
Img MakeTexture(const std::string & kind, const std::string & content, std::vector<Buf> & staging)
{
    Img im;
    const uint32_t n = 32;
    const bool cube = kind == "cube" || kind == "cubearray" || kind == "2darray";   // 2darray: a cube read as 6 layers
    const bool three = kind == "3d";
    const uint32_t layers = cube ? 6 : 1, depth = three ? n : 1;
    VkImageCreateInfo ci = {VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    ci.imageType = three ? VK_IMAGE_TYPE_3D : VK_IMAGE_TYPE_2D;
    ci.flags = cube && kind != "2darray" ? VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT : 0;
    ci.format = VK_FORMAT_R8G8B8A8_UNORM;
    ci.extent = {n, n, depth};
    ci.mipLevels = 1;
    ci.arrayLayers = layers;
    ci.samples = VK_SAMPLE_COUNT_1_BIT;
    ci.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    vkCreateImage(device, &ci, nullptr, &im.image);
    VkMemoryRequirements req;
    vkGetImageMemoryRequirements(device, im.image, &req);
    VkMemoryAllocateInfo ai = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    ai.allocationSize = req.size;
    ai.memoryTypeIndex = MemoryType(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    vkAllocateMemory(device, &ai, nullptr, &im.mem);
    vkBindImageMemory(device, im.image, im.mem, 0);
    VkImageViewCreateInfo vi = {VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    vi.image = im.image;
    vi.viewType = three ? VK_IMAGE_VIEW_TYPE_3D
                : kind == "cube" ? VK_IMAGE_VIEW_TYPE_CUBE
                : kind == "cubearray" ? VK_IMAGE_VIEW_TYPE_CUBE_ARRAY
                : kind == "2darray" ? VK_IMAGE_VIEW_TYPE_2D_ARRAY : VK_IMAGE_VIEW_TYPE_2D;
    vi.format = ci.format;
    vi.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, layers};
    vkCreateImageView(device, &vi, nullptr, &im.view);

    const size_t bytes = size_t(n) * n * depth * layers * 4;
    Buf b = MakeBuf(bytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
    // rand:K@w2y is rand:K with each texel's .w copied into .y (the PS4 packs lightmaps so).
    const size_t at = content.find('@');
    const bool w2y = at != std::string::npos && content.compare(at, std::string::npos, "@w2y") == 0;
    const uint32_t seed = content.rfind("rand:", 0) == 0 ? KeyId(content.substr(0, at)) : 0;
    for (size_t i = 0; i < bytes; i++)
    {
        uint8_t v;
        if (content == "white") v = 255;
        else if (content == "flatnormal") v = (i % 4 == 0 || i % 4 == 1) ? 128 : 255;
        else if (cube)
        {
            // The texel's direction (Vulkan's cube face table), then a smooth function of it.
            const uint32_t face = static_cast<uint32_t>(i / (n * n * 4)), x = (i / 4) % n, y = (i / 4 / n) % n;
            const float s = 2.0f * (x + 0.5f) / n - 1.0f, t = 2.0f * (y + 0.5f) / n - 1.0f;
            const float dirs[6][3] = {{1, -t, -s}, {-1, -t, s}, {s, 1, t}, {s, -1, -t}, {s, -t, 1}, {-s, -t, -1}};
            const float * d = dirs[face];
            const float len = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
            const uint32_t c = static_cast<uint32_t>(i % 4);
            float dot = 0;
            for (uint32_t k = 0; k < 3; k++) dot += d[k] / len * (Rand(seed, c, 11 + k) * 2.0f - 1.0f);
            v = static_cast<uint8_t>((0.5f + 0.45f * sinf(dot + 6.2832f * Rand(seed, c, 17))) * 255.0f + 0.5f);
        }
        else v = static_cast<uint8_t>(Rand(seed, static_cast<uint32_t>(i), 7) * 256.0f);
        b.mapped[i] = v;
    }
    if (w2y)
        for (size_t i = 0; i + 3 < bytes; i += 4) b.mapped[i + 1] = b.mapped[i + 3];
    ToGeneral(im.image, layers);
    VkBufferImageCopy c = {};
    c.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, layers};
    c.imageExtent = {n, n, depth};
    vkCmdCopyBufferToImage(cb, b.buffer, im.image, VK_IMAGE_LAYOUT_GENERAL, 1, &c);
    staging.push_back(b);
    return im;
}

struct Binding
{
    uint32_t set, binding;
    VkDescriptorType type;
    std::string kind, content;     // textures: 2d/cube/cubearray/3d and rand:K/white/flatnormal;
                                   // buffers: ubo/ssbo and main/zero/hex:..; samplers: plain/cmp
    uint32_t size = 0;
};

struct Input
{
    uint32_t location;
    std::string mask, key;
};

struct Side
{
    std::string frag;
    uint32_t push = 0;
    std::vector<Binding> bindings;
    std::vector<Input> inputs;
};

struct Test
{
    std::string name;
    Side side[2];
};

VkShaderModule Module(const std::vector<uint32_t> & words)
{
    VkShaderModuleCreateInfo ci = {VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    ci.codeSize = words.size() * 4;
    ci.pCode = words.data();
    VkShaderModule m = VK_NULL_HANDLE;
    vkCreateShaderModule(device, &ci, nullptr, &m);
    return m;
}

bool ReadSpirv(const std::string & path, std::vector<uint32_t> & out)
{
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    std::string s((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    if (s.size() < 20 || s.size() % 4) return false;
    out.resize(s.size() / 4);
    memcpy(out.data(), s.data(), s.size());
    return out[0] == 0x07230203u;
}

int g_size = 64;
uint32_t g_seed = 1;
const float kSentinel = -12345.0f;
// How far apart two results may be: a little over one step of an 8-bit target, since GPUs filter
// textures with 8-bit weights (a cube lookup and the PS4's own face maths land within that).
const float kTolerance = 1.25f / 255.0f;
std::vector<uint8_t> g_main;        // the random constant buffer bytes both sides read
VkShaderModule g_vert;
VkDescriptorPool g_pool;
Buf g_target;                       // read back here
Img g_targetImage;

// Draws one side into the target and reads it back into `out` (RGBA float per point).
std::string DrawSide(const Side & s, std::vector<float> & out)
{
    std::vector<uint32_t> words;
    if (!ReadSpirv(s.frag, words)) return "no SPIR-V at " + s.frag;
    VkShaderModule frag = Module(words);
    if (!frag) return "shader module rejected";

    std::vector<Buf> buffers;
    std::vector<Img> images;
    std::vector<VkSampler> samplers;
    BeginCb();

    // descriptor set layouts: sets 0-2 for the pixel shader, set 3 the feed's data
    std::map<uint32_t, std::vector<VkDescriptorSetLayoutBinding>> sets;
    for (const Binding & b : s.bindings)
    {
        VkDescriptorSetLayoutBinding lb = {};
        lb.binding = b.binding;
        lb.descriptorType = b.type;
        lb.descriptorCount = 1;
        lb.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
        sets[b.set].push_back(lb);
    }
    VkDescriptorSetLayoutBinding feedBinding = {0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT, nullptr};
    sets[3].push_back(feedBinding);
    VkDescriptorSetLayout layouts[4] = {};
    for (uint32_t i = 0; i < 4; i++)
    {
        VkDescriptorSetLayoutCreateInfo ci = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        ci.bindingCount = static_cast<uint32_t>(sets[i].size());
        ci.pBindings = sets[i].data();
        vkCreateDescriptorSetLayout(device, &ci, nullptr, &layouts[i]);
    }
    VkPushConstantRange range = {VK_SHADER_STAGE_FRAGMENT_BIT, 0, s.push};
    VkPipelineLayoutCreateInfo pl = {VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    pl.setLayoutCount = 4;
    pl.pSetLayouts = layouts;
    pl.pushConstantRangeCount = s.push ? 1 : 0;
    pl.pPushConstantRanges = &range;
    VkPipelineLayout layout;
    vkCreatePipelineLayout(device, &pl, nullptr, &layout);

    VkPipelineShaderStageCreateInfo stages[2] = {{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO},
                                                 {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO}};
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = g_vert;
    stages[0].pName = "main";
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = frag;
    stages[1].pName = "main";
    VkPipelineVertexInputStateCreateInfo vin = {VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    VkPipelineInputAssemblyStateCreateInfo ia = {VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
    ia.topology = VK_PRIMITIVE_TOPOLOGY_POINT_LIST;
    VkPipelineViewportStateCreateInfo vp = {VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
    vp.viewportCount = vp.scissorCount = 1;
    VkPipelineRasterizationStateCreateInfo rs = {VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    rs.polygonMode = VK_POLYGON_MODE_FILL;
    rs.lineWidth = 1;
    VkPipelineMultisampleStateCreateInfo ms = {VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    VkPipelineColorBlendAttachmentState att = {};
    att.colorWriteMask = 0xf;
    VkPipelineColorBlendStateCreateInfo cbs = {VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    cbs.attachmentCount = 1;
    cbs.pAttachments = &att;
    VkDynamicState dyn[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo ds = {VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    ds.dynamicStateCount = 2;
    ds.pDynamicStates = dyn;
    VkFormat fmt = VK_FORMAT_R32G32B32A32_SFLOAT;
    VkPipelineRenderingCreateInfo ri = {VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
    ri.colorAttachmentCount = 1;
    ri.pColorAttachmentFormats = &fmt;
    VkGraphicsPipelineCreateInfo gp = {VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
    gp.pNext = &ri;
    gp.stageCount = 2;
    gp.pStages = stages;
    gp.pVertexInputState = &vin;
    gp.pInputAssemblyState = &ia;
    gp.pViewportState = &vp;
    gp.pRasterizationState = &rs;
    gp.pMultisampleState = &ms;
    gp.pColorBlendState = &cbs;
    gp.pDynamicState = &ds;
    gp.layout = layout;
    VkPipeline pipe = VK_NULL_HANDLE;
    std::string why;
    if (vkCreateGraphicsPipelines(device, VK_NULL_HANDLE, 1, &gp, nullptr, &pipe) != VK_SUCCESS) why = "pipeline rejected";

    // descriptor sets
    vkResetDescriptorPool(device, g_pool, 0);
    VkDescriptorSet dsets[4] = {};
    VkDescriptorSetAllocateInfo dai = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    dai.descriptorPool = g_pool;
    dai.descriptorSetCount = 4;
    dai.pSetLayouts = layouts;
    vkAllocateDescriptorSets(device, &dai, dsets);
    std::vector<VkWriteDescriptorSet> writes;
    std::vector<VkDescriptorBufferInfo> bufInfo;
    std::vector<VkDescriptorImageInfo> imgInfo;
    bufInfo.reserve(s.bindings.size() + 1);
    imgInfo.reserve(s.bindings.size());
    for (const Binding & b : s.bindings)
    {
        VkWriteDescriptorSet w = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        w.dstSet = dsets[b.set];
        w.dstBinding = b.binding;
        w.descriptorCount = 1;
        w.descriptorType = b.type;
        if (b.type == VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER || b.type == VK_DESCRIPTOR_TYPE_STORAGE_BUFFER)
        {
            Buf buf = MakeBuf(b.size ? b.size : 16, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
            memset(buf.mapped, 0, buf.size);
            if (b.content == "main")
                memcpy(buf.mapped, g_main.data(), std::min<size_t>(buf.size, g_main.size()));
            else if (b.content.rfind("hex:", 0) == 0)
                for (size_t i = 0; i + 1 < b.content.size() - 4 && i / 2 < buf.size; i += 2)
                    buf.mapped[i / 2] = static_cast<uint8_t>(strtoul(b.content.substr(4 + i, 2).c_str(), nullptr, 16));
            buffers.push_back(buf);
            bufInfo.push_back({buf.buffer, 0, VK_WHOLE_SIZE});
            w.pBufferInfo = &bufInfo.back();
        }
        else if (b.type == VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE)
        {
            images.push_back(MakeTexture(b.kind, b.content, buffers));
            imgInfo.push_back({VK_NULL_HANDLE, images.back().view, VK_IMAGE_LAYOUT_GENERAL});
            w.pImageInfo = &imgInfo.back();
        }
        else
        {
            VkSamplerCreateInfo si = {VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
            si.magFilter = si.minFilter = b.kind == "nearest" ? VK_FILTER_NEAREST : VK_FILTER_LINEAR;
            si.addressModeU = si.addressModeV = si.addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT;
            si.maxLod = 0;
            si.compareEnable = b.kind == "cmp";
            si.compareOp = VK_COMPARE_OP_LESS_OR_EQUAL;
            VkSampler smp;
            vkCreateSampler(device, &si, nullptr, &smp);
            samplers.push_back(smp);
            imgInfo.push_back({smp, VK_NULL_HANDLE, VK_IMAGE_LAYOUT_UNDEFINED});
            w.pImageInfo = &imgInfo.back();
        }
        writes.push_back(w);
    }
    // the feed: 30 values per point, each input's components where this side reads them
    const uint32_t points = static_cast<uint32_t>(g_size * g_size);
    Buf feed = MakeBuf(16 + size_t(points) * 30 * 16, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
    memset(feed.mapped, 0, feed.size);
    reinterpret_cast<uint32_t *>(feed.mapped)[0] = static_cast<uint32_t>(g_size);
    float * v = reinterpret_cast<float *>(feed.mapped + 16);
    for (uint32_t p = 0; p < points; p++)
        for (const Input & in : s.inputs)
        {
            if (in.location >= 30) continue;
            const uint32_t key = KeyId(in.key);
            if (in.key == "@fragcoord")
            {
                const float pos[4] = {(p % g_size) + 0.5f, (p / g_size) + 0.5f, 0.5f, 1.0f};
                int c = 0;
                for (char m : in.mask)
                    v[(p * 30 + in.location) * 4 + (m == 'x' ? 0 : m == 'y' ? 1 : m == 'z' ? 2 : 3)] = pos[c++];
                continue;
            }
            int c = 0;
            for (char m : in.mask)
            {
                int lane = m == 'x' ? 0 : m == 'y' ? 1 : m == 'z' ? 2 : 3;
                v[(p * 30 + in.location) * 4 + lane] = Rand(g_seed ^ key, p, static_cast<uint32_t>(c++));
            }
        }
    buffers.push_back(feed);
    bufInfo.push_back({feed.buffer, 0, VK_WHOLE_SIZE});
    VkWriteDescriptorSet fw = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    fw.dstSet = dsets[3];
    fw.dstBinding = 0;
    fw.descriptorCount = 1;
    fw.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    fw.pBufferInfo = &bufInfo.back();
    writes.push_back(fw);
    vkUpdateDescriptorSets(device, static_cast<uint32_t>(writes.size()), writes.data(), 0, nullptr);

    // clear to the sentinel, draw, read back
    VkClearColorValue clear = {};
    for (float & f : clear.float32) f = kSentinel;
    VkImageSubresourceRange whole = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    Barrier();
    vkCmdClearColorImage(cb, g_targetImage.image, VK_IMAGE_LAYOUT_GENERAL, &clear, 1, &whole);
    Barrier();
    if (pipe)
    {
        VkRenderingAttachmentInfo ca = {VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
        ca.imageView = g_targetImage.view;
        ca.imageLayout = VK_IMAGE_LAYOUT_GENERAL;
        ca.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
        ca.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        VkRenderingInfo rinfo = {VK_STRUCTURE_TYPE_RENDERING_INFO};
        rinfo.renderArea = {{0, 0}, {static_cast<uint32_t>(g_size), static_cast<uint32_t>(g_size)}};
        rinfo.layerCount = 1;
        rinfo.colorAttachmentCount = 1;
        rinfo.pColorAttachments = &ca;
        vkCmdBeginRendering(cb, &rinfo);
        vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
        vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 0, 4, dsets, 0, nullptr);
        if (s.push)
        {
            std::vector<uint8_t> zeros(s.push);
            vkCmdPushConstants(cb, layout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, s.push, zeros.data());
        }
        VkViewport view = {0, 0, static_cast<float>(g_size), static_cast<float>(g_size), 0, 1};
        VkRect2D sc = {{0, 0}, {static_cast<uint32_t>(g_size), static_cast<uint32_t>(g_size)}};
        vkCmdSetViewport(cb, 0, 1, &view);
        vkCmdSetScissor(cb, 0, 1, &sc);
        vkCmdDraw(cb, points, 1, 0, 0);
        vkCmdEndRendering(cb);
    }
    Barrier();
    VkBufferImageCopy c = {};
    c.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    c.imageExtent = {static_cast<uint32_t>(g_size), static_cast<uint32_t>(g_size), 1};
    vkCmdCopyImageToBuffer(cb, g_targetImage.image, VK_IMAGE_LAYOUT_GENERAL, g_target.buffer, 1, &c);
    SubmitCb();
    out.assign(reinterpret_cast<float *>(g_target.mapped), reinterpret_cast<float *>(g_target.mapped) + points * 4);

    if (pipe) vkDestroyPipeline(device, pipe, nullptr);
    vkDestroyPipelineLayout(device, layout, nullptr);
    for (VkDescriptorSetLayout l : layouts) vkDestroyDescriptorSetLayout(device, l, nullptr);
    vkDestroyShaderModule(device, frag, nullptr);
    for (Buf & b : buffers) FreeBuf(b);
    for (Img & im : images)
    {
        vkDestroyImageView(device, im.view, nullptr);
        vkDestroyImage(device, im.image, nullptr);
        vkFreeMemory(device, im.mem, nullptr);
    }
    for (VkSampler smp : samplers) vkDestroySampler(device, smp, nullptr);
    return why;
}

void RunTest(const Test & t)
{
    std::vector<float> a, b;
    std::string wa = DrawSide(t.side[0], a), wb = DrawSide(t.side[1], b);
    if (!wa.empty() || !wb.empty())
    {
        printf("%s failed 0 0 %s%s%s\n", t.name.c_str(), wa.empty() ? "" : ("a: " + wa).c_str(),
               !wa.empty() && !wb.empty() ? "; " : "", wb.empty() ? "" : ("b: " + wb).c_str());
        fflush(stdout);
        return;
    }
    size_t differ = 0, discard = 0, drawn = 0;
    float worst = 0;
    bool unit = true;          // side a stays in [0, 1]: clamp side b as a UNORM target would
    for (size_t p = 0; p < a.size() / 4 && unit; p++)
    {
        if (a[p * 4] == kSentinel && a[p * 4 + 3] == kSentinel) continue;
        for (int c = 0; c < 4; c++) unit = unit && a[p * 4 + c] >= 0.0f && a[p * 4 + c] <= 1.0f;
    }
    if (unit)
        for (size_t p = 0; p < b.size() / 4; p++)
            if (!(b[p * 4] == kSentinel && b[p * 4 + 3] == kSentinel))
                for (int c = 0; c < 4; c++) b[p * 4 + c] = b[p * 4 + c] != b[p * 4 + c] ? 0.0f : fminf(fmaxf(b[p * 4 + c], 0.0f), 1.0f);
    for (size_t p = 0; p < a.size() / 4; p++)
    {
        const bool ka = a[p * 4] == kSentinel && a[p * 4 + 3] == kSentinel;
        const bool kb = b[p * 4] == kSentinel && b[p * 4 + 3] == kSentinel;
        if (ka != kb)
        {
            discard++;
            continue;
        }
        if (ka) continue;
        drawn++;
        bool bad = false;
        for (int c = 0; c < 4; c++)
        {
            float x = a[p * 4 + c], y = b[p * 4 + c];
            if (isnan(x) && isnan(y)) continue;
            float e = fabsf(x - y) / (1.0f + fabsf(y));
            if (!(e <= kTolerance))
            {
                bad = true;
                if (!(e <= worst)) worst = isnan(e) ? INFINITY : e;
            }
        }
        differ += bad;
    }
    if (const char * dump = getenv("D3_CHECK_DUMP"))
    {
        if (strstr(t.name.c_str(), dump))
        {
            int shown = 0;
            for (size_t p = 0; p < a.size() / 4 && shown < 12; p++)
            {
                bool same = true;
                for (int c = 0; c < 4; c++) same = same && (a[p * 4 + c] == b[p * 4 + c] || fabsf(a[p * 4 + c] - b[p * 4 + c]) < 1e-3f);
                if (same) continue;
                shown++;
                fprintf(stderr, "%s pixel %zu: a %g %g %g %g | b %g %g %g %g\n", t.name.c_str(), p, a[p * 4], a[p * 4 + 1],
                        a[p * 4 + 2], a[p * 4 + 3], b[p * 4], b[p * 4 + 1], b[p * 4 + 2], b[p * 4 + 3]);
            }
        }
    }
    const char * verdict = discard ? "discard" : differ ? "differs" : drawn ? "ok" : "untested";
    printf("%s %s %zu %g drawn=%zu discard-mismatch=%zu clamped=%d\n", t.name.c_str(), verdict, differ + discard, worst, drawn,
           discard, unit ? 1 : 0);
    fflush(stdout);
}

}  // namespace

int main(int argc, char ** argv)
{
    if (argc < 2)
    {
        fprintf(stderr, "usage: %s JOBFILE\n", argv[0]);
        return 1;
    }
#ifdef _WIN32
    HMODULE lib = LoadLibraryA("vulkan-1.dll");
    if (lib) gipa = reinterpret_cast<PFN_vkGetInstanceProcAddr>(GetProcAddress(lib, "vkGetInstanceProcAddr"));
#else
    void * lib = dlopen("libvulkan.so.1", RTLD_NOW);
    if (lib) gipa = reinterpret_cast<PFN_vkGetInstanceProcAddr>(dlsym(lib, "vkGetInstanceProcAddr"));
#endif
    if (!gipa)
    {
        fprintf(stderr, "no Vulkan loader\n");
        return 1;
    }
    vkCreateInstance_ = reinterpret_cast<PFN_vkCreateInstance>(gipa(VK_NULL_HANDLE, "vkCreateInstance"));
    VkApplicationInfo app = {VK_STRUCTURE_TYPE_APPLICATION_INFO};
    app.apiVersion = VK_API_VERSION_1_3;
    VkInstanceCreateInfo ici = {VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    ici.pApplicationInfo = &app;
    const char * layers[] = {"VK_LAYER_KHRONOS_validation"};
    if (getenv("D3_VALIDATE"))
    {
        ici.enabledLayerCount = 1;
        ici.ppEnabledLayerNames = layers;
    }
    if (vkCreateInstance_(&ici, nullptr, &instance) != VK_SUCCESS)
    {
        fprintf(stderr, "no Vulkan 1.3 instance\n");
        return 1;
    }
#define D3_LOAD(name) name = reinterpret_cast<PFN_##name>(gipa(instance, #name));
    D3_FUNCS(D3_LOAD)
    uint32_t n = 0;
    vkEnumeratePhysicalDevices(instance, &n, nullptr);
    std::vector<VkPhysicalDevice> gpus(n);
    vkEnumeratePhysicalDevices(instance, &n, gpus.data());
    if (!n)
    {
        fprintf(stderr, "no GPU\n");
        return 1;
    }
    const char * pick = getenv("D3_CHECK_GPU");
    gpu = gpus[pick ? std::min<uint32_t>(atoi(pick), n - 1) : 0];
    VkPhysicalDeviceProperties props;
    vkGetPhysicalDeviceProperties(gpu, &props);
    fprintf(stderr, "GPU: %s\n", props.deviceName);
    vkGetPhysicalDeviceMemoryProperties(gpu, &memory);
    float priority = 1;
    VkDeviceQueueCreateInfo qci = {VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
    qci.queueCount = 1;
    qci.pQueuePriorities = &priority;
    VkPhysicalDeviceVulkan13Features v13 = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
    v13.dynamicRendering = VK_TRUE;
    VkPhysicalDeviceFeatures2 f2 = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
    f2.pNext = &v13;
    f2.features.imageCubeArray = VK_TRUE;
    VkDeviceCreateInfo dci = {VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
    dci.pNext = &f2;
    dci.queueCreateInfoCount = 1;
    dci.pQueueCreateInfos = &qci;
    if (vkCreateDevice(gpu, &dci, nullptr, &device) != VK_SUCCESS)
    {
        fprintf(stderr, "no device\n");
        return 1;
    }
#define D3_LOAD_DEVICE(name) if (auto f = vkGetDeviceProcAddr(device, #name)) name = reinterpret_cast<PFN_##name>(f);
    D3_FUNCS(D3_LOAD_DEVICE)
    vkGetDeviceQueue(device, 0, 0, &queue);
    VkCommandPoolCreateInfo pci = {VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    pci.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    VkCommandPool pool;
    vkCreateCommandPool(device, &pci, nullptr, &pool);
    VkCommandBufferAllocateInfo cai = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    cai.commandPool = pool;
    cai.commandBufferCount = 1;
    vkAllocateCommandBuffers(device, &cai, &cb);
    VkDescriptorPoolSize sizes[] = {{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 64}, {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 64},
                                    {VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 64}, {VK_DESCRIPTOR_TYPE_SAMPLER, 64}};
    VkDescriptorPoolCreateInfo dpi = {VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    dpi.maxSets = 8;
    dpi.poolSizeCount = 4;
    dpi.pPoolSizes = sizes;
    vkCreateDescriptorPool(device, &dpi, nullptr, &g_pool);
    g_vert = Module(std::vector<uint32_t>(kFeedVertSpirv, kFeedVertSpirv + sizeof kFeedVertSpirv / 4));

    std::ifstream job(argv[1]);
    if (!job)
    {
        fprintf(stderr, "cannot read %s\n", argv[1]);
        return 1;
    }
    std::vector<std::string> lines;
    for (std::string line; std::getline(job, line);) lines.push_back(line);
    for (const std::string & line : lines)      // the settings first: they size the target
    {
        std::istringstream in(line);
        std::string w;
        in >> w;
        if (w == "size") in >> g_size;
        else if (w == "seed") in >> g_seed;
    }
    g_size = std::max(4, std::min(g_size, 512));
    g_main.resize(16384);
    for (size_t i = 0; i < g_main.size() / 4; i++)
    {
        float f = Rand(g_seed, static_cast<uint32_t>(i), 99);
        memcpy(&g_main[i * 4], &f, 4);
    }
    {
        VkImageCreateInfo ci = {VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        ci.imageType = VK_IMAGE_TYPE_2D;
        ci.format = VK_FORMAT_R32G32B32A32_SFLOAT;
        ci.extent = {static_cast<uint32_t>(g_size), static_cast<uint32_t>(g_size), 1};
        ci.mipLevels = ci.arrayLayers = 1;
        ci.samples = VK_SAMPLE_COUNT_1_BIT;
        ci.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        vkCreateImage(device, &ci, nullptr, &g_targetImage.image);
        VkMemoryRequirements req;
        vkGetImageMemoryRequirements(device, g_targetImage.image, &req);
        VkMemoryAllocateInfo ai = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        ai.allocationSize = req.size;
        ai.memoryTypeIndex = MemoryType(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        vkAllocateMemory(device, &ai, nullptr, &g_targetImage.mem);
        vkBindImageMemory(device, g_targetImage.image, g_targetImage.mem, 0);
        VkImageViewCreateInfo vi = {VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        vi.image = g_targetImage.image;
        vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
        vi.format = ci.format;
        vi.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        vkCreateImageView(device, &vi, nullptr, &g_targetImage.view);
        BeginCb();
        ToGeneral(g_targetImage.image, 1);
        SubmitCb();
        g_target = MakeBuf(size_t(g_size) * g_size * 16, VK_BUFFER_USAGE_TRANSFER_DST_BIT);
    }

    Test t;
    Side * side = nullptr;
    for (const std::string & line : lines)
    {
        std::istringstream in(line);
        std::string w;
        if (!(in >> w) || w[0] == '#') continue;
        if (w == "test")
        {
            t = Test();
            in >> t.name;
            side = nullptr;
        }
        else if (w == "side")
        {
            std::string which;
            in >> which;
            side = &t.side[which == "b" ? 1 : 0];
        }
        else if (w == "end")
        {
            RunTest(t);
        }
        else if (!side)
        {
            continue;
        }
        else if (w == "frag")
        {
            std::getline(in >> std::ws, side->frag);
        }
        else if (w == "push")
        {
            in >> side->push;
        }
        else if (w == "cb" || w == "tex" || w == "samp")
        {
            Binding b;
            in >> b.set >> b.binding >> b.kind;
            if (w == "cb")
            {
                in >> b.size >> b.content;
                b.type = b.kind == "ubo" ? VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER : VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
            }
            else if (w == "tex")
            {
                in >> b.content;
                b.type = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
            }
            else
            {
                b.type = VK_DESCRIPTOR_TYPE_SAMPLER;
            }
            if (b.set < 3) side->bindings.push_back(b);
        }
        else if (w == "in")
        {
            Input i;
            in >> i.location >> i.mask >> i.key;
            side->inputs.push_back(i);
        }
    }
    return 0;
}
