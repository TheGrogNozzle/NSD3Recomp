// Dynamic resolution (settings dynamic_res and dynamic_res_min; Options > Video): the Switch's
// own variable resolution, which draws the 3D picture smaller when the GPU falls behind and
// stretches it over the window texture, as the Switch does in busy fights. The HUD stays at
// full size.
//
//   dynamic_res      on/off (off unless set)
//   dynamic_res_min  the smallest the 3D picture gets, in percent each way (-1 or unset: the
//                    Switch's 70; 50 to 100)
//
// The game's controller (CGameVariableResUpdate, X/Client/CGame.cpp) averages the GPU's frame
// time over 8 frames and every 8 frames moves the size 5% toward a GPU time of 14.25 to
// 15.25 ms, the Switch's 60 frames a second with a little room. Two things kept it from ever
// acting on the PC:
//
// - It reads the frame time from the game's GPU timers (DeviceFrameTimeUs), whose timestamps
//   the renderers answer with the time the commands were recorded, not drawn. That is the
//   CPU's time and nearly always short, so the picture stayed full size. The renderers measure
//   the GPU's real time (d3_gpu_frame_us: Vulkan timestamp queries, Metal's GPUStartTime and
//   GPUEndTime), and D3ModGpuFrameUs hands the game that instead.
// - The target was fixed at 60 frames a second. D3ModVariableResTarget sets it from the frame
//   cap (or, with vsync and no cap, the display's refresh rate): the same 85.5 to 91.5% of a
//   frame the Switch allowed.
//
// Off (or with no GPU time to go by) the smallest size is 100%, so nothing changes.
// While FSR 3 is on it sets the 3D picture's size itself (src/mods/fsr3.cpp), so this does
// nothing then.
#include <stdint.h>
#include <stdio.h>

#include "../compat/d3_mod_settings.h"

// The GPU's time for the last frame it finished, in microseconds; negative when unknown.
// Weak: headless builds draw nothing and have none.
extern "C" __attribute__((weak)) int d3_gpu_frame_us(void);
// Frames a second presenting is paced to, 0 for none (src/gfx/null/nvn_null.cpp).
extern "C" __attribute__((weak)) int d3_present_cap(void);
// The display's refresh rate, 0 when unknown (src/host/window.cpp).
extern "C" __attribute__((weak)) int d3_window_refresh(void);

namespace {

// What the pacer answers for a "none" frame cap with vsync off (kMostFps, src/gfx/null/nvn_null.cpp).
const int kNoCapFps = 360;

bool sHaveGpuTime()
{
    return d3_gpu_frame_us && d3_gpu_frame_us() >= 0;
}

}  // namespace

// Renderer features (src/mods/mod_rows.h); 8: FSR 3, which then sets the 3D picture's size.
extern "C" __attribute__((weak)) int d3_renderer_filters(void);

namespace {

bool sFsr3On()
{
    return d3_mod_int("fsr3", 0) > 0 && d3_renderer_filters && (d3_renderer_filters() & 8);
}

}  // namespace

// The frame time the game's controller reads: the GPU's own, where the renderer measures it.
uint32_t D3ModGpuFrameUs(uint32_t dwGame)
{
    if (!d3_gpu_frame_us)
    {
        return dwGame;
    }
    const int nUs = d3_gpu_frame_us();
    return nUs >= 0 ? static_cast<uint32_t>(nUs) : dwGame;
}

// Called by the controller before it compares: the target GPU time and the smallest size.
// Off, the smallest size is the full size, so the picture stays as it was: the game's own
// switch (CGameVariableResEnabled) is left on, as it always was here, so the 3D picture is
// placed exactly as before.
// While it is on, d3.log gets a line every 10 seconds or so with the size and GPU time.
void D3ModVariableResTarget(uint32_t * pdwMinUs, uint32_t * pdwMaxUs, float * pflMinPercent, float flPercent,
                            uint32_t dwAvgUs)
{
    static int snFrame = 0;
    static uint32_t sdwMinUs = 14250, sdwMaxUs = 15250;
    static float sflMinPercent = 0.7f;
    // Settings are looked up a few times a second, not every frame.
    if (snFrame++ % 30 == 0)
    {
        // With no cap (0 with vsync, the pacer's 360 without) aim for the display's refresh
        // rate: aiming for 360 would draw at the lowest size however fast the game already is.
        int nFps = d3_present_cap ? d3_present_cap() : 60;
        if (nFps <= 0 || nFps >= kNoCapFps)
        {
            nFps = d3_window_refresh ? d3_window_refresh() : 0;
        }
        if (nFps <= 0)
        {
            nFps = 60;
        }
        const double flFrameUs = 1000000.0 / nFps;
        sdwMinUs = static_cast<uint32_t>(flFrameUs * 0.855);    // 14.25 ms of the Switch's 16.67
        sdwMaxUs = static_cast<uint32_t>(flFrameUs * 0.915);    // 15.25 ms
        int nMin = d3_mod_int("dynamic_res_min", -1);
        if (nMin < 0)
        {
            nMin = 70;
        }
        nMin = nMin < 50 ? 50 : nMin > 100 ? 100 : nMin;
        if (!d3_mod_on("dynamic_res") || !sHaveGpuTime())
        {
            nMin = 100;
        }
        sflMinPercent = nMin / 100.0f;
        if (nMin < 100 && snFrame % 600 == 1 && !sFsr3On())
        {
            fprintf(stderr, "dynamic_res: drawing at %.0f%% (GPU %.1f ms, aiming for %.1f-%.1f ms, lowest %d%%)\n",
                    flPercent * 100.0f, dwAvgUs / 1000.0, sdwMinUs / 1000.0, sdwMaxUs / 1000.0, nMin);
        }
    }
    *pdwMinUs = sdwMinUs;
    *pdwMaxUs = sdwMaxUs;
    *pflMinPercent = sflMinPercent;
}
