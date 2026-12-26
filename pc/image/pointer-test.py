"""Moves the mouse pointer over the picture and looks for leftovers.

  pointer-test.py image.qcow2 outdir [qxl|monitor]
Every picture taken while it moves may differ from the resting one only inside
the pointer's own rectangle; once it is hidden, nothing may differ at all."""
import sys
source = open("image/boot-test.py", encoding="utf-8").read()
head = source[:source.index('time.sleep(4)\nshot("start")')]
exec(head)
W, H = (1920, 1080) if monitor else (1280, 800)
def picture():
    call("screendump", filename="/tmp/p.ppm"); time.sleep(0.4)
    _, size, _, pixels = open("/tmp/p.ppm", "rb").read().split(b"\n", 3)
    return pixels
def point(x, y):
    call("input-send-event", events=[{"type": "abs", "data": {"axis": "x", "value": int(x * 32767 / W)}}, {"type": "abs", "data": {"axis": "y", "value": int(y * 32767 / H)}}])
def changed(a, b):
    rows = [y for y in range(H) if a[y * W * 3:(y + 1) * W * 3] != b[y * W * 3:(y + 1) * W * 3]]
    if not rows: return None
    cols = [x for y in rows for x in (lambda p, q: [i // 3 for i in range(0, W * 3) if p[i] != q[i]])(a[y * W * 3:(y + 1) * W * 3], b[y * W * 3:(y + 1) * W * 3])]
    return min(cols), rows[0], max(cols) + 1, rows[-1] + 1
time.sleep(6)
rest = picture(); bad = 0
for step in range(24):
    for part in range(12): point(W * 0.28 + (step * 83 + part * 37) % int(W * 0.44), H * 0.05 + (step * 131 + part * 29) % int(H * 0.88)); time.sleep(0.02)
    x, y = W * 0.28 + (step * 83 + 407) % int(W * 0.44), H * 0.05 + (step * 131 + 319) % int(H * 0.88)
    # It stays on the 1280x800 picture in the screen's middle.
    left_edge, top_edge = (W - 1280) // 2, (H - 800) // 2
    x, y = min(max(x, left_edge), left_edge + 1279), min(max(y, top_edge), top_edge + 799)
    time.sleep(0.25)
    box = changed(rest, picture())
    if not box or box[2] - box[0] > 26 or box[3] - box[1] > 40 or abs(box[0] - x) > 4 or abs(box[1] - y) > 4:
        bad += 1; print(f"step {step}: pointer at {x:.0f},{y:.0f}, changed area {box}")
time.sleep(7)
left = changed(rest, picture())
print("24 places,", bad, "with something besides the pointer; after it was hidden:", "nothing left" if left is None else f"LEFTOVER {left}")
call("quit")
sys.exit(1 if bad or left else 0)
