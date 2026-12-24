"""Draws the 18x18 'new message' badge shown on the adviser button and saves it as DDS."""
import sys
from PIL import Image, ImageDraw
sys.path.insert(0, __file__.rsplit("\\", 1)[0].rsplit("/", 1)[0])
from make_icon import write_dds_rgba  # noqa: E402

S = 8; W = H = 18
im = Image.new("RGBA", (W * S, H * S), (0, 0, 0, 0)); d = ImageDraw.Draw(im)
d.ellipse((1 * S, 1 * S, 17 * S, 17 * S), fill=(230, 170, 40, 255), outline=(60, 35, 0, 255), width=S)
d.rounded_rectangle((8 * S, 4 * S, 10 * S, 11 * S), radius=S, fill=(40, 20, 0, 255))
d.ellipse((8 * S, 12 * S, 10 * S, 14 * S), fill=(40, 20, 0, 255))
im = im.resize((W, H), Image.LANCZOS)
write_dds_rgba(im, sys.argv[1])
im.resize((W * 8, H * 8), Image.NEAREST).save(sys.argv[2])
