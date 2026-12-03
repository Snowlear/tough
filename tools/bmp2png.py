"""Convert a 32-bit BMP written by gfx_save_bmp to PNG (stdlib only).  bmp2png.py in.bmp out.png"""
import struct, sys, zlib
b = open(sys.argv[1], 'rb').read()
w, h = struct.unpack_from('<ii', b, 18)
rows = []
for y in range(h):
    src = b[54 + (h - 1 - y) * w * 4: 54 + (h - y) * w * 4]
    rows.append(b'\0' + bytes(c for x in range(w) for c in (src[x*4+2], src[x*4+1], src[x*4])))
def chunk(t, d): return struct.pack('>I', len(d)) + t + d + struct.pack('>I', zlib.crc32(t + d) & 0xffffffff)
open(sys.argv[2], 'wb').write(b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 2, 0, 0, 0))
                              + chunk(b'IDAT', zlib.compress(b''.join(rows))) + chunk(b'IEND', b''))
