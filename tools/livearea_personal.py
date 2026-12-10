"""livearea_personal.py GAME_DIR OUT_DIR: LiveArea art for the OWNER'S OWN VPK, made from the owner's own copy of the
game (build/game): icon0 from the game's icon, bg and startup from the menu background and logo, pic0 boot splash.
The outputs are game art: they stay in build/ (git-ignored), go only into the owner's personal VPK (make vita-personal),
and are never committed, uploaded or put in the shared tester VPK (that one uses docs/livearea_drafts or nothing).
LiveArea needs 8-bit palette PNGs: everything is quantised to 256 colours.  Needs Pillow."""
import os, sys
from PIL import Image

game, out = sys.argv[1], sys.argv[2]
A = os.path.join(game, '_assets', 'kr1-desktop')
icon = Image.open(os.path.join(A, 'icons', 'icon256.png')).convert('RGBA')
atlas = Image.open(os.path.join(A, 'images', 'fullhd', 'screen_slots-1.png')).convert('RGBA')
# the menu background: the panel at the top-left of the atlas (inset a little from its edges)
bg_full = atlas.crop((6, 6, 1918, 1076))
# The logo: the menu's hanging sign, settled frame, top-left of screen_slots-2 (the one in screen_slots-1 is an early
# frame of its drop-in animation with the top cut off). Cut below the chains so only the sign remains.
LOGO_TOP = int(os.environ.get('LOGO_TOP', '125'))
atlas2 = Image.open(os.path.join(A, 'images', 'fullhd', 'screen_slots-2.png')).convert('RGBA')
logo_area = atlas2.crop((0, LOGO_TOP, 580, 512))
logo = logo_area.crop(logo_area.getbbox())


def cover(img, w, h, focus_x=0.5, focus_y=0.5):
    s = max(w / img.width, h / img.height)
    r = img.resize((round(img.width * s), round(img.height * s)), Image.LANCZOS)
    x = int((r.width - w) * focus_x); y = int((r.height - h) * focus_y)
    return r.crop((x, y, x + w, y + h))


def with_logo(bg, logo_h, cx, cy):
    s = logo_h / logo.height
    lg = logo.resize((round(logo.width * s), logo_h), Image.LANCZOS)
    bg = bg.copy()
    bg.alpha_composite(lg, (int(cx - lg.width / 2), int(cy - lg.height / 2)))
    return bg


def save_pal(img, name, keep_alpha=False):
    p = os.path.join(out, name)
    os.makedirs(os.path.dirname(p), exist_ok=True)
    if keep_alpha:
        img.quantize(256, method=Image.FASTOCTREE).save(p, optimize=True)
    else:
        img.convert('RGB').quantize(256, method=Image.MEDIANCUT, dither=Image.FLOYDSTEINBERG).save(p, optimize=True)
    print(p, img.size)


def fit_logo(bg, max_w, max_h, cx, cy):
    s = min(max_w / logo.width, max_h / logo.height)
    return with_logo(bg, round(logo.height * s), cx, cy)


def icon_round():
    """Home-screen bubble (the system masks icon0 to a circle): the backdrop's sky and castle, darkened a little at
    the rim, with the logo across the middle sized to the circle's inner chord so no letter is cut."""
    base = cover(bg_full.crop((0, 0, 1100, 1070)), 128, 128, 0.3, 0.35)
    im = fit_logo(base, 112, 84, 64, 66)
    return im


os.makedirs(out, exist_ok=True)
save_pal(icon_round(), 'sce_sys/icon0.png')
save_pal(with_logo(cover(bg_full, 840, 500, 0.45, 0.5), 190, 420, 120), 'sce_sys/livearea/contents/bg.png')
# The gate (start button) shows startup.png inside a rounded frame that covers its outer few pixels: keep the logo
# inside a ~14 px safe margin so no letter touches the frame.
save_pal(fit_logo(cover(bg_full, 280, 158, 0.5, 0.45), 236, 120, 140, 80), 'sce_sys/livearea/contents/startup.png')
save_pal(with_logo(cover(bg_full, 960, 544), 230, 480, 150), 'sce_sys/pic0.png')
with open(os.path.join(out, 'sce_sys/livearea/contents/template.xml'), 'w') as f:
    f.write('<?xml version="1.0" encoding="utf-8"?>\n<livearea style="psmobile" format-ver="01.00" content-rev="3">\n'
            '  <livearea-background>\n    <image>bg.png</image>\n  </livearea-background>\n'
            '  <gate>\n    <startup-image>startup.png</startup-image>\n  </gate>\n</livearea>\n')
