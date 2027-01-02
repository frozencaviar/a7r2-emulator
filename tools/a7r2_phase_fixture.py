#!/usr/bin/env python3
"""Create a separate private 4.01 QEMU NAND with local phase calibration."""
import argparse
import os
from pathlib import Path
import shutil
import struct
import tempfile

from prepare_a7r2 import FW, provision
from synth_a7r2 import NAND_SIZE, build

PSD_SIZE = 0x287000


def read_settings_psd(data):
    """Read only the PSD.BIN short entry in the observed ILCE-7RM2 FAT12 layout."""
    if (len(data) != 0xd00000 or
            struct.unpack_from("<HBHBHH", data, 11) != (512, 32, 1, 1, 512, 26624) or
            struct.unpack_from("<H", data, 22)[0] != 3):
        raise ValueError("Expected a 4.01 FAT12 settings partition")
    root, start, block = 4 * 512, 36 * 512, 32 * 512
    for pos in range(root, start, 32):
        if not data[pos]:
            break
        if data[pos:pos+11].upper() != b"PSD     BIN" or data[pos+11] & 0x18:
            continue
        cluster, size = struct.unpack_from("<HI", data, pos + 26)
        if size != PSD_SIZE:
            raise ValueError("Unexpected PSD length")
        out, seen = bytearray(), set()
        while len(out) < size:
            offset = start + (cluster - 2) * block
            if cluster in seen or cluster < 2 or offset + block > len(data):
                raise ValueError("Invalid PSD cluster chain")
            seen.add(cluster)
            out.extend(data[offset:offset+block])
            pair = struct.unpack_from("<H", data, 512 + cluster * 3 // 2)[0]
            cluster = (pair >> (4 if cluster & 1 else 0)) & 0xfff
        if cluster < 0xff8:
            raise ValueError("Expected end of PSD cluster chain")
        return bytes(out[:size])
    raise ValueError("No PSD.BIN short entry in settings")


def read_psd(path):
    with path.open("rb") as stream:
        size = os.fstat(stream.fileno()).st_size
        if size == PSD_SIZE:
            data = stream.read()
        elif size == NAND_SIZE:
            stream.seek(0x640000)
            data = read_settings_psd(stream.read(0xd00000))
        else:
            raise ValueError("Supply local psd.bin or a logical 4.01 NAND.BIN")
    if (data[:2] != b"PF" or len(data) != PSD_SIZE or
            struct.unpack_from("<I", data, 8)[0] != len(data)):
        raise ValueError("Expected the observed 4.01 PF header and size")
    return data


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("source", type=Path, help="local psd.bin or logical NAND.BIN")
    ap.add_argument("out", type=Path, help="new, private QEMU NAND path")
    ap.add_argument("--region", default="CX79500_UC2")
    args = ap.parse_args()
    os.umask(0o077)
    out = args.out.absolute()
    if out.exists() or out.is_symlink():
        ap.error("Choose a new output path")
    try:
        psd = read_psd(args.source)
        with tempfile.TemporaryDirectory(dir=out.parent) as temporary:
            work = Path(temporary)
            logical = work / "logical.bin"
            build(FW, logical, args.region, psd=psd)
            result = provision(work, logical)
            with result.open("rb") as src, out.open("xb") as dst:
                try:
                    shutil.copyfileobj(src, dst)
                    dst.flush()
                except BaseException:
                    out.unlink(missing_ok=True)
                    raise
    except (OSError, ValueError, RuntimeError) as exc:
        ap.error(str(exc))
    print(f"Private calibration fixture ready at {out}")


if __name__ == "__main__":
    main()
