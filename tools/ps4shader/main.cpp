// SPDX-License-Identifier: GPL-3.0-or-later
// PS4 shader translator: Gnm programs (from extract.py) to SPIR-V with shadPS4's recompiler,
// then to Metal Shading Language with SPIRV-Cross.
//
//   ps4shader OUT_DIR FILE.gnm...
//
// Each FILE.gnm comes with FILE.plan (prepare.py), which says where each of the program's
// PS4 slots goes in the Switch renderer's layout; FILE is the Switch shader's hash, so
// OUT_DIR/FILE.metal is found by the renderer in place of the Switch translation.
//
// The translator reads descriptors while it works, so stand-in ones are built: textures of
// the type the plan gives, float4 constant buffers, and a fetch shader written from the
// program's vertex inputs. Each stand-in carries its Gnm slot number, so the resources the
// translator finds can be traced back to slots and bound where the plan says.
// Writes OUT_DIR/<name>.metal (and <name>.srt, the pointer walk, if any) for the Metal renderer,
// and OUT_DIR/<name>.spv with OUT_DIR/<name>.vk for the Vulkan one (see VulkanOutput), and
// prints one line per program: "ok NAME" or "fail NAME: reason".

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <vector>
#ifndef _WIN32
#include <sys/wait.h>
#include <unistd.h>
#endif

#include "shader_recompiler/backend/bindings.h"
#include "shader_recompiler/backend/spirv/emit_spirv.h"
#include "shader_recompiler/info.h"
#include "shader_recompiler/params.h"
#include "shader_recompiler/profile.h"
#include "shader_recompiler/recompiler.h"
#include "shader_recompiler/runtime_info.h"
#include "srt_program.h"
#include "video_core/amdgpu/regs_primitive.h"
#include "video_core/amdgpu/regs_shader.h"
#include "video_core/amdgpu/resource.h"

#include "spirv_msl.hpp"

namespace fs = std::filesystem;

namespace {

enum Usage : u8 {
    ImmResource = 0x00,
    ImmSampler = 0x01,
    ImmConstBuffer = 0x02,
    ImmVertexBuffer = 0x03,
    SubPtrFetchShader = 0x12,
    PtrResourceTable = 0x13,
    PtrSamplerTable = 0x15,
    PtrConstBufferTable = 0x16,
    PtrVertexBufferTable = 0x17,
    PtrExtendedUserData = 0x1b,
};

struct Slot {
    u8 type, api, reg, flags;
};

struct VsInput {
    u8 semantic, vgpr, size, pad;
};

struct Program {
    std::string name;
    bool pixel;
    std::vector<u32> code;
    u32 rsrc1, rsrc2;
    // vertex
    u32 vs_out_config, pos_format, pa_cl_vs_out_cntl;
    std::vector<VsInput> inputs;
    // pixel
    u32 z_format, col_format, ps_input_ena, ps_input_addr, ps_in_control, db_shader_control;
    std::vector<Slot> slots;
    u64 hash;
    // plan
    std::map<u32, u32> cb, samp;                  // PS4 slot -> Metal index
    std::map<u32, std::pair<u32, u32>> tex;       // PS4 slot -> (Metal index, dimension)
    std::vector<std::pair<u32, bool>> in;         // vertex input -> (location, unsigned)
    std::vector<u32> param;                       // pixel input -> vertex output
    std::vector<u32> lights;                      // Metal indices of CBLights, in the PS4 layout
    std::vector<std::pair<u32, std::string>> stubs;  // stand-in texture units and their kind
    size_t end;                                   // the end of the program's footer, from the code's start
    std::vector<u8> data;                         // the bytes after it (plan "data")
};

std::string ReadPlan(const fs::path& path, Program& p) {
    std::ifstream f(path);
    if (!f) {
        return "no plan";
    }
    std::string line;
    while (std::getline(f, line)) {
        std::istringstream in(line);
        std::string what;
        in >> what;
        u32 a = 0, b = 0, c = 0;
        if (what == "cb" && in >> a >> b) {
            p.cb[a] = b;
            std::string kind;
            if (in >> kind && kind == "lights") {
                p.lights.push_back(b);
            }
        } else if (what == "samp" && in >> a >> b) {
            p.samp[a] = b;
        } else if (what == "tex" && in >> a >> b >> c) {
            p.tex[a] = {b, c};
        } else if (what == "in" && in >> a >> b) {
            std::string type;
            in >> type;
            p.in.resize(std::max<size_t>(p.in.size(), a + 1));
            p.in[a] = {b, type == "uint"};
        } else if (what == "stub" && in >> a) {
            std::string kind;
            in >> kind;
            p.stubs.emplace_back(a, kind);
        } else if (what == "data") {
            std::string hex;
            in >> hex;
            for (size_t i = 0; i + 1 < hex.size(); i += 2) {
                p.data.push_back(u8(std::stoul(hex.substr(i, 2), nullptr, 16)));
            }
        } else if (what == "param" && in >> a >> b) {
            p.param.resize(std::max<size_t>(p.param.size(), a + 1));
            p.param[a] = b;
        }
    }
    return {};
}

u32 Word(const std::vector<u8>& b, size_t at) {
    u32 v;
    std::memcpy(&v, b.data() + at, 4);
    return v;
}

std::string Parse(const fs::path& path, Program& p) {
    std::ifstream f(path, std::ios::binary);
    std::vector<u8> b((std::istreambuf_iterator<char>(f)), {});
    if (b.size() < 0x80 || std::memcmp(b.data(), "Shdr", 4) != 0) {
        return "not a Gnm program";
    }
    const size_t k = b.size() - 0x20;
    if (std::memcmp(b.data() + k, "OrbShdr", 7) != 0) {
        return "no OrbShdr footer";
    }
    p.name = path.stem().string();
    p.pixel = b[8] == 2;
    const u32 length = Word(b, k + 8) >> 8;
    const u8 chunk_base = b[k + 12], nslots = b[k + 13];
    p.hash = u64(Word(b, k + 16)) | u64(Word(b, k + 20)) << 32;
    const size_t s0 = k - chunk_base * 4 - nslots * 4;
    for (u32 i = 0; i < nslots; i++) {
        p.slots.push_back({b[s0 + i * 4], b[s0 + i * 4 + 1], b[s0 + i * 4 + 2], b[s0 + i * 4 + 3]});
    }
    size_t code = 0x18;
    while (code + 4 <= k && Word(b, code) != 0xBEEB03FF) {
        code += 4;
    }
    if (code + length > k) {
        return "code not found";
    }
    p.end = k + 0x1c - code;    // the footer is 0x1c bytes; the file's last word is not the program's
    p.code.resize(length / 4);
    std::memcpy(p.code.data(), b.data() + code, length);

    p.rsrc1 = Word(b, 0x20);
    p.rsrc2 = Word(b, 0x24);
    if (!p.pixel) {
        p.vs_out_config = Word(b, 0x28);
        p.pos_format = Word(b, 0x2c);
        p.pa_cl_vs_out_cntl = Word(b, 0x30);
        const u8 ninputs = b[0x34], nexports = b[0x35];
        // Then the usage slots (4 bytes each), the inputs, and the exports (2 bytes each,
        // padded to a multiple of 4).
        const size_t in0 = code - ((nexports * 2 + 3) & ~3u) - ninputs * 4;
        for (u32 i = 0; i < ninputs; i++) {
            VsInput in;
            std::memcpy(&in, b.data() + in0 + i * 4, 4);
            p.inputs.push_back(in);
        }
    } else {
        p.z_format = Word(b, 0x28);
        p.col_format = Word(b, 0x2c);
        p.ps_input_ena = Word(b, 0x30);
        p.ps_input_addr = Word(b, 0x34);
        p.ps_in_control = Word(b, 0x38);
        p.db_shader_control = Word(b, 0x40);
    }
    return {};
}

// Guest memory the user data points at. It is all host memory; shadPS4 reads it through
// 48-bit pointers, which arm64 user-space addresses fit.
struct Guest {
    std::array<u32, 16> user_data{};
    std::vector<u32> eud = std::vector<u32>(256);
    std::vector<u32> fetch;
    std::vector<u32> vb_table = std::vector<u32>(4 * 32);
    std::vector<u32> res_table = std::vector<u32>(8 * 128);
    std::vector<u32> samp_table = std::vector<u32>(4 * 16);
    std::vector<u32> cb_table = std::vector<u32>(4 * 20);
};

void PutPtr(u32* at, const void* p) {
    const u64 v = reinterpret_cast<u64>(p);
    std::memcpy(at, &v, 8);
}

// Stand-in descriptors carry their Gnm slot: buffers and textures in their address,
// samplers in the (unused) border colour pointer.
constexpr u64 kTagBase = 0x100000;
// The Metal buffer a table the program reads from its own address goes in (the renderer's
// kPs4DataBuffer).
constexpr u32 kInlineBuffer = 27;

void Texture(u32* at, u32 slot, u32 dim) {
    AmdGpu::Image t{};
    t.base_address = kTagBase + slot;
    t.data_format = u64(AmdGpu::DataFormat::Format8_8_8_8);
    t.num_format = u64(AmdGpu::NumberFormat::Unorm);
    t.width = 255;
    t.height = 255;
    t.dst_sel_x = 4;
    t.dst_sel_y = 5;
    t.dst_sel_z = 6;
    t.dst_sel_w = 7;
    t.type = u64(dim == 4   ? AmdGpu::ImageType::Cube
                 : dim == 3 ? AmdGpu::ImageType::Color3D
                            : AmdGpu::ImageType::Color2D);
    t.depth = dim == 3 ? 15 : 0;
    t.last_array = dim == 4 ? 5 : 0;
    t.pitch = 255;
    std::memcpy(at, &t, 32);
}

// Constant buffers are described the way Gnm's initAsConstantBuffer does: 16-byte elements.
// A shader indexing one (bones) loads with idxen, address = index * stride + offset, so a
// stride of 0 would put every bone at the first.
constexpr u32 kCbStride = 16, kCbRecords = 0x10000 / kCbStride;

void Buffer(u32* at, u32 stride, u32 records, u32 slot = 0, bool uint = false) {
    AmdGpu::Buffer v{};
    v.base_address = kTagBase + slot;
    v.stride = stride;
    v.num_records = records;
    v.dst_sel_x = 4;
    v.dst_sel_y = 5;
    v.dst_sel_z = 6;
    v.dst_sel_w = 7;
    v.num_format = u32(uint ? AmdGpu::NumberFormat::Uint : AmdGpu::NumberFormat::Float);
    v.data_format = u32(AmdGpu::DataFormat::Format32_32_32_32);
    std::memcpy(at, &v, 16);
}

void Sampler(u32* at, u32 slot) {
    std::memset(at, 0, 16);
    at[3] = slot + 1; // border_color_ptr
}

// s_load_dwordx4 / buffer_load_format per input, then s_setpc_b64 s[0:1].
void FetchShader(const Program& p, Guest& g, u32 vb_sgpr) {
    u32 i = 0;
    for (const VsInput& in : p.inputs) {
        const u32 sdst = 8 + 4 * i;
        g.fetch.push_back(0xC0000000u | 2u << 22 | sdst << 15 | (vb_sgpr / 2) << 9 | 1u << 8 |
                          (4 * i));
        g.fetch.push_back(0xBF8C0000u | 0x7f); // s_waitcnt lgkmcnt(0)
        const u32 op = std::clamp<u32>(in.size, 1, 4) - 1; // buffer_load_format_x..xyzw
        g.fetch.push_back(0xE0000000u | op << 18 | 1u << 13);
        g.fetch.push_back(0u | u32(in.vgpr) << 8 | (sdst / 4) << 16 | 0x80u << 24);
        Buffer(&g.vb_table[4 * i], 16, 1024, 0, i < p.in.size() && p.in[i].second);
        i++;
    }
    g.fetch.push_back(0xBF8C0000u); // s_waitcnt 0
    g.fetch.push_back(0xBE802000u); // s_setpc_b64 s[0:1]
}

void UserData(const Program& p, Guest& g) {
    const auto dim = [&](u32 slot) { return p.tex.count(slot) ? p.tex.at(slot).second : 2u; };
    for (u32 i = 0; i < g.res_table.size() / 8; i++) {
        Texture(&g.res_table[8 * i], i, dim(i));
    }
    for (u32 i = 0; i < g.cb_table.size() / 4; i++) {
        Buffer(&g.cb_table[4 * i], kCbStride, kCbRecords, i);
    }
    for (u32 i = 0; i < g.samp_table.size() / 4; i++) {
        Sampler(&g.samp_table[4 * i], i);
    }
    u32 vb_reg = 0;
    for (const Slot& s : p.slots) {
        if (s.type == PtrVertexBufferTable) {
            vb_reg = s.reg;
        }
    }
    for (const Slot& s : p.slots) {
        u32* at = s.reg < 16 ? &g.user_data[s.reg] : &g.eud[s.reg - 16];
        switch (s.type) {
        case ImmResource:
            if (s.flags & 1) {
                Texture(at, s.api, dim(s.api));
            } else {
                Buffer(at, 0, 0x10000, s.api);
            }
            break;
        case ImmSampler:
            Sampler(at, s.api);
            break;
        case ImmConstBuffer:
        case ImmVertexBuffer:
            Buffer(at, kCbStride, kCbRecords, s.api);
            break;
        case SubPtrFetchShader:
            FetchShader(p, g, vb_reg);
            PutPtr(at, g.fetch.data());
            break;
        case PtrResourceTable:
            PutPtr(at, g.res_table.data());
            break;
        case PtrSamplerTable:
            PutPtr(at, g.samp_table.data());
            break;
        case PtrConstBufferTable:
            PutPtr(at, g.cb_table.data());
            break;
        case PtrVertexBufferTable:
            PutPtr(at, g.vb_table.data());
            break;
        case PtrExtendedUserData:
            PutPtr(at, g.eud.data());
            break;
        default:
            break;
        }
    }
}

Shader::Profile MetalProfile() {
    return Shader::Profile{
        .max_viewport_width = 16384,
        .max_viewport_height = 16384,
        .max_shared_memory_size = 32768,
        .supported_spirv = 0x00010500,
        .subgroup_size = 32,
        .support_int8 = true,
        .support_int16 = true,
        .support_int64 = true,
        .support_float16 = true,
        .support_float64 = false,
        .supports_image_load_store_lod = true,
        .needs_unorm_fixup = true,
    };
}

void RuntimeFor(const Program& p, Shader::RuntimeInfo& rt) {
    using namespace Shader;
    rt.Initialize(p.pixel ? HwStage::Fragment : HwStage::Vertex,
                  p.pixel ? SwStage::Fragment : SwStage::Vertex);
    rt.props.fp_round_mode32 = AmdGpu::FpRoundMode((p.rsrc1 >> 12) & 3);
    rt.props.fp_round_mode16_64 = AmdGpu::FpRoundMode((p.rsrc1 >> 14) & 3);
    rt.props.fp_denorm_mode32 = AmdGpu::FpDenormMode((p.rsrc1 >> 16) & 3);
    rt.props.fp_denorm_mode16_64 = AmdGpu::FpDenormMode((p.rsrc1 >> 18) & 3);
    rt.props.num_allocated_vgprs = ((p.rsrc1 & 0x3f) + 1) * 4;
    rt.props.num_user_data = (p.rsrc2 >> 1) & 0x1f;
    rt.props.dx10_clamp = (p.rsrc1 >> 21) & 1;
    if (!p.pixel) {
        rt.props.num_input_vgprs = (p.rsrc1 >> 24) & 3;
        AmdGpu::VsOutputControl ctl;
        std::memcpy(&ctl, &p.pa_cl_vs_out_cntl, 4);
        u32 n = 0;
        auto& o = rt.hw.vs.outputs;
        if (ctl.vs_out_misc_enable) {
            o[n][0] = ctl.use_vtx_point_size ? Output::PointSize : Output::None;
            o[n][1] = Output::None;
            o[n][2] = ctl.use_vtx_render_target_idx ? Output::RenderTargetIndex : Output::None;
            o[n][3] = ctl.use_vtx_viewport_idx ? Output::ViewportIndex : Output::None;
            n++;
        }
        if (ctl.vs_out_ccdist0_enable) {
            for (u32 i = 0; i < 4; i++) {
                o[n][i] = ctl.IsClipDistEnabled(i) ? Output(u32(Output::ClipDist0) + i)
                                                   : Output::None;
            }
            n++;
        }
        rt.hw.vs.num_outputs = n;
    } else {
        auto& fs = rt.hw.fs;
        std::memcpy(&fs.en_flags, &p.ps_input_ena, sizeof(fs.en_flags));
        std::memcpy(&fs.addr_flags, &p.ps_input_addr, sizeof(fs.addr_flags));
        fs.num_inputs = p.ps_in_control & 0x3f;
        for (u32 i = 0; i < fs.num_inputs; i++) {
            fs.inputs[i] = {.param_index = u16(i < p.param.size() ? p.param[i] : i)};
        }
        for (u32 i = 0; i < MaxColorBuffers; i++) {
            fs.color_buffers[i] = PsColorBuffer{
                .swizzle = AmdGpu::IdentityMapping.raw,
                .num_class = u16(AmdGpu::NumberClass::Float),
                .export_format = u16((p.col_format >> (4 * i)) & 0xf),
            };
        }
        fs.z_export_format = AmdGpu::ShaderExportFormat(p.z_format & 0xf);
        // DB_SHADER_CONTROL: z export bit 0, stencil exports bits 1-2, coverage-to-mask bit 7,
        // mask export bit 8. shadPS4 packs them as z | stencil << 1 | mask << 2 | coverage << 3.
        const u32 db = p.db_shader_control;
        fs.mrtz_mask = (db & 1) | (((db >> 1) | (db >> 2)) & 1) << 1 | ((db >> 8) & 1) << 2 |
                       ((db >> 7) & 1) << 3;
        fs.num_samples = 1;
    }
}

// The Vulkan renderer's descriptor bindings (src/gfx/vulkan/nvn_vulkan.cpp), all in set 0:
// constant block n of a stage at stage * 24 + n (n is the Metal buffer index: 3-16 the game's,
// kVkInlineBuffer and kVkClipPlanes below), texture unit u at 48 + stage * 16 + u, and its
// sampler at 80 + stage * 16 + u.
constexpr u32 kVkInlineBuffer = 21, kVkClipPlanes = 22;
u32 VkBufferBinding(bool pixel, u32 n) { return (pixel ? 24 : 0) + n; }
u32 VkImageBinding(bool pixel, u32 u) { return 48 + (pixel ? 16 : 0) + u; }
u32 VkSamplerBinding(bool pixel, u32 u) { return 80 + (pixel ? 16 : 0) + u; }

// The same SPIR-V for the Vulkan renderer: its bindings renumbered as above and its vertex
// inputs given the plan's locations, written as <name>.spv, with <name>.vk saying what the
// renderer binds, one line each (the renderer stops at the first line it does not know):
//   // d3: stage=v inputs=0f,4i,29i cbufs=3,5 ubufs=5 textures=0:2d,2:2darray samplers=0,2 push=64
//   // d3-ps4 lights N         constant block N is CBLights, in the PS4's layout
//   // d3-ps4 stub U KIND      texture unit U gets a stand-in (white, flatnormal)
//   // d3-ps4 data N HEX       constant block N holds these bytes
// inputs: f float, i unsigned, s signed. ubufs: the constant blocks that are uniform buffers
// (the rest are storage buffers). textures: 2d, 3d, cube or 2darray (a cube map read as six
// layers). push: the size of the push constant block, which these programs do not read.
std::string VulkanOutput(const Program& p, std::vector<u32> spv, const std::map<u32, u32>& buffer_n,
                         const std::map<u32, u32>& image_unit, const std::map<u32, u32>& sampler_unit,
                         const std::vector<u8>& inline_data, const fs::path& out) {
    spirv_cross::Compiler c(spv);
    const auto res = c.get_shader_resources();
    if (!res.storage_images.empty() || !res.sampled_images.empty() || !res.atomic_counters.empty() ||
        !res.subpass_inputs.empty()) {
        return "vulkan: a storage, combined or subpass image";
    }
    std::map<u32, u32> rebind;      // old binding -> new
    std::map<u32, char> input_kind; // new location -> f, i, s
    std::map<u32, u32> new_location;  // variable id -> plan location
    std::string cbufs, ubufs, textures, samplers;
    const auto list = [](std::string& s, const std::string& item) { s += (s.empty() ? "" : ",") + item; };
    const auto old_binding = [&](u32 id) { return c.get_decoration(id, spv::DecorationBinding); };
    for (const auto* set : {&res.uniform_buffers, &res.storage_buffers}) {
        for (const auto& r : *set) {
            const u32 b = old_binding(r.id);
            if (!buffer_n.count(b)) {
                return "vulkan: buffer binding " + std::to_string(b) + " has no place";
            }
            const u32 n = buffer_n.at(b);
            rebind[b] = VkBufferBinding(p.pixel, n);
            list(cbufs, std::to_string(n));
            if (set == &res.uniform_buffers) {
                list(ubufs, std::to_string(n));
            }
        }
    }
    for (const auto& r : res.separate_images) {
        const u32 b = old_binding(r.id);
        if (!image_unit.count(b)) {
            return "vulkan: image binding " + std::to_string(b) + " has no place";
        }
        const u32 u = image_unit.at(b);
        const auto& t = c.get_type(r.type_id).image;
        const char* kind = t.dim == spv::Dim3D     ? "3d"
                           : t.dim == spv::DimCube ? (t.arrayed ? nullptr : "cube")
                           : t.dim == spv::Dim2D   ? (t.arrayed ? "2darray" : "2d")
                                                   : nullptr;
        if (!kind) {
            return "vulkan: an image of an unexpected kind";
        }
        rebind[b] = VkImageBinding(p.pixel, u);
        list(textures, std::to_string(u) + ":" + kind);
    }
    for (const auto& r : res.separate_samplers) {
        const u32 b = old_binding(r.id);
        if (!sampler_unit.count(b)) {
            return "vulkan: sampler binding " + std::to_string(b) + " has no place";
        }
        rebind[b] = VkSamplerBinding(p.pixel, sampler_unit.at(b));
        list(samplers, std::to_string(sampler_unit.at(b)));
    }
    u32 push = 0;
    for (const auto& r : res.push_constant_buffers) {
        push = std::max<u32>(push, u32(c.get_declared_struct_size(c.get_type(r.base_type_id))));
    }
    std::string inputs;
    if (!p.pixel) {
        for (const auto& v : res.stage_inputs) {
            const u32 loc = c.get_decoration(v.id, spv::DecorationLocation);
            if (loc >= p.in.size()) {
                return "vulkan: vertex input " + std::to_string(loc) + " is not in the plan";
            }
            const auto base = c.get_type(v.base_type_id).basetype;
            const char kind = base == spirv_cross::SPIRType::UInt  ? 'i'
                              : base == spirv_cross::SPIRType::Int ? 's'
                                                                   : 'f';
            new_location[v.id] = p.in[loc].first;
            input_kind[p.in[loc].first] = kind;
        }
        for (const auto& [loc, kind] : input_kind) {
            list(inputs, std::to_string(loc) + kind);
        }
    }
    // Rewrite the decorations in place: OpDecorate is opcode 71, its words the target, the
    // decoration and its literal.
    for (size_t at = 5; at < spv.size();) {
        const u32 count = spv[at] >> 16, op = spv[at] & 0xffff;
        if (count == 0 || at + count > spv.size()) {
            return "vulkan: malformed SPIR-V";
        }
        if (op == 71 && count >= 4) {
            const u32 target = spv[at + 1], decoration = spv[at + 2];
            if (decoration == spv::DecorationBinding) {
                if (!rebind.count(spv[at + 3])) {
                    return "vulkan: binding " + std::to_string(spv[at + 3]) + " of nothing known";
                }
                spv[at + 3] = rebind.at(spv[at + 3]);
            } else if (decoration == spv::DecorationLocation && new_location.count(target)) {
                spv[at + 3] = new_location.at(target);
            }
        }
        at += count;
    }
    // shadPS4 writes SPIR-V 1.5 and uses DemoteToHelperInvocation, core only from 1.6: name its
    // extension (OpExtension, opcode 10), after the last OpCapability (opcode 17).
    size_t after_caps = 0;
    bool demote = false;
    for (size_t at = 5; at < spv.size() && (spv[at] & 0xffff) == 17; at += spv[at] >> 16) {
        demote |= spv[at + 1] == spv::CapabilityDemoteToHelperInvocation;
        after_caps = at + (spv[at] >> 16);
    }
    if (demote) {
        const char name[] = "SPV_EXT_demote_to_helper_invocation";
        std::vector<u32> ext((sizeof(name) + 3) / 4 + 1, 0);
        ext[0] = u32(ext.size()) << 16 | 10;
        std::memcpy(&ext[1], name, sizeof(name));
        spv.insert(spv.begin() + std::ptrdiff_t(after_caps), ext.begin(), ext.end());
    }
    {
        std::ofstream f(out / (p.name + ".spv"), std::ios::binary);
        f.write(reinterpret_cast<const char*>(spv.data()), std::streamsize(spv.size() * 4));
    }
    std::ofstream f(out / (p.name + ".vk"));
    f << "// d3: stage=" << (p.pixel ? "f" : "v") << " inputs=" << inputs << " cbufs=" << cbufs
      << " ubufs=" << ubufs << " textures=" << textures << " samplers=" << samplers
      << " push=" << push << "\n";
    for (u32 b : p.lights) {
        f << "// d3-ps4 lights " << b << "\n";
    }
    for (const auto& [unit, kind] : p.stubs) {
        f << "// d3-ps4 stub " << unit << " " << kind << "\n";
    }
    if (!inline_data.empty()) {
        f << "// d3-ps4 data " << kVkInlineBuffer << " ";
        for (u8 byte : inline_data) {
            char h[3];
            std::snprintf(h, sizeof h, "%02x", byte);
            f << h;
        }
        f << "\n";
    }
    return {};
}

// Images the plan gives one unit (stand-ins sharing it, direct.py) become one variable: Metal
// takes one argument per texture index. shared: the binding of each image to drop -> the one
// to read instead. An image variable is only named by the instructions below.
std::string MergeImages(std::vector<u32>& spv, const std::map<u32, u32>& shared) {
    if (shared.empty()) {
        return {};
    }
    std::map<u32, u32> at_binding, type_of;     // binding -> variable, variable -> its type
    const auto each = [&](const auto& f) {
        for (size_t at = 5; at < spv.size();) {
            const u32 count = spv[at] >> 16;
            if (count == 0 || at + count > spv.size()) {
                return false;
            }
            f(at, count, spv[at] & 0xffff);
            at += count;
        }
        return true;
    };
    if (!each([&](size_t at, u32 count, u32 op) {
            if (op == spv::OpDecorate && count >= 4 && spv[at + 2] == spv::DecorationBinding) {
                at_binding[spv[at + 3]] = spv[at + 1];
            } else if (op == spv::OpVariable) {
                type_of[spv[at + 2]] = spv[at + 1];
            }
        })) {
        return "malformed SPIR-V";
    }
    std::map<u32, u32> instead;                 // variable to drop -> the one to read
    for (const auto& [drop, keep] : shared) {
        if (!at_binding.count(drop) || !at_binding.count(keep)) {
            return "a shared texture unit with no variable";
        }
        const u32 from = at_binding.at(drop), to = at_binding.at(keep);
        if (type_of[from] != type_of[to]) {
            return "textures of different types share a unit";
        }
        instead[from] = to;
    }
    std::vector<u32> merged(spv.begin(), spv.begin() + 5);
    each([&](size_t at, u32 count, u32 op) {
        if (((op == spv::OpDecorate || op == spv::OpName) && instead.count(spv[at + 1])) ||
            (op == spv::OpVariable && instead.count(spv[at + 2]))) {
            return;
        }
        const size_t start = merged.size();
        merged.insert(merged.end(), spv.begin() + std::ptrdiff_t(at), spv.begin() + std::ptrdiff_t(at + count));
        if (op == spv::OpLoad && instead.count(spv[at + 3])) {
            merged[start + 3] = instead.at(spv[at + 3]);
        } else if (op == spv::OpEntryPoint) {
            // Its interface, after the name (a string ending in a zero byte), lists the variables.
            size_t w = 3;
            while (w < count && (spv[at + w] >> 24) != 0) {
                w++;
            }
            merged.resize(start + std::min<size_t>(w + 1, count));
            for (w++; w < count; w++) {
                if (!instead.count(spv[at + w])) {
                    merged.push_back(spv[at + w]);
                }
            }
            merged[start] = u32(merged.size() - start) << 16 | op;
        }
    });
    spv = std::move(merged);
    return {};
}

std::string Translate(const Program& p, const fs::path& out) {
    Guest g;
    UserData(p, g);
    Shader::ShaderParams params{
        .user_data = std::span<const u32, 16>(g.user_data),
        .code = std::span<const u32>(p.code),
        .hash = p.hash,
    };
    const auto hw = p.pixel ? Shader::HwStage::Fragment : Shader::HwStage::Vertex;
    const auto sw = p.pixel ? Shader::SwStage::Fragment : Shader::SwStage::Vertex;
    Shader::Info info(hw, sw, params);
    Shader::RuntimeInfo rt{};
    RuntimeFor(p, rt);
    const Shader::Profile profile = MetalProfile();
    Shader::Pools pools;
    std::vector<u32> spv;
    try {
        const auto program = Shader::TranslateProgram(params.code, pools, info, rt, profile);
        Shader::Backend::Bindings binding{};
        spv = Shader::Backend::SPIRV::EmitSPIRV(profile, rt, program, binding);
    } catch (const std::exception& e) {
        return std::string("translate: ") + e.what();
    }
    const auto& srt = Ps4Shader::LastSrtProgram();
    if (!srt.steps.empty()) {
        std::ofstream f(out / (p.name + ".srt"));
        f << "flat " << srt.flat_size_dw << "\n";
        for (const auto& n : srt.nodes) {
            f << "node " << int(n.kind) << " " << n.imm << " " << n.a << " " << n.b << " " << n.c
              << "\n";
        }
        for (const auto& s : srt.steps) {
            f << "step " << int(s.op) << " " << s.expr << " " << s.dst << "\n";
        }
    }
    // The bindings shadPS4 gave (EmitContext::DefineBuffers, DefineImagesAndSamplers),
    // traced to Gnm slots through the stand-ins' tags and placed where the plan says.
    const auto model = p.pixel ? spv::ExecutionModelFragment : spv::ExecutionModelVertex;
    std::vector<spirv_cross::MSLResourceBinding> binds;
    std::vector<u8> inline_data;    // what the program reads of the plan's data (kInlineBuffer)
    std::map<u32, u32> buffer_n, image_unit, sampler_unit;  // shadPS4's binding -> the Vulkan renderer's
    u32 unified = 0;
    for (const auto& b : info.buffers) {
        const u32 binding = unified++;
        if (b.buffer_type == Shader::BufferType::ClipPlanes) {
            // Added to every vertex shader; read only when user clip planes are enabled,
            // which this game never does.
            spirv_cross::MSLResourceBinding r;
            r.stage = model;
            r.desc_set = 0;
            r.binding = binding;
            r.count = 1;
            r.basetype = spirv_cross::SPIRType::Struct;
            r.msl_buffer = 29;
            binds.push_back(r);
            buffer_n[binding] = kVkClipPlanes;
            continue;
        }
        if (b.buffer_type != Shader::BufferType::Guest) {
            return "special buffer " + std::to_string(int(b.buffer_type));
        }
        const auto sharp = b.GetSharp(info);
        if (b.post_op == Shader::SharpFetchPostOp::OffsetByProgramBase) {
            // A table the program reads from its own address (s_getpc), stored after it (the
            // plan's data): bound at kInlineBuffer, its bytes in the .metal's header.
            // shadPS4 adds the program's address in memory to the sharp's 40-bit address
            // field, which drops the higher bits: on Windows the program's memory often lies
            // above 2^40. The offset is the difference within those 40 bits.
            const u64 at = (sharp.base_address - info.pgm_base) & ((u64(1) << 40) - 1);
            const u64 size = sharp.stride ? u64(sharp.stride) * sharp.num_records : sharp.num_records;
            if (at < p.end || at + size > p.end + p.data.size() || !inline_data.empty()) {
                return "a table at " + std::to_string(at) + " the plan does not hold";
            }
            inline_data.assign(p.data.begin() + std::ptrdiff_t(at - p.end), p.data.begin() + std::ptrdiff_t(at - p.end + size));
            spirv_cross::MSLResourceBinding r;
            r.stage = model;
            r.desc_set = 0;
            r.binding = binding;
            r.count = 1;
            r.basetype = spirv_cross::SPIRType::Struct;
            r.msl_buffer = kInlineBuffer;
            binds.push_back(r);
            buffer_n[binding] = kVkInlineBuffer;
            continue;
        }
        const u64 slot = sharp.base_address - kTagBase;
        if (!p.cb.count(u32(slot))) {
            return "constant buffer slot " + std::to_string(slot) + " is not in the plan";
        }
        spirv_cross::MSLResourceBinding r;
        r.stage = model;
        r.desc_set = 0;
        r.binding = binding;
        r.count = 1;
        r.basetype = spirv_cross::SPIRType::Struct;
        r.msl_buffer = p.cb.at(u32(slot));
        binds.push_back(r);
        if (r.msl_buffer < 3 || r.msl_buffer > 16) {
            return "constant buffer slot " + std::to_string(slot) + " goes to buffer " + std::to_string(r.msl_buffer);
        }
        buffer_n[binding] = r.msl_buffer;
    }
    std::map<u32, u32> unit_image, shared;  // unit -> its first image's binding; see MergeImages
    for (const auto& img : info.images) {
        const u32 binding = unified;
        unified += img.NumBindings(info);
        const u64 slot = img.GetSharp(info).base_address - kTagBase;
        if (!p.tex.count(u32(slot))) {
            return "texture slot " + std::to_string(slot) + " is not in the plan";
        }
        spirv_cross::MSLResourceBinding r;
        r.stage = model;
        r.desc_set = 0;
        r.binding = binding;
        r.count = 1;
        r.basetype = spirv_cross::SPIRType::Image;
        r.msl_texture = p.tex.at(u32(slot)).first;
        const auto [first, is_new] = unit_image.emplace(r.msl_texture, binding);
        if (!is_new) {
            shared[binding] = first->second;
            continue;
        }
        binds.push_back(r);
        image_unit[binding] = r.msl_texture;
    }
    for (const auto& smp : info.samplers) {
        const u32 binding = unified++;
        const auto sharp = smp.GetSharp(info);
        u32 words[4];
        std::memcpy(words, &sharp, 16);
        const u32 slot = (words[3] & 0xfff) - 1;
        if (!p.samp.count(slot)) {
            return "sampler slot " + std::to_string(slot) + " is not in the plan";
        }
        spirv_cross::MSLResourceBinding r;
        r.stage = model;
        r.desc_set = 0;
        r.binding = binding;
        r.count = 1;
        r.basetype = spirv_cross::SPIRType::Sampler;
        r.msl_sampler = p.samp.at(slot);
        binds.push_back(r);
        sampler_unit[binding] = r.msl_sampler;
    }
    if (const std::string err = MergeImages(spv, shared); !err.empty()) {
        return err;
    }
    try {
        spirv_cross::CompilerMSL msl(spv);
        auto opts = msl.get_msl_options();
        opts.platform = spirv_cross::CompilerMSL::Options::macOS;
        opts.set_msl_version(3, 0);
        msl.set_msl_options(opts);
        for (auto& r : binds) {
            msl.add_msl_resource_binding(r);
        }
        // shadPS4's push constants (unused by these shaders) go out of the renderer's way.
        spirv_cross::MSLResourceBinding push;
        push.stage = model;
        push.desc_set = spirv_cross::kPushConstDescSet;
        push.binding = spirv_cross::kPushConstBinding;
        push.basetype = spirv_cross::SPIRType::Struct;
        push.count = 1;
        push.msl_buffer = 30;
        msl.add_msl_resource_binding(push);
        if (!p.pixel) {
            for (const auto& v : msl.get_shader_resources().stage_inputs) {
                const u32 loc = msl.get_decoration(v.id, spv::DecorationLocation);
                if (loc >= p.in.size()) {
                    return "vertex input " + std::to_string(loc) + " is not in the plan";
                }
                msl.set_decoration(v.id, spv::DecorationLocation, p.in[loc].first);
            }
        }
        msl.rename_entry_point("main", p.pixel ? "d3_fragment" : "d3_vertex", model);
        const std::string src = msl.compile();
        std::ofstream f(out / (p.name + ".metal"));
        for (u32 b : p.lights) {
            f << "// d3-ps4 lights " << b << "\n";   // the renderer converts this buffer
        }
        for (const auto& [unit, kind] : p.stubs) {
            f << "// d3-ps4 stub " << unit << " " << kind << "\n";   // the renderer binds a stand-in
        }
        if (!inline_data.empty()) {
            f << "// d3-ps4 data " << kInlineBuffer << " ";      // the renderer binds these bytes
            for (u8 c : inline_data) {
                char h[3];
                std::snprintf(h, sizeof h, "%02x", c);
                f << h;
            }
            f << "\n";
        }
        f << src;
    } catch (const std::exception& e) {
        return std::string("msl: ") + e.what();
    }
    try {
        return VulkanOutput(p, spv, buffer_n, image_unit, sampler_unit, inline_data, out);
    } catch (const std::exception& e) {
        return std::string("vulkan: ") + e.what();
    }
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 3) {
        std::fprintf(stderr, "usage: ps4shader OUT_DIR FILE.gnm...\n");
        return 2;
    }
    const fs::path out = argv[1];
    fs::create_directories(out);
    int ok = 0, failed = 0;
    for (int i = 2; i < argc; i++) {
        const fs::path in = argv[i];
#ifdef _WIN32
        // No fork on Windows: each program in turn, in this process.
        Program p;
        std::string err = ReadPlan(fs::path(in).replace_extension(".plan"), p);
        if (err.empty()) {
            err = Parse(in, p);
        }
        if (err.empty()) {
            err = Translate(p, out);
        }
        if (err.empty()) {
            std::printf("ok %s\n", in.stem().string().c_str());
            ok++;
        } else {
            std::replace(err.begin(), err.end(), '\n', ' ');
            std::printf("fail %s: %s\n", in.stem().string().c_str(), err.c_str());
            failed++;
        }
        std::fflush(stdout);
#else
        // One child per program, so a crash in the recompiler costs one shader only.
        int fds[2];
        if (pipe(fds) != 0) {
            return 1;
        }
        const pid_t pid = fork();
        if (pid == 0) {
            close(fds[0]);
            Program p;
            std::string err = ReadPlan(fs::path(in).replace_extension(".plan"), p);
            if (err.empty()) {
                err = Parse(in, p);
            }
            if (err.empty()) {
                err = Translate(p, out);
            }
            if (!err.empty()) {
                (void)!write(fds[1], err.data(), err.size());
            }
            _exit(err.empty() ? 0 : 1);
        }
        close(fds[1]);
        std::string msg;
        char buf[512];
        for (ssize_t n; (n = read(fds[0], buf, sizeof(buf))) > 0;) {
            msg.append(buf, n);
        }
        close(fds[0]);
        int status = 0;
        waitpid(pid, &status, 0);
        if (WIFEXITED(status) && WEXITSTATUS(status) == 0) {
            std::printf("ok %s\n", in.stem().c_str());
            ok++;
        } else {
            if (WIFSIGNALED(status)) {
                msg = "signal " + std::to_string(WTERMSIG(status));
            }
            std::replace(msg.begin(), msg.end(), '\n', ' ');
            std::printf("fail %s: %s\n", in.stem().c_str(), msg.c_str());
            failed++;
        }
        std::fflush(stdout);
#endif
    }
    std::fprintf(stderr, "%d ok, %d failed\n", ok, failed);
    return failed ? 1 : 0;
}
