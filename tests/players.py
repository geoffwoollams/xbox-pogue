"""Several copies side by side, one player each (--only-players): players.py PROGRAM GAME FOLDER PADS-LIBRARY
To be run by hidden-desktop.sh x11, where the newest window is in front. The controllers are made up (pads.c) and nothing else sees them."""
import ctypes
import json
import os
import re
import shutil
import signal
import socket
import struct
import subprocess
import sys
import threading
import time

# With no processes but its own, so that it is the same whether Steam runs or not
if os.getpid() != 1:
    sys.exit(subprocess.run(["unshare", "-p", "-f", "--kill-child", "--mount-proc", sys.executable, "-I", *sys.argv]).returncode)
program, game, work, library = sys.argv[1:]
passed = failed = 0
KEY, ABS, FF = 1, 3, 0x15
SOUTH, EAST, SELECT, HOME = 0x130, 0x131, 0x13A, 0x13C
A, B = "0x1", "0x2"  # as `held` has the console's


def check(good, what):
    global passed, failed
    if good:
        passed += 1
    else:
        failed += 1
        print("FAILED: players:", what, flush=True)


def until(true, seconds=30):
    end = time.time() + seconds
    while not true():
        if time.time() > end: return False
        time.sleep(0.05)
    return True


class Pad:
    def __init__(self, number, port, serial=""):
        self.plug(number, port, serial)

    def plug(self, number, port, serial=""):
        self.node, self.open, self.shaken = f"event{number}", [], 0
        place = f"{work}/sys/usb1/{port}/{port}:1.0/input/input{number}"
        os.makedirs(place)
        self.place = place
        for name, text in ("uniq", serial), ("phys", f"usb-{port}/input0"):
            with open(f"{place}/{name}", "w") as file: file.write(text + "\n")
        os.makedirs(f"/sys/class/input/{self.node}")
        os.symlink(place, f"/sys/class/input/{self.node}/device")
        self.door = socket.socket(socket.AF_UNIX)
        self.door.bind(f"/dev/input/{self.node}")
        self.door.listen(50)
        threading.Thread(target=self.serve, args=(self.door,), daemon=True).start()
        os.chmod(f"/dev/input/{self.node}", 0o600)  # programs look again when a node's rights change, as udev does

    def unplug(self):
        os.unlink(f"/dev/input/{self.node}")
        os.unlink(f"/sys/class/input/{self.node}/device")
        os.rmdir(f"/sys/class/input/{self.node}")
        self.door.shutdown(socket.SHUT_RDWR)
        for each in list(self.open): each.shutdown(socket.SHUT_RDWR)
        shutil.rmtree(self.place)

    def serve(self, door):
        while True:
            try: caller, _ = door.accept()
            except OSError: return
            self.open.append(caller)
            threading.Thread(target=self.hear, args=(caller,), daemon=True).start()

    def hear(self, caller):
        try:
            while data := caller.recv(24):
                if len(data) == 24 and struct.unpack("qqHHi", data)[2] == FF: self.shaken += 1
        except ConnectionResetError: pass  # (its program ended with something unread)
        self.open.remove(caller)
        caller.close()

    def button(self, code, down):
        now = divmod(time.time_ns() // 1000, 1000000)
        data = struct.pack("qqHHi", *now, KEY, code, down) + struct.pack("qqHHi", *now, 0, 0, 0)
        for each in list(self.open):
            try: each.sendall(data)
            except BrokenPipeError: pass  # (its program is just ending)


class Copy:
    def __init__(self, name, *options, **variables):
        self.name, folder = name, f"{work}/{name}"
        os.makedirs(folder)
        self.script, self.log, self.asked = f"{folder}/script", f"{folder}/data/log.txt", 0
        with open(self.script, "w") as file: file.write("pads 0\n")
        env = dict(os.environ, HOME=folder, XBOX_POGUE_DATA=f"{folder}/data", XBOX_POGUE_SCRIPT=self.script, SDL_AUDIO_DRIVER="dummy",
                   XDG_CACHE_HOME=f"{work}/cache", XDG_CONFIG_HOME=folder, SDL_JOYSTICK_DISABLE_UDEV="1", LD_PRELOAD=library, PADS_SEES_ALL="1")
        for name, value in variables.items():
            if value: env[name] = value
            else: del env[name]
        # Steam ended without taking this away, and the number is another program's now
        os.makedirs(f"{folder}/.steam")
        with open(f"{folder}/.steam/steam.pid", "w") as file: file.write(f"{os.getpid()}\n")
        with open(f"{folder}/out", "w") as out:
            self.process = subprocess.Popen([program, "launch", game, "--windowed", *options], env=env, stdout=out, stderr=out)

    def text(self):
        try:
            with open(self.log, errors="replace") as file: return file.read()
        except FileNotFoundError: return ""

    def do(self, line):
        with open(self.script, "a") as file: file.write(line + "\n")

    def ask(self):
        """What its console's controllers and its menu are doing: player 1's analogue buttons, or None, and the menu"""
        self.asked += 1
        tag = f"held q{self.asked}:"
        self.do(f"held q{self.asked}")
        if not until(lambda: f"{tag} menu" in self.text()): return "no answer", ""
        lines = [line.split(tag)[1] for line in self.text().splitlines() if tag in line]
        held = [re.search(r"player (\d), (\S+) (\S+)", line) for line in lines[:-1]]
        return "+".join(f"{h[3]}" if h[1] == "1" else f"player {h[1]}" for h in held) or None, lines[-1].split()[-1]


def heard(copies, what, expected):
    """Which copies hear a press, which may take a moment"""
    def ask():
        nonlocal found
        answers = []
        threads = [threading.Thread(target=lambda c=c: answers.append((c.name, c.ask()[0]))) for c in copies]
        for t in threads: t.start()
        for t in threads: t.join()
        found = {name: held for name, held in answers if held}
        return found == expected
    found = {}
    until(ask, 10)
    check(found == expected, f"{what}: {found}, not {expected}")


def press(pad, copies, what, expected, code=SOUTH, held=A):
    pad.button(code, 1)
    time.sleep(0.3)
    heard(copies, what, {name: held for name in expected})
    pad.button(code, 0)
    time.sleep(0.2)


def opened(pads, what, expected):
    now = lambda: [len(pad.open) for pad in pads]
    until(lambda: now() == expected, 5)
    time.sleep(0.5)  # a program that opened one asks which buttons are down, and is told none
    check(now() == expected, f"{what}: open {now()} times, not {expected}")


subprocess.run(["mount", "-t", "tmpfs", "none", "/sys/class/input"], check=True)
# (the system found the second one first)
two, one, other = Pad(20, "1-2"), Pad(30, "1-1", "00:00:00:00"), Pad(55, "1-3")
env = dict(os.environ, SDL_JOYSTICK_DISABLE_UDEV="1", LD_PRELOAD=library)
listed = [c["id"] for c in json.loads(subprocess.run([program, "controllers"], env=env, capture_output=True, text=True).stdout)]
check(len(listed) == 3 and listed[1] == listed[0] + "#2" and listed[2][:32] != listed[0], f"controllers: {listed}")
first, second = listed[0], listed[1]

copies = [Copy("second", "--only-players", "--player", second + "=1", POGUE_OVERLAY_HOME_WITH_STEAM="1")]
until(lambda: "first picture" in copies[0].text())
copies += [Copy("first", "--only-players", "--player", first + "=1"), Copy("keys", "--only-players", "--player", "keyboard=1"),
           Copy("fourth", "--only-players", "--player", listed[2] + "=1")]
b, a, keys, fourth = copies
check(until(lambda: all("first picture" in c.text() for c in copies), 60), "all start")
opened([one, two, other], "each has its own", [1, 1, 1])
press(one, copies, "the first controller", ["first"])
press(two, copies, "the second controller", ["second"])
press(other, copies, "one of another model", ["fourth"])
for copy in copies: copy.do("keydown Space")
time.sleep(0.5)
heard(copies, "the keyboard", {"keys": A})
for copy in copies: copy.do("keyup Space")
time.sleep(0.5)

def menus(what, expected):
    def ask():
        nonlocal found
        found = [copy.ask()[1] for copy in (a, b, keys, fourth)]
        return found == expected
    found = []
    until(ask, 10)
    check(found == expected, f"{what}: {found}, not {expected}")

def lost(what, expected):
    """A copy whose controller is away for longer says so in its menu, and the others play on"""
    time.sleep(2.5)
    menus(what, expected)

def go_on(pad):
    copy = a if pad is one else b
    for _ in range(10):
        if copy.ask()[1] == "closed": return
        for down in 1, 0: pad.button(EAST, down); time.sleep(0.4)
for step, expected in ("opens", ["closed", "open", "closed", "closed"]), ("closes", ["closed"] * 4):
    if step == "opens": two.button(SELECT, 1); time.sleep(0.2)
    two.button(EAST, 1); time.sleep(0.2); two.button(EAST, 0); two.button(SELECT, 0); time.sleep(0.6)
    menus(f"the menu {step}", expected)

# the Xbox or PS button does so too while Steam doesn't run, or for one that is told that it doesn't matter
def heard_all(copies):
    """What was pressed has come to them, also where a picture takes long. (SDL lets no press of that button be shorter than a quarter second)"""
    for wait in 0.1, 0.4, 0:
        for copy in copies: copy.ask()
        time.sleep(wait)

def home(pad, copies, lasts=0.1, other=None):
    if other: pad.button(other, 1); time.sleep(0.1)
    pad.button(HOME, 1); time.sleep(lasts); pad.button(HOME, 0)
    heard_all(copies)
    if other: pad.button(other, 0); heard_all(copies)

class Steam:
    """A program of that name"""
    def __enter__(self):
        if not os.path.lexists(f"{work}/steam"): os.symlink(sys.executable, f"{work}/steam")
        self.process = subprocess.Popen([f"{work}/steam", "-I", "-c", "import time; print(flush=True); time.sleep(600)"], stdout=subprocess.PIPE)
        self.process.stdout.readline()
        with open(f"/proc/{self.process.pid}/comm") as file: check(file.read() == "steam\n", "a made-up Steam")
    def __exit__(self, *_):
        self.process.kill()
        self.process.wait()

none, firsts, seconds = ["closed"] * 4, ["open"] + ["closed"] * 3, ["closed", "open", "closed", "closed"]
home(one, [a]); menus("the Xbox button opens", firsts)
home(one, [a]); menus("the Xbox button closes", none)
home(one, [a], 1.2); menus("the Xbox button held for long", none)
home(one, [a], other=SOUTH); menus("the Xbox button with another", none)
home(one, [a]); menus("the Xbox button after those", firsts)
home(one, [a], 1.2); menus("the Xbox button held for long in the menu", firsts)
with Steam():
    home(one, [a]); menus("the Xbox button with Steam, in the menu", firsts)
    for down in 1, 0: one.button(EAST, down); time.sleep(0.4)
    heard_all([a])
    home(one, [a]); menus("the Xbox button with Steam", none)
    home(two, [b]); menus("the Xbox button where Steam doesn't matter", seconds)
    home(two, [b]); menus("the Xbox button where Steam doesn't matter, again", none)
home(one, [a]); menus("the Xbox button after Steam has ended", firsts)
home(one, [a]); menus("the Xbox button after Steam has ended, again", none)
# (a copy that hangs for a moment, as for a slow picture)
for lasts, expected in (0.1, firsts), (1.2, firsts), (0.1, none), (1.2, none):
    a.process.send_signal(signal.SIGSTOP)
    one.button(HOME, 1); time.sleep(lasts); one.button(HOME, 0)
    time.sleep(1)
    a.process.send_signal(signal.SIGCONT)
    heard_all([a])
    menus(f"the Xbox button for {lasts} s while the copy hangs", expected)
press(one, copies, "the first controller after the menu", ["first"])

shaken = one.shaken, two.shaken, other.shaken
a.do("shake 1")
until(lambda: one.shaken > shaken[0], 5)
check(one.shaken > shaken[0] and (two.shaken, other.shaken) == shaken[1:], "only its own controller shakes")

# not in front, and yet as fast as ever
for copy in copies: copy.do("report")
until(lambda: all("report:" in c.text() for c in copies))  # (a busy computer may read both at once)
time.sleep(3)
for copy in copies: copy.do("report")
until(lambda: all(c.text().count("report:") == 2 for c in copies))
speeds = [float(re.findall(r"([\d.]+) since the last", c.text())[-1]) for c in copies]
check(min(speeds) > max(speeds) / 4, f"the speed: {speeds}")

one.unplug()
opened([two], "one is unplugged", [1])
press(two, copies, "the second while the first is away", ["second"])
lost("the first's menu", ["open", "closed", "closed", "closed"])
one.plug(21, "1-1")
opened([one, two], "plugged in again", [1, 1])
go_on(one)
press(one, copies, "the first after it was plugged in again", ["first"])
press(two, copies, "the second after that", ["second"])
one.unplug(); two.unplug(); time.sleep(0.5)
two.plug(22, "1-2")
opened([two], "the second comes back first", [1])
go_on(two)
press(two, copies, "the second when it comes back first", ["second"])
one.plug(23, "1-7")
opened([one], "the first in another socket", [1])
go_on(one)
press(one, copies, "the first in another socket", ["first"])
one.unplug(); two.unplug(); time.sleep(0.5)
one.plug(24, "2-9"); time.sleep(1)
opened([one], "one of two, in another socket: nobody's yet", [0])
two.plug(25, "2-8")
opened([one, two], "both in other sockets", [1, 1])
go_on(one)
go_on(two)
press(one, copies, "one of two moved", ["first"])  # their sockets have the order they had before
press(two, copies, "the other", ["second"])
third = Pad(31, "1-1")
time.sleep(1)
opened([third, one, two], "a third of the model", [0, 1, 1])
for copy in copies: copy.do("quit")
for copy in copies: check(copy.process.wait(30) == 0, f"{copy.name} ends well")

X = ctypes.CDLL("libX11.so.6")
X.XOpenDisplay.restype = X.XDefaultRootWindow.restype = X.XCreateSimpleWindow.restype = X.XInternAtom.restype = ctypes.c_ulong
ULONG, INT = ctypes.c_ulong, ctypes.c_int
X.XDefaultRootWindow.argtypes = [ULONG]
X.XCreateSimpleWindow.argtypes = [ULONG, ULONG, INT, INT, INT, INT, INT, ULONG, ULONG]
X.XInternAtom.argtypes = [ULONG, ctypes.c_char_p, INT]
X.XMapRaised.argtypes = [ULONG, ULONG]
X.XSetInputFocus.argtypes = [ULONG, ULONG, INT, ULONG]
X.XSync.argtypes = [ULONG, INT]
X.XFree.argtypes = [ULONG]
X.XQueryTree.argtypes = [ULONG, ULONG] + [ctypes.POINTER(ULONG)] * 3 + [ctypes.POINTER(ctypes.c_uint)]
X.XGetWindowProperty.argtypes = [ULONG, ULONG, ULONG, ctypes.c_long, ctypes.c_long, INT, ULONG] + [ctypes.POINTER(ULONG), ctypes.POINTER(INT)] + [ctypes.POINTER(ULONG)] * 3
display = X.XOpenDisplay(None)
root = X.XDefaultRootWindow(display)


def pid_of(window):
    kind, count, left, data, form = ULONG(), ULONG(), ULONG(), ULONG(), INT()
    X.XGetWindowProperty(display, window, X.XInternAtom(display, b"_NET_WM_PID", 0), 0, 1, 0, 0, kind, form, count, left, data)
    if not data.value: return None
    pid = ctypes.cast(data.value, ctypes.POINTER(ULONG))[0] if count.value else None
    X.XFree(data)
    return pid


def front(copy):
    """This copy's window, or that of another program"""
    if copy:
        above, over, all, count = ULONG(), ULONG(), ULONG(), ctypes.c_uint()
        X.XQueryTree(display, root, above, over, all, count)
        window = next(w for w in ctypes.cast(all.value, ctypes.POINTER(ULONG))[:count.value] if pid_of(w) == copy.process.pid)
    else: window = other_window
    X.XMapRaised(display, window)
    X.XSync(display, 0)
    time.sleep(0.2)
    X.XSetInputFocus(display, window, 1, 0)
    X.XSync(display, 0)
    time.sleep(0.5)


other_window = X.XCreateSimpleWindow(display, root, 0, 0, 200, 200, 0, 0, 0)
# without the option every controller is player 1's, and heard by the copy that was used last
plain = [Copy("behind")]
check(until(lambda: "first picture" in plain[0].text(), 60), "one without the option starts")
plain.append(Copy("in-front", PADS_SEES_ALL=None))
check(until(lambda: "first picture" in plain[1].text(), 60), "another starts")
opened([one, two, other], "without the option", [2, 2, 2])
press(one, plain, "without the option", ["in-front"])
press(other, plain, "without the option, the other model", ["in-front"])
front(None)
press(one, plain, "another program's window in front", ["in-front"])
one.button(SOUTH, 1); time.sleep(0.3)
heard(plain, "held", {"in-front": A})
front(plain[0])
heard(plain, "held while another copy comes to the front", {})
one.button(SOUTH, 0); time.sleep(0.2)
press(one, plain, "the first, in front again", ["behind"])
front(None)
press(two, plain, "the first is the one used last", ["behind"])
# the button too is for the one used last, and does nothing in one that can't know whether Steam runs
def plain_menus(what, expected):
    found = [copy.ask()[1] for copy in plain]
    check(found == expected, f"{what}: {found}, not {expected}")
home(two, plain); plain_menus("the Xbox button, another program's window in front", ["open", "closed"])
home(two, plain); plain_menus("the Xbox button, again", ["closed", "closed"])
one.button(HOME, 1); time.sleep(0.2)
front(plain[1])
time.sleep(0.3); one.button(HOME, 0); heard_all(plain)
plain_menus("the Xbox button held while another copy comes to the front", ["closed", "closed"])
home(one, plain); plain_menus("the Xbox button in one that doesn't see all processes", ["closed", "closed"])
front(plain[0])
front(None)
shaken = one.shaken
plain[1].do("shake 1"); time.sleep(1)
check(one.shaken == shaken, "the one that isn't heard shakes nothing")
# a copy that is given one takes it from them, and only that
taker = Copy("taker", "--only-players", "--player", first + "=1")
check(until(lambda: "first picture" in taker.text(), 60), "one with the option starts beside them")
front(plain[1])
press(third, [*plain, taker], "given to one copy", ["taker"])  # (the first of its kind now)
press(one, [*plain, taker], "another of its kind", ["in-front"])
press(other, [*plain, taker], "not given to any", ["in-front"])
third.unplug(); time.sleep(0.5)
press(one, [*plain, taker], "while the given one is away", ["in-front"])
third.plug(26, "1-1"); time.sleep(1.5)
press(third, [*plain, taker], "given, and plugged in again", ["taker"])
taker.do("quit")
check(taker.process.wait(30) == 0, "the taker ends well")
time.sleep(0.5)  # (what is held while it changes hands isn't heard)
press(third, plain, "free again", ["in-front"])
for copy in plain: copy.do("quit")
for copy in plain: check(copy.process.wait(30) == 0, f"{copy.name} ends well")
print(passed, failed, flush=True)
os._exit(0)
