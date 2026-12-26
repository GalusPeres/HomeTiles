"""Boots a disk image in an emulated UEFI PC, taps the screen and saves pictures.

  boot-test.py image.qcow2 outdir [qxl|virtio|std|monitor] [seconds to wait]
A 1280x800 screen of that graphics card (the disk starts the largest size
that fits the screen's own mode); monitor: a 1920x1080 screen, the 1280x800
picture in its middle.
The image itself is not changed (-snapshot)."""
import json, os, socket, subprocess, sys, time

image, out = sys.argv[1], sys.argv[2]
vga = sys.argv[3] if len(sys.argv) > 3 else "qxl"
limit = int(sys.argv[4]) if len(sys.argv) > 4 else 240
os.makedirs(out, exist_ok=True)
# No picture of an earlier run may stand in for this one.
for name in ("start", "after-tap"):
    if os.path.exists(f"{out}/{vga}-{name}.png"): os.unlink(f"{out}/{vga}-{name}.png")
monitor = vga == "monitor"
kvm = os.access("/dev/kvm", os.R_OK | os.W_OK)
code = next(p for p in ("/usr/share/OVMF/OVMF_CODE.fd", "/usr/share/OVMF/OVMF.fd", "/usr/share/ovmf/OVMF.fd", "/usr/share/qemu/edk2-x86_64-code.fd") if os.path.exists(p))
cmd = ["qemu-system-x86_64", "-machine", "q35", "-m", "1024", "-smp", "2", "-snapshot", "-nodefaults", "-display", "none",
       "-drive", f"if=pflash,format=raw,readonly=on,file={code}", "-drive", f"file={image},if=virtio,format=qcow2", *(["-device", "virtio-vga,xres=1920,yres=1080"] if monitor else ["-device", {"qxl": "qxl-vga", "std": "VGA", "virtio": "virtio-vga"}[vga] + ",xres=1280,yres=800"]),
       "-device", "qemu-xhci", "-device", "usb-tablet", "-netdev", "user,id=n,hostfwd=tcp:127.0.0.1:8080-:80", "-device", "virtio-net-pci,netdev=n",
       "-serial", f"file:{out}/serial-{vga}.txt", "-qmp", "unix:/tmp/qmp,server=on,wait=off"] + (["-enable-kvm", "-cpu", "host"] if kvm else ["-cpu", "max"])
print("kvm:", kvm, "firmware:", code, "graphics:", vga, flush=True)
if os.path.exists("/tmp/qmp"): os.unlink("/tmp/qmp")
vm = subprocess.Popen(cmd)
for _ in range(50):
    try: s = socket.socket(socket.AF_UNIX); s.connect("/tmp/qmp"); break
    except OSError: time.sleep(0.2)
f = s.makefile("rw")
def call(name, **args):
    f.write(json.dumps({"execute": name, "arguments": args}) + "\n"); f.flush()
    while True:
        answer = json.loads(f.readline())
        if "return" in answer or "error" in answer: return answer
f.readline(); call("qmp_capabilities")
def shot(name):
    path = f"{out}/{vga}-{name}.png"; call("screendump", filename=path, format="png"); time.sleep(1); print("picture", path, flush=True)
def web():
    try:
        c = socket.create_connection(("127.0.0.1", 8080), timeout=4); c.sendall(b"GET / HTTP/1.1\r\nHost: x\r\nConnection: close\r\n\r\n"); n = 0; first = b""
        while True:
            d = c.recv(65536)
            if not d: break
            first = first or d[:15]; n += len(d)
        return first.decode(errors="replace"), n
    except OSError as e: return str(e), 0
def tap(x, y, w=1280, h=800):
    pos = [{"type": "abs", "data": {"axis": "x", "value": int(x * 32767 / w)}}, {"type": "abs", "data": {"axis": "y", "value": int(y * 32767 / h)}}]
    call("input-send-event", events=pos); time.sleep(0.2)
    for down in (True, False): call("input-send-event", events=[{"type": "btn", "data": {"button": "left", "down": down}}]); time.sleep(0.15)
# "Step 1 of 4" has to become "Step 2 of 4": only the headline counts, so a
# mouse pointer on the picture is not taken for an answer.
def headline():
    path = "/tmp/headline.ppm"
    call("screendump", filename=path); time.sleep(1)
    _, size, _, pixels = open(path, "rb").read().split(b"\n", 3)
    w, h = map(int, size.split())
    left, top = (w - 1280) // 2 + 350, (h - 800) // 2
    return b"".join(pixels[((top + y) * w + left) * 3:((top + y) * w + left + 350) * 3] for y in range(30, 100))
start = time.time(); answer = ("", 0)
while time.time() - start < limit and answer[1] < 1000:
    time.sleep(2); answer = web()
print(f"Web Admin after {time.time() - start:.0f} s: {answer}", flush=True)
time.sleep(4)
shot("start")
before = headline()
# Next, on the first page of the setup.
if monitor: tap(320 + 928, 140 + 728, 1920, 1080)
else: tap(928, 728)
time.sleep(3)
shot("after-tap")
touched = headline() != before
print("the tap opened the next step" if touched else "THE TAP DID NOTHING", flush=True)
call("system_powerdown")
try: vm.wait(40); print("clean power off")
except subprocess.TimeoutExpired: call("quit"); print("HAD TO BE SWITCHED OFF"); touched = False
sys.exit(0 if touched and answer[1] > 1000 else 1)
