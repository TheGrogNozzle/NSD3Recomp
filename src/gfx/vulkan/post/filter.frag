#version 450
#extension GL_GOOGLE_include_directive : require
// The filtered picture, drawn back over the game's: looks, effects and ambient occlusion.
#include "filters.glsl"
layout(location = 0) out vec4 result;

vec3 grade(vec3 c, int look)
{
    float l = dot(c, vec3(0.2126, 0.7152, 0.0722));
    switch (look)
    {
    case 1: c = mix(vec3(l), c, 1.4); c = (c - 0.5) * 1.08 + 0.5; break;
    case 2: c = mix(vec3(l), c, 0.55) * vec3(1.04, 1.0, 0.86); c = (c - 0.5) * 1.15 + 0.48; break;
    case 3: c = vec3((l - 0.5) * 1.35 + 0.5); break;
    case 4: c = vec3(dot(c, vec3(0.393, 0.769, 0.189)), dot(c, vec3(0.349, 0.686, 0.168)), dot(c, vec3(0.272, 0.534, 0.131))); break;
    case 5: c *= vec3(1.08, 1.0, 0.88); break;
    case 6: c *= vec3(0.88, 0.98, 1.1); break;
    case 7:
    {
        vec3 o = mix(1.0 - 2.0 * (1.0 - l) * (1.0 - c), 2.0 * l * c, lessThan(vec3(l), vec3(0.5)));
        c = mix(vec3(l), mix(c, o, 0.7), 0.75);
        break;
    }
    }
    return clamp(c, 0.0, 1.0);
}

// Colour-blind correction and simulation: the PC game's "postfx colorblind daltonize" and
// "postfx colorblind sim" passes, which the console builds left out. Ported from
// Blizzard-Shaders' reconstruction (d3_shaders/roots/utility/postfx_ps.slang,
// ColorblindDaltonize and ColorblindSimulate; Copyright (c) 2026, Fernando Sahmkow, BSD 3-Clause,
// see LICENSE-Blizzard-Shaders.txt in this folder). The matrices are the game's own
// (sGetColorBlindTransform in X/Client/PostFX.cpp), by row; Metal has the same code
// (src/gfx/metal/nvn_metal.mm, kFilterSource).
void colorblindRows(int mode, out vec3 r0, out vec3 r1, out vec3 r2)
{
    r0 = vec3(1.0, 0.0, 0.0); r1 = vec3(0.0, 1.0, 0.0); r2 = vec3(0.0, 0.0, 1.0);
    switch (mode)
    {
    case 1: r0 = vec3(0.0, 2.02344, -2.52581); break;
    case 2: r1 = vec3(0.494207, 0.0, 1.24827); break;
    case 3: r2 = vec3(-0.395913, 0.801109, 0.0); break;
    case 11: r0 = vec3(0.567, 0.433, 0.0); r1 = vec3(0.558, 0.442, 0.0); r2 = vec3(0.0, 0.242, 0.758); break;
    case 12: r0 = vec3(0.817, 0.183, 0.0); r1 = vec3(0.337, 0.667, 0.0); r2 = vec3(0.0, 0.125, 0.875); break;
    case 13: r0 = vec3(0.625, 0.375, 0.0); r1 = vec3(0.7, 0.3, 0.0); r2 = vec3(0.0, 0.3, 0.7); break;
    case 14: r0 = vec3(0.8, 0.2, 0.0); r1 = vec3(0.258, 0.742, 0.0); r2 = vec3(0.0, 0.142, 0.858); break;
    case 15: r0 = vec3(0.95, 0.05, 0.0); r1 = vec3(0.0, 0.433, 0.567); r2 = vec3(0.0, 0.475, 0.525); break;
    case 16: r0 = vec3(0.967, 0.033, 0.0); r1 = vec3(0.0, 0.733, 0.267); r2 = vec3(0.0, 0.183, 0.817); break;
    case 17: r0 = vec3(0.299, 0.587, 0.114); r1 = r0; r2 = r0; break;
    case 18: r0 = vec3(0.618, 0.32, 0.062); r1 = vec3(0.163, 0.775, 0.062); r2 = vec3(0.163, 0.32, 0.516); break;
    }
}

vec3 colorblind(vec3 c, int mode)
{
    vec3 r0, r1, r2;
    colorblindRows(mode, r0, r1, r2);
    if (mode > 10) return clamp(vec3(dot(r0, c), dot(r1, c), dot(r2, c)), 0.0, 1.0);
    // Daltonize: what the viewer sees, worked out in LMS cone space; the colour they lose
    // goes into the green and blue channels they can still tell apart.
    vec3 lms = vec3(dot(vec3(17.8824005, 43.5161018, 4.119349956), c),
                    dot(vec3(3.455650091, 27.1553993, 3.867140055), c),
                    dot(vec3(0.0299565997, 0.184309006, 1.467090011), c));
    vec3 seen = vec3(dot(r0, lms), dot(r1, lms), dot(r2, lms));
    vec3 sim = vec3(dot(vec3(0.0809444487, -0.130504414, 0.116721064), seen),
                    dot(vec3(-0.0102485335, 0.0540193282, -0.113614708), seen),
                    dot(vec3(-0.000365296932, -0.00412161462, 0.693511426), seen));
    vec3 lost = c - sim;
    return clamp(c + vec3(0.0, lost.r * 0.7 + lost.g, lost.r * 0.7 + lost.b), 0.0, 1.0);
}

void main()
{
    vec2 size = p.size.xy;
    vec2 uv0 = gl_FragCoord.xy / size;
    vec2 uv = uv0;
    if (p.b.z >= 2.0) uv = (floor(uv * size / p.b.z) + 0.5) * p.b.z / size;
    vec3 c;
    float tilt = p.b.w * smoothstep(0.1, 0.45, abs(uv.y - 0.52));
    if (tilt > 0.01)
    {
        float rad = tilt * 0.012;
        vec2 asp = vec2(size.y / size.x, 1.0);
        c = vec3(0.0);
        for (int i = 0; i < 24; i++)
        {
            float ang = float(i) * 2.3999632, r = sqrt((float(i) + 0.5) / 24.0) * rad;
            c += texture(picture, uv + vec2(cos(ang), sin(ang)) * r * asp).rgb;
        }
        c /= 24.0;
        c = mix(vec3(dot(c, vec3(0.2126, 0.7152, 0.0722))), c, 1.0 + 0.25 * p.b.w);
    }
    else
    {
        c = texture(picture, uv).rgb;
    }
    if (p.b.x > 0.0)
    {
        vec2 off = (uv - 0.5) * p.b.x * 0.012;
        c.r = texture(picture, uv + off).r;
        c.b = texture(picture, uv - off).b;
    }
    bool useDepth = p.c.x > 0.0 || p.c.y > 0.0 || p.c.z > 0.0;
    float d = useDepth ? depthat(uv) : 1.0;
    if (p.c.x > 0.0)
    {
        vec2 hp = 1.0 / vec2(textureSize(aoTexture, 0));
        float ao = 0.0;
        for (int y = -1; y <= 1; y++)
            for (int x = -1; x <= 1; x++)
                ao += texture(aoTexture, uv + vec2(x, y) * hp * 1.5).r;
        c *= mix(1.0, ao / 9.0, p.c.x);
        if (p.a.x > 99.5 && p.a.x < 100.5) { result = vec4(vec3(ao / 9.0), 1.0); return; }
    }
    if (p.a.x > 100.5) { result = vec4(vec3(fract(dist(d) / 20.0)), 1.0); return; }
    if (p.c.z > 0.0 && d < 0.99999)
    {
        vec2 px = 1.0 / p.size.zw;
        float t0 = dist(d), e = 0.0;
        e = max(e, abs(dist(depthat(uv + vec2(px.x, 0))) - t0));
        e = max(e, abs(dist(depthat(uv - vec2(px.x, 0))) - t0));
        e = max(e, abs(dist(depthat(uv + vec2(0, px.y))) - t0));
        e = max(e, abs(dist(depthat(uv - vec2(0, px.y))) - t0));
        c *= 1.0 - p.c.z * 0.85 * smoothstep(0.015, 0.05, e / t0);
    }
    if (p.c.y > 0.0)
    {
        float tc = dist(depthat(vec2(0.5, 0.5)));
        float t0 = d < 0.99999 ? dist(d) : tc * 3.0;
        float f = p.c.y * smoothstep(tc * 0.85, tc * 1.7, t0);
        c = mix(c, vec3(0.52, 0.55, 0.6), f * 0.85);
    }
    if (p.a.x > 0.0) c = mix(c, grade(c, int(p.a.x)), p.a.y);
    if (p.a.z > 0.0)
    {
        float r = length((uv0 - 0.5) * vec2(size.x / size.y, 1.0)) / length(vec2(size.x / size.y, 1.0) * 0.5);
        c *= 1.0 - p.a.z * 0.85 * smoothstep(0.4, 1.0, r);
    }
    if (p.b.y > 0.0)
    {
        vec2 q = gl_FragCoord.xy;
        float line = 0.5 + 0.5 * cos(q.y * 2.0943951);
        c *= 1.0 - p.b.y * 0.45 * (1.0 - line);
        uint m = uint(q.x) % 3u;
        vec3 mask = m == 0u ? vec3(1.0, 0.75, 0.75) : m == 1u ? vec3(0.75, 1.0, 0.75) : vec3(0.75, 0.75, 1.0);
        c *= mix(vec3(1.0), mask, p.b.y * 0.5) * (1.0 + 0.2 * p.b.y);
    }
    if (p.a.w > 0.0)
    {
        float n = noise(gl_FragCoord.xy + fract(p.c.w * 7.31) * 512.0) - 0.5;
        c += n * p.a.w * 0.16;
    }
    if (p.b.z >= 2.0) c = floor(c * 24.0 + 0.5) / 24.0;
    if (p.d.x > 0.0)
    {
        // The game's pass works on the picture as stored (gamma-encoded): an sRGB picture is
        // read linear, so it is encoded for the correction and decoded after.
        c = clamp(c, 0.0, 1.0);
        if (p.d.y > 0.0) c = pow(c, vec3(1.0 / 2.2));
        c = colorblind(c, int(p.d.x));
        if (p.d.y > 0.0) c = pow(c, vec3(2.2));
    }
    result = vec4(clamp(c, 0.0, 1.0), 1.0);
}
