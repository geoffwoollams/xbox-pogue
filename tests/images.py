#!/usr/bin/env python3
"""Makes small Xbox discs for tests/run.sh, so that no game is needed: images.py FOLDER

Their programs are our own: one that fills the screen with a colour that changes, one that goes back to the dashboard,
one that crashes, one that talks to others on the network, one that saves a file again and again, one that reads its downloadable content, and one that does what a console answers in its own way and quits only if the answers are right."""
import os
import struct
import sys

if len(sys.argv) != 2 or sys.argv[1].startswith("-"):
    sys.exit("usage: images.py FOLDER")
out = sys.argv[1]
BASE, TEXT = 0x10000, 0x12000
SECTOR = 2048


def code(kind):
    """Machine code at TEXT. The kernel's functions are called through the table at its start"""
    # MmAllocateContiguousMemoryEx, AvSetDisplayMode, KeDelayExecutionThread, HalReturnToFirmware, NtCreateMutant, NtReleaseMutant,
    # ExQueryNonVolatileSetting, NtCreateFile, NtWriteFile, NtReadFile, NtDeleteFile, NtQueryDirectoryFile, XboxHDKey
    functions = [166, 3, 99, 49, 192, 221, 24, 190, 236, 219, 195, 207, 323]
    data = b"".join(struct.pack("<I", 0x80000000 | n) for n in functions) + bytes(4)
    wait = TEXT + len(data)
    data += struct.pack("<q", -166667)  # a sixtieth of a second

    def push(value): return b"\x68" + struct.pack("<I", value)
    def call(number): return b"\xff\x15" + struct.pack("<I", TEXT + number * 4)
    start = TEXT + len(data)
    delay = push(wait) + push(0) + push(0) + call(2)
    show = push(4) + push(0x1000) + push(0x03FFAFFF) + push(0) + push(640 * 480 * 4) + call(0)
    show += b"\x89\xc7"                                     # mov edi, eax
    show += b"\x25\xff\xff\xff\x0f\x50"                     # and eax, 0x0FFFFFFF; push eax
    show += push(2560) + push(0x1E) + push(0x88070701) + push(0) + push(0xFD000000) + call(1)
    show += b"\x31\xdb"                                     # xor ebx, ebx
    loop = b"\x89\xd8\xc1\xe0\x04\x25\x00\xff\x00\x00"      # mov eax, ebx; shl eax, 4; and eax, 0xFF00: starts again after 68 s
    loop += b"\x0d\x00\x00\xff\x00"                         # or eax, 0xFF0000
    loop += b"\x57\xb9" + struct.pack("<I", 640 * 480)      # push edi; mov ecx, the pixels
    loop += b"\xfc\xf3\xab\x5f\x43" + delay                 # cld; rep stosd; pop edi; inc ebx
    if kind == "show":
        body = show + loop + b"\xe9" + struct.pack("<i", -len(loop) - 5)
    elif kind == "saves":  # what the screen shows goes over the last in one write, so a whole file is of one colour
        def word(value): return struct.pack("<I", value)
        name = b"\\Device\\Harddisk0\\partition1\\save.bin"
        at = start + len(show) + 5                          # the data, which a jump goes over: a handle, a status, where to write
        about = struct.pack("<HHIIII", len(name), len(name) + 1, at + 44, 0, at + 24, 0x40)
        words = bytes(24) + about + name + b"\0"
        body = show + b"\xe9" + word(len(words)) + words
        body += push(0x60) + push(5) + push(0) + push(0x80) + push(0) + push(at + 4) + push(at + 32) + push(0x40100000) + push(at) + call(7)
        loop = loop[:-len(delay)] + push(at + 12) + push(640 * 480 * 4) + b"\x57" + push(at + 4) + push(0) * 3 + b"\xff\x35" + word(at) + call(8)
        body += loop + b"\xe9" + struct.pack("<i", -len(loop) - 5)
    elif kind == "reads":
        body = show + reads(start + len(show), push, call)
        loop = loop.replace(b"\x0d\x00\x00\xff\x00", b"\x0b\x05" + struct.pack("<I", start + len(show) + 5))  # or eax, [the colour]
        body += loop + b"\xe9" + struct.pack("<i", -len(loop) - 5)
    elif kind == "blue":
        loop = loop.replace(b"\x0d\x00\x00\xff\x00", b"\x0d\xff\x00\x00\x00")
        body = show + loop + b"\xe9" + struct.pack("<i", -len(loop) - 5)
    elif kind == "links":
        listen, talk = links(push, call)
        loop = loop.replace(b"\x0d\x00\x00\xff\x00", b"\x0b\x05" + struct.pack("<I", LINK + 0x40))  # or eax, [the colour]
        loop += talk
        body = listen + show + loop + b"\xe9" + struct.pack("<i", -len(loop) - 5)
    elif kind == "quit":
        body = show + delay * 60 + push(1) + call(3) + b"\xeb\xfe"
    elif kind == "asks":
        body = asks(start + len(show), push, call)
        body = show + body + push(1) + call(3) + b"\xeb\xfe"
    else:
        body = show + delay * 60 + b"\x31\xc0\x89\x00\xeb\xfe"  # writes to address 0
    return data + body, start


LINK = 0x82000000  # where the program that talks to others has its frames, at 0x2000000 of the console's memory


def links(push, call):
    """Code that readies the network chip, and code for each frame: it says something, in the largest frame there is, to everyone until it hears another
    console, and then to that one. The colour at LINK + 0x40 is red, and blue once something was said to this console alone"""
    chip, place = 0xFEF00000, LINK & 0x0FFFFFFF
    sent, heard, said, got = LINK, LINK + 0x10, LINK + 0x100, LINK + 0x800  # two descriptors, two frames
    def word(value): return struct.pack("<I", value)
    def put(at, value): return b"\xc7\x05" + word(at) + word(value)                 # mov dword [at], value
    def copy(to, at): return b"\xa1" + word(at) + b"\xa3" + word(to)               # mov eax, [at]; mov [to], eax
    def copy2(to, at): return b"\x66\xa1" + word(at) + b"\x66\xa3" + word(to)     # the same with ax
    ready = put(heard, place + 0x800) + put(heard + 4, 0x8000 << 16 | 0x5FF)
    start = push(4) + push(0x1000) + push(place + 0xFFF) + push(place) + push(0x1000) + call(0)
    start += push(LINK + 0x50) + push(6) + push(LINK + 0x20) + push(LINK + 0x54) + push(0x101) + call(6)  # its address
    start += put(LINK + 0x40, 0xFF0000) + put(said, 0xFFFFFFFF) + put(said + 4, 0xFFFF) + put(said + 12, 0xB688)
    start += copy(said + 6, LINK + 0x20) + copy2(said + 10, LINK + 0x24)
    start += copy(chip + 0xA8, LINK + 0x20) + copy(chip + 0xAC, LINK + 0x24)
    start += put(chip + 0x100, place) + put(chip + 0x104, place + 0x10) + put(chip + 0x108, 0) + put(chip + 0x144, 0x10)
    start += put(chip + 0x144, 0) + put(chip + 0x84, 1) + put(chip + 0x94, 1) + ready
    blue = put(LINK + 0x40, 0xFF)
    answer = copy(said, got + 6) + copy2(said + 4, got + 10)
    answer += b"\xf6\x05" + word(got) + b"\x01\x75" + bytes([len(blue)]) + blue + ready  # test byte [got], 1; jnz over blue
    each = b"\xf7\x05" + word(heard + 4) + word(0x80000000) + b"\x75" + bytes([len(answer)]) + answer  # test [heard + 4], ..; jnz
    each += put(sent, place + 0x100) + put(sent + 4, 0x8001 << 16 | 1513) + put(chip + 0x144, 1)
    return start, each


def asks(at, push, call):
    """Code to run at `at`: two faults that the program's own handler takes, and a mutant let go without having it. A wrong
    answer ends in a write to address 0"""
    def word(value): return struct.pack("<I", value)
    code, back = at + 4, at             # the exception's code is kept at `code`, where to go on at `back`
    handler = b"\x8b\x44\x24\x04\x8b\x00\xa3" + word(code)                       # mov eax, [esp + 4]; mov eax, [eax]; mov [code], eax
    handler += b"\x8b\x44\x24\x0c\x8b\x0d" + word(back)                          # mov eax, [esp + 12]; mov ecx, [back]
    handler += b"\x89\x88" + word(0x224) + b"\x31\xc0\xc3"                       # mov [eax + Eip], ecx; xor eax, eax; ret
    data = b"\xeb" + bytes([8 + len(handler)]) + bytes(8) + handler                # jumps over them
    code, back = code + 2, back + 2
    data = data.replace(word(code - 2), word(code)).replace(word(back - 2), word(back))
    wrong = b"\x74\x06\x31\xc0\x89\x00\xeb\xfe"                                 # je on; xor eax, eax; mov [eax], eax; on:

    def fault(instructions, answer):
        nonlocal data
        body = push(at + 10) + b"\x64\xff\x35" + word(0) + b"\x64\x89\x25" + word(0)  # push the handler; push fs:[0]; mov fs:[0], esp
        body += b"\xc7\x05" + word(back) + word(at + len(data) + len(body) + 10 + len(instructions)) + instructions
        body += b"\x64\x8f\x05" + word(0) + b"\x58\x81\x3d" + word(code) + word(answer) + wrong  # pop fs:[0]; pop eax; cmp [code], answer
        data += body
    fault(b"\x31\xc9\x31\xd2\xb8\x01\x00\x00\x00\xf7\xf1", 0xC0000094)            # 1 / 0
    fault(b"\xb8" + word(0x50000000) + b"\xff\xe0", 0xC0000005)                     # a jump to where nothing is
    for owned, answer in ((0, 0xC0000046), (1, 0)):
        data += push(owned) + push(0) + push(code) + call(4)
        data += push(0) + b"\xff\x35" + word(code) + call(5) + b"\x3d" + word(answer) + wrong
    return data


CONTENT = b"\\Device\\Harddisk0\\partition1\\TDATA\\54530010\\$c"


def reads(at, push, call):
    """Code to run at `at`: it reads its content's description and data, tries to write over it and to delete it, looks what is there, and
    writes what came of it in told.bin: a status for each (reading, writing, deleting, looking), the console's key, the first name
    in the folder, and the description. The data's first four bytes are kept at `at` + 5, for the screen; red until then"""
    def word(value): return struct.pack("<I", value)
    names = [CONTENT + b"\\5453001000000001\\ContentMeta.xbx", CONTENT + b"\\5453001000000001\\data.bin", CONTENT, CONTENT.split(b"TDATA")[0] + b"told.bin"]
    # the colour, a handle, a status of two words, then what is written: four statuses, the key, an entry of a folder, the description
    places = at + 5
    handle, status, told = places + 4, places + 8, places + 16
    key, entry, about = told + 16, told + 32, told + 32 + 0x60
    size = about + 0x100 - told
    words, objects = word(0xFF0000) + bytes(12 + size), []
    for name in names:
        objects.append(places + len(words))
        text = objects[-1] + 20
        words += struct.pack("<III", 0, text - 8, 0x40) + struct.pack("<HHI", len(name), len(name) + 1, text) + name + b"\0"

    def keep(place): return b"\xa3" + word(place)                                    # mov [place], eax
    def opened(which, access, how, options): return push(options) + push(how) + push(7) + push(0x80) + push(0) + push(status) + push(objects[which]) + push(access) + push(handle) + call(7)
    def move(number, to, length): return push(0) + push(length) + push(to) + push(status) + push(0) * 3 + b"\xff\x35" + word(handle) + call(number)
    code = opened(0, 0x80100000, 1, 0x60) + move(9, about, 0x100) + keep(told)
    code += opened(1, 0x80100000, 1, 0x60) + move(9, places, 4)
    code += opened(1, 0x40100000, 5, 0x60) + keep(told + 4)
    code += push(objects[1]) + call(10) + keep(told + 8)
    code += opened(2, 0x80100001, 1, 0x21)
    code += push(1) + push(0) + push(1) + push(0x60) + push(entry) + push(status) + push(0) * 3 + b"\xff\x35" + word(handle) + call(11) + keep(told + 12)
    code += b"\x8b\x35" + word(TEXT + 12 * 4) + b"\xbf" + word(key) + b"\xb9" + word(4) + b"\xfc\x57\xf3\xa5\x5f"  # mov esi, [the key's place]; mov edi, key; mov ecx, 4; rep movsd
    code += opened(3, 0x40100000, 5, 0x60) + move(8, told, size)
    return b"\xe9" + word(len(words)) + words + b"\x57" + code + b"\x5f"           # (edi is the screen's)


def description(title, offer, name):
    """A ContentMeta.xbx, signed by nobody"""
    text = ("[Default]\r\nName=" + name + "\r\n").encode("utf-16-le")
    head = bytes(20) + b"XCSF" + struct.pack("<IIIII", 0x88, 1, 0, title, offer) + struct.pack("<I", title)
    return head.ljust(0x88, b"\0") + text


def picture():
    """An XPR0 picture of 64 by 64: red, green, blue and see-through quarters, in Z order"""
    pixels = bytearray(64 * 64 * 4)
    for y in range(64):
        for x in range(64):
            at = sum((x >> b & 1) << 2 * b | (y >> b & 1) << 2 * b + 1 for b in range(6))
            colour = [(0, 0, 255, 255), (0, 255, 0, 255), (255, 0, 0, 255), (0, 0, 0, 0)][(y >= 32) * 2 + (x >= 32)]
            pixels[at * 4:at * 4 + 4] = bytes(colour)
    head = struct.pack("<4sIIIIIII", b"XPR0", 0x800 + len(pixels), 0x800, 0x40001, 0, 0, 6 << 20 | 6 << 24 | 0x06 << 8 | 0x29, 0)
    return head.ljust(0x800, b"\xad") + bytes(pixels)


def program(name, title, kind="show", version=3, regions=5):
    text, entry = code(kind)
    icon = picture()
    head = bytearray(0x1000)
    sections = [(b".text\0", 7, TEXT, 0x1000, text), (b"$$XTIMAGE\0", 2, TEXT + 0x1000, 0x2000, icon)]
    image = TEXT + 0x1000 + (len(icon) + 0xFFF & ~0xFFF) - BASE
    struct.pack_into("<4s", head, 0, b"XBEH")
    struct.pack_into("<IIIIIIIII", head, 0x104, BASE, len(head), image, 0x178, 0, BASE + 0x178, len(sections), BASE + 0x400, 0)
    struct.pack_into("<IIIII", head, 0x128, entry ^ 0xA8FC57AB, 0, 0x10000, 0x100000, 0x1000)
    struct.pack_into("<I", head, 0x158, TEXT ^ 0x5B6D40B6)
    struct.pack_into("<II", head, 0x160, 0, BASE + 0x700)  # no libraries
    struct.pack_into("<III", head, 0x178, 0x1D0, 0, title)
    head[0x178 + 0xC:0x178 + 0xC + 80] = name.encode("utf-16-le").ljust(80, b"\0")
    struct.pack_into("<IIIIII", head, 0x178 + 0x9C, 2, regions, 0, 1, version, 0)
    body = b""
    for n, (label, flags, place, raw, data) in enumerate(sections):
        name_at = 0x500 + n * 32
        head[name_at:name_at + len(label)] = label
        struct.pack_into("<IIIIIIIII", head, 0x400 + n * 0x38, flags, place, len(data), raw, len(data), BASE + name_at, 0,
                         BASE + 0x600 + n * 4, BASE + 0x602 + n * 4)
        body = body.ljust(raw - 0x1000, b"\0") + data
    return bytes(head) + body


def disc(files):
    """An XDVDFS image of these files, in one folder"""
    places, at = [], 40
    for name, data in files:
        places.append((name, at, len(data), data))
        at += -(-len(data) // SECTOR)
    # each entry has the next one, by name, to its right
    folder = b""
    places.sort(key=lambda p: p[0].upper())
    for n, (name, sector, size, _) in enumerate(places):
        length = 14 + len(name) + 3 & ~3
        right = 0 if n == len(places) - 1 else (len(folder) + length) // 4
        folder += (struct.pack("<HHIIBB", 0, right, sector, size, 0x20, len(name)) + name.encode()).ljust(length, b"\xff")
    image = bytearray(at * SECTOR)
    head = b"MICROSOFT*XBOX*MEDIA" + struct.pack("<IIQ", 33, SECTOR, 0)
    image[32 * SECTOR:32 * SECTOR + len(head)] = head
    image[33 * SECTOR - 20:33 * SECTOR] = b"MICROSOFT*XBOX*MEDIA"
    image[33 * SECTOR:34 * SECTOR] = folder.ljust(SECTOR, b"\xff")
    for _, sector, size, data in places:
        image[sector * SECTOR:sector * SECTOR + size] = data
    return bytes(image)


def cci(image):
    """The same image as CCI, its empty sectors packed with LZ4"""
    body, index = b"", []
    for at in range(0, len(image), SECTOR):
        sector = image[at:at + SECTOR]
        packed = sector == sector[:1] * SECTOR
        index.append((32 + len(body)) >> 2 | packed << 31)
        if packed:  # a byte, 2042 times the one before, and five more, with a count of the padding in front
            sector = b"\x1f" + sector[:1] + b"\x01\x00" + b"\xff" * 7 + bytes([238]) + b"\x50" + sector[:5]
            padding = -(len(sector) + 1) % 4
            sector = bytes([padding]) + sector + bytes(padding)
        body += sector
    index.append((32 + len(body)) >> 2)
    head = struct.pack("<4sIQQIBBH", b"CCIM", 32, len(image), 32 + len(body), SECTOR, 1, 2, 0)
    return head + body + struct.pack(f"<{len(index)}I", *index)


def write(name, data):
    path = os.path.join(out, name)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as file:
        file.write(data)


shows = program("Test Game", 0x54530001)
padding = ("data.bin", bytes(range(256)) * 400)
write("Test Game.iso", disc([("default.xbe", shows), padding]))

# patches for it in each format, which all turn the red into blue: or eax, 0xFF0000 becomes or eax, 0xFF
red, blue = b"\x0d\x00\x00\xff\x00", b"\x0d\xff\x00\x00\x00"
at = shows.index(red)
place = TEXT + at - 0x1000
mods = "../patches/mods/54530001"
write(mods + ".3/blue 60fps/mod.txt", f"""name: Blue
author: Us
description: Turns it blue.

[default.xbe]
0x{place:08X}: {red.hex(" ")} -> {blue.hex(" ")}
""".encode())
write(mods + "/Test Game {Widescreen} (NTSC) [Someone].JMP", f"""#Jay's Magic Patcher
system=Xbox
game-title=Test Game
region=NTSC
version=54530001 (TS-001)
author=Someone Else
notes=Blue <b>too</b>
#The colour
{red.hex()}
{blue.hex()}""".encode())
write(mods + "/Test Game {720p} (NTSC) [Someone].JMP", b"system=Xbox\nversion=54530001 (TS-001)\nauthor=X\nnotes=\n#No\nFEEDFACE00\nFEEDFACE01")
write(mods + "/Offset.ips", b"PATCH" + at.to_bytes(3, "big") + len(blue).to_bytes(2, "big") + blue + b"EOF")
write(mods + ".3/cheats.txt", f"[Always blue]\nnote: Every frame\nw32 0x{place + 1:08X} 0xFF\n".encode())
write("packed.cci", cci(disc([("default.xbe", shows), padding])))
with open(os.path.join(out, "full.iso"), "wb") as whole:  # a whole disc: the game's part comes after the one for video players
    whole.seek(0x18300000)
    whole.write(disc([("default.xbe", shows), padding]))
write("folder/default.xbe", program("Über Spiel ゲーム", 0x54530002, regions=2))
write("folder/data.bin", padding[1])
write("deep/down/here/Deep.xiso", disc([("default.xbe", program("Deep", 0x54530003, version=0x100))]))
write("quits.iso", disc([("default.xbe", program("Quits", 0x54530004, "quit"))]))
write("crashes.iso", disc([("default.xbe", program("Crashes", 0x54530005, "crash"))]))
write("asks.iso", disc([("default.xbe", program("Asks", 0x54530006, "asks"))]))
write("saves.iso", disc([("default.xbe", program("Saves", 0x54530008, "saves"))]))
write("links.iso", disc([("default.xbe", program("Links", 0x54530007, "links"))]))
# a program whose list of sections is just below where it is loaded, with a patch that asks where it lands, and a cheat file whose
# check of the game's release points past its end: places that come out small again when something is added to them
odd = bytearray(program("Wraps", 0x54530009))
odd[0x120:0x124] = struct.pack("<I", BASE - 8)
write("wraps.iso", disc([("default.xbe", bytes(odd))]))
write("../patches/mods/54530009/Wraps {Misc} (NTSC) [Us].JMP", b"#\nsystem=Xbox\nversion=54530009\nauthor=Us\nnotes=\n#\n2000:00")


def cheats(name, title, code, table=0):
    """A cheat file with one cheat, as it is in memory: where its table and its code are at 0x16 and 0x1A"""
    texts = name.encode() + b"\0"
    at = 0x40 + len(code)
    head = struct.pack("<10xIIIII", 0x30, at, at + 16, table or 0x40, 0x40 if table else 0).ljust(0x40, b"\0")
    return head + code + struct.pack("<4I", at + 28, at + 28, at + 28, 0) + struct.pack("<3I", title, 0, 0) + texts


check = b"\xbf\x14\x01\x01\x00\x8d\xb5" + struct.pack("<I", 0) + b"\x8d\x8d" + struct.pack("<I", 4) + b"\x8d\x95" + struct.pack("<I", 0xFFFFFFFE)
check += b"\x2b\xce\x8b\x1d\x44\x01\x01\x00\xc1\xe9\x02\x81\x3f" + bytes(4) + b"\xc3" + bytes(16)
write("../patches/cheats/54530009/check.etm", cheats("Check", 0x54530009, check))
write("cheats.iso", disc([("default.xbe", program("Cheats", 0x5453000A))]))
scrambled, less = bytearray(bytes(4) + b"ABCDEF-G\0\0" + cheats("Table", 0x5453000A, b"\xc3", 0xFFFFFFF0)), 0
for each in range(4, len(scrambled)):
    scrambled[each] = scrambled[each] + less & 0xFF
    less += 3 + len(scrambled) - each
scrambled[:4] = struct.pack("<I", (scrambled[0x27] + scrambled[0x2F] + scrambled[0x37] & 0xFF) * 0xFFFFFF & 0xFFFFFFFF)
write("../patches/cheats/5453000A/table.xbtf", scrambled)
write("odd/360.iso", disc([("default.xex", b"XEX2" + bytes(4000)), padding]))
write("odd/360/default.xex", b"XEX2" + bytes(4000))
write("odd/video.iso", disc([padding]))
write("odd/cut.iso", disc([("default.xbe", shows), padding])[:-60000])
write("odd/bad-program.iso", disc([("default.xbe", b"MZ" + bytes(9000))]))
write("odd/cut-program.iso", disc([("default.xbe", shows[:0x200])]))
write("odd/noise.iso", os.urandom(300000))
write("odd/noise.cci", b"CCIM" + os.urandom(300000))
write("odd/noise.chd", b"MComprHD" + os.urandom(300000))
write("odd/empty.iso", b"")
write("odd/text.txt", b"hello\n")
write("none/readme.txt", b"hello\n")

# a game with downloadable content, its update, and what isn't its own
write("reads.iso", disc([("default.xbe", program("Reads", 0x54530010, "reads"))]))
extras = "../extras/"
write(extras + "TDATA/54530010/$c/5453001000000001/ContentMeta.xbx", description(0x54530010, 1, "Neue Straßen"))
write(extras + "TDATA/54530010/$c/5453001000000001/data.bin", struct.pack("<I", 0xFF00) + bytes(100))
write(extras + "TDATA/54530010/$u/default.xbe", program("Reads", 0x54530010, "blue", version=4))
write(extras + "older/$u/default.xbe", program("Reads", 0x54530010, "blue", version=2))
# (newer, for other parts of the world: Japan, and only one of the game's two)
write(extras + "editions/japan/$u/default.xbe", program("Reads", 0x54530010, version=9, regions=2))
write(extras + "editions/part/$u/default.xbe", program("Reads", 0x54530010, version=8, regions=1))
write(extras + "By another name/contentmeta.xbx", description(0x54530001, 7, "Elsewhere"))
write(extras + "Update/ContentMeta.xbx", description(0x54530001, 0, "Update 2"))
write(extras + "Update/default.xbe", program("Test Game", 0x54530001, "blue", version=9))
write(extras + "damaged/54530010/$c/5453001000000002/data.bin", b"hello")
write(extras + "damaged/cut/ContentMeta.xbx", description(0x54530010, 3, "Cut")[:0x60])
write(extras + "saved/ContentMeta.xbx", b"not one" * 20)
write(extras + "Reads/default.xbe", program("Reads", 0x54530010, "reads"))
write(extras + "Reads/$c/5453001000000005/ContentMeta.xbx", description(0x54530010, 5, "Beside"))
