// Shared by ao.frag and filter.frag: the picture filters (src/mods/filters.cpp), as the Metal
// renderer draws them (src/gfx/metal/nvn_metal.mm, kFilterSource); keep the two in step.
// a: look, strength, vignette, grain; b: fringe, crt, pixel, tilt-shift;
// c: ao, fog, outline, time; proj: _11, _22, _33 (signed), _43;
// size: picture width, height, then the 3D picture's width and height in the depth buffer;
// d: colour-blind mode (src/mods/filters.cpp's kColorblind), 1 when the picture is sRGB (read
// linear), unused, unused.
layout(push_constant) uniform Constants { vec4 a, b, c, proj, size, d; } p;
layout(set = 0, binding = 0) uniform sampler2D picture;
layout(set = 0, binding = 1) uniform sampler2D depthTexture;
layout(set = 0, binding = 2) uniform sampler2D aoTexture;

// Distance and view-space position from a depth value.
float dist(float d) { return p.proj.w / (d - p.proj.z); }
vec3 viewpos(vec2 uv, float d)
{
    float t = dist(d);
    return vec3((uv.x * 2.0 - 1.0) * t / p.proj.x, (1.0 - uv.y * 2.0) * t / p.proj.y, t);
}
float depthat(vec2 uv)
{
    ivec2 ip = ivec2(clamp(uv * p.size.zw, vec2(0.0), p.size.zw - 1.0));
    return texelFetch(depthTexture, ip, 0).r;
}
float noise(vec2 q) { return fract(52.9829189 * fract(dot(q, vec2(0.06711056, 0.00583715)))); }
