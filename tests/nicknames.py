"""The console's list of nicknames: nicknames.py write FILE NAME... makes one, as a game would; nicknames.py read FILE prints its names.
50 entries of 68 bytes: the title id of the game that wrote it, and up to 31 letters in UTF-16 with a zero after them."""
import sys

what, path, *names = sys.argv[1:]
if what == "write":
    entries = b"".join(b"\x01\x00\x53\x54" + name.encode("utf-16le").ljust(64, b"\0") for name in names)
    with open(path, "wb") as file: file.write(entries.ljust(3400, b"\0"))
else:
    with open(path, "rb") as file: data = file.read()
    entries = [data[at + 4:at + 68].decode("utf-16le").split("\0")[0] for at in range(0, len(data), 68)]
    print("|".join(filter(None, entries)) if len(data) == 3400 else f"{len(data)} bytes")
