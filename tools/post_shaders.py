#!/usr/bin/env python3
"""Compiles the Vulkan renderer's picture passes (src/gfx/vulkan/post/*.vert, *.frag: FSR 1,
RCAS, ambient occlusion and the picture filters) to SPIR-V and writes them as C arrays into
src/gfx/vulkan/post/post_spirv.inc, which is kept in the repository so that building needs no
shader compiler. Run it after changing a shader:

    python tools/post_shaders.py [path to glslc or glslangValidator]

Either compiler comes with the Vulkan SDK; glslc also with the Android NDK.
"""
import os
import shutil
import struct
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
FOLDER = os.path.join(ROOT, "src", "gfx", "vulkan", "post")
SHADERS = (("post.vert", "kPostVertexSpirv"), ("easu.frag", "kEasuSpirv"), ("rcas.frag", "kRcasSpirv"),
           ("copy.frag", "kCopySpirv"), ("ao.frag", "kAoSpirv"), ("filter.frag", "kFilterSpirv"))


def find_compiler():
    if len(sys.argv) > 1:
        return sys.argv[1]
    for name in ("glslc", "glslangValidator", "glslang"):
        found = shutil.which(name)
        if found:
            return found
    sys.exit("no shader compiler found: pass the path of glslc or glslangValidator")


def compile_one(compiler, source, out):
    if os.path.basename(compiler).lower().startswith("glslc"):
        cmd = [compiler, "--target-env=vulkan1.1", "-O", source, "-o", out]
    else:
        cmd = [compiler, "-V", "--target-env", "vulkan1.1", source, "-o", out]
    subprocess.run(cmd, check=True, stdout=subprocess.DEVNULL)


def main():
    compiler = find_compiler()
    out = ["// Made by tools/post_shaders.py from the shaders in this folder; do not edit.\n"]
    with tempfile.TemporaryDirectory() as temp:
        for name, symbol in SHADERS:
            spv = os.path.join(temp, name + ".spv")
            compile_one(compiler, os.path.join(FOLDER, name), spv)
            data = open(spv, "rb").read()
            words = struct.unpack("<%dI" % (len(data) // 4), data)
            out.append("static const uint32_t %s[] = {\n" % symbol)
            for i in range(0, len(words), 8):
                out.append("    " + ", ".join("0x%08x" % w for w in words[i:i + 8]) + ",\n")
            out.append("};\n")
    with open(os.path.join(FOLDER, "post_spirv.inc"), "w", newline="\n") as f:
        f.writelines(out)


if __name__ == "__main__":
    main()
