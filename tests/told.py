#!/usr/bin/env python3
"""What the test game that reads its content (images.py) wrote down: told.py FILE names|all"""
import hashlib
import hmac
import struct
import sys

data = open(sys.argv[1], "rb").read()
read, wrote, deleted, looked = struct.unpack_from("<4I", data)
key, entry, about = data[16:32], data[32:128], data[128:]
name = entry[0x40:0x40 + struct.unpack_from("<I", entry, 0x3C)[0]].decode() if not looked else "nothing"
if sys.argv[2] == "names":
    sys.exit(print(name))
own = hmac.new(key, about[0x24:0x28], hashlib.sha1).digest()
good = not read and any(key) and hmac.new(own, about[0x14:struct.unpack_from("<I", about, 0x18)[0]], hashlib.sha1).digest() == about[:20]
print("signed" if good else "not signed", f"{wrote:x} {deleted:x}", name)
