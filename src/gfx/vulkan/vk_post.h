// Passes the Vulkan renderer draws over the game's picture (src/gfx/vulkan/vk_post.cpp):
// AMD FidelityFX FSR 1 upscaling (EASU) and sharpening (RCAS) when the picture is shown, and
// the picture filters (src/mods/filters.cpp: looks, ambient occlusion, fog, outlines) before
// the HUD is drawn. Kept apart from nvn_vulkan.cpp so that it can be tried on its own
// (tools/vk_post_test.cpp), with its own Vulkan functions.
#pragma once

#define VK_NO_PROTOTYPES
#include <vulkan/vulkan.h>

namespace d3post {

// An image the passes read: in the GENERAL layout, with a view for sampling (no swizzle).
struct Source
{
    VkImage image;
    VkImageView view;
    VkFormat format;
    int width, height;
};

// The picture filters' settings, as src/mods/filters.cpp passes them (D3SceneFilters).
struct Filters
{
    int look;
    float strength;
    float vignette, grain, fringe, crt, pixel;
    float tiltshift, ao, fog, outline;
    int upscale;
    float proj[4];
    int width, height;
    int colorblind;
};

// Loads the functions and makes the shaders. False (and every call after does nothing) when
// something cannot be made.
bool Start(PFN_vkGetInstanceProcAddr getInstanceProcAddr, VkInstance instance, VkPhysicalDevice gpu, VkDevice device);
void Stop();

// The GPU has finished the frame that last used `slot` (0 to kSlots - 1, the renderer's frames in
// flight): its descriptor sets can be used again, and the passes recorded next use them.
constexpr int kSlots = 3;
void FrameDone(int slot = 0);

// The window's images are about to be destroyed (their drawing views go with them).
void SwapchainChanged();

// Draws `source` into `target` (a window image in the TRANSFER_DST_OPTIMAL layout, left in it)
// at x, y, w, h: with FSR 1 when `fsr` is set and the picture is made bigger, then sharpened
// by RCAS with `sharpen` (0 for none, 1 for the most). False when neither applies or the
// passes are not available: the caller then copies the picture across itself.
bool Present(VkCommandBuffer cb, const Source & source, VkImage target, VkFormat targetFormat, int x, int y, int w, int h,
             bool fsr, float sharpen);

// The picture filters over `color` (in the GENERAL layout; `colorAttach` a view to draw into
// it), with the scene's depth (or none). False when there was nothing to do.
bool SceneFilters(VkCommandBuffer cb, const Source & color, VkImageView colorAttach, const Source * depth, const Filters & f,
                  float seconds, int debug);

}  // namespace d3post
