# Shaders: what the game data contains

Investigated 2026-11-22 by running the game with the do-nothing graphics driver
and capturing what it loads. Numbers are from start-up through the opening videos;
more shaders load with each area of the game.

## Findings

- **No shader source is shipped.** Each compiled shader file has exactly two
  sections: machine code for the Switch's GPU, and a reflection table. There is no
  assembly listing, no debug section and no source text.
- **The reflection table is complete and readable.** It names every input
  (`vs_TEXCOORD0` ...), every constant in the constant block (`CBMain`: `fogColor`,
  `matWorldViewProj`, `alphaTestRef`, `hitFlashColorMul` ...) with its offset, and
  the samplers. The game itself reads this table to bind things.
- **The shaders came from HLSL.** Names such as `hlslcc_mtx4x4matWorldViewProj` are
  the mark of HLSLcc, a tool that converts Direct3D shaders to GLSL. So the Switch
  shaders are the PC game's shaders, converted and recompiled. The intermediate
  GLSL is not in the data.
- **They are small and repetitive.** 1,678 programs are created at start-up, 1,312
  of them distinct, 3.7 MB of code in all. A typical shader is 60 instructions; the
  largest is 1,128.
- **43 different instructions cover everything.** Decoded against a reference
  table (below), the 238,057 instructions in the start-up set use 43 instruction
  types; 48 words (0.02%) are not instructions at all. Three of them, multiply-add,
  multiply and add on floats, are two thirds of all code.
- **Vertex and fragment only.** No geometry, tessellation or compute shaders.

## What this means

Rewriting by hand is out: there is no source to work from and over a thousand
variants. The practical route is a **translator** from the Switch GPU's machine
code to the host's shading language, run on the player's own data, with results
cached in an ignored folder. Three things make that tractable here:

1. The instruction variety is small, so the translator needs a few dozen
   instruction types, not the GPU's whole set.
2. The reflection table supplies every name, offset and binding, which is the part
   a translator normally has to guess.
3. Every shader came through the same two tools, so the code is regular.

Switch emulators translate this same machine code, which shows it can be done, and
their public documentation describes the instruction encoding.

## Consequence for the renderer design

The graphics driver (NVN) is handed only the GPU code and a control block. The
reflection table stays on the game's side of that boundary. A renderer that
replaces the game's Switch backend files (`Gfx/NX64/`, approach A in the
architecture document) sees the whole compiled-shader file, reflection included;
one that implements the driver interface underneath them (approach B) does not.

That looked like a reason to prefer A. It is not: the translator, once written,
needs only the GPU code. The reflection names are a reading aid for people. The
renderer therefore implements the driver interface (B).

## Instructions used

`python3 tools/shader_stats.py <dump folder>` prints this table from a dump.

| Group | Instructions (uses) |
|---|---|
| Float arithmetic | `ffma` 74,632, `fmul` 57,963, `fadd` 26,012, `fmnmx` 5,186, `fmul32i` 148, `fadd32i` 137, `rro` 750 |
| Functions (reciprocal, square root, sine, exponent ...) | `mufu` 10,108 |
| Reading inputs and constants, writing outputs | `ld` 13,785, `st` 13,223, `ipa` 8,226 |
| Moves and constants | `mov` 4,910, `mov32i` 1,548, `sel` 6 |
| Conversions | `i2f` 4,458, `f2f` 28, `f2i` 8, `i2i` 5 |
| Comparison and flow | `bra` 3,975, `isetp` 2,638, `fsetp` 822, `fset` 175, `psetp` 1, `kil` 579, `exit` 1,313, `nop` 3,284 |
| Textures | `texs` 2,561, `tex` 18, `tld4s` 10, `tlds` 1, `txq` 1, `depbar` 208 |
| Integer and bit operations | `xmad` 1,198, `lop` 51, `lop3` 14, `iadd` 10, `iadd3` 3, `imnmx` 3, `shl` 3, `shr` 3, `bfi` 1, `lop32i` 1 |
| Other | `vset` 3 |

## The reference

The Switch's GPU belongs to NVIDIA's GM107 ("Maxwell") family. The instruction
table is from envytools (`envydis/gm107.c`), an MIT-licensed reverse-engineering
project, downloaded with the owner's permission. `tools/gen_gm107_table.py`
converts it to `src/shader/gm107.json`, which is committed together with the
licence text (`src/shader/LICENSE-envytools`); the tools read only that. The table
gives each instruction's bit pattern, name and operand fields. It does not describe
the 0x50-byte program header or the control block.

## Reading a shader

`python3 tools/shader_disasm.py FILE.glslc` prints a shader as text, with the
reflection names beside the instructions that use them. A typical pixel shader
reads as: divide by depth, interpolate each input, sample the textures, compare
against `CBMain.alphaTestRef` and discard, multiply by the vertex colour, write the
result.

Three conventions connect the code to the reflection table. They are not in the
instruction reference; `--summary` checks them against every captured shader:

| Convention | Check over 1,010 shaders |
|---|---|
| Input at location L is `a[0x80 + 16*L]`; position is `a[0x70]` | All 633 vertex shaders read only inputs they declare |
| Constant block with binding B is `c[B + 3]` | 95,166 of 96,798 constant reads resolve to a named constant; the rest are `c[1]` (below) |
| Texture handle H is the sampler with binding `(H - 8) / 2` | All 1,085 texture reads resolve to a named sampler |

## Literal constants: `c[1]`

Constant reads from block `c[1]` are not a block the game declares. They are the
shader's own literal numbers that do not fit inside an instruction (for example
2/255, used to unpack a normal stored as bytes). The compiler puts them in a pool
after the code. The control block holds the pool's size at offset 0x6fc and its
position within the code at 0x700; in all 1,010 captured shaders every `c[1]` read
falls inside that pool, and shaders without such reads have an empty pool. The
driver binds the pool as buffer 1.

## Control flow

- 432 of 1,010 shaders have no branch at all.
- Every other branch but two goes forward: 3,070 forward branches, almost all
  conditional. The game's lighting loop ("for each of up to 16 lights") was unrolled
  by the original compiler into sixteen "if fewer lights than this, skip to the end"
  tests.
- Two branches in the whole set go backward inside a shader body: two real loops.
- The backward branch that ends every shader is a stop-here loop after `exit`, not
  part of the program.

So the translator needs forward-only structure recovery plus a general fallback for
the two loops.

## Every shader, up front

The compiled shaders live in the game's shader files (`Shaders/*.shd` in the RomFS's
archives): each pass holds a vertex and a pixel program as GLSLC output, the same blob the
game hands to the driver. `tools/switch_shaders.py --romfs <dump>/romfs --cache <cache>`
reads them all and writes each program as `<hash>.code`, named and cut exactly as the
renderers write one they meet (FNV-1a of the GPU code; the code up to the end of its
instructions), so `shader_translate.py --cache` translates all of them before the game
first starts. In 2.7.7 that is 1,315 programs in 1,569 files (checked 2026-12-05: the 1,300
`.code` files a desktop build had written while playing are all among them, byte for byte),
and all 1,315 translate. The release's Switch setup does this instead of starting the game
hidden to meet its first shaders.

## The translator

`python3 tools/shader_translate.py FILE.glslc` prints a shader as Metal shading
language; `--all FOLDER OUT` translates a folder.

The GPU code is a register machine, and the translation keeps that shape exactly:
one Metal `uint` per register holding the bit pattern, one statement per
instruction, nothing simplified. Forward branches become numbered blocks that a
taken branch skips over; a shader with a backward branch becomes a loop around a
`switch`. Instructions it does not handle are reported, never guessed.

Result on the 1,010 captured shaders (2026-11-22):

- Update, same day: with the fixes listed under "What drawing taught" below, 1,310 of
  the 1,312 start-up shaders translate and compile, and they draw the menu correctly.
- **990 translate completely, and all 990 compile** with the system's Metal
  framework (`tools/mslcheck.m`; Xcode's separate Metal compiler is not installed
  on the development machine, and is not needed).
- 20 use instructions not handled yet: 3D textures (4), two other texture forms
  (4), texture size queries (3), gather (2), and seven rare integer or store
  instructions used by one or two shaders each.

**Compiling is not the same as being correct.** No translated shader has drawn
anything yet. These rules were inferred, not taken from the reference, and are the
first suspects if a picture comes out wrong:

| Rule | Basis |
|---|---|
| A texture read writes its selected components, in order, to two register pairs | One shader read by hand, where the later uses fit |
| `fmnmx` gives the minimum when its predicate is true, the maximum otherwise | Memory of the open-source driver's encoder |
| `xmad` pairs are a 32-bit multiply built from two 16-bit steps | The standard pattern; only two variants occur |
| A 64-bit constant load fills two consecutive registers | Inferred from the size flag |
| A depth-only pixel shader returns depth in `r1`; others return colour in `r0`-`r3` | Memory of emulator behaviour; three depth-only shaders exist |
| Range reduction before sine and exponent (`rro`) can be skipped | The host functions accept any argument |
| A compare's second predicate output receives the opposite result | Memory; rarely used |
| Interpolated inputs are already perspective-correct in Metal, so the shader's own multiply by depth is dropped | Reasoned from how both pipelines work |

## What drawing taught

Things that only showed up once translated shaders were drawing (2026-11-22):

- **Where the code ends.** After the instructions come the literal pool and padding,
  and those bytes often decode as plausible instructions. The control block gives the
  length of the instructions at offset 0x6f8, not counting the 0x30-byte header in
  front of them; the driver cuts the code at that length plus 0x30 before the
  translator sees it. (Until 2026-11-22 the header was not added, which cut up to six
  instructions off the end of some shaders: glows came out white because their last
  colour and alpha instructions were missing.) Most earlier "unsupported instruction" reports were this.
- **The vertex number** is read as an attribute at `a[0x2fc]` (the instance number at
  `a[0x2f8]`). Full-screen passes build their corners from it.
- **3D textures are laid out differently from 2D ones**: blocks are one tile high and
  up to 16 slices deep. Read off the game's 64x64x64 colour lookup table, whose
  contents are nearly their own coordinates.
- **The game's gamma pass samples the texture it is drawing into.** The Switch's GPU
  allows that for one-to-one passes; Metal needs a copy.
- The inferred rules for texture reads, literal pools, integer inputs, interpolation
  and the 16-bit multiply pairs all produce a correct picture. Still unconfirmed:
  depth-only shaders, `fmnmx`, and gather.

## Pipelines without hitches (Vulkan)

The game only shows which two shaders go together, and with what blending and vertex layout,
when it draws, and a Vulkan pipeline bakes all of that together. Making each one on its first
draw hitched the first time an area or effect was seen. Now:

- Where the driver has `VK_EXT_graphics_pipeline_library`, each shader is compiled on its own on
  a background thread as the game loads it (in loading screens); a draw joins ready-made parts,
  which compiles nothing. `D3_VULKAN_GPL=0` turns it off.
- The driver's work is kept between runs (`pipeline-cache.bin`), and the pipelines made are
  listed (`pipelines.bin`) and made ahead at the next start. `D3_VULKAN_WARM=0` turns that off.
- The log's "vulkan: pipelines:" lines say what was used.

**Tested on NVIDIA only for now** (first play on our test route: 39 stutters before, 13 after,
none of them pipeline builds). AMD, Intel and Linux drivers are untested; report problems with
the log, and try `D3_VULKAN_GPL=0`.

## Pipelines without hitches (Metal)

Metal compiles a pipeline's two shaders for the GPU as the pipeline is made, with its vertex
layout and blending. macOS keeps most of the results between runs, so there is no saved list; the hitches
were in the first play, and the first after an update of macOS or the game. Now:

- Every translated shader, the PS4's too, is compiled in the background as the game starts
  (the PS4's used to be compiled on their first draw). `D3_SHADER_PREPARE=0` turns it off.
- The game loads every shader pass as it starts: which two shaders go together, and their
  blending and colour writes. `src/mods/shader_passes.cpp` tells the renderer, with each of the
  game's twelve vertex formats that has the inputs the vertex shader reads, and the pipelines
  for the main screen's formats (about 4,800 with PS4 data, 4,400 with Switch data) are made on
  background threads. `D3_METAL_AHEAD=0` turns it off.
- A draw that comes before its pipeline is ready, or draws to another kind of target, makes its
  own as before. The log's "metal: pipelines:" lines say how many were made ahead and used, and
  `D3_METAL_PIPELINES=1` marks each pipeline that was.

First play on our 3-minute test route, on an M4 Mac with nothing cached: 81 stutters before and
11 to 16 after with PS4 data, 40 before and 4 to 8 after with Switch data (one run before, three
after). Making them took 7 to 9 seconds in the background. The game used about 90 MB (Switch) to
340 MB (PS4) more memory in one comparison. It is off on iOS (`D3_METAL_AHEAD=1` turns it on),
where it has not been tried.

## Checking PS4 translations against the PC shaders

`tools/shader_check` compares every translated PS4 pixel program with the PC game's version
of it, taken from [Blizzard-Shaders](https://github.com/FernandoS27/Blizzard-Shaders) (a
reconstruction of every PC Diablo III shader in Slang, fetched at a pinned commit, never
copied in). Both run on a GPU over the same random inputs, textures and constants, and the
report says per program whether they agree. Read `check.py`'s header for how to run it: it
needs the setup's translated programs, slangc (Vulkan SDK) and any Vulkan 1.3 driver. The
listing, the compiled shaders and the report are game-derived and stay in the work folder.

First full run with our PS4 copy (2026-12-10, 836 pixel programs): 770 agree, 7 differ in
ways the console and PC shaders are written differently (`KNOWN_DIFFERENT` in `check.py`:
the VSM blurs, minimap, AlphaErosion, large-water reflections, two soft particles, SSAO's
noise), none points at a translation bug. 58 were not compared, mostly programs that read the
lights (34), whose block is laid out differently on the PS4. Things learned on the way: the
PS4 compiler clamps passes that write UNORM targets, reads cubes as six layers with its own
face maths, packs lightmaps as atlases (`lightMapVScale`) with the shadow term in `.y`, alpha
tests inside some pixel shaders, and its tonemap reads a 3D LUT where the PC unfolds it into
a 2D strip.

## Open questions

- The program header has not been decoded beyond the shader kind, and the control
  block beyond the literal pool's position.
- 3,946 constant reads use a computed offset (arrays such as bone matrices); they
  decode, but are not yet tied to names.
- Shaders loaded after start-up have not been looked at; an area may use
  instructions the start-up set does not.
- Only 1,010 of the 1,678 start-up shaders were captured whole (a flaw in the one-off
  capture). The instruction statistics cover all of them; the naming checks cover
  the 1,010.

## Reproducing

`D3_SHADER_DUMP=<folder> build/macos/d3` writes each program's GPU code and the
first 4 KB of its control block as the game hands them to the driver. The complete
files with the reflection section were captured once, with a temporarily modified
copy of the game's shader-loading file; that is not part of the build.
