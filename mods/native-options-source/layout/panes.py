"""Build the Graphics panes into the installed title layout using the game's own settings row."""
import struct

def sections(layout):
    offset = struct.unpack_from('<H', layout, 6)[0]
    while offset < len(layout):
        size = struct.unpack_from('<I', layout, offset + 4)[0]
        if size < 8 or offset + size > len(layout):
            raise ValueError('Invalid layout section')
        yield layout[offset:offset + size]
        offset += size

def pane(parts, name):
    return next(v for v in parts if v[12:36].split(b'\0')[0] == name)

def named(template, name, x, y, width, height):
    v = bytearray(template)
    v[12:36] = name.encode().ljust(24, b'\0')
    struct.pack_into('<6f', v, 44, x, y, 0, 0, 0, 0)
    struct.pack_into('<4f', v, 68, 1, 1, width, height)
    return v

def build(title, rule):
    parts = list(sections(title))
    # Replace our previous subtree when updating an already patched installation.
    for start, v in enumerate(parts):
        if v[:4] == b'pan1' and v[12:36].split(b'\0')[0] == b'N_PCGraphics':
            if parts[start+1][:4] != b'pas1': raise ValueError('Invalid Graphics subtree')
            depth = 0
            for end in range(start+1,len(parts)):
                tag = parts[end][:4]
                depth += int(tag == b'pas1') - int(tag == b'pae1')
                if depth == 0: break
            else: raise ValueError('Unclosed Graphics subtree')
            del parts[start:end+1]
            break
    donor = pane(sections(rule), b'T_TextC_00')
    existing = pane(parts, b'T_StickerGet_00')
    text_material = existing[88:90]
    panel = named(pane(parts, b'RootPane'), 'N_PCGraphics', 0, 0, 1920, 1080)
    panel[8] &= ~1
    bg = named(pane(parts, b'P_BG_00'), 'P_PCBackdrop', 0, 0, 1920, 1080)
    bg[8:11] = bytes((1, 0, 255))
    extra = [panel, b'pas1\x08\0\0\0', bg]
    def text(name, x, y, width, size, align, height=78):
        v = named(donor, name, x, y, width, height)
        # The donor has a trailing inline UTF-16 string, no separate reference.
        off = struct.unpack_from('<I', v, 100)[0]
        v = v[:off] + bytes(4)
        struct.pack_into('<I', v, 4, len(v))
        struct.pack_into('<HH', v, 84, 4096, 2)
        v[88:90] = text_material
        v[92] = align
        struct.pack_into('<2f', v, 112, size, size)
        extra.append(v)
    text('T_PCHeading', 0, 370, 1640, .94, 0)
    for i in range(5):
        text(f'T_PCLabel{i}', -402, 250-i*101, 810, .52, 1, 98)
        text(f'T_PCValue{i}', 437, 250-i*101, 780, .48, 2, 98)
    text('T_PCNote', 0, -300, 1680, .42, 0, 184)
    text('T_PCHelp', 0, -447, 1680, .46, 0)
    extra.append(b'pae1\x08\0\0\0')
    end = max(i for i,v in enumerate(parts) if v[:4] == b'pae1')
    parts[end:end] = extra
    out = bytearray(title[:20] + b''.join(parts))
    struct.pack_into('<IH', out, 12, len(out), len(parts))
    if len(list(sections(out))) != len(parts):
        raise ValueError('Graphics layout failed validation')
    return bytes(out)

def patch_archive(blob, donor, zstd):
    from game_texts import sarc_read
    data = zstd.decompress(blob)
    start, nodes, files = sarc_read(data)
    out = bytearray(data[:start])
    layouts = [key for key in files if key.endswith('.bflyt')]
    if len(layouts) != 1:
        raise ValueError('Expected one title layout')
    current = files[layouts[0]]
    updated = build(current, donor)
    if current == updated:
        return blob
    for node, key in nodes:
        out += bytes(-len(out) % (4096 if key.endswith('.bntx') else 16))
        begin = len(out) - start
        out += updated if key == layouts[0] else files[key]
        struct.pack_into('<II', out, node+8, begin, len(out)-start)
    out += bytes(-len(out)%16)
    struct.pack_into('<I', out, 8, len(out))
    return zstd.compress(bytes(out), level=9)
