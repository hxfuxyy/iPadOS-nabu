#!/usr/bin/env python3
"""LLVM bitcode files as static C arrays: `python3 -I tools/bc-c-array.py NAME=FILE.bc ... > out/gen/HEADER.h`."""
import sys

print("#pragma once\n\n#include <stdint.h>\n")
for arg in sys.argv[1:]:
    name, path = arg.split("=", 1)
    data = open(path, "rb").read()
    if data[:4] not in (b"BC\xc0\xde", b"\xde\xc0\x17\x0b"):
        sys.exit(f"{path}: not LLVM bitcode")
    print(f"static const uint8_t {name}[] = {{")
    for i in range(0, len(data), 16):
        print("\t" + ", ".join(f"0x{b:02x}" for b in data[i:i + 16]) + ",")
    print("};\n")
