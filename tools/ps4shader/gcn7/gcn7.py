#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Disassemble base PS4 GCN machine code or Diablo III PS4 Shader definitions."""
import argparse
from dataclasses import dataclass
from pathlib import Path
import struct
import sys

TABLE = {}
for line in Path(__file__).with_name("opcodes.tsv").read_text().splitlines():
    if line and not line.startswith("#"):
        family, opcode, name, sources, dests, src_type, dst_type = line.split()
        TABLE[family, int(opcode)] = (name, sources, dests, src_type, dst_type)

def bits(word, low, width):
    return (word >> low) & ((1 << width) - 1)

def uint(data, offset):
    return struct.unpack_from("<I", data, offset)[0]

def reg(kind, index, width=1):
    if width == 1:
        return f"{kind}{index}"
    return f"{kind}[{index}:{index+width-1}]"

SPECIAL = {104:"flat_scratch_lo",105:"flat_scratch_hi",106:"vcc_lo",107:"vcc_hi",
           124:"m0",126:"exec_lo",127:"exec_hi",251:"vccz",252:"execz",253:"scc",254:"lds_direct"}
def source(i, width=1, literal=None):
    if i < 104:
        return reg("s",i,width)
    if width==2 and i in (104,106,126):
        return {104:"flat_scratch",106:"vcc",126:"exec"}[i]
    if i in SPECIAL:
        return SPECIAL[i]
    if 112<=i<=123:
        return reg("ttmp",i-112,width)
    if 128<=i<=192:
        return str(i-128)
    if 193<=i<=208:
        return str(192-i)
    if 240<=i<=247:
        return ("0.5","-0.5","1.0","-1.0","2.0","-2.0","4.0","-4.0")[i-240]
    if i==255 and literal is not None:
        return f"0x{literal:08x}"
    if i>=256:
        return reg("v",i-256,width)
    return f"src({i})"

def classify(w):
    key=w>>23
    if key in (381,382,383):
        return ("SOP1",bits(w,8,8)) if key==381 else (("SOPC" if key==382 else "SOPP"),bits(w,16,7))
    if w>>28==11:
        return "SOPK",bits(w,23,5)
    if w>>30==2:
        return "SOP2",bits(w,23,7)
    if w>>27==24:
        return "SMRD",bits(w,22,5)
    for prefix,family,low,width in ((50,"VINTRP",16,2),(52,"VOP3",17,9),(54,"DS",18,8),
                                     (56,"MUBUF",18,7),(58,"MTBUF",16,3),(60,"MIMG",18,7),(62,"EXP",0,0)):
        if w>>26==prefix:
            return family,bits(w,low,width)
    if w>>25==63:
        return "VOP1",bits(w,9,8)
    if w>>25==62:
        return "VOPC",bits(w,17,8)
    if not w>>31:
        return "VOP2",w>>25
    raise ValueError(f"unknown encoding 0x{w:08x}")

DOUBLE={"VOP3","DS","MUBUF","MTBUF","MIMG","EXP"}
def word_count(f,op,w):
    if f in DOUBLE:
        return 2
    if f in ("SOP2","SOPC"):
        return 1+int(255 in (w&255,bits(w,8,8)))
    if f=="SOP1":
        return 1+int(w&255==255)
    if f=="SMRD":
        return 1+int(w&511==255)
    if f=="SOPK":
        return 1+int(op==21)
    if f in ("VOP1","VOP2","VOPC"):
        return 1+int(w&511==255 or (f=="VOP2" and op in (32,33)))
    return 1

def modifiers(word,names):
    return [name for bit,name in names if word&(1<<bit)]

def operands(f,op,w,e,pc,entry):
    name,ns,nd,st,dt=entry
    if ns=="-" and f in ("SOP1","VOP1","VOP3"):
        return [f"unresolved operand layout (encoded words: {w:08x}" + (f" {e:08x}" if e is not None else "") + ")"]
    ns=int(ns) if ns.isdigit() else 0
    sw=2 if st.endswith("64") else 1
    dw=2 if dt.endswith("64") else 1
    d=bits(w,16,7)
    a=w&255
    b=bits(w,8,8)
    simm=w&65535
    signed=simm-65536 if simm&32768 else simm
    if f=="SOPP":
        if name=="s_branch" or "cbranch" in name:
            return [f"{pc+4+4*signed:#x}"]
        if op==12:
            return [f"vmcnt({simm&15}) expcnt({bits(simm,4,3)}) lgkmcnt({bits(simm,8,4)})"]
        return [] if op in (1,10,19) else [hex(simm)]
    if f=="SOPK":
        if op==17:
            return [source(d,2),f"{pc+4+4*signed:#x}"]
        if op==21:
            return [f"hwreg({simm:#x})",f"{e:#x}"]
        if op==19:
            return [f"hwreg({simm:#x})",source(d)]
        return [source(d),f"hwreg({simm:#x})" if op in (18,20) else hex(simm)]
    if f in ("SOP1","SOP2","SOPC"):
        args=[] if f=="SOPC" or name in ("s_setpc_b64","s_rfe_b64","s_cbranch_join") else [source(d,dw)]
        if ns:
            args.append(source(a,sw,e))
        if f in ("SOPC","SOP2"):
            args.append(source(b,1 if "sh" in name or "bfe" in name else sw,e))
        return args
    if f=="SMRD":
        dest=bits(w,15,7)
        if op>=29:
            return [source(dest,2)] if op==30 else []
        width=1<<(op%8)
        base=2*bits(w,9,6)
        offset=hex(a) if w&256 else source(a,literal=e)
        return [reg("s",dest,width),source(base,4 if op>=8 else 2),offset]
    if f=="VINTRP":
        attr=f"attr{bits(w,10,6)}.{('xyzw')[bits(w,8,2)]}"
        return [reg("v",bits(w,18,8)),reg("v",a) if op!=2 else str(a),attr]
    if f in ("VOP1","VOP2","VOPC"):
        dst=bits(w,17,8)
        dest="vcc" if f=="VOPC" else reg("v",dst,dw)
        if name in ("v_readfirstlane_b32","v_readlane_b32"):
            dest=source(dst)
        args=[dest]
        if f=="VOP2" and 37<=op<=42:
            args.append("vcc")
        if ns:
            args.append(source(w&511,sw,e))
        if f!="VOP1":
            index=bits(w,9,8)
            args.append(source(index) if f=="VOP2" and op in (1,2) else reg("v",index,sw))
        if f=="VOP2" and op in (0,40,41,42):
            args.append("vcc")
        if f=="VOP2" and op in (32,33):
            args.insert(2 if op==32 else len(args),hex(e))
        return [] if name=="v_nop" else args
    if f=="VOP3":
        dual=name in ("v_add_i32","v_sub_i32","v_subrev_i32","v_addc_u32","v_subb_u32",
                      "v_subbrev_u32","v_div_scale_f32","v_div_scale_f64","v_mad_u64_u32","v_mad_i64_i32")
        dest=source(a,2) if op<256 else reg("v",a,dw)
        if name in ("v_readfirstlane_b32","v_readlane_b32"):
            dest=source(a)
        args=[dest]
        if dual:
            args.append(source(bits(w,8,7),2))
        for j in range(ns):
            width=2 if j==2 and name=="v_cndmask_b32" else sw
            arg=source(bits(e,9*j,9),width)
            if not dual and w&(1<<(8+j)):
                arg=f"abs({arg})"
            if e&(1<<(29+j)):
                arg="-"+arg
            args.append(arg)
        flags=[] if dual else modifiers(w,[(11,"clamp")])
        scale=bits(e,27,2)
        if scale:
            flags.append(("","mul:2","mul:4","div:2")[scale])
        if flags:
            args[-1]+=" "+" ".join(flags)
        return args
    if f=="EXP":
        target=bits(w,4,6)
        dest=(f"mrt{target}" if target<8 else {8:"mrtz",9:"null"}.get(target,
              f"pos{target-12}" if 12<=target<=15 else f"param{target-32}" if target>=32 else f"target{target}"))
        flags=modifiers(w,[(10,"compr"),(11,"done"),(12,"vm")])
        regs=[reg("v",bits(e,8*i,8)) for i in range(2 if w&1024 else 4)]
        return [dest,*regs,f"en:0x{w&15:x}",*flags]
    if f=="MIMG":
        vaddr=e&255
        data=bits(e,8,8)
        rsrc=4*bits(e,16,5)
        args=[f"vdata=v{data}",f"vaddr=v{vaddr}",f"srsrc={reg('s',rsrc,4 if w&(1<<15) else 8)}"]
        if op>=32:
            args.append(f"ssamp={reg('s',4*bits(e,21,5),4)}")
        return args+[f"dmask=0x{bits(w,8,4):x}"]+modifiers(w,[(12,"unrm"),(13,"glc"),(14,"da"),(15,"r128"),(16,"tfe"),(17,"lwe"),(25,"slc")])
    if f in ("MUBUF","MTBUF"):
        args=[f"vdata=v{bits(e,8,8)}",f"vaddr=v{e&255}",f"srsrc={reg('s',4*bits(e,16,5),4)}",
              f"soffset={source(e>>24)}",f"offset={w&4095}"]
        if f=="MTBUF":
            args.extend([f"dfmt={bits(w,19,4)}",f"nfmt={bits(w,23,3)}"])
        return args+modifiers(w,[(12,"offen"),(13,"idxen"),(14,"glc"),(15,"addr64"),(16,"lds")] if f=="MUBUF" else [(12,"offen"),(13,"idxen"),(14,"glc"),(15,"addr64")])+modifiers(e,[(22,"slc"),(23,"tfe")])
    if f=="DS":
        return [f"addr=v{e&255}",f"data0=v{bits(e,8,8)}",f"data1=v{bits(e,16,8)}",
                f"vdst=v{e>>24}",f"offset0={a}",f"offset1={b}",*modifiers(w,[(17,"gds")])]
    raise ValueError(f"unsupported family {f}")

@dataclass
class Instruction:
    pc:int
    words:tuple
    family:str
    opcode:int
    name:str
    args:list

def decode(data, start, size):
    if min(start,size)<0 or start%4 or size%4 or start+size>len(data) or size==0:
        raise ValueError("instruction extent must be a nonempty in-bounds dword range")
    pc=start
    while pc<start+size:
        w=uint(data,pc)
        try:
            family,op=classify(w)
            if family in ("VOP1","VOP2","VOPC") and (w&511) in (249,250):
                raise ValueError("extension source encoding outside the base GCN7 profile")
            entry=TABLE.get((family,op))
            if entry is None:
                raise ValueError(f"unknown {family} opcode {op}")
            count=word_count(family,op,w)
            if pc+count*4>start+size:
                raise ValueError("truncated instruction or literal")
            words=struct.unpack_from("<"+"I"*count,data,pc)
            args=operands(family,op,w,words[1] if count==2 else None,pc,entry)
        except ValueError as exc:
            raise ValueError(f"file+0x{pc:x}: {exc}") from exc
        yield Instruction(pc,words,family,op,entry[0],args)
        pc+=count*4

def stage_code(data, start, size):
    end=start+size
    marker=b"\xff\x03\xeb\xbe"
    p=start
    while (p:=data.find(marker,p,end))!=-1:
        if p%4==0 and p+8<=end:
            info=p+8+8*uint(data,p+4)
            if info+28<=end and data[info:info+7]==b"OrbShdr":
                length=uint(data,info+8)>>8
                if length and length%4==0 and p+length<=info:
                    return p,length
        p+=1
    raise ValueError(f"no bounded GCN program with OrbShdr metadata in stage at 0x{start:x}")

def stages(data):
    if len(data)<72 or uint(data,0)!=0xdeadbeef:
        raise ValueError("expected a Diablo III .shd with its 16-byte header")
    count=uint(data,16+0x14)
    offset,size=struct.unpack_from("<II",data,16+0x28)
    start=16+offset
    if start+size>len(data) or count*16>size:
        raise ValueError("invalid console pass table")
    for i in range(count):
        for j,kind in enumerate(("vs","ps")):
            off,n=struct.unpack_from("<II",data,start+16*i+8*j)
            if not n:
                continue
            p=start+16*count+off
            if p+n>start+size:
                raise ValueError(f"pass {i} {kind} range exceeds console blob")
            yield i,kind,*stage_code(data,p,n)

def asset_from_dump(root, checkout, name):
    # The resolver is part of the user's existing checkout, not bundled here.
    sys.dont_write_bytecode=True
    sys.path.insert(0,str(checkout.resolve()/"tools"/"ps4"))
    try:
        import ps4pack
    except ImportError as exc:
        raise ValueError(f"cannot import ps4pack from {checkout}: {exc}") from exc
    key=str(name).lower().replace("/",chr(92))
    if chr(92) not in key:
        key="shaders"+chr(92)+key
    archives=ps4pack.Archives()
    files=ps4pack.game_files(archives,ps4pack.game_folders([str(root)]),"",
                             lambda archive:archive in ps4pack.ARCHIVES,"enUS")
    if key not in files:
        raise ValueError(f"shader absent from resolved archives: {key}")
    return archives.read(*files[key])

def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("file",type=Path)
    parser.add_argument("--raw",action="store_true",help="input is little-endian instruction bytes")
    parser.add_argument("--offset",type=lambda x:int(x,0),help="raw start offset, default 0")
    parser.add_argument("--length",type=lambda x:int(x,0),help="raw byte count, default to end of file")
    parser.add_argument("--pass",dest="pass_index",type=int,help="zero-based Diablo render pass")
    parser.add_argument("--stage",choices=["vs","ps"])
    parser.add_argument("--ps4-root",type=Path,help="resolve a shader name from PS4 base and update CPKs")
    parser.add_argument("--checkout",type=Path,default=Path.cwd(),help="NSD3Recomp checkout for --ps4-root")
    args=parser.parse_args()
    if args.ps4_root and args.raw:
        parser.error("--ps4-root expects a Shader definition")
    if args.raw and (args.pass_index is not None or args.stage):
        parser.error("--pass and --stage apply to .shd input")
    if not args.raw and (args.offset is not None or args.length is not None):
        parser.error("--offset and --length require --raw")
    try:
        data=asset_from_dump(args.ps4_root,args.checkout,args.file) if args.ps4_root else args.file.read_bytes()
        if args.raw:
            p=args.offset or 0
            ranges=[(0,"raw",p,len(data)-p if args.length is None else args.length)]
        else:
            ranges=[r for r in stages(data) if (args.pass_index is None or r[0]==args.pass_index)
                    and (args.stage is None or r[1]==args.stage)]
        if not ranges:
            raise ValueError("no matching program")
        for i,kind,p,n in ranges:
            print(f"; pass {i} {kind}  file+0x{p:x}  {n} bytes")
            for ins in decode(data,p,n):
                words=" ".join(f"{w:08x}" for w in ins.words)
                print(f"{ins.pc:08x}  +{ins.pc-p:04x}  {words:<17}  {ins.name} {', '.join(ins.args)}".rstrip())
    except (ValueError,OSError) as exc:
        parser.exit(1,f"gcn7: {exc}\n")

if __name__=="__main__":
    main()
