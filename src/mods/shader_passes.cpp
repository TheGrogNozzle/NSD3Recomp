// Tells the renderer about each shader pass as the game loads it, so that its pipelines can be
// made ahead (src/gfx/shader_pass.h, docs/SHADERS.md). The game pairs a vertex and a pixel
// shader, with their blending and colour writes, in a pass of a shader definition, all read
// as the game starts; only the vertex layout is chosen by the draw. There are twelve vertex
// formats (sVBFormatInfoInit, NX64NVNCore.cpp), and a draw can only use a pass with a format
// that has every input its vertex shader reads, so those are the pass's layouts.
//
// ShaderDefinition.cpp is patched to call D3ModShaderPassLoaded, and NX64NVNEngine.cpp to
// lend its tables of state objects (cmake/DecompSources.cmake).
#include "X/Client/Gfx/NX64/NX64NVN.h"
#include "X/Client/Gfx/NX64/NX64NVN.inl"
#include "X/Client/Definitions/ShaderDefinition.h"
#include "../gfx/shader_pass.h"

void D3ModPassStates(const RenderParams & tParams, const void ** ppBlend, const void ** ppColor, const void ** ppMask);

void D3ModShaderPassLoaded(const ShaderDefinition * pdefShader, int32 nPassIndex)
{
    const RenderPass & tPass = pdefShader->ptPasses[nPassIndex];
    const ShaderData * ptVSD = tPass.tPostprocessed.ptVSD;
    const ShaderData * ptPSD = tPass.tPostprocessed.ptPSD;
    const VBFormatInfo * ptFormats = GFXNX64NVN::globals.ptVBFormatInfo;
    if (!ptVSD || !ptPSD || !ptVSD->lpSH || !ptPSD->lpSH || !ptFormats)
    {
        return;
    }
    NVNVertexShader * ptVertex = (NVNVertexShader *)ptVSD->lpSH;
    NVNPixelShader * ptPixel = (NVNPixelShader *)ptPSD->lpSH;
    const void * pBlend;
    const void * pColor;
    const void * pMask;
    D3ModPassStates(tPass.tRenderParams, &pBlend, &pColor, &pMask);
    // As sGetVertexAttributeBindings (NX64NVNShaders.cpp) does for a draw, with one stream.
    const uint64 qwInputs = ptVertex->qwInputBindings;
    const int nInputs = qwInputs & 0xf;
    for (int nFormat = 0; nFormat < NUM_VBFORMATS; nFormat++)
    {
        VertexElementList * ptElements = ptFormats[nFormat].ptElemList;
        nvn::VertexAttribState tAttribs[16];
        bool bAll = ptElements != NULL;
        for (int i = 0; i < nInputs && bAll; i++)
        {
            const uint32 dwSemantic = (qwInputs >> ((i + 1) * 4)) & 0xf;
            bool bFound = false;
            tAttribs[i].SetDefaults();
            for (POS pos = ptElements->GetHeadPosition(); pos && !bFound;)
            {
                const VertexElement & tElement = ptElements->GetNext(pos);
                if (tElement.bUsage == dwSemantic)
                {
                    tAttribs[i].SetStreamIndex(0).SetFormat(nvn::Format::Enum(tElement.dwType), tElement.wOffset);
                    bFound = true;
                }
            }
            bAll = bFound;
        }
        if (bAll)
        {
            d3_gfx_shader_pass(&ptVertex->tProgram, &ptPixel->tProgram, tAttribs, nInputs,
                               &GFXNX64NVN::globals.tStreamStates[nFormat], 1, pBlend, pColor, pMask);
        }
    }
}
