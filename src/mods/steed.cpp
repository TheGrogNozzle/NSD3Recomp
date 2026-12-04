// Whimsyshire steed (setting whimsy_steed, at the next start): the Crusader's Steed Charge
// horse in Whimsyshire's colours instead of its spirit blue.
//
// The steed is a see-through spirit horse and rider (Actor X1_Crusader_SteedCharge_Pony and
// its rune and female versions). Its colour comes from two small textures per rune: a flat
// Glow colour (blue, or orange for the Fire rune, and so on) and an EnvMap of swirling energy.
// As the game copies one of those into GPU memory (D3ModIconsData in controller_icons.cpp,
// which calls D3ModSteedTexture first), this mod recolours it in place with bands of
// Whimsyshire's pastel rainbow (pink, lemon, mint, sky blue, violet) across the texture: the
// Glow takes the bands at its own strength, and the EnvMap's energy keeps its pattern and
// brightness, its colour moving along the rainbow with both, and its brightest wisps white.
// The model, the animation and the skill itself are unchanged, and nothing is read from or
// written to disk.
//
// Both textures are DXT5 (DXT1 is handled too). The colour part of each block is two RGB565
// end points and a 2-bit index per pixel; recolouring the two end points recolours the
// block. A block's place in the texture, for the bands, comes from the Switch GPU's
// block-linear layout (as tools/port10/texture.py's swizzle), level after level. Should the
// levels not fill the data as expected, every block takes one place and the steed one colour.
#include "X/Client/Definitions/TextureDefinition.h"
#include "X/Common/SNO/SNOFiles.h"
#include "X/Common/SNO/SNOGroups.h"
#include "X/Sigma/GfxColorFormats.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <algorithm>
#include <atomic>
#include <mutex>
#include <unordered_map>

namespace {

enum Kind { KIND_NONE, KIND_GLOW, KIND_ENERGY };

// The steed's textures by name, for each rune (the base skill, knockback, duration, drag,
// heal and fire).
const struct
{
    const char * szName;
    Kind eKind;
} kTextures[] = {
    {"X1_Crusader_SteedCharge_Glow", KIND_GLOW},
    {"X1_Crusader_SteedCharge_Glow_steedCharge_knockback", KIND_GLOW},
    {"X1_Crusader_SteedCharge_Glow_steedCharge_duration", KIND_GLOW},
    {"X1_Crusader_SteedCharge_Glow_drag", KIND_GLOW},
    {"X1_Crusader_SteedCharge_Glow_steedCharge_heal", KIND_GLOW},
    {"X1_Crusader_SteedCharge_Glow_Fire", KIND_GLOW},
    {"X1_Crusader_SteedCharge_EnvMap", KIND_ENERGY},
    {"X1_Crusader_SteedCharge_EnvMap_knockback", KIND_ENERGY},
    {"X1_Crusader_SteedCharge_EnvMap_duration", KIND_ENERGY},
    {"X1_Crusader_SteedCharge_EnvMap_drag", KIND_ENERGY},
    {"X1_Crusader_SteedCharge_EnvMap_heal", KIND_ENERGY},
    {"X1_Crusader_SteedCharge_EnvMap_Fire", KIND_ENERGY},
};

Kind KindOf(SNO sno)
{
    static std::once_flag once;
    static std::unordered_map<SNO, Kind> kinds;
    std::call_once(once, [] {
        for (const auto & t : kTextures)
        {
            const SNO s = SNOFileLookupGUID(TEXTURE_SNO, t.szName);
            if (s != SNO_NONE)
            {
                kinds[s] = t.eKind;
            }
        }
    });
    auto it = kinds.find(sno);
    return it == kinds.end() ? KIND_NONE : it->second;
}

struct Rgb
{
    float r, g, b;
};

Rgb From565(uint16_t c)
{
    return {((c >> 11) & 31) / 31.0f, ((c >> 5) & 63) / 63.0f, (c & 31) / 31.0f};
}

uint16_t To565(Rgb c)
{
    auto q = [](float v, int max) { return (int)lroundf(std::max(0.0f, std::min(1.0f, v)) * max); };
    return (uint16_t)((q(c.r, 31) << 11) | (q(c.g, 63) << 5) | q(c.b, 31));
}

// Whimsyshire's rainbow, round and round: t's fraction picks the colour.
Rgb Cycle(float t)
{
    static const Rgb kStops[] = {
        {1.00f, 0.42f, 0.78f},  // pink
        {1.00f, 0.90f, 0.40f},  // lemon
        {0.50f, 1.00f, 0.60f},  // mint
        {0.40f, 0.80f, 1.00f},  // sky blue
        {0.70f, 0.45f, 1.00f},  // violet
    };
    const int n = sizeof kStops / sizeof kStops[0];
    t = (t - floorf(t)) * n;
    const int i = (int)t % n;
    const float f = t - floorf(t);
    const Rgb & a = kStops[i];
    const Rgb & b = kStops[(i + 1) % n];
    return {a.r + (b.r - a.r) * f, a.g + (b.g - a.g) * f, a.b + (b.b - a.b) * f};
}

// A colour of the steed's at (u, v) across its texture (0 to 1).
Rgb Recolour(Kind eKind, Rgb c, float u, float v)
{
    const float l = std::max(c.r, std::max(c.g, c.b));  // the blue's glow counts fully
    const float band = u * 1.5f + v * 0.9f;
    if (eKind == KIND_GLOW)
    {
        const Rgb r = Cycle(band);
        return {r.r * l, r.g * l, r.b * l};
    }
    const Rgb r = Cycle(band + l * 0.8f);
    const float k = std::min(1.0f, l * 1.3f);
    const float w = std::max(0.0f, std::min(1.0f, (l - 0.75f) / 0.25f));  // the brightest go white
    return {(r.r + (1 - r.r) * w) * k, (r.g + (1 - r.g) * w) * k, (r.b + (1 - r.b) * w) * k};
}

void RecolourBlock(Kind eKind, uint8_t * pColour, bool bDxt1, float u, float v)
{
    uint16_t c0, c1;
    memcpy(&c0, pColour, 2);
    memcpy(&c1, pColour + 2, 2);
    if (c0 == 0 && c1 == 0)
    {
        return;  // black, or the padding between levels
    }
    uint16_t n0 = To565(Recolour(eKind, From565(c0), u, v));
    uint16_t n1 = To565(Recolour(eKind, From565(c1), u, v));
    uint32_t sel;
    memcpy(&sel, pColour + 4, 4);
    if (bDxt1)
    {
        // In DXT1 the end points' order chooses between four colours (first larger) and three
        // plus transparent: keep the block's mode, swapping the new ends and their indices.
        const bool bFour = c0 > c1;
        if (bFour && n0 == n1)
        {
            sel = 0;  // one colour: index 0 for every pixel, as "equal ends" means three-colour mode
        }
        else if ((n0 > n1) != bFour && n0 != n1)
        {
            std::swap(n0, n1);
            for (int i = 0; i < 16; i++)
            {
                const uint32_t idx = (sel >> (2 * i)) & 3;
                if (bFour || idx < 2)
                {
                    sel ^= 1u << (2 * i);  // 0 <-> 1, and in four-colour mode 2 <-> 3
                }
            }
        }
    }
    memcpy(pColour, &n0, 2);
    memcpy(pColour + 2, &n1, 2);
    memcpy(pColour + 4, &sel, 4);
}

uint32 Align(uint32 v, uint32 a)
{
    return (v + a - 1) / a * a;
}

// The Switch GPU's block-linear layout of one level (rows of blocks, rowBytes each).
struct Level
{
    uint32 rowBytes, rows, bh, tilesAcross;
    Level(uint32 w, uint32 h, uint32 block)
        : rowBytes((w + 3) / 4 * block), rows((h + 3) / 4), bh(16), tilesAcross(Align(rowBytes, 64) / 64)
    {
        while (bh > 1 && Align(rows, 8) <= 8 * bh / 2)
        {
            bh /= 2;
        }
    }
    uint32 Size() const { return Align(rowBytes, 64) * Align(rows, 8 * bh); }
    // Where the bytes at x (a multiple of 16, or of 8 for DXT1) in block row y are.
    uint32 At(uint32 x, uint32 y) const
    {
        const uint32 tileRow = y / 8;
        const uint32 tile = ((x % 64) / 32) * 256 + ((y % 8) / 2) * 64 + ((x % 32) / 16) * 32 + (y % 2) * 16 + (x % 16);
        return (tileRow / bh) * tilesAcross * 512 * bh + (tileRow % bh) * 512 + (x / 64) * 512 * bh + tile;
    }
};

}  // namespace

// Called by D3ModIconsData (controller_icons.cpp) with each texture as the game copies it into
// GPU memory: the texture's definition and all its levels' blocks.
void D3ModSteedTexture(const TextureDefinition * pdef, void * pTexels, uint32 dwSize)
{
    static const bool s_bOn = d3_mod_start_on("whimsy_steed") != 0;
    if (!s_bOn || !pdef || !pTexels)
    {
        return;
    }
    const Kind eKind = KindOf(pdef->tHeader.snoHandle);
    if (eKind == KIND_NONE)
    {
        return;
    }
    const bool bDxt5 = pdef->eTexFormat == TEXTUREFORMAT_DXT5;
    const bool bDxt1 = pdef->eTexFormat == TEXTUREFORMAT_DXT1 || pdef->eTexFormat == TEXTUREFORMAT_DXT1_1BITALPHA;
    if (!bDxt5 && !bDxt1)
    {
        fprintf(stderr, "whimsy steed: texture %d has format %d, left as it is\n", (int)pdef->tHeader.snoHandle,
                (int)pdef->eTexFormat);
        return;
    }
    const uint32 dwBlock = bDxt5 ? 16 : 8;
    const uint32 dwColour = bDxt5 ? 8 : 0;  // where a block's colour part starts
    uint8_t * p = (uint8_t *)pTexels;
    // The levels, largest first, each straight after the last.
    uint32 dwTotal = 0;
    for (uint32 w = pdef->dwWidth, h = pdef->dwHeight; dwTotal < dwSize; w = std::max(w / 2, 1u), h = std::max(h / 2, 1u))
    {
        dwTotal += Level(w, h, dwBlock).Size();
        if (w == 1 && h == 1)
        {
            break;
        }
    }
    if (dwTotal != dwSize || pdef->dwWidth == 0 || pdef->dwHeight == 0)
    {
        fprintf(stderr, "whimsy steed: texture %d is not laid out as expected (%u bytes, %u expected); one colour\n",
                (int)pdef->tHeader.snoHandle, dwSize, dwTotal);
        for (uint32 at = 0; at + dwBlock <= dwSize; at += dwBlock)
        {
            RecolourBlock(eKind, p + at + dwColour, bDxt1, 0.5f, 0.5f);
        }
        return;
    }
    uint32 dwBase = 0;
    for (uint32 w = pdef->dwWidth, h = pdef->dwHeight; dwBase < dwSize; w = std::max(w / 2, 1u), h = std::max(h / 2, 1u))
    {
        const Level level(w, h, dwBlock);
        const uint32 bw = level.rowBytes / dwBlock;
        for (uint32 by = 0; by < level.rows; by++)
        {
            for (uint32 bx = 0; bx < bw; bx++)
            {
                RecolourBlock(eKind, p + dwBase + level.At(bx * dwBlock, by) + dwColour, bDxt1, (bx + 0.5f) / bw,
                              (by + 0.5f) / level.rows);
            }
        }
        dwBase += level.Size();
        if (w == 1 && h == 1)
        {
            break;
        }
    }
    static std::atomic<int> s_nSaid{0};
    if (s_nSaid++ == 0)
    {
        fprintf(stderr, "whimsy steed: the Steed Charge horse in Whimsyshire's colours\n");
    }
}
