"""Draws the small pictures in the dialogs that a game can ask for (the keyboard, the lists of saves): pictures.py FOLDER
The names and sizes are those that RPCS3 looks for in Icons/ui."""
import math
import os
import struct
import sys
import zlib

DARK, EDGE, FACE, LIGHT = (24, 26, 32), (96, 102, 118), (52, 56, 68), (236, 238, 244)


# How far a point is from a shape: less than 0 is inside
def line(x0, y0, x1, y1, width):
    dx, dy = x1 - x0, y1 - y0
    length = dx * dx + dy * dy or 1

    def far(x, y):
        t = max(0, min(1, ((x - x0) * dx + (y - y0) * dy) / length))
        return math.hypot(x - x0 - t * dx, y - y0 - t * dy) - width / 2
    return far


def disc(cx, cy, radius):
    return lambda x, y: math.hypot(x - cx, y - cy) - radius


def ring(cx, cy, radius, width):
    return lambda x, y: abs(math.hypot(x - cx, y - cy) - radius) - width / 2


def box(left, top, right, bottom, corner):
    cx, cy, w, h = (left + right) / 2, (top + bottom) / 2, (right - left) / 2 - corner, (bottom - top) / 2 - corner

    def far(x, y):
        a, b = abs(x - cx) - w, abs(y - cy) - h
        return math.hypot(max(a, 0), max(b, 0)) + min(max(a, b), 0) - corner
    return far


def path(points, width):
    parts = [line(*a, *b, width) for a, b in zip(points, points[1:])]
    return lambda x, y: min(part(x, y) for part in parts)


def filled(points, corner):
    """What is inside a shape without hollows, whose points go round clockwise"""
    edges = list(zip(points, points[1:] + points[:1]))
    outside = path(points + points[:1], 0)

    def far(x, y):
        inside = all((bx - ax) * (y - ay) - (by - ay) * (x - ax) >= 0 for (ax, ay), (bx, by) in edges)
        return -outside(x, y) - corner if inside else outside(x, y) - corner
    return far


LETTERS = {  # lines in a field 4 wide and 6 high
    "L": [[(0, 0), (0, 6), (3.4, 6)]], "1": [[(0.6, 1.2), (2, 0), (2, 6)]], "2": [[(0, 1), (1, 0), (3, 0), (4, 1), (4, 2.2), (0, 6), (4, 6)]],
    "R": [[(0, 6), (0, 0), (3, 0), (4, 1), (4, 2.2), (3, 3.2), (0, 3.2)], [(2, 3.2), (4, 6)]],
    "S": [[(4, 1), (3, 0), (1, 0), (0, 1), (0, 2), (1, 3), (3, 3), (4, 4), (4, 5), (3, 6), (1, 6), (0, 5)]], "E": [[(3.6, 0), (0, 0), (0, 6), (3.6, 6)], [(0, 3), (3, 3)]],
    "C": [[(4, 1), (3, 0), (1, 0), (0, 1), (0, 5), (1, 6), (3, 6), (4, 5)]], "T": [[(0, 0), (4, 0)], [(2, 0), (2, 6)]], "A": [[(0, 6), (2, 0), (4, 6)], [(0.8, 4), (3.2, 4)]],
}


def text(what, cx, cy, height, width, colour):
    unit = height / 6
    left = cx - (len(what) * 5.6 - 1.6) * unit / 2
    return [(path([(left + (i * 5.6 + x) * unit, cy - height / 2 + y * unit) for x, y in stroke], width), colour) for i, letter in enumerate(what) for stroke in LETTERS[letter]]


def save(name, width, height, pixel):
    rows = b"".join(b"\0" + b"".join(bytes(round(max(0, min(255, v))) for v in pixel(x, y)) for x in range(width)) for y in range(height))
    part = lambda kind, data: struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))
    with open(os.path.join(sys.argv[1], name + ".png"), "wb") as file:
        file.write(b"\x89PNG\r\n\x1a\n" + part(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 6, 0, 0, 0)) + part(b"IDAT", zlib.compress(rows, 9)) + part(b"IEND", b""))


def draw(name, width, height, layers):
    """Shapes over each other, each with its colour, and maybe how much of it is seen"""
    def pixel(x, y):
        r = g = b = a = 0
        for shape, colour, *much in layers:
            over = max(0, min(1, 0.5 - shape(x + 0.5, y + 0.5))) * (much[0] if much else 1)
            if over:
                r, g, b = (c * over + old * a * (1 - over) for c, old in zip(colour, (r, g, b)))
                a = over + a * (1 - over)
                r, g, b = r / a, g / a, b / a
        return r, g, b, a * 255
    save(name, width, height, pixel)


def main():
    os.makedirs(sys.argv[1], exist_ok=True)
    button = [(disc(41, 41, 40), DARK), (disc(41, 41, 36), EDGE), (disc(41, 41, 33), FACE)]
    draw("cross", 82, 82, button + [(line(28, 28, 54, 54, 6), (150, 190, 240)), (line(54, 28, 28, 54, 6), (150, 190, 240))])
    draw("circle", 82, 82, button + [(ring(41, 41, 17, 6), (240, 130, 120))])
    draw("square", 82, 82, button + [(path([(27, 27), (55, 27), (55, 55), (27, 55), (27, 27)], 6), (230, 160, 215))])
    draw("triangle", 82, 82, button + [(path([(41, 22), (58, 51), (24, 51), (41, 22)], 6), (130, 220, 165))])
    for name in "L1", "R1", "L2", "R2":
        high = 0 if name[1] == "1" else 12
        shape = lambda inset: box(6 + inset, 26 - high + inset, 94 - inset, 74 + high - inset, 16 - inset)
        draw(name, 100, 100, [(shape(0), DARK), (shape(4), EDGE), (shape(7), FACE)] + text(name, 50, 50, 24, 5, LIGHT))
    draw("select", 100, 100, [(box(16, 12, 84, 50, 9), DARK), (box(20, 16, 80, 46, 6), EDGE), (box(23, 19, 77, 43, 4), FACE)] + text("SELECT", 50, 76, 17, 3.6, LIGHT))
    arrow = lambda size: filled([(24, 12), (80, 31), (24, 50)], size)
    draw("start", 100, 100, [(arrow(4), DARK), (arrow(0), EDGE), (arrow(-3), FACE)] + text("START", 50, 76, 17, 3.6, LIGHT))
    # a new save, and one without a picture of its own
    draw("new", 256, 256, [(line(128, 32, 128, 224, 18), LIGHT), (line(32, 128, 224, 128, 18), LIGHT)])
    card = [(26, 12), (80, 12), (104, 36), (104, 116), (26, 116)]
    draw("save", 128, 128, [(filled(card, 5), DARK), (filled(card, 1), EDGE), (filled(card, -2), FACE), (box(40, 70, 90, 104, 4), LIGHT), (line(50, 80, 80, 80, 4), FACE),
                            (line(50, 92, 72, 92, 4), FACE), (box(42, 24, 72, 48, 3), EDGE)])
    # twelve pictures of something that turns, with 6 between them
    turning = []
    for picture in range(12):
        for spoke in range(12):
            x, y = math.sin(spoke * math.pi / 6), -math.cos(spoke * math.pi / 6)
            cx, cy = 30 * picture + 12, 12
            turning.append((line(cx + 5.5 * x, cy + 5.5 * y, cx + 10 * x, cy + 10 * y, 2), (255, 255, 255), 1 - 0.85 * ((picture - spoke) % 12) / 11))
    draw("spinner-24", 360, 24, turning)
    # where a list goes on above and below
    save("fade_top", 1150, 60, lambda x, y: (255, 255, 255, 255 * (59 - y) / 59))
    save("fade_bottom", 1150, 60, lambda x, y: (255, 255, 255, 255 * y / 59))


main()
