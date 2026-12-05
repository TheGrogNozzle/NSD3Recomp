#version 450
// The on-screen controls (src/host/touch.cpp), as the Metal renderer draws them
// (src/gfx/metal/nvn_metal.mm, touch_fragment): translucent circles, a ring round each button
// and stick, and the labels from a one-row font texture, blended over the window's image.
layout(set = 0, binding = 0, std140) uniform Touch {
    uvec4 head;         // count, alpha (as float bits), labels in the font
    vec4 circle[40];    // x, y, r in pixels
    uvec4 info[40];     // label, pressed, kind (3: a guide line across at y, 4: down at x)
} t;
layout(set = 0, binding = 1) uniform sampler2D font;
layout(location = 0) out vec4 result;

void main()
{
    vec2 p = gl_FragCoord.xy;
    vec4 outColor = vec4(0.0);
    for (uint i = 0u; i < t.head.x; i++) {
        vec3 c = t.circle[i].xyz;
        uint label = t.info[i].x, pressed = t.info[i].y, kind = t.info[i].z;
        if (kind >= 3u) {
            float l = kind == 3u ? abs(p.y - c.y) : abs(p.x - c.x);
            vec4 g = vec4(0.4, 0.85, 1.0, 0.9 * clamp(1.5 - l, 0.0, 1.0));
            outColor = g.a > outColor.a ? g : outColor;
            continue;
        }
        float d = distance(p, c.xy);
        if (d > c.z + 2.0) continue;
        float edge = clamp(c.z - d + 0.5, 0.0, 1.0);
        float width = max(c.z * 0.05, 1.5);
        float ring = kind == 2u ? 0.0 : clamp(width * 0.5 + 0.5 - abs(d - (c.z - width * 0.5)), 0.0, 1.0);
        vec4 fill = kind == 2u ? vec4(1.0, 1.0, 1.0, pressed != 0u ? 0.75 : 0.45)
                  : kind == 1u ? (pressed != 0u ? vec4(1.0, 1.0, 1.0, 0.25) : vec4(0.0, 0.0, 0.0, 0.3))
                  : (pressed != 0u ? vec4(1.0, 1.0, 1.0, 0.6) : vec4(0.0, 0.0, 0.0, 0.35));
        vec4 col = vec4(fill.rgb, fill.a * edge);
        col = mix(col, vec4(1.0, 1.0, 1.0, 0.7), ring);
        if (label != 0u && t.head.z != 0u) {
            vec2 q = (p - c.xy) / (c.z * 1.6) + 0.5;
            if (all(greaterThanEqual(q, vec2(0.0))) && all(lessThanEqual(q, vec2(1.0)))) {
                float g = texture(font, vec2((float(label - 1u) + q.x) / float(t.head.z), q.y)).r;
                vec3 ink = pressed != 0u ? vec3(0.0) : vec3(1.0);
                col = mix(col, vec4(ink, 0.95), g);
            }
        }
        outColor = col.a > outColor.a ? col : outColor;
    }
    result = vec4(outColor.rgb, outColor.a * uintBitsToFloat(t.head.y));
}
