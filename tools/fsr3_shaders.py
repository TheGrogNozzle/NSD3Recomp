#!/usr/bin/env python3
"""Compiles the Vulkan renderer's FSR 3 upscaler (src/gfx/vulkan/fsr3: AMD FidelityFX SDK 1.1.4's
FSR 3.1 upscaler passes, MIT licence, and our inputs.comp) to SPIR-V and writes them, with the
descriptor bindings each one uses, as C arrays into src/gfx/vulkan/fsr3/fsr3_spirv.inc. That file
is kept in the repository so that building needs no shader compiler. Run it after changing a
shader:

    python tools/fsr3_shaders.py [path to glslangValidator]

Needs glslangValidator and spirv-cross (both come with the Vulkan SDK); spirv-opt, if found,
makes the code smaller.

The passes are built in one permutation: colour after tonemapping (not HDR), motion vectors at
the render size and without the camera jitter, depth 0 near and 1 far, no FSR sharpening (the
renderer's own RCAS does that), no 16-bit maths and no wave operations (SPD uses shared memory
instead), so that any Vulkan 1.3 GPU can run them.
"""
import json
import os
import shutil
import struct
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
FOLDER = os.path.join(ROOT, "src", "gfx", "vulkan", "fsr3")
PASSES = ("prepare_inputs", "luma_pyramid", "shading_change_pyramid", "shading_change", "prepare_reactivity",
          "luma_instability", "accumulate")
DEFINES = (
    "FFX_GPU=1", "FFX_GLSL=1", "FFX_HALF=0", "FFX_SPD_NO_WAVE_OPERATIONS=1",
    "FFX_FSR3UPSCALER_OPTION_UPSAMPLE_SAMPLERS_USE_DATA_HALF=0",
    "FFX_FSR3UPSCALER_OPTION_ACCUMULATE_SAMPLERS_USE_DATA_HALF=0",
    "FFX_FSR3UPSCALER_OPTION_REPROJECT_SAMPLERS_USE_DATA_HALF=0",
    "FFX_FSR3UPSCALER_OPTION_POSTPROCESSLOCKSTATUS_SAMPLERS_USE_DATA_HALF=0",
    "FFX_FSR3UPSCALER_OPTION_UPSAMPLE_USE_LANCZOS_TYPE=2",
    "FFX_FSR3UPSCALER_OPTION_REPROJECT_USE_LANCZOS_TYPE=0",
    "FFX_FSR3UPSCALER_OPTION_HDR_COLOR_INPUT=0",
    "FFX_FSR3UPSCALER_OPTION_LOW_RESOLUTION_MOTION_VECTORS=1",
    "FFX_FSR3UPSCALER_OPTION_JITTERED_MOTION_VECTORS=0",
    "FFX_FSR3UPSCALER_OPTION_INVERTED_DEPTH=0",
    "FFX_FSR3UPSCALER_OPTION_APPLY_SHARPENING=0",
)
# Binding kinds, as vk_fsr3.cpp reads them.
SAMPLED, STORAGE, UNIFORM, POINT_SAMPLER, LINEAR_SAMPLER = range(5)


def tool(name, given=None):
    found = given or shutil.which(name)
    if not found:
        sys.exit("%s not found (it comes with the Vulkan SDK)" % name)
    return found


def reflect(spirv_cross, spv):
    data = json.loads(subprocess.run([spirv_cross, spv, "--reflect"], check=True, capture_output=True, text=True).stdout)
    out = []
    for kind, key in ((SAMPLED, "separate_images"), (STORAGE, "images"), (UNIFORM, "ubos"), (None, "separate_samplers")):
        for r in data.get(key, []):
            k = kind
            if k is None:
                k = POINT_SAMPLER if "Point" in r["name"] else LINEAR_SAMPLER
            out.append((r["binding"], k, r["name"]))
    group = data["entryPoints"][0]["workgroup_size"]
    return sorted(out), group


def main():
    glslang = tool("glslangValidator", sys.argv[1] if len(sys.argv) > 1 else None)
    spirv_cross = tool("spirv-cross")
    spirv_opt = shutil.which("spirv-opt")
    out = ["// Made by tools/fsr3_shaders.py from the shaders in this folder; do not edit.\n",
           "// AMD FidelityFX SDK 1.1.4 FSR 3.1 upscaler passes (MIT, LICENSE-FidelityFX-SDK.txt) and inputs.comp.\n"]
    table = []
    with tempfile.TemporaryDirectory() as temp:
        jobs = [("inputs", os.path.join(FOLDER, "inputs.comp"))]
        jobs += [(p, os.path.join(FOLDER, "passes", "ffx_fsr3upscaler_%s_pass.glsl" % p)) for p in PASSES]
        for name, source in jobs:
            spv = os.path.join(temp, name + ".spv")
            cmd = [glslang, "-V", "--target-env", "vulkan1.1", "-S", "comp", source, "-o", spv,
                   "-I" + os.path.join(FOLDER, "ffx"), "-I" + os.path.join(FOLDER, "ffx", "fsr3upscaler")]
            cmd += ["-D" + d for d in DEFINES]
            subprocess.run(cmd, check=True, stdout=subprocess.DEVNULL)
            bindings, group = reflect(spirv_cross, spv)
            if spirv_opt:
                small = os.path.join(temp, name + ".opt.spv")
                subprocess.run([spirv_opt, "-O", "--strip-debug", spv, "-o", small], check=True)
                spv = small
            data = open(spv, "rb").read()
            words = struct.unpack("<%dI" % (len(data) // 4), data)
            symbol = "kFsr3" + "".join(part.capitalize() for part in name.split("_"))
            out.append("static const uint32_t %sSpirv[] = {\n" % symbol)
            for i in range(0, len(words), 8):
                out.append("    " + ", ".join("0x%08x" % w for w in words[i:i + 8]) + ",\n")
            out.append("};\n")
            out.append("static const Fsr3Binding %sBindings[] = {\n" % symbol)
            for binding, kind, bname in bindings:
                out.append('    {%d, %d, "%s"},\n' % (binding, kind, bname))
            out.append("};\n")
            table.append('    {"%s", %sSpirv, sizeof %sSpirv, %sBindings, %d, {%d, %d, %d}},\n'
                         % (name, symbol, symbol, symbol, len(bindings), group[0], group[1], group[2]))
    out.append("static const Fsr3Program kFsr3Programs[] = {\n")
    out += table
    out.append("};\n")
    with open(os.path.join(FOLDER, "fsr3_spirv.inc"), "w", newline="\n") as f:
        f.writelines(out)


if __name__ == "__main__":
    main()
