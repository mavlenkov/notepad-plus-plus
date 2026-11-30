"""Resolve keysyms to physical X11 keycodes for tests that drive xdotool."""
import ctypes


def native_keycode(display, keysym):
    x11 = ctypes.CDLL("libX11.so.6")
    x11.XOpenDisplay.argtypes = [ctypes.c_char_p]
    x11.XOpenDisplay.restype = ctypes.c_void_p
    x11.XKeysymToKeycode.argtypes = [ctypes.c_void_p, ctypes.c_ulong]
    x11.XKeysymToKeycode.restype = ctypes.c_ubyte
    x11.XCloseDisplay.argtypes = [ctypes.c_void_p]
    connection = x11.XOpenDisplay(display.encode())
    if not connection:
        raise RuntimeError(f"Could not open X11 display {display}")
    try:
        code = x11.XKeysymToKeycode(connection, keysym)
        if not code:
            raise ValueError(f"Keysym {keysym:#x} is unassigned on {display}")
        return code
    finally:
        x11.XCloseDisplay(connection)
