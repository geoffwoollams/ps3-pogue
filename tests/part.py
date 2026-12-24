"""Part of tests/players.sh, on the invisible desktop: the window as a part of another program's (POGUE_WINDOW_PARENT).
That program is this one: it has two windows in its own, gives what is put into them their size, and has the keyboard's focus."""
import ctypes, os, subprocess, sys, threading, time
from ctypes import byref, c_int, c_long, c_uint, c_ulong, c_void_p

from players import Copy, check, program, game, result, work

x = ctypes.CDLL("libX11.so.6")
x.XOpenDisplay.restype = c_void_p
for each in "XCreateSimpleWindow", "XDefaultRootWindow", "XInternAtom":
    getattr(x, each).restype = c_ulong
x.XInitThreads()
display = c_void_p(x.XOpenDisplay(None))
root = x.XDefaultRootWindow(display)


def window(parent, left, top, width, height):
    made = x.XCreateSimpleWindow(display, c_ulong(parent), left, top, width, height, 0, c_ulong(0), c_ulong(0x204060))
    x.XMapWindow(display, c_ulong(made))
    return made


# a desktop with a window manager, as far as programs look: without one SDL takes the focus by itself
whole = window(root, 0, 0, 1280, 800)
sign = c_ulong(whole)
for each in root, whole:
    x.XChangeProperty(display, c_ulong(each), c_ulong(x.XInternAtom(display, b"_NET_SUPPORTING_WM_CHECK", 0)), c_ulong(33), 32, 0, byref(sign), 1)
left, right = window(whole, 0, 0, 640, 800), window(whole, 640, 0, 640, 800)
size, inside = {left: (640, 800), right: (640, 800)}, {}
for each in left, right:
    x.XSelectInput(display, c_ulong(each), c_long(1 << 20)) # SubstructureRedirectMask: nothing in it shows, moves or grows by itself
x.XSync(display, 0)
x.XSetInputFocus(display, c_ulong(whole), 0, c_ulong(0))
x.XSync(display, 0)
lock = threading.Lock()


def serve():
    event = (c_ulong * 24)()
    while True:
        with lock:
            while x.XPending(display):
                x.XNextEvent(display, byref(event))
                if event[0] & 0xffffffff == 20: # MapRequest: serial, sent, display, parent, window
                    inside[event[4]] = event[5]
                    x.XMoveResizeWindow(display, c_ulong(event[5]), 0, 0, *size[event[4]])
                    x.XMapWindow(display, c_ulong(event[5]))
                    x.XFlush(display)
        time.sleep(0.01)


threading.Thread(target=serve, daemon=True).start()


def resize(slot, width, height, at=(0, 0)):
    size[slot] = width, height
    with lock:
        x.XMoveResizeWindow(display, c_ulong(slot), *at, width, height)
        x.XRaiseWindow(display, c_ulong(slot))
        x.XMoveResizeWindow(display, c_ulong(inside[slot]), 0, 0, width, height)
        x.XSync(display, 0)


def focus():
    found, how = c_ulong(), c_int()
    with lock:
        x.XGetInputFocus(display, byref(found), byref(how))
    return found.value


def place(which):
    """Its parent, and its place and size in it"""
    top, parent, count, children = c_ulong(), c_ulong(), c_uint(), c_void_p()
    numbers = [c_int(), c_int(), c_uint(), c_uint(), c_uint(), c_uint()]
    with lock:
        x.XQueryTree(display, c_ulong(which), byref(top), byref(parent), byref(children), byref(count))
        x.XGetGeometry(display, c_ulong(which), byref(top), *map(byref, numbers))
    return parent.value, *(n.value for n in numbers[:4])


def picture(slot, name):
    """What is seen of it: the pixels, three bytes each"""
    width, height = size[slot]
    subprocess.run(["import", "-window", hex(slot), "-depth", "8", f"{work}/{name}.png"], check=True, timeout=30)
    data = subprocess.run(["convert", f"{work}/{name}.png", "-depth", "8", "rgb:-"], check=True, capture_output=True).stdout
    return lambda across, down: data[3 * (int(down * (height - 1)) * width + int(across * (width - 1))):][:3]


def seen(slot, name):
    """The picture in its shape, in the middle, with black beside it"""
    time.sleep(1)
    width, height = size[slot]
    at = picture(slot, name)
    high = min(1, width * 9 / 16 / height)
    wide = min(1, height * 16 / 9 / width)
    points = [i / 20 for i in range(21)]
    drawn = {at(0.5 + (a - 0.5) * wide * 0.96, 0.5 + (b - 0.5) * high * 0.96) for a in points for b in points}
    check(name + ": the game is drawn", len(drawn) > 20 and b"\0\0\0" not in {at(0.5 - wide * 0.48, 0.5 - high * 0.48)}, len(drawn))
    if high < 0.95:
        check(name + ": black above and below", {at(a, b) for a in points for b in (0, (1 - high) / 2 - 0.02, (1 + high) / 2 + 0.02, 1)} == {b"\0\0\0"})
    if wide < 0.95:
        check(name + ": black beside it", {at(a, b) for b in points for a in (0, (1 - wide) / 2 - 0.02, (1 + wide) / 2 + 0.02, 1)} == {b"\0\0\0"})


copies = {}
for slot, name, options in (left, "one", []), (right, "two", ["--windowed", "--set", "renderer=opengl"]):
    copies[slot] = Copy(name, ["1 - socket-1"], *options, parent=str(slot))
for slot, copy in copies.items():
    check(copy.name + " draws", copy.wait("The game draws", 120))
    check(copy.name + " is in its part and fills it", place(inside[slot]) == (slot, 0, 0, 640, 800), place(inside[slot]))
    check(copy.name + " chose its resolution by its part", "Resolution Scale: 100" in open(copy.folder + "/data/settings.yml").read())
check("nobody took the focus", focus() == whole)
for slot, copy in copies.items():
    seen(slot, copy.name + "-half")
    # the controller is heard without the focus, and nothing makes the window anything else
    got = copy.input("0 hold 1:cross", "0 key F11", "0 keydown Left_Alt", "0 key Return", "12 keyup Left_Alt")
    check(copy.name + " hears its controller", got.startswith("player 1: 9 "), got)
    check(copy.name + " stays as it is after F11", place(inside[slot]) == (slot, 0, 0, 640, 800))
    for new in (480, 270), (960, 540):
        copy.known = len(copy.log())
        resize(slot, *new)
        check(copy.name + f" follows to {new}", copy.wait("The window is %d x %d" % new))
        seen(slot, f"{copy.name}-{new[0]}")
        copy.do("0 menu")
        check(copy.name + " opens the menu", copy.wait("The menu is open"))
        time.sleep(1)
        picture(slot, f"{copy.name}-{new[0]}-menu")
        copy.do("0 press 1:circle")
        check(copy.name + " closes the menu", copy.wait("The menu is closed"))
    resize(slot, 640, 800, (640 if slot == right else 0, 0)) # beside the other again, not over it
check("still nobody took the focus", focus() == whole)

# one ends and the other gets the whole screen
start = time.time()
copies[left].program.terminate()
check("SIGTERM ends it with 0", copies[left].program.wait(60) == 0, copies[left].program.returncode)
print("it took %.1f s" % (time.time() - start), file=sys.stderr)
copies[right].known = len(copies[right].log())
resize(right, 1280, 800)
check("the other gets the screen", copies[right].wait("The window is 1280 x 800"))
seen(right, "whole")
# X11 has nothing to say about a window or a screen that has just gone. That doesn't end the game
copies[right].known = len(copies[right].log())
copies[right].do(*["0 xerror"] * 8, "+60 menu")
check("the game goes on after an error of X11's", copies[right].wait("The menu is open"))
told = [line for line in copies[right].log() if "X11 error 3" in line]
check("the first of X11's errors are in the log", len(told) == 5, told)
copies[right].program.terminate()
check("SIGTERM ends the other with 0", copies[right].program.wait(60) == 0, copies[right].program.returncode)

def state(pid):
    try:
        with open(f"/proc/{pid}/stat") as file:
            return file.read().rsplit(")", 1)[1].split()[0]
    except (FileNotFoundError, ProcessLookupError):
        return "Z"


# the window they are a part of goes away, while the game runs and while it is paused
for name, options, paused in ("one", [], False), ("two", ["--set", "renderer=opengl"], False), ("serials", [], True):
    slot = window(whole, 0, 0, 640, 360)
    size[slot] = 640, 360
    x.XSelectInput(display, c_ulong(slot), c_long(1 << 20))
    x.XSync(display, 0)
    os.remove(f"{work}/{name}/data/log.txt") if os.path.exists(f"{work}/{name}/data/log.txt") else None
    copy = Copy(name, ["1 - socket-1"], *options, parent=str(slot))
    check(name + " draws in a part of its own", copy.wait("The game draws", 120))
    if paused:
        copy.do("0 menu")
        check(name + " is paused", copy.wait("The menu is open"))
        time.sleep(1)
    start = time.time()
    with lock:
        x.XDestroyWindow(display, c_ulong(slot))
        x.XSync(display, 0)
    # The program itself has 30 s. On a busy computer the graphics driver can keep a thread longer than that, after the program's end
    while copy.program.poll() is None and state(copy.program.pid) != "Z" and time.time() - start < 30:
        time.sleep(0.05)
    try:
        ended = copy.program.wait(150 if state(copy.program.pid) == "Z" else 0.1)
    except subprocess.TimeoutExpired:
        ended = "nothing"
    check(name + " ends with 0 when its part is gone", ended == 0, ended)
    check(name + " ends the game first", any("The game has ended" in line for line in copy.log()), copy.log()[-1:])
    print("%s took %.1f s" % (name, time.time() - start), file=sys.stderr)
for wrong in "nonsense", "0", "4294967000":
    ended = subprocess.run([program, "launch", game], capture_output=True, text=True, timeout=60, env=os.environ | {
        "HOME": copies[left].folder, "PS3_POGUE_DATA": copies[left].folder + "/data", "POGUE_WINDOW_PARENT": wrong})
    check("no such window: " + wrong, ended.returncode == 1 and '"no-window"' in ended.stdout, ended.stdout)
result()
