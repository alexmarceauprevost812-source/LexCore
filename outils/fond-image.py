#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# LexOS - change un PNG (8 bits, RVB ou RVBA, sans entrelacement) en PPM, que lexos-fond lit
# sans aucune bibliotheque. Usage : outils/fond-image.py <image.png> <image.ppm>
import struct
import sys
import zlib

with open(sys.argv[1], "rb") as f:
    d = f.read()
if d[:8] != b"\x89PNG\r\n\x1a\n":
    sys.exit("ECHEC : %s n'est pas un PNG" % sys.argv[1])
pos, morceaux = 8, b""
while pos < len(d):
    n, nom = struct.unpack(">I4s", d[pos:pos + 8])
    if nom == b"IHDR":
        l, h, bits, genre, _, _, entrelace = struct.unpack(">IIBBBBB", d[pos + 8:pos + 21])
    elif nom == b"IDAT":
        morceaux += d[pos + 8:pos + 8 + n]
    pos += 12 + n
if bits != 8 or genre not in (2, 6) or entrelace:
    sys.exit("ECHEC : il faut un PNG de 8 bits, en RVB ou RVBA, sans entrelacement")
c = 3 if genre == 2 else 4                      # octets par point
brut, pas = zlib.decompress(morceaux), l * c
avant, sortie = bytearray(pas), bytearray()
for y in range(h):
    filtre, r = brut[y * (pas + 1)], bytearray(brut[y * (pas + 1) + 1:(y + 1) * (pas + 1)])
    if filtre == 1:
        for i in range(c, pas):
            r[i] = (r[i] + r[i - c]) & 255
    elif filtre == 2:
        r = bytearray((a + b) & 255 for a, b in zip(r, avant))
    elif filtre == 3:
        for i in range(pas):
            r[i] = (r[i] + ((r[i - c] if i >= c else 0) + avant[i]) // 2) & 255
    elif filtre == 4:
        for i in range(pas):
            a, b, g = r[i - c] if i >= c else 0, avant[i], avant[i - c] if i >= c else 0
            p = a + b - g
            pa, pb, pg = abs(p - a), abs(p - b), abs(p - g)
            r[i] = (r[i] + (a if pa <= pb and pa <= pg else b if pb <= pg else g)) & 255
    avant = r
    if c == 3:
        sortie += r
    else:                                       # la transparence, posee sur du noir
        sortie += bytes(r[i + k] * r[i + 3] // 255 for i in range(0, pas, 4) for k in range(3))
with open(sys.argv[2], "wb") as f:
    f.write(b"P6\n%d %d\n255\n" % (l, h) + sortie)
