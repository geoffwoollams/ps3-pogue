"""A small PlayStation 3 program that draws, made here from nothing: a picture of four colours that run into each other and a
triangle in front of it, 60 times a second. One of the colours changes all the time. It uses the console's libraries as games do: for the
display, the graphics processor, the controllers, and to be told that it has to end."""
import hashlib, struct

CODE, DATA = 0x10000, 0x30000
TEXT = DATA + 0x100  # nothing reads what is here: the tests' patches change it
WIDTH, HEIGHT = 1280, 720
# the console's libraries, and the numbers of their functions that are used here
LIBRARIES = {
    "cellGcmSys": {"init": 0x15bae46b, "flip": 0x21397818, "flip mode": 0x4ae8d215, "flip status": 0x72a577ce, "display buffer": 0xa53d12ae,
                   "control": 0xa547adde, "reset flip status": 0xb2e761d4},
    "cellSysutil": {"video": 0x0bae8772, "check callback": 0x189a74da, "register callback": 0x9d98afa0},
    "sys_io": {"pad init": 0x1cf98800, "pad data": 0x8b72cda1},
}
ALLOCATE, SLEEP, EXIT = 348, 141, 22  # system calls
LIST, VERTICES, SHADER = 0x10000, 0x11000, 0x12000  # in the memory that the graphics processor shares


class Program:
    def __init__(self):
        self.code, self.jumps, self.labels, self.data, self.free = [], [], {}, bytearray(0x8000), 0x200
        self.slots = {}

    def put(self, data):
        at = self.free
        self.data[at:at + len(data)] = data
        self.free += -(-len(data) // 16) * 16
        return DATA + at

    def load(self, register, number):
        self.code += [0x38000000 | register << 21, 0x64000000 | register << 21 | register << 16 | number >> 16, 0x60000000 | register << 21 | register << 16 | number & 0xffff]

    def read(self, to, base, at=0):
        self.code.append(0x80000000 | to << 21 | base << 16 | at)

    def write(self, what, base, at=0):
        self.code.append(0x90000000 | what << 21 | base << 16 | at)

    def add(self, to, base, number):
        self.code.append(0x38000000 | to << 21 | base << 16 | number & 0xffff)

    def move(self, to, source):
        self.code.append(0x7c000378 | source << 21 | to << 16 | source << 11)

    def label(self, name):
        self.labels[name] = len(self.code)

    def jump(self, name, code=0x48000000):
        self.jumps.append((len(self.code), name))
        self.code.append(code)

    def jump_if(self, register, how, number, name):
        self.code.append((0x28000000 if how == ">" else 0x2c000000) | register << 16 | number)
        self.jump(name, {"=": 0x41820000, "!": 0x40820000, ">": 0x41810000}[how])

    def values(self, values):
        """Numbers, or (REGISTER, more)"""
        for i, value in enumerate(values):
            self.add(3 + i, *value) if isinstance(value, tuple) else self.load(3 + i, value)

    def system(self, number, *values):
        self.values(values)
        self.load(11, number)
        self.code.append(0x44000002)

    def call(self, name, *values):
        self.values(values)
        self.load(12, self.slots[name])
        self.read(12, 12)     # where the function is described: its code, and what its r2 is
        self.read(0, 12)
        self.read(2, 12, 4)
        self.code += [0x7c0903a6, 0x4e800421]

    def libraries(self, used=LIBRARIES):
        """The table of what is used of the libraries, which the console fills in"""
        table = b""
        for library, functions in used.items():
            slots = self.put(bytes(4 * len(functions)))
            self.slots |= {name: slots + 4 * i for i, name in enumerate(functions)}
            numbers = self.put(struct.pack(">%dI" % len(functions), *functions.values()))
            table += struct.pack(">BBHHHHHBBxxIIIIIII", 0x2c, 0, 1, 9, len(functions), 0, 0, 0, 0, self.put(library.encode() + b"\0"), numbers, slots, 0, 0, 0, 0)
        return self.put(table), len(table)

    def start(self, imports):
        """What the console reads first: where the program begins, its parameters, and where that table is"""
        parameters = self.put(struct.pack(">IIIIiIII", 0x20, 0x13bcc5f6, 0x330000, 0x360001, 1001, 0x10000, 0x100000, 0)), 0x20
        imported = self.put(struct.pack(">IIIIIIIIHHI", 0x28, 0x1b434cec, 4, 0, 0, 0, imports[0], sum(imports), 0x101, 0, 0)), 0x28
        return self.put(struct.pack(">II", CODE + 0x1000, 0)), parameters, imported

    def elf(self, entry, parameters, imports):
        for at, name in self.jumps:
            self.code[at] |= (self.labels[name] - at) * 4 & (0x3fffffc if self.code[at] >> 26 == 18 else 0xfffc)
        code = b"".join(struct.pack(">I", x) for x in self.code)
        assert self.free <= len(self.data) and len(code) < 0xf000
        part = lambda kind, flags, at, address, size, align: struct.pack(">IIQQQQQQ", kind, flags, at, address, address, size, size, align)
        inside = lambda kind, address, size: part(kind, 0, address - DATA + 0x10000, address, size, 8)
        head = b"\x7fELF\x02\x02\x01\x66".ljust(16, b"\0") + struct.pack(">HHIQQQIHHHHHH", 2, 21, 1, entry, 64, 0, 0, 64, 56, 5, 64, 0, 0)
        head += part(1, 5, 0, CODE, 0x1000 + len(code), 0x10000) + part(1, 6, 0x10000, DATA, len(self.data), 0x10000)
        head += part(1, 4, 0, 0, 0, 0x10000)  # (nothing: with_words in files.py puts something there)
        head += inside(0x60000001, *parameters) + inside(0x60000002, *imports)
        return (head.ljust(0x1000, b"\0") + code).ljust(0x10000, b"\0") + bytes(self.data)


def commands(picture):
    """What the graphics processor does for one picture"""
    out = []

    def do(method, *values):
        out.extend([len(values) << 18 | method, *(struct.unpack(">I", struct.pack(">f", v))[0] if isinstance(v, float) else v for v in values)])

    whole = WIDTH << 16, HEIGHT << 16
    do(0x194, 0xfeed0000, 0xfeed0000)            # colours and depth are in the graphics card's memory
    do(0x200, *whole, 8 | 2 << 5 | 1 << 8, WIDTH * 4, picture * 0x400000, 0x800000)  # its size, 32 bits of colour and of depth
    do(0x22c, WIDTH * 4)
    do(0x220, 1)
    do(0x2b8, 0)
    do(0xa00, *whole)
    do(0x8c0, *whole)
    do(0x394, 0.0, 1.0)
    do(0xa20, WIDTH / 2, HEIGHT / 2, 0.5, 0.0, WIDTH / 2, -HEIGHT / 2, 0.5, 0.0)
    do(0x324, 0x01010101)
    do(0x310, 0)
    do(0x183c, 0)
    do(0xa6c, 0x201, 1, 1)                       # what is nearer hides the rest
    do(0x1d8c, 0xffffff00, 0)
    do(0x1d94, 0xf3)
    do(0x1e9c, 0, 0)
    do(0xb80, *vertex_program())
    do(0x1ff0, 1 | 1 << 3, 1)
    do(0x8e4, SHADER | 2)
    do(0x1d60, 2 << 24 | 0x440)
    do(0x1d88, HEIGHT | 1 << 16)
    do(0x1740, *(2 | 3 << 4 | 16 << 8 if i == 0 else 4 | 4 << 4 | 16 << 8 if i == 3 else 2 for i in range(16)))
    do(0x1680, 1 << 31 | VERTICES)
    do(0x168c, 1 << 31 | VERTICES + 12)
    do(0x1710, 0)
    for first, count, shape in (4, 3, 5), (0, 4, 6):  # the triangle, and then what is behind it
        do(0x1808, shape)
        do(0x1814, first | count - 1 << 24)
        do(0x1808, 0)
    return struct.pack(">%dI" % (len(out) + 1), *out, 0x20000)


def vertex_program():
    """Gives the place (0) and the colour (3) on as they are"""
    same = 2 | 3 << 8 | 2 << 10 | 1 << 12
    for what, to, last in (0, 0, 0), (3, 1, 1):
        yield 3 << 2 | 2 << 4 | 1 << 6 | 7 << 10 | 0x3f << 15 | 1 << 30
        yield same >> 9 | what << 8 | 1 << 22
        yield (same & 0x1ff) << 23 | same << 6 | same >> 11
        yield last | to << 2 | 0x3f << 7 | 0xf << 13 | (same & 0x7ff) << 21


def shader():
    """The colour as it comes"""
    same = 1 << 11 | 2 << 13 | 3 << 15
    words = 1 | 0xf << 9 | 1 << 13 | 1 << 24, 1 | same | 7 << 18 | 1 << 23 | 2 << 25 | 3 << 27, 0, 0
    return b"".join(struct.pack(">HH", x & 0xffff, x >> 16) for x in words)


def make():
    p = Program()
    p.data[TEXT - DATA:TEXT - DATA + 10] = b"some text\0"
    imports = p.libraries()
    corners = (-1, 1, 0x00c040ff), (1, 1, 0xf0d020ff), (-1, -1, 0x2040e0ff), (1, -1, 0x20d060ff)
    front = (0, 0.5, 0xffffffff), (0.4, -0.5, 0xff80c0ff), (-0.4, -0.5, 0x80c0ffff)
    vertices = b"".join(struct.pack(">fffI", x, y, z, colour) for z, points in ((0.5, corners), (0, front)) for x, y, colour in points)
    shared = (commands(0).ljust(0x800, b"\0") + commands(1)).ljust(VERTICES - LIST, b"\0")
    shared = (shared + vertices).ljust(SHADER - LIST, b"\0") + shader()
    source, room, pad = p.put(shared), p.put(bytes(16)), p.put(bytes(0x100))
    video = p.put(struct.pack(">BBB9xI", 2, 0, 2, WIDTH * 4))
    entry, parameters, imported = p.start(imports)
    context, control, memory, frame, colour, picture = range(20, 26)

    p.code.append(0xf821ff01)  # some of the stack
    p.call("video", 0, video, 0, 0)
    p.system(ALLOCATE, 0x100000, 0x400, room)
    p.load(memory, room)
    p.read(memory, memory)
    # what the graphics processor reads goes there
    p.load(9, source - 4)
    p.load(10, LIST - 4)
    p.code.append(0x7c000214 | 10 << 21 | 10 << 16 | memory << 11)
    p.load(8, len(shared) // 4)
    p.code += [0x7c0903a6 | 8 << 21, 0x84000000 | 7 << 21 | 9 << 16 | 4, 0x94000000 | 7 << 21 | 10 << 16 | 4, 0x4200fff8]
    p.call("init", room, 0x10000, 0x100000, (memory, 0))
    p.load(context, room)
    p.read(context, context)
    p.call("control")
    p.move(control, 3)
    p.call("flip mode", 2)
    for i in range(2):
        p.call("display buffer", i, i * 0x400000, WIDTH * 4, WIDTH, HEIGHT)
    described = p.put(bytes(8))
    p.call("register callback", 0, described, 0)
    p.call("pad init", 7)
    p.load(colour, corners[0][2])
    p.load(picture, 0)

    p.label("frame")
    p.call("check callback")
    p.call("pad data", 0, pad)
    p.code.append(0x3c000000 | colour << 21 | colour << 16 | 0x0200)
    p.load(9, VERTICES + 12)
    p.code.append(0x7c00012e | colour << 21 | 9 << 16 | memory << 11)
    p.call("reset flip status")
    # this picture's commands, and showing it
    p.read(9, context, 8)
    p.load(10, LIST | 2)
    p.code.append(0x1c000000 | 8 << 21 | picture << 16 | 0x800)
    p.code.append(0x7c000214 | 10 << 21 | 10 << 16 | 8 << 11)
    p.write(10, 9)
    p.add(9, 9, 4)
    p.write(9, context, 8)
    p.call("flip", (context, 0), (picture, 0))
    p.read(9, context, 8)
    p.code += [0x7c0004ac, 0x7c000050 | 9 << 21 | memory << 16 | 9 << 11]
    p.write(9, control)
    p.label("wait")
    p.system(SLEEP, 500)
    p.call("flip status")
    p.jump_if(3, "!", 0, "wait")
    p.code.append(0x68000000 | picture << 21 | picture << 16 | 1)
    # back to the beginning of the commands before they are full
    p.read(9, context, 8)
    p.code.append(0x7c000050 | 8 << 21 | memory << 16 | 9 << 11)
    p.jump_if(8, ">", 0x6000, "back")
    p.jump("frame")
    p.label("back")
    p.load(10, 0x20001000)
    p.write(10, 9)
    p.read(9, context, 0)
    p.write(9, context, 8)
    p.code.append(0x7c0004ac)
    p.load(10, 0x1000)
    p.write(10, control)
    p.label("until it is there")
    p.system(SLEEP, 100)
    p.read(9, control, 4)
    p.jump_if(9, "!", 0x1000, "until it is there")
    p.jump("frame")

    p.label("told")  # something by the system: only that it has to end matters
    struct.pack_into(">II", p.data, described - DATA, CODE + 0x1000 + 4 * len(p.code), 0)
    p.jump_if(3, "=", 0x101, "end")
    p.code.append(0x4e800020)
    p.label("end")
    p.system(EXIT, 0, 0, 0, 0)
    return p.elf(entry, parameters, imported)


def name(elf):
    """What RPCS3's lists of patches call a program: a checksum of its segments"""
    sha = hashlib.sha1()
    for i in range(struct.unpack_from(">H", elf, 56)[0]):
        at = 64 + 56 * i
        kind, offset, address, filled, size = struct.unpack_from(">I4xQQ8xQQ", elf, at)
        sha.update(elf[at:at + 8])
        if kind == 1 and size:
            sha.update(struct.pack(">QQ", address, size) + elf[offset:offset + filled])
    return "PPU-" + sha.hexdigest()
