#!/usr/bin/env python3
"""Dessine les images de l'écran de démarrage de Korin Linux (thème Plymouth « korin »).

    make-plymouth-theme.py SORTIE

Le losange de Korin et son nom, cinq icônes d'étape à la BeOS (noyau, écran, réseau,
son, bureau : des tuiles à l'accent de Korin avec un pictogramme blanc) et la barre de
progression. Dessiné en 4× puis réduit, pour des bords lisses. Couleurs : Onyx Noir
(fond 15171B, accent 3D86DA, texte ECEEF2 / A4AAB5)."""
import os
import shutil
import sys

from PIL import Image, ImageDraw, ImageFont

ACCENT = (0x3D, 0x86, 0xDA)
ACCENT_DARK = (0x24, 0x5D, 0xBA)
TEXT1 = (0xEC, 0xEE, 0xF2)
TEXT2 = (0xA4, 0xAA, 0xB5)
WHITE = (255, 255, 255, 255)
FONT_BOLD = "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf"
FONT = "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf"
S = 4  # suréchantillonnage


def canvas(w, h):
    return Image.new("RGBA", (w * S, h * S), (0, 0, 0, 0))


def done(img, w, h):
    return img.resize((w, h), Image.LANCZOS)


def tile(size=64):
    """Tuile arrondie à l'accent, plus claire en haut (dégradé vertical)."""
    img = canvas(size, size)
    grad = Image.new("RGBA", (size * S, size * S))
    gd = ImageDraw.Draw(grad)
    for y in range(size * S):
        t = y / (size * S)
        c = tuple(int(ACCENT[i] * (1 - t) + ACCENT_DARK[i] * t) for i in range(3))
        gd.line([(0, y), (size * S, y)], fill=c + (255,))
    mask = Image.new("L", (size * S, size * S), 0)
    ImageDraw.Draw(mask).rounded_rectangle([0, 0, size * S - 1, size * S - 1], radius=14 * S, fill=255)
    img.paste(grad, (0, 0), mask)
    # Reflet en haut, sur un calque mêlé à la tuile (ImageDraw remplacerait les pixels).
    gloss = canvas(size, size)
    ImageDraw.Draw(gloss).rounded_rectangle([2 * S, 2 * S, size * S - 2 * S, size * S // 2],
                                            radius=12 * S, fill=(255, 255, 255, 26))
    gloss.putalpha(Image.composite(gloss.split()[3], Image.new("L", gloss.size, 0), mask))
    img.alpha_composite(gloss)
    return img


def kernel(d):
    """Une puce : un carré et ses pattes."""
    d.rounded_rectangle([20 * S, 20 * S, 44 * S, 44 * S], radius=3 * S, outline=WHITE, width=3 * S)
    d.rectangle([27 * S, 27 * S, 37 * S, 37 * S], fill=WHITE)
    for k in range(3):
        p = (24 + k * 8) * S
        for a, b in (((p, 13 * S), (p, 20 * S)), ((p, 44 * S), (p, 51 * S)),
                     ((13 * S, p), (20 * S, p)), ((44 * S, p), (51 * S, p))):
            d.line([a, b], fill=WHITE, width=3 * S)


def screen(d):
    """Un écran sur son pied."""
    d.rounded_rectangle([13 * S, 16 * S, 51 * S, 42 * S], radius=3 * S, outline=WHITE, width=3 * S)
    d.line([(32 * S, 42 * S), (32 * S, 48 * S)], fill=WHITE, width=3 * S)
    d.line([(23 * S, 49 * S), (41 * S, 49 * S)], fill=WHITE, width=3 * S)


def network(d):
    """Les arcs du Wi-Fi."""
    cx, cy = 32 * S, 46 * S
    for r in (8, 16, 24):
        d.arc([cx - r * S, cy - r * S, cx + r * S, cy + r * S], start=225, end=315, fill=WHITE, width=4 * S)
    d.ellipse([cx - 3 * S, cy - 3 * S, cx + 3 * S, cy + 3 * S], fill=WHITE)


def sound(d):
    """Un haut-parleur et ses ondes."""
    d.polygon([(14 * S, 26 * S), (22 * S, 26 * S), (32 * S, 17 * S), (32 * S, 47 * S),
               (22 * S, 38 * S), (14 * S, 38 * S)], fill=WHITE)
    for r in (8, 15):
        d.arc([(32 - r) * S, (32 - r) * S, (32 + r) * S, (32 + r) * S], start=-45, end=45, fill=WHITE,
              width=3 * S)


def desktop(d):
    """Une fenêtre de Korin : barre de titre et ses boutons."""
    d.rounded_rectangle([12 * S, 15 * S, 52 * S, 49 * S], radius=4 * S, outline=WHITE, width=3 * S)
    d.line([(12 * S, 24 * S), (52 * S, 24 * S)], fill=WHITE, width=3 * S)
    for x in (40, 46):
        d.ellipse([(x - 2) * S, 18 * S, (x + 2) * S, 22 * S], fill=WHITE)
    d.rectangle([18 * S, 30 * S, 34 * S, 33 * S], fill=WHITE)
    d.rectangle([18 * S, 37 * S, 44 * S, 40 * S], fill=WHITE)


def logo():
    """Le losange de Korin au-dessus de « Korin Linux »."""
    w, h = 360, 190
    img = canvas(w, h)
    d = ImageDraw.Draw(img)
    cx, cy, r = w * S // 2, 52 * S, 46 * S
    d.polygon([(cx, cy - r), (cx + r, cy), (cx, cy + r), (cx - r, cy)], fill=ACCENT + (255,))
    shine = canvas(w, h)
    ImageDraw.Draw(shine).polygon([(cx, cy - r), (cx + r, cy), (cx, cy)], fill=(255, 255, 255, 40))
    img.alpha_composite(shine)
    f = ImageFont.truetype(FONT_BOLD, 34 * S)
    text = "Korin Linux"
    tw = d.textlength(text, font=f)
    d.text(((w * S - tw) / 2, 120 * S), text, font=f, fill=TEXT1 + (255,))
    return done(img, w, h)


def bar(color, w=320, h=6):
    img = canvas(w, h)
    ImageDraw.Draw(img).rounded_rectangle([0, 0, w * S - 1, h * S - 1], radius=h * S // 2, fill=color)
    return done(img, w, h)


def main():
    out = sys.argv[1]
    os.makedirs(out, exist_ok=True)
    logo().save(os.path.join(out, "logo.png"))
    for name, draw in (("kernel", kernel), ("screen", screen), ("network", network),
                       ("sound", sound), ("desktop", desktop)):
        img = tile()
        draw(ImageDraw.Draw(img))
        done(img, 64, 64).save(os.path.join(out, name + ".png"))
    bar((255, 255, 255, 38)).save(os.path.join(out, "bar-bg.png"))
    bar(ACCENT + (255,)).save(os.path.join(out, "bar.png"))
    here = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "data", "plymouth")
    for f in ("korin.plymouth", "korin.script"):
        shutil.copy(os.path.join(here, f), out)


if __name__ == "__main__":
    main()
