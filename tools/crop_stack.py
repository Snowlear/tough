"""Stack the same region of several PNGs vertically (stdlib only). crop_stack.py out.png x0 y0 x1 y1 in1.png in2.png ..."""
import struct, sys, zlib
def read(f):
    d = open(f, 'rb').read(); i = 8; idat = b''
    while i < len(d):
        n = struct.unpack('>I', d[i:i+4])[0]; t = d[i+4:i+8]
        if t == b'IHDR': w, h = struct.unpack('>II', d[i+8:i+16])
        if t == b'IDAT': idat += d[i+8:i+8+n]
        i += 12 + n
    raw = zlib.decompress(idat)
    return [raw[y*(w*3+1)+1:(y+1)*(w*3+1)] for y in range(h)]
out, x0, y0, x1, y1 = sys.argv[1], *map(int, sys.argv[2:6])
rows = []
for f in sys.argv[6:]:
    r = read(f)
    rows += [b'\0' + row[x0*3:x1*3] for row in r[y0:y1]] + [b'\0' + b'\xff' * ((x1 - x0) * 3)] * 2
def chunk(t, d): return struct.pack('>I', len(d)) + t + d + struct.pack('>I', zlib.crc32(t + d) & 0xffffffff)
open(out, 'wb').write(b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', x1 - x0, len(rows), 8, 2, 0, 0, 0))
                      + chunk(b'IDAT', zlib.compress(b''.join(rows))) + chunk(b'IEND', b''))
