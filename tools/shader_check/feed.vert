#version 450
// The wrong-draw checker's vertex shader (tools/shader_check/harness.cpp): one point per pixel
// of a size x size target, handing the pixel shader under test the 30 values its point has in
// the data buffer, one per location.
layout(set = 3, binding = 0, std430) readonly buffer Data
{
    uvec4 head;         // x: target size
    vec4 v[];
} d;
layout(location = 0) out vec4 o0; layout(location = 1) out vec4 o1; layout(location = 2) out vec4 o2;
layout(location = 3) out vec4 o3; layout(location = 4) out vec4 o4; layout(location = 5) out vec4 o5;
layout(location = 6) out vec4 o6; layout(location = 7) out vec4 o7; layout(location = 8) out vec4 o8;
layout(location = 9) out vec4 o9; layout(location = 10) out vec4 o10; layout(location = 11) out vec4 o11;
layout(location = 12) out vec4 o12; layout(location = 13) out vec4 o13; layout(location = 14) out vec4 o14;
layout(location = 15) out vec4 o15; layout(location = 16) out vec4 o16; layout(location = 17) out vec4 o17;
layout(location = 18) out vec4 o18; layout(location = 19) out vec4 o19; layout(location = 20) out vec4 o20;
layout(location = 21) out vec4 o21; layout(location = 22) out vec4 o22; layout(location = 23) out vec4 o23;
layout(location = 24) out vec4 o24; layout(location = 25) out vec4 o25; layout(location = 26) out vec4 o26;
layout(location = 27) out vec4 o27; layout(location = 28) out vec4 o28; layout(location = 29) out vec4 o29;

void main()
{
    uint size = d.head.x, i = uint(gl_VertexIndex), b = i * 30u;
    vec2 at = (vec2(i % size, i / size) + 0.5) / float(size) * 2.0 - 1.0;
    gl_Position = vec4(at, 0.5, 1.0);
    gl_PointSize = 1.0;
    o0 = d.v[b + 0u]; o1 = d.v[b + 1u]; o2 = d.v[b + 2u]; o3 = d.v[b + 3u]; o4 = d.v[b + 4u];
    o5 = d.v[b + 5u]; o6 = d.v[b + 6u]; o7 = d.v[b + 7u]; o8 = d.v[b + 8u]; o9 = d.v[b + 9u];
    o10 = d.v[b + 10u]; o11 = d.v[b + 11u]; o12 = d.v[b + 12u]; o13 = d.v[b + 13u]; o14 = d.v[b + 14u];
    o15 = d.v[b + 15u]; o16 = d.v[b + 16u]; o17 = d.v[b + 17u]; o18 = d.v[b + 18u]; o19 = d.v[b + 19u];
    o20 = d.v[b + 20u]; o21 = d.v[b + 21u]; o22 = d.v[b + 22u]; o23 = d.v[b + 23u]; o24 = d.v[b + 24u];
    o25 = d.v[b + 25u]; o26 = d.v[b + 26u]; o27 = d.v[b + 27u]; o28 = d.v[b + 28u]; o29 = d.v[b + 29u];
}
