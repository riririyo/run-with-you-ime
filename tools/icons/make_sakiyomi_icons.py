#!/usr/bin/env python3
# Copyright 2026 sakiyomi contributors (BSD-3-Clause, same terms as Mozc).
"""Generates the sakiyomi Windows icons from the design in sakiyomi_icon.svg.

  python3 tools/icons/make_sakiyomi_icons.py     (from the repository root)

Needs Pillow and a CJK font (Noto Sans CJK JP Bold) for the input-mode icons.
Writes src/data/images/win/*.ico and src/data/images/product_icon_32bpp-128.png.
ICO files use 32-bit BMP entries (PNG only for 256), which every Windows
resource compiler accepts. 16 / 20 px are drawn on the pixel grid (a 2 px
cursor and a 2 px ghost bar) so that they stay crisp; larger sizes are the SVG
shapes, supersampled.
"""
import io
import os
import struct

from PIL import Image, ImageDraw, ImageFont

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..")
OUT = os.path.join(ROOT, "src", "data", "images", "win")
BLUE = (0x2F, 0x5B, 0xEA)
GRAY = (0x6B, 0x72, 0x80)
LIGHT_GRAY = (0xB4, 0xB9, 0xC4)
SS = 8  # supersampling
FONT = "/usr/share/fonts/opentype/noto/NotoSansCJK-Bold.ttc"
SIZES = [16, 20, 24, 32, 40, 48, 64, 256]


def blend_pixel(img, x, y, rgb, alpha):
  r, g, b, a = img.getpixel((x, y))
  na = alpha + a / 255.0 * (1 - alpha)
  if na <= 0:
    return
  def mix(c, d):
    return int(round((c * alpha + d * (a / 255.0) * (1 - alpha)) / na))
  img.putpixel((x, y), (mix(rgb[0], r), mix(rgb[1], g), mix(rgb[2], b),
                        int(round(na * 255))))


def rounded_square(size, color):
  """Blue rounded square, full bleed at small sizes, 2/64 inset otherwise."""
  big = size * SS
  inset = 0 if size <= 20 else 2.0 * size / 64
  radius = (3 if size == 16 else 4 if size == 20 else 14 * size / 64)
  img = Image.new("RGBA", (big, big), (0, 0, 0, 0))
  d = ImageDraw.Draw(img)
  d.rounded_rectangle([inset * SS, inset * SS, big - 1 - inset * SS,
                       big - 1 - inset * SS], radius=radius * SS,
                      fill=color + (255,))
  return img.resize((size, size), Image.LANCZOS)


def product(size, mono=None):
  """The product icon. mono: None (blue square) or an RGB for a silhouette."""
  if size in (16, 20):
    img = rounded_square(size, BLUE) if mono is None else Image.new(
        "RGBA", (size, size), (0, 0, 0, 0))
    fg = (255, 255, 255) if mono is None else mono
    if size == 16:
      cx, cy0, cy1, cw = 4, 4, 12, 2
      gx0, gx1, gy0, gy1 = 7, 12, 7, 9
    else:
      cx, cy0, cy1, cw = 5, 5, 15, 2
      gx0, gx1, gy0, gy1 = 9, 15, 9, 11
    for y in range(cy0, cy1):
      for x in range(cx, cx + cw):
        blend_pixel(img, x, y, fg, 1.0)
    for y in range(gy0, gy1):
      for x in range(gx0, gx1):
        blend_pixel(img, x, y, fg, 0.55 if mono is not None else 0.45)
    return img
  big = size * SS
  k = big / 64.0
  img = rounded_square(size, BLUE).resize((big, big), Image.LANCZOS) \
      if mono is None else Image.new("RGBA", (big, big), (0, 0, 0, 0))
  fg = (255, 255, 255) if mono is None else mono
  cur = Image.new("RGBA", (big, big), (0, 0, 0, 0))
  d = ImageDraw.Draw(cur)
  d.rounded_rectangle([16 * k, 16 * k, 22 * k - 1, 48 * k - 1],
                      radius=3 * k, fill=fg + (255,))
  ghost = Image.new("RGBA", (big, big), (0, 0, 0, 0))
  d = ImageDraw.Draw(ghost)
  d.rounded_rectangle([27 * k, 27 * k, 49 * k - 1, 37 * k - 1], radius=5 * k,
                      fill=fg + (int(255 * (0.55 if mono is not None else 0.45)),))
  img = Image.alpha_composite(img, ghost)
  img = Image.alpha_composite(img, cur)
  return img.resize((size, size), Image.LANCZOS)


def mode(size, text, color, scale=0.66):
  img = rounded_square(size, color)
  big = size * SS
  layer = Image.new("RGBA", (big, big), (0, 0, 0, 0))
  d = ImageDraw.Draw(layer)
  font = ImageFont.truetype(FONT, int(big * scale), index=0)
  box = d.textbbox((0, 0), text, font=font)
  w, h = box[2] - box[0], box[3] - box[1]
  d.text(((big - w) / 2 - box[0], (big - h) / 2 - box[1]), text, font=font,
         fill=(255, 255, 255, 255))
  layer = layer.resize((size, size), Image.LANCZOS)
  return Image.alpha_composite(img, layer)


def ico_bytes(images):
  """images: list of RGBA PIL images (square). BMP entries, PNG for 256."""
  entries = []
  for im in images:
    w = im.size[0]
    if w >= 256:
      buf = io.BytesIO()
      im.save(buf, "PNG")
      data = buf.getvalue()
    else:
      px = im.convert("RGBA")
      rows = []
      for y in range(w - 1, -1, -1):
        row = b"".join(struct.pack("BBBB", b, g, r, a) for r, g, b, a in
                       (px.getpixel((x, y)) for x in range(w)))
        rows.append(row)
      mask_row = ((w + 31) // 32) * 4
      mask = b"\x00" * (mask_row * w)  # alpha channel carries transparency
      header = struct.pack("<IiiHHIIiiII", 40, w, w * 2, 1, 32, 0,
                           w * w * 4, 0, 0, 0, 0)
      data = header + b"".join(rows) + mask
    entries.append((w, data))
  out = struct.pack("<HHH", 0, 1, len(entries))
  offset = 6 + 16 * len(entries)
  body = b""
  for w, data in entries:
    out += struct.pack("<BBBBHHII", w if w < 256 else 0, w if w < 256 else 0,
                       0, 0, 1, 32, len(data), offset + len(body))
    body += data
  return out + body


def write_ico(name, make, sizes=SIZES):
  with open(os.path.join(OUT, name), "wb") as f:
    f.write(ico_bytes([make(s) for s in sizes]))


def main():
  write_ico("product_icon.ico", product)
  write_ico("product_icon_langbar.ico", product)
  write_ico("product_icon_langbar_simple_black.ico",
            lambda s: product(s, (0, 0, 0)))
  write_ico("product_icon_langbar_simple_white.ico",
            lambda s: product(s, (255, 255, 255)))
  write_ico("product_icon_langbar_simple_high_contrast.ico",
            lambda s: product(s, (255, 255, 255)))
  # Tool windows (settings, dictionary tool, word register): the product icon.
  for n in ("tools_icon", "tools_properties", "tools_dictionary"):
    write_ico(n + "_a.ico", product)
    write_ico(n + ".ico", product, [16])
  # Input-mode icons: a white letter on the same square; gray for direct input.
  modes = {
      "ms_hiragana": ("あ", BLUE),
      "ms_katakana": ("ア", BLUE),
      "ms_katakana_half": ("ｱ", BLUE),
      "ms_alpha": ("Ａ", BLUE),
      "ms_alpha_half": ("A", BLUE),
      "ms_direct_input": ("A", GRAY),
      "ms_disabled": ("A", LIGHT_GRAY),
  }
  for n, (text, color) in modes.items():
    write_ico(n + "_a.ico", lambda s, t=text, c=color: mode(s, t, c))
    write_ico(n + ".ico", lambda s, t=text, c=color: mode(s, t, c), [16])
  product(128).save(os.path.join(ROOT, "src", "data", "images",
                                 "product_icon_32bpp-128.png"))


if __name__ == "__main__":
  main()
