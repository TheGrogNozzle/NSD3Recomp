#!/usr/bin/env python3
"""Write a changed copy of one decomp source file into the build directory.

The decomp is never edited: it has to stay identical to the original game. A
deliberate change to the game ("mod") is made by compiling a patched copy of one
file in its place. Each replacement must match the source exactly once, so a mod
fails loudly when the decomp's text has moved on instead of silently doing nothing.

    patch_source.py <source> <output> --replace OLD NEW [--replace OLD NEW ...] [--append LINE ...]

Use @D3_PATCH_NEWLINE@ for newlines in replacements passed through CMake/Ninja.

--append adds a line after the end of the file (an #include of a mod's own code, say),
so the original's lines keep their numbers.

--args-file FILE reads more arguments from FILE, one a line, in its place (the build
uses it so that no shell has to quote source text).
"""
import argparse
import pathlib
import sys


def expand_args_files(argv):
    out = []
    i = 0
    while i < len(argv):
        if argv[i] == "--args-file" and i + 1 < len(argv):
            lines = pathlib.Path(argv[i + 1]).read_text(encoding="utf-8").split("\n")
            if lines and lines[-1] == "":
                lines.pop()
            out.extend(lines)
            i += 2
        else:
            out.append(argv[i])
            i += 1
    return out


def main():
    sys.argv[1:] = expand_args_files(sys.argv[1:])
    ap = argparse.ArgumentParser()
    ap.add_argument("source", type=pathlib.Path)
    ap.add_argument("output", type=pathlib.Path)
    ap.add_argument("--replace", nargs=2, action="append", default=[], metavar=("OLD", "NEW"))
    ap.add_argument("--append", action="append", default=[], metavar="LINE")
    args = ap.parse_args()
    text = args.source.read_text()
    for old, new in args.replace:
        old = old.replace("@D3_PATCH_NEWLINE@", "\n")
        new = new.replace("@D3_PATCH_NEWLINE@", "\n")
        if text.count(old) != 1:
            sys.exit(f"{args.source}: expected exactly one '{old}', found {text.count(old)}")
        text = text.replace(old, new)
    for line in args.append:
        text += ("" if text.endswith("\n") else "\n") + line + "\n"
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(f"// A patched copy of {args.source.name}, made by tools/patch_source.py. Do not edit.\n" + text)


if __name__ == "__main__":
    main()
