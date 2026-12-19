#!/bin/sh
# The Q2's binary and the zip: dist/magic8.zip holds .magic8/q2app and .magic8/q2-magic8.
# Needs clang and ld.lld (no MIPS sysroot: the program makes its own syscalls). The artwork in
# assets/ comes from tools/assets.py (Pillow and numpy), run after changing assets/reference.png.
set -e
cd "$(dirname "$0")"
rm -rf dist && mkdir -p dist/.magic8
clang --target=mipsel-linux-gnu -march=mips32r2 -mabi=32 -mfp64 -mnan=2008 -mabs=2008 \
    -mno-abicalls -fno-pic -G0 -ffreestanding -fno-builtin -fno-stack-protector \
    -fno-unwind-tables -fno-asynchronous-unwind-tables -fno-math-errno -O2 -Wall -Wextra -Werror \
    -c magic8.c -o dist/magic8.o
ld.lld -m elf32ltsmip -static -e __start --gc-sections -s -z noexecstack dist/magic8.o -o dist/.magic8/q2-magic8
cp q2app dist/.magic8/
(cd dist && zip -qr magic8.zip .magic8)
echo dist/magic8.zip
