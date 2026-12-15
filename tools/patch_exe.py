#!/usr/bin/env python3
"""Byte patches applied to sh3.exe before recompilation: the parts of ThirteenAG's SilentHill3.WidescreenFix that
change code in the middle of a function (the rest are hand-written functions in src/game/sh3.c). Every site is
checked against the original bytes.

Usage: patch_exe.py game/sh3.exe build/sh3_ws.exe
"""
import struct, sys

BASE = 0x400000
ZERO = 0x68A868        # a 0.0f constant in .rdata
V_BORDER = 0x0EC00000  # sh3.c game_init: the cutscene borders' half height, 0 on a wide screen
CAVE_HEALTH = 0x401ED8  # nop padding after a ret; sh3.c defines sub_00401ED8
LOGO_INSET = 0x0EC00004  # sh3.c game_init: the 4:3 area's left edge in pixels (0.5 on a 4:3 screen)
LOGO_LEFT_MARK = 0xBF00A5A5  # -0.5025f: a left x d3d8.c replaces by the 4:3 area's left edge (up_upload)


def p32(v):
    return struct.pack('<I', v & 0xFFFFFFFF)


def call(at, target):
    return b'\xE8' + struct.pack('<i', target - (at + 5))


# (va, original bytes, replacement, what)
PATCHES = [
    (0x41BB2D, p32(0x68E6D4), p32(ZERO), 'black bars at the sides of the screen'),
    (0x41BE66, p32(0x68E6D4), p32(ZERO), 'black bars at the sides of the screen'),
    (0x41BB4D, p32(0x68A8F0), p32(V_BORDER), 'cutscene borders'),
    (0x5DAFE6, p32(0x100), p32(0x400), 'inventory background width'),
    (0x5DAFEB, p32(-0x100), p32(-0x400), 'inventory background width'),
    (CAVE_HEALTH, b'\x90', b'\xC3', 'cave: health indicator position'),
    (0x5F1D15, bytes.fromhex('d959e8d9c0'), call(0x5F1D15, CAVE_HEALTH), 'health indicator position'),
    (0x5E82FD, b'\x6a\x00', b'\x6a\x01', 'pause menu box: alpha blending on'),
    (0x5E8390, p32(0xFF000000), p32(0x00000000), 'pause menu box: fully transparent'),
    # From ThirteenAG's SilentHill3.FusionFix (System.ixx): the frame pacing counted a frame late (dec edx where
    # inc edx belongs) and kept falling back from 60 to 30 FPS in gameplay.
    (0x41B5D1, b'\x4a', b'\x42', 'frame pacing: steady 60 FPS'),
    # From FusionFix (Widescreen.ixx): the logos and the credits pictures in the 4:3 area, not stretched over the
    # screen. Their right edge (the target's width minus 0.5) subtracts the inset instead; their left x (-0.5) is a
    # mark the draw path turns into the inset (a value that can't be computed into the immediate before the
    # resolution is known).
    (0x5D7416, p32(0x68A8F0), p32(LOGO_INSET), 'logos: right edge'),
    (0x5D744A, p32(0xBF000000), p32(LOGO_LEFT_MARK), 'logos: left edge, top'),
    (0x5D74B0, p32(0xBF000000), p32(LOGO_LEFT_MARK), 'logos: left edge, bottom'),
    (0x59BE15, p32(0x68A8F0), p32(LOGO_INSET), 'credits: right edge'),
    (0x59BE49, p32(0xBF000000), p32(LOGO_LEFT_MARK), 'credits: left edge, top'),
    (0x59BEAF, p32(0xBF000000), p32(LOGO_LEFT_MARK), 'credits: left edge, bottom'),
]


def main():
    d = bytearray(open(sys.argv[1], 'rb').read())
    for va, old, new, what in PATCHES:
        o = va - BASE  # .text file offsets equal RVAs in this exe
        if d[o:o + len(old)] != old:
            sys.exit(f'{va:#x} ({what}): expected {old.hex()}, found {d[o:o + len(old)].hex()}')
        d[o:o + len(new)] = new
    open(sys.argv[2], 'wb').write(d)
    print(f'{len(PATCHES)} patches -> {sys.argv[2]}')


if __name__ == '__main__':
    main()
