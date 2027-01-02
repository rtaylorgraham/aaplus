"""look.py DIR: what the desk test brought. A picture for every step as the small place would show it, and how long the phone took."""
import json, os, sys
import av, numpy as np
from PIL import Image, ImageDraw
D = sys.argv[1]; j = json.load(open(os.path.join(D, "marks.json"))); marks, times = j["marks"], j["frames"]; VW, VH, STRIP = 748, 397, 107
fr = []
with av.open(os.path.join(D, "video.h264")) as c:
    c.streams.video[0].thread_type = "AUTO"
    for f in c.decode(video=0): fr.append(f)
print("%d pictures came, %d decoded" % (len(times), len(fr)))
def y(i): return fr[i].to_ndarray(format="gray")
def at(t): return max([i for i, x in enumerate(times[:len(fr)]) if x <= t] or [0])
now = None; cells = []
for a, b in zip(marks, marks[1:]):
    if "cols" in a: now = a
    i0, i1 = at(a["t"]), at(b["t"] - .05); last = fr[i1].to_image(); w = now["cols"]; l = now["left"]; n = now["lines"]; o = now.get("top", 0)
    if "cols" in a and last.width == 1280:
        L = y(i1); side = [int(L[:n, l:l + 40].max()), int(L[:n, l + w - 40:l + w].max())]; out = int(L[n + 4:, :].max()) if n < L.shape[0] - 8 else 0; took = None
        for i in range(i0, i1 + 1):
            f = y(i); edge = max(326 - l, 0)
            if edge > 8 and max(f[:n, l:326].max(), f[:n, 954:l + w].max()) > 40: took = times[i] - a["t"]; break
        print("%-22s %4dx%-4d from %3d: sides' brightest %s, below the place %d%s" % (a["name"], w, n, l, side, out, "" if took is None else ", the wider part was used after %.2f s" % took), "pictures:", i1 - i0)
    else: d = np.abs(y(i1).astype(int) - y(at(a["t"])).astype(int)).mean(); print("%-22s the picture changed by %.1f" % (a["name"], d))
    last.save(os.path.join(D, a["name"].replace(" ", "_").replace(",", "") + ".png"))
    c = last.crop((l, o, l + w, o + n)).resize((VW, round(n * VW / w)), Image.LANCZOS); cells.append((a["name"], c))
H = max(c.height for _, c in cells) + 26; cols = 3; rows = (len(cells) + cols - 1) // cols; o = Image.new("RGB", (cols * 760, 0 + sum(max(c.height for _, c in cells[r * cols:r * cols + cols]) + 34 for r in range(rows))), "white"); Y = 0
for r in range(rows):
    row = cells[r * cols:r * cols + cols]
    for k, (n, c) in enumerate(row): ImageDraw.Draw(o).text((k * 760 + 6, Y + 8), n, fill="black"); o.paste(c, (k * 760, Y + 28))
    Y += max(c.height for _, c in row) + 34
o.save(os.path.join(D, "sheet.png")); print(o.size)
