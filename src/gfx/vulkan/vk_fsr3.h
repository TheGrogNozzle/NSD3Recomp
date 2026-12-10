// AMD FidelityFX FSR 3 upscaling for the Vulkan renderer (src/gfx/vulkan/vk_fsr3.cpp): the 3D
// picture is drawn smaller, with the camera moved by a fraction of a pixel each frame (the
// jitter, src/mods/fsr3.cpp), and FSR 3 builds the full-size picture from this frame and the
// ones before it. Kept apart from nvn_vulkan.cpp, with its own Vulkan functions, so that it can
// be tried on its own (tools/vk_fsr3_test.cpp).
#pragma once

#define VK_NO_PROTOTYPES
#include <vulkan/vulkan.h>

namespace d3fsr3 {

// An image FSR reads, in the GENERAL layout, with a view for sampling (the depth aspect for depth).
struct Source
{
    VkImage image;
    VkImageView view;
    VkFormat format;
    int width, height;
};

struct Frame
{
    Source color;               // the game's picture: the 3D part at 0, 0, renderWidth x renderHeight
    Source depth;               // its depth, 0 near and 1 far
    VkImage target;             // where the full-size picture goes (GENERAL layout), from 0, 0
    VkFormat targetFormat;
    int targetWidth, targetHeight;
    int renderWidth, renderHeight;
    int maxRenderWidth, maxRenderHeight;    // the largest the render size can be (dynamic resolution); 0: the same
    float jitter[2];            // the camera's offset this frame in render pixels (x right, y down), -0.5 to 0.5
    float reproject[16];        // column-major: this frame's unjittered clip position to the previous frame's
    float nearPlane, farPlane;  // the camera's
    float fovY;                 // radians
    float deltaMs;              // since the last frame
    bool reset;                 // nothing from earlier frames applies (a new place, a cut, a size change)
    // The hero, whom the camera follows, moves on their own. heroLocal (column-major) takes this
    // frame's unjittered clip position to the hero's own space: x and y within 1 of 0 inside their
    // cylinder, z 0 at their feet and 1 at their top. Pixels inside it, above heroFloor (so the
    // ground under them is left out), move by heroMotion (last frame's place minus this one's,
    // 0 to 1 units).
    bool hero;
    float heroLocal[16];
    float heroFloor;
    float heroMotion[2];
};

// Loads the functions and makes the passes. False (and every call after does nothing) when
// something cannot be made or the GPU lacks what the passes need.
bool Start(PFN_vkGetInstanceProcAddr getInstanceProcAddr, VkInstance instance, VkPhysicalDevice gpu, VkDevice device);
void Stop();

// What the device must have enabled for the passes (vkCreateDevice): shaderStorageImageWriteWithoutFormat
// and shaderStorageImageExtendedFormats. False when the GPU has not got them.
bool Supported(const VkPhysicalDeviceFeatures & have);

// The GPU has finished the frame that last used `slot` (0 to kSlots - 1, the renderer's frames in
// flight): its descriptor sets and constants can be reused, and the passes recorded next use them.
constexpr int kSlots = 3;
void FrameDone(int slot = 0);

// Records the passes: `frame.target` gets the upscaled picture. False when they could not run
// (the caller then leaves the picture as the game drew it).
bool Upscale(VkCommandBuffer cb, const Frame & frame);

}  // namespace d3fsr3
