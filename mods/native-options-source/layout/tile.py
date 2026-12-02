def block_offset(x, y):
    # NVN2 4x4 ASTC, 35 blocks across, four GOBs per tile vertically.
    return ((y // 32 * 9 + x // 4) * 2048 + y % 32 // 8 * 512 +
            (x % 4 // 2) * 256 + y % 8 // 4 * 128 +
            x % 2 * 64 + y % 4 // 2 * 32 + y % 2 * 16)


