#!/usr/bin/env python3
"""Compiles the Vulkan renderer's on-screen control shaders (src/gfx/vulkan/touch/*.vert, *.frag)
to SPIR-V and writes them as C arrays into src/gfx/vulkan/touch/touch_spirv.inc, which is kept in
the repository so that building needs no shader compiler. Run it after changing a shader:

    python tools/touch_shaders.py [path to glslc]

glslc comes with the Android NDK (ndk/<version>/shader-tools/<host>/glslc) and the Vulkan SDK.
"""
import os
import shutil
import struct
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
FOLDER = os.path.join(ROOT, "src", "gfx", "vulkan", "touch")


def main():
    glslc = sys.argv[1] if len(sys.argv) > 1 else shutil.which("glslc")
    if not glslc:
        sys.exit("glslc not found: pass its path (the Android NDK's shader-tools folder has one)")
    out = ["// Made by tools/touch_shaders.py from touch.vert and touch.frag; do not edit.\n"]
    with tempfile.TemporaryDirectory() as temp:
        for name, symbol in (("touch.vert", "kTouchVertexSpirv"), ("touch.frag", "kTouchFragmentSpirv")):
            spv = os.path.join(temp, name + ".spv")
            subprocess.run([glslc, "--target-env=vulkan1.1", "-O", os.path.join(FOLDER, name), "-o", spv], check=True)
            data = open(spv, "rb").read()
            words = struct.unpack("<%dI" % (len(data) // 4), data)
            out.append("static const uint32_t %s[] = {\n" % symbol)
            for i in range(0, len(words), 8):
                out.append("    " + ", ".join("0x%08x" % w for w in words[i:i + 8]) + ",\n")
            out.append("};\n")
    with open(os.path.join(FOLDER, "touch_spirv.inc"), "w", newline="\n") as f:
        f.writelines(out)


if __name__ == "__main__":
    main()
