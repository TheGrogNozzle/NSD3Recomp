# SPDX-License-Identifier: GPL-3.0-or-later
import struct
import unittest
from gcn7 import decode, stages

def words(*values):
    return struct.pack("<"+"I"*len(values),*values)

class Gcn7Test(unittest.TestCase):
    def one(self,*values):
        data=words(*values)
        ins,=decode(data,0,len(data))
        return ins.name,ins.args

    def test_scalar(self):
        self.assertEqual(self.one(0xbe8003ff,0xcafe),("s_mov_b32",["s0","0x0000cafe"]))
        self.assertEqual(self.one(0xc2c804ff,0x1c0),
                         ("s_buffer_load_dwordx8",["s[16:23]","s[4:7]","0x000001c0"]))
        self.assertEqual(self.one(0xbf8c007f),("s_waitcnt",["vmcnt(15) expcnt(7) lgkmcnt(0)"]))
        self.assertEqual(self.one(0xbf82ffff),("s_branch",["0x0"]))

    def test_vector(self):
        self.assertEqual(self.one(0x7e0002f2),("v_mov_b32",["v0","1.0"]))
        word=(52<<26)|(321<<17)|4
        extra=(256+3)|((256+8)<<9)|((256+13)<<18)
        self.assertEqual(self.one(word,extra),("v_mad_f32",["v4","v3","v8","v13"]))
        self.assertEqual(self.one(0xf8001c0f,2),("exp",["mrt0","v2","v0","en:0xf","compr","done","vm"]))

    def test_memory(self):
        name,args=self.one((60<<26)|(32<<18)|(5<<8),2|(4<<8)|(3<<16)|(2<<21))
        self.assertEqual((name,args),("image_sample",["vdata=v4","vaddr=v2","srsrc=s[12:19]","ssamp=s[8:11]","dmask=0x5"]))

    def test_bad_input(self):
        for data in (words(0xbe8003ff),words(0xffffffff),b"123"):
            with self.assertRaises(ValueError):
                list(decode(data,0,len(data)))
        with self.assertRaises(ValueError):
            list(stages(b"not a shader"))

    def test_stage_extent(self):
        # Test a synthetic pass whose code branches over an early terminator.
        bytecode=words(0xbeeb03ff,2,0xbf820001,0xbf810000,0xbf800000,0xbf810000)
        trailer=b"OrbShdr"+bytes([7])+words(len(bytecode)<<8)+bytes(16)
        stage=bytecode+trailer
        console=words(0,len(stage),0,0)+stage
        header=bytearray(72)
        struct.pack_into("<I",header,0,0xdeadbeef)
        struct.pack_into("<I",header,36,1)
        struct.pack_into("<II",header,56,56,len(console))
        data=header+console
        (_,kind,pc,size),=stages(data)
        self.assertEqual((kind,size),("vs",24))
        ops=list(decode(data,pc,size))
        self.assertEqual(ops[-2].name,"s_nop")
        self.assertEqual(ops[1].args,[hex(pc+16)])

if __name__=="__main__":
    unittest.main()
