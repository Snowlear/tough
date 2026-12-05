"""Convert a 32-bit BMP written by gfx_save_bmp to PNG (stdlib only).  bmp2png.py in.bmp out.png [width]
With a width, each pixel becomes a square of width // (the picture's width): a pixel-art frame at the window's size."""
import struct, sys, zlib
b = open(sys.argv[1], 'rb').read()
w, h = struct.unpack_from('<ii', b, 18)
k = max(int(sys.argv[3]) // w, 1) if len(sys.argv) > 3 else 1
rows = []
for y in range(h):
    src = b[54 + (h - 1 - y) * w * 4: 54 + (h - y) * w * 4]
    row = b'\0' + b''.join(bytes((src[x*4+2], src[x*4+1], src[x*4])) * k for x in range(w))
    rows.extend([row] * k)
def chunk(t, d): return struct.pack('>I', len(d)) + t + d + struct.pack('>I', zlib.crc32(t + d) & 0xffffffff)
open(sys.argv[2], 'wb').write(b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', w * k, h * k, 8, 2, 0, 0, 0))
                              + chunk(b'IDAT', zlib.compress(b''.join(rows))) + chunk(b'IEND', b''))
