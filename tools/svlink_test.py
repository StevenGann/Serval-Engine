#!/usr/bin/env python3
"""Tests for tools/svlink.py, the debug link's reference client, and through
it the debug link end to end (docs/debug-link.md).

Usage: tools/svlink_test.py
       tools/svlink_test.py --page DEBUG.html --release-page RELEASE.html
                            --script-c fireflies_script.c --script-h fireflies_script.h
                            [--svmap fireflies.svmap] --version VERSION

Without --page (CTest svlink_tool, host preset): the frame codec, FNV-1a,
the WebSocket server against RFC 6455's own examples, and the server's checks
(Host, Origin, the token, a frame before HELLO, oversized and text messages),
with a WebSocket client written here standing in for the page.

With --page (CTest svlink_e2e, web preset): fireflies' debug page in headless
Chrome, served and driven by svlink.py: the handshake; AGENT_INFO (the engine
version, the limits, the title and game code, the blob's size and FNV-1a hash,
against the blob the build made and its .svmap); LOADED; pause and a frame step (the frame
number advances by one, and the hardware the picture comes from, OAM and
palette RAM, stops changing while parked and changes while running); globals
read and written (setting a global makes an engine warning arrive as LOG, and
setting the round's time to 1 ends the round: the serval sits down); an
entity's properties read and set (the serval moved, a read-only property
refused); STATS arriving; the endpoint's own READ_MEM and MACHINE_PAUSE; and
that the release build of the same page has no agent and never connects.
And source-level debugging (step E6), with the script's maps beside the page:
a breakpoint on a Lua line hit, the stack and its locals read, steps over,
into and out planned from the maps, continuing; then the game's state at a
later breakpoint matches, cell for cell, a run with that breakpoint alone.
And hot reload (step E9, --reload): with the serval walking (the test mode's
scripted buttons) and fireflies wandering, fireflies.lua rebuilt with the
serval twice as fast is reloaded into the running page: every behaviour is
kept at its new offsets (the fireflies where they were, waiting as before),
the score and the timer carry over, the serval then walks 3 pixels a frame
instead of 1.5, the timer counts on, and a breakpoint set by the new maps
stops on the edited line; --shots saves the frames before and after.
Exits 77 (skipped) without Chrome.
"""

import argparse
import base64
import io
import json
import os
import re
import socket
import struct
import sys
import tempfile
import time
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import svlink  # noqa: E402

ARGS = None


# --- Without a browser ---------------------------------------------------------------


class Codec(unittest.TestCase):
    def test_frame_layout(self):
        f = svlink.frame(svlink.GLOBALS, 0, 0x1234, struct.pack("<HH", 2, 3))
        self.assertEqual(f, bytes([8, 0, 0x48, 0, 0x34, 0x12, 2, 0, 3, 0]))
        self.assertEqual(svlink.parse(f), (0x48, 0, 0x1234, bytes([2, 0, 3, 0])))

    def test_frame_limits(self):
        svlink.frame(1, 0, 1, bytes(1018))
        with self.assertRaises(ValueError):
            svlink.frame(1, 0, 1, bytes(1019))
        for bad in (b"\x04\x00\x40\x00\x01", b"\x05\x00\x40\x00\x01\x00", bytes(1025)):
            with self.assertRaises(ValueError):
                svlink.parse(bad)

    def test_fnv1a(self):
        self.assertEqual(svlink.fnv1a(b""), 0x811C9DC5)
        self.assertEqual(svlink.fnv1a(b"a"), 0xE40C292C)
        self.assertEqual(svlink.fnv1a(b"foobar"), 0xBF9CF968)

    def test_hello(self):
        p = svlink.hello_payload(svlink.KIND_WEB, "1.2.0", "tok", 7)
        self.assertEqual(p, bytes([1, 0, 2, 5]) + b"1.2.0" + bytes([3]) + b"tok" + bytes([7, 0, 0, 0]))
        self.assertEqual(svlink.parse_hello(p),
                         {"proto": (1, 0), "kind": 2, "version": "1.2.0", "token": "tok", "capabilities": 7})

    def test_agent_info(self):
        p = (bytes([1, 0]) + svlink.pack_str("1.0.0") + struct.pack("<I", 0x31) + bytes([32, 64, 16])
             + struct.pack("<HBHHBHI", 256, 16, 1024, 128, 21, 0, 32768) + svlink.pack_str("FIREFLIES")
             + svlink.pack_str("SVFF") + struct.pack("<II", 1201, 0x74A1E107))
        info = svlink.parse_agent_info(p)
        self.assertEqual((info["engine"], info["capabilities"], info["contexts"], info["array_cells"],
                          info["entities"], info["scratch"], info["title"], info["blob_hash"]),
                         ("1.0.0", 0x31, 32, 1024, 128, 32768, "FIREFLIES", 0x74A1E107))

    def test_reloaded(self):  # E9
        p = bytes([0, 3, 0, 0, 4, 1, 7, 2])
        self.assertEqual(svlink.parse_reloaded(p), {"result": 0, "contexts": {0: 0, 4: 1, 7: 2}})
        self.assertEqual(svlink.parse_reloaded(bytes([12, 0])), {"result": 12, "contexts": {}})

    def test_plan_frames(self):  # E9: each section in frames that fit, u8 counts for 2 and 5
        sections = {1: [(i, i + 1, i + 2) for i in range(200)], 2: [(k, 0) for k in range(32)],
                    3: [(n, n) for n in range(256)], 5: [(1, 0)], 6: []}
        frames = svlink.plan_frames(sections)
        self.assertTrue(all(6 + len(p) <= svlink.FRAME_MAX for p in frames))
        ones = [p for p in frames if p[0] == 1]
        self.assertEqual([struct.unpack_from("<H", p, 1)[0] for p in ones], [84, 84, 32])
        self.assertEqual(struct.unpack_from("<III", ones[1], 3), (84, 85, 86))
        two = [p for p in frames if p[0] == 2]
        self.assertEqual((len(two), two[0][1], len(two[0])), (1, 32, 2 + 64))
        self.assertEqual([struct.unpack_from("<H", p, 1)[0] for p in frames if p[0] == 3], [253, 3])
        self.assertEqual([p for p in frames if p[0] == 5], [bytes([5, 1, 1, 0])])
        self.assertFalse([p for p in frames if p[0] == 6])

    def test_property_names(self):
        names = svlink.property_names()
        self.assertEqual((names[0], names[10], names[20]), ("x", "body_w", "object"))
        self.assertEqual(len(names), 21)


class WebSocket(unittest.TestCase):
    def test_rfc6455_accept(self):  # RFC 6455, section 1.3
        self.assertEqual(svlink.ws_accept("dGhlIHNhbXBsZSBub25jZQ=="), "s3pPLMBiTxaQ9kYGzzhZRbK+xOo=")

    def test_rfc6455_masked_hello(self):  # RFC 6455, section 5.7
        data = bytes([0x81, 0x85, 0x37, 0xFA, 0x21, 0x3D, 0x7F, 0x9F, 0x4D, 0x51, 0x58])
        self.assertEqual(svlink.ws_read_frame(io.BytesIO(data)), (True, svlink.WS_TEXT, b"Hello"))

    def test_rfc6455_unmasked_is_refused(self):
        with self.assertRaises(svlink.WsClosed) as e:
            svlink.ws_read_frame(io.BytesIO(bytes([0x81, 0x05]) + b"Hello"))
        self.assertEqual(e.exception.code, 1002)

    def test_server_frames(self):
        self.assertEqual(svlink.ws_frame(svlink.WS_TEXT, b"Hello"), bytes([0x81, 0x05]) + b"Hello")
        self.assertEqual(svlink.ws_frame(svlink.WS_BINARY, bytes(256))[:4], bytes([0x82, 126, 1, 0]))


class Client:
    """A WebSocket client standing in for the page: masked frames."""

    def __init__(self, port, origin=None, host=None):
        self.sock = socket.create_connection(("127.0.0.1", port), timeout=5)
        origin = origin if origin is not None else f"http://127.0.0.1:{port}"
        host = host or f"127.0.0.1:{port}"
        key = base64.b64encode(os.urandom(16)).decode()
        request = (f"GET /serval-link HTTP/1.1\r\nHost: {host}\r\nUpgrade: websocket\r\n"
                   f"Connection: Upgrade\r\nSec-WebSocket-Key: {key}\r\nSec-WebSocket-Version: 13\r\n"
                   + (f"Origin: {origin}\r\n" if origin else "") + "\r\n")
        self.sock.sendall(request.encode())
        self.file = self.sock.makefile("rb")
        self.status = int(self.file.readline().split()[1])
        self.headers = {}
        while True:
            line = self.file.readline().decode().strip()
            if not line:
                break
            name, _, value = line.partition(":")
            self.headers[name.strip().lower()] = value.strip()
        self.accept_ok = self.headers.get("sec-websocket-accept") == svlink.ws_accept(key)

    def send(self, opcode, payload, fin=True):
        mask = os.urandom(4)
        n = len(payload)
        head = bytes([(0x80 if fin else 0) | opcode])
        head += bytes([0x80 | n]) if n < 126 else bytes([0x80 | 126]) + struct.pack(">H", n)
        self.sock.sendall(head + mask + bytes(b ^ mask[i & 3] for i, b in enumerate(payload)))

    def recv(self):
        """(opcode, payload) of the server's next frame, or None at EOF."""
        head = self.file.read(2)
        if len(head) < 2:
            return None
        n = head[1] & 0x7F
        if n == 126:
            (n,) = struct.unpack(">H", self.file.read(2))
        return head[0] & 0x0F, self.file.read(n)

    def hello(self, token):
        self.send(svlink.WS_BINARY, svlink.frame(svlink.HELLO, 0, 0,
                                                 svlink.hello_payload(svlink.KIND_WEB, "1.0.0", token, 7)))

    def close(self):
        self.sock.close()


class ServerChecks(unittest.TestCase):
    def setUp(self):
        self.server = svlink.Server(os.path.dirname(os.path.abspath(__file__)), token="good-token")

    def tearDown(self):
        self.server.close()

    def closed_with(self, client, code):
        while True:
            got = client.recv()
            if got is None:
                return code is None
            if got[0] == svlink.WS_CLOSE:
                return struct.unpack(">H", got[1][:2])[0] == code

    def test_handshake_and_hello(self):
        c = Client(self.server.port)
        self.assertEqual(c.status, 101)
        self.assertTrue(c.accept_ok)
        c.hello("good-token")
        session = self.server.accept(5)
        self.assertEqual(session.hello["kind"], svlink.KIND_WEB)
        op, data = c.recv()
        self.assertEqual(op, svlink.WS_BINARY)
        type_, flags, seq, payload = svlink.parse(data)
        self.assertEqual((type_, flags, seq), (svlink.HELLO, 0, 0))
        self.assertEqual(svlink.parse_hello(payload)["kind"], svlink.KIND_DEBUGGER)
        # A request goes out, its reply comes back by seq; a ping is answered.
        c.send(svlink.WS_PING, b"hi")
        self.assertEqual(c.recv(), (svlink.WS_PONG, b"hi"))
        import threading
        result = {}
        t = threading.Thread(target=lambda: result.setdefault("r", session.request(svlink.MACHINE_PAUSE)))
        t.start()
        op, data = c.recv()
        type_, flags, seq, _ = svlink.parse(data)
        self.assertEqual((type_, flags), (svlink.MACHINE_PAUSE, 0))
        c.send(svlink.WS_BINARY, svlink.frame(svlink.MACHINE_PAUSE, svlink.REPLY, seq))
        t.join(5)
        self.assertEqual(result.get("r"), b"")
        # An error reply raises LinkError; events are kept, fragments joined.
        t = threading.Thread(target=lambda: self.assertRaises(
            svlink.LinkError, session.request, svlink.READ_MEM, bytes(6)))
        t.start()
        _, data = c.recv()
        seq = svlink.parse(data)[2]
        c.send(svlink.WS_BINARY, svlink.frame(svlink.READ_MEM, 3, seq, bytes([8]) + svlink.pack_str("no")))
        t.join(5)
        event = svlink.frame(svlink.LOG, 0, 0, bytes([1, 1]) + struct.pack("<I", 9) + svlink.pack_str("hi"))
        c.send(svlink.WS_BINARY, event[:3], fin=False)
        c.send(svlink.WS_CONTINUATION, event[3:])
        log = session.wait_event(svlink.LOG, 5)
        self.assertEqual((log["level"], log["frame"], log["text"]), (1, 9, "hi"))
        c.close()

    def test_wrong_origin(self):
        for origin in ("http://evil.example", "http://localhost:%d" % self.server.port, ""):
            c = Client(self.server.port, origin=origin)
            self.assertEqual(c.status, 403, origin)
            c.close()
        self.assertTrue(self.server.sessions.empty())

    def test_wrong_host(self):
        c = Client(self.server.port, host="evil.example:%d" % self.server.port)
        self.assertEqual(c.status, 403)
        c.close()

    def test_wrong_token(self):
        c = Client(self.server.port)
        c.hello("bad-token")
        self.assertTrue(self.closed_with(c, 1008))
        self.assertTrue(self.server.sessions.empty())
        self.assertIn("wrong token", self.server.refused)

    def test_frame_before_hello(self):
        c = Client(self.server.port)
        c.send(svlink.WS_BINARY, svlink.frame(svlink.LOG, 0, 0, bytes(7)))
        self.assertTrue(self.closed_with(c, 1008))

    def test_oversized_and_text(self):
        c = Client(self.server.port)
        c.send(svlink.WS_BINARY, bytes(1025))
        self.assertTrue(self.closed_with(c, 1009))
        c = Client(self.server.port)
        c.send(svlink.WS_TEXT, b"hello")
        self.assertTrue(self.closed_with(c, 1003))


# debug link (F1): the TCP server serval-emu dials, with a socket standing in for it.
class TcpServerChecks(unittest.TestCase):
    def setUp(self):
        self.server = svlink.TcpServer(token="good-token")

    def tearDown(self):
        self.server.close()

    def connect(self):
        sock = socket.create_connection(("127.0.0.1", self.server.port), timeout=5)
        return sock, sock.makefile("rb")

    @staticmethod
    def hello(token):
        return svlink.frame(svlink.HELLO, 0, 0, bytes([1, 0, svlink.KIND_FORK]) + svlink.pack_str("0.1.0")
                            + svlink.pack_str(token) + struct.pack("<I", 7))

    @staticmethod
    def read_frame(rfile):
        head = rfile.read(2)
        if len(head) < 2:
            return None
        return svlink.parse(head + rfile.read(struct.unpack("<H", head)[0]))

    def test_listens_on_loopback_only(self):
        self.assertEqual(self.server.listener.getsockname()[0], "127.0.0.1")

    def test_handshake_and_frames(self):
        sock, rfile = self.connect()
        sock.sendall(self.hello("good-token"))
        session = self.server.accept(5)
        self.assertEqual((session.hello["kind"], session.hello["capabilities"]), (svlink.KIND_FORK, 7))
        type_, flags, seq, payload = self.read_frame(rfile)
        self.assertEqual((type_, flags, seq), (svlink.HELLO, 0, 0))
        self.assertEqual(svlink.parse_hello(payload)["kind"], svlink.KIND_DEBUGGER)
        # TCP_NODELAY on the debugger's end too (docs/debug-link.md#transports).
        self.assertTrue(session.sock.getsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY))
        # A request and its reply by seq; frames back to back, split anywhere.
        import threading
        result = {}
        t = threading.Thread(target=lambda: result.setdefault("r", session.read_mem(0x06000000, 4)))
        t.start()
        type_, flags, seq, payload = self.read_frame(rfile)
        self.assertEqual((type_, flags, payload), (svlink.READ_MEM, 0, struct.pack("<IH", 0x06000000, 4)))
        reply = svlink.frame(svlink.READ_MEM, svlink.REPLY, seq, b"\x01\x02\x03\x04")
        log = svlink.frame(svlink.LOG, 0, 0, bytes([2, 2]) + struct.pack("<I", 9) + svlink.pack_str("hi"))
        both = reply + log
        sock.sendall(both[:3])
        time.sleep(0.05)
        sock.sendall(both[3:])
        t.join(5)
        self.assertEqual(result.get("r"), b"\x01\x02\x03\x04")
        event = session.wait_event(svlink.LOG, 5)
        self.assertEqual((event["level"], event["source"], event["frame"], event["text"]), (2, 2, 9, "hi"))
        sock.shutdown(socket.SHUT_RDWR)  # serval-emu gone: the session closes
        sock.close()
        deadline = time.monotonic() + 5
        while not session.closed:
            self.assertLess(time.monotonic(), deadline)
            time.sleep(0.01)

    def refused(self, data, why):
        sock, rfile = self.connect()
        sock.sendall(data)
        self.assertIsNone(self.read_frame(rfile))  # closed, nothing sent
        sock.close()
        self.assertTrue(self.server.sessions.empty())
        self.assertIn(why, " ".join(self.server.refused))

    def test_wrong_token(self):
        self.refused(self.hello("bad-token"), "wrong token")

    def test_frame_before_hello(self):
        self.refused(svlink.frame(svlink.LOG, 0, 0, bytes(7)), "a frame before HELLO")

    def test_broken_length(self):
        self.refused(struct.pack("<H", 2) + bytes(6), "length field says 2")
        self.refused(struct.pack("<H", 1023) + bytes(6), "length field says 1023")

    def test_another_major(self):
        self.refused(svlink.frame(svlink.HELLO, 0, 0, bytes([2, 0, 1]) + svlink.pack_str("")
                                  + svlink.pack_str("good-token") + bytes(4)), "protocol (2, 0)")

    def test_emulator_command(self):
        self.assertEqual(svlink.emulator_command(self.server, "game.gba", "serval-emu", ["--scale", "3"]),
                         ["serval-emu", "--link", f"127.0.0.1:{self.server.port}", "--link-token",
                          "good-token", "--scale", "3", "game.gba"])


# --- End to end, in a browser -----------------------------------------------------------

HARDWARE_OAM, HARDWARE_PALETTE, HARDWARE_IO = 0x07000000, 0x05000000, 0x04000000


def script_bytes(path):
    """The blob a generated <name>_script.c defines."""
    with open(path, encoding="ascii") as f:
        text = f.read()
    body = text[text.index("[] = {"):text.index("};")]
    return bytes(int(h, 16) for h in re.findall(r"0x([0-9A-Fa-f]{2})\b", re.sub(r"/\*.*?\*/", "", body)))


def script_names(path):
    with open(path, encoding="ascii") as f:
        return {m.group(1): int(m.group(2)) for m in re.finditer(r"#define (\w+) (\d+)", f.read())}


class EndToEnd(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.blob = script_bytes(ARGS.script_c)
        cls.names = script_names(ARGS.script_h)

    def picture(self, link):
        """What the screen is made of: OAM, palette RAM, the scroll registers."""
        return (link.read_mem(HARDWARE_OAM, 1024) + link.read_mem(HARDWARE_PALETTE, 1024)
                + link.read_mem(HARDWARE_IO + 0x10, 16))

    def run_until(self, link, done, timeout=60):
        """Lets the game run, parking it now and then to look, until done(link)."""
        deadline = time.monotonic() + timeout
        while True:
            link.pause()
            if done(link):
                return
            self.assertLess(time.monotonic(), deadline, "the game never got there")
            link.resume(0)
            time.sleep(0.1)

    def test_debug_page(self):
        g = self.names
        with svlink.open_page(ARGS.page) as link:
            # The handshake: the page's HELLO, then AGENT_INFO.
            self.assertEqual(link.hello["kind"], svlink.KIND_WEB)
            self.assertEqual(link.hello["proto"], (1, 0))
            self.assertEqual(link.hello["version"], ARGS.version)
            self.assertEqual(link.hello["capabilities"], 7)
            info = link.agent
            self.assertEqual(info["proto"], (1, 0))
            self.assertEqual(info["engine"], ARGS.version)
            # vm, breakpoints, step, reload (E9), stats, entities, stop on fault
            self.assertEqual(info["capabilities"], 0x7F)
            self.assertEqual((info["contexts"], info["stack"], info["calls"], info["globals"],
                              info["fields"], info["array_cells"], info["entities"],
                              info["properties"], info["sites"], info["scratch"]),
                             (32, 64, 16, 256, 16, 1024, 128, 21, 256, 32768))
            self.assertEqual((info["title"], info["game_code"]), ("FIREFLIES", "SVFF"))
            # The blob: loaded after the splash, which may still be showing.
            # Its hash, as svlink.py computes it and as the build's pc map
            # (svm.py --map) gives it.
            expected = (len(self.blob), svlink.fnv1a(self.blob))
            if ARGS.svmap:
                with open(ARGS.svmap, encoding="utf-8") as f:
                    svmap = json.load(f)
                self.assertEqual((svmap["blob"]["size"], svmap["blob"]["fnv1a32"]), expected)
            if info["blob_size"] == 0:
                loaded = link.wait_event(svlink.LOADED, 60)
                self.assertEqual((loaded["size"], loaded["hash"]), expected)
                info = link.agent_info()
            self.assertEqual((info["blob_size"], info["blob_hash"]), expected)

            # Running, the picture changes; parked, it doesn't, and a frame
            # step is one frame.
            self.run_until(link, lambda l: l.globals(g["G_PLAYING"], 1) == [1])
            link.resume(0)
            first = self.picture(link)
            deadline = time.monotonic() + 30
            while self.picture(link) == first:
                self.assertLess(time.monotonic(), deadline, "the picture never changed")
                time.sleep(0.05)
            stop = link.pause()
            self.assertEqual((stop["reason"], stop["context"], stop["pc"], stop["fault"]), (0, 0xFF, 0, 0))
            parked = self.picture(link)
            time.sleep(0.5)
            self.assertEqual(self.picture(link), parked)
            step = link.step_frame()
            self.assertEqual((step["reason"], step["frame"]), (1, stop["frame"] + 1))
            step2 = link.step_frame()
            self.assertEqual(step2["frame"], stop["frame"] + 2)
            stops = link.count(svlink.STOPPED)
            time.sleep(0.3)
            self.assertEqual(link.count(svlink.STOPPED), stops)  # parked: no frame runs

            # Globals: read, and written. A dead entity in `player` makes the
            # Spawner's next look at it warn: the warning arrives as LOG.
            values = link.globals(0, g["G_COUNT"])
            self.assertEqual(values[g["G_PLAYING"]], 1)
            self.assertTrue(0 < values[g["G_TIME"]] <= 60)
            player = values[g["G_PLAYER"]]
            link.set_global(g["G_PLAYER"], 0xFEFF)
            self.assertEqual(link.globals(g["G_PLAYER"], 1), [0xFEFF])
            logs = link.count(svlink.LOG)
            link.resume(0)
            log = link.wait_event(svlink.LOG, 60, after=logs, test=lambda e: "is not alive" in e["text"])
            self.assertEqual((log["level"], log["source"]), (1, 1))
            self.assertTrue(log["text"].startswith("serval: vm: GETP/SETP"), log["text"])
            link.pause()
            link.set_global(g["G_PLAYER"], player)

            # An entity: the serval's properties, read and set.
            serval = [e for e in link.entities() if e["object"] == g["OBJ_PLAYER"]]
            self.assertEqual(len(serval), 1)
            self.assertEqual(serval[0]["entity"], player)
            self.assertIsNone(serval[0]["context"])  # its create has ended
            # A firefly's create is a behaviour, waiting: it has a context.
            self.run_until(link, lambda l: any(x["object"] == g["OBJ_FIREFLY"] for x in l.entities()))
            flies = [x for x in link.entities() if x["object"] == g["OBJ_FIREFLY"]]
            self.assertTrue(all(x["context"] is not None and x["context"] < 32 for x in flies))
            e = link.entity(player)
            self.assertEqual((e["object"], len(e["properties"]), e["properties"][20]),
                             (g["OBJ_PLAYER"], 21, g["OBJ_PLAYER"]))
            link.set_property(player, 0, 40 * 256)  # x: 40 pixels
            link.set_property(player, 1, 100 * 256)  # y
            self.assertEqual(link.entity(player)["properties"][:2], [40 * 256, 100 * 256])
            link.step_frame()
            self.assertEqual(link.entity(player)["properties"][:2], [40 * 256, 100 * 256])
            with self.assertRaises(svlink.LinkError) as refused:
                link.set_property(player, 19, 1)  # body_contact
            self.assertEqual(refused.exception.code, 9)
            with self.assertRaises(svlink.LinkError) as refused:
                link.entity(0xFEFF)
            self.assertEqual(refused.exception.code, 8)

            # STATS, every 5 frames.
            stats = link.count(svlink.STATS)
            link.stats_subscribe(5)
            link.resume(0)
            s1 = link.wait_event(svlink.STATS, 30, after=stats)
            s2 = link.wait_event(svlink.STATS, 30, after=stats + 1)
            self.assertEqual(s2["frame"], s1["frame"] + 5)
            self.assertGreater(s1["ops"], 0)
            self.assertGreaterEqual(s1["contexts"], 2)
            self.assertGreaterEqual(s1["entities"], 1)
            self.assertGreaterEqual(s1["drawn"], 1)
            self.assertGreaterEqual(s1["warnings"], 1)
            link.stats_subscribe(0)

            # The endpoint's own: READ_MEM of what isn't hardware, MACHINE_PAUSE.
            with self.assertRaises(svlink.LinkError) as refused:
                link.read_mem(0x02000000, 4)
            self.assertEqual(refused.exception.code, 8)
            with self.assertRaises(svlink.LinkError) as refused:
                link.request(svlink.READ_MEM, struct.pack("<IH", HARDWARE_OAM, 0))
            self.assertEqual(refused.exception.code, 2)
            link.stats_subscribe(1)
            link.machine_pause()
            time.sleep(0.3)
            frozen = link.count(svlink.STATS)
            time.sleep(0.5)
            self.assertEqual(link.count(svlink.STATS), frozen)
            link.machine_resume()
            link.wait_event(svlink.STATS, 10, after=frozen)
            link.stats_subscribe(0)

            # A global changes what the game does: one second left, and the
            # round ends: playing goes false, the serval sits down (a Resting
            # in its place).
            link.pause()
            link.set_global(g["G_TIME"], 1)
            self.run_until(link, lambda l: l.globals(g["G_PLAYING"], 1) == [0], 60)
            objects = [x["object"] for x in link.entities()]
            self.assertIn(g["OBJ_RESTING"], objects)
            self.assertNotIn(g["OBJ_PLAYER"], objects)
            link.resume(0)

    # --- Source-level debugging (E6) -------------------------------------------------

    SYNC_TIME = 50  # the round's seconds left when the runs are compared

    def state_at_sync(self, link, maps):
        """Lets the game run to the breakpoint on `time = time - 1` (the
        Room's once a second) with SYNC_TIME seconds left, and returns what
        the game is then: the stop, the globals, every entity's properties
        and fields, every context."""
        g = self.names
        link.break_set(svlink.SITE_BREAKPOINT, maps.line_sites("fireflies.lua:122"))
        while True:
            stop = link.go(60)
            self.assertEqual((stop["reason"], maps.place(stop["pc"])), (3, "fireflies.lua:122"))
            left = link.globals(g["G_TIME"], 1)[0]
            self.assertGreaterEqual(left, self.SYNC_TIME, "the session ran past the sync point")
            if left == self.SYNC_TIME:
                break
        entities = [(e, link.entity(e["entity"])) for e in link.entities()]
        state = {"stop": (stop["frame"], stop["pc"], stop["context"]),
                 "globals": link.globals(0, g["G_COUNT"]), "entities": entities,
                 "contexts": link.contexts()}
        link.break_clear(svlink.SITE_BREAKPOINT)
        return state

    def test_breakpoints_and_steps(self):
        maps_dir = os.path.dirname(os.path.abspath(ARGS.page))
        # A run with the sync breakpoint alone.
        with svlink.open_page(ARGS.page) as link:
            undisturbed = self.state_at_sync(link, svlink.maps_for(link, maps_dir))
            link.resume(0)
        with svlink.open_page(ARGS.page) as link:
            maps = svlink.maps_for(link, maps_dir)
            self.assertEqual(maps.blob, link.blob)
            # A breakpoint in Firefly:create's flights, hit by the first
            # firefly: its stack, its locals.
            pcs = maps.line_sites("fireflies.lua:230")  # path_start(self, ...)
            link.break_set(svlink.SITE_BREAKPOINT, pcs)
            stop = link.go(60)
            self.assertEqual((stop["reason"], stop["pc"]), (3, pcs[0]))
            k = stop["context"]
            frames = link.frames(k)
            self.assertEqual(len(frames["activations"]), 1)
            frame = frames["activations"][0]["frames"][0]
            self.assertEqual(frame["pc"], pcs[0])
            self.assertEqual(maps.function(frame["pc"])["name"], "Firefly:create")
            found = maps.locals_at(frame["pc"])
            self.assertIn("flight", found)
            self.assertEqual(frames["cells"][frame["fp"] + found["flight"][0]], 1)
            context = [c for c in link.contexts() if c["context"] == k][0]
            self.assertEqual((context["state"], context["event"], context["pc"]), (2, 0, pcs[0]))
            entity = link.entity(context["self"])
            self.assertEqual(entity["object"], self.names["OBJ_FIREFLY"])
            # Step over: the next line, in this firefly (the others run the
            # same code past the step sites without stopping); over again,
            # past wait_move(): the game runs until its path ends (or the
            # serval catches it: then its create ends).
            link.break_clear(svlink.SITE_BREAKPOINT)
            stop = svlink.plan_step(link, maps, "over")
            self.assertEqual((stop["reason"], stop["context"]), (4, k))
            self.assertEqual(maps.place(stop["pc"]), "fireflies.lua:232")  # wait_move()
            before = stop["frame"]
            stop = svlink.plan_step(link, maps, "over")
            self.assertIn(stop["reason"], (4, 5))
            self.assertEqual(stop["context"], k)
            if stop["reason"] == 4:
                self.assertEqual(maps.place(stop["pc"]), "fireflies.lua:233")  # wait(...)
                self.assertGreater(stop["frame"], before)  # it waited for its path
            # Into print_time() from the Room's loop, over a line, out again.
            room = maps.line_sites("fireflies.lua:123")  # print_time()
            link.break_set(svlink.SITE_BREAKPOINT, room)
            stop = link.go(60)
            self.assertEqual((stop["reason"], stop["pc"]), (3, room[0]))
            link.break_clear(svlink.SITE_BREAKPOINT)
            stop = svlink.plan_step(link, maps, "into")
            self.assertEqual((stop["reason"], maps.place(stop["pc"])), (4, "fireflies.lua:298"))
            frames = link.frames(stop["context"])["activations"][0]["frames"]
            self.assertEqual([maps.function(f["pc"] - (n > 0))["name"] for n, f in enumerate(frames)],
                             ["print_time", "Room:room_start"])
            self.assertEqual(maps.place(frames[1]["pc"] - 1), "fireflies.lua:123")
            stop = svlink.plan_step(link, maps, "over")
            self.assertEqual((stop["reason"], maps.place(stop["pc"])), (4, "fireflies.lua:299"))
            stop = svlink.plan_step(link, maps, "out")
            self.assertEqual(stop["reason"], 4)
            self.assertEqual(maps.function(stop["pc"])["name"], "Room:room_start")
            self.assertEqual(len(link.frames(stop["context"])["activations"][0]["frames"]), 1)
            # The breakpoints and steps changed nothing: at the sync point
            # the game is exactly as in the run without them.
            disturbed = self.state_at_sync(link, maps)
            link.resume(0)
        self.assertEqual(disturbed["stop"], undisturbed["stop"])
        self.assertEqual(disturbed["globals"], undisturbed["globals"])
        self.assertEqual(disturbed["contexts"], undisturbed["contexts"])
        self.assertEqual(disturbed["entities"], undisturbed["entities"])

    # --- Hot reload (E9) -----------------------------------------------------------

    @staticmethod
    def walking_keys(frames=20000, leg=40):
        """The serval walking right, then left, 40 frames each (1.5 pixels a
        frame: 60 pixels either way, never reaching an edge)."""
        return ",".join(f"{at}:{'r' if (at // leg) % 2 == 0 else 'l'}:{leg}"
                        for at in range(0, frames, leg))

    def serval_steps(self, link, player, frames):
        """How far the serval moves in each of the next frames (frame steps)."""
        steps = []
        x = link.entity(player)["properties"][0]
        for _ in range(frames):
            link.step_frame()
            now = link.entity(player)["properties"][0]
            steps.append(abs(now - x))
            x = now
        return steps

    def test_hot_reload(self):
        if not ARGS.reload:
            self.skipTest("no --reload build")
        g = self.names
        maps_dir = os.path.dirname(os.path.abspath(ARGS.page))
        with svlink.open_page(ARGS.page, keys=self.walking_keys()) as link:
            old = svlink.running_build(link, maps_dir)
            new = svlink.Build.load(ARGS.reload, stem=old.stem)
            # The round on, the serval walking, three fireflies wandering.
            flies = lambda l: [e for e in l.entities() if e["object"] == g["OBJ_FIREFLY"]]  # noqa: E731
            self.run_until(link, lambda l: l.globals(g["G_PLAYING"], 1) == [1] and len(flies(l)) >= 3)
            link.set_global(g["G_SCORE"], 7)  # something to carry over (the HUD shows it at a catch)
            player = link.globals(g["G_PLAYER"], 1)[0]
            shots = ARGS.shots or tempfile.mkdtemp(prefix="svlink-reload-")
            shot = lambda name: link.screenshot(os.path.join(shots, f"svlink-reload-{name}.png"))  # noqa: E731
            shot("1-before")
            before_speed = self.serval_steps(link, player, 8)
            self.assertTrue(set(before_speed) <= {0, 384} and before_speed.count(384) >= 6, before_speed)
            shot("2-reloading")
            globals_before = link.globals(0, g["G_COUNT"])
            positions = {e["entity"]: link.entity(e["entity"])["properties"][:2] for e in flies(link)}
            contexts = {c["context"]: c for c in link.contexts()}
            started = time.monotonic()
            done = svlink.reload(link, old, new)
            took = time.monotonic() - started
            print(f"\nreload: {len(new.blob)} bytes, {len(done['contexts'])} contexts, {took * 1000:.0f} ms",
                  file=sys.stderr)
            # Every behaviour kept: only Player:step (a reaction) changed.
            self.assertEqual(done["result"], 0)
            self.assertEqual(set(done["contexts"]), set(contexts))
            self.assertEqual(set(done["contexts"].values()), {0}, done["contexts"])
            changed = {n for n in svlink.function_ranges(old)} - \
                {n for n, *_ in svlink.unchanged_functions(old, new)}
            self.assertEqual(changed, {"Player:step"})
            # The fireflies where they were, their behaviours at their new
            # offsets, waiting as before; the score and the timer carried
            # over; the new global at its initial value.
            for e, xy in positions.items():
                self.assertEqual(link.entity(e)["properties"][:2], xy)
            shift = {n: ns - s for n, s, _, ns in svlink.unchanged_functions(old, new)}
            for c in link.contexts():
                was = contexts[c["context"]]
                name = old.maps.function(was["pc"])["name"]
                self.assertEqual((c["state"], c["wait"], c["self"], c["event"]),
                                 (was["state"], was["wait"], was["self"], was["event"]))
                self.assertEqual(c["pc"], was["pc"] + shift[name])
                self.assertEqual(new.maps.function(c["pc"])["name"], name)
            self.assertTrue(any(v != 0 for v in shift.values()))  # the code after Player:step moved
            names = {e["name"]: e["number"] for e in new.maps.svdbg["globals"]}
            after = link.globals(0, len(names))
            for entry in old.maps.svdbg["globals"]:
                self.assertEqual(after[names[entry["name"]]], globals_before[entry["number"]], entry["name"])
            self.assertEqual(after[names["speed"]], 768)  # 3.0
            self.assertEqual(after[names["score"]], 7)
            self.assertEqual(link.agent_info()["blob_hash"], svlink.fnv1a(new.blob))
            # Nothing on the screen changed with the reload: the same frame.
            shot("3-reloaded")
            with open(os.path.join(shots, "svlink-reload-2-reloading.png"), "rb") as a, \
                    open(os.path.join(shots, "svlink-reload-3-reloaded.png"), "rb") as b:
                self.assertEqual(a.read(), b.read())
            # The new speed shows: the serval walks 3 pixels a frame (less
            # at an edge); the fireflies fly on.
            after_speed = self.serval_steps(link, player, 8)
            self.assertTrue(set(after_speed) <= set(range(769)) and 768 in after_speed, after_speed)
            self.assertNotIn(384, after_speed)
            moved = [link.entity(e)["properties"][:2] != xy for e, xy in positions.items()
                     if any(x["entity"] == e for x in link.entities())]
            self.assertTrue(any(moved))
            shot("4-after")
            # The timer goes on: the Room's thread, kept, counts the seconds.
            time_left = after[names["time"]]
            self.run_until(link, lambda l: l.globals(names["time"], 1)[0] < time_left, 60)
            # A breakpoint by the new build's maps: the edited line.
            pcs = new.maps.line_sites(f"fireflies.lua:{self.line_of(new, 'vx = speed')}")
            link.break_set(svlink.SITE_BREAKPOINT, pcs)
            stop = link.go(60)
            self.assertEqual((stop["reason"], stop["pc"]), (3, pcs[0]))
            self.assertEqual(new.maps.function(stop["pc"])["name"], "Player:step")
            link.break_clear(svlink.SITE_BREAKPOINT)
            link.resume(0)

    @staticmethod
    def line_of(build, text):
        """The line of a build's script that holds text."""
        with open(build.maps.svdbg["sources"][0], encoding="utf-8") as f:
            for number, line in enumerate(f, 1):
                if text in line:
                    return number
        raise ValueError(text)

    def test_release_page(self):
        # No agent in the page: none of the link's script, no export.
        with open(ARGS.release_page, "rb") as f:
            page = f.read()
        for marker in (b"servalLinkRing", b"serval_link_attach", b"/serval-link"):
            self.assertFalse(marker in page, f"the release page holds {marker.decode()}")
        # Opened with the fragment, it runs its frames and never dials. The
        # debug page, opened the same way, does: the check can fail.
        for path, dials in ((ARGS.release_page, False), (ARGS.page, True)):
            server = svlink.Server(os.path.dirname(os.path.abspath(path)))
            try:
                dom = svlink.dump_page(server.url(path, f"serval-link={server.token}&frames=120"),
                                       budget_ms=60000, timeout=300)
                self.assertIn("done", dom, path)
                self.assertEqual(bool(server.attempts), dials, path)
            finally:
                server.close()


# --- The mGBA fork (step F1): serval-emu over TCP ------------------------------------

SOUNDCNT_L, SOUNDCNT_H = 0x04000080, 0x04000082
TONES_ON, DIRECT_SOUND_ON = 0xFF00, 0x3300  # what link_gba.c mutes while parked


class EmulatorEndToEnd(EndToEnd):
    """fireflies' debug ROM in serval-emu, the mGBA fork's frontend, headless
    (SDL's dummy video and audio drivers), dialing svlink.py over TCP. It
    shares EndToEnd's helpers, not its tests (a page's)."""

    test_debug_page = test_breakpoints_and_steps = test_release_page = None

    def setUp(self):
        # The ROM in a directory of its own: serval-emu keeps its .sav beside it.
        self.logs = tempfile.mkdtemp(prefix="svlink-emu-")
        self.rom = os.path.join(self.logs, os.path.basename(ARGS.rom))
        with open(ARGS.rom, "rb") as src, open(self.rom, "wb") as dst:
            dst.write(src.read())

    def emulator(self, keys="", **kw):
        args = ["--keys", keys] if keys else []
        return svlink.open_rom(self.rom, emulator=ARGS.emulator, headless=True, args=args,
                               log=os.path.join(self.logs, f"{self.id().split('.')[-1]}.log"), **kw)

    def cpu_seconds(self, link):
        """serval-emu's CPU time so far, every thread (Linux's /proc), or None."""
        try:
            with open(f"/proc/{link.process.pid}/stat") as f:
                fields = f.read().rsplit(")", 1)[1].split()
        except OSError:
            return None
        return (int(fields[11]) + int(fields[12])) / os.sysconf("SC_CLK_TCK")

    def cpu_share(self, link, seconds=1.0):
        before, start = self.cpu_seconds(link), time.monotonic()
        time.sleep(seconds)
        after = self.cpu_seconds(link)
        return None if before is None else (after - before) / (time.monotonic() - start)

    def sound(self, link):
        r = struct.unpack("<HH", link.read_mem(SOUNDCNT_L, 4))
        return r[0] & TONES_ON, r[1] & DIRECT_SOUND_ON

    def mailbox(self, link):
        """The agent's mailbox as the endpoint sees it (docs/debug-link.md#mailbox-v1),
        found in EWRAM by its magic: (address, endpoint, in_len, out_len, state)."""
        ewram = link.read_mem(0x02000000, 0x40000)
        found = [m.start() for m in re.finditer(b"SVLK", ewram)]
        self.assertEqual(len(found), 1, [hex(0x02000000 + at) for at in found])
        at = found[0]
        magic, version, size, endpoint, in_len, out_len, state = struct.unpack_from("<4sHH4sHHB", ewram, at)
        self.assertEqual((version, size), (1, 3092))
        self.assertLessEqual(at + size, 0x40000)
        return 0x02000000 + at, endpoint, in_len, out_len, state

    def test_session(self):
        g = self.names
        with self.emulator() as link:
            # The handshake: the fork's HELLO (kind 1, raw memory, machine
            # pause, logs), then AGENT_INFO, as from a page.
            self.assertEqual((link.hello["kind"], link.hello["proto"], link.hello["capabilities"]),
                             (svlink.KIND_FORK, (1, 0), 7))
            self.assertTrue(link.hello["version"])
            info = link.agent
            self.assertEqual((info["proto"], info["engine"], info["capabilities"]), ((1, 0), ARGS.version, 0x7F))
            self.assertEqual((info["contexts"], info["stack"], info["calls"], info["globals"],
                              info["fields"], info["array_cells"], info["entities"],
                              info["properties"], info["sites"], info["scratch"]),
                             (32, 64, 16, 256, 16, 1024, 128, 21, 256, 32768))
            self.assertEqual((info["title"], info["game_code"]), ("FIREFLIES", "SVFF"))
            # The blob: LOADED after the splash, its hash the build's and the .svmap's.
            expected = (len(self.blob), svlink.fnv1a(self.blob))
            with open(ARGS.svmap, encoding="utf-8") as f:
                svmap = json.load(f)
            self.assertEqual((svmap["blob"]["size"], svmap["blob"]["fnv1a32"]), expected)
            if info["blob_size"] == 0:
                loaded = link.wait_event(svlink.LOADED, 60)
                self.assertEqual((loaded["size"], loaded["hash"]), expected)
                info = link.agent_info()
            self.assertEqual((info["blob_size"], info["blob_hash"]), expected)

            # Running, the picture changes and the music plays; parked, the
            # picture doesn't change, the sound is muted (link_gba.c), and
            # the core is stopped: serval-emu costs next to no host CPU.
            self.run_until(link, lambda l: l.globals(g["G_PLAYING"], 1) == [1])
            link.resume(0)
            first = self.picture(link)
            deadline = time.monotonic() + 30
            while self.picture(link) == first:
                self.assertLess(time.monotonic(), deadline, "the picture never changed")
                time.sleep(0.05)
            tones, _ = self.sound(link)
            self.assertNotEqual(tones, 0)  # the round's music
            running = self.cpu_share(link)
            stop = link.pause()
            self.assertEqual((stop["reason"], stop["context"], stop["pc"], stop["fault"]), (0, 0xFF, 0, 0))
            # The mailbox: in EWRAM, 4-byte aligned, the endpoint's SVLE in
            # it; parked at a frame boundary (state 1, written before the
            # ring), its outbox emptied by the endpoint during the ring, its
            # inbox read.
            address, endpoint, in_len, out_len, state = self.mailbox(link)
            self.assertEqual((address % 4, endpoint, in_len, out_len, state), (0, b"SVLE", 0, 0, 1))
            self.assertEqual(self.sound(link), (0, 0))
            parked_picture = self.picture(link)
            parked = self.cpu_share(link, 2.0)
            self.assertEqual(self.picture(link), parked_picture)
            if parked is not None:
                print(f"\nserval-emu: {running * 100:.1f}% of a host core running, "
                      f"{parked * 100:.1f}% parked", file=sys.stderr)
                self.assertLess(parked, 0.05)
            step = link.step_frame()
            self.assertEqual((step["reason"], step["frame"]), (1, stop["frame"] + 1))
            self.assertEqual(link.step_frame()["frame"], stop["frame"] + 2)
            stops = link.count(svlink.STOPPED)
            time.sleep(0.3)
            self.assertEqual(link.count(svlink.STOPPED), stops)  # parked: no frame runs
            link.resume(0)
            deadline = time.monotonic() + 10
            while self.sound(link)[0] != tones:  # unmuted (read at a frame's end)
                self.assertLess(time.monotonic(), deadline, "the sound never came back")
                time.sleep(0.05)
            link.pause()

            # Globals: read and written. A dead entity in `player` makes the
            # Spawner warn: the engine's warning arrives as LOG (source 1).
            values = link.globals(0, g["G_COUNT"])
            self.assertEqual(values[g["G_PLAYING"]], 1)
            player = values[g["G_PLAYER"]]
            link.set_global(g["G_PLAYER"], 0xFEFF)
            self.assertEqual(link.globals(g["G_PLAYER"], 1), [0xFEFF])
            logs = link.count(svlink.LOG)
            link.resume(0)
            log = link.wait_event(svlink.LOG, 60, after=logs, test=lambda e: "is not alive" in e["text"])
            self.assertEqual((log["level"], log["source"]), (1, 1))
            self.assertTrue(log["text"].startswith("serval: vm: GETP/SETP"), log["text"])
            link.pause()
            link.set_global(g["G_PLAYER"], player)

            # Entities: the serval's properties, read and set.
            serval = [e for e in link.entities() if e["object"] == g["OBJ_PLAYER"]]
            self.assertEqual([e["entity"] for e in serval], [player])
            e = link.entity(player)
            self.assertEqual((e["object"], len(e["properties"])), (g["OBJ_PLAYER"], 21))
            link.set_property(player, 0, 40 * 256)
            link.set_property(player, 1, 100 * 256)
            link.step_frame()
            self.assertEqual(link.entity(player)["properties"][:2], [40 * 256, 100 * 256])
            with self.assertRaises(svlink.LinkError) as refused:
                link.set_property(player, 19, 1)  # body_contact
            self.assertEqual(refused.exception.code, 9)

            # STATS: real cycle counts (the GBA's timers in an emulator, not
            # a browser's clock): a frame's cycles, the VM's share of them.
            stats = link.count(svlink.STATS)
            link.stats_subscribe(5)
            link.resume(0)
            s1 = link.wait_event(svlink.STATS, 30, after=stats)
            s2 = link.wait_event(svlink.STATS, 30, after=stats + 1)
            link.stats_subscribe(0)
            self.assertEqual(s2["frame"], s1["frame"] + 5)
            self.assertTrue(1000 < s1["cycles"] < 280896, s1)
            self.assertTrue(0 < s1["vm_cycles"] < s1["cycles"], s1)
            self.assertGreater(s1["ops"], 0)
            self.assertGreaterEqual(s1["drawn"], 1)

            # The endpoint's own: READ_MEM of VRAM (the serval's and the
            # fireflies' tiles), of any address (EWRAM too, unlike a page's);
            # WRITE_MEM; MACHINE_PAUSE; the emulator's own messages as LOG.
            link.pause()
            tiles = link.read_mem(0x06010000, 4096)
            self.assertEqual(len(tiles), 4096)
            self.assertTrue(any(tiles), "no sprite tiles in VRAM")
            self.assertEqual(len(link.read_mem(0x02000000, 16)), 16)
            with self.assertRaises(svlink.LinkError) as refused:
                link.request(svlink.READ_MEM, struct.pack("<IH", HARDWARE_OAM, 0))
            self.assertEqual(refused.exception.code, 2)
            color = link.read_mem(HARDWARE_PALETTE + 2, 2)
            link.write_mem(HARDWARE_PALETTE + 2, b"\x1f\x00")
            self.assertEqual(link.read_mem(HARDWARE_PALETTE + 2, 2), b"\x1f\x00")
            link.write_mem(HARDWARE_PALETTE + 2, color)
            logs = link.count(svlink.LOG)
            link.write_mem(0x00000000, b"\x00")  # the BIOS: mGBA warns of the patch
            log = link.wait_event(svlink.LOG, 10, after=logs)
            self.assertEqual(log["source"], 2, log)
            self.assertIn("0x00000000", log["text"])
            link.resume(0)
            link.stats_subscribe(1)
            link.machine_pause()
            time.sleep(0.3)
            frozen = link.count(svlink.STATS)
            time.sleep(0.5)
            self.assertEqual(link.count(svlink.STATS), frozen)
            self.assertEqual(len(link.read_mem(0x02000000, 4)), 4)  # answered, paused
            link.machine_resume()
            link.wait_event(svlink.STATS, 10, after=frozen)
            link.stats_subscribe(0)
            link.pause()

            # Source level: a breakpoint on a Lua line, its stack and locals,
            # a step over.
            maps = svlink.maps_for(link, os.path.dirname(os.path.abspath(ARGS.svmap)))
            pcs = maps.line_sites("fireflies.lua:230")  # path_start(self, ...)
            link.break_set(svlink.SITE_BREAKPOINT, pcs)
            stop = link.go(60)
            self.assertEqual((stop["reason"], stop["pc"]), (3, pcs[0]))
            self.assertEqual(self.mailbox(link)[4], 2)  # parked inside a frame
            self.assertEqual(self.sound(link), (0, 0))
            frame = link.frames(stop["context"])["activations"][0]["frames"][0]
            self.assertEqual(maps.function(frame["pc"])["name"], "Firefly:create")
            found = maps.locals_at(frame["pc"])
            self.assertIn("flight", found)
            link.break_clear(svlink.SITE_BREAKPOINT)
            stop = svlink.plan_step(link, maps, "over")
            self.assertEqual(stop["reason"], 4)
            self.assertEqual(maps.place(stop["pc"]), "fireflies.lua:232")  # wait_move()
            link.resume(0)

    def test_hot_reload(self):
        if not ARGS.reload:
            self.skipTest("no --reload build")
        g = self.names
        with self.emulator(keys=self.walking_keys()) as link:
            maps_dir = os.path.dirname(os.path.abspath(ARGS.svmap))
            old = svlink.running_build(link, maps_dir)
            new = svlink.Build.load(ARGS.reload, stem=old.stem)
            flies = lambda l: [e for e in l.entities() if e["object"] == g["OBJ_FIREFLY"]]  # noqa: E731
            self.run_until(link, lambda l: l.globals(g["G_PLAYING"], 1) == [1] and len(flies(l)) >= 2)
            link.set_global(g["G_SCORE"], 7)
            player = link.globals(g["G_PLAYER"], 1)[0]
            before_speed = self.serval_steps(link, player, 8)
            self.assertTrue(set(before_speed) <= {0, 384} and before_speed.count(384) >= 6, before_speed)
            positions = {e["entity"]: link.entity(e["entity"])["properties"][:2] for e in flies(link)}
            contexts = {c["context"]: c for c in link.contexts()}
            done = svlink.reload(link, old, new)
            self.assertEqual(done["result"], 0)
            self.assertEqual(set(done["contexts"]), set(contexts))
            self.assertEqual(set(done["contexts"].values()), {0}, done["contexts"])
            for e, xy in positions.items():
                self.assertEqual(link.entity(e)["properties"][:2], xy)
            names = {e["name"]: e["number"] for e in new.maps.svdbg["globals"]}
            after = link.globals(0, len(names))
            self.assertEqual((after[names["speed"]], after[names["score"]]), (768, 7))
            self.assertEqual(link.agent_info()["blob_hash"], svlink.fnv1a(new.blob))
            # The serval walks 3 pixels a frame now.
            after_speed = self.serval_steps(link, player, 8)
            self.assertTrue(768 in after_speed and 384 not in after_speed, after_speed)
            link.resume(0)

    def test_reset_and_leaving(self):
        if not hasattr(__import__("signal"), "SIGUSR1"):
            self.skipTest("no SIGUSR1 here")
        import signal
        with self.emulator() as link:
            link.wait_event(svlink.LOADED, 60)
            time.sleep(2)
            stop = link.pause()
            # A game reset (serval-emu's SIGUSR1: mGBA's reset key), parked:
            # GAME_RESET, then AGENT_FOUND when the agent rings again;
            # attached again with AGENT_INFO, the game loads its blob again.
            resets, found = link.count(svlink.GAME_RESET), link.count(svlink.AGENT_FOUND)
            loads = link.count(svlink.LOADED)
            link.process.send_signal(signal.SIGUSR1)
            link.wait_event(svlink.GAME_RESET, 10, after=resets)
            link.wait_event(svlink.AGENT_FOUND, 10, after=found)
            with self.assertRaises(svlink.LinkError) as refused:
                link.request(svlink.PAUSE)  # not attached
            self.assertEqual(refused.exception.code, 2)
            info = link.agent_info()
            self.assertEqual(info["capabilities"], 0x7F)
            loaded = link.wait_event(svlink.LOADED, 60, after=loads)
            self.assertEqual(loaded["size"], len(self.blob))
            again = link.pause()
            self.assertLess(again["frame"], stop["frame"])  # counting from the boot again
            # The debugger leaving while the game is parked: the game runs on
            # (serval-emu goes on, its core running), the link dormant.
            link.sock.shutdown(socket.SHUT_RDWR)
            link.sock.close()
            running = self.cpu_share(link, 1.5)
            self.assertIsNone(link.process.poll())
            if running is not None:
                self.assertGreater(running, 0.01)  # frames run again (parked: about 0.3%)
        with open(os.path.join(self.logs, "test_reset_and_leaving.log"), encoding="utf-8",
                  errors="replace") as f:
            self.assertIn("the debugger is gone", f.read())


def main():
    global ARGS
    parser = argparse.ArgumentParser()
    parser.add_argument("--page")
    parser.add_argument("--release-page")
    parser.add_argument("--script-c")
    parser.add_argument("--script-h")
    parser.add_argument("--svmap")
    parser.add_argument("--version")
    parser.add_argument("--reload", help="a rebuilt fireflies script's .svmap (its _script.c beside it)")
    parser.add_argument("--shots", help="where test_hot_reload saves the frames before and after "
                        "(default: a temporary directory)")
    # debug link (F1): the mGBA fork's serval-emu, instead of a page
    parser.add_argument("--rom", help="fireflies' debug ROM, for serval-emu (step F1)")
    parser.add_argument("--emulator", default=os.environ.get("SERVAL_EMU"),
                        help="serval-emu (default: $SERVAL_EMU)")
    ARGS, rest = parser.parse_known_args()
    if ARGS.rom:
        if not ARGS.emulator:
            print("svlink_test: skipped: SERVAL_EMU doesn't name a serval-emu (the mGBA fork's, "
                  "its SERVAL.md)")
            sys.exit(77)
        suite = unittest.defaultTestLoader.loadTestsFromTestCase(EmulatorEndToEnd)
    elif ARGS.page:
        try:
            svlink.find_browser()
        except SystemExit:
            print("svlink_test: no Chrome or Chromium: skipped (set SERVAL_CHROME)")
            sys.exit(77)
        suite = unittest.defaultTestLoader.loadTestsFromTestCase(EndToEnd)
    else:
        suite = unittest.TestSuite(unittest.defaultTestLoader.loadTestsFromTestCase(c)
                                   for c in (Codec, WebSocket, ServerChecks, TcpServerChecks))
    result = unittest.TextTestRunner(verbosity=2).run(suite)
    sys.exit(0 if result.wasSuccessful() else 1)


if __name__ == "__main__":
    main()
