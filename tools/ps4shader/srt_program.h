// SPDX-License-Identifier: GPL-3.0-or-later
// Reads through user-data pointers (Gnm "extended user data" and resource tables), recorded as
// data. shadPS4 compiles the same walk to x86 code; this form runs anywhere and can be saved
// with the translated shader so the renderer fills the flattened buffer the same way.
#pragma once

#include <cstdint>
#include <vector>

namespace Ps4Shader {

struct SrtNode {
    enum class Kind : uint8_t {
        Imm, UserData, Flat, Add, Sub, Mul, Shl, Shr, And, Or, Xor, Not, UMin, UMax, Bfe
    };
    Kind kind;
    uint32_t imm; // Imm: the value; UserData: the register; Flat: the dword in the flat buffer
    int32_t a = -1, b = -1, c = -1;
};

struct SrtStep {
    enum class Op : uint8_t {
        Push, // base = 48-bit pointer at base[expr] (dwords); the previous base is saved
        Copy, // flat[dst] = base[expr]
        Pop,  // restore the saved base
    };
    Op op;
    int32_t expr; // node index giving a dword offset
    uint16_t dst;
};

struct SrtProgram {
    std::vector<SrtNode> nodes;
    std::vector<SrtStep> steps;
    uint32_t flat_size_dw = 16;

    uint32_t Eval(int32_t n, const uint32_t* flat) const;
    // Fills flat[16..flat_size_dw) from the guest memory the user data points at.
    void Run(const uint32_t* user_data, uint32_t* flat) const;
};

// The program made by the most recent FlattenExtendedUserdataPass on this thread.
const SrtProgram& LastSrtProgram();

} // namespace Ps4Shader
