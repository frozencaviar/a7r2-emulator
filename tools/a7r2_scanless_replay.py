#!/usr/bin/env python3
"""Replay the 4.01 AF window handoff and Scanless comparisons in Unicorn.

Uses a local av-cam.bin. The fixtures isolate availability and quality
decisions after lens eligibility. No camera IO or fabricated phase results.
"""
import argparse
import hashlib
from pathlib import Path
import struct

DIGEST = "a7ba80fca928a77c47d6b99c8f64660992d9f59f4a0852ead1d715aaa1e8b417"
IMAGE = 0x43541000
CODE = 0x4354a000
DATA = 0x440215ac
CFG = 0x50000000
STACK = CFG + 0x800
REJECT = 0x4354ae04
NEXT = 0x4354ae0a


def replay(image, df, ympc, cpeak, csum, gain=100, limits=None):
    from unicorn import Uc, UC_ARCH_ARM, UC_MODE_THUMB, UC_HOOK_CODE
    from unicorn import arm_const as arm

    u = Uc(UC_ARCH_ARM, UC_MODE_THUMB)
    u.mem_map(CODE, 0x2000)
    u.mem_write(CODE, image[CODE - IMAGE:CODE - IMAGE + 0x2000])
    u.mem_map(DATA & ~4095, 4096)
    u.mem_map(CFG, 4096)

    def word(addr, v):
        u.mem_write(addr, struct.pack("<I", v & 0xffffffff))

    # Unit scale makes the three exclusive upper bounds 10, 12 and 15.
    word(CFG + 0x200, 1)
    word(DATA + 0x08, 256)
    word(DATA + 0x0c, gain)
    word(DATA + 0x1c, df)
    word(DATA + 0x24, ympc)
    word(DATA + 0x28, csum)
    word(DATA + 0x2c, cpeak)
    word(STACK + 0x18, 100)
    if limits:
        for offset, v in zip((0xec, 0xe9, 0xea), limits):
            u.mem_write(CFG + offset, bytes([v]))
    u.reg_write(arm.UC_ARM_REG_R3, CFG + 0x200)
    u.reg_write(arm.UC_ARM_REG_R4, CFG)
    u.reg_write(arm.UC_ARM_REG_R11, DATA)
    u.reg_write(arm.UC_ARM_REG_SP, STACK)

    def stop_at_log(cpu, pc, size, opaque):
        cpu.emu_stop()

    u.hook_add(UC_HOOK_CODE, stop_at_log, begin=REJECT, end=REJECT)
    u.emu_start(0x4354b051, NEXT, count=128)
    pc = u.reg_read(arm.UC_ARM_REG_PC)
    if pc == NEXT:
        return "next"
    if pc == REJECT:
        return u.reg_read(arm.UC_ARM_REG_R2)
    raise RuntimeError(f"Unexpected stop at {pc:#x}")


def check(image):
    if hashlib.sha256(image).hexdigest() != DIGEST:
        raise ValueError("Expected the ILCE-7RM2 4.01 av-cam.bin")
    cases = 0

    def expect(expected, *args, **kwargs):
        nonlocal cases
        actual = replay(image, *args, **kwargs)
        if actual != expected:
            raise AssertionError(f"{args} {kwargs}: expected {expected}, got {actual}")
        cases += 1

    for df, y, peak, total in [(9, 153, 2000, 6000), (10, 77, 3000, 9000),
                               (12, 26, 4000, 12000), (14, 26, 4000, 12000)]:
        expect("next", df, y, peak, total)
        expect("next", -df, y, peak, total)
        expect(7, df, y + 1, peak, total)
        expect(8, df, y, peak - 1, total)
        expect(9, df, y, peak, total - 1)
        expect(10, df, y, peak, total, gain=99)
    for df in (-15, 15):
        expect(5, df, 0, 5000, 15000)
    expect("next", 0, 19, 400, 500, limits=(19, 4, 5))
    expect(8, 0, 19, 399, 500, limits=(19, 4, 5))
    expect(9, 0, 19, 400, 499, limits=(19, 4, 5))
    return cases


def check_windows(image):
    """Replay the original selector up to the nine-window call or early exit."""
    if hashlib.sha256(image).hexdigest() != DIGEST:
        raise ValueError("Expected the ILCE-7RM2 4.01 av-cam.bin")
    from unicorn import Uc, UC_ARCH_ARM, UC_MODE_THUMB, UC_HOOK_CODE
    from unicorn import arm_const as arm

    code, source, flag = 0x437da000, 0x44023d94, 0x4415c436
    result, frame = CFG + 0x100, CFG + 0x1000
    cases = [(1, 0, 0, False), (1, frame, -1, False),
             (1, frame, 0, True), (1, frame, 27, True), (3, 0, 0, False)]
    for mode, ptr, index, available in cases:
        u = Uc(UC_ARCH_ARM, UC_MODE_THUMB)
        u.mem_map(code, 4096)
        u.mem_write(code, image[code - IMAGE:code - IMAGE + 4096])
        u.mem_map(CFG, 0x5000)
        u.mem_map(source & ~4095, 4096)
        u.mem_map(flag & ~4095, 4096)
        u.mem_write(source, struct.pack("<I", ptr))
        u.mem_write(frame + 0x3388, struct.pack("<i", index))
        u.mem_write(result, b"\xa5" * 0x140)
        u.reg_write(arm.UC_ARM_REG_R0, result)
        u.reg_write(arm.UC_ARM_REG_R1, mode)
        u.reg_write(arm.UC_ARM_REG_R2, CFG + 0x400)
        u.reg_write(arm.UC_ARM_REG_R3, 0)
        u.reg_write(arm.UC_ARM_REG_SP, STACK)

        def stop(cpu, pc, size, opaque):
            cpu.emu_stop()

        for pc in (0x437da5c8, 0x437da5ea):
            u.hook_add(UC_HOOK_CODE, stop, begin=pc, end=pc)
        u.emu_start(0x437da4a1, 0, count=256)
        end = u.reg_read(arm.UC_ARM_REG_PC)
        if available:
            sp = u.reg_read(arm.UC_ARM_REG_SP)
            if end != 0x437da5c8 or u.mem_read(sp, 4) != struct.pack("<I", 9):
                raise AssertionError("Expected dispatch to the nine-window routine")
        else:
            if end != 0x437da5ea or u.reg_read(arm.UC_ARM_REG_R0) != 2:
                raise AssertionError("Expected selector status 2")
            for i in range(9):
                slot = result + 32 * i
                for offset, expected in [(0x14, 0x8000), (0x18, 0), (0x30, 0)]:
                    if u.mem_read(slot + offset, 4) != struct.pack("<I", expected):
                        raise AssertionError(f"Missing fallback at window {i} +{offset:#x}")
    return len(cases)


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("avcam", type=Path)
    args = ap.parse_args()
    try:
        image = args.avcam.read_bytes()
        cases = check(image)
        windows = check_windows(image)
    except ImportError:
        ap.error("Install the optional Python package unicorn 2.x")
    except (OSError, ValueError) as exc:
        ap.error(str(exc))
    print(f"{cases} Scanless comparisons and {windows} window cases passed. "
          "Whole-camera PDAF remains unverified.")


if __name__ == "__main__":
    main()
