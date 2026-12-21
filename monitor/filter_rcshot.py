"""
PlatformIO serial monitor filter "rcshot": screen capture with the monitor
open (development build on the board; env:esp32-s3-dev uses this filter).

In the monitor type  shot  and Enter (the typing is not shown). The board
sends the screen as "@" lines at the monitor's 115200 baud (~9 s). This
filter hides those lines, shows the progress, saves
screenshots/rc_YYYYMMDD_HHMMSS.png and opens it. Other log lines keep
showing. Wire format: src/dev/screen_shot.h.

The faster capture (~2 s: sidebar Screen capture button, tools/screenshot.cmd)
needs the monitor closed, because only one program can open the port.
"""
import base64
import datetime
import importlib.util
import os
import time
import zlib

from platformio.public import DeviceMonitorFilterBase


class RcShot(DeviceMonitorFilterBase):
    NAME = "rcshot"

    def __init__(self, *args, **kwargs):
        super().__init__(*args, **kwargs)
        self._tail = ""     # text after the last newline
        self._head = None   # (w, h, size, crc, lines) while a capture comes in
        self._parts = {}
        self._shown = 0
        self._t0 = 0.0
        self._tool = None

    def rx(self, text):
        self._tail += text
        *lines, self._tail = self._tail.split("\n")
        out = []
        for line in lines:
            shown = self._line(line.rstrip("\r"))
            if shown is None:
                out.append(line + "\n")
            elif shown:
                out.append(shown + "\n")
        # Show a partial line at once, unless it may be a capture line.
        if self._tail and not self._tail.startswith("@"):
            out.append(self._tail)
            self._tail = ""
        return "".join(out)

    def _line(self, line):
        """None = show the line as it is, "" = hide it, other text = show that instead."""
        if line.startswith("@SHOT "):
            try:
                w, h, size, crc, count = line.split()[1:6]
                self._head = (int(w), int(h), int(size), int(crc, 16), int(count))
            except ValueError:
                return None
            self._parts, self._shown, self._t0 = {}, 0, time.time()
            return "[rcshot] receiving the screen (~%d s) ..." % (self._head[2] * 14 // 115200 + 1)
        if line.startswith("@SEND"):
            return self._finish() if self._head else ""
        if line.startswith("@BAUD "):
            return "[rcshot] 'shot N' changes the speed: in the monitor type just 'shot' (garbled for ~2 s)"
        if line.startswith("@S") and len(line) > 7 and line[6] == " ":
            try:
                seq = int(line[2:6], 16)
            except ValueError:
                return None
            if not self._head:
                return ""
            self._parts[seq] = line[7:]
            pct = len(self._parts) * 100 // self._head[4]
            if self._shown + 25 <= pct < 100:
                self._shown = pct - pct % 25
                return "[rcshot] %d%%" % self._shown
            return ""
        return None

    def _finish(self):
        w, h, size, crc, count = self._head
        self._head = None
        try:
            missing = sum(1 for i in range(count) if i not in self._parts)
            if missing:
                return "[rcshot] FAILED: %d of %d lines missing, type shot again" % (missing, count)
            data = b"".join(base64.b64decode(self._parts[i]) for i in range(count))
            if len(data) != size or zlib.crc32(data) != crc:
                return "[rcshot] FAILED: damaged data, type shot again"
            tool = self._load_tool()
            root = self.project_dir or os.getcwd()
            path = os.path.join(root, "screenshots",
                                datetime.datetime.now().strftime("rc_%Y%m%d_%H%M%S.png"))
            os.makedirs(os.path.dirname(path), exist_ok=True)
            tool.write_png(path, w, h, tool.unpack(data, w * h))
            if hasattr(os, "startfile"):
                os.startfile(path)
            return "[rcshot] saved %s (%.1f s)" % (path, time.time() - self._t0)
        except Exception as e:  # never break the monitor
            return "[rcshot] FAILED: %s" % e
        finally:
            self._parts = {}

    def _load_tool(self):
        """unpack() / write_png() from tools/screenshot.py (one copy of the format code)."""
        if self._tool is None:
            path = os.path.join(self.project_dir or os.getcwd(), "tools", "screenshot.py")
            spec = importlib.util.spec_from_file_location("rc_screenshot", path)
            self._tool = importlib.util.module_from_spec(spec)
            spec.loader.exec_module(self._tool)
        return self._tool
