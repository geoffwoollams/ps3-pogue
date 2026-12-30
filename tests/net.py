#!/usr/bin/env python3
"""Makes small PlayStation 3 programs that use the console's network and nothing else: usage: net.py FOLDER
Each is a list of the console's system calls, and writes what they answered to /dev_hdd0/tmp/net.bin.
With "read FILE", prints that as a list, and with "names FILE" what the program "names" was told. With "attack ADDRESS", is another console in the network that means no good, with "serve FILE" and "look-up FILE" the internet."""
import json, os, socket, struct, sys, time
import draw

CODE, DATA = 0x10000, 0x30000
SOCKET, BIND, CONNECT, ACCEPT, LISTEN, RECV, SEND, OPTION, CLOSE, NAME = 713, 701, 702, 700, 706, 707, 710, 711, 714, 704
SLEEP, OPEN, WRITE, SHUT, EXIT = 141, 801, 803, 804, 3
STREAM, DATAGRAM, P2P = 1, 2, 6


class Program:
    def __init__(self):
        self.code, self.data, self.names, self.jumps, self.answers = [], bytearray(0x6000), {}, [], []
        self.free = 0x2000  # before this: the answers

    def put(self, data):
        at = self.free
        self.data[at:at + len(data)] = data
        self.free += -(-len(data) // 16) * 16
        return DATA + at

    def load(self, register, value):
        """a number, or ("at", ADDRESS): the 32 bits there"""
        at = isinstance(value, tuple)
        number = value[1] if at else value & 0xffffffff
        self.code += [0x38000000 | register << 21, 0x64000000 | register << 21 | register << 16 | number >> 16, 0x60000000 | register << 21 | register << 16 | number & 0xffff]
        if at:
            self.code.append(0x80000000 | register << 21 | register << 16)

    def call(self, number, *values, name=None):
        for i, value in enumerate(values):
            self.load(3 + i, value)
        self.load(11, number)
        self.code.append(0x44000002)
        if name:
            where = self.names.get(name)
            if where is None:
                where = self.names[name] = DATA + 0x10 + 4 * len(self.answers)
                self.answers.append(name)
            self.load(12, where)
            self.code.append(0x90000000 | 3 << 21 | 12 << 16)  # keeps its low 32 bits
            return ("at", where)

    def copy(self, source, to, half=False):
        self.load(9, source)
        self.load(10, to)
        self.code += [(0xA0000000 if half else 0x80000000) | 9 << 21 | 9 << 16, (0xB0000000 if half else 0x90000000) | 9 << 21 | 10 << 16]

    def label(self, name):
        self.names["label " + name] = len(self.code)

    def when_more_than(self, name, value=0):
        self.code.append(0x2C230000 | value)  # what the last call answered
        self.code.append(0x40810008)  # ble: past the jump, which goes further than a condition can
        self.jumps.append((len(self.code), name))
        self.code.append(0x48000000)

    def socket(self, kind, name, wait=250000):
        s = self.call(SOCKET, 2, kind, 0, name=name)
        self.call(OPTION, s, 0xffff, 0x20, self.put(struct.pack(">i", 1)), 4)
        self.call(OPTION, s, 0xffff, 0x1006, self.put(struct.pack(">qq", 0, wait)), 16)
        return s

    def address(self, ip, port, vport=0):
        return self.put(struct.pack(">BBH4sH6x", 16, 2, port, socket.inet_aton(ip), vport))

    def elf(self):
        size = 0x2000
        self.data[:4] = struct.pack(">I", len(self.answers))
        file = self.call(OPEN, self.put(b"/dev_hdd0/tmp/net.bin\0"), 0o1101, DATA + 0x1ff0, 0o777, 0, 0)
        self.call(WRITE, ("at", DATA + 0x1ff0), DATA, 0x4000, DATA + 0x1ff8)
        self.call(SHUT, ("at", DATA + 0x1ff0))
        self.call(EXIT, 0)
        for at, name in self.jumps:
            self.code[at] |= (self.names["label " + name] - at) * 4 & 0x3fffffc
        code = b"".join(struct.pack(">I", x) for x in self.code)
        entry = self.put(struct.pack(">II", CODE + 0x1000, 0))
        assert self.free <= 0x4000 and len(code) < 0xf000
        head = b"\x7fELF\x02\x02\x01\x66".ljust(16, b"\0") + struct.pack(">HHIQQQIHHHHHH", 2, 21, 1, entry, 64, 0, 0, 64, 56, 2, 64, 0, 0)
        first = struct.pack(">IIQQQQQQ", 1, 7, 0x1000, CODE + 0x1000, CODE + 0x1000, len(code), len(code), 0x1000)
        second = struct.pack(">IIQQQQQQ", 1, 6, 0x10000, DATA, DATA, len(self.data), len(self.data), 0x1000)
        return ((head + first + second).ljust(0x1000, b"\0") + code).ljust(0x10000, b"\0") + bytes(self.data)


def write(folder, name, program):
    with open(os.path.join(folder, name + ".elf"), "wb") as file:
        file.write(program.elf())
    with open(os.path.join(folder, name + ".json"), "w") as file:
        json.dump(program.answers, file)


def host(others=True, tries=220):
    """Answers whoever asks, by broadcast, by a stream, and as consoles do among themselves"""
    p = Program()
    asked, streams, p2p = p.socket(DATAGRAM, "socket", 1000000 if others else 250000), p.socket(STREAM, "stream", 10000000), p.socket(P2P, "p2p", 10000000)
    p.call(BIND, asked, p.address("0.0.0.0", 5000), 16, name="bind")
    p.call(BIND, streams, p.address("0.0.0.0", 5001), 16, name="bind stream")
    second = p.call(SOCKET, 2, DATAGRAM, 0, name="second")
    p.call(BIND, second, p.address("0.0.0.0", 5000), 16, name="bind the same port")
    p.call(LISTEN, streams, 4, name="listen")
    p.call(BIND, p2p, p.address("0.0.0.0", 3658, 77), 16, name="bind p2p")
    who, size, room = p.put(bytes(16)), p.put(struct.pack(">I", 16)), p.put(bytes(64))
    for _ in range(tries):
        p.copy(p.put(struct.pack(">I", 16)) if _ == 0 else size, size)
        p.call(RECV, asked, room, 64, 0, who, size, name="asked")
        p.when_more_than("found")
    p.label("found")
    p.copy(who + 4, DATA + 0x1fe0)
    p.call(SEND, asked, p.put(b"here"), 4, 0, who, 16, name="answered")
    for _ in range(20):  # it may have asked more than once
        p.call(RECV, asked, DATA + 0x4000, 0x2000, 0, who, size, name="large received")
        p.when_more_than("large", 4)
    p.label("large")
    if others:
        one = p.call(ACCEPT, streams, who, size, name="accept")
        p.copy(who + 4, DATA + 0x1fe4)
        p.call(RECV, one, room, 64, 0, 0, 0, name="stream received")
        p.call(SEND, one, room, 5, 0, 0, 0, name="stream sent")
        p.call(RECV, p2p, room, 64, 0, who, size, name="p2p received")
        p.call(SEND, p2p, room, 6, 0, who, 16, name="p2p sent")
    p.call(SLEEP, 1000000)
    return p


def join(others=True, tries=220, once=False):
    """Looks for the host by broadcast alone, and goes where that answer came from"""
    p = Program()
    asks = p.socket(DATAGRAM, "socket", 1000000 if others else 250000)
    streams, p2p = p.socket(STREAM, "stream", 10000000), p.socket(P2P, "p2p", 5000000)
    who, size, room, everyone = p.put(bytes(16)), p.put(struct.pack(">I", 16)), p.put(bytes(64)), p.address("255.255.255.255", 5000)
    for _ in range(tries):
        if _ == 0 or not once:
            p.call(SEND, asks, p.put(b"who?"), 4, 0, everyone, 16, name="asks")
        p.call(RECV, asks, room, 64, 0, who, size, name="heard")
        p.when_more_than("found")
    p.label("found")
    p.copy(who + 4, DATA + 0x1fe0)
    p.call(SEND, asks, DATA + 0x4000, 5000, 0, who, 16, name="large sent")
    there = p.address("0.0.0.0", 5001)
    p.copy(who + 4, there + 4)
    p.call(CONNECT, streams, there, 16, name="connect")
    p.call(SEND, streams, p.put(b"hello"), 5, 0, 0, 0, name="stream sent")
    p.call(RECV, streams, room, 64, 0, 0, 0, name="stream received")
    p.call(BIND, p2p, p.address("0.0.0.0", 3658, 77), 16, name="bind p2p")
    there = p.address("0.0.0.0", 3658, 77)
    p.copy(who + 4, there + 4)
    p.call(SEND, p2p, p.put(b"hello!"), 6, 0, there, 16, name="p2p sent")
    if others:
        p.call(RECV, p2p, room, 64, 0, who, size, name="p2p received")
    return p


def refused():
    """Finds the host, asks for a stream at a port where nobody listens, and keeps the socket"""
    p = Program()
    asks, stream = p.socket(DATAGRAM, "socket"), p.socket(STREAM, "stream", 5000000)
    who, size, room, text, everyone = p.put(bytes(16)), p.put(struct.pack(">I", 16)), p.put(bytes(64)), p.put(b"who?"), p.address("255.255.255.255", 5000)
    for _ in range(100):
        p.call(SEND, asks, text, 4, 0, everyone, 16, name="asks")
        p.call(RECV, asks, room, 64, 0, who, size, name="heard")
        p.when_more_than("found")
    p.label("found")
    there = p.address("0.0.0.0", 5999)
    p.copy(who + 4, there + 4)
    p.call(CONNECT, stream, there, 16, name="connect")
    p.call(SLEEP, 8000000)
    return p


def one_of_four(which):
    """Says which it is to everybody, and waits until it has heard the three others"""
    p = Program()
    sockets = {n: p.socket(DATAGRAM, "socket %d" % n, 1000000) for n in range(1, 5)}
    for n, each in sockets.items():
        p.call(BIND, each, p.address("0.0.0.0", 5000 + n), 16, name="bind %d" % n)
    everyone, room, who, size = p.address("255.255.255.255", 5000 + which), p.put(bytes(64)), p.put(bytes(16)), p.put(struct.pack(">I", 16))
    for n, each in sockets.items():
        if n == which:
            continue
        for _ in range(60):
            p.call(SEND, sockets[which], p.put(b"1234"), which, 0, everyone, 16, name="says")
            p.call(RECV, each, room, 64, 0, who, size, name="heard %d" % n)
            p.when_more_than("found %d" % n)
        p.label("found %d" % n)
    for _ in range(40):
        p.call(SEND, sockets[which], p.put(b"1234"), which, 0, everyone, 16, name="says")
        p.call(SLEEP, 500000)
    return p


def outside():
    """Names aren't looked up. The console itself can be reached by its own ports"""
    p = Program()
    s, stream = p.socket(DATAGRAM, "socket"), p.socket(STREAM, "stream")
    text = p.put(b"out")
    for ip in ("8.8.8.8", "10.77.0.2"):
        p.call(SEND, s, text, 3, 0, p.address(ip, 53), 16, name=f"send {ip}")
        p.call(CONNECT, stream, p.address(ip, 53), 16, name=f"connect {ip}")
    p.call(BIND, s, p.address("0.0.0.0", 5000), 16, name="bind")
    p.call(SEND, s, text, 3, 0, p.address("127.0.0.1", 5000), 16, name="to itself")
    who, size = p.put(bytes(16)), p.put(struct.pack(">I", 16))
    p.call(RECV, s, p.put(bytes(16)), 16, 0, who, size, name="from itself")
    p.copy(who + 4, DATA + 0x1fe0)
    p.call(SEND, s, text, 3, 0, p.address("10.77.0.2", 5000), 16, name="to an address")
    p.call(RECV, s, p.put(bytes(16)), 16, 0, who, size, name="from an address")
    p.copy(who + 4, DATA + 0x1fe4)
    return p


def web():
    """Looks up a name, asks the server that has it by a stream, and it and a number by themselves"""
    p = Program()
    s, stream, second = p.socket(DATAGRAM, "socket", 2000000), p.socket(STREAM, "stream", 5000000), p.socket(STREAM, "second stream", 5000000)
    ask = p.put(struct.pack(">HHHHHH", 7, 0x100, 1, 0, 0, 0) + b"\6server\4test\0" + struct.pack(">HH", 1, 1))
    who, size, room = p.put(bytes(16)), p.put(struct.pack(">I", 16)), p.put(bytes(64))
    p.call(SEND, s, ask, 29, 0, p.address("8.8.8.8", 53), 16, name="asks")
    p.call(RECV, s, room, 64, 0, who, size, name="told")
    p.copy(who + 4, DATA + 0x1fe0)
    there = p.address("0.0.0.0", 80)
    p.copy(room + 41, there + 4)  # the answer: the question, and then a name[2] kind[2] class[2] time[4] size[2] address[4]
    p.copy(there + 4, DATA + 0x1fe4)
    p.call(CONNECT, stream, there, 16, name="connect")
    p.call(SEND, stream, p.put(b"hello"), 5, 0, 0, 0, name="stream sent")
    p.call(RECV, stream, room, 64, 0, 0, 0, name="stream received")
    p.call(CONNECT, second, p.address("203.0.113.5", 80), 16, name="connect to a number")
    p.call(SEND, s, p.put(b"out"), 3, 0, p.address("203.0.113.5", 7), 16, name="sent")
    p.call(RECV, s, room, 64, 0, who, size, name="received")
    return p


def serve(log):
    """Is a server on the internet, and writes down what reaches it"""
    import threading
    streams, datagrams = socket.create_server(("203.0.113.5", 80)), socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    datagrams.bind(("203.0.113.5", 7))
    every = [datagrams]
    for ip, port in (("0.0.0.0", 53), ("203.0.113.5", PORT)):  # (others are looked for by broadcast on the cable, which isn't the internet)
        every.append(socket.socket(socket.AF_INET, socket.SOCK_DGRAM))
        every[-1].bind((ip, port))

    def note(what):
        with open(log, "a") as file:
            file.write(what + "\n")

    def hear(s):
        while True:
            text, who = s.recvfrom(2048)
            note(f"UDP {s.getsockname()[1]}")
            if s is datagrams:
                s.sendto(text * 2, who)
    for each in every:
        threading.Thread(target=hear, args=(each,), daemon=True).start()
    while True:
        one = streams.accept()[0]
        note("TCP")
        one.settimeout(3)
        try:
            one.sendall(one.recv(64) * 2)
        except OSError:
            pass
        one.close()


def look_up(log):
    """Is the server that looks up names for a computer: each is 203.0.113.5"""
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.bind(("127.0.0.1", 53))
    while True:
        text, who = s.recvfrom(512)
        with open(log, "a") as file:
            file.write("name\n")
        s.sendto(text[:2] + struct.pack(">HHHHH", 0x8180, 1, 1, 0, 0) + text[12:] + struct.pack(">HHHIH", 0xc00c, 1, 1, 60, 4) + socket.inet_aton("203.0.113.5"), who)


def hears(seconds):
    """Counts what comes in, while others send it all kinds of things"""
    p = Program()
    s, p2p = p.socket(DATAGRAM, "socket"), p.socket(P2P, "p2p")
    p.call(BIND, s, p.address("0.0.0.0", 5000), 16, name="bind")
    p.call(BIND, p2p, p.address("0.0.0.0", 3658, 77), 16, name="bind p2p")
    stream = p.socket(STREAM, "stream", 5000000)
    p.call(BIND, stream, p.address("0.0.0.0", 5001), 16, name="bind stream")
    p.call(LISTEN, stream, 4, name="listen")
    who, size, room = p.put(bytes(16)), p.put(struct.pack(">I", 16)), p.put(bytes(64))
    for i in range(seconds * 4):
        p.call(RECV, s, room, 64, 0, who, size, name="heard %d" % i)
    p.copy(who + 4, DATA + 0x1fe0)
    one = p.call(ACCEPT, stream, who, size, name="accept")
    p.copy(who + 4, DATA + 0x1fe4)
    p.call(RECV, one, room, 64, 0, 0, 0, name="stream received")
    return p


def quiet():
    p = Program()
    p.call(SLEEP, 4000000, name="sleep")
    return p


TURNS, NAMES = 15, 0x200


def names():
    """Asks the console every second what the player is called, everywhere it says so"""
    p = draw.Program()
    p.free = NAMES * (TURNS + 1)
    imports = p.libraries({"cellSysutil": {"text": 0x938013a0}, "cellUserInfo": {"user": 0x2b761140}, "sceNp": {"start": 0xbd28fdbf, "cached": 0x4b9efb7a}})
    start, path, file = p.start(imports), p.put(b"/dev_hdd0/tmp/net.bin\0"), p.put(bytes(16))
    p.code.append(0xf821ff01)  # some of the stack
    p.call("start", 0x20000, draw.DATA)
    for turn in range(TURNS):
        at = draw.DATA + NAMES * (turn + 1)
        p.call("text", 0x113, at, 0x80)
        p.call("text", 0x131, at + 0x80, 0x40)
        p.call("user", 0, at + 0xc0)
        p.call("cached", 0, at + 0x110)
        p.system(SLEEP, 1000000)
    p.system(OPEN, path, 0o1101, file, 0o777, 0, 0)
    p.load(3, file)
    p.read(3, 3)
    p.load(4, draw.DATA)
    p.load(5, NAMES * (TURNS + 1))
    p.load(6, file + 8)
    p.load(11, WRITE)
    p.code.append(0x44000002)
    p.system(EXIT, 0)
    return p, start


def names_told(data):
    """Of each turn: the console's, the user's (twice) and the online name, and whether there is an online id"""
    text = lambda at: data[at:data.index(b"\0", at)].decode("latin-1")
    return [[text(at), text(at + 0x80), text(at + 0xc4), text(at + 0x110 + 60), any(data[at + 0x114:at + 0x110 + 60])] for at in range(NAMES, NAMES * (TURNS + 1), NAMES)]


PORT, ME = 47630, 0x1122334455667788


def attack(address):
    """Is another console in the network that means no good, and in the end one that does what it should"""
    import random
    random.seed(1)
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.settimeout(0.5)
    there = (address, PORT)
    head = lambda kind, version=1, who=ME: b"PS3N" + struct.pack("<BBQ", version, kind, who)
    greeting = lambda kind, number, more=b"": head(kind) + struct.pack("<II", number, 0) + bytes((10, 9, 8, 7)) + more
    data = lambda text, to=5000: head(3) + struct.pack("<HHB", 5000, to, 0) + text
    noise = lambda n: bytes(random.randrange(256) for _ in range(n))
    until = time.time() + 4
    while time.time() < until:
        for size in (0, 1, 4, 5, 6, 13, 14, 15, 19, 26, 60, 1400):
            s.sendto(noise(size), there)
            for kind in range(6):
                s.sendto((head(kind) + noise(1400))[:size], there)
        s.sendto(head(1, version=2) + noise(40), there)
        s.sendto(data(b"forged"), there)  # nobody it knows
        s.sendto(greeting(2, random.randrange(1 << 32)), there)  # an answer to nothing
        time.sleep(0.05)
    # a connection that says it is for somebody else, and one that ends in the middle of who it is
    for opening in (b"PS3S" + struct.pack("<BBHHQQ", 1, 0, 5001, 5001, 1, ME) + bytes(8), b"PS3S" + bytes(9)):
        with socket.create_connection((address, 5001), 5) as c:
            c.sendall(opening + b"forged!")
    its = None
    while its is None:  # who it is, as anybody can hear
        s.sendto(greeting(1, 6), there)
        try:
            its = struct.unpack_from("<Q", s.recv(65536), 6)[0]
        except socket.timeout:
            pass
    with socket.create_connection((address, 5001), 5) as c:  # and one that says it is the console itself
        c.sendall(b"PS3S" + struct.pack("<BBHHQQ", 1, 1, 5001, 5001, its, its) + bytes(8) + b"forged!")
    # As it should be: its greeting is answered with the number that was in it
    known, longest, end = False, 0, time.time() + 10
    s.sendto(greeting(1, 7), there)
    while time.time() < end and not known:
        try:
            got = s.recv(65536)
        except socket.timeout:
            s.sendto(greeting(1, 7), there)
            continue
        assert got[:5] == b"PS3N\x01"
        kind, who = struct.unpack_from("<BQ", got, 5)
        longest = max(longest, len(got))
        if kind == 1:
            its = who
            s.sendto(greeting(2, struct.unpack_from("<I", got, 14)[0]) , there)
            s.sendto(greeting(1, 8), there)
        known = kind == 2 and len(got) > 26 and struct.unpack_from("<I", got, 14)[0] == 8
    assert known and its
    print("longest answer to a stranger", longest if longest <= 26 else "was seen after it was known")
    for what in (b"\xff" * 300, b"\xff\xff", bytes((40,)) + b"\1\0\1\0" * 39, bytes((0, 255)) + bytes(13)):
        s.sendto(greeting(1, 9, what), there)  # lists that are longer than what is there
    named = lambda what, size=None: greeting(1, 9, b"\0\0" + bytes((len(what) if size is None else size,)) + what)
    for what in (b"N1\2\1\4Kir", b"N1\2\1\4Kiri!", b"N1\2\2\4Kiri", b"N1\2\1\0", b"N1\2\1\xffKiri", b"N1\3\1\4Kiri", b"N2\2\1\4Kiri", b"N1\2\1\6Kiri\r\n", b"N1\2\1\4K\0ri", b"N1", b"", b"\xff" * 255):
        s.sendto(named(what), there)  # names that aren't any
    s.sendto(named(b"N1\2\1\4Kiri", 200), there)
    time.sleep(0.2)
    s.sendto(named(b"N1\2\1\6Kiri 2"), there)
    s.sendto(named(b"N1\2\2\4Kiri\6Kiri 2"), there)  # who plays already, and is called that
    s.sendto(data(b"", 9), there)
    for _ in range(4):
        s.sendto(data(b"honest"), there)
        time.sleep(0.3)
    kept = socket.create_connection((address, 5001), 5)
    kept.sendall(b"PS3S" + struct.pack("<BBHHQQ", 1, 0, 5001, 5001, its, ME) + bytes(8) + b"honest")
    time.sleep(8)


if sys.argv[1] == "read":
    data, names = open(sys.argv[2], "rb").read(), json.load(open(sys.argv[3]))
    out = dict(zip(names, struct.unpack_from(">%di" % len(names), data, 0x10)))
    out["from"], out["stream from"] = (socket.inet_ntoa(data[at:at + 4]) for at in (0x1fe0, 0x1fe4))
    print(json.dumps(out))
elif sys.argv[1] == "names":
    print(json.dumps(names_told(open(sys.argv[2], "rb").read())))
elif sys.argv[1] == "attack":
    attack(sys.argv[2])
elif sys.argv[1] == "serve":
    serve(sys.argv[2])
elif sys.argv[1] == "look-up":
    look_up(sys.argv[2])
else:
    os.makedirs(sys.argv[1], exist_ok=True)
    for name, program in (("host", host()), ("join", join()), ("once", join(once=True)), ("outside", outside()), ("hears", hears(10)), ("quiet", quiet()), ("web", web()), ("refused", refused()), ("lone-host", host(False, 20)), ("lone-join", join(False, 20)),
                          *(("four-%d" % n, one_of_four(n)) for n in range(1, 5))):
        write(sys.argv[1], name, program)
    p, start = names()
    with open(os.path.join(sys.argv[1], "names.elf"), "wb") as file:
        file.write(p.elf(*start))
