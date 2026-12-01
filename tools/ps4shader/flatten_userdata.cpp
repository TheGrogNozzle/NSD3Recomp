// SPDX-FileCopyrightText: Copyright 2024-2026 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Portable FlattenExtendedUserdataPass, adapted for NSD3Recomp's PS4 shader translator.
// The analysis is shadPS4's own (flatten_extended_userdata_pass.cpp at 8317cf44); the x86
// code generator (xbyak) is replaced by an SrtProgram that records the same pointer walk as
// data and is interpreted. Changes from upstream are the GenerateSrtProgram part only.

#include <algorithm>
#include <cstring>
#include <queue>
#include <unordered_map>
#include <boost/container/flat_map.hpp>
#include "common/assert.h"
#include "common/logging/log.h"
#include "shader_recompiler/info.h"
#include "shader_recompiler/ir/ir_emitter.h"
#include "shader_recompiler/ir/opcodes.h"
#include "shader_recompiler/ir/passes/ir_passes.h"
#include "shader_recompiler/ir/passes/srt.h"
#include "shader_recompiler/ir/program.h"
#include "shader_recompiler/ir/reg.h"
#include "shader_recompiler/ir/srt_gvn_table.h"
#include "shader_recompiler/ir/value.h"
#include "srt_program.h"

namespace Ps4Shader {

static thread_local SrtProgram g_last_program;

const SrtProgram& LastSrtProgram() {
    return g_last_program;
}

uint32_t SrtProgram::Eval(int32_t n, const uint32_t* flat) const {
    const SrtNode& e = nodes[n];
    const auto A = [&] { return Eval(e.a, flat); };
    const auto B = [&] { return Eval(e.b, flat); };
    switch (e.kind) {
    case SrtNode::Kind::Imm: return e.imm;
    case SrtNode::Kind::UserData: return flat[e.imm];
    case SrtNode::Kind::Flat: return flat[e.imm];
    case SrtNode::Kind::Add: return A() + B();
    case SrtNode::Kind::Sub: return A() - B();
    case SrtNode::Kind::Mul: return A() * B();
    case SrtNode::Kind::Shl: return A() << (B() & 31);
    case SrtNode::Kind::Shr: return A() >> (B() & 31);
    case SrtNode::Kind::And: return A() & B();
    case SrtNode::Kind::Or: return A() | B();
    case SrtNode::Kind::Xor: return A() ^ B();
    case SrtNode::Kind::Not: return ~A();
    case SrtNode::Kind::UMin: return std::min(A(), B());
    case SrtNode::Kind::UMax: return std::max(A(), B());
    case SrtNode::Kind::Bfe: {
        const uint32_t count = Eval(e.c, flat);
        const uint32_t v = A() >> (B() & 31);
        return count >= 32 ? v : v & ((1u << count) - 1);
    }
    }
    return 0;
}

void SrtProgram::Run(const uint32_t* user_data, uint32_t* flat) const {
    std::vector<const uint32_t*> stack;
    const uint32_t* base = user_data;
    // A null pointer reads as zero, as upstream's fault handler arranges.
    const auto load = [&](uint32_t off_dw) -> uint32_t { return base ? base[off_dw] : 0; };
    for (const SrtStep& s : steps) {
        switch (s.op) {
        case SrtStep::Op::Push: {
            const uint32_t off = Eval(s.expr, flat);
            uint64_t p = 0;
            if (base) {
                std::memcpy(&p, base + off, sizeof(p));
            }
            stack.push_back(base);
            base = reinterpret_cast<const uint32_t*>(p & 0xFFFFFFFFFFFFULL);
            break;
        }
        case SrtStep::Op::Copy:
            flat[s.dst] = load(Eval(s.expr, flat));
            break;
        case SrtStep::Op::Pop:
            base = stack.back();
            stack.pop_back();
            break;
        }
    }
}

// PS4_SYSV_ABI, as PFN_SrtWalker is: on Windows that is not the default calling convention.
static void PS4_SYSV_ABI RunLast(const u32* user_data, u32* flat) {
    g_last_program.Run(user_data, flat);
}

} // namespace Ps4Shader

namespace Shader {

PFN_SrtWalker RegisterWalkerCode(const u8*, size_t) {
    UNREACHABLE_MSG("Saved x86 SRT walkers are not used by the PS4 shader translator");
}

} // namespace Shader

namespace {

using namespace Shader;

struct PassInfo {
    struct PointerListCompare {
        bool operator()(const IR::Value& a, const IR::Value& b) const {
            // Keep order with the following criteria:
            // 1. If immediate, sort by immediate value
            // 2. If not immediate, sort by instruction order
            // 3. Immediates come first, then instructions
            if (a.IsImmediate() && b.IsImmediate()) {
                return a.U32() < b.U32();
            } else if (!a.IsImmediate() && !b.IsImmediate()) {
                auto a_inst = a.Inst();
                auto b_inst = b.Inst();
                auto a_block = a_inst->GetParent();
                auto b_block = b_inst->GetParent();
                if (a_block != b_block) {
                    return a_block < b_block; // Sort by block address
                }

                auto it = a_block->Instructions().iterator_to(*a_inst);
                auto end = a_block->Instructions().end();
                for (; it != end; ++it) {
                    if (&*it == b_inst) {
                        return true;
                    }
                }
                return false;
            } else {
                return a.IsImmediate(); // Immediates come first
            }
        }
    };

    // map offset to inst
    using PtrUserList =
        boost::container::flat_map<IR::Value, Shader::IR::Inst*, PointerListCompare>;

    Optimization::SrtGvnTable gvn_table;
    // keys are GetUserData, ReadConst or ReadConstBuffer instructions that are used as pointers
    std::unordered_map<IR::Inst*, PtrUserList> pointer_uses;
    // GetUserData instructions corresponding to sgpr_base of SRT roots
    boost::container::small_flat_map<IR::ScalarReg, IR::Inst*, 1> srt_roots;

    // pick a single inst for a given value number
    std::unordered_map<u32, IR::Inst*> vn_to_inst;

    // Bumped during codegen to assign offsets to readconsts
    u16 dst_off_dw;

    PtrUserList* GetUsesAsPointer(IR::Inst* inst) {
        auto it = pointer_uses.find(inst);
        if (it != pointer_uses.end()) {
            return &it->second;
        }
        return nullptr;
    }

    // Return a single instruction that this instruction is identical to, according
    // to value number
    // The "original" is arbitrary. Here it's the first instruction found for a given value number
    IR::Inst* DeduplicateInstruction(IR::Inst* inst) {
        auto it = vn_to_inst.try_emplace(gvn_table.GetValueNumber(inst), inst);
        return it.first->second;
    }
};
} // namespace

namespace Shader::Optimization {

namespace {

static inline u16 GetFlatbufOffset(const IR::Inst* inst) {
    if (inst->GetOpcode() == IR::Opcode::ReadConstBuffer) {
        auto inst_info = inst->Flags<IR::BufferInstInfo>();
        return inst_info.flatbuf_off_dw;
    }
    if (inst->GetOpcode() == IR::Opcode::ReadConst) {
        return inst->Flags<u16>();
    }
    UNREACHABLE_MSG("Instruction not supported");
}

static inline void SetFlatbufOffset(IR::Inst* inst, u16 offset) {
    if (inst->GetOpcode() == IR::Opcode::ReadConstBuffer) {
        auto inst_info = inst->Flags<IR::BufferInstInfo>();
        inst_info.flatbuf_off_dw.Assign(offset);
        inst->SetFlags(inst_info);
        return;
    }
    if (inst->GetOpcode() == IR::Opcode::ReadConst) {
        inst->SetFlags(offset);
        return;
    }
    UNREACHABLE_MSG("Instruction not supported");
}

static bool IsAllowedOffsetInstruction(const IR::Inst* inst) {
    switch (inst->GetOpcode()) {
    case IR::Opcode::GetUserData:
    case IR::Opcode::ReadConst:
    case IR::Opcode::ReadConstBuffer:
    case IR::Opcode::IAdd32:
    case IR::Opcode::ISub32:
    case IR::Opcode::IMul32:
    case IR::Opcode::ShiftLeftLogical32:
    case IR::Opcode::ShiftRightLogical32:
    case IR::Opcode::BitwiseAnd32:
    case IR::Opcode::BitwiseOr32:
    case IR::Opcode::BitwiseXor32:
    case IR::Opcode::BitwiseNot32:
    case IR::Opcode::UMin32:
    case IR::Opcode::UMax32:
    case IR::Opcode::BitFieldUExtract:
        return true;
    default:
        return false;
    }
}

using Ps4Shader::SrtNode;
using Ps4Shader::SrtProgram;
using Ps4Shader::SrtStep;

static s32 AddNode(SrtProgram& p, SrtNode n) {
    p.nodes.push_back(n);
    return static_cast<s32>(p.nodes.size() - 1);
}

// Upstream's ComputeOffset, building an expression instead of x86 code. -1 on failure.
static s32 ComputeOffset(SrtProgram& p, PassInfo& pass_info, const IR::Value& off_dw) {
    if (off_dw.IsImmediate()) {
        return AddNode(p, {SrtNode::Kind::Imm, off_dw.U32()});
    }
    auto inst = off_dw.Inst();
    const auto binary = [&](SrtNode::Kind kind) -> s32 {
        const s32 a = ComputeOffset(p, pass_info, inst->Arg(0));
        const s32 b = a < 0 ? -1 : ComputeOffset(p, pass_info, inst->Arg(1));
        return b < 0 ? -1 : AddNode(p, {kind, 0, a, b});
    };
    switch (inst->GetOpcode()) {
    case IR::Opcode::GetUserData:
        return AddNode(p, {SrtNode::Kind::UserData,
                           static_cast<u32>(inst->Arg(0).ScalarReg())});
    case IR::Opcode::ReadConst:
    case IR::Opcode::ReadConstBuffer:
        if (u16 offset = GetFlatbufOffset(pass_info.DeduplicateInstruction(inst)); offset != 0) {
            return AddNode(p, {SrtNode::Kind::Flat, offset});
        }
        return -1;
    case IR::Opcode::IAdd32: return binary(SrtNode::Kind::Add);
    case IR::Opcode::ISub32: return binary(SrtNode::Kind::Sub);
    case IR::Opcode::IMul32: return binary(SrtNode::Kind::Mul);
    case IR::Opcode::ShiftLeftLogical32: return binary(SrtNode::Kind::Shl);
    case IR::Opcode::ShiftRightLogical32: return binary(SrtNode::Kind::Shr);
    case IR::Opcode::BitwiseAnd32: return binary(SrtNode::Kind::And);
    case IR::Opcode::BitwiseOr32: return binary(SrtNode::Kind::Or);
    case IR::Opcode::BitwiseXor32: return binary(SrtNode::Kind::Xor);
    case IR::Opcode::UMin32: return binary(SrtNode::Kind::UMin);
    case IR::Opcode::UMax32: return binary(SrtNode::Kind::UMax);
    case IR::Opcode::BitwiseNot32: {
        const s32 a = ComputeOffset(p, pass_info, inst->Arg(0));
        return a < 0 ? -1 : AddNode(p, {SrtNode::Kind::Not, 0, a});
    }
    case IR::Opcode::BitFieldUExtract: {
        const s32 a = ComputeOffset(p, pass_info, inst->Arg(0));
        const s32 b = a < 0 ? -1 : ComputeOffset(p, pass_info, inst->Arg(1));
        const s32 c = b < 0 ? -1 : ComputeOffset(p, pass_info, inst->Arg(2));
        return c < 0 ? -1 : AddNode(p, {SrtNode::Kind::Bfe, 0, a, b, c});
    }
    default:
        LOG_ERROR(Render_Recompiler, "Unexpected instruction for offset computation, {}",
                  magic_enum::enum_name(inst->GetOpcode()));
        return -1;
    }
}

static void VisitPointer(const IR::Value& off_dw, IR::Inst* subtree, PassInfo& pass_info,
                         SrtProgram& p) {
    if (subtree->GetOpcode() == IR::Opcode::ReadConst && subtree->Flags<u16>() == 0 ||
        subtree->GetOpcode() == IR::Opcode::ReadConstBuffer &&
            subtree->Flags<IR::BufferInstInfo>().flatbuf_off_dw == 0) {
        return;
    }

    const s32 ptr_off = ComputeOffset(p, pass_info, off_dw);
    if (ptr_off < 0) {
        LOG_ERROR(Render_Recompiler, "Failed to compute offset for SRT walker");
        return;
    }
    p.steps.push_back({SrtStep::Op::Push, ptr_off, 0});
    PassInfo::PtrUserList* use_list = pass_info.GetUsesAsPointer(subtree);
    ASSERT(use_list);

    // First copy all the src data from this tree level, so data contiguous in the guest SRT
    // is contiguous in the flattened buffer.
    for (auto [src_off_dw, use] : *use_list) {
        const s32 src = ComputeOffset(p, pass_info, src_off_dw);
        if (src < 0) {
            LOG_ERROR(Render_Recompiler, "Failed to compute offset for SRT walker");
            continue;
        }
        p.steps.push_back({SrtStep::Op::Copy, src, pass_info.dst_off_dw});
        SetFlatbufOffset(use, pass_info.dst_off_dw);
        pass_info.dst_off_dw++;
    }

    // Then visit any children used as pointers
    for (const auto [src_off_dw, use] : *use_list) {
        if (pass_info.GetUsesAsPointer(use)) {
            VisitPointer(src_off_dw, use, pass_info, p);
        }
    }

    p.steps.push_back({SrtStep::Op::Pop, -1, 0});
}

static void GenerateSrtProgram(Info& info, PassInfo& pass_info) {
    SrtProgram& p = Ps4Shader::g_last_program;
    p = {};
    info.srt_info.walker_func = nullptr;
    if (pass_info.srt_roots.empty()) {
        return;
    }

    pass_info.dst_off_dw = NUM_USER_DATA_REGS;
    ASSERT(pass_info.dst_off_dw == info.srt_info.flattened_bufsize_dw);

    for (const auto& [sgpr_base, root] : pass_info.srt_roots) {
        VisitPointer(IR::Value(static_cast<u32>(sgpr_base)), root, pass_info, p);
    }

    info.srt_info.walker_func = &Ps4Shader::RunLast;
    info.srt_info.walker_func_size = 0;
    info.srt_info.flattened_bufsize_dw = pass_info.dst_off_dw;
    p.flat_size_dw = pass_info.dst_off_dw;
}

static bool IsReadConstSource(const IR::Value base) {
    auto* inst = base.TryInst();
    if (!inst) {
        return false;
    }
    return inst->GetOpcode() == IR::Opcode::GetUserData ||
           inst->GetOpcode() == IR::Opcode::ReadConst ||
           inst->GetOpcode() == IR::Opcode::ReadConstBuffer;
}

void SimplifyReadConstAddressAdd(IR::Inst& inst) {
    // This handles the following pattern by combining the addition with the offset
    // s_add_u32    s12, s2, <offset>
    // s_addc_u32   s13, s3, 0
    // s_load_dword s16, s[12:13], 0x0

    if (inst.GetOpcode() != IR::Opcode::ReadConst) {
        return;
    }
    IR::Inst* addr = inst.Arg(0).Inst();
    IR::Inst* hi = addr->Arg(1).TryInst();
    IR::Inst* lo = addr->Arg(0).TryInst();
    if (!hi || !lo) {
        return;
    }

    if (lo->GetOpcode() != IR::Opcode::IAdd32 || hi->GetOpcode() != IR::Opcode::IAdd32) {
        return;
    }

    IR::Value add_offset;
    IR::Value base;
    if (base = lo->Arg(0); IsReadConstSource(base)) {
        add_offset = lo->Arg(1);
    } else if (base = lo->Arg(1); IsReadConstSource(base)) {
        add_offset = lo->Arg(0);
    } else {
        return;
    }

    IR::Inst* sel = hi->Arg(1).TryInst();
    if (!sel || sel->GetOpcode() != IR::Opcode::SelectU32) {
        return;
    }

    IR::Value sel_true = sel->Arg(1);
    IR::Value sel_false = sel->Arg(2);
    if (!sel_true.IsImmediate() || !sel_false.IsImmediate() || sel_true.U32() != 1 ||
        sel_false.U32() != 0) {
        return;
    }

    addr->SetArg(0, base);
    addr->SetArg(1, hi->Arg(0));
    for (auto [user, operand] : addr->Uses()) {
        ASSERT(user->GetOpcode() == IR::Opcode::ReadConst && operand == 0);
        IR::IREmitter ir{*user->GetParent(), IR::Block::InstructionList::s_iterator_to(*user)};
        IR::U32 offset = IR::U32{user->Arg(1)};
        IR::U32 dw_add_offset =
            add_offset.IsImmediate()
                ? ir.Imm32(add_offset.U32() >> 2u)
                : IR::U32{ir.ShiftRightLogical(IR::U32{add_offset}, ir.Imm32(2u))};
        if (offset.IsImmediate() && dw_add_offset.IsImmediate()) {
            user->SetArg(1, ir.Imm32(offset.U32() + dw_add_offset.U32()));
        } else {
            user->SetArg(1, ir.IAdd(offset, dw_add_offset));
        }
    }
}

} // Anonymous namespace

void FlattenExtendedUserdataPass(IR::Program& program) {
    auto& post_order = program.post_order_blocks;
    PassInfo pass_info;

    // traverse at end and assign offsets to duplicate readconsts, using
    // vn_to_inst as the source
    boost::container::small_vector<IR::Inst*, 32> all_readconsts, visited;
    std::queue<IR::Inst*> queue;

    for (auto it = post_order.rbegin(); it != post_order.rend(); it++) {
        IR::Block* block{*it};
        for (IR::Inst& inst : *block) {
            if (inst.GetOpcode() != IR::Opcode::ReadConst &&
                inst.GetOpcode() != IR::Opcode::ReadConstBuffer) {
                continue;
            }

            if (inst.GetOpcode() == IR::Opcode::ReadConstBuffer) {
                // Only flatten ReadConstBuffer if it was marked as a sharp source in the
                // resource discovery pass
                auto inst_info = inst.Flags<IR::BufferInstInfo>();
                if (!inst_info.sharp_source) {
                    continue;
                }
            }

            SimplifyReadConstAddressAdd(inst);

            all_readconsts.push_back(&inst);

            auto offset = inst.Arg(1);
            if (offset.IsImmediate()) {
                continue;
            }

            queue.push(offset.Inst());
            while (!queue.empty()) {
                IR::Inst* inst{queue.front()};
                queue.pop();

                if (inst->GetOpcode() == IR::Opcode::ReadConstBuffer) {
                    auto buffer_inst_info = inst->Flags<IR::BufferInstInfo>();
                    if (!buffer_inst_info.sharp_source.Value()) {
                        all_readconsts.push_back(inst);
                        auto offset = inst->Arg(1);
                        if (!offset.IsImmediate()) {
                            auto arg_inst = offset.Inst();
                            if (std::ranges::find(visited, arg_inst) == visited.end()) {
                                visited.push_back(arg_inst);
                                queue.push(arg_inst);
                            }
                        }
                    }
                    continue;
                }
                if (inst->GetOpcode() == IR::Opcode::GetUserData ||
                    inst->GetOpcode() == IR::Opcode::ReadConst ||
                    !IsAllowedOffsetInstruction(inst)) {
                    continue;
                }
                for (size_t arg = inst->NumArgs(); arg--;) {
                    const IR::Value arg_value = inst->Arg(arg);
                    if (arg_value.IsImmediate()) {
                        continue;
                    }
                    IR::Inst* arg_inst = arg_value.Inst();
                    if (std::ranges::find(visited, arg_inst) == visited.end()) {
                        visited.push_back(arg_inst);
                        queue.push(arg_inst);
                    }
                }
            }
        }
    }

    for (auto inst : all_readconsts) {
        if (pass_info.DeduplicateInstruction(inst) != inst) {
            // This is a duplicate of a readconst we've already visited
            continue;
        }

        IR::Inst* base = inst->Arg(0).Inst();
        if (auto* inst = base->Arg(0).TryInst();
            inst && inst->GetOpcode() == IR::Opcode::ReadFirstLane) {
            continue;
        }
        ASSERT_MSG(IsReadConstSource(base->Arg(0)), "ReadConst base low not from constant memory");
        ASSERT_MSG(IsReadConstSource(base->Arg(1)), "ReadConst base high not from constant memory");

        IR::Inst* ptr_lo = base->Arg(0).Inst();
        ptr_lo = pass_info.DeduplicateInstruction(ptr_lo);

        auto ptr_uses_kv = pass_info.pointer_uses.try_emplace(ptr_lo, PassInfo::PtrUserList{});
        PassInfo::PtrUserList& user_list = ptr_uses_kv.first->second;

        user_list[inst->Arg(1)] = inst;

        if (ptr_lo->GetOpcode() == IR::Opcode::GetUserData) {
            IR::ScalarReg ud_reg = ptr_lo->Arg(0).ScalarReg();
            pass_info.srt_roots[ud_reg] = ptr_lo;
        }
    }

    GenerateSrtProgram(program.info, pass_info);

    // Assign offsets to duplicate readconsts
    for (IR::Inst* readconst : all_readconsts) {
        ASSERT(pass_info.vn_to_inst.contains(pass_info.gvn_table.GetValueNumber(readconst)));
        IR::Inst* original = pass_info.DeduplicateInstruction(readconst);
        SetFlatbufOffset(readconst, GetFlatbufOffset(original));
    }

    program.info.RefreshFlatBuf();
}

} // namespace Shader::Optimization
