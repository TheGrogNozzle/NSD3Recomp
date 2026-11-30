#!/usr/bin/env python3
"""Compiler launcher that gives the game a 64-bit `long` on Windows.

The Switch, macOS and Linux are LP64: `long` is 64 bits. Windows is LLP64: `long` is
32 bits, and no compiler flag changes that. The decomp was written for the Switch, so
its structures (checked by its layout static_asserts), its pointer-to-long casts and
its 1L << 40 style constants all assume 64 bits.

This launcher (CMAKE_<LANG>_COMPILER_LAUNCHER, set by CMakeLists.txt on Windows) runs
for every C and C++ file:

  1. the compiler preprocesses the file with the original options (the dependency
     file is written here, as usual);
  2. in text that comes from the project's own files (the decomp and this
     repository), never from system headers (# line markers flagged 3), every `long`
     that is not part of `long long` or `long double` becomes `long long`, and an
     integer literal suffix L / UL / LU becomes LL / ULL;
  3. the compiler compiles the rewritten text with the remaining options.

System headers keep their own `long`, so the Windows and C runtime declarations stay
exactly as the DLLs expect them.

  launcher: python3 tools/lp64_launcher.py <compiler> <options...> -o out.o -c file
"""
import os
import re
import subprocess
import sys
import tempfile

TOKEN = re.compile(r'''
    (?P<str>(?:u8|u|U|L)?R"(?P<delim>[^(\s]{0,16})\(.*?\)(?P=delim)"   # raw string
        | (?:u8|u|U|L)?"(?:\\.|[^"\\\n])*"                         # string
        | (?:u8|u|U|L)?'(?:\\.|[^'\\\n])+')                        # character
  | (?P<num>\.?[0-9](?:[eEpP][+-]|[0-9A-Za-z_.'])*)                  # pp-number
  | (?P<id>[A-Za-z_][A-Za-z0-9_]*)
''', re.X | re.S)
MARKER = re.compile(r'^#\s*\d+\s+"(?:[^"\\]|\\.)*"((?:\s+\d+)*)\s*$')
INT_SUFFIX = re.compile(r'^((?:0[xX][0-9a-fA-F\']+|0[bB][01\']+|[0-9][0-9\']*))([uU]?[lL]|[lL][uU])$')


def rewrite_numbers(text):
    """1L -> 1LL, 2UL / 2LU -> 2ULL; leaves LL, floats and other suffixes alone."""
    m = INT_SUFFIX.match(text)
    if not m:
        return text
    digits, suffix = m.groups()
    unsigned = 'U' if 'u' in suffix.lower() else ''
    return digits + unsigned + 'LL'


def rewrite(source):
    """Rewrite the user-code regions of preprocessed text; system-header regions pass through."""
    out, block = [], []
    user = True

    def flush():
        if block:
            out.append(rewrite_block(''.join(block)))
            block.clear()

    for line in source.splitlines(keepends=True):
        m = MARKER.match(line.rstrip('\r\n')) if line.startswith('#') else None
        if m:
            flush()
            user = '3' not in m.group(1).split()
            out.append(line)
        elif user:
            block.append(line)
        else:
            out.append(line)
    flush()
    return ''.join(out)


def rewrite_block(text):
    tokens = [(m.start(), m.end(), m.lastgroup if m.lastgroup != 'delim' else 'str', m.group(0))
              for m in TOKEN.finditer(text)]
    ids = [i for i, t in enumerate(tokens) if t[2] == 'id']
    edits = []
    for k, i in enumerate(ids):
        start, end, kind, word = tokens[i]
        if word != 'long':
            continue
        prev = tokens[ids[k - 1]][3] if k > 0 and _adjacent(text, tokens[ids[k - 1]][1], start) else None
        nxt = tokens[ids[k + 1]][3] if k + 1 < len(ids) and _adjacent(text, end, tokens[ids[k + 1]][0]) else None
        if prev == 'long' or nxt in ('long', 'double'):
            continue
        edits.append((start, end, 'long long'))
    for start, end, kind, word in tokens:
        if kind == 'num' and word[-1] in 'lLuU':
            new = rewrite_numbers(word)
            if new != word:
                edits.append((start, end, new))
    if not edits:
        return text
    edits.sort()
    pieces, pos = [], 0
    for start, end, new in edits:
        pieces.append(text[pos:start])
        pieces.append(new)
        pos = end
    pieces.append(text[pos:])
    return ''.join(pieces)


def _adjacent(text, a, b):
    """Only whitespace between two token offsets (comments are gone after -E)."""
    return text[a:b].strip() == ''


def main():
    args = sys.argv[1:]
    compiler, opts = args[0], args[1:]
    if '-c' not in opts or os.environ.get('D3_LP64_OFF'):
        return subprocess.call(args)
    # Find the source (the argument after -c), the object (after -o).
    src = opts[opts.index('-c') + 1]
    obj = opts[opts.index('-o') + 1]
    lang = None
    if '-x' in opts:
        lang = opts[opts.index('-x') + 1]
    elif src.endswith(('.c',)):
        lang = 'c'
    else:
        lang = 'c++'
    pre_opts, comp_opts = [], []
    skip = 0
    for i, o in enumerate(opts):
        if skip:
            skip -= 1
            continue
        if o in ('-c', '-o'):
            skip = 1
            continue
        if o in ('-MF', '-MT', '-MQ', '-include', '-x'):
            pre_opts += [o, opts[i + 1]]
            skip = 1
            continue
        if o in ('-MD', '-MMD') or o.startswith(('-D', '-U', '-I', '-isystem', '--include=', '-include')):
            pre_opts.append(o)
            if o in ('-isystem',):
                pre_opts.append(opts[i + 1])
                skip = 1
            continue
        pre_opts.append(o)
        comp_opts.append(o)
    fd, pre = tempfile.mkstemp(suffix='.ii' if lang != 'c' else '.i', dir=os.path.dirname(os.path.abspath(obj)))
    os.close(fd)
    try:
        # D3_LONG_IS_LONG_LONG: the decomp leaves out its separate long long overloads.
        r = subprocess.call([compiler] + pre_opts + ['-DD3_LONG_IS_LONG_LONG', '-E', src, '-o', pre])
        if r:
            return r
        with open(pre, encoding='utf-8', errors='surrogateescape', newline='') as f:
            text = f.read()
        with open(pre, 'w', encoding='utf-8', errors='surrogateescape', newline='') as f:
            f.write(rewrite(text))
        kind = 'cpp-output' if lang == 'c' else 'c++-cpp-output'
        return subprocess.call([compiler] + comp_opts + ['-x', kind, '-c', pre, '-o', obj])
    finally:
        try:
            os.remove(pre)
        except OSError:
            pass


if __name__ == '__main__':
    sys.exit(main())
