"""Draws the button icons for a PlayStation pad and for the keyboard and mouse, in place of the game's Xbox ones.

python make_button_icons.py <textures\\replacement folder>

Each icon goes in as an alternative of the Xbox texture it stands for: named with that texture's key (the runtime's
hash of its bytes, size and format) XORed with the set's tag, so the runtime picks it while that set is chosen
(gpu::texturedumper::SetVariant, from the last device used). All 32x32, the game's size but for the white button
(16x16), whose L1 and V would be too small to read at that.
The keyboard set shows the default bindings (src/common/kbm.cpp).
"""
import os
import sys

from PIL import Image, ImageDraw, ImageFont

# key of each Xbox icon (P_CommonTex and P_HUD_RSE hold the same bytes), its size
ICONS = {
    'A': (0x1ecff31b3d69915b, 32),
    'B': (0x22584d1b846d0a55, 32),
    'X': (0x8cc4991b1ae7e735, 32),
    'Y': (0x13f8712cf1426d63, 32),
    'Black': (0x2b9b9b6073e2c3dd, 32),
    'White': (0xbf1ac048fa7b38ac, 32),  # the game's is 16x16; a pack image may be larger, and this one is drawn whole
    'LT': (0xe811d2b594f9b36d, 32),
    'RT': (0x43bf1a0c451fe1f1, 32),
}
TAG_PLAYSTATION = 0x5053000000000000  # texturedumper.cpp's variant tags
TAG_KEYBOARD = 0x4B42000000000000
TAG_KEYBOARD_MENU = 3 << 48  # set 3: the keyboard's in the menus (kbm.cpp), the triggers' keys there
TAG_KEYBOARD_KEYS = 4 << 48  # set 4: the same on KEY BINDINGS' page, whose picture is the keyboard's (make_keys_picture)

SS = 8  # drawn this many times larger, then scaled down
FONT = '/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf'


def font(px):
    return ImageFont.truetype(FONT, px)


def round_button(size, rim=(30, 30, 34), body=(52, 54, 60)):
    """a dark round button with a lit rim and a soft top highlight, like the game's"""
    s = size * SS
    im = Image.new('RGBA', (s, s), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    m = s * 0.06
    d.ellipse([m, m, s - m, s - m], fill=rim + (255,))
    m2 = s * 0.12
    d.ellipse([m2, m2, s - m2, s - m2], fill=body + (255,))
    hl = Image.new('RGBA', (s, s), (0, 0, 0, 0))
    ImageDraw.Draw(hl).ellipse([s * 0.22, s * 0.14, s * 0.78, s * 0.5], fill=(255, 255, 255, 40))
    im.alpha_composite(hl)
    return im


def square_button(size):
    """a dark square key, like the game's L and R trigger icons"""
    s = size * SS
    im = Image.new('RGBA', (s, s), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    d.rounded_rectangle([s * 0.08, s * 0.08, s * 0.92, s * 0.92], radius=s * 0.1, fill=(26, 26, 28, 255))
    d.rounded_rectangle([s * 0.14, s * 0.14, s * 0.86, s * 0.86], radius=s * 0.08, fill=(60, 62, 66, 255))
    return im


def shoulder_button(size):
    """a PlayStation shoulder button (L1, R1): a wide, low bar with rounded ends"""
    s = size * SS
    im = Image.new('RGBA', (s, s), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    d.rounded_rectangle([s * 0.04, s * 0.24, s * 0.96, s * 0.78], radius=s * 0.2, fill=(26, 26, 28, 255))
    d.rounded_rectangle([s * 0.09, s * 0.29, s * 0.91, s * 0.72], radius=s * 0.16, fill=(62, 64, 70, 255))
    hl = Image.new('RGBA', (s, s), (0, 0, 0, 0))
    ImageDraw.Draw(hl).rounded_rectangle([s * 0.14, s * 0.31, s * 0.86, s * 0.46], radius=s * 0.08,
                                         fill=(255, 255, 255, 36))
    im.alpha_composite(hl)
    return im


def trigger_button(size):
    """a PlayStation trigger (L2, R2): taller than wide, its top rounded, its bottom flat"""
    s = size * SS
    im = Image.new('RGBA', (s, s), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    d.rounded_rectangle([s * 0.16, s * 0.04, s * 0.84, s * 0.96], radius=s * 0.3, fill=(26, 26, 28, 255))
    d.rectangle([s * 0.16, s * 0.6, s * 0.84, s * 0.96], fill=(26, 26, 28, 255))
    d.rounded_rectangle([s * 0.21, s * 0.09, s * 0.79, s * 0.91], radius=s * 0.26, fill=(62, 64, 70, 255))
    d.rectangle([s * 0.21, s * 0.6, s * 0.79, s * 0.91], fill=(62, 64, 70, 255))
    hl = Image.new('RGBA', (s, s), (0, 0, 0, 0))
    ImageDraw.Draw(hl).rounded_rectangle([s * 0.27, s * 0.12, s * 0.73, s * 0.34], radius=s * 0.1,
                                         fill=(255, 255, 255, 36))
    im.alpha_composite(hl)
    return im


def label(im, text, colour=(225, 228, 232), scale=0.42):
    s = im.width
    d = ImageDraw.Draw(im)
    f = font(int(s * scale))
    while d.textlength(text, font=f) > s * 0.74 and f.size > 8:
        f = font(f.size - 4)
    box = d.textbbox((0, 0), text, font=f)
    w, h = box[2] - box[0], box[3] - box[1]
    d.text(((s - w) / 2 - box[0], (s - h) / 2 - box[1]), text, font=f, fill=colour + (255,))
    return im


def symbol(im, shape, colour):
    s = im.width
    d = ImageDraw.Draw(im)
    c, r, w = s / 2, s * 0.2, max(2, int(s * 0.075))
    col = colour + (255,)
    if shape == 'cross':
        d.line([c - r, c - r, c + r, c + r], fill=col, width=w)
        d.line([c - r, c + r, c + r, c - r], fill=col, width=w)
    elif shape == 'circle':
        q = r * 1.3  # an outline circle reads smaller than the others at the same size
        d.ellipse([c - q, c - q, c + q, c + q], outline=col, width=w)
    elif shape == 'square':
        q = r * 1.15
        d.rectangle([c - q, c - q, c + q, c + q], outline=col, width=w)
    elif shape == 'triangle':
        t = r * 1.4
        d.polygon([(c, c - t * 0.95), (c + t, c + t * 0.7), (c - t, c + t * 0.7)], outline=col, width=w)
    return im


WIDE_KEYS = {'SPACE', 'TAB', 'CAPS', 'SHIFT', 'ENTER', 'ESC', 'CTRL', 'ALT', 'BKSP'}


def keycap(size, text):
    """a light key cap with the key's name: square for a letter or digit, wide and low for the long keys"""
    s = size * SS
    im = Image.new('RGBA', (s, s), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    if text in WIDE_KEYS:
        d.rounded_rectangle([s * 0.04, s * 0.27, s * 0.96, s * 0.78], radius=s * 0.11, fill=(70, 72, 78, 255))
        d.rounded_rectangle([s * 0.07, s * 0.25, s * 0.93, s * 0.71], radius=s * 0.09, fill=(214, 216, 220, 255))
        f = font(int(s * 0.3))
        while d.textlength(text, font=f) > s * 0.78 and f.size > 8:
            f = font(f.size - 2)
        box = d.textbbox((0, 0), text, font=f)
        w, h = box[2] - box[0], box[3] - box[1]
        d.text(((s - w) / 2 - box[0], s * 0.48 - h / 2 - box[1]), text, font=f, fill=(30, 32, 36, 255))
        return im
    # inside the same margin as the game's round buttons: a square reads larger than a circle of its width
    d.rounded_rectangle([s * 0.16, s * 0.18, s * 0.84, s * 0.86], radius=s * 0.13, fill=(70, 72, 78, 255))
    d.rounded_rectangle([s * 0.19, s * 0.16, s * 0.81, s * 0.79], radius=s * 0.11, fill=(214, 216, 220, 255))
    im2 = Image.new('RGBA', (s, s), (0, 0, 0, 0))
    label(im2, text, colour=(30, 32, 36), scale=0.4 if len(text) <= 2 else 0.28)
    im.alpha_composite(im2, (0, -int(s * 0.025)))
    return im


def mouse(size, button):
    """a mouse with one button lit: 'left', 'right' or 'middle'"""
    s = size * SS
    im = Image.new('RGBA', (s, s), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    l, t, r, b = s * 0.24, s * 0.08, s * 0.76, s * 0.92
    d.rounded_rectangle([l, t, r, b], radius=s * 0.26, fill=(214, 216, 220, 255), outline=(70, 72, 78, 255),
                        width=int(s * 0.05))
    mid, split = (l + r) / 2, t + (b - t) * 0.42
    lit = (240, 170, 40, 255)
    if button == 'left':
        d.rounded_rectangle([l + s * 0.05, t + s * 0.05, mid - s * 0.015, split], radius=s * 0.16, fill=lit)
    elif button == 'right':
        d.rounded_rectangle([mid + s * 0.015, t + s * 0.05, r - s * 0.05, split], radius=s * 0.16, fill=lit)
    d.line([mid, t + s * 0.04, mid, split], fill=(70, 72, 78, 255), width=int(s * 0.035))
    d.line([l + s * 0.04, split, r - s * 0.04, split], fill=(70, 72, 78, 255), width=int(s * 0.035))
    if button == 'middle':
        d.rounded_rectangle([mid - s * 0.05, t + s * 0.14, mid + s * 0.05, t + s * 0.3], radius=s * 0.04, fill=lit)
    return im


def playstation():
    blue, red, pink, green = (122, 160, 230), (230, 96, 96), (224, 140, 196), (90, 200, 150)
    return {
        'A': symbol(round_button(32), 'cross', blue),
        'B': symbol(round_button(32), 'circle', red),
        'X': symbol(round_button(32), 'square', pink),
        'Y': symbol(round_button(32), 'triangle', green),
        'Black': label(shoulder_button(32), 'R1', scale=0.36),
        'White': label(shoulder_button(32), 'L1', scale=0.36),
        'LT': label(trigger_button(32), 'L2', scale=0.34),
        'RT': label(trigger_button(32), 'R2', scale=0.34),
    }


def keyboard():
    # the first key bound to each button by default (kbm.cpp g_actions)
    return {
        'A': keycap(32, 'SPACE'),    # action
        'B': keycap(32, 'ESC'),      # back in the menus (Esc, right click); 1 switches weapon in a mission
        'X': keycap(32, 'R'),        # reload
        'Y': keycap(32, '2'),        # switch item
        'Black': keycap(32, 'G'),    # team
        'White': keycap(32, 'V'),    # vision
        'LT': keycap(32, 'F'),       # use item
        'RT': mouse(32, 'left'),     # fire
    }


def keyboard_menu():
    # the menus: the triggers (a briefing's scroll, the team outfitting's previous and next) are V and C there
    icons = keyboard()
    icons['LT'] = keycap(32, 'V')
    icons['RT'] = keycap(32, 'C')
    return icons


def keyboard_keys():
    # KEY BINDINGS' page: X and Y (R, the sniper's page, and 2, the thumbsticks') do nothing there, so none shown
    icons = keyboard_menu()
    icons['X'] = icons['Y'] = Image.new('RGBA', (32 * SS, 32 * SS), (0, 0, 0, 0))
    return icons


def smaller(images, scale=0.84):
    # the PlayStation shapes fill their square more than the Xbox buttons do: drawn a little smaller, centred
    out = {}
    for button, im in images.items():
        w, h = im.size
        small = im.resize((round(w * scale), round(h * scale)), Image.LANCZOS)
        canvas = Image.new('RGBA', (w, h), (0, 0, 0, 0))
        canvas.alpha_composite(small, ((w - small.width) // 2, (h - small.height) // 2))
        out[button] = canvas
    return out


def save(folder, sets):
    os.makedirs(folder, exist_ok=True)
    for tag, name, images in sets:
        for button, im in images.items():
            key, size = ICONS[button]
            out = im.resize((size, size), Image.LANCZOS)
            named = 16 if button == 'White' else size  # named by the game's size, as before (only the key counts)
            path = os.path.join(folder, '%dx%d_%016x_%s_%s.png' % (named, named, key ^ tag, name, button))
            out.save(path)
            print(path)


def main():
    folder = os.path.join(sys.argv[1], 'buttons')
    save(folder, [(TAG_PLAYSTATION, 'playstation', smaller(playstation())), (TAG_KEYBOARD, 'keyboard', keyboard()),
                  (TAG_KEYBOARD_MENU, 'keyboard_menu', keyboard_menu()),
                  (TAG_KEYBOARD_KEYS, 'keyboard_keys', keyboard_keys())])
    # a preview of both sets, 4x
    sheet = Image.new('RGBA', (8 * 136, 3 * 136), (70, 70, 70, 255))
    for row, images in enumerate([smaller(playstation()), keyboard(), keyboard_menu()]):
        for col, button in enumerate(ICONS):
            size = ICONS[button][1]
            im = images[button].resize((size, size), Image.LANCZOS).resize((size * 4, size * 4), Image.NEAREST)
            sheet.alpha_composite(im, (col * 136 + 4, row * 136 + 4))
    sheet.save(os.path.join(sys.argv[1], 'buttons_preview.png'))


main()
