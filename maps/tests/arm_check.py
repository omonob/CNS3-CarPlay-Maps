# SPDX-License-Identifier: MIT
"""CPU-only check for our own statically linked media tests, not an ELF loader."""
import hashlib
import json
from pathlib import Path
import re
import sys

from unicorn import Uc, UC_ARCH_ARM64, UC_MODE_ARM, UC_PROT_READ, UC_PROT_WRITE, UC_PROT_EXEC
from unicorn.arm64_const import (UC_ARM64_REG_X0, UC_ARM64_REG_X1, UC_ARM64_REG_X2,
                                UC_ARM64_REG_X3, UC_ARM64_REG_X4, UC_ARM64_REG_LR,
                                UC_ARM64_REG_SP, UC_ARM64_REG_PC)


def replay(blob, body, gap):
    if not 0 < len(body) <= 1024*1024 or not 0 < len(blob) <= 128*1024:
        raise ValueError("unexpected test image or input size")
    cpu = Uc(UC_ARCH_ARM64, UC_MODE_ARM)
    start, end = 0x100000, 0x10fffc
    source, dest = 0x900000, 0xa00000
    cpu.mem_map(start, 0x1000000, UC_PROT_READ | UC_PROT_WRITE)
    cpu.mem_write(start, blob)
    cpu.mem_write(source, body)
    # The link script page-aligns the writable sections. Only test text can execute.
    cpu.mem_protect(start, 0x10000, UC_PROT_READ | UC_PROT_EXEC)
    cpu.mem_protect(source, 0x100000, UC_PROT_READ)
    for reg, val in ((UC_ARM64_REG_SP,0x800000), (UC_ARM64_REG_LR,end),
                     (UC_ARM64_REG_X0,source), (UC_ARM64_REG_X1,len(body)),
                     (UC_ARM64_REG_X2,dest), (UC_ARM64_REG_X3,0x600000),
                     (UC_ARM64_REG_X4,int(gap))):
        cpu.reg_write(reg,val)
    cpu.emu_start(start,end,timeout=30000000)
    length=cpu.reg_read(UC_ARM64_REG_X0)
    if cpu.reg_read(UC_ARM64_REG_PC)!=end or not 0 < length <= 0x600000 or length%1128:
        raise RuntimeError("unfinished AArch64 replay")
    return bytes(cpu.mem_read(dest,length))


def main():
    tag,version,expected = sys.argv[1:]
    if not re.fullmatch(r"[a-zA-Z0-9][a-zA-Z0-9_-]{0,48}",tag) or version not in ("0436","0916","0919"):
        raise ValueError("unexpected local test ID")
    base = Path("build/maps")/tag
    blob=(base/version/"aarch64/arm-test.bin").read_bytes()
    if hashlib.sha256(blob).hexdigest() != expected:
        raise ValueError("test build changed")
    result={}
    for name,gap in (("numbered",0),("fixture",0),("recovery",1),("timed_recovery",2)):
        sample = "numbered" if gap else name
        data = replay(blob,(base/(sample+".dat")).read_bytes(),gap)
        if data != (base/version/"host"/(name+".ts")).read_bytes():
            raise ValueError("ARM and host bytes differ: "+name)
        result[name] = hashlib.sha256(data).hexdigest()
    print(json.dumps(result))


if __name__=="__main__":
    main()
