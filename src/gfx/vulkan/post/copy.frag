#version 450
// A picture copied across pixel for pixel (after EASU when no sharpening is wanted).
layout(push_constant) uniform Constants { uvec4 con; ivec4 offset; } pc;
layout(set = 0, binding = 0) uniform sampler2D source;
layout(location = 0) out vec4 result;

void main()
{
    ivec2 p = ivec2(gl_FragCoord.xy) - pc.offset.xy;
    result = vec4(texelFetch(source, clamp(p, ivec2(0), textureSize(source, 0) - 1), 0).rgb, 1.0);
}
