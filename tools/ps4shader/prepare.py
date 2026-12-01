#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Pair each PS4 shader program with the Switch shader it replaces.

For every shader stage both versions of the game ship, writes to OUT:
  <hash>.gnm   the PS4 program ('Shdr' header to 'OrbShdr' footer)
  <hash>.plan  where each of its PS4 slots goes in the Switch renderer's layout
where <hash> names the Switch shader the way the Metal renderer does. The output is game
data: keep it outside the repository.

    python3 tools/ps4shader/prepare.py --game game/2.7.7 --ps4 /path/to/PS4 --out OUT

Plan lines (the Switch translator's layout, tools/shader_translate.py):
  stage vs|ps
  cb SLOT BUFFER        PS4 constant buffer SLOT is Metal buffer(BUFFER) (NVN binding + 3)
  tex SLOT UNIT DIM     PS4 texture SLOT is texture(UNIT); DIM 2 = 2D, 3 = 3D, 4 = cube
  samp SLOT UNIT        PS4 sampler SLOT is sampler(UNIT)
  in INDEX LOCATION float|uint   the INDEX-th vertex input is attribute(LOCATION)
  param INDEX PARAM     the INDEX-th pixel shader input reads vertex output PARAM
  stub UNIT white|flatnormal   texture(UNIT) and sampler(UNIT) are a stand-in the renderer
                        binds: the PS4 shader reads a texture the Switch build dropped
"""
import argparse
import collections
import os
import sys

sys.path.insert(0, os.path.join(os.path.dirname(__file__), '..', 'ps4'))
sys.path.insert(0, os.path.dirname(__file__))
import ps4pack as P  # noqa: E402
import reflect as R  # noqa: E402

CBUFFER = 0x6a0416
VARYING = 0x24
UINT4 = 15


# PS4-only textures the Switch build does without, and the stand-in that makes the PS4 shader
# draw as the Switch one does: no ambient occlusion, or the normal the vertices give.
STUB_TEXTURES = {'ssaoSamplert': 'white', 'normalMapSamplert': 'flatnormal', 'texNormal0t': 'flatnormal'}
# PS4-only vertex inputs (the Switch meshes carry no tangent frame) and the attribute holding
# a constant one (see kStubAttribs in nvn_metal.mm). Only where the Switch pixel shader has no
# normal map: with a flat stand-in the tangent frame does not change the result.
STUB_INPUTS = {'TANGENT0': 29, 'BINORMAL0': 30}
NORMAL_MAPS = ('_normalMapt', '_normalMapSamplert', '_texNormal0t')


def plan(stage, nx, ps, partner=None):
    """The plan lines for one stage, or raise ValueError saying why it cannot be mapped.
    partner is the Switch reflection of the pass's other stage, if there is one."""
    lines = ['stage ' + stage]
    stubs = {}                  # texture name -> unit

    def stub_unit(name):
        if name not in stubs:
            used = set(nx['samplers'].values()) | set(stubs.values())
            free = [u for u in range(15, -1, -1) if u not in used]
            if not free:
                raise ValueError('no free unit for a stand-in %s' % name)
            stubs[name] = free[0]
            lines.append('stub %d %s' % (free[0], STUB_TEXTURES[name]))
        return stubs[name]

    if not ps['resources'] and not ps['inputs'] and (nx['samplers'] or nx['inputs'] or nx['blocks']):
        # The PS4 build leaves some passes it does another way as stubs that write zero
        # (FXAA's pixel shader, for one), where the Switch shader really draws.
        raise ValueError('PS4 program is an empty stub')
    for slot, size, kind, name in ps['resources']:
        if kind == CBUFFER:
            if name not in nx['blocks']:
                raise ValueError('constant buffer %s is not in the Switch shader' % name)
            line = 'cb %d %d' % (slot, nx['blocks'][name] + 3)
            if name == 'CBLights':
                # The PS4 holds 16 of each kind of light, the Switch 1 directional, 1 point,
                # 4 spot, 1 cylindrical and 16 point-linear; the renderer rebuilds the PS4
                # layout (LIGHTS_PS4 in nvn_metal.mm) from the Switch one.
                switch_at = nx['uniforms'].get('numLights', (0, -1))[1]
                ps4_at = ps['constants'].get('numLights', (-1,))[0]
                if (switch_at, ps4_at, size) != (1648, 6160, 6192):
                    raise ValueError('CBLights has a layout the renderer does not convert')
                line += ' lights'
            lines.append(line)
        elif kind >> 8 == 0x305:
            unit = nx['samplers'].get('_' + name, nx['samplers'].get(name))
            if unit is None and name in STUB_TEXTURES and kind & 0xff == 2:
                unit = stub_unit(name)
            if unit is None:
                raise ValueError('texture %s is not in the Switch shader' % name)
            lines.append('tex %d %d %d' % (slot, unit, kind & 0xff))
        else:
            raise ValueError('resource %s has kind %#x' % (name, kind))
    for slot, name in ps['samplers']:
        base = name[:-1] if name.endswith('s') else name
        unit = nx['samplers'].get('_' + base + 't', nx['samplers'].get(base + 't'))
        if unit is None and base + 't' in stubs:
            unit = stubs[base + 't']
        if unit is None:
            raise ValueError('sampler %s has no Switch texture' % name)
        lines.append('samp %d %d' % (slot, unit))
    if stage == 'vs':
        for i, (t, sem, idx, res, name) in enumerate(ps['inputs']):
            loc = nx['inputs'].get('in_%s%d' % (name, idx))
            if loc is None and '%s%d' % (name, idx) in STUB_INPUTS and t == UINT4 and partner is not None \
                    and not any(m in partner['samplers'] for m in NORMAL_MAPS):
                loc = STUB_INPUTS['%s%d' % (name, idx)]
            if loc is None:
                raise ValueError('vertex input %s%d is not in the Switch shader' % (name, idx))
            lines.append('in %d %d %s' % (i, loc, 'uint' if t == UINT4 else 'float'))
    else:
        varyings = [x for x in ps['inputs'] if x[1] == VARYING]
        for i, (t, sem, idx, res, name) in enumerate(varyings):
            lines.append('param %d %d' % (i, res))
    return lines


def stand_ins(lines):
    """How many stand-ins a plan needs."""
    return sum(1 for x in lines if x.startswith('stub ') or
               (x.startswith('in ') and int(x.split()[2]) in STUB_INPUTS.values()))


def comparable(stage, gnm):
    """The program with what does not change its translation cleared: the footer's hash, and
    for a pixel shader DB_SHADER_CONTROL's Z_ORDER (bits 4-5), an early/late depth hint.
    Materials that share a Switch shader often differ only in these."""
    b = bytearray(gnm)
    b[-0x10:-0xc] = bytes(4)
    if stage == 'ps':
        b[0x40] &= ~0x30
    return bytes(b)


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument('--game', required=True, help='the Switch game folder (with romfs)')
    ap.add_argument('--ps4', action='append', required=True)
    ap.add_argument('--out', required=True)
    a = ap.parse_args()
    arc = P.Archives()
    nxf = P.game_files(arc, [os.path.join(a.game, 'romfs')], 'shaders\\', P.ARCHIVES.__contains__)
    psf = P.game_files(arc, P.game_folders(a.ps4), 'shaders\\', P.ARCHIVES.__contains__)
    os.makedirs(a.out, exist_ok=True)
    done, why, seen = 0, collections.Counter(), {}
    log = open(os.path.join(a.out, 'prepare.log'), 'w')
    for key in sorted(psf):
        if not key.endswith('.shd') or key not in nxf:
            continue
        nx = {(p, s): r for p, s, r in R.stages(arc.read(*nxf[key])[16:])}
        for p, s, rec in R.stages(arc.read(*psf[key])[16:]):
            name = '%s.%d.%s' % (key.split('\\', 1)[1][:-4], p, s)
            try:
                if (p, s) not in nx:
                    raise ValueError('no Switch stage')
                n = R.switch(nx[(p, s)])
                q = R.ps4(rec)
                other = (p, 'ps' if s == 'vs' else 'vs')
                lines = plan(s, n, q, R.switch(nx[other]) if other in nx else None)
            except Exception as e:
                why[str(e).split(' is ')[0].split(' has ')[0][:40]] += 1
                log.write('skip %s: %s\n' % (name, e))
                continue
            h = '%016x' % R.fnv1a(n['code'])
            seen.setdefault(h, []).append((name, q['gnm'], lines, comparable(s, q['gnm'])))
    for h, uses in sorted(seen.items()):
        # Where one material's PS4 program reads what the Switch has (a variant without the
        # PS4-only per-pixel normal mapping, say), that one is the Switch shader's match.
        least = min(stand_ins(u[2]) for u in uses)
        uses = [u for u in uses if stand_ins(u[2]) == least]
        # Otherwise the PS4 compiled some of the materials differently ("_con" console
        # variants of the full-screen blur's vertex shader, a "_pp" per-pixel version): the
        # Switch has one shader for all, so take the program most of them use, the one
        # without per-pixel lighting on a tie.
        variants = collections.Counter((u[3], tuple(u[2])) for u in uses)
        if len(variants) > 1:
            def rank(u):
                return (-variants[(u[3], tuple(u[2]))], '_pp' in u[0])
            uses = sorted(uses, key=rank)
            log.write('several %s: took %s over %s\n' % (h, uses[0][0], ', '.join(
                u[0] for u in uses if (u[3], u[2]) != (uses[0][3], uses[0][2]))))
            why['Switch shader with several PS4 programs (most used taken)'] += 1
        name, gnm, lines, same = uses[0]
        with open(os.path.join(a.out, h + '.gnm'), 'wb') as f:
            f.write(gnm)
        with open(os.path.join(a.out, h + '.plan'), 'w') as f:
            f.write('\n'.join(['# ' + name] + lines) + '\n')
        log.write('ok %s %s\n' % (name, h))
        done += 1
    print('%d shaders paired; skipped: %s' % (done, dict(why)))


if __name__ == '__main__':
    main()
