#version 450
#extension GL_GOOGLE_include_directive : require
// Ambient occlusion, into a half-size image: the share of a hemisphere around each point (its
// normal from the neighbouring depths) that nearby surfaces cover, from 12 samples on a spiral.
#include "filters.glsl"
layout(location = 0) out float result;

void main()
{
    vec2 uv = gl_FragCoord.xy / floor((p.size.xy + 1.0) * 0.5);     // this image is half the picture's size
    // On a depth texel's centre: a half-size pixel's centre falls on a texel edge, where the
    // neighbours one texel up or down could read the same texel as the centre and give a
    // flat normal on sloping ground (stripes across the floor at 1080p).
    uv = (floor(uv * p.size.zw) + 0.5) / p.size.zw;
    float d = depthat(uv);
    if (d >= 0.99999) { result = 1.0; return; }
    vec3 c = viewpos(uv, d);
    vec2 px = 1.0 / p.size.zw;
    vec3 r = viewpos(uv + vec2(px.x, 0), depthat(uv + vec2(px.x, 0)));
    vec3 l = viewpos(uv - vec2(px.x, 0), depthat(uv - vec2(px.x, 0)));
    vec3 u = viewpos(uv - vec2(0, px.y), depthat(uv - vec2(0, px.y)));
    vec3 dn = viewpos(uv + vec2(0, px.y), depthat(uv + vec2(0, px.y)));
    vec3 dx = abs(r.z - c.z) < abs(c.z - l.z) ? r - c : c - l;
    vec3 dy = abs(dn.z - c.z) < abs(c.z - u.z) ? dn - c : c - u;
    vec3 n = normalize(cross(dx, dy));
    if (dot(n, -c) < 0.0) n = -n;
    const float R = 8.0;
    float rpx = clamp(R * p.proj.x * 0.5 * p.size.z / c.z, 6.0, 96.0);
    float a0 = noise(gl_FragCoord.xy) * 6.2831853;
    float occ = 0.0;
    for (int i = 0; i < 12; i++)
    {
        float ang = a0 + float(i) * 2.3999632;
        float rad = sqrt((float(i) + 0.5) / 12.0) * rpx;
        vec2 suv = uv + vec2(cos(ang), sin(ang)) * rad * px;
        float sd = depthat(suv);
        if (sd >= 0.99999) continue;
        vec3 w = viewpos(suv, sd) - c;
        float len = length(w);
        occ += max(0.0, dot(n, w / max(len, 1e-4)) - 0.15) * clamp(1.0 - len / R, 0.0, 1.0);
    }
    result = pow(clamp(1.0 - occ / 12.0 * 3.0, 0.0, 1.0), 1.6);
}
