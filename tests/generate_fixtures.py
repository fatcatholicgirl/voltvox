#!/usr/bin/env python3
"""Write the portable .fst fixtures used by test_fst. Safe to re-run."""
from pathlib import Path
import struct

ROOT = Path(__file__).resolve().parent / "fixtures"
ROOT.mkdir(parents=True, exist_ok=True)


def u32(n: int) -> bytes:
    return struct.pack("<I", n)


def i32(n: int) -> bytes:
    return struct.pack("<i", n)


def utf16z(s: str) -> bytes:
    return s.encode("utf-16le") + b"\x00\x00"


def event(eid: int, payload: bytes) -> bytes:
    out = bytes([eid])
    n = len(payload)
    while True:
        b = n & 0x7F
        n >>= 7
        if n:
            out += bytes([b | 0x80])
        else:
            out += bytes([b])
            break
    return out + payload


def d4(order: int, index: int) -> bytes:
    words = [order, index, 2, 0, 320, 0, 0, 0, 0, 0, 0, 0, 0]
    return b"".join(i32(w) for w in words)


def wrap(dt: bytes) -> bytes:
    return b"FLhd" + u32(6) + bytes([0x30, 0x00, 0x6C, 0x00, 0x60, 0x00]) + b"FLdt" + u32(len(dt)) + dt


def compressor_state() -> bytes:
    # 8 int32 words, size 32, matching decodeFruityCompressor
    return b"".join(i32(w) for w in [2, -103, 73, 82, 140, 710, 3, 1])


def delay3_state() -> bytes:
    words = [1, 6000, 2, 0, 0, 400, 3000, 500, 6000, 3000, 1275, 0, 0, 0,
             1, 5260, 2, 3818, 2142, 2485, 0, 0, 60000, 6000, 6000, 0, 6000]
    return b"".join(i32(w) for w in words)


def eq2_state() -> bytes:
    words = [3]
    words += [0, 200, -150, 100, 0, 80, -40]          # gains 1/100 dB
    words += [4523, 25486, 40050, 48000, 54613, 20000, 30000]
    words += [25412] * 7
    words += [6, 6, 6, 6, 6, 3, 7]
    words += [0] * (309 // 4 - len(words))
    raw = b"".join(i32(w) for w in words)
    return raw[:309].ljust(309, b"\x00")


def write(name: str, data: bytes) -> None:
    (ROOT / name).write_bytes(data)
    print(f"wrote {name} ({len(data)} bytes)")


def main() -> None:
    dt = b""
    dt += event(0xC7, b"20.1.1.795\x00")
    dt += event(0xCC, utf16z("Main vocals"))
    dt += event(0xC9, utf16z("Fruity Compressor"))
    dt += event(0xCB, utf16z("Lead"))
    dt += event(0xD4, d4(2, 0))
    dt += event(0xD5, compressor_state())
    dt += event(0xC9, utf16z("Fruity Delay 3"))
    dt += event(0xCB, utf16z("CRAZY ASS EQ"))
    dt += event(0xD4, d4(19, 1))
    dt += event(0xD5, delay3_state())
    dt += event(0xC9, utf16z("Fruity Parametric EQ 2"))
    dt += event(0xCB, utf16z("Air"))
    dt += event(0xD4, d4(2, 2))
    dt += event(0xD5, eq2_state())
    write("chain-delay.fst", wrap(dt))

    dt2 = b""
    dt2 += event(0xC7, b"20.0.1.451\x00")
    dt2 += event(0xCC, utf16z("REC"))
    dt2 += event(0xC9, utf16z("Fruity Delay 3"))
    dt2 += event(0xCB, utf16z("CRAZY ASS EQ"))
    dt2 += event(0xD4, d4(19, 0))
    dt2 += event(0xD5, delay3_state())
    write("delay-only.fst", wrap(dt2))

    good = wrap(dt2)
    # Claim a longer FLdt than the file actually holds.
    truncated = bytearray(good)
    declared = struct.unpack_from("<I", truncated, 18)[0]
    struct.pack_into("<I", truncated, 18, declared + 32)
    write("truncated.fst", bytes(truncated[:-10]))

    (ROOT / "README.md").write_text(
        "Synthetic FL Studio .fst fixtures for the portable unit tests.\n"
        "They are not dumps of personal presets. `truncated.fst` has an FLdt\n"
        "chunk whose declared length runs past the end of the file.\n",
        encoding="utf-8",
    )


if __name__ == "__main__":
    main()
