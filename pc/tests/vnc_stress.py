"""Connects and drops many VNC clients, plain and over WebSocket like noVNC.

Usage: vnc_stress.py [seconds] [port]. Ends with 1 when the server is gone."""
import base64, os, random, socket, struct, sys, threading, time

SECONDS = float(sys.argv[1]) if len(sys.argv) > 1 else 20
PORT = int(sys.argv[2]) if len(sys.argv) > 2 else 5900
END = time.time() + SECONDS
count = {"tcp": 0, "ws": 0, "error": 0}

class Ws:
    def __init__(self, s):
        self.s, self.buf = s, b""
        key = base64.b64encode(os.urandom(16)).decode()
        s.sendall((f"GET /websockify HTTP/1.1\r\nHost: localhost:{PORT}\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
                   f"Sec-WebSocket-Key: {key}\r\nSec-WebSocket-Version: 13\r\nSec-WebSocket-Protocol: binary\r\nOrigin: http://localhost\r\n\r\n").encode())
        head = b""
        while b"\r\n\r\n" not in head: head += self._raw(1)
    def _raw(self, n):
        out = b""
        while len(out) < n:
            part = self.s.recv(n - len(out))
            if not part: raise EOFError
            out += part
        return out
    def recv(self, n):
        while len(self.buf) < n:
            a, b = self._raw(2); size = b & 127
            if size == 126: size = struct.unpack(">H", self._raw(2))[0]
            elif size == 127: size = struct.unpack(">Q", self._raw(8))[0]
            self.buf += self._raw(size)
        out, self.buf = self.buf[:n], self.buf[n:]
        return out
    def send(self, data):
        mask = os.urandom(4)
        head = bytes([0x82, 0x80 | len(data)]) if len(data) < 126 else bytes([0x82, 0xFE]) + struct.pack(">H", len(data))
        self.s.sendall(head + mask + bytes(c ^ mask[i % 4] for i, c in enumerate(data)))

class Tcp:
    def __init__(self, s): self.s = s
    def recv(self, n):
        out = b""
        while len(out) < n:
            part = self.s.recv(n - len(out))
            if not part: raise EOFError
            out += part
        return out
    def send(self, data): self.s.sendall(data)

def session(kind):
    s = socket.create_connection(("127.0.0.1", PORT), timeout=5)
    try:
        c = Ws(s) if kind == "ws" else Tcp(s)
        c.recv(12); c.send(b"RFB 003.008\n")
        c.recv(c.recv(1)[0]); c.send(b"\x01"); c.recv(4); c.send(b"\x01")
        head = c.recv(24); w, h = struct.unpack(">HH", head[:4]); c.recv(struct.unpack(">I", head[20:])[0])
        for step in range(random.randint(0, 12)):
            c.send(struct.pack(">BBHHHH", 3, step > 0, 0, 0, w, h))
            x = random.randrange(w); y = random.randrange(h)
            for down in (1, 0): c.send(struct.pack(">BBHH", 5, down, x, y))
            time.sleep(random.random() * 0.05)
        if random.random() < 0.5: s.setsockopt(socket.SOL_SOCKET, socket.SO_LINGER, struct.pack("ii", 1, 0))
        count[kind] += 1
    finally:
        s.close()

def worker():
    while time.time() < END:
        try: session(random.choice(("tcp", "ws")))
        except Exception: count["error"] += 1; time.sleep(0.05)

threads = [threading.Thread(target=worker) for _ in range(6)]
[t.start() for t in threads]; [t.join() for t in threads]
print("sessions", count)
try: session("tcp"); print("server alive")
except Exception as e: print("SERVER GONE:", repr(e)); sys.exit(1)
