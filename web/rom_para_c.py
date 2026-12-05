#!/usr/bin/env python3
# The ROM as a C array for the browser version (WebAssembly has no ".incbin" like rom_data.S).
# usage: rom_para_c.py rom.bin saida.c
import sys
data = open(sys.argv[1], "rb").read()
with open(sys.argv[2], "w") as f:
    f.write("/* gerado pelo NativeBoy Studio */\n")
    f.write("const unsigned char nb_rom_data[%d] __attribute__((aligned(16))) = {\n" % len(data))
    for i in range(0, len(data), 24):
        f.write(",".join(str(b) for b in data[i:i + 24]) + ",\n")
    f.write("};\nconst unsigned int nb_rom_size = %d;\n" % len(data))
