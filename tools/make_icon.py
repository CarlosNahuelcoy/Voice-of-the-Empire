"""Dibuja el icono del consejero (54x34, mismo estilo que el icono del chat vanilla) y lo guarda como DDS."""
import math, struct, sys
from PIL import Image, ImageDraw

def write_dds_rgba(im, path):
    im = im.convert("RGBA"); w, h = im.size
    hdr = struct.pack("<4sIIIIIII44sII4sIIIIIIIIII", b"DDS ", 124, 0x1|0x2|0x4|0x1000|0x8, h, w, w*4, 0, 1,
                      b"\0"*44, 32, 0x41, b"\0\0\0\0", 32, 0x00FF0000, 0x0000FF00, 0x000000FF, 0xFF000000,
                      0x1000, 0, 0, 0, 0)
    px = bytearray()
    for r, g, b, a in im.getdata(): px += bytes((b, g, r, a))
    open(path, "wb").write(hdr + bytes(px))

def main():
    S = 4; W, H = 54, 34
    im = Image.new("RGBA", (W*S, H*S), (0, 0, 0, 0)); d = ImageDraw.Draw(im)
    col = (75, 160, 140, 255); lw = 2*S
    ox = 14*S  # el glifo vanilla ocupa ~x 14..40
    # cabeza
    d.ellipse((ox+8*S, 6*S, ox+18*S, 16*S), outline=col, width=lw)
    # hombros
    d.arc((ox+2*S, 17*S, ox+24*S, 39*S), 180, 360, fill=col, width=lw)
    # estrella pequeña (insignia)
    cx, cy, r = ox+23*S, 7*S, 3.2*S
    pts = []
    for i in range(10):
        ang = -math.pi/2 + i*math.pi/5; rr = r if i % 2 == 0 else r*0.45
        pts.append((cx + rr*math.cos(ang), cy + rr*math.sin(ang)))
    d.polygon(pts, fill=col)
    im = im.resize((W, H), Image.LANCZOS)
    write_dds_rgba(im, sys.argv[1])
    im.resize((W*4, H*4), Image.NEAREST).save(sys.argv[2])


if __name__ == "__main__":
    main()
