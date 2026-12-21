#!/usr/bin/env python3
"""Regenerate app/icons/app-icon.png + app-icon.ico.

Boss feedback (v0.16.4): taskbar logo looked small -- the dark rounded
tile filled the canvas but the amber chevrons occupied only the middle
~45%, and on a dark taskbar the tile blends in, leaving a tiny mark.
Fix: chevrons span ~76% of the width / ~52% of the height, tile radius
shrunk so more of the canvas is artwork, brightest chevron lifted to
#f59e0b (brand amber C, hue 36) for dark-taskbar contrast.
"""
from PIL import Image, ImageDraw

S = 1024  # supersample, downscale for antialiasing
BG = (23, 18, 13, 255)        # near-black warm tile
AMBER = (245, 158, 11)        # #f59e0b


def draw(size=S):
    im = Image.new("RGBA", (size, size), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    d.rounded_rectangle([0, 0, size - 1, size - 1],
                        radius=int(size * 0.12), fill=BG)
    # Three chevrons: x span 12%..88%, y span 24%..76%.
    stroke = int(size * 0.115)
    top, mid, bot = size * 0.24, size * 0.50, size * 0.76
    # Each chevron: left x, tip x. Width per chevron 30%, step 23%.
    for i, alpha in enumerate((90, 165, 255)):
        x0 = size * (0.12 + 0.23 * i)
        xt = x0 + size * 0.30
        col = AMBER + (alpha,)
        d.line([(x0, top), (xt, mid), (x0, bot)], fill=col,
               width=stroke, joint="curve")
        for cx, cy in ((x0, top), (xt, mid), (x0, bot)):
            r = stroke / 2
            d.ellipse([cx - r, cy - r, cx + r, cy + r], fill=col)
    return im


def main():
    master = draw()
    master.resize((512, 512), Image.LANCZOS).save("app/icons/app-icon.png")
    sizes = [(16, 16), (24, 24), (32, 32), (48, 48),
             (64, 64), (128, 128), (256, 256)]
    master.resize((256, 256), Image.LANCZOS).save(
        "app/icons/app-icon.ico", sizes=sizes)
    print("wrote app/icons/app-icon.png + app-icon.ico", sizes)


if __name__ == "__main__":
    main()
