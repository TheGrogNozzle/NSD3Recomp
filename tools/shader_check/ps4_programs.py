#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""List the PS4 copy's shader programs with what the wrong-draw checker needs to feed them.

For every stage of every shader file (.shd) in the PS4 copy, writes one record to a JSON
file: the file and pass it belongs to, the hash the translated program is named by in the
setup's programs folder (<hash>.spv), the plan the translator was given (direct.plan), and
the PSSL reflection (textures, samplers, inputs, outputs, constant buffers). The output
describes game data, so keep it out of the repository.

    python tools/shader_check/ps4_programs.py --ps4 /path/to/PS4 --out programs.json
"""
import argparse
import json
import os
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, '..', 'ps4'))
sys.path.insert(0, os.path.join(HERE, '..', 'ps4shader'))
import ps4pack as P  # noqa: E402
import direct  # noqa: E402
import reflect as R  # noqa: E402


def records(data, name):
    body = data[16:]
    for p, stage, rec in R.stages(body):
        out = {'file': name, 'pass': p, 'stage': stage}
        try:
            q = direct.pssl(rec)
        except Exception as e:  # noqa: BLE001
            out['error'] = 'unreadable PSSL reflection (%s)' % e
            yield out
            continue
        if not (q['resources'] or q['inputs']):
            continue                # an empty stage (depth only)
        out['hash'] = '%016x' % R.fnv1a(q['gnm'])
        try:
            out['plan'], _ = direct.plan(stage, q)
        except ValueError as e:
            out['error'] = str(e)
        out['resources'] = [list(r) for r in q['resources']]
        out['samplers'] = [list(s) for s in q['samplers']]
        out['inputs'] = [list(i) for i in q['inputs']]
        out['outputs'] = [list(o) for o in q['outputs']]
        out['buffers'] = [[b[0], b[1], b[5]] for b in q['buffers']]
        out['constants'] = {n: list(v) for n, v in sorted(q['constants'].items())}   # name: offset, size, type
        yield out


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n\n')[0])
    ap.add_argument('--ps4', action='append', required=True, help='the PS4 copy, as for tools/ps4/ps4pack.py')
    ap.add_argument('--out', required=True, help='the JSON file to write')
    ap.add_argument('--only', help='only files whose name contains this')
    a = ap.parse_args()
    P.NO_SWITCH = True
    ps4 = P.game_folders(a.ps4)
    if not ps4:
        ap.error('--ps4 must name a folder holding CPKs/, or one holding such folders')
    arc = P.Archives()
    _, ps = P.sno_files(arc, ps4, None)
    keys = sorted(k for k in ps if k.startswith('shaders\\') and k.endswith('.shd'))
    if a.only:
        keys = [k for k in keys if a.only.lower() in k]
    out = []
    for k in keys:
        try:
            out += list(records(arc.read(*ps[k]), ps[k][1].replace('\\', '/').rsplit('/', 1)[-1]))
        except (ValueError, struct.error) as e:
            out.append({'file': k, 'error': str(e)})
    with open(a.out, 'w') as f:
        json.dump(out, f, indent=1)
    print('%d stages of %d shader files written to %s' % (len(out), len(keys), a.out))


if __name__ == '__main__':
    main()
