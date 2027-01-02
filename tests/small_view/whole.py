"""The car's home screen, 768 x 1024, drawn after photos owners published, with our window in it: today (today()), and ways it could be."""
import os
from PIL import Image, ImageDraw, ImageFont, ImageFilter
from mock import screen
Q = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "qml", "icons", ""); F = lambda n, b="segoeui": ImageFont.truetype("C:/Windows/Fonts/%s.ttf" % b, n)
def grad(w, h, a, b): g = Image.linear_gradient("L").rotate(90).resize((w, h)); return Image.composite(Image.new("RGB", (w, h), b), Image.new("RGB", (w, h), a), g)
def icon(im, n, x, y, s): i = Image.open(Q + n + ".png").convert("RGBA").resize((s, s), Image.LANCZOS); im.paste(i, (x, y), i)
LINE, INK, SOFT = (92, 95, 104), (238, 239, 242), (176, 180, 188)
def cover(im, x, y, s):
    c = grad(s, s, (214, 92, 70), (70, 40, 110)); d = ImageDraw.Draw(c); d.ellipse((s * .22, s * .22, s * .78, s * .78), outline=(250, 220, 190), width=max(2, s // 16)); im.paste(c, (x, y))
def car():
    im = Image.new("RGB", (768, 1024), (9, 10, 12)); im.paste(grad(748, 840, (22, 23, 29), (14, 15, 18)), (8, 104)); d = ImageDraw.Draw(im)
    d.text((740, 30), "14:20", font=F(34), fill=INK, anchor="rm"); [d.rounded_rectangle((350, y, 418, y + 3), 2, fill=SOFT) for y in (24, 32)]; [d.ellipse((368 + 14 * i, 76, 374 + 14 * i, 82), fill=INK if i == 1 else (110, 112, 120)) for i in range(3)]
    for i, (a, b, t) in enumerate([((66, 88, 136), (36, 48, 82), ""), ((86, 86, 98), (48, 48, 56), "Radio"), ((196, 156, 76), (118, 90, 36), "Pixel 10")]):
        y = 104 + 72 * i; im.paste(grad(170, 71, a, b), (8, y)); d.line((8, y + 71, 756, y + 71), fill=LINE); cx, cy = 93, y + 35; d.text((202, cy), t, font=F(30), fill=INK, anchor="lm")
        if i == 0: [d.polygon([(cx, cy - 22), (cx + 5, cy), (cx, cy + 22), (cx - 5, cy)], fill="white"), d.polygon([(cx - 22, cy), (cx, cy - 5), (cx + 22, cy), (cx, cy + 5)], fill="white"), d.ellipse((cx - 14, cy - 14, cx + 14, cy + 14), outline="white", width=2)]
        if i == 1: d.rounded_rectangle((cx - 22, cy - 13, cx + 22, cy + 15), 4, outline="white", width=3); d.text((cx, cy + 1), "FM", font=F(18, "seguisb"), fill="white", anchor="mm")
        if i == 2: d.text((cx, cy), "\uE717", font=F(36, "segmdl2"), fill="white", anchor="mm")
    for x, t in ((70, "21°"), (698, "21°")): d.text((x, 968), t, font=F(52, "segoeuil"), fill=INK, anchor="mm")
    d.text((384, 968), "AUTO", font=F(24), fill=INK, anchor="mm"); return im
def phone(w, h, size, under=0, app=0):
    n = min(1280, round(628 * 748 / w * w / 748 * 100 / size) & ~1); n = round(628 * w / 748 * 100 / size) & ~1; l = round(n * h / w) & ~1; s = (1280 - n) // 2; return screen(1280, 720, (0, 720 - l, s, s), round(under * n / w), app).crop((s, 0, s + n, l)).resize((w, h), Image.LANCZOS)
def knob(im, cx, cy, r, sign, fill=(54, 64, 80)):
    b = Image.new("L", (r * 8, r * 8), 0); ImageDraw.Draw(b).ellipse((0, 0, r * 8 - 1, r * 8 - 1), fill=255); b = b.resize((r * 2, r * 2), Image.LANCZOS)
    if fill: im.paste(Image.new("RGB", (r * 2, r * 2), fill), (cx - r, cy - r), b)
    s = round(r * 1.37); icon(im, sign, cx - s // 2, cy - s // 2, s)
def today():
    im = car(); d = ImageDraw.Draw(im); d.rectangle((8, 320, 755, 895), fill=(19, 19, 20)); cover(im, 28, 389, 96); d.text((142, 424), "Song title", font=F(38, "segoeuib"), fill=(227, 227, 227), anchor="lm"); d.text((142, 462), "Artist", font=F(26), fill=(196, 199, 197), anchor="lm")
    im.paste(phone(748, 397, 100), (8, 499)); knob(im, 618, 549, 38, "settings"); knob(im, 706, 549, 38, "full"); return im
def row(im, song="Song title", artist="Artist"):
    """One line as the car's own closed tiles have it: the coloured cell, then the song and the artist."""
    d = ImageDraw.Draw(im); im.paste(grad(170, 71, (112, 78, 168), (58, 38, 98)), (8, 320)); icon(im, "app", 54, 316, 79); d.line((8, 391, 756, 391), fill=LINE)
    d.text((202, 341), song, font=F(28), fill=INK, anchor="lm"); d.text((202, 372), artist, font=F(21), fill=SOFT, anchor="lm")
def glass(im, cx, cy, r, sign):
    """A button on the map that lets some of it through."""
    box = (cx - r - 1, cy - r - 1, cx + r + 1, cy + r + 1); under = im.crop(box); knob(im, cx, cy, r, sign, (20, 23, 30)); im.paste(Image.blend(under, im.crop(box), .88), box[:2])
def fitted(under=107, app=0):
    """The row on top, the map over the whole width below it. Android Auto keeps its own things out of the lines at the top of it that
    take no touches, 107, and with buttons of ours below those out of their 64 too."""
    im = car(); row(im); im.paste(phone(748, 504, 75, under, app), (8, 392)); return im
def asked(): im = fitted(); knob(im, 646, 355, 27, "settings", None); knob(im, 718, 355, 27, "full", None); return im
def both(): im = fitted(171); glass(im, 654, 535, 27, "settings"); glass(im, 720, 535, 27, "full"); return im
def one(app=0): im = fitted(171, app); glass(im, 720, 535, 27, "full"); return im
def bar(app=0):
    """Both buttons at the right end of Android Auto's own bar, which every app of the phone has, in place of its clock (the car shows the time
    at the top), battery and arrow."""
    im = fitted(107, app); d = ImageDraw.Draw(im); d.rectangle((612, 843, 755, 895), fill=(0, 0, 0))
    for x, sign in ((620, "settings"), (688, "full")): d.rounded_rectangle((x, 847, x + 62, 891), 15, fill=(38, 40, 48)); icon(im, sign, x + 13, 851, 36)
    return im
SETS = {"row": [("Your row (a tap there closes the tile)", asked), ("1  both buttons just below it", both), ("2  only full screen", one)],
        "apps": [("Map", bar), ("Spotify", lambda: bar(2)), ("All apps", lambda: bar(1))]}
if __name__ == "__main__":
    import sys
    S = SETS[sys.argv[2] if len(sys.argv) > 2 else "row"]; o = Image.new("RGB", (len(S) * 788 + 20, 1108), (236, 237, 240)); d = ImageDraw.Draw(o)
    for i, (name, draw) in enumerate(S): d.text((20 + i * 788, 36), name, font=F(34, "seguisb"), fill=(20, 20, 24), anchor="lm"); o.paste(draw(), (20 + i * 788, 64))
    o.save(sys.argv[1])
