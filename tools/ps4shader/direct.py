#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Turn a PS4 shader file (.shd) into one the 2.7.7 game loads as it is.

A .shd is the same on both machines but for its programs: each pass's vertex and pixel
stage is a record (16 bytes: zero, then the size of the rest) holding, on the Switch, a
GLSLC output, and on the PS4 a Gnm program followed by PSSL reflection. The game reads two
sections of a GLSLC output (X/Client/Gfx/NX64/NX64NVNShaders.cpp):

  GPU code    copied to GPU memory and handed to nvnProgramSetShaders. Here it holds a
              32-byte header (CODE_MAGIC, the stage, the hash of the PS4 program) and the PS4
              program, so the renderer (nvn_metal.mm) loads the program's translation,
              <hash>.metal, from D3_PS4_SHADERS.
  reflection  constant buffers, the constants in them and the vertex inputs. The game
              matches constants to its own by name (sGetConstantIndex) and writes each at
              the offset given, into the buffer whose binding is given; it binds vertex
              attributes by the input's name (in_POSITION0 ...) at its location.

The PS4's constant buffers are the game's own three (CBMain 0, CBBones 1, CBLights 2, the
sizes the game gives them), and its textures sit in the units the game binds them to, so
its reflection is used as it is. With the PS4's constant offsets the game writes the lights
in the PS4's layout (16 of each kind), so nothing has to rearrange them.

Each program is also written as <hash>.gnm with a .plan (see prepare.py for the format):
the layout the translator (ps4shader) gives its Metal version. Things the Switch build lacks
get the renderer's stand-ins: the PS4's ambient occlusion and normal-map textures (a white
or flat normal texture) and the vertex tangent frame (attributes 29 and 30, constant).
"""
import os
import struct

import reflect as R

CODE_MAGIC = b'D3PS4GNM'
CODE_HEADER = 0x20      # CODE_MAGIC, u32 stage (0 vertex, 1 pixel), u32 program size, u64 hash, 8 spare
CONTROL_SIZE = 16       # the game allocates and copies it; the renderer does not read it

CBUFFER = 0x6a0416
VARYING = 0x24
UINT4 = 15
STRUCT = 0x6a

# Textures no Switch shader reads, so the game never binds them, and the stand-in that draws
# as the Switch build does: no ambient occlusion, or the normal the vertices give.
STUB_TEXTURES = {'ssaoSamplert': 'white', 'normalMapSamplert': 'flatnormal',
                 'normalMapSampler0t': 'flatnormal', 'normalMapSampler1t': 'flatnormal',
                 'texNormal0t': 'flatnormal', 'texNormal1t': 'flatnormal', 'texNormal2t': 'flatnormal',
                 'texNormal3t': 'flatnormal', 'texNormal4t': 'flatnormal'}
# Vertex inputs the Switch meshes do not have (the models pack drops them) and the attribute
# the renderer gives a constant one at (kStubAttribFirst in nvn_metal.mm).
STUB_INPUTS = {'TANGENT0': 29, 'BINORMAL0': 30}
# The light arrays, by the name the game looks for (sGetGLSLCConstantName): the first member
# of the first light.
# Passes the game (the Switch's) draws another way than the PS4 build does; their files stay
# the Switch's. The PS4 does FXAA elsewhere (its pixel shaders here are empty stand-ins), and
# its gamma correction reads a ramp texture (texSampler1) the Switch game does not make.
OTHER_WAY = {'postfx fsaa fxaa.shd': 'the PS4 does FXAA another way',
             'postfx fsaa amd fxaa.shd': 'the PS4 does FXAA another way',
             'gamma_correction.shd': 'the PS4 corrects gamma with a ramp texture the game does not make'}


# For a game folder with no Switch shader files (the PS4's alone, tools/ps4/ps4game.py), the
# pixel shaders of OTHER_WAY written by hand (tools/ps4shader/authored), as the Switch's draw:
# {file: (Metal source, CBMain constants it reads [(name, offset)])}. Their vertex shaders are
# the PS4's.
AUTHORED = {'postfx fsaa fxaa.shd': ('fxaa_ps.metal', []),
            'postfx fsaa amd fxaa.shd': ('fxaa_ps.metal', []),
            'gamma_correction.shd': ('gamma_ps.metal', [('Constant0', 0)])}
AUTHORED_DIR = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'authored')
# The same shaders for the Vulkan renderer: {Metal source: (GLSL source, its .vk line)} (the
# .vk format is in tools/ps4shader/main.cpp; linear=U: the renderer gives unit U a linear,
# clamped sampler, as the Metal FXAA has its own).
AUTHORED_VULKAN = {
    'fxaa_ps.metal': ('fxaa_ps.frag', '// d3: stage=f inputs= cbufs= ubufs= textures=0:2d samplers=0 push=0 linear=0'),
    'gamma_ps.metal': ('gamma_ps.frag', '// d3: stage=f inputs= cbufs=3 ubufs= textures=0:2d samplers=0 push=0'),
}


def authored_vulkan(metal):
    """The GLSL source and .vk line of the hand-written shader whose Metal source is `metal`."""
    for source, (frag, line) in AUTHORED_VULKAN.items():
        with open(os.path.join(AUTHORED_DIR, source), 'rb') as f:
            if f.read() == metal:
                with open(os.path.join(AUTHORED_DIR, frag), 'rb') as g:
                    return g.read(), line
    raise ValueError('no Vulkan version of a hand-written shader')
CBMAIN_SIZE = 0x950


class Elsewhere(ValueError):
    """A file of OTHER_WAY. The game draws FXAA with PostFX FSAA RGBL's vertex shader, so a
    file sharing a program with one of these has to stay the Switch's too: a PS4 program
    cannot run with a Switch one (see program_hashes)."""


LIGHTS = {'lightDirectionals': 'lightDirectionals.wv', 'lightPoints': 'lightPoints.wp',
          'lightSpots': 'lightSpots[0].wp', 'lightCylindricals': 'lightCylindricals.wp',
          'lightPointLinears': 'lightPointLinears[0].wp'}

# GLSLC layout (nvnTool_GlslcInterface.h).
GLSLC_MAGIC = 0x19866891
OUTPUT_HEADER = 0x90
SECTION_HEADER = 0x90
SECTION_GPU_CODE, SECTION_REFLECTION = 0, 3
BLOCK_SIZE, UNIFORM_SIZE, INPUT_SIZE = 0x6c, 0xa4, 0x5c
TYPE_VEC4 = 39          # GLSLC_PIQ_TYPE_FLOAT_VEC4; the game does not read the type
TYPE_UVEC4 = 23


def constants(q):
    """The PS4 program's constants, by buffer: {slot: [(name the game knows it by, offset, is array)]}."""
    out = {}
    elements = q['elements']
    members = set()
    for e in elements:
        if e['type'] & 0xff == STRUCT:
            members.update(range(e['first_member'], e['first_member'] + e['members']))
    for slot, size, kind, count, first, name in q['buffers']:
        names = []
        i = first
        while len(names) < count and i < len(elements):
            if i in members:
                i += 1
                continue
            e = elements[i]
            if e['type'] & 0xff == STRUCT:
                n, array = LIGHTS.get(e['name']), False
                if n is None:
                    m = elements[e['first_member']]['name'] if e['members'] else ''
                    n = '%s%s.%s' % (e['name'], '[0]' if e['count'] else '', m)
            elif e['count']:
                n, array = e['name'] + '[0]', True
            else:
                n, array = e['name'], False
            names.append((n, e['offset'], array))
            i += 1
        out[slot] = names
    return out


def pssl(rec):
    """reflect.ps4 plus what the GLSLC reflection needs: the buffers' element ranges and the
    elements in order."""
    q = R.ps4(rec)
    at = q['reflection_at']
    rest = rec[at:]
    nres = struct.unpack_from('<I', rec, at - 4)[0]
    nel = struct.unpack_from('<H', rest, 4)[0]
    o = 0x18
    q['buffers'] = []
    for i in range(nres):
        slot, size, kind, count, first, name = struct.unpack_from('<6I', rest, o)
        if kind == CBUFFER:
            q['buffers'].append((slot, size, kind, count, first, R._cstr(rest, o + 0x14 + name)))
        o += 0x18
    o = q['elements_at']
    q['elements'] = []
    for i in range(nel):
        t, off, size, count, _, members, first_member, n1, _ = struct.unpack_from('<9I', rest, o)
        q['elements'].append({'type': t, 'offset': off, 'size': size, 'count': count, 'members': members,
                              'first_member': first_member, 'name': R._cstr(rest, o + 0x1c + n1)})
        o += 0x24
    return q


def plan(stage, q):
    """The translator's plan for a PS4 program in the game's layout; raises ValueError if the
    program cannot be given one. An empty program (no inputs or resources) is right: the PS4's
    passes that only write depth have them."""
    lines = ['stage ' + stage]
    used = {slot for slot, size, kind, name in q['resources'] if kind >> 8 == 0x305 and name not in STUB_TEXTURES}
    units = {}                  # texture name -> unit
    stand_ins = {}              # stand-in's kind -> the first unit holding one
    for slot, size, kind, name in q['resources']:
        if kind == CBUFFER:
            lines.append('cb %d %d' % (slot, slot + 3))
        elif kind >> 8 == 0x305:
            if name in STUB_TEXTURES:
                if kind & 0xff != 2:
                    raise ValueError('stand-in for %s, which is not 2D' % name)
                stand_in = STUB_TEXTURES[name]
                free = [u for u in range(15, -1, -1) if u not in used]
                if free:
                    units[name] = free[0]
                    used.add(free[0])
                    stand_ins.setdefault(stand_in, free[0])
                    lines.append('stub %d %s' % (free[0], stand_in))
                elif stand_in in stand_ins:
                    # All 16 units are taken (the five-layer floors of Leoric's Manor Courtyard
                    # and the Northern Highlands read 17 textures): stand-ins of a kind are one
                    # picture, so this one shares a unit. The translator makes them one texture.
                    units[name] = stand_ins[stand_in]
                else:
                    raise ValueError('no free unit for a stand-in %s' % name)
            else:
                if slot > 15:
                    raise ValueError('texture %s in unit %d' % (name, slot))
                units[name] = slot
            lines.append('tex %d %d %d' % (slot, units[name], kind & 0xff))
        else:
            raise ValueError('resource %s has kind %#x' % (name, kind))
    for slot, name in q['samplers']:
        base = name[:-1] if name.endswith('s') else name
        unit = units.get(base + 't')
        if unit is None:
            raise ValueError('sampler %s has no texture' % name)
        lines.append('samp %d %d' % (slot, unit))
    if q.get('after'):
        # The table after the program (the noisy-deform foliage's noise), which the program
        # reads from its own address; the translator gives it to the Metal version.
        lines.append('data ' + q['after'].hex())
    inputs = []                 # (name the game knows, location, type) of the inputs it binds
    if stage == 'vs':
        for i, (t, sem, idx, res, name) in enumerate(q['inputs']):
            full = '%s%d' % (name, idx)
            if full in STUB_INPUTS:
                if t != UINT4:
                    raise ValueError('vertex input %s is not packed' % full)
                loc = STUB_INPUTS[full]
            else:
                loc = len(inputs)
                inputs.append(('in_' + full, loc, t))
            lines.append('in %d %d %s' % (i, loc, 'uint' if t == UINT4 else 'float'))
        if len(inputs) > 15:
            raise ValueError('%d vertex inputs' % len(inputs))
    else:
        varyings = [x for x in q['inputs'] if x[1] == VARYING]
        for i, (t, sem, idx, res, name) in enumerate(varyings):
            lines.append('param %d %d' % (i, res))
    return lines, inputs


def glslc(stage, gnm, q, inputs):
    """A GLSLC output with the GPU code and reflection sections the game reads."""
    h = R.fnv1a(gnm)
    code = CODE_MAGIC + struct.pack('<IIQ', 1 if stage == 'ps' else 0, len(gnm), h) + bytes(8) + gnm
    code += bytes(-len(code) % 16)
    bit = 2 if stage == 'ps' else 1          # NVN_SHADER_STAGE_*_BIT
    stage_index = 1 if stage == 'ps' else 0  # NVN_SHADER_STAGE_*

    pool = bytearray()
    names = {}

    def name(s):
        if s not in names:
            names[s] = len(pool)
            pool.extend(s.encode() + b'\0')
        return struct.pack('<II', names[s], len(s)) + bytes(32)

    cbs = constants(q)
    blocks = bytearray()
    uniforms = bytearray()
    block_index = {}
    for slot, size, kind, count, first, bname in q['buffers']:
        block_index[slot] = len(block_index)
        bindings = [-1] * 6
        bindings[stage_index] = slot
        blocks += name(bname) + struct.pack('<III6i', size, len(cbs[slot]), bit, *bindings) + bytes(32)
    for slot, members in cbs.items():
        for n, offset, array in members:
            uniforms += name(n) + struct.pack('<Iiiiiii I6i I BB', TYPE_VEC4, block_index[slot], offset,
                                              1, 0, -1, 0, bit, *([-1] * 6), 0, 1, 1 if array else 0) + bytes(62)
    ins = bytearray()
    for n, loc, t in inputs:
        ins += name(n) + struct.pack('<IIiIBB', TYPE_UVEC4 if t == UINT4 else TYPE_VEC4, 1, loc, bit, 0, 0) + bytes(34)
    assert len(blocks) == BLOCK_SIZE * len(q['buffers']) and len(uniforms) % UNIFORM_SIZE == 0
    assert len(ins) == INPUT_SIZE * len(inputs)

    refl = bytearray()
    offsets = []
    for part in (blocks, uniforms, ins, pool):
        refl += bytes(-len(refl) % 8)
        offsets.append(len(refl))
        refl += part
    refl += bytes(-len(refl) % 8)

    data = OUTPUT_HEADER + 2 * SECTION_HEADER
    code_at = data
    control_at = code_at + len(code)
    refl_at = control_at + CONTROL_SIZE
    total = refl_at + len(refl)

    out = bytearray(total)
    struct.pack_into('<II', out, 0, GLSLC_MAGIC, 0)
    struct.pack_into('<III', out, 0x44, total, data, 2)
    s = OUTPUT_HEADER
    struct.pack_into('<III', out, s, len(code) + CONTROL_SIZE, code_at, SECTION_GPU_CODE)
    # controlOffset, dataOffset, dataSize, controlSize: from the section's data.
    struct.pack_into('<IIIII', out, s + 0x2c, stage_index, len(code), 0, len(code), CONTROL_SIZE)
    s += SECTION_HEADER
    struct.pack_into('<III', out, s, len(refl), refl_at, SECTION_REFLECTION)
    struct.pack_into('<6I', out, s + 0x2c, len(q['buffers']), offsets[0], len(uniforms) // UNIFORM_SIZE, offsets[1],
                     len(inputs), offsets[2])
    struct.pack_into('<II', out, s + 0x64, len(pool), offsets[3])
    out[code_at:code_at + len(code)] = code
    out[refl_at:] = refl
    return bytes(out), h


def authored(file):
    """The GLSLC output of a hand-written pixel shader of AUTHORED, and its Metal source and hash
    (which the renderer loads it by, as <hash>.metal)."""
    source, used = AUTHORED[file]
    with open(os.path.join(AUTHORED_DIR, source), 'rb') as f:
        metal = f.read()
    q = {'buffers': [(0, CBMAIN_SIZE, CBUFFER, len(used), 0, 'CBMain')] if used else [],
         'elements': [{'type': 0, 'offset': offset, 'size': 16, 'count': 0, 'members': 0, 'first_member': 0,
                       'name': n} for n, offset in used]}
    g, h = glslc('ps', metal, q, [])
    return g, metal, h


def convert(data, header, name='', own=False, skipped=None):
    """The PS4 .shd `data` as the game loads it, with the Switch header `header`, and its
    programs [(hash, Gnm program, plan lines, name)]. Raises ValueError if a stage cannot be
    converted (the file then stays the Switch's). `name` is the file's name in the archives.
    With `own`, a file of OTHER_WAY gets its pixel shaders from AUTHORED (their programs are
    Metal source, with no plan) rather than raising Elsewhere, and a stage that cannot be
    converted gets an empty program, which the renderer has no translation for and so does
    not draw (its reason goes to the list `skipped`), as there is no Switch file to keep."""
    file = name.replace('\\', '/').rsplit('/', 1)[-1].lower()
    other = OTHER_WAY.get(file)
    if other and not own:
        raise Elsewhere(other)
    body = data[16:]
    co, cs = struct.unpack_from('<2I', body, 0x28)
    n = struct.unpack_from('<i', body, 0x14)[0]
    blob = body[co:co + cs]
    if cs < 16 or co + cs != len(body):
        raise ValueError('no programs at the end of the file')
    table = bytearray(n * 16)
    records = bytearray()
    programs = []
    for p in range(n):
        for i, stage in ((0, 'vs'), (8, 'ps')):
            so, ss = struct.unpack_from('<2I', blob, p * 16 + i)
            if not ss:
                continue
            rec = blob[n * 16 + so:n * 16 + so + ss]
            if other and stage == 'ps':
                g, metal, h = authored(file)
                records += bytes(-len(records) % 16)
                struct.pack_into('<2I', table, p * 16 + i, len(records), 16 + len(g))
                records += struct.pack('<QQ', 0, len(g)) + g
                programs.append((h, metal, None, '%d.%s' % (p, stage)))
                continue
            try:
                try:
                    q = pssl(rec)
                except Exception as e:
                    raise ValueError('pass %d %s: unreadable PSSL reflection (%s)' % (p, stage, e))
                try:
                    lines, inputs = plan(stage, q)
                except ValueError as e:
                    raise type(e)('pass %d %s: %s' % (p, stage, e))
            except ValueError as e:
                if not own:
                    raise
                if skipped is not None:
                    skipped.append(str(e))
                g, h = glslc(stage, b'', {'buffers': [], 'elements': []}, [])
                records += bytes(-len(records) % 16)
                struct.pack_into('<2I', table, p * 16 + i, len(records), 16 + len(g))
                records += struct.pack('<QQ', 0, len(g)) + g
                continue
            g, h = glslc(stage, q['gnm'], q, inputs)
            records += bytes(-len(records) % 16)
            struct.pack_into('<2I', table, p * 16 + i, len(records), 16 + len(g))
            records += struct.pack('<QQ', 0, len(g)) + g
            programs.append((h, q['gnm'], lines, '%d.%s' % (p, stage)))
    blob = bytes(table) + bytes(records)
    out = bytearray(header) + body[:co] + blob
    struct.pack_into('<2I', out, 16 + 0x28, co, len(blob))
    return bytes(out), programs


def program_hashes(data):
    """The hashes of the PS4 programs in a .shd that can be read and are not empty (the empty
    pixel shader is the same in every file that has one)."""
    out = set()
    for p, stage, rec in R.stages(data[16:]):
        try:
            q = R.ps4(rec)
        except Exception:
            continue
        if q['resources'] or q['inputs']:
            out.add(R.fnv1a(q['gnm']))
    return out
