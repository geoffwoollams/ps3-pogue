"""The part of tests/window.sh that runs on the invisible desktop"""
import os, re, subprocess, sys, time

import person

kind, work = os.environ["SDL_VIDEO_DRIVER"], os.environ["work"]
hand = person.Hand()
passed = failed = 0
# the window opens at 960 x 572, the bar its top 32. Without a window manager SDL puts it in the middle
left, top = 160, 130


def check(what, good):
    global passed, failed
    passed, failed = passed + good, failed + (not good)
    print("ok" if good else "FAILED", kind, what, flush=True)


def log():
    try:
        with open(work + "/data/log.txt", errors="replace") as file:
            return re.findall(r"POGUE: (.*)", file.read())
    except FileNotFoundError:
        return []


def until(what, test, seconds=15):
    """Waits for lines in the log after the ones known"""
    end = time.time() + seconds
    while time.time() < end:
        if test(log()):
            check(what, True)
            return True
        time.sleep(0.1)
    check(what, False)
    return False


def last(lines, beginning):
    return next((x for x in reversed(lines) if x.startswith(beginning)), "")


def click(x, y):
    hand.move(x, y)
    time.sleep(0.2)
    hand.click()
    time.sleep(0.3)


def start():
    if os.path.exists(work + "/data/log.txt"):
        os.replace(work + "/data/log.txt", work + "/first.txt")
    game = subprocess.Popen([os.environ["program"], "launch", os.environ["game"], "--windowed", "--title", "A Game", "--set", "core.Audio/Renderer=Null"] + sys.argv[1:],
                            stdout=open(work + "/out", "a"), stderr=open(work + "/err", "a"))
    until("the game draws", lambda x: "The game draws" in x, 120)
    time.sleep(1)
    return game


def ended(what, game):
    until(what, lambda x: "The game has ended" in x, 8)
    # on a busy computer the system takes a while to have all the memory back
    try:
        check("with exit status 0", game.wait(90) == 0)
    except subprocess.TimeoutExpired:
        check(what, False)
        game.kill()


def picture(name):
    subprocess.run([os.environ["tests"] + "/screen.sh", f"{work}/{name}.png"])


game = start()
menus = lambda x: last(x, "The menu is")
click(left + 800, top + 16)
until("the bar's button opens the menu", lambda x: menus(x) == "The menu is open")
picture("menu")
hand.tap("esc")
until("Esc closes it", lambda x: menus(x) == "The menu is closed")
time.sleep(0.2) # let go and pressed again within 2 ms counts as a key held down
hand.key("shift", True)
hand.tap("esc")
hand.key("shift", False)
until("Shift and Esc open the menu", lambda x: menus(x) == "The menu is open")
time.sleep(0.5)
for _ in range(4):
    hand.tap("down")
    time.sleep(0.2)
hand.tap("enter")
time.sleep(0.5)
picture("quit")
check("Quit asks first", "Ending the game" not in log())
hand.tap("down")
time.sleep(0.2)
hand.tap("enter")
ended("Quit in the menu ends it", game)

game = start()
click(left + 938, top + 16)
ended("the bar's button closes it", game)
print(f"{kind}: {passed} passed, {failed} failed")
sys.exit(failed > 0)
