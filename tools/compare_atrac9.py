#!/usr/bin/env python3
"""compare_atrac9.py: checks the sound host's ATRAC9 decoder (src/audio/atrac9_bank.cpp, which
plays the PS4's sound banks as the game reads them from the PS4's archives) against ffmpeg's
decoding of the same samples, as the setup converted them before (tools/ps4/ps4pack.py
at9_decode_many). It reads banks from your own PS4 copy; nothing of it is kept.

    python3 tools/compare_atrac9.py --ps4 /path/to/PS4 --tool build/test_atrac9_bank [--count 300]

The tool is tools/test_atrac9_bank.cpp, built as its comment says. For each bank chosen (evenly
spread over all of them, voices and effects), every sample is decoded both ways and compared:
the frame count must be the same, and the samples within a few steps of each other (the two
decoders round differently). LibAtrac9's sound has the opposite polarity to ffmpeg's (every
sample negated), which cannot be heard; that is allowed and counted. Prints the worst difference and exits 1 on any mismatch."""
import argparse
import os
import shutil
import subprocess
import sys
import tempfile

import numpy as np

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), 'ps4'))
import ps4pack  # noqa: E402


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n\n')[0])
    ap.add_argument('--ps4', action='append', required=True, help='your PS4 copy (as for ps4pack.py)')
    ap.add_argument('--tool', required=True, help='tools/test_atrac9_bank.cpp, built')
    ap.add_argument('--count', type=int, default=300, help='how many banks to check (default 300)')
    ap.add_argument('--locale', help='the voices\' language (default: the copy\'s English)')
    ap.add_argument('--tolerance', type=int, default=4, help='largest difference allowed in a sample (default 4)')
    a = ap.parse_args()
    ffmpeg = shutil.which('ffmpeg')
    if not ffmpeg:
        sys.exit('needs ffmpeg (with its ATRAC9 decoder) to compare with')
    ps4pack.NO_SWITCH = True
    folders = ps4pack.game_folders(a.ps4)
    locale = a.locale or ps4pack.game_locale(folders) or 'enUS'
    arc = ps4pack.Archives()
    _, ps = ps4pack.sno_files(arc, folders, None, locale)
    keys = sorted(k for k in ps if k.startswith('soundbank\\') and k.endswith('.fsb'))
    step = max(1, len(keys) // max(1, a.count))
    chosen = keys[::step][:a.count]
    print('%d bank files in the copy; checking %d' % (len(keys), len(chosen)), flush=True)
    worst, mismatched, samples, frames_total, skipped, inverted = 0, 0, 0, 0, 0, 0
    banks = []
    for k in chosen:
        bank = ps4pack.fsb_parse(arc.read(*ps[k]))
        if bank['codec'] == ps4pack.FSB_AT9:
            banks.append((k, bank))
        else:
            skipped += 1
    # Batch by batch: the tool decodes each batch into its own folder, then ffmpeg the same.
    with tempfile.TemporaryDirectory(prefix='at9cmp-') as d:
        for at in range(0, len(banks), 50):
            batch = banks[at:at + 50]
            names = []
            for j, (k, bank) in enumerate(batch):
                name = '%d.fsb' % j
                with open(os.path.join(d, name), 'wb') as f:
                    f.write(arc.read(*ps[k]))
                names.append(name)
            out = os.path.join(d, 'out%d' % at)
            os.makedirs(out)
            subprocess.run([a.tool, out] + names, cwd=d, stdout=subprocess.DEVNULL)
            reference = ps4pack.at9_decode_many([s for _, bank in batch for s in bank['samples']], ffmpeg)
            it = iter(reference)
            for j, (k, bank) in enumerate(batch):
                for i, s in enumerate(bank['samples']):
                    ref = next(it)
                    samples += 1
                    mine_path = os.path.join(out, '%d_%d.pcm' % (j, i))
                    if isinstance(ref, Exception):
                        print('%s sample %d: ffmpeg could not decode it (%s)' % (ps[k][1], i, ref))
                        continue
                    if not os.path.exists(mine_path):
                        print('%s sample %d: ours did not decode it' % (ps[k][1], i))
                        mismatched += 1
                        continue
                    mine = np.fromfile(mine_path, np.int16)
                    theirs = np.frombuffer(ref, np.int16)
                    if mine.size != theirs.size:
                        print('%s sample %d: %d values, ffmpeg %d' % (ps[k][1], i, mine.size, theirs.size))
                        mismatched += 1
                        continue
                    # LibAtrac9's output has the opposite polarity to ffmpeg's (each sample negated), which
                    # no one can hear; the closer of the two is taken.
                    m, t = mine.astype(np.int32), theirs.astype(np.int32)
                    same = int(np.abs(m - t).max()) if mine.size else 0
                    flipped = int(np.abs(m + t).max()) if mine.size else 0
                    if flipped < same:
                        inverted += 1
                    diff = min(same, flipped)
                    frames_total += mine.size // s['channels']
                    worst = max(worst, diff)
                    if diff > a.tolerance:
                        print('%s sample %d: differs by up to %d' % (ps[k][1], i, diff))
                        mismatched += 1
            print('[%d/%d] banks compared' % (min(at + 50, len(banks)), len(banks)), flush=True)
    print('%d samples (%.0f s of sound) in %d banks: %d mismatched, worst difference %d; %d of opposite polarity '
          'to ffmpeg\'s; %d banks not ATRAC9' % (samples, frames_total / 48000.0, len(banks), mismatched, worst,
                                                inverted, skipped))
    return 1 if mismatched else 0


if __name__ == '__main__':
    sys.exit(main())
