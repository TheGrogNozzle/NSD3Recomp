// SPDX-License-Identifier: GPL-3.0-or-later
// FXAA's pixel shader for the PS4-only route (tools/ps4shader/direct.py). The PS4 build does its
// anti-aliasing another way (its pixel shaders here are empty stand-ins), while the game (the
// Switch's) draws this pass with PostFX FSAA RGBL's vertex shader, so it is written here: fast
// approximate anti-aliasing of the finished image, in the usual three steps.
//
//   1. A pixel whose neighbours differ little in brightness is left alone.
//   2. Otherwise the edge through it is found (horizontal or vertical, and on which side), and
//      followed both ways to its ends; the nearer end says how far across the edge this pixel
//      is, and the image is read that far toward the other side.
//   3. A pixel standing out from all eight neighbours (a thin line, a lone dot) is also
//      blended with them, a little.
#include <metal_stdlib>
using namespace metal;

struct d3_fragment_out
{
    float4 color [[color(0)]];
};

namespace {

constexpr sampler kLinear(filter::linear, address::clamp_to_edge);

// Brightness, computed from the colour: the RGBL pass's alpha is not relied on.
float Luma(texture2d<float> image, float2 uv)
{
    return dot(image.sample(kLinear, uv).rgb, float3(0.299, 0.587, 0.114));
}

constexpr constant float kEdgeMin = 0.0312;     // ignore a contrast below this...
constexpr constant float kEdgeRatio = 0.125;    // ...or below this share of the brightest neighbour
constexpr constant float kSubpixel = 0.75;      // how much a lone pixel is blended
constexpr constant int kSteps = 12;
constant float kStep[kSteps] = {1.0, 1.0, 1.0, 1.0, 1.0, 1.5, 2.0, 2.0, 2.0, 2.0, 4.0, 8.0};

}  // namespace

fragment d3_fragment_out d3_fragment(float4 position [[position]], texture2d<float> image [[texture(0)]],
                                     sampler imageSampler [[sampler(0)]])
{
    const float2 texel = 1.0 / float2(image.get_width(), image.get_height());
    const float2 uv = position.xy * texel;
    d3_fragment_out out;
    out.color = image.sample(kLinear, uv);

    const float m = Luma(image, uv);
    const float n = Luma(image, uv + float2(0, -texel.y));
    const float s = Luma(image, uv + float2(0, texel.y));
    const float w = Luma(image, uv + float2(-texel.x, 0));
    const float e = Luma(image, uv + float2(texel.x, 0));
    const float lo = min(m, min(min(n, s), min(w, e)));
    const float hi = max(m, max(max(n, s), max(w, e)));
    const float range = hi - lo;
    if (range < max(kEdgeMin, hi * kEdgeRatio))
    {
        return out;
    }
    const float nw = Luma(image, uv + float2(-texel.x, -texel.y));
    const float ne = Luma(image, uv + float2(texel.x, -texel.y));
    const float sw = Luma(image, uv + float2(-texel.x, texel.y));
    const float se = Luma(image, uv + float2(texel.x, texel.y));

    // Which way the edge runs: the larger second difference across rows or across columns.
    const float across = abs(n + s - 2.0 * m) * 2.0 + abs(ne + se - 2.0 * e) + abs(nw + sw - 2.0 * w);
    const float down = abs(e + w - 2.0 * m) * 2.0 + abs(ne + nw - 2.0 * n) + abs(se + sw - 2.0 * s);
    const bool horizontal = across >= down;

    // Which side of this pixel the edge is on: the steeper of the two neighbours across it.
    const float before = horizontal ? n : w;
    const float after = horizontal ? s : e;
    const float gradBefore = abs(before - m), gradAfter = abs(after - m);
    float step = horizontal ? texel.y : texel.x;
    float sideLuma;
    if (gradBefore >= gradAfter)
    {
        step = -step;
        sideLuma = 0.5 * (before + m);
    }
    else
    {
        sideLuma = 0.5 * (after + m);
    }
    const float threshold = 0.25 * max(gradBefore, gradAfter);

    // Follow the edge, halfway between this pixel and that side, until its brightness changes.
    float2 onEdge = uv;
    if (horizontal)
    {
        onEdge.y += 0.5 * step;
    }
    else
    {
        onEdge.x += 0.5 * step;
    }
    const float2 along = horizontal ? float2(texel.x, 0) : float2(0, texel.y);
    float2 uv1 = onEdge - along, uv2 = onEdge + along;
    float end1 = Luma(image, uv1) - sideLuma, end2 = Luma(image, uv2) - sideLuma;
    bool done1 = abs(end1) >= threshold, done2 = abs(end2) >= threshold;
    for (int i = 1; i < kSteps && !(done1 && done2); i++)
    {
        if (!done1)
        {
            uv1 -= along * kStep[i];
            end1 = Luma(image, uv1) - sideLuma;
            done1 = abs(end1) >= threshold;
        }
        if (!done2)
        {
            uv2 += along * kStep[i];
            end2 = Luma(image, uv2) - sideLuma;
            done2 = abs(end2) >= threshold;
        }
    }

    // How far across the edge to read: more the nearer this pixel is to an end, and only if
    // the edge's brightness changes at that end the way it does here.
    const float dist1 = horizontal ? uv.x - uv1.x : uv.y - uv1.y;
    const float dist2 = horizontal ? uv2.x - uv.x : uv2.y - uv.y;
    const bool nearer1 = dist1 < dist2;
    float offset = 0.5 - min(dist1, dist2) / (dist1 + dist2);
    const bool darker = m < sideLuma;
    if (((nearer1 ? end1 : end2) < 0.0) == darker)
    {
        offset = 0.0;
    }

    // A pixel unlike all its neighbours.
    const float average = (2.0 * (n + s + w + e) + nw + ne + sw + se) / 12.0;
    const float lone = clamp(abs(average - m) / range, 0.0, 1.0);
    const float smooth = (-2.0 * lone + 3.0) * lone * lone;
    offset = max(offset, smooth * smooth * kSubpixel);

    float2 read = uv;
    if (horizontal)
    {
        read.y += offset * step;
    }
    else
    {
        read.x += offset * step;
    }
    out.color = float4(image.sample(kLinear, read).rgb, out.color.a);
    return out;
}
