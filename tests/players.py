"""The part of tests/players.sh that runs on the invisible desktop: copies of the program side by side, each with a player of its own.
Every copy has the same made-up controllers (PS3_POGUE_SCRIPT's plug), found in another order, and hears of the same presses."""
import ctypes, os, re, subprocess, sys, time

import person

work, program, game = os.environ["work"], os.environ["program"], os.environ["game"]
CROSS, CIRCLE = 9, 11       # their places among the console's buttons
STILL = " 128 128 128 128"
hand = person.Hand()
passed = failed = 0


def check(what, good, about=""):
    global passed, failed
    passed, failed = passed + bool(good), failed + (not good)
    if not good:
        print("FAILED:", what, about, flush=True)


class Copy:
    def __init__(self, name, plugged, *options, parent=""):
        self.folder, self.name, self.known = f"{work}/{name}", name, 0
        self.orders = self.folder + "/orders"
        with open(self.folder + "/script", "w") as file:
            file.write("".join(f"0 plug {x}\n" for x in plugged) + f"1 follow {self.orders}\n")
        open(self.orders, "w").close()
        self.program = subprocess.Popen(
            [program, "launch", game, "--title", name, "--set", "core.Audio/Renderer=Null", *options],
            stdout=open(self.folder + "/out", "w"), stderr=open(self.folder + "/err", "w"),
            env=os.environ | {"HOME": self.folder, "PS3_POGUE_DATA": self.folder + "/data", "PS3_POGUE_SCRIPT": self.folder + "/script",
                              "POGUE_WINDOW_PARENT": parent})

    def log(self):
        try:
            with open(self.folder + "/data/log.txt", errors="replace") as file:
                return re.findall(r"POGUE: (.*)", file.read())
        except FileNotFoundError:
            return []

    def do(self, *lines):
        self.known = len(self.log())
        with open(self.orders, "a") as file:
            file.write("".join(f"+{x}\n" for x in lines))

    def wait(self, beginning, seconds=20):
        """The first new line that begins so"""
        end = time.time() + seconds
        while time.time() < end:
            for line in self.log()[self.known:]:
                if line.startswith(beginning):
                    return line
            time.sleep(0.05)
        return ""

    def input(self, *lines):
        """What its game gets after these"""
        self.do(*lines, "12 input")
        return self.wait("Input: ")[7:]


def result():
    print(passed, failed)


def focus(window):
    hand.x.XSetInputFocus(hand.display, ctypes.c_ulong(window), 0, ctypes.c_ulong(0))
    hand.x.XSync(hand.display, 0)
    time.sleep(0.5)


def window_of(title):
    """The window of that name"""
    found = subprocess.run(["xwininfo", "-name", title], capture_output=True, text=True).stdout
    return int(re.search(r"Window id: (0x\w+)", found)[1], 16)


def main():
    usual = Copy("usual", ["1 - socket-1", "2 - socket-2"], "--windowed", "--player", "nothing=2")
    MODEL = usual.wait("Controller ", 60).split(" ")[1] # the id that made-up controllers have
    one = Copy("one", ["1 - socket-1", "2 - socket-2"], "--windowed", "--only-players", "--player", MODEL + "=1")
    two = Copy("two", ["2 - socket-2", "1 - socket-1"], "--windowed", "--set", "only_players=on", "--player", MODEL + "#2=1", "--player", "keyboard=1")
    serials = Copy("serials", ["2 bb socket-2", "1 aa socket-1"], "--windowed", "--only-players", "--player", MODEL + "=1")
    every = [one, two, serials, usual]
    for each in every:
        check(each.name + " draws", each.wait("The game draws", 120))

    # nothing is in front: no copy's window has the keyboard
    focus(0)
    for each, expected in (one, f"player 1: {CROSS}{STILL}; open: 1"), (two, f"player 1: {CIRCLE}{STILL}; open: 2"), \
            (serials, f"player 1: {CROSS}{STILL}; open: 1"), (usual, f"player 1: {CROSS} {CIRCLE}{STILL}; open: 1 2"):
        got = each.input("0 hold 1:cross", "0 hold 2:circle")
        check(each.name + " hears its own controllers only", got == expected, got)
        each.do("0 release 1:cross", "0 release 2:circle", "0 shake", "0 report")
        check(each.name + " plays on", re.search(r"[1-9]\d*\.\d shown", each.wait("report: ")))
    for each, own in (one, "1"), (two, "2"), (serials, "1"):
        check(each.name + " shakes its own controller", each.wait(f"Test controller {own}: shakes 65535"))
        touched = {x.split()[2][0] for x in each.log() if re.match(r"Test controller \d: shakes [1-9]", x)}
        check(each.name + " shakes no other", touched == {own}, touched)

    # the menu
    for each, own, other in (one, 1, 2), (two, 2, 1):
        each.do(f"0 press {other}:guide", f"30 hold {other}:select", f"6 press {other}:circle", f"12 release {other}:select", "12 input")
        each.wait("Input: ")
        check(each.name + ": another's controller doesn't open the menu", not each.wait("The menu is", 0.1))
        each.do(f"0 hold {own}:select", f"6 press {own}:circle", f"12 release {own}:select")
        check(each.name + ": its own does", each.wait("The menu is open"))
        each.do(f"30 press {own}:circle")
        check(each.name + ": and closes it", each.wait("The menu is closed"))

    # the keyboard, in front
    for each, own in (one, False), (two, True):
        focus(window_of(each.name))
        each.known = len(each.log())
        hand.key("shift", True); hand.tap("esc"); hand.key("shift", False)
        opened = each.wait("The menu is open", 5 if own else 1)
        check(each.name + ("'s keyboard opens the menu" if own else " ignores the keyboard"), bool(opened) == own)
        if opened:
            time.sleep(0.5)
            each.known = len(each.log())
            hand.tap("esc")
            check(each.name + "'s keyboard closes it", each.wait("The menu is closed"))
    # a button that is held as the window stops being in front stays held, and a key doesn't
    two.input("0 hold 2:cross", "0 keydown Space", "0 keydown Up")
    focus(0)
    time.sleep(0.2)
    got = two.input()
    check("a held button outlasts the focus, a key doesn't", got == f"player 1: {CROSS}{STILL}; open: 2", got)
    two.do("0 release 2:cross")

    # unplugged, and plugged in again the other way round
    for each, own, mark in (one, 1, CROSS), (two, 2, CROSS):
        got = each.input("0 unplug 1", "0 unplug 2")
        check(each.name + ": both unplugged", got == f"player 1:{STILL}; open:", got)
        each.input("0 plug 2 - socket-2") # pressed at once, it would be before a busy program has opened it
        got = each.input("0 hold 2:circle")
        check(each.name + ": the second is back", got == (f"player 1:{STILL}; open:" if own == 1 else f"player 1: {CIRCLE}{STILL}; open: 2"), got)
        each.input("0 release 2:circle", "0 plug 1 - socket-1")
        got = each.input(f"0 hold {own}:cross")
        check(each.name + ": both are back", got == f"player 1: {CROSS}{STILL}; open: {own}", got)
    # another one in the first's socket is not the first, which is known in any socket
    serials.input("0 unplug 1", "6 plug 3 cc socket-1")
    got = serials.input("0 hold 3:cross")
    check("a stranger's controller takes nobody's place", got == f"player 1:{STILL}; open:", got)
    serials.input("0 plug 1 aa socket-9")
    got = serials.input("0 hold 1:circle")
    check("a controller with a number is known in any socket", got == f"player 1: {CIRCLE}{STILL}; open: 1", got)

    for each in every:
        each.do("0 quit")
    for each in every:
        try:
            check(each.name + " ends with 0", each.program.wait(90) == 0, each.program.returncode)
        except subprocess.TimeoutExpired:
            check(each.name + " ends", False)
            each.program.kill()
    result()


if __name__ == "__main__":
    main()
