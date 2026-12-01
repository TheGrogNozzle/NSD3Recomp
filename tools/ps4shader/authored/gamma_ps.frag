// SPDX-License-Identifier: GPL-3.0-or-later
// Gamma correction's pixel shader for the PS4-only route on the Vulkan renderer:
// gamma_ps.metal in GLSL. Bindings as the Vulkan renderer numbers a pixel shader's
// (tools/ps4shader/main.cpp): CBMain (constant block 3) at 27, texture unit 0 at 64 and its
// sampler at 96.
#version 450

layout(set = 0, binding = 27, std430) readonly buffer CBMain
{
    vec4 cbMain[];
};
layout(set = 0, binding = 64) uniform texture2D image;
layout(set = 0, binding = 96) uniform sampler imageSampler;
layout(location = 0) out vec4 outColor;

void main()
{
    vec2 uv = gl_FragCoord.xy / vec2(textureSize(sampler2D(image, imageSampler), 0));
    vec4 c = texture(sampler2D(image, imageSampler), uv);
    outColor = vec4(exp2(log2(c.rgb) * cbMain[0].x), c.a);
}
