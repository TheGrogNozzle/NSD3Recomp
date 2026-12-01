// SPDX-License-Identifier: GPL-3.0-or-later
// FXAA's pixel shader for the PS4-only route (tools/ps4shader/direct.py). The PS4 build does its
// anti-aliasing another way (its pixel shaders here are empty stand-ins), while the game (the
// Switch's) draws this pass with PostFX FSAA RGBL's vertex shader: this passes the image
// through unchanged, with no anti-aliasing.
#include <metal_stdlib>
using namespace metal;

struct d3_fragment_out
{
    float4 color [[color(0)]];
};

fragment d3_fragment_out d3_fragment(float4 position [[position]], texture2d<float> image [[texture(0)]],
                                     sampler imageSampler [[sampler(0)]])
{
    float2 uv = position.xy / float2(image.get_width(), image.get_height());
    d3_fragment_out out;
    out.color = image.sample(imageSampler, uv);
    return out;
}
