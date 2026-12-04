"""Build mk9_qol_prompts.bin: pairs of (Xbox icon image, PlayStation icon image)
that MK9 QoL swaps on the GPU when the controller changes.

  python make_prompts.py <MK9 DiscContentPC folder> <PS button library .xxx> <out .bin>

Pairs:
  - the fight button font page: FightingArt's buttons_xenon page and the
    buttons_ps3 page, both already in the PC game's Startup.xxx;
  - the menu icons that differ between the game's ui_c_buttonLib.xxx and a
    PlayStation version of it (e.g. "MKKE Official PS Button Prompts").

File format (little-endian): "MKPR", version 1, count, then per pair:
width, height, D3D format, byte size, Xbox bytes, PlayStation bytes.
"""
import hashlib
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import lzo  # noqa: E402
from upk import Package  # noqa: E402

D3DFMT_DXT5 = 0x35545844
VERSION_472 = 0x002E01D8


def unpack_fully_compressed(data):
    """Packages stored as one stream of LZO blocks (Startup.xxx)."""
    tag, block, csize, usize = struct.unpack_from('<IIII', data, 0)
    n = (usize + block - 1) // block
    sizes = [struct.unpack_from('<II', data, 16 + 8 * i) for i in range(n)]
    pos = 16 + 8 * n
    out = bytearray()
    for c, u in sizes:
        out += lzo.decompress(data[pos:pos + c], u)
        pos += c
    return bytes(out)


def unpack_chunked(data):
    """Packages with a normal header and compressed chunks listed in it."""
    o = 0x14                                  # tag, version, header size, "  KM", 0x3E
    folder_len = struct.unpack_from('<i', data, o)[0]
    o += 4 + folder_len + 32                  # flags + 6 table fields + depends
    o += 4 + 16 + 4 + 4                       # generations (none), guid, engine, cooker
    flags, count = struct.unpack_from('<II', data, o)
    o += 8
    if flags == 0 or count == 0:
        return data
    chunks = [struct.unpack_from('<4I', data, o + 16 * i) for i in range(count)]
    total = chunks[-1][0] + chunks[-1][1]
    out = bytearray(total)
    out[:chunks[0][0]] = data[:chunks[0][0]]
    for uo, us, co, cs in chunks:
        out[uo:uo + us] = unpack_fully_compressed(data[co:co + cs])[:us]
    return bytes(out)


def mip0(pkg_data, export, width, height):
    """The DXT5 level-0 image of a Texture2D export (just before SizeX/SizeY)."""
    size = width * height
    d = pkg_data[export['off']:export['off'] + export['size']]
    return d[-size - 8:-8]


def main():
    game, ps_lib, out_path = sys.argv[1], sys.argv[2], sys.argv[3]
    pairs = []

    # Fight button font: Xbox page and PS3 page, both in Startup.xxx.
    startup = unpack_fully_compressed(open(os.path.join(game, 'Asset', 'Startup.xxx'), 'rb').read())
    pk = Package(startup, '<')
    fonts = {pk.exports[i]['name']: i + 1 for i, e in enumerate(pk.exports)
             if pk.class_name(e['cls']) == 'Font' and e['name'] in ('buttons_xenon', 'buttons_ps3')}
    pages = {}
    for e in pk.exports:
        if pk.class_name(e['cls']) == 'Texture2D' and e['outer'] in fonts.values():
            for name, idx in fonts.items():
                if e['outer'] == idx:
                    pages[name] = mip0(startup, e, 256, 256)
    pairs.append((256, 256, pages['buttons_xenon'], pages['buttons_ps3']))

    # Menu icons: textures that differ between the game's library and the PS one.
    orig = unpack_chunked(open(os.path.join(game, 'Asset', 'ui_c_buttonLib.xxx'), 'rb').read())
    ps = unpack_chunked(open(ps_lib, 'rb').read())
    po, pp = Package(orig, '<'), Package(ps, '<')
    for a, b in zip(po.exports, pp.exports):
        if po.class_name(a['cls']) != 'Texture2D' or a['size'] != 16664:
            continue
        xa, xb = mip0(orig, a, 128, 128), mip0(ps, b, 128, 128)
        if xa != xb:
            pairs.append((128, 128, xa, xb))
            print('menu icon', a['name'])

    with open(out_path, 'wb') as f:
        f.write(b'MKPR' + struct.pack('<II', 1, len(pairs)))
        for w, h, xbox, playstation in pairs:
            f.write(struct.pack('<4I', w, h, D3DFMT_DXT5, len(xbox)) + xbox + playstation)
    print('wrote', out_path, len(pairs), 'pairs',
          hashlib.md5(open(out_path, 'rb').read()).hexdigest()[:10])


if __name__ == '__main__':
    main()
