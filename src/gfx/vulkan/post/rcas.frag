#version 450
#extension GL_GOOGLE_include_directive : require
// AMD FidelityFX FSR 1's sharpener (RCAS), from ffx_fsr1.h (MIT, LICENSE-FidelityFX-FSR.txt).
// Reads a picture as big as its output; offset.xy is where the output starts in the target.
#define A_GPU 1
#define A_GLSL 1
#include "ffx_a.h"
layout(push_constant) uniform Constants { uvec4 con; ivec4 offset; } pc;
layout(set = 0, binding = 0) uniform sampler2D source;
#define FSR_RCAS_F 1
AF4 FsrRcasLoadF(ASU2 p) { return texelFetch(source, clamp(p, ivec2(0), textureSize(source, 0) - 1), 0); }
void FsrRcasInputF(inout AF1 r, inout AF1 g, inout AF1 b) {}
#include "ffx_fsr1.h"
layout(location = 0) out vec4 result;

void main()
{
    AU2 gxy = AU2(ivec2(gl_FragCoord.xy) - pc.offset.xy);
    AF3 c;
    FsrRcasF(c.r, c.g, c.b, gxy, pc.con);
    result = vec4(c, 1.0);
}
