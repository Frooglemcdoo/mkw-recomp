"""Build a title artwork overlay from the two original 1.8.0 layout archives."""
import argparse
import hashlib
import struct
from pathlib import Path
from tempfile import TemporaryDirectory

from tile import block_offset
from cog import blocks as cog_blocks
from title_layout import add_pane, zstd

OLD = b"TitleOptionBtn_00"
NEW = b"TitleOptionCog_00"
SUFFIX = ".Nin_Ounce_NVN2.blarc.zs"


def sha(data):
    return hashlib.sha256(data).hexdigest()


def child_layout(data):
    layout = bytearray(data)
    text = layout.index(b"txt1")
    caption = "Options\0".encode("utf-16le")
    offset = struct.unpack_from("<I", layout, text + 100)[0]
    end = text + struct.unpack_from("<I", layout, text + 4)[0]
    # The caption is the last field in the native text pane.
    assert text + offset + 12 == end
    layout[text + offset:end] = caption
    struct.pack_into("<HH", layout, text + 84, len(caption), len(caption))
    struct.pack_into("<I", layout, text + 4, offset + len(caption))
    textures = layout.index(b"txl1")
    end = textures + struct.unpack_from("<I", layout, textures + 4)[0]
    names = layout[textures:end].replace(b"None1x1^s\0", b"TitleOptionBtn_02^w\0")
    names += bytes(-len(names) % 4)
    struct.pack_into("<I", names, 4, len(names))
    layout[textures:end] = names
    material = layout.index(b"mat1")
    icon = material + struct.unpack_from("<I", layout, material + 12)[0]
    scales = layout.index(struct.pack("<ff", 1.45, 1.45), icon, icon + 104)
    struct.pack_into("<ff", layout, scales, 1.2, 1.2)
    struct.pack_into("<I", layout, 12, len(layout))
    return layout


def child_archive(source, blocks):
    if sha(source) != "2ea420aaf326d85fe99698d27fcbfa157aa26cfa515fff40a4348c67601d1ade":
        raise ValueError("Expected the verified 1.8.0 TitleOptionBtn_00 archive")
    if len(blocks) != 35 * 35 * 16:
        raise ValueError("Invalid 140x140 ASTC artwork")
    base = struct.unpack_from("<I", source, 12)[0]
    count = struct.unpack_from("<H", source, 26)[0]
    pool = 40 + count * 16
    out = bytearray(source[:base].replace(OLD, NEW))
    nodes = []
    for i in range(count):
        _, attr, lo, hi = struct.unpack_from("<4I", source, 32 + 16 * i)
        pos = pool + 4 * (attr & 0xffffff)
        name = bytes(out[pos:out.index(0, pos)])
        data = bytearray(source[base + lo:base + hi])
        if name.endswith(b".bflyt"):
            data = child_layout(data)
        elif name.endswith(b"_TexturePattern.bflan"):
            pattern = data.index(b"FLTP")
            for i_key in range(3):
                struct.pack_into("<H", data, pattern + 28 + i_key * 8, 2)
            # Use Manual's texture scale for all three keys of both axes.
            scale = struct.pack("<f", 1.45)
            data = data.replace(scale, struct.pack("<f", 1.2))
        elif name.endswith(b".bntx"):
            table = struct.unpack_from("<Q", data, 0xa78 + 0x70)[0]
            start = struct.unpack_from("<Q", data, table)[0]
            for y in range(35):
                for x in range(35):
                    address = start + block_offset(x, y)
                    p = (35 * y + x) * 16
                    data[address:address + 16] = blocks[p:p + 16]
        alignment = 4096 if name.endswith(b".bntx") else 16
        out.extend(bytes(-len(out) % alignment))
        lo = len(out) - base
        out.extend(data)
        key = 0
        for c in name:
            key = (key * 101 + c) & 0xffffffff
        nodes.append((key, attr, lo, len(out) - base))
    for i, node in enumerate(sorted(nodes)):
        struct.pack_into("<4I", out, 32 + 16 * i, *node)
    out.extend(bytes(-len(out) % 16))
    struct.pack_into("<I", out, 8, len(out))
    return out


def build(title, button, output):
    parent = title.read_bytes()
    original = button.read_bytes()
    icon = cog_blocks()
    items = [
        ("MenuPlayModeSelect_00", add_pane(zstd.decompress(parent)), sha(parent)),
        (NEW.decode(), child_archive(zstd.decompress(original), icon), "-"),
    ]
    if output.exists():
        raise FileExistsError(f"Choose a new overlay directory: {output}")
    with TemporaryDirectory(dir=output.parent) as tmp:
        stage = Path(tmp) / "overlay"
        (stage / "Layout").mkdir(parents=True)
        lines = []
        for stem, data, previous in items:
            name = "Layout/" + stem + SUFFIX
            blob = zstd.compress(bytes(data))
            (stage / name).write_bytes(blob)
            lines.append(f"{name}\t{len(blob)}\t{sha(blob)}\t{previous}\n")
        (stage / "manifest.tsv").write_bytes("".join(lines).encode())
        stage.rename(output)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for arg in ("title", "button", "output"):
        parser.add_argument(arg, type=Path)
    args = parser.parse_args()
    build(args.title, args.button, args.output)
