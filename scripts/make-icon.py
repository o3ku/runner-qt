#!/usr/bin/env python3
"""Regenerate app/icons/app-icon.png + app-icon.ico.

Boss feedback (v0.16.4): taskbar logo looked small -- chevrons now span
~76% of the width / ~52% of the height. Boss ruling (v0.16.10, mockup
variant B): drop the dark tile, transparent background, same size;
chevrons solid gradient deep amber -> #f59e0b (brand amber C, hue 36)
instead of alpha steps, which washed out on light backgrounds.
"""
from PIL import Image, ImageDraw

S = 1024  # supersample, downscale for antialiasing
CHEVRONS = [(180, 83, 9),     # #b45309 deep amber
            (217, 119, 6),    # #d97706
            (245, 158, 11)]   # #f59e0b brightest


def draw(size=S):
    im = Image.new("RGBA", (size, size), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    # Three chevrons: x span 12%..88%, y span 24%..76%.
    stroke = int(size * 0.115)
    top, mid, bot = size * 0.24, size * 0.50, size * 0.76
    # Each chevron: left x, tip x. Width per chevron 30%, step 23%.
    for i, rgb in enumerate(CHEVRONS):
        x0 = size * (0.12 + 0.23 * i)
        xt = x0 + size * 0.30
        col = rgb + (255,)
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
