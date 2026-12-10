#!/usr/bin/env python3
"""lj20to21.py - convert LuaJIT 2.0 bytecode dumps (format version 1) to LuaJIT 2.1 dumps (version 2, no FR2).

LuaJIT 2.1 refuses version-1 dumps. The two formats are the same (header, prototypes, constants, debug info,
proto flags and variable-name tables all match); 2.1 only inserted opcodes, so the instruction numbers move:
  ISTYPE, ISNUM after ISF (+2 from MOV on), TGETR after TGETB (+3 from TSETV on), TSETR after TSETM (+4 from CALLM on).
The converted dump only loads in a 2.1 build without FR2 (32-bit targets like the Vita; on x64 GC64 must be off).

Usage: lj20to21.py IN OUT   or   lj20to21.py --tree SRC_DIR DST_DIR (every .lua that is bytecode; others copied)
Game files are converted on the owner's machine only (build/), never committed.
"""
import os
import shutil
import sys

# 2.0 opcode -> 2.1 opcode (93 opcodes in 2.0, 97 in 2.1)
def remap(op):
    if op <= 15:            # ISLT .. ISF
        return op
    if op <= 56:            # MOV .. TGETB
        return op + 2
    if op <= 60:            # TSETV .. TSETM
        return op + 3
    if op <= 92:            # CALLM .. FUNCCW
        return op + 4
    raise ValueError("opcode %d is not a LuaJIT 2.0 opcode" % op)


def uleb(b, i):
    v = s = 0
    while True:
        c = b[i]
        i += 1
        v |= (c & 0x7f) << s
        s += 7
        if c < 0x80:
            return v, i


def convert(data):
    b = bytearray(data)
    if b[:3] != b"\x1bLJ":
        raise ValueError("not a LuaJIT bytecode dump")
    if b[3] != 1:
        raise ValueError("dump version %d, expected 1 (LuaJIT 2.0)" % b[3])
    b[3] = 2
    flags, i = uleb(b, 4)
    if flags & ~0x07:
        raise ValueError("unknown dump flags 0x%x" % flags)
    be = flags & 1
    strip = flags & 2
    if not strip:
        n, i = uleb(b, i)
        i += n                      # chunk name
    nproto = 0
    while True:
        plen, i = uleb(b, i)
        if plen == 0:
            break
        end = i + plen
        j = i + 4                   # flags, numparams, framesize, numuv
        _, j = uleb(b, j)           # numkgc
        _, j = uleb(b, j)           # numkn
        numbc, j = uleb(b, j)
        if not strip:
            sizedbg, j = uleb(b, j)
            if sizedbg:
                _, j = uleb(b, j)   # firstline
                _, j = uleb(b, j)   # numline
        for k in range(numbc):
            p = j + 4 * k + (3 if be else 0)   # the opcode is the instruction's low byte
            b[p] = remap(b[p])
        i = end
        nproto += 1
    if i != len(b):
        raise ValueError("%d trailing bytes after the last prototype" % (len(b) - i))
    return bytes(b), nproto


def main(argv):
    if len(argv) == 4 and argv[1] == "--tree":
        src, dst = argv[2], argv[3]
        nconv = ncopy = nproto = 0
        for root, _, files in os.walk(src):
            for f in files:
                s = os.path.join(root, f)
                d = os.path.join(dst, os.path.relpath(s, src))
                os.makedirs(os.path.dirname(d), exist_ok=True)
                with open(s, "rb") as fh:
                    data = fh.read()
                if f.endswith(".lua") and data[:3] == b"\x1bLJ":
                    out, n = convert(data)
                    with open(d, "wb") as fh:
                        fh.write(out)
                    nconv += 1
                    nproto += n
                else:
                    shutil.copyfile(s, d)
                    ncopy += 1
        print("lj20to21: %d bytecode files converted (%d prototypes), %d other files copied" % (nconv, nproto, ncopy))
    elif len(argv) == 3:
        with open(argv[1], "rb") as fh:
            out, n = convert(fh.read())
        with open(argv[2], "wb") as fh:
            fh.write(out)
        print("lj20to21: %d prototypes" % n)
    else:
        sys.stderr.write(__doc__)
        return 2
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
