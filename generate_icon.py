#!/usr/bin/env python3
from PIL import Image, ImageDraw

def make_icon(out_path):
    base = Image.new("RGBA", (256, 256), (0, 0, 0, 0))
    d = ImageDraw.Draw(base)
    # Dark navy rounded card
    d.rounded_rectangle((12, 12, 244, 244), radius=48, fill=(20, 29, 47, 255), outline=(56, 189, 248, 255), width=6)
    # Outer diamond facet
    d.polygon([(128, 42), (210, 114), (128, 214), (46, 114)], fill=(14, 165, 233, 255))
    # Top bright facet
    d.polygon([(128, 42), (186, 114), (128, 134), (70, 114)], fill=(125, 211, 252, 255))
    # Inner highlight
    d.polygon([(128, 42), (156, 114), (128, 128), (100, 114)], fill=(224, 242, 254, 255))
    # Lower right shade
    d.polygon([(128, 134), (210, 114), (128, 214)], fill=(2, 132, 199, 255))
    base.save(out_path, format="ICO", sizes=[(16, 16), (32, 32), (48, 48), (64, 64), (256, 256)])

if __name__ == "__main__":
    import sys
    out = sys.argv[1] if len(sys.argv) > 1 else "src/app.ico"
    make_icon(out)
