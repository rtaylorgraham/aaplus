"""real.py DIR OUT.png [sizes|top]: pictures of a real phone (desk.py DIR --music, look.py DIR) in the drawn home screen of whole.py."""
import json, os, sys
D, OUT, WHAT = sys.argv[1], sys.argv[2], (sys.argv[3:] or ["sizes"])[0]
from PIL import Image, ImageDraw
import whole as Z
marks = {m["name"]: m for m in json.load(open(os.path.join(D, "marks.json")))["marks"]}
AT = {"Spotify 75": ("Spotify", "small 75"), "dashboard 75": ("dashboard again", "small 75")}        # a finger's picture has the layout of the step before


def phone(name, w=748, h=397):
    pic, lay = AT.get(name, (name, name)); m = marks[lay]; i = Image.open(os.path.join(D, pic.replace(" ", "_") + ".png")); return i.crop((m["left"], 0, m["left"] + m["cols"], m["lines"])).resize((w, h), Image.LANCZOS)


def buttons(im, size):
    """both at the right end of Android Auto's bar, which is 80 of its own points high, over its clock"""
    high = round(80 * size / 100); d = ImageDraw.Draw(im); top = 896 - high; d.rectangle((604, top, 755, 895), fill=(0, 0, 0)); b = high - 18; w = 66
    for x, sign in ((612, "settings"), (684, "full")): d.rounded_rectangle((x, top + 9, x + w, top + 9 + b), 15, fill=(38, 40, 48)); s = round(b * .8); Z.icon(im, sign, x + (w - s) // 2, top + 9 + (b - s) // 2, s)


def header(im):
    """as the car's own open tiles: a cell of 170 with the picture, two lines beside it, all of the 179 that belong to the car"""
    d = ImageDraw.Draw(im); im.paste(Z.grad(748, 179, (30, 32, 40), (18, 19, 24)), (8, 320)); Z.cover(im, 8, 320, 179); im.paste(Z.grad(578, 179, (30, 32, 40), (18, 19, 24)), (178, 320))
    d.text((202, 389), "One Headlight", font=Z.F(34), fill=Z.INK, anchor="lm"); d.text((202, 431), "The Wallflowers", font=Z.F(25), fill=Z.SOFT, anchor="lm"); d.line((8, 498, 756, 498), fill=Z.LINE)


def home(name, size, top="header", ours=True):
    im = Z.car(); header(im) if top == "header" else (ImageDraw.Draw(im).rectangle((8, 392, 755, 498), fill=(16, 17, 21)), Z.row(im, "One Headlight", "The Wallflowers")); im.paste(phone(name), (8, 499)); ours and buttons(im, size); return im


def today():
    im = Z.today(); im.paste(phone("dashboard 100") if "dashboard 100" in marks else Image.open(os.path.join(os.path.dirname(D), "real1", "small_100.png")).crop((326, 0, 954, 334)).resize((748, 397), Image.LANCZOS), (8, 499)); Z.knob(im, 618, 549, 38, "settings"); Z.knob(im, 706, 549, 38, "full"); return im


S = {"sizes": [[("Today", today)] + [("%d %%" % s, lambda s=s: home("dashboard %d" % s, s)) for s in (85, 80, 75)], [("85 %, bar untouched", lambda: home("Spotify 85", 85, ours=False))] + [("%d %%" % s, lambda s=s: home("Spotify %d" % s, s)) for s in (85, 80, 75)]],
     "top": [[("Today", today), ("A  header like Volvo's own tiles", lambda: home("dashboard 85", 85)), ("B  one row, then empty", lambda: home("dashboard 85", 85, "row"))]]}[WHAT]
W = max(len(r) for r in S); o = Image.new("RGB", (W * 788 + 20, len(S) * 1108), (236, 237, 240)); d = ImageDraw.Draw(o)
for k, r in enumerate(S):
    for i, (n, f) in enumerate(r): d.text((20 + i * 788, 36 + k * 1108), n, font=Z.F(34, "seguisb"), fill=(20, 20, 24), anchor="lm"); o.paste(f(), (20 + i * 788, 64 + k * 1108))
o.save(OUT); print(o.size)
