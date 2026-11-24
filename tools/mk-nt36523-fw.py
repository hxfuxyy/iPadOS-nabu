#!/usr/bin/env python3
import sys

data = open(sys.argv[1], 'rb').read()
rows = [', '.join('0x%02x' % b for b in data[i:i + 16]) + ',' for i in range(0, len(data), 16)]
with open(sys.argv[2], 'w') as out:
    out.write('/* Generated from %s by tools/mk-nt36523-fw.py. Do not edit. */\n' % sys.argv[1].rsplit('/', 1)[-1])
    out.write('#ifndef _HAKIOS_NT36523_FW_H\n#define _HAKIOS_NT36523_FW_H\n\n')
    out.write('#define NT36523_FW_LENGTH %d\n\n' % len(data))
    out.write('static const unsigned char nt36523_fw[NT36523_FW_LENGTH] = {\n')
    out.write(''.join('\t' + r + '\n' for r in rows))
    out.write('};\n\n#endif\n')
