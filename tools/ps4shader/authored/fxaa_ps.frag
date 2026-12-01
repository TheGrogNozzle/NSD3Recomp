// SPDX-License-Identifier: GPL-3.0-or-later
// FXAA's pixel shader for the PS4-only route on the Vulkan renderer: fxaa_ps.metal in GLSL
// (see there for how it works). Bindings as the Vulkan renderer numbers a pixel shader's
// (tools/ps4shader/main.cpp): texture unit 0 at 64, its sampler at 96, which the renderer
// replaces with a linear, clamped one (the .vk line's linear=0), as the Metal shader's own.
#version 450

layout(set = 0, binding = 64) uniform texture2D image;
layout(set = 0, binding = 96) uniform sampler imageSampler;
layout(location = 0) out vec4 outColor;

const float kEdgeMin = 0.0312;     // ignore a contrast below this...
const float kEdgeRatio = 0.125;    // ...or below this share of the brightest neighbour
const float kSubpixel = 0.75;      // how much a lone pixel is blended
const int kSteps = 12;
const float kStep[kSteps] = float[](1.0, 1.0, 1.0, 1.0, 1.0, 1.5, 2.0, 2.0, 2.0, 2.0, 4.0, 8.0);

vec4 Sample(vec2 uv)
{
    return texture(sampler2D(image, imageSampler), uv);
}

// Brightness, computed from the colour: the RGBL pass's alpha is not relied on.
float Luma(vec2 uv)
{
    return dot(Sample(uv).rgb, vec3(0.299, 0.587, 0.114));
}

void main()
{
    const vec2 texel = 1.0 / vec2(textureSize(sampler2D(image, imageSampler), 0));
    const vec2 uv = gl_FragCoord.xy * texel;
    outColor = Sample(uv);

    const float m = Luma(uv);
    const float n = Luma(uv + vec2(0, -texel.y));
    const float s = Luma(uv + vec2(0, texel.y));
    const float w = Luma(uv + vec2(-texel.x, 0));
    const float e = Luma(uv + vec2(texel.x, 0));
    const float lo = min(m, min(min(n, s), min(w, e)));
    const float hi = max(m, max(max(n, s), max(w, e)));
    const float range = hi - lo;
    if (range < max(kEdgeMin, hi * kEdgeRatio))
    {
        return;
    }
    const float nw = Luma(uv + vec2(-texel.x, -texel.y));
    const float ne = Luma(uv + vec2(texel.x, -texel.y));
    const float sw = Luma(uv + vec2(-texel.x, texel.y));
    const float se = Luma(uv + vec2(texel.x, texel.y));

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
    vec2 onEdge = uv;
    if (horizontal)
    {
        onEdge.y += 0.5 * step;
    }
    else
    {
        onEdge.x += 0.5 * step;
    }
    const vec2 along = horizontal ? vec2(texel.x, 0) : vec2(0, texel.y);
    vec2 uv1 = onEdge - along, uv2 = onEdge + along;
    float end1 = Luma(uv1) - sideLuma, end2 = Luma(uv2) - sideLuma;
    bool done1 = abs(end1) >= threshold, done2 = abs(end2) >= threshold;
    for (int i = 1; i < kSteps && !(done1 && done2); i++)
    {
        if (!done1)
        {
            uv1 -= along * kStep[i];
            end1 = Luma(uv1) - sideLuma;
            done1 = abs(end1) >= threshold;
        }
        if (!done2)
        {
            uv2 += along * kStep[i];
            end2 = Luma(uv2) - sideLuma;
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
    const float smoothed = (-2.0 * lone + 3.0) * lone * lone;
    offset = max(offset, smoothed * smoothed * kSubpixel);

    vec2 read = uv;
    if (horizontal)
    {
        read.y += offset * step;
    }
    else
    {
        read.x += offset * step;
    }
    outColor = vec4(Sample(read).rgb, outColor.a);
}
