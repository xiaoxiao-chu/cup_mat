#!/usr/bin/env python3
"""Create a CUP1 F1/CFN1 16px font resource. Requires Pillow.

python tools/generate_font.py --font C:/Windows/Fonts/msyh.ttc --text 北京上海深圳广州 --out font.bin
Use --text-file for a larger UTF-8 character list. The renderer falls back to this font
for characters absent from its built-in UI vocabulary. A desktop font file is not copied.
"""
import argparse
from pathlib import Path
import struct
import zlib


def main():
    p = argparse.ArgumentParser(__doc__)
    p.add_argument("--font", required=True)
    p.add_argument("--text", default="")
    p.add_argument("--text-file", type=Path)
    p.add_argument("--out", type=Path, required=True)
    args = p.parse_args()
    from PIL import Image, ImageDraw, ImageFont
    text = args.text + (args.text_file.read_text(encoding="utf-8") if args.text_file else "")
    characters = sorted(set(text) - {"\n", "\r", "\t"}, key=ord)
    if not characters or len(characters) > 58000:
        p.error("Supply between 1 and 58000 unique characters")
    font = ImageFont.truetype(args.font, 15)
    payload = bytearray(b"CFN1" + struct.pack("<I", len(characters)))
    for c in characters:
        im = Image.new("L", (16, 16))
        ImageDraw.Draw(im).text((0, 0), c, font=font, fill=255, anchor="lt")
        rows = [sum(0x8000 >> x for x in range(16) if im.getpixel((x, y)) >= 100) for y in range(16)]
        payload += struct.pack("<I16H", ord(c), *rows)
    header = bytearray(128)
    struct.pack_into("<4sHHHHHBBIII", header, 0, b"CUP1", 1, 5, 61, 0, 0, 0, 0, 0, len(payload), zlib.crc32(payload))
    args.out.parent.mkdir(parents=True, exist_ok=True)
    args.out.write_bytes(header + payload)
    print(f"{len(characters)} glyphs, {128 + len(payload)} bytes")


if __name__ == "__main__":
    main()
