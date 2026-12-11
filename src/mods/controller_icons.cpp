// Controller Icons (D3_MOD_CONTROLLER_ICONS): Xbox and PlayStation button prompts.
//
// The game names its button prompts the Xbox way ({icon:button1} for the bottom face button,
// button2 right, button3 left, button4 top, l1/r1/l2/r2, plus/minus) and draws them from one
// sheet of pictures, Textures/2DUIFontIcons_NX64, which in the Switch's data has only the
// Switch's buttons. When the host's controller scheme (d3_controller_scheme, src/host/
// window.cpp) is Xbox or PlayStation, this mod redraws those pictures as the sheet loads:
// as the game copies the sheet into GPU memory (GFXNX64NVN::LoadAllMipLevels, patched in
// DecompSources.cmake), the frames below are painted over with buttons drawn here, from
// lines, arcs and circles, and packed back into the sheet's DXT5 blocks. Nothing is read
// from or written to disk, and the Switch scheme leaves the sheet as it is.
//
// Which picture is which: the Switch's sheet shows A (confirm) for the game's "button2",
// since on the Switch that button is on the right. The host's Xbox and PlayStation schemes
// make the bottom button the Switch's A, so that frame becomes Xbox A or PlayStation cross,
// and so on round the face buttons: each frame shows the button now pressed for it.
//
// Only the pictures change. The Options screen's drawing of the whole controller stays the
// Switch's, and the scheme is picked once, when the game starts: D3_CONTROLLER_SCHEME or
// controller.txt in the save folder (switch, xbox, playstation or auto) over the build's.
//
// From the PS4's data (the PS4-only build, docs/PS4-ONLY.md) nothing is drawn: the PS4's
// archives hold Blizzard's own sheets for each console, Textures/2DUIFontIcons_PS4 and,
// unused there, 2DUIFontIcons_XB1 (Xbox One), whose pictures carry the same names (button1,
// l1, up...). The game finds a prompt's picture by name in its UI image list (ImageCollection
// .cpp, which lists only the PS4 sheet); D3ModIconsImage, called on each look-up, points the
// PS4 sheet's pictures at the Xbox One sheet's of the same name for the Xbox scheme. Two are
// named differently: Options is the Xbox Menu button, and Share and the touch pad (which
// open the inventory, src/host/window.cpp) are View. And as the Switch's sheet, the game
// shows the picture named button2 for its confirm button and button1 for back
// (AdjustUIButtonIconForSwitch, InputNX64.cpp), so those two swap: on both consoles' sheets
// button1 is the bottom button. The PlayStation scheme keeps the PS4 sheet with that swap.
#include "../gfx/block_linear.h"
#include "X/Client/Definitions/TextureDefinition.h"
#include "X/Client/Gfx/GfxCommon.h"
#include "X/Common/SNO/SNOFiles.h"
#include "X/Common/SNO/SNOGroups.h"
#include "X/Sigma/GfxColorFormats.h"

#include <ctype.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <algorithm>
#include <atomic>
#include <mutex>
#include <unordered_map>
#include <vector>

extern "C" int d3_controller_scheme(void);                      // src/host/window.h
extern "C" void d3_controller_scheme_default(const char * scheme);  // src/host/window.h

// The controller_icons setting as the game starts (Auto, Xbox, PlayStation or Switch; unset is
// the Switch's), given to the host before the window opens.
static const char * sSchemeDefault()
{
    static char s_szScheme[16];
    const char * sz = d3_mod_start_str("controller_icons");
    if (!*sz || strcmp(sz, "-") == 0)
    {
        sz = "switch";
    }
    size_t i = 0;
    for (; sz[i] && i + 1 < sizeof s_szScheme; i++)
    {
        s_szScheme[i] = static_cast<char>(tolower(static_cast<unsigned char>(sz[i])));
    }
    s_szScheme[i] = 0;
    return s_szScheme;
}
static const int s_schemeDefault = (d3_controller_scheme_default(sSchemeDefault()), 0);
enum { SCHEME_SWITCH = 0, SCHEME_XBOX = 1, SCHEME_PLAYSTATION = 2 };

namespace {

// ---------------------------------------------------------------------------------------
// Drawing: an RGBA float canvas, shapes with soft (one-pixel) edges, painted over.

struct Color
{
    float r, g, b;
};
Color Rgb(int r, int g, int b)
{
    return {r / 255.0f, g / 255.0f, b / 255.0f};
}

struct Canvas
{
    int w, h;
    std::vector<float> px;  // r, g, b, a premultiplied
    Canvas(int w_, int h_) : w(w_), h(h_), px(w_ * h_ * 4, 0.0f) {}
    void Over(int x, int y, Color c, float a)
    {
        if (x < 0 || y < 0 || x >= w || y >= h || a <= 0)
        {
            return;
        }
        a = std::min(a, 1.0f);
        float * p = &px[(y * w + x) * 4];
        p[0] = c.r * a + p[0] * (1 - a);
        p[1] = c.g * a + p[1] * (1 - a);
        p[2] = c.b * a + p[2] * (1 - a);
        p[3] = a + p[3] * (1 - a);
    }
};

float Coverage(float d)  // d: signed distance, negative inside
{
    return std::max(0.0f, std::min(1.0f, 0.5f - d));
}

float SegmentDistance(float px, float py, float ax, float ay, float bx, float by)
{
    const float dx = bx - ax, dy = by - ay;
    const float len = dx * dx + dy * dy;
    float t = len > 0 ? ((px - ax) * dx + (py - ay) * dy) / len : 0;
    t = std::max(0.0f, std::min(1.0f, t));
    const float ex = px - (ax + t * dx), ey = py - (ay + t * dy);
    return sqrtf(ex * ex + ey * ey);
}

// Lines through points, as drawn with a pen: a list of polylines.
struct Strokes
{
    std::vector<std::vector<float>> lines;  // x0, y0, x1, y1, ...
    void Line(std::initializer_list<float> pts)
    {
        lines.emplace_back(pts);
    }
    // An arc from a0 to a1 degrees (0 right, 90 down), joined to the last line when that
    // ends where the arc starts.
    void Arc(float cx, float cy, float r, float a0, float a1, bool join)
    {
        if (!join || lines.empty())
        {
            lines.emplace_back();
        }
        const int n = 16;
        for (int i = 0; i <= n; i++)
        {
            const float a = (a0 + (a1 - a0) * i / n) * 3.14159265f / 180;
            lines.back().push_back(cx + r * cosf(a));
            lines.back().push_back(cy + r * sinf(a));
        }
    }
    void To(float x, float y)
    {
        lines.back().push_back(x);
        lines.back().push_back(y);
    }
    float Distance(float x, float y) const
    {
        float d = 1e9f;
        for (const auto & l : lines)
        {
            if (l.size() == 2)
            {
                d = std::min(d, SegmentDistance(x, y, l[0], l[1], l[0], l[1]));
            }
            for (size_t i = 2; i + 1 < l.size(); i += 2)
            {
                d = std::min(d, SegmentDistance(x, y, l[i - 2], l[i - 1], l[i], l[i + 1]));
            }
        }
        return d;
    }
    // Moved by (dx, dy) after scaling by s.
    Strokes Placed(float s, float dx, float dy) const
    {
        Strokes out = *this;
        for (auto & l : out.lines)
        {
            for (size_t i = 0; i < l.size(); i += 2)
            {
                l[i] = l[i] * s + dx;
                l[i + 1] = l[i + 1] * s + dy;
            }
        }
        return out;
    }
};

void DrawStrokes(Canvas & c, const Strokes & s, float width, Color color, float alpha = 1)
{
    for (int y = 0; y < c.h; y++)
    {
        for (int x = 0; x < c.w; x++)
        {
            c.Over(x, y, color, alpha * Coverage(s.Distance(x + 0.5f, y + 0.5f) - width / 2));
        }
    }
}

// A glyph with a dark edge behind it, so it reads on any background.
void DrawGlyph(Canvas & c, const Strokes & s, float width, Color color)
{
    DrawStrokes(c, s, width + 2.5f, Rgb(0, 0, 0), 0.55f);
    DrawStrokes(c, s, width, color);
}

// A rounded rectangle, shaded from top to bottom, with a dark rim; rTop and rBottom are the
// corners' radii. A circle is a square with radius half its size.
void DrawPanel(Canvas & c, float x0, float y0, float x1, float y1, float rTop, float rBottom, Color top, Color bottom)
{
    const Color rim = Rgb(16, 16, 16);
    for (int y = 0; y < c.h; y++)
    {
        for (int x = 0; x < c.w; x++)
        {
            const float px = x + 0.5f, py = y + 0.5f;
            const float r = py < (y0 + y1) / 2 ? rTop : rBottom;
            const float cx = std::max(x0 + r, std::min(x1 - r, px));
            const float cy = std::max(y0 + r, std::min(y1 - r, py));
            const float ex = px - cx, ey = py - cy;
            float d = sqrtf(ex * ex + ey * ey) - r;
            if (px > x0 + r && px < x1 - r && py > y0 + r && py < y1 - r)
            {
                d = -std::min(std::min(px - x0, x1 - px), std::min(py - y0, y1 - py));
            }
            const float t = std::max(0.0f, std::min(1.0f, (py - y0) / (y1 - y0)));
            const Color fill = {top.r + (bottom.r - top.r) * t, top.g + (bottom.g - top.g) * t, top.b + (bottom.b - top.b) * t};
            c.Over(x, y, rim, Coverage(d));
            c.Over(x, y, fill, Coverage(d + 2.0f));
        }
    }
}

// ---------------------------------------------------------------------------------------
// Letters, drawn on a 10 x 14 grid (y down), and the PlayStation shapes.

Strokes Letter(char ch)
{
    Strokes s;
    switch (ch)
    {
    case 'A':
        s.Line({0, 14, 5, 0, 10, 14});
        s.Line({1.8f, 9.5f, 8.2f, 9.5f});
        break;
    case 'B':
        s.Line({0, 7, 0, 0, 5, 0});
        s.Arc(5, 3.5f, 3.5f, -90, 90, true);
        s.To(0, 7);
        s.Line({0, 7, 5.5f, 7});
        s.Arc(5.5f, 10.5f, 3.5f, -90, 90, true);
        s.To(0, 14);
        s.To(0, 7);
        break;
    case 'X':
        s.Line({0, 0, 10, 14});
        s.Line({10, 0, 0, 14});
        break;
    case 'Y':
        s.Line({0, 0, 5, 7, 10, 0});
        s.Line({5, 7, 5, 14});
        break;
    case 'L':
        s.Line({0, 0, 0, 14, 8.5f, 14});
        break;
    case 'R':
        s.Line({0, 14, 0, 0, 5, 0});
        s.Arc(5, 3.75f, 3.75f, -90, 90, true);
        s.To(0, 7.5f);
        s.Line({4.5f, 7.5f, 9.5f, 14});
        break;
    case 'T':
        s.Line({0, 0, 10, 0});
        s.Line({5, 0, 5, 14});
        break;
    case '1':
        s.Line({2, 3, 5.5f, 0, 5.5f, 14});
        break;
    case '2':
        s.Arc(5, 4, 4, 180, 400, false);
        s.To(0, 14);
        s.To(10, 14);
        break;
    }
    return s;
}

// A short string of letters, centred on (cx, cy) and height tall.
Strokes Text(const char * sz, float cx, float cy, float height)
{
    const float s = height / 14, advance = 13.5f;
    const int n = (int)strlen(sz);
    const float width = (n * advance - 3.5f) * s;
    Strokes out;
    for (int i = 0; i < n; i++)
    {
        const Strokes g = Letter(sz[i]).Placed(s, cx - width / 2 + i * advance * s, cy - height / 2);
        out.lines.insert(out.lines.end(), g.lines.begin(), g.lines.end());
    }
    return out;
}

// PlayStation's four shapes, centred on (cx, cy), size across.
Strokes Shape(char ch, float cx, float cy, float size)
{
    const float h = size / 2;
    Strokes s;
    switch (ch)
    {
    case 'x':  // cross
        s.Line({cx - h, cy - h, cx + h, cy + h});
        s.Line({cx + h, cy - h, cx - h, cy + h});
        break;
    case 'o':  // circle
        s.Arc(cx, cy, h, 0, 360, false);
        break;
    case 's':  // square
        s.Line({cx - h, cy - h, cx + h, cy - h, cx + h, cy + h, cx - h, cy + h, cx - h, cy - h});
        break;
    case 't':  // triangle
        s.Line({cx, cy - h * 1.05f, cx + h * 1.1f, cy + h * 0.8f, cx - h * 1.1f, cy + h * 0.8f, cx, cy - h * 1.05f});
        break;
    }
    return s;
}

// ---------------------------------------------------------------------------------------
// The pictures. Each frame of the sheet that changes, by the hash of its name (the game's
// string hash of the lowercase name, X/Sigma/RefString.cpp); the letter-only frames' names
// are not known, so their hashes are given as they are in the sheet.

uint32_t NameHash(const char * sz)
{
    uint32_t h = 0;
    for (; *sz; sz++)
    {
        h = h * 33 + (uint8_t)tolower((unsigned char)*sz);
    }
    return h;
}

enum Kind { FACE, FACE_PAIR, FACE_LETTER, BUMPER, TRIGGER, SHOULDER_LETTER, START, SELECT };
struct Frame
{
    uint32_t hash;
    Kind kind;
    int slot;  // FACE*: 0 bottom, 1 right, 2 left, 3 top; shoulders: 0 left, 1 right
    int slot2;  // FACE_PAIR: the second button
};

std::vector<Frame> Frames()
{
    return {
        // The Switch's B, A, Y, X with their round buttons: button1 is bottom, and so on.
        {NameHash("button1"), FACE, 1}, {NameHash("button2"), FACE, 0}, {NameHash("button3"), FACE, 2},
        {NameHash("button4"), FACE, 3},
        // The same letters alone: B, A, Y, X.
        {0xabfe976c, FACE_LETTER, 1}, {0xf8f8d42d, FACE_LETTER, 0}, {0x45f310ee, FACE_LETTER, 2},
        {0x92ed4daf, FACE_LETTER, 3},
        {NameHash("l1"), BUMPER, 0}, {NameHash("r1"), BUMPER, 1}, {NameHash("l2"), TRIGGER, 0}, {NameHash("r2"), TRIGGER, 1},
        // L, R, ZL, ZR alone.
        {0x4d1eb91c, SHOULDER_LETTER, 0}, {0xd6a9b662, SHOULDER_LETTER, 1}, {0x9a18f5dd, SHOULDER_LETTER, 2},
        {0x23a3f323, SHOULDER_LETTER, 3},
        {NameHash("plus"), START, 0}, {NameHash("minus"), SELECT, 0},
        // The four-dot diamonds that show a button by its place (talking to someone, say):
        // the right dot (A), left (Y), top (X), bottom (B), and left and right, top and bottom.
        {0xf10a8309, FACE, 0}, {0xf7c6a896, FACE, 2}, {0xbe2bad30, FACE, 3}, {0xf7c27243, FACE, 1},
        {0xe4a6f2e3, FACE_PAIR, 2, 0}, {0x8139bb93, FACE_PAIR, 3, 1},
        // The prompts over people and things in the world, each a picture of its own
        // (Textures/Console_Switch_Abutton, _Xbutton and _Neutralbutton, the right dot).
        {0x8f3729e0, FACE, 0}, {0x79b29f37, FACE, 3}, {0x646dfe7a, FACE, 0},
    };
}

// The face buttons by slot (0 bottom, 1 right, 2 left, 3 top): the Switch's A, B, Y, X now
// are Xbox A, B, X, Y and PlayStation cross, circle, square, triangle.
void DrawFaceSymbol(Canvas & c, int scheme, int slot, float cx, float cy, float size)
{
    if (scheme == SCHEME_XBOX)
    {
        static const char kLetters[] = {'A', 'B', 'X', 'Y'};
        static const Color kColors[] = {Rgb(108, 196, 66), Rgb(232, 64, 62), Rgb(62, 142, 232), Rgb(245, 196, 32)};
        const char sz[2] = {kLetters[slot], 0};
        DrawGlyph(c, Text(sz, cx, cy, size), size * 0.17f, kColors[slot]);
    }
    else
    {
        static const char kShapes[] = {'x', 'o', 's', 't'};
        static const Color kColors[] = {Rgb(140, 174, 236), Rgb(240, 104, 112), Rgb(226, 142, 212), Rgb(58, 202, 168)};
        DrawGlyph(c, Shape(kShapes[slot], cx, cy, size * 0.78f), size * 0.15f, kColors[slot]);
    }
}

const char * ShoulderName(int scheme, int which)  // 0 L, 1 R, 2 ZL, 3 ZR
{
    static const char * const kXbox[] = {"LB", "RB", "LT", "RT"};
    static const char * const kPlayStation[] = {"L1", "R1", "L2", "R2"};
    return (scheme == SCHEME_XBOX ? kXbox : kPlayStation)[which];
}

void DrawFrame(Canvas & c, int scheme, const Frame & f)
{
    const float cx = c.w / 2.0f, cy = c.h / 2.0f;
    const Color grayTop = Rgb(104, 104, 108), grayBottom = Rgb(40, 40, 44), white = Rgb(240, 240, 240);
    switch (f.kind)
    {
    case FACE:
        DrawPanel(c, cx - 26, cy - 26, cx + 26, cy + 26, 26, 26, grayTop, grayBottom);
        DrawFaceSymbol(c, scheme, f.slot, cx, cy, 28);
        break;
    case FACE_PAIR:
        DrawPanel(c, cx - 31, cy - 15, cx - 1, cy + 15, 15, 15, grayTop, grayBottom);
        DrawPanel(c, cx + 1, cy - 15, cx + 31, cy + 15, 15, 15, grayTop, grayBottom);
        DrawFaceSymbol(c, scheme, f.slot, cx - 16, cy, 17);
        DrawFaceSymbol(c, scheme, f.slot2, cx + 16, cy, 17);
        break;
    case FACE_LETTER:
        DrawFaceSymbol(c, scheme, f.slot, cx, cy, 34);
        break;
    case BUMPER:
        DrawPanel(c, cx - 28, cy - 12, cx + 28, cy + 12, 7, 7, grayTop, grayBottom);
        DrawGlyph(c, Text(ShoulderName(scheme, f.slot), cx, cy, 14), 2.6f, white);
        break;
    case TRIGGER:
        DrawPanel(c, cx - 24, cy - 17, cx + 24, cy + 15, 14, 5, grayTop, grayBottom);
        DrawGlyph(c, Text(ShoulderName(scheme, 2 + f.slot), cx, cy, 14), 2.6f, white);
        break;
    case SHOULDER_LETTER:
        DrawGlyph(c, Text(ShoulderName(scheme, f.slot), cx, cy, 24), 4.0f, white);
        break;
    case START:  // Xbox Menu, PlayStation Options: three lines
    {
        if (scheme == SCHEME_XBOX)
        {
            DrawPanel(c, cx - 20, cy - 20, cx + 20, cy + 20, 20, 20, grayTop, grayBottom);
        }
        else
        {
            DrawPanel(c, cx - 14, cy - 22, cx + 14, cy + 22, 12, 12, grayTop, grayBottom);
        }
        Strokes s;
        for (int i = -1; i <= 1; i++)
        {
            s.Line({cx - 9, cy + i * 7.0f, cx + 9, cy + i * 7.0f});
        }
        DrawStrokes(c, s, 3, white);
        break;
    }
    case SELECT:  // Xbox View: two windows; PlayStation: the touch pad
        if (scheme == SCHEME_XBOX)
        {
            DrawPanel(c, cx - 20, cy - 20, cx + 20, cy + 20, 20, 20, grayTop, grayBottom);
            Strokes s;
            s.Line({cx - 9, cy - 3, cx - 9, cy - 9, cx + 3, cy - 9, cx + 3, cy - 3});
            s.Line({cx - 3, cy - 3, cx + 9, cy - 3, cx + 9, cy + 8, cx - 3, cy + 8, cx - 3, cy - 3});
            DrawStrokes(c, s, 2.6f, white);
        }
        else
        {
            DrawPanel(c, cx - 28, cy - 17, cx + 28, cy + 17, 6, 12, Rgb(120, 120, 126), Rgb(58, 58, 64));
        }
        break;
    }
}

// ---------------------------------------------------------------------------------------
// DXT5 blocks in the Switch GPU's block-linear layout (as tools/port10/texture.py's swizzle).

size_t Align(size_t v, size_t a)
{
    return (v + a - 1) / a * a;
}

struct Layout
{
    size_t rowBytes, rows, blockHeight, tilesAcross;
    // DXT5: a 4 x 4 block is 16 bytes; uncompressed: a pixel is 4, or `pixel` bytes.
    Layout(int width, int height, bool dxt, int pixel = 4)
    {
        rowBytes = dxt ? Align(width, 4) / 4 * 16 : width * pixel;
        rows = dxt ? Align(height, 4) / 4 : height;
        blockHeight = BlockLinearBlockHeight(rows, rows);
        tilesAcross = Align(rowBytes, 64) / 64;
    }
    size_t Size() const
    {
        return Align(rowBytes, 64) * Align(rows, 8 * blockHeight);
    }
    // Where the 16 bytes at (x / 16, row y) are: a DXT5 block (bx, by) is At(bx * 16, by),
    // a pixel (x, y) At(x * 4 - x * 4 % 16, y) + x * 4 % 16.
    size_t At(size_t x, size_t y) const
    {
        const size_t blockBytes = 512 * blockHeight, tileRow = y / 8;
        const size_t rowBase = (tileRow / blockHeight) * tilesAcross * blockBytes + (tileRow % blockHeight) * 512;
        const size_t tile = ((x % 64) / 32) * 256 + ((y % 8) / 2) * 64 + ((x % 32) / 16) * 32 + (y % 2) * 16;
        return rowBase + (x / 64) * blockBytes + tile;
    }
};

void Unpack565(uint16_t v, float out[3])
{
    out[0] = ((v >> 11) & 31) / 31.0f;
    out[1] = ((v >> 5) & 63) / 63.0f;
    out[2] = (v & 31) / 31.0f;
}

uint16_t Pack565(const float c[3])
{
    auto q = [](float v, int max) { return (int)std::max(0.0f, std::min((float)max, roundf(v * max))); };
    return (uint16_t)((q(c[0], 31) << 11) | (q(c[1], 63) << 5) | q(c[2], 31));
}

void AlphaPalette(int a0, int a1, int out[8])
{
    out[0] = a0;
    out[1] = a1;
    if (a0 > a1)
    {
        for (int i = 1; i < 7; i++)
        {
            out[i + 1] = ((7 - i) * a0 + i * a1) / 7;
        }
    }
    else
    {
        for (int i = 1; i < 5; i++)
        {
            out[i + 1] = ((5 - i) * a0 + i * a1) / 5;
        }
        out[6] = 0;
        out[7] = 255;
    }
}

// One block to 16 pixels of r, g, b, a (0..1, not premultiplied).
void DecodeBlock(const uint8_t * b, float out[16][4])
{
    int alphas[8];
    AlphaPalette(b[0], b[1], alphas);
    uint64_t ai = 0;
    for (int i = 0; i < 6; i++)
    {
        ai |= (uint64_t)b[2 + i] << (8 * i);
    }
    const uint16_t c0 = b[8] | (b[9] << 8), c1 = b[10] | (b[11] << 8);
    float pal[4][3];
    Unpack565(c0, pal[0]);
    Unpack565(c1, pal[1]);
    for (int k = 0; k < 3; k++)
    {
        pal[2][k] = (2 * pal[0][k] + pal[1][k]) / 3;
        pal[3][k] = (pal[0][k] + 2 * pal[1][k]) / 3;
    }
    const uint32_t ci = b[12] | (b[13] << 8) | (b[14] << 16) | ((uint32_t)b[15] << 24);
    for (int i = 0; i < 16; i++)
    {
        const int c = (ci >> (2 * i)) & 3;
        out[i][0] = pal[c][0];
        out[i][1] = pal[c][1];
        out[i][2] = pal[c][2];
        out[i][3] = alphas[(ai >> (3 * i)) & 7] / 255.0f;
    }
}

void EncodeBlock(const float in[16][4], uint8_t * b)
{
    // Alpha: the eight-step ramp between the block's lowest and highest.
    int amin = 255, amax = 0, a[16];
    for (int i = 0; i < 16; i++)
    {
        a[i] = (int)roundf(std::max(0.0f, std::min(1.0f, in[i][3])) * 255);
        amin = std::min(amin, a[i]);
        amax = std::max(amax, a[i]);
    }
    // With every alpha the same, each pixel takes the first end.
    b[0] = (uint8_t)amax;
    b[1] = (uint8_t)amin;
    int alphas[8];
    AlphaPalette(b[0], b[1], alphas);
    uint64_t ai = 0;
    for (int i = 0; i < 16; i++)
    {
        int best = 0;
        for (int k = 1; k < 8; k++)
        {
            if (abs(alphas[k] - a[i]) < abs(alphas[best] - a[i]))
            {
                best = k;
            }
        }
        ai |= (uint64_t)best << (3 * i);
    }
    for (int i = 0; i < 6; i++)
    {
        b[2 + i] = (uint8_t)(ai >> (8 * i));
    }

    // Colour: the two ends of the visible pixels' spread along its main direction.
    float mean[3] = {0, 0, 0};
    int n = 0;
    for (int i = 0; i < 16; i++)
    {
        if (a[i] > 8)
        {
            for (int k = 0; k < 3; k++)
            {
                mean[k] += in[i][k];
            }
            n++;
        }
    }
    float lo[3] = {0, 0, 0}, hi[3] = {0, 0, 0};
    if (n)
    {
        for (int k = 0; k < 3; k++)
        {
            mean[k] /= n;
        }
        float cov[3][3] = {};
        for (int i = 0; i < 16; i++)
        {
            if (a[i] > 8)
            {
                for (int j = 0; j < 3; j++)
                {
                    for (int k = 0; k < 3; k++)
                    {
                        cov[j][k] += (in[i][j] - mean[j]) * (in[i][k] - mean[k]);
                    }
                }
            }
        }
        float axis[3] = {1, 1, 1};
        for (int it = 0; it < 8; it++)
        {
            float next[3];
            for (int j = 0; j < 3; j++)
            {
                next[j] = cov[j][0] * axis[0] + cov[j][1] * axis[1] + cov[j][2] * axis[2];
            }
            const float len = sqrtf(next[0] * next[0] + next[1] * next[1] + next[2] * next[2]);
            if (len < 1e-8f)
            {
                break;
            }
            for (int j = 0; j < 3; j++)
            {
                axis[j] = next[j] / len;
            }
        }
        float tmin = 1e9f, tmax = -1e9f;
        for (int i = 0; i < 16; i++)
        {
            if (a[i] > 8)
            {
                const float t = (in[i][0] - mean[0]) * axis[0] + (in[i][1] - mean[1]) * axis[1] + (in[i][2] - mean[2]) * axis[2];
                tmin = std::min(tmin, t);
                tmax = std::max(tmax, t);
            }
        }
        for (int k = 0; k < 3; k++)
        {
            lo[k] = mean[k] + axis[k] * tmin;
            hi[k] = mean[k] + axis[k] * tmax;
        }
    }
    uint16_t c0 = Pack565(hi), c1 = Pack565(lo);
    if (c0 < c1)
    {
        std::swap(c0, c1);
    }
    uint32_t ci = 0;
    if (c0 != c1)
    {
        float pal[4][3];
        Unpack565(c0, pal[0]);
        Unpack565(c1, pal[1]);
        for (int k = 0; k < 3; k++)
        {
            pal[2][k] = (2 * pal[0][k] + pal[1][k]) / 3;
            pal[3][k] = (pal[0][k] + 2 * pal[1][k]) / 3;
        }
        for (int i = 0; i < 16; i++)
        {
            int best = 0;
            float bestD = 1e9f;
            for (int k = 0; k < 4; k++)
            {
                const float dr = in[i][0] - pal[k][0], dg = in[i][1] - pal[k][1], db = in[i][2] - pal[k][2];
                const float d = dr * dr * 0.3f + dg * dg * 0.59f + db * db * 0.11f;
                if (d < bestD)
                {
                    bestD = d;
                    best = k;
                }
            }
            ci |= (uint32_t)best << (2 * i);
        }
    }
    b[8] = (uint8_t)c0;
    b[9] = (uint8_t)(c0 >> 8);
    b[10] = (uint8_t)c1;
    b[11] = (uint8_t)(c1 >> 8);
    b[12] = (uint8_t)ci;
    b[13] = (uint8_t)(ci >> 8);
    b[14] = (uint8_t)(ci >> 16);
    b[15] = (uint8_t)(ci >> 24);
}

// Paints the frame's picture into the sheet's blocks. The blocks the frame touches are
// decoded first, so the pixels around it (the frames' transparent margins) are kept.
void PaintFrame(uint8_t * texels, const Layout & layout, int width, int height, int x0, int y0, int x1, int y1,
                const Canvas & c)
{
    const int bx0 = std::max(0, x0 / 4), by0 = std::max(0, y0 / 4);
    const int bx1 = std::min((width + 3) / 4, (x1 + 3) / 4), by1 = std::min((height + 3) / 4, (y1 + 3) / 4);
    for (int by = by0; by < by1; by++)
    {
        for (int bx = bx0; bx < bx1; bx++)
        {
            uint8_t * b = texels + layout.At(bx * 16, by);
            float px[16][4];
            DecodeBlock(b, px);
            for (int i = 0; i < 16; i++)
            {
                const int x = bx * 4 + i % 4 - x0, y = by * 4 + i / 4 - y0;
                if (x < 0 || y < 0 || x >= c.w || y >= c.h || bx * 4 + i % 4 >= x1 || by * 4 + i / 4 >= y1)
                {
                    continue;
                }
                const float * p = &c.px[(y * c.w + x) * 4];
                px[i][3] = p[3];
                for (int k = 0; k < 3; k++)
                {
                    px[i][k] = p[3] > 0 ? p[k] / p[3] : 0;
                }
            }
            EncodeBlock(px, b);
        }
    }
}

// The same for an uncompressed (RGBA8) sheet: the frame's pixels are replaced outright.
void PaintFrameRgba(uint8_t * texels, const Layout & layout, int x0, int y0, const Canvas & c)
{
    for (int y = 0; y < c.h; y++)
    {
        for (int x = 0; x < c.w; x++)
        {
            const size_t xb = (size_t)(x0 + x) * 4;
            uint8_t * p = texels + layout.At(xb - xb % 16, y0 + y) + xb % 16;
            const float * q = &c.px[(y * c.w + x) * 4];
            for (int k = 0; k < 3; k++)
            {
                p[k] = (uint8_t)lroundf(std::max(0.0f, std::min(1.0f, q[3] > 0 ? q[k] / q[3] : 0)) * 255);
            }
            p[3] = (uint8_t)lroundf(std::max(0.0f, std::min(1.0f, q[3])) * 255);
        }
    }
}

thread_local const TextureDefinition * tpdefLoading;

}  // namespace

namespace {

// ---------------------------------------------------------------------------------------
// The PS4's data: its own sheets (see the top).

struct ConsoleSheets
{
    SNO snoPs4 = SNO_NONE, snoXb1 = SNO_NONE, snoXbox = SNO_NONE;
};

const ConsoleSheets & Sheets()
{
    static const ConsoleSheets s = [] {
        ConsoleSheets t;
        t.snoPs4 = SNOFileLookupGUID(TEXTURE_SNO, "2DUIFontIcons_PS4");
        t.snoXb1 = SNOFileLookupGUID(TEXTURE_SNO, "2DUIFontIcons_XB1");
        // The PS4 archives ship a second Xbox sheet: the original Xbox buttons, which is the
        // style real Xbox gameplay shows (darker face buttons). Off by default via xbox_art.
        t.snoXbox = SNOFileLookupGUID(TEXTURE_SNO, "2DUIFontIcons_XBOX");
        return t;
    }();
    return s;
}

// A sheet drawn by Blizzard for a console's buttons, which the PS4's data has: left as it is.
bool ConsoleSheet(SNO sno)
{
    const ConsoleSheets & s = Sheets();
    return sno != SNO_NONE && s.snoPs4 != SNO_NONE &&
           (sno == s.snoPs4 || sno == s.snoXb1 || sno == s.snoXbox);
}

// A sheet's pictures by name: name hash -> frame. Empty until the sheet could be read.
const std::unordered_map<uint32_t, int32> & SheetFrames(SNO sno)
{
    static std::mutex m;
    static std::unordered_map<SNO, std::unordered_map<uint32_t, int32>> cache;
    std::lock_guard<std::mutex> lock(m);
    std::unordered_map<uint32_t, int32> & frames = cache[sno];
    if (frames.empty())
    {
        ScopedTextureDefinitionLockR lock(sno);
        const TextureDefinition * pdef = lock;
        if (pdef && pdef->ptFrame)
        {
            for (uint32 i = 0; i < pdef->dwFrameCount; i++)
            {
                frames.emplace((uint32_t)pdef->ptFrame[i].hImageHandle, (int32)i);
            }
        }
    }
    return frames;
}

// Blizzard's Xbox One art from the PS4's archives, like SanctuaryPort's glyph atlas: the unused
// XB1 button sheet is copied as it loads, so the world prompt can show its real A instead of one
// drawn here. Nothing is written to disk or taken from another project's files.
struct Xb1SheetCopy
{
    std::vector<uint8_t> texels;
    int width = 0, height = 0;
    size_t size = 0;
};
Xb1SheetCopy g_xb1Sheet;

bool CaptureXb1Sheet(const TextureDefinition * pdef, const uint8_t * pTexels, uint32 dwSize)
{
    if (!pdef || !pTexels || g_xb1Sheet.width > 0 || Sheets().snoXb1 == SNO_NONE ||
        pdef->tHeader.snoHandle != Sheets().snoXb1 || pdef->eTexFormat != TEXTUREFORMAT_DXT5)
    {
        return false;
    }
    const int width = (int)pdef->dwWidth, height = (int)pdef->dwHeight;
    const Layout layout(width, height, true);
    if (width < 64 || height < 64 || layout.Size() > dwSize)
    {
        return false;
    }
    g_xb1Sheet.texels.assign(pTexels, pTexels + layout.Size());
    g_xb1Sheet.width = width;
    g_xb1Sheet.height = height;
    g_xb1Sheet.size = layout.Size();
    fprintf(stderr, "controller icons: kept Blizzard's Xbox One button sheet (%dx%d)\n", width, height);
    return true;
}

// The reverse of PaintFrame: a frame's DXT5 block into a premultiplied Canvas.
Canvas ReadFrameDxt5(const uint8_t * texels, const Layout & layout, int width, int height,
                     int x0, int y0, int x1, int y1)
{
    Canvas c(x1 - x0, y1 - y0);
    const int bx0 = std::max(0, x0 / 4), by0 = std::max(0, y0 / 4);
    const int bx1 = std::min((width + 3) / 4, (x1 + 3) / 4);
    const int by1 = std::min((height + 3) / 4, (y1 + 3) / 4);
    for (int by = by0; by < by1; by++)
    {
        for (int bx = bx0; bx < bx1; bx++)
        {
            const uint8_t * b = texels + layout.At(bx * 16, by);
            float px[16][4];
            DecodeBlock(b, px);
            for (int i = 0; i < 16; i++)
            {
                const int x = bx * 4 + i % 4 - x0, y = by * 4 + i / 4 - y0;
                if (x < 0 || y < 0 || x >= c.w || y >= c.h)
                {
                    continue;
                }
                const float a = px[i][3];
                float * q = &c.px[(y * c.w + x) * 4];
                for (int k = 0; k < 3; k++)
                {
                    q[k] = px[i][k] * a;
                }
                q[3] = a;
            }
        }
    }
    return c;
}

// Bilinear filtering: nearest-neighbour sampling made the scaled A visibly jagged in the
// prompt's 1-bit-alpha (ARGB1555) picture. The source Canvas is premultiplied, so blending its
// four samples before the destination blend keeps the edges smooth.
void BlitScaled(Canvas & c, const Canvas & src, int dx, int dy, int dw, int dh)
{
    if (src.w <= 0 || src.h <= 0 || dw <= 0 || dh <= 0)
    {
        return;
    }
    for (int y = 0; y < dh; y++)
    {
        const float sy = (y + 0.5f) * src.h / dh - 0.5f;
        const int y0 = (int)floorf(sy), y1 = y0 + 1;
        const float fy = sy - y0;
        for (int x = 0; x < dw; x++)
        {
            const float sx = (x + 0.5f) * src.w / dw - 0.5f;
            const int x0 = (int)floorf(sx), x1 = x0 + 1;
            const float fx = sx - x0;
            float q[4] = {0, 0, 0, 0};
            for (int j = 0; j < 2; j++)
            {
                for (int i = 0; i < 2; i++)
                {
                    const int xx = i ? x1 : x0, yy = j ? y1 : y0;
                    if (xx < 0 || yy < 0 || xx >= src.w || yy >= src.h)
                    {
                        continue;
                    }
                    const float w = (i ? fx : 1 - fx) * (j ? fy : 1 - fy);
                    const float * s = &src.px[(yy * src.w + xx) * 4];
                    for (int k = 0; k < 4; k++)
                    {
                        q[k] += s[k] * w;
                    }
                }
            }
            if (q[3] <= 0)
            {
                continue;
            }
            const int px = dx + x, py = dy + y;
            if (px < 0 || py < 0 || px >= c.w || py >= c.h)
            {
                continue;
            }
            float * p = &c.px[(py * c.w + px) * 4];
            for (int k = 0; k < 4; k++)
            {
                p[k] = q[k] + p[k] * (1 - q[3]);
            }
        }
    }
}

// The XB1 sheet's "button1" is the Xbox A. SanctuaryPort uses that same picture for the prompt
// over people and things; draw it when the sheet has loaded, full-size and without a panel.
bool XboxPromptArt(Canvas & c, float cx, float cy, float size)
{
    if (g_xb1Sheet.width <= 0 || Sheets().snoXb1 == SNO_NONE)
    {
        return false;
    }
    const auto & frames = SheetFrames(Sheets().snoXb1);
    auto it = frames.find(NameHash("button1"));
    if (it == frames.end())
    {
        return false;
    }
    ScopedTextureDefinitionLockR lock(Sheets().snoXb1);
    const TextureDefinition * pdef = lock;
    if (!pdef || !pdef->ptFrame || it->second < 0 || (uint32)it->second >= pdef->dwFrameCount)
    {
        return false;
    }
    const TexFrame & t = pdef->ptFrame[it->second];
    const int w = g_xb1Sheet.width, h = g_xb1Sheet.height;
    const int x0 = std::max(0, (int)lroundf(t.flU0 * w)), y0 = std::max(0, (int)lroundf(t.flV0 * h));
    const int x1 = std::min(w, (int)lroundf(t.flU1 * w)), y1 = std::min(h, (int)lroundf(t.flV1 * h));
    if (x1 <= x0 || y1 <= y0)
    {
        return false;
    }
    const Canvas src = ReadFrameDxt5(g_xb1Sheet.texels.data(), Layout(w, h, true), w, h, x0, y0, x1, y1);
    const int dw = std::max(1, (int)lroundf(size)), dh = dw;
    BlitScaled(c, src, (int)lroundf(cx - dw / 2.0f), (int)lroundf(cy - dh / 2.0f), dw, dh);
    static std::atomic<bool> s_artSaid{false};
    if (!s_artSaid.exchange(true))
    {
        fprintf(stderr, "controller icons: the world prompt shows Blizzard's Xbox A (%d,%d)-(%d,%d)\n", x0, y0, x1, y1);
    }
    return true;
}

}  // namespace

// The game's own name hash for a picture (XHashKey<LPCSTR>): unlike NameHash, it keeps the
// case, as the sheets' frames do for names such as Dpad_H_Button.
static uint32_t ExactNameHash(const char * sz)
{
    uint32_t h = 0;
    for (; *sz; ++sz)
    {
        h = h * 33 + (uint8_t)*sz;
    }
    return h;
}

// The skill bar's seven bindings get their own icon names, so the plain-text style can be
// applied there only. Every other prompt (menus, dialogs) keeps Blizzard's original pictures.
extern "C" CRefString D3ModSkillIconName(const char * sz)
{
    CRefString result(sz ? sz : "");
    if (sz && d3_controller_scheme() == SCHEME_XBOX && d3_mod_on("xbox_art"))
    {
        static const struct { const char * from, * to; } kNames[] = {
            {"{icon:button1}", "{icon:skillbar_a}"}, {"{icon:button2}", "{icon:skillbar_b}"},
            {"{icon:button3}", "{icon:skillbar_x}"}, {"{icon:button4}", "{icon:skillbar_y}"},
            {"{icon:l1}", "{icon:skillbar_lb}"},     {"{icon:r1}", "{icon:skillbar_rb}"},
            {"{icon:l2}", "{icon:skillbar_lt}"},     {"{icon:r2}", "{icon:skillbar_rt}"},
        };
        for (const auto & name : kNames)
        {
            if (strcmp(sz, name.from) == 0)
            {
                result = name.to;
                break;
            }
        }
    }
    return result;
}

// Called with each picture the game looks up by name (ImageCollectionGetImageInfo): first the
// Loose Files mod's own pictures (icons.txt), then, from the
// PS4's data, a picture of the PS4 sheet becomes the scheme's (see the top). Returns true when
// it supplied a picture the game's list lacks, so the look-up reports it found.
//
// The hero creation screen's prompts (UIConsoleHeroCreate.cpp, gControllerInputIcon) name
// l_stick_H_Button and l_stick_V_Button, which only the Switch's sheet has. The PS4's list has
// neither, so the prompts were blank (issue #3); they show the left stick's picture.
// The Loose Files mod's icons.txt (src/mods/loose_files.cpp), when that mod is built in.
bool D3ModLooseImage(int eCollection, uint32 hImage, SNO & snoTexture, int32 & nFrame) __attribute__((weak));

bool D3ModIconsImage(int eCollection, uint32 hImage, ImageTextureFrame & tFrame)
{
    // A picture of the loose folder's (a new item's icon) comes first, in every collection.
    if (D3ModLooseImage)
    {
        SNO snoTexture = SNO_NONE;
        int32 nFrame = 0;
        if (D3ModLooseImage(eCollection, hImage, snoTexture, nFrame))
        {
            tFrame.snoTexture = snoTexture;
            tFrame.nFrame = nFrame;
            return true;
        }
    }
    if (eCollection != 2 /* IMAGE_COLLECTION_UI */)
    {
        return false;
    }
    const int scheme = d3_controller_scheme();
    const ConsoleSheets & s = Sheets();
    if (s.snoPs4 == SNO_NONE)
    {
        return false;
    }
    // The XBOX sheet is the original Xbox button style seen in real Xbox gameplay; XB1 is the
    // coloured Xbox One style. The xbox_art option picks the former when it is available.
    SNO snoScheme = s.snoPs4;
    if (scheme == SCHEME_XBOX)
    {
        snoScheme = d3_mod_on("xbox_art") && s.snoXbox != SNO_NONE ? s.snoXbox : s.snoXb1;
    }
    // The skill bar's own icon names: real XB1 frames with the letter-only hashes the game
    // uses, so no other prompt is touched and no label is painted by hand.
    if (scheme == SCHEME_XBOX && d3_mod_on("xbox_art") && s.snoXb1 != SNO_NONE)
    {
        static const struct { uint32 name, frame; } kSkill[] = {
            {NameHash("skillbar_a"),  0xabfe976c}, {NameHash("skillbar_b"),  0xf8f8d42d},
            {NameHash("skillbar_x"),  0x45f310ee}, {NameHash("skillbar_y"),  0x92ed4daf},
            {NameHash("skillbar_lb"), 0x4d1eb91c}, {NameHash("skillbar_rb"), 0xd6a9b662},
            {NameHash("skillbar_lt"), 0x9a18f5dd}, {NameHash("skillbar_rt"), 0x23a3f323},
        };
        for (const auto & skill : kSkill)
        {
            if (hImage == skill.name)
            {
                const auto & frames = SheetFrames(s.snoXb1);
                auto it = frames.find(skill.frame);
                if (it == frames.end())
                {
                    return false;
                }
                tFrame.snoTexture = s.snoXb1;
                tFrame.nFrame = it->second;
                // The game's image list has no entry for the skill-bar name; report that we
                // supplied a picture so the text control actually draws it.
                return true;
            }
        }
    }
    if (tFrame.snoTexture == SNO_NONE)
    {
        if (hImage != ExactNameHash("l_stick_H_Button") && hImage != ExactNameHash("l_stick_V_Button"))
        {
            return false;
        }
        SNO snoStick = snoScheme;
        auto it = SheetFrames(snoStick).find(NameHash("l_stick"));
        if (it == SheetFrames(snoStick).end() && snoStick == s.snoXbox && s.snoXb1 != SNO_NONE)
        {
            snoStick = s.snoXb1;
            it = SheetFrames(snoStick).find(NameHash("l_stick"));
        }
        if (it == SheetFrames(snoStick).end())
        {
            return false;
        }
        tFrame.snoTexture = snoStick;
        tFrame.nFrame = it->second;
        return true;
    }
    if (scheme == SCHEME_SWITCH || tFrame.snoTexture != s.snoPs4)
    {
        return false;
    }
    SNO snoTarget = snoScheme;
    uint32_t hTarget = hImage;
    if (hImage == NameHash("button1"))
    {
        hTarget = NameHash("button2");
    }
    else if (hImage == NameHash("button2"))
    {
        hTarget = NameHash("button1");
    }
    else if (snoTarget == s.snoXb1 || snoTarget == s.snoXbox)
    {
        if (hImage == NameHash("options"))
        {
            hTarget = NameHash("menu");
        }
        else if (hImage == NameHash("share") || hImage == NameHash("touchpad_left") || hImage == NameHash("touchpad_right"))
        {
            hTarget = NameHash("view");
        }
    }
    if (snoTarget == s.snoPs4 && hTarget == hImage)
    {
        return false;
    }
    int32 nFrame = -1;
    {
        const std::unordered_map<uint32_t, int32> & frames = SheetFrames(snoTarget);
        auto it = frames.find(hTarget);
        if (it != frames.end())
        {
            nFrame = it->second;
        }
    }
    // The original Xbox sheet does not name every picture the Xbox One one has: use XB1 for
    // anything it lacks, so no prompt goes blank.
    if (nFrame < 0 && snoTarget == s.snoXbox && s.snoXb1 != SNO_NONE)
    {
        snoTarget = s.snoXb1;
        const std::unordered_map<uint32_t, int32> & frames = SheetFrames(snoTarget);
        auto it = frames.find(hTarget);
        if (it != frames.end())
        {
            nFrame = it->second;
        }
    }
    if (nFrame >= 0)
    {
        static std::atomic<bool> s_said{false};
        if (!s_said.exchange(true))
        {
            const char * szSheet = snoTarget == s.snoXbox ? "Xbox" : snoTarget == s.snoXb1 ? "Xbox One" : "PlayStation 4";
            fprintf(stderr, "controller icons: the PS4 data's own %s buttons\n", szSheet);
        }
        tFrame.snoTexture = snoTarget;
        tFrame.nFrame = nFrame;
    }
    return false;
}

// Called with the prompt the Switch's button map gives for a skill's button (sButtonToIconName,
// ControllerSchemeDefinition.cpp; patched in DecompSources.cmake). The map names the Switch's
// pictures: its A, the game's first button (confirm, and the primary skill), is {icon:button2}.
// But the text it goes into is drawn as every other prompt, which the game writes the Xbox
// way and turns into the Switch's names (AdjustUIButtonIconForSwitch swaps button1 and
// button2), so the skill bar showed the right button for the bottom one and back (issue
// #28). Returns the Xbox name for those two, NULL for the others, which need no change.
const char * D3ModIconsActionName(const char * sz)
{
    if (sz && strcmp(sz, "{icon:button2}") == 0)
    {
        return "{icon:button1}";
    }
    if (sz && strcmp(sz, "{icon:button1}") == 0)
    {
        return "{icon:button2}";
    }
    return NULL;
}

// The prompt over people and things in the world, from the PS4's data. The game shows the
// effect group console_Button_PS3_X there (GLOBALSNO_EFFECT_GROUP_INTERACT_ICON; the Switch's
// neutral one is not in the PS4's data), whose picture, Textures/Console_Button_PS3_X, is the
// PlayStation cross. For the Xbox and Switch schemes it is repainted as their button that
// talks or uses (issue #120): Xbox A, and for the Switch scheme the right button. The Switch
// scheme leaves the PS4's button sheet as it is, so the HUD and menus show that right button
// as the PlayStation circle ("circle Accept"), and so does this prompt (it showed the Switch's
// A, the only Switch picture on screen). The PlayStation scheme keeps Blizzard's picture.
namespace {

SNO WorldPromptTexture()
{
    static const SNO sno = SNOFileLookupGUID(TEXTURE_SNO, "Console_Button_PS3_X");
    return sno;
}

void DrawWorldPrompt(Canvas & c, int scheme, bool useXboxArt)
{
    const float cx = c.w / 2.0f, cy = c.h / 2.0f, r = std::min(c.w, c.h) * 0.48f;
    // Blizzard's art is the whole prompt: a full-size Xbox A, with no grey circle behind it.
    // The mod's own drawing below keeps the old small button and panel as the fallback.
    if (scheme == SCHEME_XBOX && useXboxArt &&
        XboxPromptArt(c, cx, cy, std::min(c.w, c.h) * 0.95f))
    {
        return;
    }
    DrawPanel(c, cx - r, cy - r, cx + r, cy + r, r, r, Rgb(104, 104, 108), Rgb(40, 40, 44));
    const float size = r * 1.1f;
    if (scheme == SCHEME_XBOX)
    {
        DrawFaceSymbol(c, scheme, 0, cx, cy, size);
    }
    else
    {
        DrawFaceSymbol(c, SCHEME_PLAYSTATION, 1, cx, cy, size);  // circle, as the PS4 sheet shows it
    }
}

// The picture is 16-bit (ARGB1555: one bit of alpha at the top, then blue, green and red, red
// lowest). Each of its levels is painted, as the prompt is drawn smaller than the picture.
void PaintWorldPrompt1555(const TextureDefinition * pdef, uint8_t * pTexels, uint32 dwSize, int scheme)
{
    size_t at = 0;
    int levels = 0;
    for (int w = (int)pdef->dwWidth, h = (int)pdef->dwHeight; levels <= (int)pdef->dwMipMapLevelMax;
         w = std::max(w / 2, 1), h = std::max(h / 2, 1))
    {
        const Layout layout(w, h, false, 2);
        if (at + layout.Size() > dwSize)
        {
            break;
        }
        Canvas c(w, h);
        DrawWorldPrompt(c, scheme, d3_mod_on("xbox_art") != 0);
        for (int y = 0; y < h; y++)
        {
            for (int x = 0; x < w; x++)
            {
                const float * q = &c.px[(y * w + x) * 4];
                auto five = [&](int k) { return (int)lroundf(std::max(0.0f, std::min(1.0f, q[3] > 0 ? q[k] / q[3] : 0)) * 31); };
                const uint16_t v = (uint16_t)((q[3] >= 0.5f ? 0x8000 : 0) | five(2) << 10 | five(1) << 5 | five(0));
                const size_t xb = (size_t)x * 2;
                memcpy(pTexels + at + layout.At(xb - xb % 16, y) + xb % 16, &v, 2);
            }
        }
        at += layout.Size();
        levels++;
    }
    fprintf(stderr, "controller icons: the prompt over people and things shows %s (%dx%d, 16-bit, %d of %d levels)\n",
            scheme == SCHEME_XBOX ? "Xbox A" : "the PlayStation circle (Switch scheme)", (int)pdef->dwWidth, (int)pdef->dwHeight, levels,
            (int)pdef->dwMipMapLevelMax + 1);
}

// Repaints the world prompt's picture as it loads; returns true when pdef was that picture.
bool PaintWorldPrompt(const TextureDefinition * pdef, void * pTexels, uint32 dwSize, int scheme)
{
    const SNO sno = WorldPromptTexture();
    if (sno == SNO_NONE || pdef->tHeader.snoHandle != sno)
    {
        return false;
    }
    if (scheme == SCHEME_PLAYSTATION)
    {
        return true;
    }
    const bool dxt = pdef->eTexFormat == TEXTUREFORMAT_DXT5;
    const int width = (int)pdef->dwWidth, height = (int)pdef->dwHeight;
    if (pdef->eTexFormat == TEXTUREFORMAT_ARGB1555 && width > 0 && height > 0 && width <= 512 && height <= 512)
    {
        PaintWorldPrompt1555(pdef, (uint8_t *)pTexels, dwSize, scheme);
        return true;
    }
    if ((!dxt && pdef->eTexFormat != TEXTUREFORMAT_ARGB8888) || width <= 0 || height <= 0 || width > 512 || height > 512)
    {
        fprintf(stderr, "controller icons: the world prompt's picture is format %d, %dx%d; left as it is\n", (int)pdef->eTexFormat,
                width, height);
        return true;
    }
    const Layout layout(width, height, dxt);
    if (layout.Size() > dwSize)
    {
        fprintf(stderr, "controller icons: the world prompt's picture is not as expected; left as it is\n");
        return true;
    }
    // Each frame of the picture, or the whole of it when it lists none.
    std::vector<int> rects;
    for (uint32 i = 0; pdef->ptFrame && i < pdef->dwFrameCount; i++)
    {
        const TexFrame & t = pdef->ptFrame[i];
        const int x0 = (int)lroundf(t.flU0 * width), y0 = (int)lroundf(t.flV0 * height);
        const int x1 = (int)lroundf(t.flU1 * width), y1 = (int)lroundf(t.flV1 * height);
        if (x1 > x0 && y1 > y0 && x0 >= 0 && y0 >= 0 && x1 <= width && y1 <= height)
        {
            rects.insert(rects.end(), {x0, y0, x1, y1});
        }
    }
    if (rects.empty())
    {
        rects = {0, 0, width, height};
    }
    for (size_t i = 0; i < rects.size(); i += 4)
    {
        Canvas c(rects[i + 2] - rects[i], rects[i + 3] - rects[i + 1]);
        DrawWorldPrompt(c, scheme, d3_mod_on("xbox_art") != 0);
        if (dxt)
        {
            PaintFrame((uint8_t *)pTexels, layout, width, height, rects[i], rects[i + 1], rects[i + 2], rects[i + 3], c);
        }
        else
        {
            PaintFrameRgba((uint8_t *)pTexels, layout, rects[i], rects[i + 1], c);
        }
    }
    fprintf(stderr, "controller icons: the prompt over people and things shows %s (%dx%d, %d frames)\n",
            scheme == SCHEME_XBOX ? "Xbox A" : "the PlayStation circle (Switch scheme)", width, height, (int)(rects.size() / 4));
    return true;
}

}  // namespace

// Called around each texture's GFXNX64NVN::LoadAllMipLevels (TextureDefinition.cpp).
void D3ModIconsBegin(const TextureDefinition * pdef)
{
    tpdefLoading = pdef;
}

// Called by GFXNX64NVN::LoadAllMipLevels with the texels it has just copied to the GPU's
// memory, before it flushes them.
void D3ModIconsData(void * pTexels, uint32 dwSize)
{
    const TextureDefinition * pdef = tpdefLoading;
    void D3ModSteedTexture(const TextureDefinition *, void *, uint32);  // src/mods/steed.cpp
    D3ModSteedTexture(pdef, pTexels, dwSize);
    CaptureXb1Sheet(pdef, (const uint8_t *)pTexels, dwSize);
    const int scheme = d3_controller_scheme();
    if (pdef && pTexels && Sheets().snoPs4 != SNO_NONE && PaintWorldPrompt(pdef, pTexels, dwSize, scheme))
    {
        return;
    }
    if (!pdef || !pTexels || scheme == SCHEME_SWITCH || ConsoleSheet(pdef->tHeader.snoHandle))
    {
        return;
    }
    // The Switch's file list keeps only hashes of texture names, so a picture of a button is
    // known by its frame's name: a DXT5 sheet with at least two of the frames below, or an
    // uncompressed picture whose one frame is one of them.
    const bool dxt = pdef->eTexFormat == TEXTUREFORMAT_DXT5;
    if ((!dxt && pdef->eTexFormat != TEXTUREFORMAT_ARGB8888) || !pdef->ptFrame || pdef->dwFrameCount == 0 ||
        (!dxt && pdef->dwFrameCount != 1))
    {
        return;
    }
    {
        static const std::vector<Frame> kFrames = Frames();
        int nFound = 0;
        for (uint32 i = 0; i < pdef->dwFrameCount && nFound < 2; i++)
        {
            for (const Frame & f : kFrames)
            {
                nFound += (uint32_t)pdef->ptFrame[i].hImageHandle == f.hash;
            }
        }
        if (nFound < (dxt ? 2 : 1))
        {
            return;
        }
    }
    const int width = (int)pdef->dwWidth, height = (int)pdef->dwHeight;
    const Layout layout(width, height, dxt);
    if (layout.Size() > dwSize)
    {
        fprintf(stderr, "controller icons: the button sheet is not as expected; the Switch's buttons stay\n");
        return;
    }
    int nPainted = 0;
    for (const Frame & f : Frames())
    {
        for (uint32 i = 0; i < pdef->dwFrameCount; i++)
        {
            const TexFrame & t = pdef->ptFrame[i];
            if ((uint32_t)t.hImageHandle != f.hash)
            {
                continue;
            }
            const int x0 = (int)lroundf(t.flU0 * width), y0 = (int)lroundf(t.flV0 * height);
            const int x1 = (int)lroundf(t.flU1 * width), y1 = (int)lroundf(t.flV1 * height);
            if (x1 <= x0 || y1 <= y0 || x0 < 0 || y0 < 0 || x1 > width || y1 > height || x1 - x0 > 256 || y1 - y0 > 256)
            {
                continue;
            }
            Canvas c(x1 - x0, y1 - y0);
            DrawFrame(c, scheme, f);
            if (dxt)
            {
                PaintFrame((uint8_t *)pTexels, layout, width, height, x0, y0, x1, y1, c);
            }
            else
            {
                PaintFrameRgba((uint8_t *)pTexels, layout, x0, y0, c);
            }
            nPainted++;
        }
    }
    fprintf(stderr, "controller icons: %s buttons (%d pictures, %ux%u sheet)\n", scheme == SCHEME_XBOX ? "Xbox" : "PlayStation",
            nPainted, pdef->dwWidth, pdef->dwHeight);
}
