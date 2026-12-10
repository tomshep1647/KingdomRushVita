#!/bin/sh
# 32-bit x86 host compiler for LuaJIT's build tools (minilua, buildvm) when cross-compiling for the 32-bit Vita.
# The machine has no gcc-multilib and no root, so `make sysroot32` unpacks Ubuntu's own i386 libc/libgcc packages
# (apt-get download, no install) into third_party/src/sysroot32 and this links the tools statically against them.
S="$(cd "$(dirname "$0")/.." && pwd)/third_party/src/sysroot32"
G="$S/usr/lib/gcc/x86_64-linux-gnu/15/32"
exec gcc -m32 -static -idirafter /usr/include/x86_64-linux-gnu -idirafter "$S/usr/include/x86_64-linux-gnu" -B"$S/usr/lib32" -B"$G" -L"$S/usr/lib32" -L"$G" "$@"
