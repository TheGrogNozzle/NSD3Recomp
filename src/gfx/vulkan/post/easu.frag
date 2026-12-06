#version 450
#extension GL_GOOGLE_include_directive : require
// AMD FidelityFX FSR 1's upscaler (EASU), from ffx_fsr1.h (MIT, LICENSE-FidelityFX-FSR.txt):
// the game's picture to the size the window shows it at. The constants come from
// FsrEasuCon on the CPU (vk_post.cpp); offset.xy is where the output starts in the target.
#define A_GPU 1
#define A_GLSL 1
#include "ffx_a.h"
layout(push_constant) uniform Constants { uvec4 con0, con1, con2, con3; ivec4 offset; } pc;
layout(set = 0, binding = 0) uniform sampler2D source;
#define FSR_EASU_F 1
AF4 FsrEasuRF(AF2 p) { return textureGather(source, p, 0); }
AF4 FsrEasuGF(AF2 p) { return textureGather(source, p, 1); }
AF4 FsrEasuBF(AF2 p) { return textureGather(source, p, 2); }
#include "ffx_fsr1.h"
layout(location = 0) out vec4 result;

void main()
{
    AU2 gxy = AU2(ivec2(gl_FragCoord.xy) - pc.offset.xy);
    AF3 c;
    FsrEasuF(c, gxy, pc.con0, pc.con1, pc.con2, pc.con3);
    result = vec4(c, 1.0);
}
