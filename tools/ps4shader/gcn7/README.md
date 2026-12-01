# GCN7 disassembler for Diablo III on base PS4

Run `gcn7.py` with Python 3.8+ and keep `opcodes.tsv` beside it. Extracted shaders and raw instruction streams use the Python standard library. Reading an installed dump by asset name also uses the existing NSD3Recomp PS4 pack resolver and its NumPy dependency.

## Read a shader from the user's PS4 dump

From the NSD3Recomp checkout, with `/path/to/PS4` the folder holding your PS4 base game and
update (the one `tools/ps4/ps4pack.py --ps4` takes):

```sh
python3 -B tools/ps4shader/gcn7/gcn7.py --ps4-root /path/to/PS4 \
  --pass 0 --stage vs 2d_prims.shd
python3 -B tools/ps4shader/gcn7/gcn7.py --ps4-root /path/to/PS4 \
  --stage ps actor2_opaque_bump_gloss_edgeglow.shd
```

Use `--checkout /path/to/NSD3Recomp` from another working directory. Base archives, update replacements and patches resolve through the checkout's `ps4pack.game_folders()/game_files()`. The tool prints to stdout and reads the shader in memory.

## Read a file

```sh
python3 -B tools/ps4shader/gcn7/gcn7.py /path/to/extracted/2d_prims.shd
python3 -B tools/ps4shader/gcn7/gcn7.py --raw --offset 0x84 --length 0xa0 /path/to/ui-vertex-stage.bin
python3 -B tools/ps4shader/gcn7/test_gcn7.py
```

The second example uses the wrapped vertex-stage offsets from the tested UI quad. For raw machine code starting at byte zero, omit the offset. Supply an exact length when the file also contains metadata. A full .shd includes its 16-byte SNO header. Omitting pass and stage filters prints every nonempty vertex and pixel stage in pass-table order.

## Reading a listing

The columns are input-file byte offset, stage-relative byte offset, little-endian instruction dword(s) shown as integers, mnemonic and operands. Direct branch destinations use the first column's address space. Scalar memory instructions show the encoded offset; immediate/literal scalar-buffer offsets for the tested PS4 binaries are in dwords. Vector memory and image instructions label the starting address/data register and descriptor range. Runtime descriptor contents and resource names come from the material and draw state. Encoded controls such as image component mask, export compression, wait counters and VOP3 source negation/absolute value are displayed.

The .shd reader follows the definition's pass count at body +0x14, console blob range at +0x28 and the 16-byte per-pass table. Within each declared stage it validates the aligned prologue's relative reference to the OrbShdr trailer and uses the trailer's 24-bit machine-code length. This retains code following an early end-program and excludes later metadata. A malformed range, unknown encoding/opcode or truncated literal produces an offset-bearing diagnostic when the PC is known and a nonzero exit status.

## Validation and scope

The resolved local Diablo III 2.7.7 corpus contained 1,551 shared shader definitions, 3,762 declared stages (1,881 VS and 1,881 PS), 594,548 instructions and 114 distinct encoding/opcode pairs. Every stage decoded to its declared extent and ended in s_endpgm. The separately compiled, pinned shadPS4 decoder consumed exactly the same byte length for all 594,548 instructions. The UI quad measured 32 VS and 18 PS instructions. The skinned opaque actor measured 457 VS and 148 PS instructions. Earlier signature-only scanning included ten additional marker matches outside validated stage starts; the pass-table count supersedes that scan.

The automated reference comparison checks instruction boundaries. Operand spelling was checked separately on selected scalar/vector operations, buffer loads, branches, image sampling, exports and wait counters. Only the tested base-PS4 profile has corpus validation. Some wider ISA instructions share register fields with opcode-specific meanings, and memory operands show encoded starting registers. This is a diagnostic listing, with no assembler round-trip guarantee. PS4 Pro/Neo extensions, emulator execution and source-level decompilation are outside the scope.

## Sources and licensing

The Python disassembler and generator are GPL-3.0-or-later. The distributed opcode/arity table is adapted from two shadPS4 files at 8317cf44e0ac0a8f2bcde36f369ede568a1bc5a1, both GPL-2.0-or-later, copyright 2024 shadPS4 Emulator Project. The table carries the notice. GPL-2.0-or-later.txt is beside it; the GPL-3.0 text is the repository's LICENSE. No emulator runtime or third-party submodule is required. To regenerate the table with an existing checkout, run `python3 make_tables.py /path/to/shadPS4`. The wrapper interpretation follows the published BinaryInfo layout. The generation-specific ISA reference is AMD's Sea Islands guide. [Opcode definitions](https://github.com/shadps4-emu/shadPS4/blob/8317cf44e0ac0a8f2bcde36f369ede568a1bc5a1/src/shader_recompiler/frontend/opcodes.h) · [Instruction format table](https://github.com/shadps4-emu/shadPS4/blob/8317cf44e0ac0a8f2bcde36f369ede568a1bc5a1/src/shader_recompiler/frontend/format.cpp) · [BinaryInfo](https://github.com/shadps4-emu/shadPS4/blob/8317cf44e0ac0a8f2bcde36f369ede568a1bc5a1/src/video_core/amdgpu/regs_shader.h) · [AMD Sea Islands ISA](https://docs.amd.com/v/u/en-US/sea-islands-instruction-set-architecture_0)
