"""A drawn stand-in for Android Auto's own screen, with things as large as on a real one (measured on the photo of issue #44). Not a real picture."""
import math, random
from PIL import Image, ImageDraw, ImageFont
D = 134 / 160                                           # points of the picture for a dp, as in the car at size 100
Z = 2


def font(px, bold=False): return ImageFont.truetype("C:/Windows/Fonts/%s.ttf" % ("seguisb" if bold else "segoeui"), max(6, round(px)))


def screen(W, H, area, covered=0, menu=0):
    top, bottom, left, right = area; S = D * Z; im = Image.new("RGB", (W * Z, H * Z), (0, 0, 0)); d = ImageDraw.Draw(im)
    x0, y0, x1, y1 = left * Z, top * Z, (W - right) * Z, (H - bottom) * Z; rail = 72 * S; m = 3 * S; mx0, my0, mx1, my1 = x0 + m, y0 + m, x1 - m, y1 - rail; cov = covered * Z
    def disc(cx, cy, r, c, line=None): d.ellipse((cx - r, cy - r, cx + r, cy + r), fill=c, outline=line, width=max(1, round(1.5 * S)))
    def text(x, y, t, px, c=(255, 255, 255), b=False, a="lm"): d.text((x, y), t, font=font(px * S, b), fill=c, anchor=a)
    if menu == 2:                                       # an app without a map: it starts below what is covered, and its own colour is above
        d.rounded_rectangle((mx0, my0, mx1, my1), 20 * S, fill=(24, 34, 30)); y = my0 + cov; text(mx0 + 24 * S, y + 32 * S, "Home", 21, b=True); text(mx0 + 112 * S, y + 32 * S, "Search", 21, (170, 178, 174)); text(mx0 + 208 * S, y + 32 * S, "Library", 21, (170, 178, 174))
        disc(mx1 - 42 * S, y + 32 * S, 24 * S, (44, 56, 50)); text(mx1 - 42 * S, y + 30 * S, "...", 22, a="mm"); a = min(190 * S, my1 - y - 130 * S); ay = y + 72 * S; d.rounded_rectangle((mx0 + 24 * S, ay, mx0 + 24 * S + a, ay + a), 12 * S, fill=(190, 84, 70)); d.ellipse((mx0 + 24 * S + a * .25, ay + a * .25, mx0 + 24 * S + a * .75, ay + a * .75), outline=(250, 220, 190), width=round(4 * S))
        tx = mx0 + 48 * S + a; text(tx, ay + 28 * S, "Song title", 32, b=True); text(tx, ay + 66 * S, "Artist", 22, (190, 198, 194)); d.rounded_rectangle((tx, ay + a - 8 * S, mx1 - 24 * S, ay + a - 3 * S), 2 * S, fill=(70, 84, 78)); d.rounded_rectangle((tx, ay + a - 8 * S, tx + (mx1 - tx) * .35, ay + a - 3 * S), 2 * S, fill="white")
        c, cy = (mx0 + mx1) / 2, (ay + a + my1) / 2 + 2 * S; disc(c, cy, 26 * S, (30, 215, 96)); [d.rectangle((c + k * S, cy - 10 * S, c + (k + 6) * S, cy + 10 * S), fill="black") for k in (-9, 3)]
        for k in (-1, 1): q = c + k * 96 * S; d.polygon([(q - k * 12 * S, cy - 13 * S), (q + k * 8 * S, cy), (q - k * 12 * S, cy + 13 * S)], fill="white"); d.rectangle((q + k * 11 * S - 2 * S, cy - 13 * S, q + k * 11 * S + 2 * S, cy + 13 * S), fill="white")
    elif menu:
        names = ["Maps", "Spotify", "Phone", "Messages", "Calendar", "Settings", "News", "Assistant"]; cols = max(3, int((mx1 - mx0) / (120 * S)))
        for i, n in enumerate(names):
            cx = mx0 + (i % cols + .5) * (mx1 - mx0) / cols; cy = my0 + cov + (60 + i // cols * 125) * S; disc(cx, cy, 32 * S, [(52, 120, 246), (30, 185, 84), (60, 200, 90), (80, 130, 240), (230, 90, 60), (120, 120, 130), (200, 60, 60), (90, 90, 220)][i]); text(cx, cy + 50 * S, n, 16, a="mm")
    else:
        mp = Image.new("RGB", im.size, (34, 44, 66)); e = ImageDraw.Draw(mp); r = random.Random(7); cx, cy = (mx0 + mx1) / 2, my0 + (my1 - my0) * .62
        P = lambda a, b: (cx + a * S, cy + b * S)
        for a, b in [(-420, -60), (-300, 130), (210, -190), (330, 60), (480, -40), (-120, -210), (90, 110)]: e.rectangle((*P(a, b), *P(a + 90, b + 60)), fill=(44, 56, 82))
        for g in range(-9, 10): e.line((*P(-900, g * 95 - 60), *P(900, g * 95 + 140)), fill=(66, 88, 126), width=round(7 * S)); e.line((*P(g * 120 - 80, -700), *P(g * 120 + 60, 700)), fill=(66, 88, 126), width=round(7 * S))
        e.line((*P(-900, 190), *P(-240, 60), *P(260, -40), *P(900, -300)), fill=(108, 136, 184), width=round(18 * S), joint="curve")
        e.line((*P(0, 0), *P(-9, -74), *P(260, -128), *P(330, -520)), fill=(64, 145, 255), width=round(11 * S), joint="curve")
        for a, b, t in [(-330, 20, "Via Roma"), (170, -66, "Via Provinciale"), (-260, -170, "Via Garibaldi"), (300, 120, "Piazza Mercato"), (430, -150, "Via Verdi"), (-470, -80, "Via Dante")]: e.text(P(a, b), t, font=font(15 * S, True), fill=(214, 222, 238), anchor="mm")
        e.polygon([P(0, -20), P(15, 16), P(0, 8), P(-15, 16)], fill=(90, 220, 230)); mask = Image.new("L", im.size, 0); ImageDraw.Draw(mask).rounded_rectangle((mx0, my0, mx1, my1), 20 * S, fill=255); im.paste(mp, (0, 0), mask)
        y = my0 + cov + 10 * S; w = min(300 * S, (mx1 - mx0) * .46); d.rounded_rectangle((mx0 + 10 * S, y, mx0 + 10 * S + w, y + 84 * S), 16 * S, fill=(16, 110, 90))
        d.line((mx0 + 40 * S, y + 60 * S, mx0 + 40 * S, y + 32 * S, mx0 + 62 * S, y + 32 * S), fill="white", width=round(6 * S)); d.polygon([(mx0 + 60 * S, y + 20 * S), (mx0 + 76 * S, y + 32 * S), (mx0 + 60 * S, y + 44 * S)], fill="white"); text(mx0 + 92 * S, y + 28 * S, "300 m", 25, b=True); text(mx0 + 92 * S, y + 58 * S, "Via Garibaldi", 19)
        for i, s in enumerate("+−"): disc(mx1 - 42 * S, my1 - (36 + 72 * i) * S, 30 * S, (20, 22, 28), (90, 96, 110)); text(mx1 - 42 * S, my1 - (38 + 72 * i) * S, s, 34, a="mm")
        for i in (0, 1): disc(mx1 - (42 + 74 * i) * S, my0 + cov + 42 * S, 30 * S, (20, 22, 28), (90, 96, 110)); (d.ellipse if i else d.rectangle)((mx1 - (52 + 74 * i) * S, my0 + cov + 32 * S, mx1 - (32 + 74 * i) * S, my0 + cov + 52 * S), outline="white", width=round(3 * S))
        d.rounded_rectangle((mx0 + 10 * S, my1 - 70 * S, mx0 + 220 * S, my1 - 10 * S), 16 * S, fill=(20, 22, 28)); text(mx0 + 26 * S, my1 - 50 * S, "12 min", 21, (120, 220, 150), True); text(mx0 + 26 * S, my1 - 26 * S, "8,4 km   14:32", 16, (200, 204, 212))
    ry = y1 - rail / 2; q = 11 * S; rx = x0 + 38 * S; d.rectangle((rx - q, ry - q, rx + q, ry + q), outline="white", width=round(2.5 * S)); d.line((rx, ry - q, rx, ry + q), fill="white", width=round(2.5 * S)); d.line((rx, ry, rx + q, ry), fill="white", width=round(2.5 * S)); d.rounded_rectangle((x0 + 88 * S, ry - 14 * S, x0 + 98 * S, ry + 5 * S), 5 * S, fill="white"); d.line((x0 + 93 * S, ry + 8 * S, x0 + 93 * S, ry + 15 * S), fill="white", width=round(3 * S))
    for i, c in enumerate([(232, 240, 250), (30, 185, 84), (60, 200, 90)]): cx = (x0 + x1) / 2 + (i - 1) * 64 * S; d.rounded_rectangle((cx - 24 * S, ry - 24 * S, cx + 24 * S, ry + 24 * S), 15 * S, fill=c); disc(cx, ry, 10 * S, (40, 90, 200) if not i else (255, 255, 255))
    text(x1 - 58 * S, ry + 11 * S, "14:20", 21, a="rm"); text(x1 - 76 * S, ry - 15 * S, "5G", 13, a="rm"); d.rectangle((x1 - 68 * S, ry - 22 * S, x1 - 60 * S, ry - 9 * S), fill="white"); d.rounded_rectangle((x1 - 46 * S, ry - 26 * S, x1 - 10 * S, ry + 26 * S), 16 * S, fill=(38, 40, 48)); d.line((x1 - 35 * S, ry - 4 * S, x1 - 28 * S, ry + 4 * S, x1 - 21 * S, ry - 4 * S), fill="white", width=round(3.5 * S)); return im.resize((W, H), Image.LANCZOS)


if __name__ == "__main__":
    import sys
    screen(1280, 720, (0, 0, 326, 326)).save("m_full.png"); screen(1280, 720, (0, 388, 326, 326)).crop((326, 0, 954, 332)).resize((748, 397), Image.LANCZOS).save("m_100.png"); screen(1280, 720, (0, 276, 221, 221)).crop((221, 0, 1059, 444)).resize((748, 397), Image.LANCZOS).save("m_75.png")
    a, b = Image.open("m_100.png"), Image.open("m_75.png"); o = Image.new("RGB", (748, 804), "white"); o.paste(a, (0, 0)); o.paste(b, (0, 407)); o.save("m_two.png")
