// SPDX-License-Identifier: GPL-3.0-or-later
// Gamma correction's pixel shader for the PS4-only route (tools/ps4shader/direct.py). The PS4's
// looks each channel up in a ramp texture the game (the Switch's) never makes; this does what
// the Switch's does: the image at this pixel, each colour channel raised to the power the game
// sets in CBMain's Constant0.x (buffer 3, as the reflection direct.py writes binds it).
#include <metal_stdlib>
using namespace metal;

struct d3_fragment_out
{
    float4 color [[color(0)]];
};

fragment d3_fragment_out d3_fragment(float4 position [[position]], const device float4 * cbMain [[buffer(3)]],
                                     texture2d<float> image [[texture(0)]], sampler imageSampler [[sampler(0)]])
{
    float2 uv = position.xy / float2(image.get_width(), image.get_height());
    float4 c = image.sample(imageSampler, uv);
    d3_fragment_out out;
    out.color = float4(exp2(log2(c.rgb) * cbMain[0].x), c.a);
    return out;
}
