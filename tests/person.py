"""Types and points on tests/hidden-desktop.sh x11 as a person does: the events come from the desktop (XTEST), not from the program."""
import ctypes, time

KEYS = {"esc": 1, "enter": 28, "shift": 42, "up": 103, "left": 105, "right": 106, "down": 108, "f11": 87}


class Hand:
    def __init__(self):
        self.x, self.test = ctypes.CDLL("libX11.so.6"), ctypes.CDLL("libXtst.so.6")
        self.x.XOpenDisplay.restype = ctypes.c_void_p
        self.display = ctypes.c_void_p(self.x.XOpenDisplay(None))
        assert self.display, "no X11 display"

    def _do(self, function, *values):
        function(self.display, *values, ctypes.c_ulong(0))
        self.x.XSync(self.display, 0)

    def move(self, x, y):
        self._do(self.test.XTestFakeMotionEvent, -1, int(x), int(y))

    def button(self, down):
        self._do(self.test.XTestFakeButtonEvent, 1, int(down))

    def key(self, name, down):
        self._do(self.test.XTestFakeKeyEvent, KEYS[name] + 8, int(down))

    def click(self):
        self.button(True)
        time.sleep(0.05)
        self.button(False)

    def tap(self, name):
        self.key(name, True)
        time.sleep(0.05)
        self.key(name, False)
