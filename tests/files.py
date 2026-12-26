#!/usr/bin/env python3
"""Makes the discs, packages and broken files that tests/run.sh tries: usage: files.py FOLDER
Everything in them is made here. The program in them is draw.py's."""
import hashlib, os, struct, subprocess, sys, zlib

sys.dont_write_bytecode = True
import draw

out, program = sys.argv[1], draw.make()


def write(name, data):
    path = os.path.join(out, name)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as file:
        file.write(data)
    return path


def sfo(**facts):
    """PARAM.SFO: a table of keys, and what each stands for"""
    index, keys, values = b"", b"", b""
    for key, value in sorted(facts.items()):
        number = isinstance(value, int)
        data = struct.pack("<I", value) if number else value.encode() + b"\0"
        room = len(data) + (-len(data) % 4)
        index += struct.pack("<HHIII", len(keys), 0x404 if number else 0x204, len(data), room, len(values))
        keys += key.encode() + b"\0"
        values += data.ljust(room, b"\0")
    keys += bytes(-len(keys) % 4)
    start = 20 + len(index)
    return struct.pack("<4sIIII", b"\0PSF", 0x101, start, start + len(keys), len(facts)) + index + keys + values


def png(red, green, blue, width=320, height=176):
    def part(name, data):
        return struct.pack(">I", len(data)) + name + data + struct.pack(">I", zlib.crc32(name + data))
    rows = (b"\0" + bytes((red, green, blue)) * width) * height
    return b"\x89PNG\r\n\x1a\n" + part(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)) + part(b"IDAT", zlib.compress(rows)) + part(b"IEND", b"")


def package(facts, files, content="UP0000-TEST99902_00-0000000000000000", flags=0):
    """A package as for a developer's console: its contents are hidden with SHA-1 of a number that everyone may know"""
    items = [("PARAM.SFO", facts)] + files
    names, data, entries = b"", b"", b""
    at = 32 * len(items)
    for name, _ in items:
        names += name.encode().ljust(-(-len(name) // 16) * 16, b"\0")
    name_at, file_at = at, at + len(names)
    for name, contents in items:
        folder = contents is None
        contents = contents or b""
        entries += struct.pack(">IIQQII", name_at, len(name), file_at, len(contents), (4 if folder else 3) | 0x80000000, 0)
        name_at += -(-len(name) // 16) * 16
        padded = contents.ljust(-(-len(contents) // 16) * 16, b"\0")
        data += padded
        file_at += len(padded)
    plain = entries + names + data
    digest = hashlib.sha1(plain).digest()[:16]
    first, second = digest[:8], digest[8:]
    stream = b"".join(hashlib.sha1((first * 2 + second * 2).ljust(56, b"\0") + struct.pack(">Q", i)).digest()[:16] for i in range(len(plain) // 16))
    hidden = (int.from_bytes(plain, "big") ^ int.from_bytes(stream, "big")).to_bytes(len(plain), "big")
    meta = struct.pack(">III", 1, 4, 3) + struct.pack(">III", 2, 4, 5) + struct.pack(">III", 3, 4, flags)
    start = 0xC0 + len(meta) + (-len(meta) % 16)
    head = struct.pack(">4sHHIIIIQQQ48s16s16s", b"\x7fPKG", 0, 1, 0xC0, 3, len(meta), len(items), start + len(hidden), start, len(hidden), content.encode(), digest, bytes(16))
    return (head.ljust(0xC0, b"\0") + meta).ljust(start, b"\0") + hidden


def signed(elf):
    """A program as a console's development tools sign it: nothing is encrypted, and no key is needed"""
    phoff, shoff = struct.unpack_from(">QQ", elf, 32)
    phentsize, phnum = struct.unpack_from(">HH", elf, 54)
    size = 0x1000
    segments = b""
    for i in range(phnum):
        offset, _, _, filled = struct.unpack_from(">QQQQ", elf, phoff + i * phentsize + 8)
        segments += struct.pack(">QQIIQ", size + offset, filled, 1, 0, 0)
    table = elf[phoff:phoff + phnum * phentsize]
    head = b"SCE\0" + struct.pack(">IHHIQQ", 2, 0x8000, 1, 0, size, len(elf))
    head += struct.pack(">QQQQQQQQQQ", 3, 0x70, 0x90, 0xD0, size + shoff, 0xD0 + len(table), 0, 0, 0, 0)
    head += struct.pack(">QIIQQ", 0x1010000001000003, 0x1000002, 4, 0x1000000000000, 0) + elf[:64] + table + segments
    return head.ljust(size, b"\0") + elf


disc = dict(APP_VER="01.00", CATEGORY="DG", TITLE="Test Game", TITLE_01="Test Game", TITLE_04="Testspiel\nZwei", TITLE_ID="TEST99901", VERSION="01.02",
            PS3_SYSTEM_VER="04.5000", BOOTABLE=1, PARENTAL_LEVEL=0)
extra = package(sfo(APP_VER="01.00", CATEGORY="GD", TITLE="Test Game Extra", TITLE_ID="TEST99901", VERSION="01.00"), [("USRDIR", None), ("USRDIR/extra.txt", b"extra")],
                "UP0000-TEST99901_00-0000000000000001")

# a disc some folders down, and the same one with a strange name
for folder in ("folders/Some Release/TEST99901-[Test Game]", "strange/a \"b\" 'c' ü\n%s"):
    write(folder + "/PS3_DISC.SFB", b".SFB")
    write(folder + "/PS3_GAME/PARAM.SFO", sfo(**disc))
    write(folder + "/PS3_GAME/ICON0.PNG", png(200, 40, 40))
    write(folder + "/PS3_GAME/USRDIR/EBOOT.BIN", signed(program))
    write(folder + "/PS3_GAME/LICDIR/LIC.DAT", b"PS3LICDA".ljust(4096, b"\0"))
    write(folder + "/PS3_GAME/USRDIR/data.bin", bytes(2 << 20))
write("folders/Some Release/TEST99901-[Test Game]/PS3_GAME/PKGDIR/PKG00/INSTALL.PKG", extra)
os.symlink("..", os.path.join(out, "folders/round"))

# an installed game, an update for it, and one for another version
game = dict(APP_VER="01.00", CATEGORY="HG", TITLE="Installed Game", TITLE_ID="TEST99902", VERSION="01.00", PS3_SYSTEM_VER="03.4100", BOOTABLE=1)
write("packages/game.pkg", package(sfo(**game), [("ICON0.PNG", png(40, 200, 40)), ("USRDIR", None), ("USRDIR/EBOOT.BIN", signed(program))]))
update = dict(APP_VER="01.05", CATEGORY="HG", TITLE="Installed Game", TITLE_ID="TEST99902", VERSION="01.00")
write("packages/update.pkg", package(sfo(TARGET_APP_VER="01.00", **update), [("USRDIR", None), ("USRDIR/update.txt", b"1.05")], flags=0x10))
write("packages/late.pkg", package(sfo(**{**update, "APP_VER": "01.09", "CATEGORY": "GD"}, TARGET_APP_VER="01.08"), [("USRDIR", None)], flags=0x10))
write("packages/escape.pkg", package(sfo(**{**game, "TITLE_ID": "TEST99903"}), [("USRDIR", None), ("../../../../../escaped.txt", b"out")], "UP0000-TEST99903_00-0000000000000000"))
whole = package(sfo(**game), [("USRDIR", None), ("USRDIR/EBOOT.BIN", signed(program))])
write("broken/cut.pkg", whole[:len(whole) // 2])
write("programs/Test Program.elf", program)

# the program with one more segment: words at the places where src/repairs.cpp looks for Call of Duty 4's physics lists, and once
# more with one word different
def with_words(words):
    third, code = 64 + 2 * 56, bytearray(0x400)
    for at, value in words.items():
        struct.pack_into(">I", code, at, value)
    whole = bytearray(program.ljust(-len(program) % 0x10000 + len(program), b"\0") + code)
    struct.pack_into(">IIQQQQQQ", whole, third, 1, 5, len(whole) - len(code), 0x150000, 0x150000, len(code), len(code), 0x10000)
    return bytes(whole)
lists = {0x10: 0x3ae00000, 0x18: 0x3b000000, 0x1c: 0x3be10070, 0x250: 0x7c05ba14, 0x254: 0x2b800200, 0x374: 0x38600008, 0x378: 0x3ae00000,
         0x37c: 0x48000005}
write("programs/lists.elf", with_words(lists))
write("programs/other-lists.elf", with_words({**lists, 0x254: 0x2b800400}))

# a list of patches as RPCS3 has them, made up for these tests. The first name is the program's, and what they
# change is a text in it that it never reads
patches = """Version: 1.2
Anchors:
  Same: &Same
    - [ be32, 0x00010300, 0x60000000 ]
PPU-OF-THE-PROGRAM:
  "Better Picture":
    Games:
      "Test Game":
        TEST99901: [ 01.00 ]
      "Installed Game":
        TEST99902: [ All ]
    Author: "Somebody"
    Notes: "Makes it \\"better\\".\\nNeeds nothing."
    Patch Version: 1.1
    Group: Picture
    Patch:
      - [ utf8, AT-THE-TEXT, "Pogue" ]
  "Other Picture":
    Games:
      "Test Game":
        TEST99901: [ 01.00 ]
    Author: "Somebody"
    Patch Version: 1.0
    Group: Picture
    Patch:
      - [ utf8, AT-THE-TEXT, "Other" ]
  "Speed":
    Games:
      "Test Game":
        TEST99901: [ All ]
    Author: "Somebody Else"
    Patch Version: 1.0
    Configurable Values:
      "Times":
        Type: long_range
        Value: 2
        Min: 1
        Max: 10
      "Shape":
        Type: double_enum
        Value: 1.5
        Allowed Values:
          "Wide": 2.25
          "As it is": 1.5
    Patch:
      - [ be32, AT-THE-TEXT, "Times" ]
      - [ bef32, AFTER-THE-TEXT, "Shape" ]
  "Broken":
    Games:
      "Test Game":
        TEST99901: [ All ]
    Patch:
      - [ nonsense, 0x1, 0x1 ]
  "Newer":
    Games:
      "Test Game":
        TEST99901: [ 01.05 ]
      "Installed Game":
        TEST99902: [ 01.05 ]
    Patch Version: 1.0
    Patch:
      - [ load, *Same ]
PPU-0123456789012345678901234567890123456789:
  "Better Picture":
    Games:
      "Test Game":
        TEST99901: [ 01.00 ]
    Patch Version: 1.0
    Patch:
      - [ load, *Same ]
PPU-1111111111111111111111111111111111111111:
  "Of Another Program":
    Games:
      "Rebuilt Game":
        TEST99905: [ All ]
    Patch Version: 1.0
    Patch:
      - [ load, *Same ]
SPU-0123456789012345678901234567890123456789:
  "Of Its Other Processor":
    Games:
      "Rebuilt Game":
        TEST99905: [ All ]
    Patch Version: 1.0
    Patch:
      - [ be32, 0x100, 0x35000000 ]
  "Of Every Game":
    Games:
      "All":
        All: [ All ]
    Patch Version: 1.0
    Patch:
      - [ be32, 0x100, 0x35000000 ]
"""
patches += "SPU-2222222222222222222222222222222222222222:\n" + "".join(f"""  "{name}":
    Games:
      "Kinds":
        TEST99906: [ All ]
    Patch Version: 1.0
    Patch:
      - [ be32, 0x100, 0x35000000 ]
""" for name in ("60FPS Fix", "21:9 Aspect Ratio Fix", "Bug Fix: Quit to Menu Crash", "Debug Menu", "Disable Motion Blur", "Infinite Ammo"))
for word, what in ("PPU-OF-THE-PROGRAM", draw.name(program)), ("AT-THE-TEXT", hex(draw.TEXT)), ("AFTER-THE-TEXT", hex(draw.TEXT + 4)):
    patches = patches.replace(word, what)
write("patches/patch.yml", patches.encode())
write("patches/not-yaml/patch.yml", b"Version: 1.2\nPPU-1: [ {")
write("patches/other-version/patch.yml", b"Version: 9.9\nPPU-1: {}\n")
write("patches/deep/patch.yml", b"[" * 1000000)

# what isn't a game, or is a broken one
noise = b"".join(hashlib.sha256(struct.pack(">I", i)).digest() for i in range(8192))
for end in ("iso", "pkg", "elf", "self", "PUP", "txt", "7z", "chd"):
    write("broken/noise." + end, noise)
    write("broken/empty." + end, b"")
write("broken/pc.elf", b"\x7fELF\2\1\1" + bytes(9) + struct.pack("<HH", 2, 62) + bytes(200))
write("broken/header.pkg", whole[:128] + noise)
write("broken/many.pkg", whole[:0x14] + b"\xff\xff\xff\xff" + whole[0x18:])
write("broken/cut.PUP", b"SCEUF\0\0\0" + struct.pack(">QQQQQ", 1, 0x10000, 4, 0x200, 1 << 30))
write("broken/hash.PUP", (b"SCEUF\0\0\0" + struct.pack(">QQQQQ", 1, 0x10000, 1, 0x80, 0x100) + struct.pack(">QQQQ", 0x300, 0x80, 0x100, 0) + bytes(32)) + bytes(0x200))
write("broken/sfo/PS3_GAME/PARAM.SFO", struct.pack("<4sIIII", b"\0PSF", 0x101, 0xfffffff0, 0xfffffff8, 0xffffffff) + noise[:400])
write("broken/sfo/PS3_GAME/USRDIR/EBOOT.BIN", signed(program))
for folder, title, eboot in ("rebuilt", "TEST99905", signed(program)), ("unreadable", "TEST99905", signed(program)[:2000]), ("kinds", "TEST99906", signed(program)):
    write(f"patches/{folder}/PS3_GAME/PARAM.SFO", sfo(**{**disc, "TITLE_ID": title}))
    write(f"patches/{folder}/PS3_GAME/USRDIR/EBOOT.BIN", eboot)
write("broken/no-program/PS3_GAME/PARAM.SFO", sfo(**{**disc, "TITLE_ID": "TEST99904"}))
os.makedirs(os.path.join(out, "nothing"), exist_ok=True)


# images: as they are, and with the second of three regions encrypted, as discs are
def image():
    made = os.path.join(out, "plain.tmp")
    folder = os.path.join(out, "folders/Some Release/TEST99901-[Test Game]")
    subprocess.run(["genisoimage", "-quiet", "-iso-level", "3", "-allow-lowercase", "-o", made, folder], check=True, stderr=subprocess.DEVNULL)
    with open(made, "rb") as file:
        data = bytearray(file.read())
    os.remove(made)
    return data


try:
    data = image()
except FileNotFoundError:
    sys.exit()
sectors = len(data) // 2048
licence = data.index(b"PS3LICDA") // 2048
boot = data.index(signed(program)[:64]) // 2048
first, last = min(licence, boot), max(licence + 2, boot + len(signed(program)) // 2048 + 1)
data[:24] = struct.pack(">IIIIII", 2, 0, 0, first - 1, last, sectors - 1)
write("images/Test Game.iso", data)
write("images/cut.iso", data[:first * 2048 + 1024])
# a folder that is its own subfolder
loop = bytearray(data)
outer, inner = (loop.index(bytes([len(name)]) + name) - 32 for name in (b"PS3_GAME", b"USRDIR"))
loop[inner + 2:inner + 18] = loop[outer + 2:outer + 18]
write("images/loop.iso", loop)
key = os.urandom(16)
for sector in range(first, last):  # the console's own way: each sector by itself
    at = sector * 2048
    data[at:at + 2048] = subprocess.run(["openssl", "enc", "-aes-128-cbc", "-nopad", "-K", key.hex(), "-iv", "%032x" % sector], input=data[at:at + 2048], capture_output=True, check=True).stdout
for name in ("no-key", "bad-key", "key"):
    write(f"images/{name}/Test Game.iso", data)
write("images/bad-key/Test Game.dkey", os.urandom(16).hex().encode())
write("images/key/Test Game.dkey", key.hex().encode())
