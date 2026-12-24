"""Draws the cover of the mod: thumbnail.png (Workshop and launcher) and a wide banner (Nexus).
The robot is one of the game's own portraits, drawn
large with portrait_render.py. Usage: python make_cover.py <robot.png> <thumbnail.png> <banner.png>"""
import math, random, sys
from PIL import Image, ImageChops, ImageDraw, ImageFilter, ImageFont
GOLD, TEAL, F = (230, 192, 99), (95, 208, 194), 'C:/Windows/Fonts/'

def glow(size, xy, r, colour, power):
    m = Image.new('L', (size[0] // 8, size[1] // 8), 0); x, y, r = xy[0] / 8, xy[1] / 8, r / 8
    ImageDraw.Draw(m).ellipse((x - r, y - r, x + r, y + r), fill=power)
    m = m.filter(ImageFilter.GaussianBlur(r * .55)).resize(size, Image.BICUBIC)
    return Image.composite(Image.new('RGB', size, colour), Image.new('RGB', size), m)

def sky(size, c, r):
    rnd = random.Random(7); im = Image.new('RGB', size, (4, 10, 15))
    for xy, k, col, p in ((c, 1.9, (16, 84, 88), 210), ((size[0] * .9, size[1] * .1), 1.5, (52, 34, 86), 150), ((size[0] * .08, size[1] * .92), 1.3, (92, 58, 22), 120)):
        im = ImageChops.add(im, glow(size, xy, r * k, col, p))
    d = ImageDraw.Draw(im)
    for _ in range(size[0] * size[1] // 9000):
        x, y, s, v = rnd.random() * size[0], rnd.random() * size[1], rnd.choice((1, 1, 1.6, 2.6)), rnd.randint(90, 255)
        d.ellipse((x - s, y - s, x + s, y + s), fill=(int(v * .85), int(v * .95), v))
    return im

def robot(im, src, c, h, fade):
    """The adviser: its picture at height h centred on c, lit from behind, with the eye glowing. fade: where it sinks into the dark."""
    r = Image.open(src).convert('RGBA'); k = h / r.height; r = r.resize((int(r.width * k), int(h)), Image.LANCZOS)
    x, y = int(c[0] - r.width / 2), int(c[1] - h / 2); eye = (x + r.width * .699, y + h * .607)
    im = ImageChops.add(im, glow(im.size, (c[0], c[1] + h * .02), h * .46, (20, 74, 84), 235))
    rgb, al = r.convert('RGB'), r.getchannel('A'); rgb = rgb.point(lambda v: int(min(255, 255 * (v / 255) ** .78 * 1.10)))
    whole = Image.new('L', im.size, 0); whole.paste(al, (x, y))
    rim = ImageChops.subtract(whole, ImageChops.offset(whole.filter(ImageFilter.GaussianBlur(h * .004)), int(-h * .004), int(h * .008))).filter(ImageFilter.GaussianBlur(h * .0012))
    rim.paste(0, (0, 0, im.width, int(h * .02)))   # no light where the picture is cut
    pic = Image.new('RGB', im.size); pic.paste(rgb, (x, y)); im = Image.composite(pic, im, whole)
    im = Image.composite(Image.new('RGB', im.size, (120, 226, 218)), im, rim.point(lambda v: int(v * .42)))
    im = ImageChops.add(im, glow(im.size, eye, h * .17, (30, 120, 200), 190)); im = ImageChops.add(im, glow(im.size, eye, h * .06, (60, 150, 215), 140))
    dark = Image.new('L', (1, im.height), 0)
    for j in range(im.height): dark.putpixel((0, j), int(255 * max(0, min(1, (j - fade[0]) / (fade[1] - fade[0]))) ** 1.2))
    return Image.composite(Image.new('RGB', im.size, (4, 11, 16)), im, dark.resize(im.size))

def text(im, xy, s, font, size, fill, spacing=0, anchor='m'):
    f = ImageFont.truetype(F + font, size); widths = [f.getlength(ch) + spacing for ch in s]; total = sum(widths) - spacing
    x = xy[0] - (total / 2 if anchor == 'm' else 0); d = ImageDraw.Draw(im)
    for ch, w in zip(s, widths):
        d.text((x + size * .03, xy[1] + size * .04), ch, font=f, fill=(0, 0, 0), anchor='ls'); d.text((x, xy[1]), ch, font=f, fill=fill, anchor='ls'); x += w
    return total

W = 1536; im = robot(sky((W, W), (W / 2, W * .36), W * .30), sys.argv[1], (W * .47, W * .335), W * .92, (W * .56, W * .80))
text(im, (W / 2, W * .800), 'VOICE OF THE', 'pala.ttf', int(W * .068), (222, 233, 235), W * .012)
text(im, (W / 2, W * .915), 'EMPIRE', 'palab.ttf', int(W * .132), GOLD, W * .022)
text(im, (W / 2, W * .970), 'YOUR AI ADVISER', 'segoeui.ttf', int(W * .036), TEAL, W * .010)
ImageDraw.Draw(im).rectangle((10, 10, W - 11, W - 11), outline=(42, 95, 92), width=6)
im.resize((512, 512), Image.LANCZOS).save(sys.argv[2], optimize=True)
W, H = 2560, 1440; im = robot(sky((W, H), (W * .27, H * .48), H * .42), sys.argv[1], (W * .262, H * .465), H * 1.16, (H * .80, H * 1.04)); x = W * .515
text(im, (x, H * .42), 'VOICE OF THE', 'pala.ttf', 112, (222, 233, 235), 16, 'l'); text(im, (x, H * .585), 'EMPIRE', 'palab.ttf', 222, GOLD, 28, 'l')
text(im, (x + 6, H * .685), 'Every great ruler needs a loyal adviser', 'segoeui.ttf', 58, TEAL, 1, 'l')
im.resize((1920, 1080), Image.LANCZOS).save(sys.argv[3], optimize=True)
