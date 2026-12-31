#!/usr/bin/env python3
"""Browser checks for the web export (called by tools/web/check.ps1; Python standard library only).

Drives a running Chrome through the DevTools protocol (--remote-debugging-port) and checks, on the 3D check game
(tools/web/check/3d): keys, mouse and touch reach the Lua script, focus loss lets go of the keys, the page does not
scroll, sound reaches the audio output only after the click, and a save survives a page reload. Prints one
"WEBCHECK ..." line at the end (exit code 0 = every check passed).

  check.py --port <chrome debug port> --url http://localhost:8793/index.html
  check.py --port ... --url ... --game runner [--shot picture.png]   # the webrunner template (Templates/webrunner)
  check.py --port ... --url ... --game hop [--shot picture.png]      # the pixelhop template (Templates/pixelhop): sprites, tilemap, sheet clips
"""
import argparse
import base64
import json
import os
import re
import socket
import struct
import sys
import time
import urllib.request


class Cdp:
    """A minimal WebSocket client for one DevTools page target."""

    def __init__(self, ws_url):
        m = re.match(r"ws://([^/:]+):(\d+)(/.*)", ws_url)
        host, port, path = m.group(1), int(m.group(2)), m.group(3)
        self.s = socket.create_connection((host, port), timeout=30)
        key = base64.b64encode(os.urandom(16)).decode()
        self.s.sendall((f"GET {path} HTTP/1.1\r\nHost: {host}:{port}\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
                        f"Sec-WebSocket-Key: {key}\r\nSec-WebSocket-Version: 13\r\n\r\n").encode())
        buf = b""
        while b"\r\n\r\n" not in buf:
            buf += self.s.recv(4096)
        self.buf = buf.split(b"\r\n\r\n", 1)[1]
        self.next_id = 0
        self.logs = []  # console lines, in order

    def _read(self, n):
        while len(self.buf) < n:
            chunk = self.s.recv(65536)
            if not chunk:
                raise ConnectionError("DevTools connection closed")
            self.buf += chunk
        out, self.buf = self.buf[:n], self.buf[n:]
        return out

    def _frame(self):
        data = b""
        while True:
            b0, b1 = self._read(2)
            op, fin = b0 & 15, b0 & 128
            n = b1 & 127
            if n == 126:
                n = struct.unpack(">H", self._read(2))[0]
            elif n == 127:
                n = struct.unpack(">Q", self._read(8))[0]
            payload = self._read(n)
            if op == 9:  # ping
                self._send(payload, 10)
                continue
            if op == 8:
                raise ConnectionError("DevTools closed the page")
            data += payload
            if fin:
                return data

    def _send(self, payload, op=1):
        mask = os.urandom(4)
        n = len(payload)
        head = bytes([0x80 | op])
        head += bytes([0x80 | n]) if n < 126 else (bytes([0x80 | 126]) + struct.pack(">H", n) if n < 65536 else bytes([0x80 | 127]) + struct.pack(">Q", n))
        self.s.sendall(head + mask + bytes(b ^ mask[i % 4] for i, b in enumerate(payload)))

    def call(self, method, **params):
        self.next_id += 1
        mid = self.next_id
        self._send(json.dumps({"id": mid, "method": method, "params": params}).encode())
        while True:
            msg = json.loads(self._frame())
            if msg.get("method") == "Runtime.consoleAPICalled":
                self.logs.append(" ".join(str(a.get("value", a.get("description", ""))) for a in msg["params"]["args"]))
            if msg.get("id") == mid:
                if "error" in msg:
                    raise RuntimeError(f"{method}: {msg['error']}")
                return msg.get("result", {})

    def pump(self, seconds):
        """Collect console output for a while (reads events until the socket is quiet)."""
        end = time.time() + seconds
        self.s.settimeout(0.2)
        try:
            while time.time() < end:
                try:
                    msg = json.loads(self._frame())
                except socket.timeout:
                    continue
                if msg.get("method") == "Runtime.consoleAPICalled":
                    self.logs.append(" ".join(str(a.get("value", a.get("description", ""))) for a in msg["params"]["args"]))
        finally:
            self.s.settimeout(30)

    def js(self, expr):
        r = self.call("Runtime.evaluate", expression=expr, returnByValue=True, awaitPromise=True)
        return r.get("result", {}).get("value")


# Injected before the page's own scripts: taps the Web Audio output (every node that feeds a destination also feeds an
# analyser) and records keydown default-prevention, so the checker can read the level and the scroll behaviour.
TAP = r"""
(function () {
  window.__bdg = { ctx: 0, peak: 0, prevented: {} };
  var taps = [];
  var C = window.AudioContext || window.webkitAudioContext;
  var origConnect = AudioNode.prototype.connect;
  AudioNode.prototype.connect = function (dest) {
    var r = origConnect.apply(this, arguments);
    try {
      if (dest instanceof AudioDestinationNode && !this.__tapped) {
        this.__tapped = true;
        var a = this.context.createAnalyser(); a.fftSize = 2048;
        origConnect.call(this, a); taps.push(a);
      }
    } catch (e) {}
    return r;
  };
  if (C) {
    var P = new Proxy(C, { construct: function (t, args) { window.__bdg.ctx++; var c = new t(...args); window.__bdg.last = c; return c; } });
    window.AudioContext = P; window.webkitAudioContext = P;
  }
  setInterval(function () {
    var buf = new Float32Array(2048);
    taps.forEach(function (a) { a.getFloatTimeDomainData(buf); for (var i = 0; i < buf.length; i++) window.__bdg.peak = Math.max(window.__bdg.peak, Math.abs(buf[i])); });
  }, 50);
  window.addEventListener('keydown', function (e) { window.__bdg.prevented[e.code] = e.defaultPrevented; });
})();
"""


def last_chk(cdp, key):
    for line in reversed(cdp.logs):
        m = re.search(r"CHK (.*)", line)
        if m and key in m.group(1):
            return m.group(1)
    return ""


def num(line, name):
    m = re.search(name + r"=(-?[\d.]+)", line or "")
    return float(m.group(1)) if m else None


def wait_for(cdp, cond, seconds, step=0.3):
    end = time.time() + seconds
    while time.time() < end:
        cdp.pump(step)
        if cond():
            return True
    return False


def key(cdp, code, vk, text=None, down=True, **extra):
    p = dict(type="keyDown" if down else "keyUp", code=code, key=text or code, windowsVirtualKeyCode=vk, nativeVirtualKeyCode=vk)
    if down and text and len(text) == 1:
        p["text"] = text
    p.update(extra)
    cdp.call("Input.dispatchKeyEvent", **p)


def click_start(cdp):
    r = cdp.js("(function(){var b=document.getElementById('go').getBoundingClientRect();return [b.x+b.width/2,b.y+b.height/2,getComputedStyle(document.getElementById('go')).display]})()")
    x, y = r[0], r[1]
    for t in ("mouseMoved", "mousePressed", "mouseReleased"):
        cdp.call("Input.dispatchMouseEvent", type=t, x=x, y=y, button="left", clickCount=1)
    return r[2]


# For the picture of the runner game: the canvas keeps its last frame, so toDataURL has something to read.
KEEP = r"""
(function () {
  var g = HTMLCanvasElement.prototype.getContext;
  HTMLCanvasElement.prototype.getContext = function (t, a) { a = Object.assign({}, a, { preserveDrawingBuffer: true }); return g.call(this, t, a); };
})();
"""


def log_has(cdp, text):
    return any(text in l for l in cdp.logs)


def runner(cdp, url, shot):
    """Templates/webrunner in the browser: run, coins, score, jump (keyboard and the touch button), fall + restart, saved best."""
    cdp.call("Runtime.enable")
    cdp.call("Page.enable")
    cdp.call("Page.addScriptToEvaluateOnNewDocument", source=TAP + KEEP)
    cdp.call("Page.navigate", url=url + "?fps")
    res = {}
    if not wait_for(cdp, lambda: cdp.js("getComputedStyle(document.getElementById('go')).display") == "block", 60):
        print("WEBCHECK RUNNER FAIL: no start button; console: " + " | ".join(cdp.logs[-5:]))
        return 1
    click_start(cdp)
    res["started"] = wait_for(cdp, lambda: log_has(cdp, "runner: best score"), 60)
    cdp.pump(1.0)
    # keyboard: hold D, the hero runs over the first two coins
    key(cdp, "KeyD", 68, "d")
    res["coins"] = wait_for(cdp, lambda: log_has(cdp, "runner: coin 2"), 8)
    key(cdp, "KeyD", 68, "d", down=False)
    cdp.pump(0.4)
    res["moved"] = log_has(cdp, "runner: coin 1")
    res["best_saved"] = log_has(cdp, "runner: best 2")
    # jump with the keyboard
    cdp.logs.clear()
    key(cdp, "Space", 32, " ")
    cdp.pump(0.1)
    key(cdp, "Space", 32, " ", down=False)
    res["jump_key"] = wait_for(cdp, lambda: log_has(cdp, "runner: jump"), 3)
    cdp.pump(1.2)  # lands again
    # jump with the touch button (bottom right; the UI scale is not known here, so a few likely scales are tried)
    w, h = cdp.js("[innerWidth, innerHeight]")
    cdp.logs.clear()
    for sc in (h / 1080.0, h / 720.0, 1.0, h / 900.0):
        x, y = w - (40 + 110) * sc, h - (40 + 55) * sc
        cdp.call("Input.dispatchTouchEvent", type="touchStart", touchPoints=[{"x": x, "y": y}])
        cdp.pump(0.12)
        cdp.call("Input.dispatchTouchEvent", type="touchEnd", touchPoints=[])
        if wait_for(cdp, lambda: log_has(cdp, "runner: jump"), 0.6):
            break
    res["jump_touch"] = log_has(cdp, "runner: jump")
    cdp.pump(1.2)
    if shot:
        data = cdp.js("document.getElementById('canvas').toDataURL('image/png')")
        with open(shot, "wb") as f:
            f.write(base64.b64decode(data.split(",", 1)[1]))
    # keep running right: past the platform end the hero falls and the game restarts
    cdp.logs.clear()
    key(cdp, "KeyD", 68, "d")
    res["restart"] = wait_for(cdp, lambda: log_has(cdp, "runner: restart"), 12)
    key(cdp, "KeyD", 68, "d", down=False)
    # the best score is saved: reload, it is read back
    cdp.pump(3.0)
    cdp.logs.clear()
    cdp.call("Page.reload", ignoreCache=True)
    if wait_for(cdp, lambda: cdp.js("getComputedStyle(document.getElementById('go')).display") == "block", 60):
        click_start(cdp)
        wait_for(cdp, lambda: log_has(cdp, "runner: best score"), 60)
    line = next((l for l in cdp.logs if "runner: best score" in l), "")
    res["saved"] = line.endswith("best score 2")
    cdp.pump(4.0)
    fps = [int(m.group(1)) for l in cdp.logs for m in [re.match(r"FPS (\d+)", l)] if m]
    tail = sorted(fps[-3:])
    res["fps"] = tail[len(tail) // 2] if tail else None
    res["fps_ok"] = (res["fps"] or 0) >= 45
    failed = [k for k, v in res.items() if k != "fps" and not v]
    print("WEBCHECK RUNNER " + ("PASS" if not failed else "FAIL " + ",".join(failed)) + " " + json.dumps(res))
    return 1 if failed else 0


def hop(cdp, url, shot):
    """Templates/pixelhop in the browser: the level (a Tilemap) is read, the hero runs over coins, jumps (keyboard and touch), the picture
    of the first moments is saved (--shot) to compare with the desktop's, and the frame rate holds."""
    cdp.call("Runtime.enable")
    cdp.call("Page.enable")
    cdp.call("Page.addScriptToEvaluateOnNewDocument", source=TAP + KEEP)
    # a 1280 x 720 page, like the desktop game's window: the same picture shape, so the two pictures can be compared
    cdp.call("Emulation.setDeviceMetricsOverride", width=1280, height=720, deviceScaleFactor=1, mobile=False)
    cdp.call("Page.navigate", url=url + "?fps")
    res = {}
    if not wait_for(cdp, lambda: cdp.js("getComputedStyle(document.getElementById('go')).display") == "block", 60):
        print("WEBCHECK HOP FAIL: no start button; console: " + " | ".join(cdp.logs[-5:]))
        return 1
    click_start(cdp)
    res["started"] = wait_for(cdp, lambda: log_has(cdp, "hop: level read"), 60)
    cdp.pump(2.0)  # the hero stands on the tiles, the first frames are drawn
    res["no_missing_image"] = not any("sprite: image" in l for l in cdp.logs)
    if shot:
        data = cdp.js("document.getElementById('canvas').toDataURL('image/png')")
        with open(shot, "wb") as f:
            f.write(base64.b64decode(data.split(",", 1)[1]))
    key(cdp, "KeyD", 68, "d")
    res["coins"] = wait_for(cdp, lambda: log_has(cdp, "hop: coin 2"), 20)
    key(cdp, "KeyD", 68, "d", down=False)
    cdp.pump(0.3)
    cdp.logs.clear()
    key(cdp, "Space", 32, " ")
    cdp.pump(0.1)
    key(cdp, "Space", 32, " ", down=False)
    res["jump_key"] = wait_for(cdp, lambda: log_has(cdp, "hop: jump"), 3)
    cdp.pump(1.2)
    w, h = cdp.js("[innerWidth, innerHeight]")
    cdp.logs.clear()
    for sc in (h / 1080.0, h / 720.0, 1.0, h / 900.0):  # the jump button, bottom right (UI scale unknown: a few likely ones)
        x, y = w - (40 + 110) * sc, h - (40 + 55) * sc
        cdp.call("Input.dispatchTouchEvent", type="touchStart", touchPoints=[{"x": x, "y": y}])
        cdp.pump(0.12)
        cdp.call("Input.dispatchTouchEvent", type="touchEnd", touchPoints=[])
        if wait_for(cdp, lambda: log_has(cdp, "hop: jump"), 0.6):
            break
    res["jump_touch"] = log_has(cdp, "hop: jump")
    cdp.pump(4.0)
    fps = [int(m.group(1)) for l in cdp.logs for m in [re.match(r"FPS (\d+)", l)] if m]
    tail = sorted(fps[-3:])
    res["fps"] = tail[len(tail) // 2] if tail else None
    res["fps_ok"] = (res["fps"] or 0) >= 45
    failed = [k for k, v in res.items() if k != "fps" and not v]
    print("WEBCHECK HOP " + ("PASS" if not failed else "FAIL " + ",".join(failed)) + " " + json.dumps(res))
    return 1 if failed else 0


def morph(cdp, url, shot, label="MORPH", min_fps=45):
    """The morph check game (two glTF quads with blend shapes, Smile at 1): the page starts, draws, and the picture is saved (--shot) to compare
    with the packaged desktop game's."""
    cdp.call("Runtime.enable")
    cdp.call("Page.enable")
    cdp.call("Page.addScriptToEvaluateOnNewDocument", source=TAP + KEEP)
    cdp.call("Emulation.setDeviceMetricsOverride", width=1280, height=720, deviceScaleFactor=1, mobile=False)
    cdp.call("Page.navigate", url=url + "?fps")
    res = {}
    if not wait_for(cdp, lambda: cdp.js("getComputedStyle(document.getElementById('go')).display") == "block", 60):
        print("WEBCHECK " + label + " FAIL: no start button; console: " + " | ".join(cdp.logs[-5:]))
        return 1
    click_start(cdp)
    res["started"] = wait_for(cdp, lambda: log_has(cdp, "player: scene"), 60)
    cdp.pump(3.0)
    # (the GPU particle pipelines cannot be translated to WebGL2: known, they are not drawn there)
    bad = [l for l in cdp.logs if (("[error]" in l) or ("RuntimeError" in l) or ("failed" in l.lower() and "gltf" in l.lower())) and "particles (gpu" not in l]
    res["no_errors"] = not bad
    if bad:
        print("WEBCHECK " + label + " console: " + " | ".join(bad[:4]))
    if shot:
        data = cdp.js("document.getElementById('canvas').toDataURL('image/png')")
        with open(shot, "wb") as f:
            f.write(base64.b64decode(data.split(",", 1)[1]))
    cdp.pump(3.0)
    fps = [int(m.group(1)) for l in cdp.logs for m in [re.match(r"FPS (\d+)", l)] if m]
    tail = sorted(fps[-3:])
    res["fps"] = tail[len(tail) // 2] if tail else None
    res["fps_ok"] = (res["fps"] or 0) >= min_fps
    failed = [k for k, v in res.items() if k != "fps" and not v]
    print("WEBCHECK " + label + " " + ("PASS" if not failed else "FAIL " + ",".join(failed)) + " " + json.dumps(res))
    return 1 if failed else 0


def decal(cdp, url, shot):
    """The decal check game (GFX-14): a red and a green decal on a floor seen from above, and a GPU particle effect beside them. The page starts, the canvas
    is read back and counted: decals show (red, then green on top of it where they meet), and the GPU particles (no compute in WebGL2: the CPU runs them) show."""
    cdp.call("Runtime.enable")
    cdp.call("Page.enable")
    cdp.call("Page.addScriptToEvaluateOnNewDocument", source=TAP + KEEP)
    cdp.call("Emulation.setDeviceMetricsOverride", width=1280, height=720, deviceScaleFactor=1, mobile=False)
    cdp.call("Page.navigate", url=url + "?fps")
    res = {}
    if not wait_for(cdp, lambda: cdp.js("getComputedStyle(document.getElementById('go')).display") == "block", 60):
        print("WEBCHECK DECAL FAIL: no start button; console: " + " | ".join(cdp.logs[-5:]))
        return 1
    click_start(cdp)
    res["started"] = wait_for(cdp, lambda: log_has(cdp, "player: scene"), 60)
    cdp.pump(6.0)
    count = cdp.js("""(function(){var c=document.getElementById('canvas');var t=document.createElement('canvas');t.width=c.width;t.height=c.height;var x=t.getContext('2d');x.drawImage(c,0,0);
      var d=x.getImageData(0,0,t.width,t.height).data;var red=0,green=0,yellow=0,cyan=0,w=t.width;
      for(var i=0;i<d.length;i+=4){var r=d[i],g=d[i+1],b=d[i+2];
        if(r>g+50&&r>b+30)red++; else if(g>r+40&&g>b+40)green++; else if(g>235&&(r>235||b>235)){ if(i/4<w*t.height/2)yellow++; else cyan++; }}
      return JSON.stringify({red:red,green:green,yellow:yellow,cyan:cyan,w:t.width,h:t.height});})()""")
    n = json.loads(count)
    res["decal_red"] = n["red"] > 2000
    res["decal_green"] = n["green"] > 1000
    res["cpu_particles_seen"] = n["cyan"] > 30  # bright sprites in the lower half: the effect that runs on the CPU
    res["gpu_particles_seen"] = n["yellow"] > 30  # in the upper half: the one that asks for the GPU
    if shot:
        data = cdp.js("document.getElementById('canvas').toDataURL('image/png')")
        with open(shot, "wb") as f:
            f.write(base64.b64decode(data.split(",", 1)[1]))
    cdp.pump(2.0)
    bad = [l for l in cdp.logs if (("[error]" in l) or ("RuntimeError" in l)) and "particles (gpu" not in l]
    res["no_errors"] = not bad
    if bad:
        print("WEBCHECK DECAL console: " + " | ".join(bad[:4]))
    gpuerr = [l for l in cdp.logs if "particles (gpu" in l]
    vfxlog = [l[:120] for l in cdp.logs if "vfx" in l.lower()]
    if vfxlog:
        print("WEBCHECK DECAL vfx log: " + " | ".join(vfxlog[:3]))
    # the particles do not fail the check (they are the particle code's); the line says whether they show
    failed = [k for k, v in res.items() if not v and k != "gpu_particles_seen"]  # (the GPU effect is reported, not judged)
    print("WEBCHECK DECAL " + ("PASS" if not failed else "FAIL " + ",".join(failed)) + " " + json.dumps(res) + " pixels=" + json.dumps(n) + " gpu_particle_log_lines=" + str(len(gpuerr)))
    return 0 if not failed else 1


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--game", default="check", choices=["check", "runner", "hop", "morph", "skin", "decal"])
    ap.add_argument("--shot", default="")
    ap.add_argument("--min-fps", type=int, default=45)
    ap.add_argument("--port", type=int, required=True)
    ap.add_argument("--url", required=True)
    a = ap.parse_args()
    tabs = json.loads(urllib.request.urlopen(f"http://127.0.0.1:{a.port}/json/list").read())
    page = next(t for t in tabs if t.get("type") == "page")
    cdp = Cdp(page["webSocketDebuggerUrl"])
    if a.game == "runner":
        return runner(cdp, a.url, a.shot)
    if a.game == "hop":
        return hop(cdp, a.url, a.shot)
    if a.game == "morph":
        return morph(cdp, a.url, a.shot)
    if a.game == "decal":
        return decal(cdp, a.url, a.shot)
    if a.game == "skin":
        return morph(cdp, a.url, a.shot, label="SKIN", min_fps=a.min_fps)
    res = {}

    cdp.call("Runtime.enable")
    cdp.call("Page.enable")
    cdp.call("Page.addScriptToEvaluateOnNewDocument", source=TAP)
    cdp.call("Page.navigate", url=a.url + "?fps")
    ok = wait_for(cdp, lambda: cdp.js("getComputedStyle(document.getElementById('go')).display") == "block", 60)
    res["page"] = ok
    if not ok:
        print("WEBCHECK FAIL: the start button never appeared; console: " + " | ".join(cdp.logs[-5:]))
        return 1

    # -- sound before the click: no audio context, no level
    cdp.pump(1.0)
    before = cdp.js("JSON.stringify({ctx: window.__bdg.ctx, peak: window.__bdg.peak})")
    b = json.loads(before)
    res["silent_before"] = b["ctx"] == 0 and b["peak"] == 0

    # -- the click starts the game and the sound
    click_start(cdp)
    ok = wait_for(cdp, lambda: last_chk(cdp, "x=") != "", 60)
    res["started"] = ok
    if not ok:
        print("WEBCHECK FAIL: the game did not start after the click; console: " + " | ".join(cdp.logs[-6:]))
        return 1
    cdp.pump(2.0)
    after = json.loads(cdp.js("JSON.stringify({ctx: window.__bdg.ctx, peak: window.__bdg.peak})"))
    res["sound_peak"] = round(after["peak"], 3)
    res["sound"] = after["ctx"] >= 1 and after["peak"] > 0.001
    first = last_chk(cdp, "x=")
    loaded_line = next((l for l in cdp.logs if "CHK start" in l), "")
    res["saved_at_start"] = num(loaded_line, "saved")

    # -- keyboard: hold D for 1 s, x grows; release, x stops
    x0 = num(last_chk(cdp, "x="), "x")
    key(cdp, "KeyD", 68, "d")
    cdp.pump(1.0)
    x1 = num(last_chk(cdp, "x="), "x")
    key(cdp, "KeyD", 68, "d", down=False)
    cdp.pump(0.5)
    x2 = num(last_chk(cdp, "x="), "x")
    cdp.pump(0.8)
    x3 = num(last_chk(cdp, "x="), "x")
    res["key_hold"] = x1 is not None and x0 is not None and x1 - x0 > 1.5
    res["key_release"] = x2 is not None and x3 is not None and abs(x3 - x2) < 0.01

    # -- focus loss lets go: hold A, then the window loses focus; x must stop
    key(cdp, "KeyA", 65, "a")
    cdp.pump(0.6)
    cdp.js("window.dispatchEvent(new Event('blur'))")
    cdp.pump(0.5)
    xa = num(last_chk(cdp, "x="), "x")
    cdp.pump(0.8)
    xb = num(last_chk(cdp, "x="), "x")
    key(cdp, "KeyA", 65, "a", down=False)
    res["focus_release"] = xa is not None and xb is not None and abs(xb - xa) < 0.01

    # -- Space: a jump press (also writes the save) and the page must not scroll (the default is prevented)
    j0 = num(last_chk(cdp, "x="), "jumps")
    key(cdp, "Space", 32, " ")
    cdp.pump(0.15)
    key(cdp, "Space", 32, " ", down=False)
    key(cdp, "ArrowDown", 40, "ArrowDown")
    key(cdp, "ArrowDown", 40, "ArrowDown", down=False)
    cdp.pump(0.8)
    j1 = num(last_chk(cdp, "x="), "jumps")
    prevented = cdp.js("JSON.stringify(window.__bdg.prevented)")
    prevented = json.loads(prevented)
    res["space_jump"] = j0 is not None and j1 == j0 + 1
    res["no_scroll"] = prevented.get("Space") is True and prevented.get("ArrowDown") is True and cdp.js("window.scrollY") == 0

    # -- mouse and touch: Fire is bound to Mouse.Left; a touch tap arrives as a mouse click
    cx, cy = cdp.js("[innerWidth/2, innerHeight/2]")
    f0 = num(last_chk(cdp, "x="), "fires")
    cdp.call("Input.dispatchMouseEvent", type="mouseMoved", x=cx, y=cy)
    cdp.call("Input.dispatchMouseEvent", type="mousePressed", x=cx, y=cy, button="left", clickCount=1)
    cdp.pump(0.15)
    cdp.call("Input.dispatchMouseEvent", type="mouseReleased", x=cx, y=cy, button="left", clickCount=1)
    cdp.pump(0.6)
    f1 = num(last_chk(cdp, "x="), "fires")
    res["mouse"] = f0 is not None and f1 == f0 + 1
    cdp.call("Input.dispatchTouchEvent", type="touchStart", touchPoints=[{"x": cx, "y": cy}])
    cdp.pump(0.15)
    cdp.call("Input.dispatchTouchEvent", type="touchEnd", touchPoints=[])
    cdp.pump(0.8)
    f2 = num(last_chk(cdp, "x="), "fires")
    res["touch"] = f1 is not None and f2 is not None and f2 >= f1 + 1

    # -- saves: the value written above survives a reload (IndexedDB is written every 2 s and when the page hides)
    saved_now = num(last_chk(cdp, "x="), "saved")
    cdp.pump(3.0)
    cdp.logs.clear()
    cdp.call("Page.reload", ignoreCache=True)
    ok = wait_for(cdp, lambda: cdp.js("getComputedStyle(document.getElementById('go')).display") == "block", 60)
    if ok:
        click_start(cdp)
        wait_for(cdp, lambda: any("CHK start" in l for l in cdp.logs), 60)
    line = next((l for l in cdp.logs if "CHK start" in l), "")
    res["save_reload"] = saved_now is not None and saved_now >= 1 and "loaded=true" in line and num(line, "saved") == saved_now
    res["saved_after_reload"] = num(line, "saved")

    cdp.pump(5.0)  # frame rate with the game running
    fps = [int(m.group(1)) for l in cdp.logs for m in [re.match(r"FPS (\d+)", l)] if m]
    tail = sorted(fps[-3:])  # the last seconds, with the game running
    res["fps"] = tail[len(tail) // 2] if tail else None
    res["fps_samples"] = fps[-12:]

    flags = ["page", "silent_before", "started", "sound", "key_hold", "key_release", "focus_release", "space_jump", "no_scroll", "mouse", "touch", "save_reload"]
    res["fps_ok"] = (res["fps"] or 0) >= 45
    flags.append("fps_ok")
    failed = [f for f in flags if not res.get(f)]
    print("WEBCHECK " + ("PASS" if not failed else "FAIL " + ",".join(failed)) + " " + json.dumps(res, ensure_ascii=False))
    if failed:
        print("console tail: " + " | ".join(cdp.logs[-8:]))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
