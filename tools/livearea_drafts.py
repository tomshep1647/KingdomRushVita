"""Draft LiveArea art for the shareable VPK: original shapes only (no game art, logo or characters).

Three variants, each in the three LiveArea sizes: icon0 128x128, bg0 840x500, startup 280x158.
Writes docs/livearea_drafts/<variant>_<part>.png and an overview sheet. Drawn at 4x and scaled down (smooth edges).
Usage: python tools/livearea_drafts.py   (needs Pillow)
"""
import math
import os
import random

from PIL import Image, ImageDraw, ImageFilter, ImageFont

SS = 4  # supersampling
OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'docs', 'livearea_drafts')

PALETTES = {
    # sky top, sky bottom, far hill, near hill, stone light, stone dark, banner, accent
    'sunset_keep': dict(sky0=(92, 62, 120), sky1=(246, 164, 84), far=(116, 120, 72), near=(86, 128, 52),
                        stone=(196, 184, 160), stone_d=(132, 118, 100), banner=(178, 42, 38), accent=(250, 214, 120),
                        sun=(255, 226, 150)),
    'day_banner': dict(sky0=(84, 156, 214), sky1=(196, 228, 240), far=(126, 170, 88), near=(92, 150, 60),
                       stone=(214, 206, 188), stone_d=(146, 136, 118), banner=(36, 72, 160), accent=(240, 196, 64),
                       sun=(255, 246, 214)),
    'night_watch': dict(sky0=(18, 22, 52), sky1=(58, 54, 104), far=(34, 48, 52), near=(28, 58, 40),
                        stone=(112, 112, 128), stone_d=(70, 70, 86), banner=(150, 36, 44), accent=(255, 190, 90),
                        sun=(236, 236, 214)),
}


def lerp(a, b, t):
    return tuple(int(a[i] + (b[i] - a[i]) * t) for i in range(3))


def gradient(w, h, c0, c1):
    im = Image.new('RGB', (w, h))
    d = ImageDraw.Draw(im)
    for y in range(h):
        d.line([(0, y), (w, y)], fill=lerp(c0, c1, y / max(1, h - 1)))
    return im


def hill(d, w, h, base, amp, phase, color, freq=1.0):
    pts = [(0, h)]
    for x in range(0, w + 1, max(1, w // 120)):
        y = base - amp * (0.6 * math.sin(freq * x / w * math.pi * 2 + phase) + 0.4 * math.sin(freq * x / w * math.pi * 5 + phase * 2))
        pts.append((x, y))
    pts.append((w, h))
    d.polygon(pts, fill=color)


def tower(d, cx, base, tw, th, p, night=False):
    """A round-ish stone tower: body, crenellations, door, window, banner on a pole."""
    x0, x1 = cx - tw / 2, cx + tw / 2
    top = base - th
    d.rectangle([x0, top, x1, base], fill=p['stone'])
    d.rectangle([cx + tw * 0.18, top, x1, base], fill=p['stone_d'])  # shaded side
    # stone courses
    rows = 7
    for i in range(1, rows):
        y = top + th * i / rows
        d.line([(x0, y), (x1, y)], fill=p['stone_d'], width=max(1, int(tw * 0.02)))
        off = (tw / 3) * (0.5 if i % 2 else 0)
        for k in range(3):
            x = x0 + off + k * tw / 3
            if x0 < x < x1:
                d.line([(x, y), (x, y - th / rows)], fill=p['stone_d'], width=max(1, int(tw * 0.015)))
    # crenellated parapet, a little wider than the body
    pw = tw * 1.2
    px0 = cx - pw / 2
    ph = th * 0.12
    d.rectangle([px0, top - ph, px0 + pw, top], fill=p['stone'])
    d.rectangle([cx + pw * 0.18, top - ph, px0 + pw, top], fill=p['stone_d'])
    n = 5
    mw = pw / (2 * n - 1)
    for i in range(n):
        mx = px0 + i * 2 * mw
        d.rectangle([mx, top - ph * 2, mx + mw, top - ph], fill=p['stone'] if mx < cx + pw * 0.18 else p['stone_d'])
    # door and window
    dw, dh = tw * 0.32, th * 0.26
    d.rectangle([cx - dw / 2, base - dh + dw / 2, cx + dw / 2, base], fill=(60, 40, 30))
    d.pieslice([cx - dw / 2, base - dh, cx + dw / 2, base - dh + dw], 180, 360, fill=(60, 40, 30))
    ww, wh = tw * 0.14, th * 0.16
    wy = top + th * 0.3
    wfill = p['accent'] if night else (50, 40, 40)
    d.rectangle([cx - ww / 2, wy, cx + ww / 2, wy + wh], fill=wfill)
    # banner on a pole
    pole_x = cx - pw * 0.25
    pole_top = top - ph * 2 - th * 0.35
    d.line([(pole_x, top - ph * 2), (pole_x, pole_top)], fill=(70, 50, 40), width=max(2, int(tw * 0.04)))
    bw, bh = th * 0.32, th * 0.16
    wave = [(pole_x, pole_top), (pole_x + bw * 0.5, pole_top + bh * 0.12), (pole_x + bw, pole_top),
            (pole_x + bw * 0.82, pole_top + bh * 0.5), (pole_x + bw, pole_top + bh),
            (pole_x + bw * 0.5, pole_top + bh * 1.1), (pole_x, pole_top + bh)]
    d.polygon(wave, fill=p['banner'])
    d.ellipse([pole_x - tw * 0.04, pole_top - tw * 0.04, pole_x + tw * 0.04, pole_top + tw * 0.04], fill=p['accent'])


def shield(d, cx, cy, s, p):
    """A heater shield with a small tower emblem."""
    w, h = s, s * 1.2
    pts = [(cx - w / 2, cy - h / 2), (cx + w / 2, cy - h / 2), (cx + w / 2, cy),
           (cx, cy + h / 2), (cx - w / 2, cy)]
    rim = s * 0.06
    d.polygon([(x + (0 if x == cx else (rim if x < cx else -rim)) * 0, y) for x, y in pts], fill=p['accent'])
    inner = [(cx - w / 2 + rim, cy - h / 2 + rim), (cx + w / 2 - rim, cy - h / 2 + rim), (cx + w / 2 - rim, cy - rim * 0.3),
             (cx, cy + h / 2 - rim * 1.6), (cx - w / 2 + rim, cy - rim * 0.3)]
    d.polygon(inner, fill=p['banner'])
    # emblem: small crenellated tower in the accent colour
    tw, th = w * 0.3, h * 0.36
    x0, y0 = cx - tw / 2, cy - th * 0.55
    d.rectangle([x0, y0, x0 + tw, y0 + th], fill=p['accent'])
    m = tw / 5
    for i in range(3):
        d.rectangle([x0 + i * 2 * m, y0 - m, x0 + i * 2 * m + m, y0], fill=p['accent'])
    d.rectangle([cx - m * 0.6, y0 + th - m * 1.6, cx + m * 0.6, y0 + th], fill=p['banner'])


def stars(d, w, h, n, seed, color):
    rnd = random.Random(seed)
    for _ in range(n):
        x, y = rnd.random() * w, rnd.random() * h * 0.55
        r = rnd.choice([1, 1, 1.5, 2]) * SS / 2
        d.ellipse([x - r, y - r, x + r, y + r], fill=color)


def birds(d, w, h, n, seed, color):
    rnd = random.Random(seed)
    for _ in range(n):
        x, y, s = rnd.random() * w * 0.8 + w * 0.1, rnd.random() * h * 0.3 + h * 0.08, (rnd.random() * 6 + 6) * SS
        d.line([(x - s, y - s * 0.4), (x, y), (x + s, y - s * 0.4)], fill=color, width=max(1, SS))


def scene(w, h, name, focus=0.5, tower_scale=1.0, with_shield=False, sun_x=None, with_path=True):
    p = PALETTES[name]
    W, H = w * SS, h * SS
    im = gradient(W, H, p['sky0'], p['sky1'])
    d = ImageDraw.Draw(im)
    night = name == 'night_watch'
    if night:
        stars(d, W, H, int(w * h / 900) + 10, 7, (230, 230, 210))
    # sun or moon
    sr = min(W, H) * 0.12
    sx, sy = W * (sun_x if sun_x is not None else (0.78 if focus < 0.6 else 0.22)), H * 0.3
    if night:
        d.ellipse([sx - sr, sy - sr, sx + sr, sy + sr], fill=p['sun'])
        d.ellipse([sx - sr * 0.55, sy - sr * 1.05, sx + sr * 1.3, sy + sr * 0.7], fill=lerp(p['sky0'], p['sky1'], sy / H))
    else:
        glow = Image.new('RGB', (W, H), (0, 0, 0))
        gd = ImageDraw.Draw(glow)
        gd.ellipse([sx - sr * 2.2, sy - sr * 2.2, sx + sr * 2.2, sy + sr * 2.2], fill=tuple(c // 3 for c in p['sun']))
        glow = glow.filter(ImageFilter.GaussianBlur(sr))
        im = Image.composite(im, im, Image.new('L', (W, H), 255))
        im = Image.blend(im, Image.eval(Image.merge('RGB', [ImageChops_add(a, b) for a, b in zip(im.split(), glow.split())]), lambda v: v), 1.0)
        d = ImageDraw.Draw(im)
        d.ellipse([sx - sr, sy - sr, sx + sr, sy + sr], fill=p['sun'])
        birds(d, W, H, 4, 3, lerp(p['sky0'], (40, 30, 40), 0.6))
    # hills: far then near; the tower stands on the near one
    hill(d, W, H, H * 0.66, H * 0.05, 0.7, p['far'], 1.3)
    base = H * 0.80
    hill(d, W, H, base, H * 0.06, 2.2, p['near'], 0.8)
    th = H * 0.42 * tower_scale
    tw = th * 0.38
    cx = W * focus
    # a mound under the tower
    d.ellipse([cx - tw * 1.6, base - th * 0.08 - H * 0.04, cx + tw * 1.6, base + th * 0.1], fill=p['near'])
    tower(d, cx, base - H * 0.02, tw, th, p, night)
    if night:  # warm light from the window and two torches
        for tx in (cx - tw * 0.9, cx + tw * 0.9):
            ty = base - H * 0.03
            d.line([(tx, ty), (tx, ty - th * 0.16)], fill=(70, 50, 40), width=max(2, int(tw * 0.05)))
            r = tw * 0.09
            d.ellipse([tx - r, ty - th * 0.16 - r * 1.6, tx + r, ty - th * 0.16 + r * 0.4], fill=p['accent'])
    if with_shield:
        shield(d, W * (0.2 if focus > 0.5 else 0.8), H * 0.56, min(W, H) * 0.22, p)
    # a path winding to the tower
    if with_path:   # one polygon (smooth edges), widening towards the viewer
        path = (210, 186, 140) if not night else (92, 86, 80)
        left, right = [], []
        n = 40
        for i in range(n + 1):
            t = i / n
            x = cx + (W * 0.15 - cx) * t + math.sin(t * 6) * W * 0.03
            y = base - H * 0.02 + (H * 1.02 - base) * t
            half = tw * (0.18 + 0.7 * t)
            left.append((x - half, y))
            right.append((x + half, y))
        d.polygon(left + right[::-1], fill=path)
        tower(d, cx, base - H * 0.02, tw, th, p, night)   # the tower stays in front of the path's far end
    return im.resize((w, h), Image.LANCZOS)


def ImageChops_add(a, b):
    from PIL import ImageChops
    return ImageChops.add(a, b)


def icon(name):
    p = PALETTES[name]
    im = scene(128, 128, name, focus=0.42, tower_scale=1.2, sun_x=0.8, with_path=False)
    # rounded border in the accent colour
    big = Image.new('RGBA', (128 * SS, 128 * SS), (0, 0, 0, 0))
    bd = ImageDraw.Draw(big)
    bd.rounded_rectangle([SS * 2, SS * 2, 128 * SS - SS * 3, 128 * SS - SS * 3], radius=18 * SS, outline=p['accent'] + (255,), width=4 * SS)
    border = big.resize((128, 128), Image.LANCZOS)
    im = im.convert('RGBA')
    im.alpha_composite(border)
    return im.convert('RGB')


def startup(name):
    p = PALETTES[name]
    im = scene(280, 158, name, focus=0.72, tower_scale=1.1, sun_x=0.9)
    d = ImageDraw.Draw(im)
    try:
        font = ImageFont.truetype('georgiab.ttf', 30)
    except OSError:
        font = ImageFont.load_default()
    text = 'START'
    tb = d.textbbox((0, 0), text, font=font)
    tx, ty = 26, 158 / 2 - (tb[3] - tb[1]) / 2 - 6
    pad = 10
    d.rounded_rectangle([tx - pad, ty - pad + tb[1], tx + tb[2] - tb[0] + pad, ty + tb[3] + pad], radius=8,
                        fill=(40, 28, 24), outline=p['accent'], width=2)
    d.text((tx - tb[0], ty), text, font=font, fill=p['accent'])
    return im


def main():
    os.makedirs(OUT, exist_ok=True)
    sheet = Image.new('RGB', (840 + 40 + 280, 3 * (500 + 30) + 10), (24, 24, 28))
    sd = ImageDraw.Draw(sheet)
    for i, name in enumerate(PALETTES):
        bg = scene(840, 500, name, focus=0.62, with_shield=(name == 'day_banner'))
        ic = icon(name)
        st = startup(name)
        bg.save(os.path.join(OUT, f'{name}_bg0.png'))
        ic.save(os.path.join(OUT, f'{name}_icon0.png'))
        st.save(os.path.join(OUT, f'{name}_startup.png'))
        y = 10 + i * 530
        sheet.paste(bg, (10, y + 20))
        sheet.paste(st, (870, y + 20))
        sheet.paste(ic, (870, y + 200))
        sd.text((10, y + 2), f'{chr(65 + i)}: {name.replace("_", " ")}  (bg0 840x500, startup 280x158, icon0 128x128)', fill=(230, 230, 230))
    sheet.save(os.path.join(OUT, 'overview.png'))
    print('wrote', os.path.abspath(OUT))


if __name__ == '__main__':
    main()
