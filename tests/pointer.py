"""The part of tests/pointer.sh that runs on the invisible desktop"""
import ctypes, os, re, subprocess, time

import person


class Image(ctypes.Structure):  # XFixesCursorImage
    _fields_ = [("x", ctypes.c_short), ("y", ctypes.c_short), ("width", ctypes.c_ushort), ("height", ctypes.c_ushort),
                ("xhot", ctypes.c_ushort), ("yhot", ctypes.c_ushort), ("serial", ctypes.c_ulong), ("pixels", ctypes.POINTER(ctypes.c_ulong))]


work = os.environ["work"]
hand = person.Hand()
x, fixes = hand.x, ctypes.CDLL("libXfixes.so.3")
fixes.XFixesGetCursorImage.restype = ctypes.POINTER(Image)
passed = failed = 0
# the window opens at 960 x 572, the bar its top 32. Without a window manager SDL puts it in the middle
left, top = 160, 130
picture, bar = (left + 480, top + 300), (left + 480, top + 16)


def check(what, good):
    global passed, failed
    passed, failed = passed + good, failed + (not good)
    if not good:
        print("FAILED pointer:", what, flush=True)


def seen():
    """Whether the desktop shows a pointer"""
    image = fixes.XFixesGetCursorImage(hand.display)
    one = image.contents
    any_of_it = any(one.pixels[i] >> 24 & 255 for i in range(one.width * one.height))
    x.XFree(image)
    return any_of_it


def log():
    try:
        with open(work + "/data/log.txt", errors="replace") as file:
            return re.findall(r"POGUE: (.*)", file.read())
    except FileNotFoundError:
        return []


def until(what, test, seconds=15):
    end = time.time() + seconds
    while time.time() < end:
        if test():
            check(what, True)
            return True
        time.sleep(0.05)
    check(what, False)
    return False


def move(to, by=0):
    hand.move(to[0] + by, to[1])


def stays(what, shown, seconds, meanwhile=lambda: None):
    end, good = time.time() + seconds, True
    while time.time() < end:
        meanwhile()
        good = good and seen() == shown
        time.sleep(0.05)
    check(what, good)


def goes(what, meanwhile=lambda: None):
    """After a movement just made: there for a while, then gone"""
    started = time.time()
    until(what + ": shown as it moves", seen, 1)
    stays(what + ": still there after a moment", True, 2, meanwhile)
    while seen() and time.time() - started < 8:
        meanwhile()
        time.sleep(0.2)
    check(what + ": gone after 3 seconds", not seen())


def menu_is(state):
    return lambda: next((i for i in reversed(log()) if i.startswith("The menu is")), "") == "The menu is " + state


def open_menu():
    hand.key("shift", True)
    hand.tap("esc")
    hand.key("shift", False)
    until("the menu opens", menu_is("open"))


def close_menu():
    time.sleep(0.3)  # let go and pressed again within 2 ms counts as a key held down
    hand.tap("esc")
    until("the menu closes", menu_is("closed"))


def pressing():
    with open(work + "/more", "a") as file:
        file.write("+0 press cross\n")


game = subprocess.Popen([os.environ["program"], "launch", os.environ["game"], "--windowed", "--title", "A Game", "--set", "core.Audio/Renderer=Null"],
                        stdout=open(work + "/out", "a"), stderr=open(work + "/err", "a"))
until("the game draws", lambda: "The game draws" in log(), 120)
move(picture)
until("it goes while nothing moves", lambda: not seen(), 6)
move(picture, 20)
goes("a movement")
check("the script's controller is there", any(i.startswith("Controller ") for i in log()))
stays("a controller's buttons don't bring it", False, 2, pressing)
move(picture)
goes("a movement while a controller is used", pressing)

open_menu()
until("it is there over the menu", seen, 2)
stays("and stays with it open", True, 5)
close_menu()
until("and goes as the menu closes", lambda: not seen(), 1)
stays("for good", False, 2)
open_menu()
move(picture, 40)
time.sleep(0.5)
close_menu()
until("it goes after a movement in the menu too", lambda: not seen(), 6)
stays("for good after that", False, 2)
move(picture)
open_menu()
stays("it stays over a menu opened with it shown", True, 5)
close_menu()
until("and goes when that closes", lambda: not seen(), 2)

move(bar)
time.sleep(1)
stays("it stays on the title bar", True, 5)
move(picture)
goes("off the title bar")
move(bar)
until("back on the title bar", seen, 1)
open_menu()
move(picture, 60)
close_menu()
until("from the bar by way of the menu", lambda: not seen(), 6)
stays("and it stays away", False, 2)

# another window has the keyboard, and gives it back
window, revert = ctypes.c_ulong(), ctypes.c_int()
x.XGetInputFocus(hand.display, ctypes.byref(window), ctypes.byref(revert))
x.XSetInputFocus(hand.display, ctypes.c_ulong(0), 0, ctypes.c_ulong(0))
x.XSync(hand.display, 0)
stays("losing the focus doesn't bring it", False, 2)
move(picture, 20)
goes("a movement without the focus")
x.XSetInputFocus(hand.display, window, revert, ctypes.c_ulong(0))
x.XSync(hand.display, 0)
stays("having the focus back doesn't bring it", False, 2)

x.XResizeWindow(hand.display, window, 900, 540)
x.XSync(hand.display, 0)
time.sleep(1)
until("it is gone after the window changes its size", lambda: not seen(), 5)

# full screen, as a window manager does it (Xvfb has none): the window's state says so, and it gets the screen's size
x.XInternAtom.restype = ctypes.c_ulong
state = x.XInternAtom(hand.display, b"_NET_WM_STATE", 0)
full = ctypes.c_ulong(x.XInternAtom(hand.display, b"_NET_WM_STATE_FULLSCREEN", 0))
x.XChangeProperty(hand.display, window, ctypes.c_ulong(state), ctypes.c_ulong(4), 32, 0, ctypes.byref(full), 1)  # 4: a list of atoms
x.XMoveResizeWindow(hand.display, window, 0, 0, 1280, 800)
x.XSync(hand.display, 0)
until("the window fills the screen", lambda: "The window is 1280 x 800" in log())
time.sleep(1)
until("it goes in full screen", lambda: not seen(), 5)
move((640, 400))
goes("a movement in full screen")
move((640, 5))
goes("at the top of the full screen, where the bar comes and goes")

with open(work + "/more", "a") as file:
    file.write("+0 quit\n")
try:
    check("the game ends", game.wait(90) == 0)
except subprocess.TimeoutExpired:
    check("the game ends", False)
    game.kill()
print(passed, failed)
