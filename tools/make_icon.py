#!/usr/bin/env python3
"""Generate 2x supersampled 300x300 RGBA icon for Aether Deck on TRIMUI Brick MainUI."""
import math
from pathlib import Path
from PIL import Image, ImageDraw, ImageFilter

S = 2
W = H = 300 * S
OUT = Path(__file__).resolve().parents[1] / "bundle" / "icon.png"

img = Image.new("RGBA", (W, H), (0, 0, 0, 0))
pad = 14 * S
rad = 58 * S

bg = Image.new("RGBA", (W, H), (0, 0, 0, 0))
bdraw = ImageDraw.Draw(bg)
for y in range(pad, H - pad):
    t = (y - pad) / (H - 2 * pad)
    r = int(8 + 10 * t)
    g = int(14 + 16 * t)
    b = int(28 + 26 * t)
    bdraw.line([(pad, y), (W - pad, y)], fill=(r, g, b, 255))

mask = Image.new("L", (W, H), 0)
ImageDraw.Draw(mask).rounded_rectangle([pad, pad, W - pad, H - pad], radius=rad, fill=255)
img.paste(bg, (0, 0), mask)

glow = Image.new("RGBA", (W, H), (0, 0, 0, 0))
gdraw = ImageDraw.Draw(glow)
gdraw.ellipse([58 * S, 52 * S, 242 * S, 236 * S], fill=(56, 242, 214, 125))
gdraw.ellipse([90 * S, 96 * S, 254 * S, 260 * S], fill=(96, 165, 250, 95))
glow = glow.filter(ImageFilter.GaussianBlur(28 * S))
img = Image.alpha_composite(img, Image.composite(glow, Image.new("RGBA", (W, H), (0, 0, 0, 0)), mask))

draw = ImageDraw.Draw(img)
draw.rounded_rectangle([pad + 2 * S, pad + 2 * S, W - pad - 2 * S, H - pad - 2 * S],
                       radius=rad - 2 * S, outline=(56, 242, 214, 210), width=4 * S)

cx, cy = 150 * S, 144 * S
draw.arc([cx - 94 * S, cy - 94 * S, cx + 94 * S, cy + 94 * S], start=210, end=340, fill=(56, 242, 214, 245), width=6 * S)
draw.arc([cx - 94 * S, cy - 94 * S, cx + 94 * S, cy + 94 * S], start=30, end=155, fill=(96, 165, 250, 235), width=6 * S)
draw.ellipse([cx - 72 * S, cy - 72 * S, cx + 72 * S, cy + 72 * S], outline=(148, 197, 255, 115), width=2 * S)

verts = [
    (-0.5257,  0.8507,  0.0), ( 0.5257,  0.8507,  0.0),
    (-0.5257, -0.8507,  0.0), ( 0.5257, -0.8507,  0.0),
    ( 0.0, -0.5257,  0.8507), ( 0.0,  0.5257,  0.8507),
    ( 0.0, -0.5257, -0.8507), ( 0.0,  0.5257, -0.8507),
    ( 0.8507,  0.0, -0.5257), ( 0.8507,  0.0,  0.5257),
    (-0.8507,  0.0, -0.5257), (-0.8507,  0.0,  0.5257),
]
edges = [
    (0,1),(0,5),(0,7),(0,10),(0,11),(1,5),(1,7),(1,8),(1,9),
    (2,3),(2,4),(2,6),(2,10),(2,11),(3,4),(3,6),(3,8),(3,9),
    (4,5),(4,9),(4,11),(5,9),(5,11),(6,7),(6,8),(6,10),
    (7,8),(7,10),(8,9),(10,11)
]
ay, ax = 0.52, 0.34
proj = []
for vx, vy, vz in verts:
    rx = vx * math.cos(ay) + vz * math.sin(ay)
    rz = -vx * math.sin(ay) + vz * math.cos(ay)
    ry = vy * math.cos(ax) - rz * math.sin(ax)
    fz = vy * math.sin(ax) + rz * math.cos(ax)
    p = 3.2 / (3.2 - fz)
    proj.append((cx + rx * 62 * S * p, cy + ry * 62 * S * p, fz))

for a, b in edges:
    x1, y1, z1 = proj[a]
    x2, y2, z2 = proj[b]
    d = max(0.25, min(1.0, (z1 + z2) * 0.25 + 0.55))
    col = (int(56 + 40 * (1 - d)), int(185 + 57 * d), int(250 - 30 * d), int(245 * d))
    draw.line([(x1, y1), (x2, y2)], fill=col, width=(3 if d > 0.6 else 2) * S)

for px, py, z in proj:
    d = max(0.3, min(1.0, z * 0.5 + 0.55))
    r = (3.5 + 2.5 * d) * S
    draw.ellipse([px - r, py - r, px + r, py + r], fill=(241, 248, 255, int(255 * d)))

draw.ellipse([cx - 17 * S, cy - 17 * S, cx + 17 * S, cy + 17 * S],
             fill=(56, 242, 214, 95), outline=(56, 242, 214, 255), width=3 * S)
draw.ellipse([cx - 6 * S, cy - 6 * S, cx + 6 * S, cy + 6 * S], fill=(255, 255, 255, 255))

draw.rounded_rectangle([72 * S, 248 * S, 138 * S, 258 * S], radius=5 * S, fill=(56, 242, 214, 235))
draw.rounded_rectangle([148 * S, 248 * S, 192 * S, 258 * S], radius=5 * S, fill=(96, 165, 250, 225))
draw.rounded_rectangle([202 * S, 248 * S, 228 * S, 258 * S], radius=5 * S, fill=(251, 191, 36, 225))

out_img = img.resize((300, 300), Image.Resampling.LANCZOS)
OUT.parent.mkdir(parents=True, exist_ok=True)
out_img.save(OUT)
print(f"Saved supersampled {OUT} ({out_img.size})")
