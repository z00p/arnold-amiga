"""Draw the CPC Plus keyboard with the Amiga key names on the keys and write it
as an uncompressed 2-plane IFF ILBM (640 x 170) for the Arnold menu's
Keyboard window. Usage: python -I tools/make_keyboard.py [out.iff]
Needs Pillow for the preview PNG only; the IFF is written by hand.

  --big DIR: also the big RTG menu's sharp pictures (28 Nov 2026), the same
  keyboard redrawn at the menu's scales in its 4:3 middle instead of blown up:
  DIR/Keyboard-1080.iff (2 across, 4 down: 1280 x 680) and DIR/Keyboard-720.iff
  (1.5 x 3: 960 x 510), ByteRun1. 2-pixel key outlines; the help line and the
  legends in the menu's Pixel font (tools/bigmenu/menufont.py): 12x24 and 10x20
  at 1080, 8x16 at 720."""
import os, struct, sys
import numpy as np
from PIL import Image, ImageDraw, ImageFont

W, H = 640, 170
# (CPC legend, Amiga key, width in half-key units)  -- 6128 Plus layout, main block
ROWS = [
    [("ESC", "Esc", 2), ("1", "1", 2), ("2", "2", 2), ("3", "3", 2), ("4", "4", 2), ("5", "5", 2), ("6", "6", 2),
     ("7", "7", 2), ("8", "8", 2), ("9", "9", 2), ("0", "0", 2), ("-", "-", 2), ("^", "=", 2), ("CLR", "Del", 2), ("DEL", "Bksp", 2)],
    [("TAB", "Tab", 3), ("Q", "Q", 2), ("W", "W", 2), ("E", "E", 2), ("R", "R", 2), ("T", "T", 2), ("Y", "Y", 2),
     ("U", "U", 2), ("I", "I", 2), ("O", "O", 2), ("P", "P", 2), ("@", "[", 2), ("[", "]", 2), ("RETURN", "Return", 3)],
    [("CAPS", "Caps", 4), ("A", "A", 2), ("S", "S", 2), ("D", "D", 2), ("F", "F", 2), ("G", "G", 2), ("H", "H", 2),
     ("J", "J", 2), ("K", "K", 2), ("L", "L", 2), (":", ";", 2), (";", "'", 2), ("]", "#", 2), ("", "", 2)],
    [("SHIFT", "Shift", 5), ("Z", "Z", 2), ("X", "X", 2), ("C", "C", 2), ("V", "V", 2), ("B", "B", 2), ("N", "N", 2),
     ("M", "M", 2), (",", ",", 2), (".", ".", 2), ("/", "/", 2), ("\\", "\\", 2), ("SHIFT", "Shift", 5)],
    [("CTRL", "Ctrl", 4), ("COPY", "Alt", 4), ("SPACE", "Space", 16), ("ENTER", "KP Enter", 4)],
]
PAD = [  # function pad, right: (CPC, Amiga)
    [("f7", "KP7/F7"), ("f8", "KP8/F8"), ("f9", "KP9/F9")],
    [("f4", "KP4/F4"), ("f5", "KP5/F5"), ("f6", "KP6/F6")],
    [("f1", "KP1/F1"), ("f2", "KP2/F2"), ("f3", "KP3/F3")],
    [("f0", "KP0/F10"), ("UP", "Up"), ("f.", "KP .")],
    [("LEFT", "Left"), ("DOWN", "Down"), ("RIGHT", "Right")],
]

def draw():
    img = Image.new("P", (W, H), 0)
    img.putpalette([0, 0, 0, 255, 255, 255, 170, 170, 170, 255, 220, 80] + [0] * (256 * 3 - 12))
    d = ImageDraw.Draw(img)
    try:
        f = ImageFont.truetype("consola.ttf", 11); fs = ImageFont.truetype("consola.ttf", 9)
    except OSError:
        f = fs = ImageFont.load_default()
    d.text((8, 2), "Amstrad CPC Plus keyboard: CPC legend above, the Amiga key below.  Help = menu.  Joystick: port 2.", fill=1, font=f)
    unit, kh, gap = 13, 24, 2
    y = 22
    for row in ROWS:
        x = 8
        for cpc, ami, w in row:
            kw = unit * w - gap
            if cpc:
                d.rectangle([x, y, x + kw, y + kh], fill=2, outline=1)
                d.text((x + 3, y + 1), cpc, fill=0, font=fs)
                d.text((x + 3, y + 12), ami, fill=3 if ami != cpc else 0, font=fs)
            x += unit * w
        y += kh + gap + 2
    # function pad
    px0, py = 460, 22
    for prow in PAD:
        x = px0
        for cpc, ami in prow:
            d.rectangle([x, py, x + 54, py + kh], fill=2, outline=1)
            d.text((x + 3, py + 1), cpc, fill=0, font=fs)
            d.text((x + 3, py + 12), ami, fill=3, font=fs)
            x += 58
        py += kh + gap + 2
    return img

def pixel_font(w, h, wpx):
    """the menu's Pixel font at a cell: glyph arrays (h, w) from code 32 on"""
    here = os.path.join(os.path.dirname(os.path.abspath(__file__)), "bigmenu")
    sys.path.insert(0, here)
    import menufont
    out = os.path.join(os.path.dirname(here), "..", "build", "kb")
    os.makedirs(out, exist_ok=True)
    imgs, _ = menufont.build(w, h, wpx, out)
    return imgs, menufont.LO

def draw_big(sx, sy, hfont, lfont):
    """the keyboard at sx across (may be 1.5), sy down: shapes at the scale, text in the Pixel font
    (hfont: the help line, lfont: the legends; (w, h, stroke))"""
    WW, HH = int(round(W * sx)), H * sy
    img = Image.new("P", (WW, HH), 0)
    img.putpalette([0, 0, 0, 255, 255, 255, 170, 170, 170, 255, 220, 80] + [0] * (256 * 3 - 12))
    d = ImageDraw.Draw(img)
    fh = pixel_font(*hfont); fl = pixel_font(*lfont)
    texts = []   # (x, y, text, pen, font) in the 640 x 170 layout
    lw = 2       # the key outlines, across and down
    X = lambda v: int(round(v * sx))

    def key(x, y, w, h):
        X0, Y0, X1, Y1 = X(x), y * sy, X(x + w + 1) - 1, (y + h + 1) * sy - 1
        d.rectangle([X0, Y0, X1, Y1], fill=1)
        d.rectangle([X0 + lw, Y0 + lw, X1 - lw, Y1 - lw], fill=2)

    f, fs = fh, fl
    texts.append((8, 2, "Amstrad CPC Plus keyboard: CPC legend above, the Amiga key below.  Help = menu.  Joystick: port 2.", 1, f))
    unit, kh, gap = 13, 24, 2
    y = 22
    for row in ROWS:
        x = 8
        for cpc, ami, w in row:
            kw = unit * w - gap
            if cpc:
                key(x, y, kw, kh)
                texts.append((x + 3, y + 1, cpc, 0, fs))
                texts.append((x + 3, y + 12, ami, 3 if ami != cpc else 0, fs))
            x += unit * w
        y += kh + gap + 2
    px0, py = 460, 22
    for prow in PAD:
        x = px0
        for cpc, ami in prow:
            key(x, py, 54, kh)
            texts.append((x + 3, py + 1, cpc, 0, fs))
            texts.append((x + 3, py + 12, ami, 3, fs))
            x += 58
        py += kh + gap + 2
    # text: the Pixel font's glyphs, one cell a character, the cell's top a little under the layout's
    px = img.load()
    for x, y, t, pen, (glyphs, lo) in texts:
        gh, gw = glyphs[0].shape
        ox, oy = X(x), y * sy + sy // 2
        for i, ch in enumerate(t):
            c = ord(ch)
            g = glyphs[c - lo] if 0 <= c - lo < len(glyphs) - 1 else glyphs[-1]
            ys, xs = np.nonzero(g)
            for yy, xx in zip(ys, xs):
                if ox + i * gw + xx < WW and oy + yy < HH:
                    px[ox + i * gw + xx, oy + yy] = pen
    return img

def byterun1(row):
    out, i, n = bytearray(), 0, len(row)
    while i < n:
        j = i
        while j + 1 < n and row[j + 1] == row[i] and j - i < 127:
            j += 1
        if j > i:                          # a run of j - i + 1 bytes
            out += bytes([(257 - (j - i + 1)) & 0xff, row[i]])
            i = j + 1
            continue
        j = i                              # literals up to the next run of 3 or more
        while j < n and j - i < 128 and not (j + 2 < n and row[j] == row[j + 1] == row[j + 2]):
            j += 1
        out += bytes([j - i - 1]) + row[i:j]
        i = j
    return out

def ilbm(img, path, comp=0):
    w, h = img.size
    px = img.load()
    rowbytes = ((w + 15) // 16) * 2
    body = bytearray()
    for y in range(h):
        for p in range(2):
            row = bytearray(rowbytes)
            for x in range(w):
                if (px[x, y] >> p) & 1:
                    row[x >> 3] |= 0x80 >> (x & 7)
            body += byterun1(row) if comp else row
    pal = img.getpalette()[:12]
    bmhd = struct.pack(">HHhhBBBBHBBhh", w, h, 0, 0, 2, 0, comp, 0, 0, 1, 1, w, h)
    camg = struct.pack(">I", 0x29000 | 0x8000)   # PAL hires
    chunks = b"BMHD" + struct.pack(">I", len(bmhd)) + bmhd
    chunks += b"CMAP" + struct.pack(">I", 12) + bytes(pal)
    chunks += b"CAMG" + struct.pack(">I", 4) + camg
    chunks += b"BODY" + struct.pack(">I", len(body)) + bytes(body) + (b"\0" if len(body) & 1 else b"")
    with open(path, "wb") as fh:
        fh.write(b"FORM" + struct.pack(">I", 4 + len(chunks)) + b"ILBM" + chunks)

if __name__ == "__main__":
    if len(sys.argv) > 2 and sys.argv[1] == "--big":
        for name, sx, sy, hf, lf in (("1080", 2, 4, (12, 24, 3), (10, 20, 2)), ("720", 1.5, 3, (8, 16, 2), (8, 16, 2))):
            out = os.path.join(sys.argv[2], "Keyboard-%s.iff" % name)
            im = draw_big(sx, sy, hf, lf)
            ilbm(im, out, comp=1)
            im.convert("RGB").save(out.rsplit(".", 1)[0] + ".png")
            print("wrote", out, im.size)
        sys.exit(0)
    out = sys.argv[1] if len(sys.argv) > 1 else "run/Keyboard.iff"
    im = draw()
    ilbm(im, out)
    im.convert("RGB").save(out.rsplit(".", 1)[0] + ".png")
    print("wrote", out)
