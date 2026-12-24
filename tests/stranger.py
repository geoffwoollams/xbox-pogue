"""Plays a computer that isn't another console: stranger.py good|bad ADDRESS-ELSEWHERE SECONDS
Waits for a console's broadcast, then sends it a good frame from an address outside its networks, or what it mustn't take: frames
that are too short or too long, and noise."""
import os
import socket
import sys
import time

near, far = (socket.socket(socket.AF_INET, socket.SOCK_DGRAM) for _ in range(2))
near.bind(("", 3075))
far.bind((sys.argv[2], 3075 + 100))
near.settimeout(int(sys.argv[3]))
frame, console = near.recvfrom(4096)
mac = frame[6:12]
good = mac + b"\x02\x00\x00\x00\x00\x01" + b"\x88\xb6" + bytes(46)
hello = b"\xff" * 6 + os.urandom(6) + b"\x88\xb5" + b"xbased hello"  # cut short
names = [hello + bytes(9) + name for name in (b"\xff" * 9, b"\x09" + bytes(8) + b"N1\0\1\xff", b"\xff" + bytes(8) + b"N1\2\4" + b"\x0fA" * 200, b"\x06" + bytes(8) + b"N1\2\1\1/")]
until = time.time() + 6
while time.time() < until:
    if sys.argv[1] == "good":
        far.sendto(good, console)
    for bad in [] if sys.argv[1] == "good" else [b"", good[:1], good[:13], good + bytes(1537 - len(good)), good + bytes(9000), b"\xff" * 6 + os.urandom(500), hello, *names]:
        near.sendto(bad, console)
    time.sleep(0.05)
print("told", console[0])
