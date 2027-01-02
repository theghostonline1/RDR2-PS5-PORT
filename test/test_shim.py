#!/usr/bin/env python3
"""NeoEnabler's launch hook itself (the bytes in src/neoenabler/step_shim_data.h), run in an emulator the way
ShellCore runs it. The C test only follows the mailbox; this one shows what the bytes do with it."""
import os, re, struct, sys
try:
    from unicorn import Uc, UC_ARCH_X86, UC_MODE_64, UC_HOOK_CODE
    from unicorn.x86_const import *
except ImportError:
    print("not run: needs the Python module unicorn")
    sys.exit(0)

text = open(os.path.join(os.path.dirname(__file__), "../src/neoenabler/step_shim_data.h")).read()
code = bytes(int(x, 16) for x in re.search(r"step_code\[\] = \{(.*?)\}", text, re.S)[1].split(","))
at = {k: int(v) for k, v in re.findall(r"#define MS_(\w+) (\d+)", text)}
SHIM, ORIGINAL, REQUEST, STACK, END = 0x10000, 0x20000, 0x30000, 0x80000, 0x40000
bad = done = 0


def check(name, ok):
    global bad, done
    done += 1
    if not ok:
        bad += 1
        print("FAIL", name)


def start(enabled, answers=(), category=0xF000, result=0, cycles=1 << 62):
    """One game start through the hook. answers: what the payload writes each time the hook has reached a phase."""
    u = Uc(UC_ARCH_X86, UC_MODE_64)
    for base in (SHIM, ORIGINAL, REQUEST, END):
        u.mem_map(base, 0x1000)
    u.mem_map(STACK - 0x4000, 0x8000)
    u.mem_write(SHIM, code)
    u.mem_write(ORIGINAL, b"\xb8" + struct.pack("<i", result) + b"\xc3")  # mov eax, result; ret
    u.mem_write(END, b"\x90")
    u.mem_write(REQUEST, struct.pack("<I", category) + b"CUSA08519\0")
    put = lambda k, v: u.mem_write(SHIM + at[k], struct.pack("<I", v))
    get = lambda k: struct.unpack("<I", u.mem_read(SHIM + at[k], 4))[0]
    u.mem_write(SHIM + at["ORIGINAL"], struct.pack("<Q", ORIGINAL))
    u.mem_write(SHIM + at["WAIT_CYCLES"], struct.pack("<Q", cycles))
    put("ENABLED", enabled)
    left, seen = list(answers), {"calls": 0, "phases": []}

    def each(uc, address, size, _):
        if address == ORIGINAL:
            seen["calls"] += 1
        p = get("PHASE")
        if p and (not seen["phases"] or seen["phases"][-1] != p):
            seen["phases"].append(p)
        if left and p == left[0][0] and get("SEQ"):
            put("COMMAND", left.pop(0)[1])
            put("RESPONSE_SEQ", get("SEQ"))

    u.hook_add(UC_HOOK_CODE, each)
    u.reg_write(UC_X86_REG_RDI, REQUEST)
    u.reg_write(UC_X86_REG_RSP, STACK - 8)
    u.mem_write(STACK - 8, struct.pack("<Q", END))
    u.emu_start(SHIM, END, count=20000)
    seen.update({k.lower(): get(k) for k in ("SEQ", "GATE", "ACTIVE", "PHASE", "EXPIRED")})
    seen["back"] = u.reg_read(UC_X86_REG_RIP) == END
    seen["result"] = struct.unpack("<i", struct.pack("<I", u.reg_read(UC_X86_REG_RAX) & 0xFFFFFFFF))[0]
    seen["title"] = bytes(u.mem_read(SHIM + at["TITLE"], 9))
    return seen


r = start(0)
check("switched off: the start goes through and nobody is told", r["back"] and r["calls"] == 1 and r["seq"] == 0 and not r["phases"])
r = start(1)
check("switched on: the start is held until somebody answers", not r["back"] and r["calls"] == 1 and r["seq"] == 1 and r["phase"] == 1)
check("and says which game it is", r["title"] == b"CUSA08519")
r = start(1, [(1, 1), (2, 3)])
check("claimed, then let go with 8 GiB: held in between, the gate stays shut", r["back"] and r["phases"] == [1, 2, 3] and r["gate"] == 1 and r["active"] == 0)
r = start(1, [(1, 2)])
check("another game is let go at once, the gate open again", r["back"] and r["phases"] == [1, 5] and r["gate"] == 0 and r["active"] == 0)
r = start(1, [(1, 1), (2, 2)])
check("claimed, then refused: let go, the gate open again", r["back"] and r["phases"] == [1, 2, 5] and r["gate"] == 0)
r = start(1, cycles=1)
check("nobody answers in time: the game starts anyway", r["back"] and r["expired"] == 1 and r["gate"] == 0)
r = start(1, category=0x1000)
check("a system window is never held", r["back"] and r["seq"] == 0 and r["gate"] == 0)
r = start(1, [(1, 2)], result=-7)
check("the console's own answer comes through", r["back"] and r["result"] == -7)
print(f"{done - bad}/{done} checks passed")
sys.exit(bad != 0)
