// Tries the Vulkan renderer's FSR 3 upscaling (src/gfx/vulkan/vk_fsr3.cpp) without the game:
// renders a made-up scene at 1280x720 into a bigger "window texture", with the camera panning
// and the jitter the game would add, a box that moves with the camera (as the hero does) and one
// that moves on its own (as a monster does), and lets FSR 3 build the 1920x1080 picture frame
// by frame. Writes the last frame's result, a plain stretch of the same frame and a reference
// drawn at full size with 16 samples a pixel, as .ppm files into the folder given, and prints
// how far each is from the reference. Any Vulkan 1.3 driver will do, Mesa's software one
// (lavapipe) included:
//
//   c++ -std=c++17 -O1 -Isrc/gfx/vulkan tools/vk_fsr3_test.cpp src/gfx/vulkan/vk_fsr3.cpp -ldl -o vk_fsr3_test
//   ./vk_fsr3_test out/
//   D3_TEST_DYNAMIC=1 ./vk_fsr3_test out/    (the render size moving, as with dynamic resolution)
#include "vk_fsr3.h"

#include <dlfcn.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <string>
#include <vector>

namespace {

PFN_vkGetInstanceProcAddr gipa;
#define F(name) PFN_##name name
F(vkCreateInstance); F(vkEnumeratePhysicalDevices); F(vkCreateDevice); F(vkGetDeviceProcAddr); F(vkGetDeviceQueue);
F(vkCreateCommandPool); F(vkAllocateCommandBuffers); F(vkBeginCommandBuffer); F(vkEndCommandBuffer); F(vkQueueSubmit);
F(vkQueueWaitIdle); F(vkCreateImage); F(vkGetImageMemoryRequirements); F(vkAllocateMemory); F(vkBindImageMemory);
F(vkCreateImageView); F(vkCreateBuffer); F(vkGetBufferMemoryRequirements); F(vkBindBufferMemory); F(vkMapMemory);
F(vkCmdPipelineBarrier); F(vkCmdCopyBufferToImage); F(vkCmdCopyImageToBuffer); F(vkCmdBlitImage);
F(vkGetPhysicalDeviceMemoryProperties); F(vkGetPhysicalDeviceProperties); F(vkGetPhysicalDeviceFeatures);
F(vkResetCommandBuffer);
#undef F

VkInstance instance;
VkPhysicalDevice gpu;
VkDevice device;
VkQueue queue;
VkCommandBuffer cb;
VkPhysicalDeviceMemoryProperties memory;

uint32_t MemoryType(uint32_t bits, VkMemoryPropertyFlags want)
{
    for (uint32_t i = 0; i < memory.memoryTypeCount; i++)
        if ((bits & (1u << i)) && (memory.memoryTypes[i].propertyFlags & want) == want)
            return i;
    exit(2);
}

struct Img { VkImage image; VkImageView view; VkFormat format; int w, h; };

Img MakeImg(VkFormat format, int w, int h, VkImageUsageFlags usage, VkImageAspectFlags aspect)
{
    Img im = {VK_NULL_HANDLE, VK_NULL_HANDLE, format, w, h};
    VkImageCreateInfo ci = {VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    ci.imageType = VK_IMAGE_TYPE_2D;
    ci.format = format;
    ci.extent = {(uint32_t)w, (uint32_t)h, 1};
    ci.mipLevels = ci.arrayLayers = 1;
    ci.samples = VK_SAMPLE_COUNT_1_BIT;
    ci.usage = usage;
    vkCreateImage(device, &ci, nullptr, &im.image);
    VkMemoryRequirements req;
    vkGetImageMemoryRequirements(device, im.image, &req);
    VkMemoryAllocateInfo ai = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    ai.allocationSize = req.size;
    ai.memoryTypeIndex = MemoryType(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    VkDeviceMemory mem;
    vkAllocateMemory(device, &ai, nullptr, &mem);
    vkBindImageMemory(device, im.image, mem, 0);
    VkImageViewCreateInfo vi = {VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    vi.image = im.image;
    vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
    vi.format = format;
    vi.subresourceRange = {aspect, 0, 1, 0, 1};
    vkCreateImageView(device, &vi, nullptr, &im.view);
    return im;
}

struct Buf { VkBuffer buffer; uint8_t * mapped; };
Buf MakeBuf(size_t size)
{
    Buf b;
    VkBufferCreateInfo ci = {VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    ci.size = size;
    ci.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    vkCreateBuffer(device, &ci, nullptr, &b.buffer);
    VkMemoryRequirements req;
    vkGetBufferMemoryRequirements(device, b.buffer, &req);
    VkMemoryAllocateInfo ai = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    ai.allocationSize = req.size;
    ai.memoryTypeIndex = MemoryType(req.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    VkDeviceMemory mem;
    vkAllocateMemory(device, &ai, nullptr, &mem);
    vkBindBufferMemory(device, b.buffer, mem, 0);
    vkMapMemory(device, mem, 0, size, 0, reinterpret_cast<void **>(&b.mapped));
    return b;
}

void Layout(VkImage image, VkImageAspectFlags aspect, VkImageLayout from, VkImageLayout to)
{
    VkImageMemoryBarrier b = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    b.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT;
    b.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
    b.oldLayout = from;
    b.newLayout = to;
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = image;
    b.subresourceRange = {aspect, 0, 1, 0, 1};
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
    d3fsr3::FrameDone();
}

std::vector<uint8_t> Read(const Img & im)
{
    Buf b = MakeBuf((size_t)im.w * im.h * 4);
    BeginCb();
    VkBufferImageCopy c = {};
    c.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    c.imageExtent = {(uint32_t)im.w, (uint32_t)im.h, 1};
    vkCmdCopyImageToBuffer(cb, im.image, VK_IMAGE_LAYOUT_GENERAL, b.buffer, 1, &c);
    SubmitCb();
    return std::vector<uint8_t>(b.mapped, b.mapped + (size_t)im.w * im.h * 4);
}

void Save(const std::vector<uint8_t> & rgba, int w, int h, int stride, const std::string & path)
{
    FILE * f = fopen(path.c_str(), "wb");
    fprintf(f, "P6\n%d %d\n255\n", w, h);
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++)
            fwrite(&rgba[((size_t)y * stride + x) * 4], 1, 3, f);
    fclose(f);
    printf("wrote %s\n", path.c_str());
}

// The scene: a wall 40 units away with a fine pattern, seen by a camera that pans along it;
// a box in front that stays in the middle of the screen (the hero) and one that crosses it.
const float kNear = 1.0f, kFar = 1000.0f, kFovY = 0.6f, kAspect = 16.0f / 9.0f;
const float kWall = 40.0f, kHero = 30.0f, kMonster = 25.0f;
struct Cam { float x; float monsterX; };

void Shade(const Cam & c, float ndcX, float ndcY, float rgb[3], float * dist)
{
    const float tx = tanf(kFovY * 0.5f) * kAspect, ty = tanf(kFovY * 0.5f);
    // The hero: a box in the middle of the screen, patterned in screen space.
    if (fabsf(ndcX) < 0.08f && fabsf(ndcY + 0.1f) < 0.2f)
    {
        *dist = kHero;
        const bool stripe = (fmodf((ndcY + 1.0f) * 60.0f, 1.0f) < 0.35f) != (fmodf((ndcX + 1.0f) * 40.0f, 1.0f) < 0.5f);
        rgb[0] = stripe ? 0.9f : 0.5f, rgb[1] = 0.2f, rgb[2] = 0.2f;
        return;
    }
    // The monster: moves along the wall by itself.
    const float mx = ndcX * tx * kMonster + c.x - c.monsterX, my = ndcY * ty * kMonster;
    if (fabsf(mx) < 1.2f && fabsf(my) < 2.0f)
    {
        *dist = kMonster;
        rgb[0] = 0.2f, rgb[1] = 0.6f, rgb[2] = fmodf(my * 3.0f + 10.0f, 1.0f) < 0.5f ? 0.9f : 0.3f;
        return;
    }
    const float wx = ndcX * tx * kWall + c.x, wy = ndcY * ty * kWall;
    *dist = kWall;
    const bool check = ((int)floorf(wx * 0.5f) + (int)floorf(wy * 0.5f)) & 1;
    const bool line = fmodf(fabsf(wx) * 7.0f, 1.0f) < 0.12f || fmodf(fabsf(wy) * 5.0f, 1.0f) < 0.1f;
    float v = check ? 0.6f : 0.35f;
    if (line) v = 0.95f;
    rgb[0] = v, rgb[1] = v * 0.9f, rgb[2] = v * 0.7f;
}

// The game's projection (GfxBuildPerspectiveProjectionMatrix, row vectors) times the view
// (the camera at x, looking down -z), as the game's camera holds them.
void ViewProj(float camX, double m[16])
{
    const double cot = 1.0 / tan(kFovY * 0.5), q = kFar / (kFar - kNear);
    double p[16] = {cot / kAspect, 0, 0, 0, 0, cot, 0, 0, 0, 0, -q, -1, 0, 0, -q * kNear, 0};
    double v[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, -camX, 0, 0, 1};
    for (int r = 0; r < 4; r++)
        for (int c = 0; c < 4; c++)
        {
            double s = 0;
            for (int k = 0; k < 4; k++) s += v[r * 4 + k] * p[k * 4 + c];
            m[r * 4 + c] = s;
        }
}

bool Invert(const double m[16], double out[16])
{
    double a[4][8];
    for (int r = 0; r < 4; r++)
        for (int c = 0; c < 8; c++) a[r][c] = c < 4 ? m[r * 4 + c] : (c - 4 == r ? 1 : 0);
    for (int c = 0; c < 4; c++)
    {
        int best = c;
        for (int r = c + 1; r < 4; r++) if (fabs(a[r][c]) > fabs(a[best][c])) best = r;
        if (fabs(a[best][c]) < 1e-12) return false;
        for (int k = 0; k < 8; k++) { double t = a[c][k]; a[c][k] = a[best][k]; a[best][k] = t; }
        double d = a[c][c];
        for (int k = 0; k < 8; k++) a[c][k] /= d;
        for (int r = 0; r < 4; r++)
        {
            if (r == c) continue;
            double f = a[r][c];
            for (int k = 0; k < 8; k++) a[r][k] -= f * a[c][k];
        }
    }
    for (int r = 0; r < 4; r++)
        for (int c = 0; c < 4; c++) out[r * 4 + c] = a[r][c + 4];
    return true;
}

float Halton(int index, int base)
{
    float f = 1, r = 0;
    for (int i = index; i > 0; i /= base)
    {
        f /= base;
        r += f * (i % base);
    }
    return r;
}

}  // namespace

int main(int argc, char ** argv)
{
    std::string out = argc > 1 ? argv[1] : ".";
    void * lib = dlopen("libvulkan.so.1", RTLD_NOW);
    if (!lib)
    {
        fprintf(stderr, "no libvulkan.so.1\n");
        return 1;
    }
    gipa = reinterpret_cast<PFN_vkGetInstanceProcAddr>(dlsym(lib, "vkGetInstanceProcAddr"));
    vkCreateInstance = reinterpret_cast<PFN_vkCreateInstance>(gipa(VK_NULL_HANDLE, "vkCreateInstance"));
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
    if (vkCreateInstance(&ici, nullptr, &instance) != VK_SUCCESS)
    {
        fprintf(stderr, "no Vulkan 1.3 instance\n");
        return 1;
    }
#define L(name) name = reinterpret_cast<PFN_##name>(gipa(instance, #name));
    L(vkEnumeratePhysicalDevices) L(vkCreateDevice) L(vkGetDeviceProcAddr) L(vkGetPhysicalDeviceMemoryProperties)
    L(vkGetPhysicalDeviceProperties) L(vkGetPhysicalDeviceFeatures)
    uint32_t n = 1;
    vkEnumeratePhysicalDevices(instance, &n, &gpu);
    VkPhysicalDeviceProperties props;
    vkGetPhysicalDeviceProperties(gpu, &props);
    printf("GPU: %s\n", props.deviceName);
    vkGetPhysicalDeviceMemoryProperties(gpu, &memory);
    VkPhysicalDeviceFeatures have;
    vkGetPhysicalDeviceFeatures(gpu, &have);
    if (!d3fsr3::Supported(have))
    {
        fprintf(stderr, "the GPU lacks what FSR 3 needs\n");
        return 1;
    }
    VkPhysicalDeviceFeatures want = {};
    want.shaderStorageImageWriteWithoutFormat = VK_TRUE;
    want.shaderStorageImageExtendedFormats = VK_TRUE;
    float priority = 1;
    VkDeviceQueueCreateInfo qci = {VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
    qci.queueCount = 1;
    qci.pQueuePriorities = &priority;
    VkDeviceCreateInfo dci = {VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
    dci.queueCreateInfoCount = 1;
    dci.pQueueCreateInfos = &qci;
    dci.pEnabledFeatures = &want;
    if (vkCreateDevice(gpu, &dci, nullptr, &device) != VK_SUCCESS)
    {
        fprintf(stderr, "no device\n");
        return 1;
    }
#define D(name) name = reinterpret_cast<PFN_##name>(vkGetDeviceProcAddr(device, #name));
    D(vkGetDeviceQueue) D(vkCreateCommandPool) D(vkAllocateCommandBuffers) D(vkBeginCommandBuffer) D(vkEndCommandBuffer)
    D(vkQueueSubmit) D(vkQueueWaitIdle) D(vkCreateImage) D(vkGetImageMemoryRequirements) D(vkAllocateMemory)
    D(vkBindImageMemory) D(vkCreateImageView) D(vkCreateBuffer) D(vkGetBufferMemoryRequirements) D(vkBindBufferMemory)
    D(vkMapMemory) D(vkCmdPipelineBarrier) D(vkCmdCopyBufferToImage) D(vkCmdCopyImageToBuffer) D(vkCmdBlitImage)
    D(vkResetCommandBuffer)
    vkGetDeviceQueue(device, 0, 0, &queue);
    VkCommandPoolCreateInfo pci = {VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    pci.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    VkCommandPool pool;
    vkCreateCommandPool(device, &pci, nullptr, &pool);
    VkCommandBufferAllocateInfo cai = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    cai.commandPool = pool;
    cai.commandBufferCount = 1;
    vkAllocateCommandBuffers(device, &cai, &cb);
    if (!d3fsr3::Start(gipa, instance, gpu, device))
    {
        fprintf(stderr, "FSR 3 did not start\n");
        return 1;
    }

    // The game's targets: colour and depth as big as the window texture, the 3D picture drawn
    // into the top-left part of them.
    const int ow = 1920, oh = 1080, maxRw = 1280, maxRh = 720;
    // D3_TEST_DYNAMIC=1: the render size moves below its largest as the game's dynamic
    // resolution moves it (100%, 85%, 70%, 8 frames each, the last 8 at 100% again).
    const bool dynamic = getenv("D3_TEST_DYNAMIC") != nullptr;
    const VkImageUsageFlags use = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    Img color = MakeImg(VK_FORMAT_R8G8B8A8_UNORM, ow, oh, use, VK_IMAGE_ASPECT_COLOR_BIT);
    Img depth = MakeImg(VK_FORMAT_D32_SFLOAT, ow, oh, use, VK_IMAGE_ASPECT_DEPTH_BIT);
    Img target = MakeImg(VK_FORMAT_R8G8B8A8_UNORM, ow, oh, use, VK_IMAGE_ASPECT_COLOR_BIT);
    Buf pixels = MakeBuf((size_t)ow * oh * 4), depths = MakeBuf((size_t)ow * oh * 4);
    BeginCb();
    Layout(color.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL);
    Layout(depth.image, VK_IMAGE_ASPECT_DEPTH_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL);
    Layout(target.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL);
    SubmitCb();

    const float q = kFar / (kFar - kNear);
    const int frames = argc > 2 ? atoi(argv[2]) : 32;
    const int phases = (int)(8.0f * (float)ow / maxRw * (float)ow / maxRw);
    int rw = maxRw, rh = maxRh;
    double prevVP[16];
    Cam cam = {0, 0};
    std::vector<uint8_t> stretched;
    for (int frame = 0; frame < frames; frame++)
    {
        Cam now = {frame * 0.15f, frame * 0.35f};
        if (dynamic)
        {
            static const float kShares[] = {1.0f, 0.85f, 0.7f, 0.85f};
            const float share = frame >= frames - 8 && !getenv("D3_TEST_DYNAMIC_END") ? 1.0f : kShares[(frame / 8) % 4];
            rw = (int)(maxRw * share + 0.5f);
            rh = (int)(maxRh * share + 0.5f);
        }
        const float jx = Halton(frame % phases + 1, 2) - 0.5f, jy = Halton(frame % phases + 1, 3) - 0.5f;
        const float jndcX = 2.0f * jx / rw, jndcY = -2.0f * jy / rh;
        for (int y = 0; y < rh; y++)
            for (int x = 0; x < rw; x++)
            {
                const float ndcX = ((x + 0.5f) / rw) * 2 - 1 - jndcX, ndcY = 1 - ((y + 0.5f) / rh) * 2 - jndcY;
                float rgb[3], dist;
                Shade(now, ndcX, ndcY, rgb, &dist);
                uint8_t * p = pixels.mapped + ((size_t)y * ow + x) * 4;
                p[0] = (uint8_t)(rgb[0] * 255), p[1] = (uint8_t)(rgb[1] * 255), p[2] = (uint8_t)(rgb[2] * 255), p[3] = 255;
                const float d = q * (1.0f - kNear / dist);
                memcpy(depths.mapped + ((size_t)y * ow + x) * 4, &d, 4);
            }
        double vp[16], inv[16], r[16];
        ViewProj(now.x, vp);
        Invert(vp, inv);
        const double * pv = frame ? prevVP : vp;
        for (int i = 0; i < 4; i++)
            for (int j = 0; j < 4; j++)
            {
                double s = 0;
                for (int k = 0; k < 4; k++) s += inv[i * 4 + k] * pv[k * 4 + j];
                r[i * 4 + j] = s;
            }
        memcpy(prevVP, vp, sizeof vp);
        d3fsr3::Frame f = {};
        f.color = {color.image, color.view, color.format, ow, oh};
        f.depth = {depth.image, depth.view, depth.format, ow, oh};
        f.target = target.image;
        f.targetFormat = target.format;
        f.targetWidth = ow;
        f.targetHeight = oh;
        f.renderWidth = rw;
        f.renderHeight = rh;
        f.maxRenderWidth = maxRw;
        f.maxRenderHeight = maxRh;
        f.jitter[0] = jx;
        f.jitter[1] = jy;
        for (int i = 0; i < 16; i++) f.reproject[i] = (float)r[i];     // row-vector matrix row by row = GLSL column-major
        f.nearPlane = kNear;
        f.farPlane = kFar;
        f.fovY = kFovY;
        f.deltaMs = 16.6f;
        f.reset = frame == 0;
        // The hero stays in the middle of the screen, as the game's camera follows them (set
        // D3_TEST_NO_HERO to see the pass without it). Their "cylinder" here: x within 1.6 of
        // the camera's, from 29 to 31 away, up from -2.9 to 1.1 (the game's has z up; here y is).
        f.hero = !getenv("D3_TEST_NO_HERO");
        {
            const double toHero[16] = {1 / 1.6, 0, 0, 0, 0, 0, 1 / 4.0, 0, 0, 1, 0, 0, -now.x / 1.6, kHero, 2.9 / 4.0, 1};
            for (int i = 0; i < 4; i++)
                for (int j = 0; j < 4; j++)
                {
                    double s = 0;
                    for (int k = 0; k < 4; k++) s += inv[i * 4 + k] * toHero[k * 4 + j];
                    f.heroLocal[i * 4 + j] = (float)s;
                }
        }
        f.heroFloor = 0.0f;
        BeginCb();
        VkBufferImageCopy c = {};
        c.bufferRowLength = ow;
        c.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        c.imageExtent = {(uint32_t)rw, (uint32_t)rh, 1};
        vkCmdCopyBufferToImage(cb, pixels.buffer, color.image, VK_IMAGE_LAYOUT_GENERAL, 1, &c);
        c.imageSubresource.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
        vkCmdCopyBufferToImage(cb, depths.buffer, depth.image, VK_IMAGE_LAYOUT_GENERAL, 1, &c);
        Layout(color.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL);
        const bool ok = d3fsr3::Upscale(cb, f);
        SubmitCb();
        if (!ok)
        {
            fprintf(stderr, "frame %d: FSR 3 did not run\n", frame);
            return 1;
        }
        cam = now;
    }
    std::vector<uint8_t> fsr = Read(target);
    // A plain stretch of the last frame, on the CPU (bilinear).
    std::vector<uint8_t> src(pixels.mapped, pixels.mapped + (size_t)ow * oh * 4);
    stretched.assign((size_t)ow * oh * 4, 255);
    for (int y = 0; y < oh; y++)
        for (int x = 0; x < ow; x++)
        {
            float sx = (x + 0.5f) * rw / ow - 0.5f, sy = (y + 0.5f) * rh / oh - 0.5f;
            int x0 = (int)floorf(sx), y0 = (int)floorf(sy);
            float fx = sx - x0, fy = sy - y0;
            for (int ch = 0; ch < 3; ch++)
            {
                auto at = [&](int xx, int yy) {
                    xx = xx < 0 ? 0 : xx >= rw ? rw - 1 : xx;
                    yy = yy < 0 ? 0 : yy >= rh ? rh - 1 : yy;
                    return (float)src[((size_t)yy * ow + xx) * 4 + ch];
                };
                float v = (at(x0, y0) * (1 - fx) + at(x0 + 1, y0) * fx) * (1 - fy) + (at(x0, y0 + 1) * (1 - fx) + at(x0 + 1, y0 + 1) * fx) * fy;
                stretched[((size_t)y * ow + x) * 4 + ch] = (uint8_t)(v + 0.5f);
            }
        }
    // The reference: the last frame drawn at full size, 16 samples a pixel.
    std::vector<uint8_t> ref((size_t)ow * oh * 4, 255);
    for (int y = 0; y < oh; y++)
        for (int x = 0; x < ow; x++)
        {
            float sum[3] = {0, 0, 0};
            for (int s = 0; s < 16; s++)
            {
                const float ox = (s % 4 + 0.5f) / 4, oy = (s / 4 + 0.5f) / 4;
                float rgb[3], dist;
                Shade(cam, ((x + ox) / ow) * 2 - 1, 1 - ((y + oy) / oh) * 2, rgb, &dist);
                for (int ch = 0; ch < 3; ch++) sum[ch] += (float)(uint8_t)(rgb[ch] * 255);
            }
            for (int ch = 0; ch < 3; ch++) ref[((size_t)y * ow + x) * 4 + ch] = (uint8_t)(sum[ch] / 16 + 0.5f);
        }
    auto error = [&](const std::vector<uint8_t> & img, int x0, int y0, int x1, int y1) {
        double e = 0;
        long count = 0;
        for (int y = y0; y < y1; y++)
            for (int x = x0; x < x1; x++)
                for (int ch = 0; ch < 3; ch++, count++)
                {
                    double d = (double)img[((size_t)y * ow + x) * 4 + ch] - ref[((size_t)y * ow + x) * 4 + ch];
                    e += d * d;
                }
        return sqrt(e / count);
    };
    printf("error against the reference (RMS of 255), whole picture: FSR 3 %.2f, stretch %.2f\n", error(fsr, 0, 0, ow, oh),
           error(stretched, 0, 0, ow, oh));
    printf("  the wall (top band): FSR 3 %.2f, stretch %.2f\n", error(fsr, 0, 0, ow, oh / 4), error(stretched, 0, 0, ow, oh / 4));
    printf("  the hero (middle): FSR 3 %.2f, stretch %.2f\n", error(fsr, ow / 2 - 60, oh / 2 - 60, ow / 2 + 60, oh / 2 + 200),
           error(stretched, ow / 2 - 60, oh / 2 - 60, ow / 2 + 60, oh / 2 + 200));
    printf("  the monster and its trail (right): FSR 3 %.2f, stretch %.2f\n", error(fsr, 1220, 400, 1500, 680),
           error(stretched, 1220, 400, 1500, 680));
    Save(fsr, ow, oh, ow, out + "/fsr3.ppm");
    Save(stretched, ow, oh, ow, out + "/stretch.ppm");
    Save(ref, ow, oh, ow, out + "/reference.ppm");
    return 0;
}
