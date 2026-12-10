// Passes the Vulkan renderer draws over the game's picture: FSR 1 and RCAS when it is shown,
// and the picture filters before the HUD (see vk_post.h).
//
// FSR 1 (AMD FidelityFX Super Resolution 1.0, MIT licence, post/LICENSE-FidelityFX-FSR.txt):
// EASU scales the picture to the size it is shown at, reading it with gathers and keeping
// edges sharp where a plain stretch blurs them; RCAS then sharpens it. The shaders include
// AMD's ffx_a.h and ffx_fsr1.h unchanged; their constants are worked out here the way
// FsrEasuCon and FsrRcasCon do. The shaders are compiled ahead of time into post_spirv.inc
// (tools/post_shaders.py), so building needs no shader compiler.
//
// Every image here stays in the GENERAL layout, as in nvn_vulkan.cpp, with a full barrier
// between passes. Descriptor sets come from a pool that is emptied once the GPU has finished
// the frame (FrameDone).
#include "vk_post.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <map>
#include <utility>
#include <vector>

namespace d3post {
namespace {

#include "post/post_spirv.inc"

#define D3_POST_INSTANCE(X) X(vkGetPhysicalDeviceMemoryProperties) X(vkGetDeviceProcAddr)
#define D3_POST_DEVICE(X)                                                                                         \
    X(vkCreateShaderModule) X(vkDestroyShaderModule) X(vkCreateDescriptorSetLayout) X(vkDestroyDescriptorSetLayout) \
    X(vkCreatePipelineLayout) X(vkDestroyPipelineLayout) X(vkCreateGraphicsPipelines) X(vkDestroyPipeline)        \
    X(vkCreateDescriptorPool) X(vkDestroyDescriptorPool) X(vkResetDescriptorPool) X(vkAllocateDescriptorSets)     \
    X(vkUpdateDescriptorSets) X(vkCreateSampler) X(vkDestroySampler) X(vkCreateImage) X(vkDestroyImage)          \
    X(vkGetImageMemoryRequirements) X(vkAllocateMemory) X(vkFreeMemory) X(vkBindImageMemory) X(vkCreateImageView) \
    X(vkDestroyImageView) X(vkCmdPipelineBarrier) X(vkCmdBeginRendering) X(vkCmdEndRendering) X(vkCmdBindPipeline) \
    X(vkCmdBindDescriptorSets) X(vkCmdPushConstants) X(vkCmdSetViewport) X(vkCmdSetScissor) X(vkCmdDraw)          \
    X(vkCmdBlitImage) X(vkCmdCopyImage) X(vkDeviceWaitIdle)

#define D3_POST_DECLARE(name) PFN_##name name;
D3_POST_INSTANCE(D3_POST_DECLARE)
D3_POST_DEVICE(D3_POST_DECLARE)

enum Program { kEasu, kRcas, kCopy, kAo, kFilter, kPrograms };

bool g_started, g_failed;
VkDevice g_device;
VkPhysicalDeviceMemoryProperties g_memory;
VkShaderModule g_vertex, g_fragment[kPrograms];
VkDescriptorSetLayout g_setLayout;
VkPipelineLayout g_layout;
VkDescriptorPool g_pools[kSlots];
VkDescriptorPool g_pool;                // the slot being recorded's (FrameDone)
VkSampler g_linear, g_nearest;
std::map<std::pair<int, VkFormat>, VkPipeline> g_pipelines;
std::map<VkImage, VkImageView> g_targetViews;     // views for drawing into the window's images

// An image of the passes' own.
struct Owned
{
    VkImage image = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;
    VkFormat format = VK_FORMAT_UNDEFINED;
    int width = 0, height = 0;
    bool general = false;       // moved to the GENERAL layout yet
};
Owned g_scaled;     // EASU's output, before RCAS
Owned g_picture;    // a copy of the game's picture, which the filter pass reads
Owned g_ao;         // ambient occlusion, half size

void Drop(Owned & o)
{
    if (o.view) vkDestroyImageView(g_device, o.view, nullptr);
    if (o.image) vkDestroyImage(g_device, o.image, nullptr);
    if (o.memory) vkFreeMemory(g_device, o.memory, nullptr);
    o = Owned{};
}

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

// `o` at this size and format, made again when either changes (the GPU must be done with
// the old one: the caller's frames are waited for).
bool Ensure(Owned & o, VkFormat format, int w, int h, VkImageUsageFlags usage)
{
    if (o.image && o.format == format && o.width == w && o.height == h)
    {
        return true;
    }
    if (o.image)
    {
        vkDeviceWaitIdle(g_device);
        Drop(o);
    }
    VkImageCreateInfo ci = {VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    ci.imageType = VK_IMAGE_TYPE_2D;
    ci.format = format;
    ci.extent = {static_cast<uint32_t>(w), static_cast<uint32_t>(h), 1};
    ci.mipLevels = ci.arrayLayers = 1;
    ci.samples = VK_SAMPLE_COUNT_1_BIT;
    ci.tiling = VK_IMAGE_TILING_OPTIMAL;
    ci.usage = usage | VK_IMAGE_USAGE_SAMPLED_BIT;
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
    vi.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    if (vkCreateImageView(g_device, &vi, nullptr, &o.view) != VK_SUCCESS)
    {
        o.view = VK_NULL_HANDLE;
        Drop(o);
        return false;
    }
    o.format = format;
    o.width = w;
    o.height = h;
    o.general = false;
    return true;
}

void ToGeneral(VkCommandBuffer cb, Owned & o)
{
    if (o.general)
    {
        return;
    }
    VkImageMemoryBarrier b = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    b.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
    b.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    b.newLayout = VK_IMAGE_LAYOUT_GENERAL;
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = o.image;
    b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0, nullptr, 1, &b);
    o.general = true;
}

void Barrier(VkCommandBuffer cb)
{
    VkMemoryBarrier b = {VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    b.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT;
    b.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
    vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 1, &b, 0, nullptr, 0, nullptr);
}

void Transition(VkCommandBuffer cb, VkImage image, VkImageLayout from, VkImageLayout to)
{
    VkImageMemoryBarrier b = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    b.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT;
    b.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
    b.oldLayout = from;
    b.newLayout = to;
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = image;
    b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0, nullptr, 1, &b);
}

VkShaderModule Module(const uint32_t * code, size_t bytes)
{
    VkShaderModuleCreateInfo ci = {VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    ci.codeSize = bytes;
    ci.pCode = code;
    VkShaderModule m = VK_NULL_HANDLE;
    return vkCreateShaderModule(g_device, &ci, nullptr, &m) == VK_SUCCESS ? m : VK_NULL_HANDLE;
}

VkPipeline PipelineFor(int program, VkFormat format)
{
    auto known = g_pipelines.find({program, format});
    if (known != g_pipelines.end())
    {
        return known->second;
    }
    VkPipelineShaderStageCreateInfo stages[2] = {{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO},
                                                 {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO}};
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = g_vertex;
    stages[0].pName = "main";
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = g_fragment[program];
    stages[1].pName = "main";
    VkPipelineVertexInputStateCreateInfo vi = {VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    VkPipelineInputAssemblyStateCreateInfo ia = {VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
    ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkPipelineViewportStateCreateInfo vp = {VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
    vp.viewportCount = vp.scissorCount = 1;
    VkPipelineRasterizationStateCreateInfo rs = {VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    rs.polygonMode = VK_POLYGON_MODE_FILL;
    rs.cullMode = VK_CULL_MODE_NONE;
    rs.lineWidth = 1.0f;
    VkPipelineMultisampleStateCreateInfo ms = {VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    VkPipelineDepthStencilStateCreateInfo ds = {VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
    VkPipelineColorBlendAttachmentState ba = {};
    ba.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    VkPipelineColorBlendStateCreateInfo cbs = {VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    cbs.attachmentCount = 1;
    cbs.pAttachments = &ba;
    VkDynamicState dyn[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dy = {VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    dy.dynamicStateCount = 2;
    dy.pDynamicStates = dyn;
    VkPipelineRenderingCreateInfo ri = {VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
    ri.colorAttachmentCount = 1;
    ri.pColorAttachmentFormats = &format;
    VkGraphicsPipelineCreateInfo gp = {VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
    gp.pNext = &ri;
    gp.stageCount = 2;
    gp.pStages = stages;
    gp.pVertexInputState = &vi;
    gp.pInputAssemblyState = &ia;
    gp.pViewportState = &vp;
    gp.pRasterizationState = &rs;
    gp.pMultisampleState = &ms;
    gp.pDepthStencilState = &ds;
    gp.pColorBlendState = &cbs;
    gp.pDynamicState = &dy;
    gp.layout = g_layout;
    VkPipeline p = VK_NULL_HANDLE;
    if (vkCreateGraphicsPipelines(g_device, VK_NULL_HANDLE, 1, &gp, nullptr, &p) != VK_SUCCESS)
    {
        fprintf(stderr, "post: could not make pass %d for format %d\n", program, static_cast<int>(format));
        p = VK_NULL_HANDLE;
    }
    g_pipelines[{program, format}] = p;
    return p;
}

// One full-screen pass of `program` into `target` (drawn at x, y, w, h; a window image is in
// COLOR_ATTACHMENT_OPTIMAL by then, anything else in GENERAL), reading up to three images.
bool Draw(VkCommandBuffer cb, int program, VkImageView target, VkFormat format, VkImageLayout layout, int x, int y, int w, int h,
          VkImageView t0, VkImageView t1, VkImageView t2, const void * constants, uint32_t size)
{
    VkPipeline pipeline = PipelineFor(program, format);
    if (!pipeline)
    {
        return false;
    }
    VkDescriptorSetAllocateInfo ai = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    ai.descriptorPool = g_pool;
    ai.descriptorSetCount = 1;
    ai.pSetLayouts = &g_setLayout;
    VkDescriptorSet set;
    if (vkAllocateDescriptorSets(g_device, &ai, &set) != VK_SUCCESS)
    {
        return false;
    }
    VkDescriptorImageInfo images[3] = {{g_linear, t0, VK_IMAGE_LAYOUT_GENERAL},
                                       {g_nearest, t1 ? t1 : t0, VK_IMAGE_LAYOUT_GENERAL},
                                       {g_linear, t2 ? t2 : t0, VK_IMAGE_LAYOUT_GENERAL}};
    VkWriteDescriptorSet writes[3];
    for (int i = 0; i < 3; i++)
    {
        writes[i] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        writes[i].dstSet = set;
        writes[i].dstBinding = static_cast<uint32_t>(i);
        writes[i].descriptorCount = 1;
        writes[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        writes[i].pImageInfo = &images[i];
    }
    vkUpdateDescriptorSets(g_device, 3, writes, 0, nullptr);
    VkRenderingAttachmentInfo ca = {VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
    ca.imageView = target;
    ca.imageLayout = layout;
    ca.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
    ca.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    VkRenderingInfo ri = {VK_STRUCTURE_TYPE_RENDERING_INFO};
    ri.renderArea = {{x, y}, {static_cast<uint32_t>(w), static_cast<uint32_t>(h)}};
    ri.layerCount = 1;
    ri.colorAttachmentCount = 1;
    ri.pColorAttachments = &ca;
    vkCmdBeginRendering(cb, &ri);
    vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
    vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, g_layout, 0, 1, &set, 0, nullptr);
    vkCmdPushConstants(cb, g_layout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, size, constants);
    VkViewport viewport = {static_cast<float>(x), static_cast<float>(y), static_cast<float>(w), static_cast<float>(h), 0.0f, 1.0f};
    vkCmdSetViewport(cb, 0, 1, &viewport);
    vkCmdSetScissor(cb, 0, 1, &ri.renderArea);
    vkCmdDraw(cb, 3, 1, 0, 0);
    vkCmdEndRendering(cb);
    Barrier(cb);
    return true;
}

uint32_t Bits(float f)
{
    uint32_t u;
    memcpy(&u, &f, sizeof u);
    return u;
}

// FsrEasuCon (ffx_fsr1.h) for the whole of an inW x inH picture shown at outW x outH.
struct EasuConstants { uint32_t con[4][4]; int32_t offset[4]; };
EasuConstants EasuCon(float inW, float inH, float outW, float outH, int x, int y)
{
    EasuConstants c = {};
    c.con[0][0] = Bits(inW / outW);
    c.con[0][1] = Bits(inH / outH);
    c.con[0][2] = Bits(0.5f * inW / outW - 0.5f);
    c.con[0][3] = Bits(0.5f * inH / outH - 0.5f);
    c.con[1][0] = Bits(1.0f / inW);
    c.con[1][1] = Bits(1.0f / inH);
    c.con[1][2] = Bits(1.0f / inW);
    c.con[1][3] = Bits(-1.0f / inH);
    c.con[2][0] = Bits(-1.0f / inW);
    c.con[2][1] = Bits(2.0f / inH);
    c.con[2][2] = Bits(1.0f / inW);
    c.con[2][3] = Bits(2.0f / inH);
    c.con[3][0] = Bits(0.0f);
    c.con[3][1] = Bits(4.0f / inH);
    c.offset[0] = x;
    c.offset[1] = y;
    return c;
}

// FsrRcasCon: sharpness in stops below the most (0 is the sharpest); only the 32-bit value is
// read by the float shader.
struct RcasConstants { uint32_t con[4]; int32_t offset[4]; };
RcasConstants RcasCon(float stops, int x, int y)
{
    RcasConstants c = {};
    c.con[0] = Bits(exp2f(-stops));
    c.offset[0] = x;
    c.offset[1] = y;
    return c;
}

VkImageView TargetView(VkImage image, VkFormat format)
{
    auto known = g_targetViews.find(image);
    if (known != g_targetViews.end())
    {
        return known->second;
    }
    VkImageViewCreateInfo vi = {VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    vi.image = image;
    vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
    vi.format = format;
    vi.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    VkImageView view = VK_NULL_HANDLE;
    if (vkCreateImageView(g_device, &vi, nullptr, &view) != VK_SUCCESS)
    {
        return VK_NULL_HANDLE;
    }
    g_targetViews[image] = view;
    return view;
}

}  // namespace

bool Start(PFN_vkGetInstanceProcAddr getInstanceProcAddr, VkInstance instance, VkPhysicalDevice gpu, VkDevice device)
{
    if (g_started || g_failed)
    {
        return g_started;
    }
    g_failed = true;
    g_device = device;
#define D3_POST_LOAD_INSTANCE(name) name = reinterpret_cast<PFN_##name>(getInstanceProcAddr(instance, #name));
    D3_POST_INSTANCE(D3_POST_LOAD_INSTANCE)
#define D3_POST_LOAD_DEVICE(name) name = reinterpret_cast<PFN_##name>(vkGetDeviceProcAddr(device, #name));
    D3_POST_DEVICE(D3_POST_LOAD_DEVICE)
#define D3_POST_CHECK(name) if (!name) { fprintf(stderr, "post: no %s\n", #name); return false; }
    D3_POST_INSTANCE(D3_POST_CHECK)
    D3_POST_DEVICE(D3_POST_CHECK)
    vkGetPhysicalDeviceMemoryProperties(gpu, &g_memory);

    g_vertex = Module(kPostVertexSpirv, sizeof kPostVertexSpirv);
    g_fragment[kEasu] = Module(kEasuSpirv, sizeof kEasuSpirv);
    g_fragment[kRcas] = Module(kRcasSpirv, sizeof kRcasSpirv);
    g_fragment[kCopy] = Module(kCopySpirv, sizeof kCopySpirv);
    g_fragment[kAo] = Module(kAoSpirv, sizeof kAoSpirv);
    g_fragment[kFilter] = Module(kFilterSpirv, sizeof kFilterSpirv);
    for (VkShaderModule m : g_fragment)
    {
        if (!m)
        {
            fprintf(stderr, "post: a shader was refused\n");
            return false;
        }
    }
    if (!g_vertex)
    {
        return false;
    }
    VkDescriptorSetLayoutBinding binds[3];
    for (int i = 0; i < 3; i++)
    {
        binds[i] = {static_cast<uint32_t>(i), VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
    }
    VkDescriptorSetLayoutCreateInfo sl = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    sl.bindingCount = 3;
    sl.pBindings = binds;
    if (vkCreateDescriptorSetLayout(g_device, &sl, nullptr, &g_setLayout) != VK_SUCCESS)
    {
        return false;
    }
    VkPushConstantRange range = {VK_SHADER_STAGE_FRAGMENT_BIT, 0, 96};
    VkPipelineLayoutCreateInfo pl = {VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    pl.setLayoutCount = 1;
    pl.pSetLayouts = &g_setLayout;
    pl.pushConstantRangeCount = 1;
    pl.pPushConstantRanges = &range;
    if (vkCreatePipelineLayout(g_device, &pl, nullptr, &g_layout) != VK_SUCCESS)
    {
        return false;
    }
    VkDescriptorPoolSize size = {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 3 * 64};
    VkDescriptorPoolCreateInfo dp = {VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    dp.maxSets = 64;
    dp.poolSizeCount = 1;
    dp.pPoolSizes = &size;
    for (VkDescriptorPool & pool : g_pools)
    {
        if (vkCreateDescriptorPool(g_device, &dp, nullptr, &pool) != VK_SUCCESS)
        {
            return false;
        }
    }
    g_pool = g_pools[0];
    VkSamplerCreateInfo si = {VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    si.magFilter = si.minFilter = VK_FILTER_LINEAR;
    si.addressModeU = si.addressModeV = si.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    si.maxLod = 0.25f;
    if (vkCreateSampler(g_device, &si, nullptr, &g_linear) != VK_SUCCESS)
    {
        return false;
    }
    si.magFilter = si.minFilter = VK_FILTER_NEAREST;
    if (vkCreateSampler(g_device, &si, nullptr, &g_nearest) != VK_SUCCESS)
    {
        return false;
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
    SwapchainChanged();
    Drop(g_scaled);
    Drop(g_picture);
    Drop(g_ao);
    for (auto & p : g_pipelines)
    {
        if (p.second) vkDestroyPipeline(g_device, p.second, nullptr);
    }
    g_pipelines.clear();
    vkDestroySampler(g_device, g_linear, nullptr);
    vkDestroySampler(g_device, g_nearest, nullptr);
    for (VkDescriptorPool & pool : g_pools)
    {
        vkDestroyDescriptorPool(g_device, pool, nullptr);
        pool = VK_NULL_HANDLE;
    }
    vkDestroyPipelineLayout(g_device, g_layout, nullptr);
    vkDestroyDescriptorSetLayout(g_device, g_setLayout, nullptr);
    vkDestroyShaderModule(g_device, g_vertex, nullptr);
    for (VkShaderModule m : g_fragment)
    {
        vkDestroyShaderModule(g_device, m, nullptr);
    }
    g_started = false;
}

void FrameDone(int slot)
{
    if (g_started && slot >= 0 && slot < kSlots)
    {
        vkResetDescriptorPool(g_device, g_pools[slot], 0);
        g_pool = g_pools[slot];
    }
}

void SwapchainChanged()
{
    for (auto & v : g_targetViews)
    {
        vkDestroyImageView(g_device, v.second, nullptr);
    }
    g_targetViews.clear();
}

bool Present(VkCommandBuffer cb, const Source & source, VkImage target, VkFormat targetFormat, int x, int y, int w, int h,
             bool fsr, float sharpen)
{
    const bool bigger = w > source.width || h > source.height;
    const bool easu = fsr && bigger;
    const bool rcas = sharpen > 0.0f;
    if (!g_started || (!easu && !rcas) || w <= 0 || h <= 0)
    {
        return false;
    }
    VkImageView targetView = TargetView(target, targetFormat);
    if (!targetView)
    {
        return false;
    }
    // What RCAS (or the final copy) reads: a picture as big as the output.
    VkImageView full = source.view;
    if (easu || (bigger || w != source.width || h != source.height))
    {
        if (!Ensure(g_scaled, VK_FORMAT_R8G8B8A8_UNORM, w, h,
                    VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT))
        {
            return false;
        }
        ToGeneral(cb, g_scaled);
        if (easu)
        {
            EasuConstants c = EasuCon(static_cast<float>(source.width), static_cast<float>(source.height), static_cast<float>(w),
                                      static_cast<float>(h), 0, 0);
            if (!Draw(cb, kEasu, g_scaled.view, g_scaled.format, VK_IMAGE_LAYOUT_GENERAL, 0, 0, w, h, source.view, VK_NULL_HANDLE,
                      VK_NULL_HANDLE, &c, sizeof c))
            {
                return false;
            }
        }
        else
        {
            // Sharpening only, of a picture shown at another size: stretched first, as the
            // present would have, then sharpened at the size it is seen.
            VkImageBlit blit = {};
            blit.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
            blit.srcOffsets[1] = {source.width, source.height, 1};
            blit.dstSubresource = blit.srcSubresource;
            blit.dstOffsets[1] = {w, h, 1};
            vkCmdBlitImage(cb, source.image, VK_IMAGE_LAYOUT_GENERAL, g_scaled.image, VK_IMAGE_LAYOUT_GENERAL, 1, &blit,
                           VK_FILTER_LINEAR);
            Barrier(cb);
        }
        full = g_scaled.view;
    }
    Transition(cb, target, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    bool drawn;
    if (rcas)
    {
        // Settings 0.25 to 1 are 2 to 0 stops below the sharpest.
        const float s = sharpen > 1.0f ? 1.0f : sharpen;
        RcasConstants c = RcasCon((1.0f - s) * 2.0f, x, y);
        drawn = Draw(cb, kRcas, targetView, targetFormat, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, x, y, w, h, full, VK_NULL_HANDLE,
                     VK_NULL_HANDLE, &c, sizeof c);
    }
    else
    {
        RcasConstants c = RcasCon(0, x, y);
        drawn = Draw(cb, kCopy, targetView, targetFormat, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, x, y, w, h, full, VK_NULL_HANDLE,
                     VK_NULL_HANDLE, &c, sizeof c);
    }
    Transition(cb, target, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    return drawn;
}

bool SceneFilters(VkCommandBuffer cb, const Source & color, VkImageView colorAttach, const Source * depth, const Filters & f,
                  float seconds, int debug)
{
    if (!g_started || !colorAttach)
    {
        return false;
    }
    if (depth && (depth->width < f.width || depth->height < f.height))
    {
        depth = nullptr;        // not the scene's
    }
    const bool useDepth = depth && (f.ao > 0 || f.fog > 0 || f.outline > 0);
    struct { float a[4], b[4], c[4], proj[4], size[4], d[4]; } gpu = {};
    gpu.a[0] = static_cast<float>(f.look);
    if (debug == 1) gpu.a[0] = 100;     // D3_FILTER_DEBUG=ao: the ambient occlusion alone
    if (debug == 2) gpu.a[0] = 101;     // =depth: the distance in bands of 20
    gpu.a[1] = f.strength;
    gpu.a[2] = f.vignette;
    gpu.a[3] = f.grain;
    gpu.b[0] = f.fringe;
    gpu.b[1] = f.crt;
    gpu.b[2] = f.pixel;
    gpu.b[3] = f.tiltshift;
    gpu.c[0] = useDepth ? f.ao : 0;
    gpu.c[1] = useDepth ? f.fog : 0;
    gpu.c[2] = useDepth ? f.outline : 0;
    gpu.c[3] = fmodf(seconds, 1000.0f);
    memcpy(gpu.proj, f.proj, sizeof gpu.proj);
    gpu.size[0] = static_cast<float>(color.width);
    gpu.size[1] = static_cast<float>(color.height);
    gpu.size[2] = static_cast<float>(f.width > 0 ? f.width : (depth ? depth->width : color.width));
    gpu.size[3] = static_cast<float>(f.height > 0 ? f.height : (depth ? depth->height : color.height));
    gpu.d[0] = static_cast<float>(f.colorblind);
    gpu.d[1] = color.format == VK_FORMAT_R8G8B8A8_SRGB || color.format == VK_FORMAT_B8G8R8A8_SRGB ? 1.0f : 0.0f;

    if (!Ensure(g_picture, color.format, color.width, color.height, VK_IMAGE_USAGE_TRANSFER_DST_BIT))
    {
        return false;
    }
    ToGeneral(cb, g_picture);
    VkImageCopy copy = {};
    copy.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    copy.dstSubresource = copy.srcSubresource;
    copy.extent = {static_cast<uint32_t>(color.width), static_cast<uint32_t>(color.height), 1};
    vkCmdCopyImage(cb, color.image, VK_IMAGE_LAYOUT_GENERAL, g_picture.image, VK_IMAGE_LAYOUT_GENERAL, 1, &copy);
    Barrier(cb);
    VkImageView depthView = useDepth ? depth->view : VK_NULL_HANDLE;
    VkImageView aoView = VK_NULL_HANDLE;
    if (gpu.c[0] > 0)
    {
        const int w = (color.width + 1) / 2, h = (color.height + 1) / 2;
        if (Ensure(g_ao, VK_FORMAT_R8_UNORM, w, h, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT))
        {
            ToGeneral(cb, g_ao);
            if (Draw(cb, kAo, g_ao.view, g_ao.format, VK_IMAGE_LAYOUT_GENERAL, 0, 0, w, h, g_picture.view, depthView, g_picture.view,
                     &gpu, sizeof gpu))
            {
                aoView = g_ao.view;
            }
        }
        if (!aoView)
        {
            gpu.c[0] = 0;
        }
    }
    return Draw(cb, kFilter, colorAttach, color.format, VK_IMAGE_LAYOUT_GENERAL, 0, 0, color.width, color.height, g_picture.view,
                depthView, aoView, &gpu, sizeof gpu);
}

}  // namespace d3post
