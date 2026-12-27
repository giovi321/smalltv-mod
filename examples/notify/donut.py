"""Generate the ASCII donut in SAN2 format using only Python's standard library."""
from math import cos, sin, tau
from pathlib import Path
from struct import pack

# Blank, dot, colon, tilde, equals, plus, exclamation, star, hash, dollar, at.
# Five ink columns and seven rows. The last column and row are spacing.
GLYPHS = [
    (0, 0, 0, 0, 0, 0, 0), (0, 0, 0, 0, 0, 6, 6),
    (0, 4, 4, 0, 4, 4, 0), (0, 0, 9, 22, 0, 0, 0),
    (0, 0, 31, 0, 31, 0, 0), (0, 4, 4, 31, 4, 4, 0),
    (4, 4, 4, 4, 4, 0, 4), (0, 21, 14, 31, 14, 21, 0),
    (10, 10, 31, 10, 31, 10, 10), (4, 15, 20, 14, 5, 30, 4),
    (14, 17, 23, 21, 23, 16, 14),
]


def project(frame):
    t = tau * frame / 32
    a, b = t / 2 + 0.3, 0.65 * sin(t)
    ca, sa, cb, sb = cos(a), sin(a), cos(b), sin(b)
    depth = [-10] * 560
    cells = [0] * 560

    def rotate(x, y, z):
        y, z = ca * y - sa * z, sa * y + ca * z
        return cb * x - sb * y, sb * x + cb * y, z

    for i in range(160):
        u = tau * i / 160
        for j in range(64):
            v = tau * j / 64
            nx, ny, nz = rotate(cos(u) * cos(v), sin(u) * cos(v), sin(v))
            shade = .33 + .48 * nz - .57 * ny - .35 * nx
            radius = 1 + .42 * cos(v)
            x, y, z = rotate(radius * cos(u), radius * sin(u), .42 * sin(v))
            scale = 55 / (1 - .13 * z)
            col, row = int(14 + x * scale / 6), int(10 + y * scale / 8)
            assert 0 <= col < 28 and 0 <= row < 20
            pos = row * 28 + col
            if z > depth[pos]:
                depth[pos] = z
                cells[pos] = max(1, min(10, round(shade * 10)))
    return cells


def sample():
    dictionary = {}
    indices = []
    for frame in range(32):
        for level in project(frame):
            rows = [int(f'{row:05b}'[::-1], 2) for row in GLYPHS[level]]
            glyph = bytes([6 + level if level else 0, *rows, 0])
            indices.append(dictionary.setdefault(glyph, len(dictionary)))
    header = pack('<4s16s7B27x', b'SAN2', b'donut', 32, 18, 168, 160, 6, 8, len(dictionary))
    data = bytes(a | (b << 4) for a, b in zip(indices[::2], indices[1::2]))
    return header + b''.join(dictionary) + data


if __name__ == '__main__':
    Path('donut.sanim').write_bytes(sample())
