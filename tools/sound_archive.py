#!/usr/bin/env python3
"""Make the sound code's private Vorbis copy invisible to the rest of the program (Windows).

The sound code (src/audio/) links its own copy of the Ogg Vorbis decoder, separate from
the one the game uses for its videos. On macOS and Linux the pieces are joined with
`ld -r` and everything but the FMOD functions is made local (CMakeLists.txt, d3_sound).
Windows' linker cannot join objects that way, so here every symbol the sound objects
define, apart from FMOD_* and the d3_* hooks, is renamed to d3snd_<name> in all of them
(definitions and uses alike), and the result is one static archive.

  sound_archive.py --objcopy X --nm X --ar X --out sound.a OBJECT...
"""
import argparse
import shutil
import subprocess
from pathlib import Path


def main():
    ap = argparse.ArgumentParser()
    for tool in ("objcopy", "nm", "ar"):
        ap.add_argument("--" + tool, required=True)
    ap.add_argument("--out", required=True, type=Path)
    ap.add_argument("objects", nargs="+")
    a = ap.parse_args()

    work = a.out.with_suffix(".objects")
    shutil.rmtree(work, ignore_errors=True)
    work.mkdir(parents=True)
    rsp = a.out.with_suffix(".rsp")
    rsp.write_text("\n".join('"' + o.replace("\\", "/") + '"' for o in a.objects) + "\n")
    listing = subprocess.run([a.nm, "-g", "--defined-only", "--format=just-symbols", "@" + str(rsp)],
                             capture_output=True, text=True, check=True).stdout
    defined = {l for l in listing.splitlines() if l and not l.endswith(":")}
    names = sorted(n for n in defined if not n.startswith(("FMOD_", "d3_", ".refptr.")))
    # MinGW reaches data defined in another file through a `.refptr.<name>` pointer, a
    # COMDAT the linker keeps one copy of. Left alone, the sound copy's .refptr._floor_P
    # would merge with the game's and point at the game's tables (and so the game's
    # functions and heap): it is renamed along with the data it points to.
    private = set(names)
    refptrs = sorted(n for n in defined if n.startswith(".refptr.") and n[len(".refptr."):] in private)
    renames = a.out.with_suffix(".renames")
    renames.write_text("".join(f"{n} d3snd_{n}\n" for n in names)
                       + "".join(f"{n} .refptr.d3snd_{n[len('.refptr.'):]}\n" for n in refptrs))

    copies = []
    for i, obj in enumerate(a.objects):
        dst = work / f"{i:03d}_{Path(obj).name}"
        subprocess.run([a.objcopy, f"--redefine-syms={renames}", obj, str(dst)], check=True)
        copies.append(str(dst))
    a.out.unlink(missing_ok=True)
    subprocess.run([a.ar, "rcs", str(a.out)] + copies, check=True)
    print(f"sound archive: {len(copies)} objects, {len(names)} symbols kept private")


if __name__ == "__main__":
    main()
