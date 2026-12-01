# SPDX-License-Identifier: GPL-3.0-or-later
"""Regenerate from the pinned shadPS4 checkout, without fetching dependencies."""
import re
import sys
from pathlib import Path
frontend = Path(sys.argv[1]) / 'src/shader_recompiler/frontend'
formats = (frontend / 'format.cpp').read_text()
enums = (frontend / 'opcodes.h').read_text()
lines = ['# SPDX-FileCopyrightText: Copyright 2024 shadPS4 Emulator Project',
         '# SPDX-License-Identifier: GPL-2.0-or-later',
         '# Adapted from frontend/opcodes.h and frontend/format.cpp. See README.md.',
         '# encoding opcode mnemonic sources destinations source_type destination_type']
for family, body in re.findall(r'enum class Opcode([A-Z0-9]+) : u32 \{(.*?)\};', enums, re.S):
    if family=='VOP3P':continue
    fmt = formats.split('InstructionFormat'+family+' =',1)[1].split('};',1)[0]
    meta = {int(i):(ns,nd,st,dt) for i,ns,nd,st,dt in re.findall(
        r'//\s*(\d+)\s*=\s*\w+\s*\{InstClass::\w+,\s*InstCategory::\w+,\s*(\d+),\s*(\d+),\s*ScalarType::(\w+),\s*ScalarType::(\w+)',fmt)}
    seen=set()
    for name,value in re.findall(r'^\s*(\w+)\s*=\s*(\d+),', body,re.M):
        i=int(value)
        if name.startswith('OP_RANGE') or i in seen or (family=='VOP3' and i>=512):continue
        seen.add(i)
        lines.append(' '.join((family,value,name.lower(),*meta.get(i,('-','-','-','-')))))
Path(__file__).with_name('opcodes.tsv').write_text('\n'.join(lines)+'\n')
