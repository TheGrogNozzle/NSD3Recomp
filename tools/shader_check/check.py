#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Wrong-draw checker: does each PS4 pixel shader, as our setup translated it, compute what
the PC game's version of it does?

The reference is Blizzard-Shaders (https://github.com/FernandoS27/Blizzard-Shaders, BSD
3-Clause), a reconstruction of every PC Diablo III shader in Slang that matches the PC
game's compiled shaders. The PS4 and PC shaders come from the same source and name their
textures, constants and inputs the same way, so for each PS4 pixel program this:

  1. finds the PC programs of the same shader file (the slots whose retail rows list it)
     whose textures and inputs agree with the PS4 one's;
  2. compiles each with slangc to SPIR-V, its textures, samplers and constant buffers put
     where our translation of the PS4 program has them;
  3. has harness.cpp run both on the same random inputs, textures and constants (one point
     per pixel of a small target) and compare the results;
  4. writes a report: per program ok, differs (with how many pixels and by how much),
     discard (one side drops pixels the other draws), known (differs, but the console pass
     is written differently from the PC one: KNOWN_DIFFERENT), untested (both sides discard
     every pixel, even run again with an alpha test reference that passes), failed, or why it
     was not compared.

A PC program is not compared when it reads a texture the PS4 one does not (it is another
pass of the shader file) or reads a texture as another kind (the PC tonemap's 2D LUT strip
against the PS4's 3D LUT).

A difference is a lead, not a verdict: the PC program may not be the one the PS4 pass was
built from, and constants the game never sets to random values can send both down paths
it never takes. Programs that read the lights (CBLights, laid out differently on the PS4)
or shadow-map comparisons are not compared yet.

Nothing it reads or writes goes into the repository: the PS4 programs and the listing are
game data, and Blizzard-Shaders is fetched into --work (pinned to the commit below).

    python tools/shader_check/ps4_programs.py --ps4 PS4 --out work/ps4_programs.json
    c++ -std=c++17 -O2 -I<Vulkan SDK include> tools/shader_check/harness.cpp -o work/harness
        (-static with llvm-mingw on Windows, -ldl on Linux)
    python tools/shader_check/check.py --programs PROGRAMS --listing work/ps4_programs.json \\
        --harness work/harness --work work [--only NAME] [--limit N]

PROGRAMS is the setup's translated PS4 programs (D3_PS4_SHADERS: <hash>.spv and .vk).
slangc comes from --slangc, $SLANGC, PATH or the Vulkan SDK; git fetches Blizzard-Shaders.
"""
import argparse
import collections
import json
import os
import pathlib
import random
import re
import shutil
import struct
import subprocess
import sys

BLIZZARD_SHADERS = 'https://github.com/FernandoS27/Blizzard-Shaders'
BLIZZARD_COMMIT = 'a293a79d583b9f7e3a2ed09e816c56150bb227d7'

VARYING = 36            # a PSSL input's semantic kind: an interpolated value
POSITION = 46           # ... the pixel's position (gl_FragCoord on our side)
CBMAIN_SIZE = 0x950
# Our translations' bindings (tools/ps4shader/main.cpp): constant block N at 24 + N, texture
# unit U at 64 + U, its sampler at 96 + U, all in set 0.
CB_BINDING, TEX_BINDING, SAMP_BINDING = 24, 64, 96
# The PS4 shader's CBMain is constant block 3 (slot 0 + 3), the lights block 5.
CBMAIN_BLOCK, LIGHTS_BLOCK = 3, 5
# PS4 textures the game's Switch build never binds: the renderer gives a stand-in (direct.py).
# Passes whose console and PC versions are known to be written differently, so a difference is
# expected: shader file (lower case, no .shd) -> what differs.
# Matched as part of the file's name, lower case.
KNOWN_DIFFERENT = {
    'vsm filter': 'the console blurs with 5 taps, the PC with 7',
    'minimap': 'the console averages 9 taps of the explored mask (.x), the PC takes one (.xyz)',
    'largewater_ssreflect': 'the console reflects in screen space; the PC program is plain water',
    'alphaerosion': 'another erosion curve: clamp(4a - COLOR1.w) on the console, pow(a, 10 COLOR1.w) on the PC',
    'softparticle_transparent_am4x_cm4x': 'the console clamps colour x4 before the fog mix',
    'softparticle_transparent_cm2x_am4x': 'the console clamps colour x4 before the fog mix',
    'postfx ssao': "each pixel's random rotation comes from fract(cos(big number)), which rounds differently",
}
# CBMain constants given set values rather than random ones, (constant, component) -> value:
# dbgReg0 is (1, 0, 0) in the game (other values blow up a mix the PS4 clamps first); the PS4's
# lightmaps are atlases (lightMapVScale), which 1 makes the PC's plain lightmap; and an
# alphaTestRef.w of -1 keeps the PS4's in-shader alpha test from dropping pixels the PC tests
# with render state.
SET_CONSTANTS = {('dbgReg0', 0): 1.0, ('dbgReg0', 1): 0.0, ('dbgReg0', 2): 0.0, ('dbgReg0', 3): 0.0,
                 ('lightMapVScale', 0): 1.0, ('lightMapVScale', 1): 1.0, ('lightMapVScale', 2): 1.0,
                 ('lightMapVScale', 3): 1.0, ('alphaTestRef', 3): -1.0}
# The PS4's lightmaps hold their shadow term in .y where the PC's hold it in .w: the PS4 side's
# lightmap gets the PC one's .w copied into .y.
LIGHTMAPS = {'lightMapSampler', 'texLightmap'}
# Depth textures get one depth everywhere: the PS4's soft particles take the farthest of four
# texels (a gather) where the PC reads one, so random depths would make them disagree.
# Irradiance cubes and shadow maps too: the PS4 reads a cube as six layers and works out the face
# itself, so its filtering stops at face edges where a real cube lookup blends across; and the
# PC filters shadow maps by hand at 1/ShadowColor.y, the PS4 with one filtered sample.
DEPTH_TEXTURES = {'texDepth', 'irradianceMap', 'shadowMapSampler'}
# A pass that keeps only pixels at or below alphaTestRef.w draws nothing at -1: programs with
# nothing drawn are run again with this value.
ALPHA_REF_KEEP = 2.0
# Texture kinds that hold the same data: a cube the PS4 reads as six layers is still a cube.
VIEW_GROUP = {'2d': '2d', '3d': '3d', 'cube': 'cube', 'cubearray': 'cube', '2darray': 'cube'}
STUB_TEXTURES = {'ssaoSampler', 'normalMapSampler', 'normalMapSampler0', 'normalMapSampler1', 'texNormal0',
                 'texNormal1', 'texNormal2', 'texNormal3', 'texNormal4'}


def role(name):
    """A resource's role: Effects names a sampler's texture <role>t and its state <role>s."""
    return name[:-1] if name[-1:] in ('t', 's') else name


def fetch_blizzard_shaders(work):
    repo = os.path.join(work, 'Blizzard-Shaders')
    if not os.path.isdir(os.path.join(repo, '.git')):
        subprocess.run(['git', 'clone', '--quiet', BLIZZARD_SHADERS, repo], check=True)
    head = subprocess.run(['git', '-C', repo, 'rev-parse', 'HEAD'], capture_output=True, text=True).stdout.strip()
    if head != BLIZZARD_COMMIT:
        subprocess.run(['git', '-C', repo, 'fetch', '--quiet', 'origin'], check=True)
        subprocess.run(['git', '-C', repo, 'checkout', '--quiet', BLIZZARD_COMMIT], check=True)
    return repo


def find_slangc(given):
    for cand in (given, os.environ.get('SLANGC'), shutil.which('slangc')):
        if cand and os.path.isfile(cand):
            return cand
    sdk = os.environ.get('VULKAN_SDK')
    if sdk:
        for sub in ('Bin', 'bin'):
            for exe in ('slangc.exe', 'slangc'):
                p = os.path.join(sdk, sub, exe)
                if os.path.isfile(p):
                    return p
    sys.exit('no slangc: pass --slangc, set SLANGC, or install the Vulkan SDK')


def read_vk(path):
    """Our translation's interface (.vk): {'cbufs': [N], 'ubufs': {N}, 'textures': {U: kind},
    'samplers': [U], 'push': bytes, 'stubs': {U: kind}, 'data': {N: hex}, 'lights': {N}}."""
    out = {'cbufs': [], 'ubufs': set(), 'textures': {}, 'samplers': [], 'push': 0, 'stubs': {}, 'data': {},
           'lights': set()}
    with open(path) as f:
        for line in f:
            w = line.split()
            if line.startswith('// d3:'):
                for item in w[2:]:
                    k, _, v = item.partition('=')
                    vals = [x for x in v.split(',') if x]
                    if k == 'cbufs':
                        out['cbufs'] = [int(x) for x in vals]
                    elif k == 'ubufs':
                        out['ubufs'] = {int(x) for x in vals}
                    elif k == 'textures':
                        out['textures'] = {int(x.split(':')[0]): x.split(':')[1] for x in vals}
                    elif k == 'samplers':
                        out['samplers'] = [int(x) for x in vals]
                    elif k == 'push':
                        out['push'] = int(v or 0)
            elif line.startswith('// d3-ps4 stub') and len(w) >= 5:
                out['stubs'][int(w[3])] = w[4]
            elif line.startswith('// d3-ps4 data') and len(w) >= 5:
                out['data'][int(w[3])] = w[4]
            elif line.startswith('// d3-ps4 lights') and len(w) >= 4:
                out['lights'].add(int(w[3]))
    return out


def ps4_textures(rec):
    """{role: unit} of a PS4 program's textures, from its plan ('tex SLOT UNIT DIM' lines in the
    order of the reflection's texture resources), and the roles given stand-ins."""
    slots = {}
    for slot, _size, kind, name in rec['resources']:
        if kind >> 8 == 0x305:
            slots[slot] = role(name)
    units, stubs = {}, set()
    for line in rec.get('plan', []):
        w = line.split()
        if w[0] == 'tex' and int(w[1]) in slots:
            units[slots[int(w[1])]] = int(w[2])
    for r in units:
        if r in STUB_TEXTURES:
            stubs.add(r)
    return units, stubs


def ps4_inputs(rec):
    """[(key, location)] of a PS4 pixel program's interpolated inputs (its position: @fragcoord)."""
    return [('%s%d' % (name, idx) if sem == VARYING else '@fragcoord', res) for t, sem, idx, res, name in rec['inputs']
            if sem in (VARYING, POSITION)]


def cbmain_layout(repo):
    """{constant: (offset, size)} of the PC's CBMain, from Blizzard-Shaders' transcription."""
    text = open(os.path.join(repo, 'd3_shaders', 'types', 'cbuffers.slang')).read()
    body = text[text.index('cbuffer CBMain'):]
    body = body[body.index('{') + 1:body.index('};')]
    out, at = {}, 0
    for m in re.finditer(r'(float4x4|float4)\s+(\w+)(?:\[(\d+)\])?\s*;', body):
        size = (64 if m.group(1) == 'float4x4' else 16) * int(m.group(3) or 1)
        out[m.group(2)] = (at, size)
        at += size
    if at != CBMAIN_SIZE:
        sys.exit('CBMain in Blizzard-Shaders is %d bytes, not %d: the layout reader needs a look' % (at, CBMAIN_SIZE))
    return out


def ps4_cbmain(rec, pc_bytes, layout):
    """The PC's CBMain bytes moved to where the PS4 program reads each constant, and how many
    constants sit at another offset than on the PC."""
    out = bytearray(len(pc_bytes))
    moved = 0
    for name, (off, size, _t) in rec.get('constants', {}).items():
        base = name.split('[')[0]
        if base not in layout:
            continue
        pc_off = layout[base][0]     # the PS4 lists a matrix or a whole array by its name
        if name != base and '[' in name:
            pc_off = layout[base][0] + 16 * int(name.split('[')[1].split(']')[0])
        moved += pc_off != off
        n = min(size, len(out) - off, len(pc_bytes) - pc_off)
        out[off:off + n] = pc_bytes[pc_off:pc_off + n]
    return bytes(out), moved


class Reference:
    """Blizzard-Shaders' pixel programs, by the shader file their retail rows name."""

    def __init__(self, repo):
        sys.path.insert(0, repo)
        sys.path.insert(0, os.path.join(repo, 'tools'))
        import compile_all_slang as cas  # noqa: E402
        import d3_shaders_cfg as C  # noqa: E402
        self.cas, self.C = cas, C
        self.by_name = collections.defaultdict(list)
        for f in sorted(os.listdir(os.path.join(repo, 'd3_perms'))):
            if not (f.startswith('ps_') and f.endswith('.json')):
                continue
            with open(os.path.join(repo, 'd3_perms', f)) as fh:
                for slot in json.load(fh):
                    seen = set()
                    for r in slot['retail']:
                        for n in r.get('shaders', []):
                            k = (n.lower(), slot['slot'])
                            if k not in seen:
                                seen.add(k)
                                self.by_name[n.lower()].append((f[:-5], slot, r))

    def candidates(self, rec, units, limit=4):
        """The PC slots of the PS4 program's shader file, best agreeing first."""
        name = rec['file'].lower()
        if name.endswith('.shd'):
            name = name[:-4]
        want_tex = set(units) - STUB_TEXTURES
        want_in = {k for k, _ in ps4_inputs(rec)}
        scored = []
        for bundle, slot, r in self.by_name.get(name, []):
            m = slot['measured']
            tex = {role(n) for _reg, kind, _d, _c, n in m['resources'] if kind == 'texture'}
            ins = {'%s%d' % (n, i) for n, i, *_ in m['transport'] if n not in ('SV_POSITION', 'SV_CLIPDISTANCE')}
            score = (tex == want_tex) * 2 + (ins == want_in) + len(tex & want_tex) / (1 + len(tex | want_tex))
            scored.append((score, bundle, slot, r))
        scored.sort(key=lambda s: -s[0])
        return scored[:limit]

    def compile(self, slot, r, units, vk, out, cbmain_hex):
        """The PC slot as SPIR-V for the harness, its textures at our translation's units.
        Returns (side lines, why not) for the job file."""
        m = slot['measured']
        if m.get('lights'):
            return None, 'reads the lights (laid out differently on the PS4)'
        spec = self.C.row_spec(r, m, slot['program'])
        if spec is None:
            return None, 'no Slang translation for %s' % r['subfamily']
        d = [x for x in spec.defines if not x.startswith(('D3_IN_', 'D3_IO_'))]
        side = []
        n = 0
        at_reg = {}             # register -> its D3_IO position
        for name, idx, reg, mask, _sv, comp in m['transport']:
            if name == 'SV_CLIPDISTANCE':
                continue
            if name == 'SV_POSITION':
                d += ['D3_IO_%d=1' % n, 'D3_IO_%d_TYPE=float4' % n, 'D3_IO_%d_SEM=SV_Position%d' % (n, idx),
                      'D3_IO_AT_SV_POSITION%d=io%d' % (idx, n)]
                n += 1
                continue
            if comp != 'float':
                return None, 'an integer input (%s%d)' % (name, idx)
            if reg not in at_reg:
                at_reg[reg] = n
                d += ['D3_IO_%d=1' % n, 'D3_IO_%d_TYPE=float4' % n, 'D3_IO_%d_SEM=D3REG%d' % (n, reg),
                      'D3_IO_%d_LOC=%d' % (n, reg)]
                n += 1
            d.append('D3_IO_AT_%s%d=io%d.%s' % (name, idx, at_reg[reg], mask))
            side.append('in %d %s %s%d' % (reg, mask, name, idx))
        d += ['D3_TARGET_FLAKES=1', 'D3_VK_CB_BASE=%d' % (CB_BINDING + CBMAIN_BLOCK), 'D3_VK_T_BASE=%d' % TEX_BINDING,
              'D3_VK_S_BASE=%d' % SAMP_BINDING]
        free = [u for u in range(15, -1, -1) if u not in units.values()]
        extra = {}
        pc_tex = sorted(role(n) for _r, k, _d, _c, n in m['resources'] if k == 'texture' and role(n) not in units)
        if pc_tex:
            return None, 'reads %s, which the PS4 program does not (another pass?)' % ', '.join(pc_tex)
        if set(units) - STUB_TEXTURES and not any(k == 'texture' for _r, k, _d, _c, _n in m['resources']):
            return None, 'reads no textures (a depth-only or other pass)'
        for reg, kind, dim, cmp, name in m['resources']:
            r_ = role(name)
            if r_ not in units and r_ not in extra:
                if not free:
                    return None, 'no unit left for %s' % r_
                extra[r_] = free.pop(0)
            unit = units.get(r_, extra.get(r_))
            if kind == 'texture':
                d.append('D3_VK_T_%s=%d' % (r_, TEX_BINDING + unit))
                view = {'texture2d': '2d', 'texturecube': 'cubearray', 'texture3d': '3d'}.get(dim)
                if not view:
                    return None, '%s is a %s' % (r_, dim)
                ps4_view = vk['textures'].get(unit)
                if ps4_view and VIEW_GROUP.get(ps4_view) != VIEW_GROUP[view]:
                    return None, 'the PS4 reads %s as %s, the PC as %s' % (r_, ps4_view, dim[7:].upper())
                side.append('tex 1 %d %s %s' % (TEX_BINDING + unit, view, content(r_, unit, vk)))
            else:
                if cmp:
                    return None, 'a shadow-map comparison (%s)' % r_
                d.append('D3_VK_S_%s=%d' % (r_, SAMP_BINDING + unit))
                # A PS4 program that reads the texture with no sampler fetches texels.
                side.append('samp 2 %d %s' % (SAMP_BINDING + unit, 'plain' if unit in vk['samplers'] else 'nearest'))
        if extra:
            side.append('# the PC program reads %s, which the PS4 one does not' % ', '.join(sorted(extra)))
        if any(b == '0' for b in m.get('banks', {})):
            side.append('cb 0 %d ubo %d hex:%s' % (CB_BINDING + CBMAIN_BLOCK, CBMAIN_SIZE, cbmain_hex))
        out_spv = out + '.spv'
        ok = self.cas.invoke_slangc(spec.entry, 'spirv', 'glsl_450', list(spec.specialize), pathlib.Path(out_spv),
                                    self.C.MODULE, extra=['-fvk-use-dx-layout'], include_dirs=[self.C.INCLUDE],
                                    defines=d)
        if not ok:
            err = out_spv + '.err'
            why = open(err).read().strip().splitlines()[-1] if os.path.exists(err) else 'slangc failed'
            return None, 'slangc: ' + why[:160]
        return ['frag ' + os.path.abspath(out_spv)] + side, None


def content(name, unit, vk, ps4=False):
    """A texture's content in the job file: the PS4 side's stand-in where it has one, on both
    sides, so they read the same."""
    if unit in vk['stubs']:
        return vk['stubs'][unit]
    if name in DEPTH_TEXTURES:
        return 'white'
    return 'rand:%s%s' % (name, '@w2y' if ps4 and name in LIGHTMAPS else '')


def ps4_side(rec, vk, units, stubs, spv, cbmain_hex):
    """The job file's lines for our translation of the PS4 program, or (None, why)."""
    if vk['lights']:
        return None, 'reads the lights (laid out differently on the PS4)'
    side = ['frag ' + os.path.abspath(spv), 'push %d' % vk['push']]
    for n in vk['cbufs']:
        kind = 'ubo' if n in vk['ubufs'] else 'ssbo'
        if n in vk['data']:
            side.append('cb 0 %d %s %d hex:%s' % (CB_BINDING + n, kind, len(vk['data'][n]) // 2, vk['data'][n]))
        elif n == CBMAIN_BLOCK:
            side.append('cb 0 %d %s %d hex:%s' % (CB_BINDING + n, kind, CBMAIN_SIZE, cbmain_hex))
        elif n == LIGHTS_BLOCK:
            return None, 'reads the lights (laid out differently on the PS4)'
        else:
            side.append('cb 0 %d %s 16384 zero' % (CB_BINDING + n, kind))
    by_unit = {u: r for r, u in units.items()}
    for u, kind in sorted(vk['textures'].items()):
        side.append('tex 0 %d %s %s' % (TEX_BINDING + u, kind, content(by_unit.get(u, 'unit%d' % u), u, vk, True)))
    for u in vk['samplers']:
        side.append('samp 0 %d plain' % (SAMP_BINDING + u))
    for key, loc in ps4_inputs(rec):
        side.append('in %d xyzw %s' % (loc, key))
    return side, None


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n\n')[0])
    ap.add_argument('--programs', required=True, help="the setup's translated PS4 programs (D3_PS4_SHADERS)")
    ap.add_argument('--listing', required=True, help='tools/shader_check/ps4_programs.py\'s JSON')
    ap.add_argument('--harness', required=True, help='the built harness.cpp')
    ap.add_argument('--work', required=True, help='a folder for Blizzard-Shaders, compiled shaders and the report')
    ap.add_argument('--slangc')
    ap.add_argument('--blizzard-shaders', help='an existing Blizzard-Shaders checkout (else fetched into --work)')
    ap.add_argument('--only', help='only shader files whose name contains this')
    ap.add_argument('--limit', type=int, default=0, help='at most this many PS4 programs')
    ap.add_argument('--size', type=int, default=64, help='points per side of the target (default 64: 4096 trials)')
    a = ap.parse_args()
    os.makedirs(a.work, exist_ok=True)
    os.environ['SLANGC'] = find_slangc(a.slangc)
    repo = a.blizzard_shaders or fetch_blizzard_shaders(a.work)
    ref = Reference(repo)
    with open(a.listing) as f:
        listing = json.load(f)

    layout = cbmain_layout(repo)
    rng = random.Random(1)
    pc_cbmain = bytearray(b''.join(struct.pack('<f', rng.random()) for _ in range(CBMAIN_SIZE // 4)))
    for (name, comp), v in SET_CONSTANTS.items():
        struct.pack_into('<f', pc_cbmain, layout[name][0] + 4 * comp, v)
    pc_alt = bytearray(pc_cbmain)
    struct.pack_into('<f', pc_alt, layout['alphaTestRef'][0] + 12, ALPHA_REF_KEEP)
    pc_cbmain, pc_alt = bytes(pc_cbmain), bytes(pc_alt)
    moved_total = collections.Counter()
    spv_dir = os.path.join(a.work, 'pc_spirv')
    os.makedirs(spv_dir, exist_ok=True)
    results = {}                # hash -> (record, verdict, detail, candidate)
    tests = []                  # (test name, hash, candidate label, side a, side b, PS4 CBMain bytes)
    seen = set()
    rec_of = {}
    for rec in listing:
        if rec.get('stage') != 'ps' or 'hash' not in rec or rec['hash'] in seen:
            continue
        if a.only and a.only.lower() not in rec['file'].lower():
            continue
        seen.add(rec['hash'])
        if a.limit and len(seen) > a.limit:
            break
        h = rec['hash']
        spv, vk_path = os.path.join(a.programs, h + '.spv'), os.path.join(a.programs, h + '.vk')
        if not (os.path.exists(spv) and os.path.exists(vk_path)):
            results[h] = (rec, 'skipped', 'no translation in the programs folder (a hand-written one replaces it?)', '')
            continue
        units, stubs = ps4_textures(rec)
        ps4_bytes, moved = ps4_cbmain(rec, pc_cbmain, layout)
        moved_total[moved > 0] += 1
        vk = read_vk(vk_path)
        side_a, why = ps4_side(rec, vk, units, stubs, spv, ps4_bytes.hex())
        if side_a is None:
            results[h] = (rec, 'skipped', why, '')
            continue
        cands = ref.candidates(rec, units)
        if not cands:
            results[h] = (rec, 'skipped', 'no PC program names this shader file', '')
            continue
        whys = []
        for score, bundle, slot, r in cands:
            label = '%s/%d' % (bundle, slot['slot'])
            side_b, why = ref.compile(slot, r, units, vk, os.path.join(spv_dir, '%s_%04d_%s' % (bundle, slot['slot'], h)),
                                      pc_cbmain.hex())
            if side_b is None:
                whys.append('%s: %s' % (label, why))
                continue
            tests.append(('%s~%s' % (h, label), h, label, side_a, side_b, ps4_bytes))
        if not any(t[1] == h for t in tests):
            results[h] = (rec, 'skipped', '; '.join(whys)[:300], '')
        else:
            results[h] = (rec, 'pending', '', '')
            rec_of[h] = rec

    def run(name, tests):
        job = os.path.join(a.work, name)
        with open(job, 'w') as f:
            f.write('size %d\nseed 1\n' % a.size)
            for test, _h, _label, side_a, side_b, _b in tests:
                f.write('test %s\nside a\n%s\nside b\n%s\nend\n' % (test, '\n'.join(side_a), '\n'.join(side_b)))
        proc = subprocess.run([os.path.abspath(a.harness), job], capture_output=True, text=True)
        if proc.returncode:
            sys.exit('the harness stopped: %s' % proc.stderr[-500:])
        return {line.split(None, 1)[0]: line for line in proc.stdout.splitlines() if '~' in line.split(None, 1)[0]}

    print('%d PS4 pixel programs, %d comparisons to run; %d read CBMain constants at other offsets than the PC '
          '(given the PC values by name)' % (len(results), len(tests), moved_total[True]), flush=True)
    rank = {'ok': 0, 'differs': 1, 'discard': 2, 'untested': 3, 'failed': 4}
    if tests:
        lines = run('job.txt', tests)
        again = []
        for t in tests:
            if lines.get(t[0], '').split()[1:2] == ['untested']:
                alt, _ = ps4_cbmain(rec_of[t[1]], pc_alt, layout)
                again.append(t[:3] + ([x.replace(t[5].hex(), alt.hex()) for x in t[3]],
                                      [x.replace(pc_cbmain.hex(), pc_alt.hex()) for x in t[4]], alt))
        if again:
            print('%d comparisons drew nothing; running them again with alphaTestRef.w = %g' % (len(again), ALPHA_REF_KEEP),
                  flush=True)
            lines.update(run('job-alpha.txt', again))
        best = {}
        for line in lines.values():
            w = line.split(None, 4)
            if len(w) < 4 or '~' not in w[0]:
                continue
            h, label = w[0].split('~', 1)
            verdict, pixels, err = w[1], int(w[2]), float(w[3]) if w[3] != 'inf' else float('inf')
            key = (rank.get(verdict, 9), pixels, err)
            if h not in best or key < best[h][0]:
                best[h] = (key, verdict, '%d of %d pixels, worst %.3g %s' % (pixels, a.size * a.size, err,
                                                                             w[4] if len(w) > 4 else ''), label)
        for h, (_k, verdict, detail, label) in best.items():
            known = next((why for k, why in KNOWN_DIFFERENT.items() if k in results[h][0]['file'].lower()), None)
            if known and verdict != 'ok':
                verdict, detail = 'known', '%s; %s' % (known, detail)
            results[h] = (results[h][0], verdict, detail, label)
        for h, v in list(results.items()):
            if v[1] == 'pending':
                results[h] = (v[0], 'failed', 'the harness gave no result', '')
            elif v[1] == 'untested':
                results[h] = (v[0], 'untested', 'both sides discard every pixel', v[3])

    counts = collections.Counter(v[1] for v in results.values())
    report = os.path.join(a.work, 'report.md')
    with open(report, 'w') as f:
        f.write('# Wrong-draw check: PS4 pixel shaders against Blizzard-Shaders\n\n')
        f.write(', '.join('%s %d' % kv for kv in sorted(counts.items())) + '\n\n')
        order = {'differs': 0, 'discard': 1, 'failed': 2, 'untested': 3, 'known': 4, 'ok': 5, 'skipped': 6}
        f.write('| Result | Shader file | Pass | Program | PC slot | Detail |\n|---|---|---|---|---|---|\n')
        for h, (rec, verdict, detail, label) in sorted(results.items(), key=lambda kv: (order.get(kv[1][1], 9),
                                                                                         kv[1][0]['file'])):
            f.write('| %s | %s | %d | %s | %s | %s |\n' % (verdict, rec['file'], rec['pass'], h, label,
                                                            detail.replace('|', '/')))
    reasons = collections.Counter(v[2].split(';')[0].split(': ', 1)[-1][:70] for v in results.values()
                                  if v[1] == 'skipped')
    print(', '.join('%s %d' % kv for kv in sorted(counts.items())))
    for why, n in reasons.most_common(8):
        print('  skipped %d: %s' % (n, why))
    print('report: %s' % report)


if __name__ == '__main__':
    main()
