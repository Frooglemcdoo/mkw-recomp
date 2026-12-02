"""Create the fourth shortcut pane in the verified 1.8.0 title archive."""
import argparse
import hashlib
import struct
from pathlib import Path

try:
    from compression import zstd
except ImportError:
    import zstandard as zstd


def add_pane(archive):
    digest = hashlib.sha256(archive).hexdigest()
    if digest != "f9c8363eef3a47a2c416d447f908913c82d72e46d4f2c0eb8bef6d80af567845":
        raise ValueError("Expected the original Mario Kart World 1.8.0 title archive")
    out = bytearray(archive)
    data_base = struct.unpack_from("<I", archive, 12)[0]
    # This verified archive places the title layout and StickerIn animation
    # consecutively, followed by alignment padding before the texture.
    layout_node = 32 + 5 * 16
    anim_node = layout_node + 16
    start, end = struct.unpack_from("<II", archive, layout_node + 8)
    anim_start, anim_end = struct.unpack_from("<II", archive, anim_node + 8)
    layout = bytearray(archive[data_base + start:data_base + end])
    # The screenshot places the first disc about 100 layout units to the
    # right of Wireless Play. Its six-degree parent also owns the stickers.
    shift = -100.0
    struct.pack_into("<f", layout, 0xb00 + 44, -554.0 + shift)
    for index in (0, 3):  # Out / In in this version's checked SARC
        lo, hi = struct.unpack_from("<II", archive, 40 + 16 * index)
        animation = archive[data_base + lo:data_base + hi]
        track = animation.index(b"FLPA", animation.index(b"N_Option_00"))
        for key in (track + 28, track + 40):
            value = struct.unpack_from("<f", animation, key)[0]
            if value not in (-554.0, -800.0):
                raise ValueError("Unexpected shortcut transition key")
            struct.pack_into("<f", out, data_base + lo + key, value + shift)
    pane = bytearray(layout[0xc44:0xcb8])
    pane = pane.replace(b"TitleOptionBtn_00", b"TitleOptionCog_00")
    pane[12:20] = b"L_Btn_07"
    struct.pack_into("<ff", pane, 44, 337, -17)
    layout[0xcb8:0xcb8] = pane
    struct.pack_into("<I", layout, 12, len(layout))
    count = struct.unpack_from("<H", layout, 16)[0]
    struct.pack_into("<H", layout, 16, count + 1)
    new_anim = (start + len(layout) + 15) & ~15
    anim = archive[data_base + anim_start:data_base + anim_end]
    out[data_base + new_anim:data_base + new_anim + len(anim)] = anim
    out[data_base + start:data_base + new_anim] = layout.ljust(new_anim - start, b"\0")
    struct.pack_into("<I", out, layout_node + 12, start + len(layout))
    struct.pack_into("<II", out, anim_node + 8, new_anim, new_anim + len(anim))
    return bytes(out)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("original", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    encoded = zstd.compress(add_pane(zstd.decompress(args.original.read_bytes())))
    with args.output.open("xb") as stream:
        stream.write(encoded)
