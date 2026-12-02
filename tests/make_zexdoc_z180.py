#!/usr/bin/env python3
"""Remove from zexdoc.com the tests that use undocumented Z80 opcodes, which correctly TRAP
on a Z180: 'ld <bcdexya>,<bcdexya>' (DD/FD 40..7F) and 'shf/rot <b,c,...>' (it includes SLL, CB 30..37).
Usage: make_zexdoc_z180.py zexdoc.com zexdoc_z180.com"""
import struct, sys
d = bytearray(open(sys.argv[1], 'rb').read())
TABLE = 0x13A - 0x100                      # 'tests:' table in zexdoc 1.x
words = []
o = TABLE
while (w := struct.unpack_from('<H', d, o)[0]) != 0:
    words.append(w); o += 2
first = d.find(b'<adc,sbc> hl,<bc,de,hl,sp>') + 0x100
delta = first - words[0]                    # message offset inside each test record
for name in (b'ld <bcdexya>,<bcdexya>', b'shf/rot <b,c,d,e,h,l,(hl),a>'):
    words.remove(d.find(name) + 0x100 - delta)
for k, w in enumerate(words + [0, 0]):
    struct.pack_into('<H', d, TABLE + 2 * k, w)
open(sys.argv[2], 'wb').write(d)
print(f"{len(words)} tests kept")
