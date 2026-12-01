#!/usr/bin/env python3
"""Make a camera's colour tuning, as libhakios-media's processor reads it (components/camera/src/camera_isp.c,
isp_load_tuning), out of the camera's tuning file of Android's camera stack
(/vendor/lib64/camera/com.qti.tuned.<name>.bin of the phone: the vendor's, kept in fw-camera/ and never in
the repository; so is what this makes of it).

usage: camtuning.py TUNED.bin OUT.isp     (camtuning.py TUNED.bin -   lists what is there only)

The tuning file starts with "QTI Chromatix Header" and uses Parameter Parser V3.0.1 or V1.3.1.
It contains a table of symbols { id, name[32], kind, ?, parent, offset, size }
and the data they point into. Two of its modules are taken, each as Chromatix keeps it -- a tree whose
first level is the flash (led_idx_data: 0 without one, the only one taken), the next the scene's light
(aec_data: from a lux index to another, Qualcomm's measure of how dark the scene is: higher is darker),
the last the light's colour temperature (cct_data: from a CCT to another, in kelvin):

  cc13 (the colour matrix, IPE's): per light and temperature a 3x3 matrix from the sensor's colours,
       white balanced, to linear sRGB, by rows R, G, B (each row sums to 1)
  lsc34 (lens shading): per light and temperature a gain for each of R, Gr, Gb and B at each point of
       a 17 x 13 grid laid over the sensor (corners on its corners, rows from the top)

and, of its white balance (Qualcomm's AWB), the reference lights (refPtV1): ten of them for every camera
of this phone, each as the sensor sees a grey under it, red over green and blue over green -- from the
bluest daylight to a candle, in the order 10000 K, D75, D65, D50 (whose gains are the AWB's first ones,
initDataV1), cool white and TL84 fluorescent tubes, U30, A (a filament lamp), horizon, candle. Each is
given the colour temperature that the tables above are picked by for it: its own, but 3800 K for U30, a
3000 K light without the infrared a filament gives -- as a white LED is -- whose tables are TL84's (the
wide camera under a warm white LED: its colour shading measured on a white sheet is TL84's table's to
within 3 %, the 2550-2900 K one's is 12 % off in red).

OUT.isp: "RWCISP02"; the number of the matrices' light ranges and per range { lux index from, to (two
floats), the number of temperature ranges, per range { CCT from, to, the matrix (9 floats) } }; the
same for the lens shading, with per temperature range { CCT from, to, R, Gr, Gb, B grids (17 x 13 floats
each) }; the number of reference lights (0 where there are not the ten) and each { R/G, B/G, CCT }.
Everything little-endian, counts as 32-bit words.
"""
import math
import struct
import sys

GRID = 17 * 13

def symbols(data, wide):
    if wide:
        count = struct.unpack_from('<I', data, 0x9c)[0]
        directory = struct.Struct('<3Q')
        at = 0xa0
        symbol = struct.Struct('<Q32s16xQQ')
    else:
        count = struct.unpack_from('<I', data, 0xa4)[0]
        directory = struct.Struct('<3I')
        at = 0xa8
        symbol = struct.Struct('<I32s12xII')
    if count < 2 or count > (len(data) - at) // directory.size:
        raise ValueError('invalid section directory')
    sections = list(directory.iter_unpack(data[at:at + count * directory.size]))
    if any(offset > len(data) or size > len(data) - offset for _, offset, size in sections):
        raise ValueError('section extends past the end of the file')
    id_table, table, table_size = sections[0]
    id_pool, pool, pool_size = sections[1]
    if id_table != 0 or id_pool != 1 or not (at + count * directory.size <= table <= pool <= len(data)):
        raise ValueError('invalid symbol or data section')
    if table_size > pool - table or table_size % symbol.size:
        raise ValueError('invalid symbol or data section size')
    syms = {}
    for sid, raw_name, ref, size in symbol.iter_unpack(data[table:table + table_size]):
        name = raw_name.split(b'\0')[0].decode('latin1')
        if ref > pool_size or size > pool_size - ref:
            raise ValueError(f'invalid extent for symbol {name}')
        syms[sid] = (name, data[pool + ref:pool + ref + size])
    return syms


def module(syms, name, floats, wide):
    """[(lux from, lux to, [(cct from, cct to, values)])] of the module's first tree, without the flash"""
    led = next(v for n, v in syms.values() if n == 'mod_%s_led_idx_data' % name)
    led_record = '<3Q' if wide else '<3I'
    aec_record = '<f4xf4xf4xf4x2Q' if wide else '<4f2I'
    if not wide:
        cct_record = '<%df' % (2 + floats)
    elif name == 'lsc34':
        # V1.3.1 aligns each channel of the lens-shading grid to eight bytes.
        cct_record = '<f4xf4x' + (f'{GRID}f4x' * 4)
    else:
        cct_record = f'<f4xf4x{floats}f'
    _, regions, sid = next(e for e in struct.iter_unpack(led_record, led) if e[0] == 0)
    if not (1 <= regions <= 6) or len(syms[sid][1]) != struct.calcsize(aec_record) * regions:
        raise ValueError(f'invalid number of {name} light regions')
    out = []
    for lux_from, lux_to, _, _, n, cct_sid in struct.iter_unpack(aec_record, syms[sid][1]):
        cct = syms[cct_sid][1]
        if not (1 <= n <= 6) or len(cct) % n or len(cct) // n < struct.calcsize(cct_record):
            raise ValueError(f'invalid size of {name} temperature regions')
        size = len(cct) // n
        ranges = []
        for j in range(n):
            v = struct.unpack_from(cct_record, cct, size * j)
            if not all(math.isfinite(x) for x in v):
                raise ValueError(f'non-finite value in {name}')
            if name == 'lsc34' and any(x <= 0 for x in v[2:]):
                raise ValueError('non-positive gain in lens shading')
            ranges.append((v[0], v[1], v[2:]))
        out.append((lux_from, lux_to, ranges))
    return out


REFERENCE_CCTS = (10000, 7500, 6500, 5000, 4150, 4000, 3800, 2850, 2300, 1900)

def references(syms, wide):
    """[(R/G, B/G, CCT)] of the AWB's reference lights, or [] where they are not the ten known"""
    v = next((v for n, v in syms.values() if n == 'refPtV1'), None)
    if v is None:
        return []
    record = '<f4xf4x' if wide else '<2f'
    if len(v) % struct.calcsize(record):
        return []
    points = [(rg, bg) for rg, bg in list(struct.iter_unpack(record, v))[3:]
              if math.isfinite(rg) and math.isfinite(bg) and rg > 0 and bg > 0]
    if len(points) != len(REFERENCE_CCTS):
        return []
    return [(rg, bg, cct) for (rg, bg), cct in zip(points, REFERENCE_CCTS)]

def main():
    if len(sys.argv) < 3:
        sys.exit(__doc__)
    data = open(sys.argv[1], 'rb').read()
    wide = b'Parameter Parser V1.3.1' in data[:0x60]
    if not data.startswith(b'QTI Chromatix Header') or (not wide and b'Parameter Parser V3.0.1' not in data[:0x60]):
        sys.exit('camtuning.py: not a tuning file of the kind known here')
    try:
        syms = symbols(data, wide)
        ccm = module(syms, 'cc13', 9, wide)
        lsc = module(syms, 'lsc34', 4 * GRID, wide)
        refs = references(syms, wide)
    except (ValueError, KeyError, StopIteration, struct.error) as exc:
        sys.exit(f'camtuning.py: invalid or incomplete tuning file ({exc or type(exc).__name__})')

    for what, tree in (('colour matrix', ccm), ('lens shading', lsc)):
        for lux_from, lux_to, ranges in tree:
            for cct_from, cct_to, v in ranges:
                if what == 'colour matrix':
                    shown = ' '.join('%.3f' % x for x in v)
                else:
                    corners = [v[c * GRID] for c in range(4)]
                    shown = 'corner gains R %.2f Gr %.2f Gb %.2f B %.2f' % tuple(corners)
                print('%-13s lux index %4.0f-%-4.0f CCT %5.0f-%-5.0f %s' % (what, lux_from, lux_to, cct_from, cct_to, shown))
    for rg, bg, cct in refs:
        print('reference light R/G %.3f B/G %.3f, tables of %.0f K' % (rg, bg, cct))
    if sys.argv[2] == '-':
        return

    out = bytearray(b'RWCISP02')
    for tree in (ccm, lsc):
        out += struct.pack('<I', len(tree))
        for lux_from, lux_to, ranges in tree:
            out += struct.pack('<2fI', lux_from, lux_to, len(ranges))
            for cct_from, cct_to, v in ranges:
                out += struct.pack('<2f%df' % len(v), cct_from, cct_to, *v)
    out += struct.pack('<I', len(refs))
    for ref in refs:
        out += struct.pack('<3f', *ref)
    open(sys.argv[2], 'wb').write(out)

main()
