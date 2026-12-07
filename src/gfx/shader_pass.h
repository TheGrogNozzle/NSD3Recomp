// The shader passes the game has loaded, told to the renderer so it can make their pipelines
// ahead of the first draw (src/mods/shader_passes.cpp tells, src/gfx/metal/nvn_metal.mm makes).
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

// A pass drawn with one vertex layout. Every pointer is to the game's own NVN object, as the
// bind calls are given them: <vertex> and <fragment> its Programs, <attribs> <attribCount>
// VertexAttribStates, <streams> <streamCount> VertexStreamStates, <blend>, <color> and <mask>
// its BlendState, ColorState and ChannelMaskState. Everything is copied. Any thread.
void d3_gfx_shader_pass(const void * vertex, const void * fragment, const void * attribs, int attribCount,
                        const void * streams, int streamCount, const void * blend, const void * color, const void * mask);

#ifdef __cplusplus
}
#endif
