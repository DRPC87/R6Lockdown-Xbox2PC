"""Draws the keyboard and mouse picture for KEY BINDINGS' page (the game's GAME CONTROLS page opened from the
keyboard & mouse options), in place of its controller picture there only (texture set 4, kbm.cpp).

python make_keys_picture.py <keyboard.png> <mouse.png> <textures\\replacement folder>

keyboard.png: the public-domain "Computer keyboard US" drawing (light grey); mouse.png: a public-domain top view of
a mouse with a wheel. Both darkened to sit with the game's dark controller; the lines are the controller picture's:
white at about half alpha, a small square at each end, the label ends where the game's labels are.
"""
import os
import sys

from PIL import Image, ImageChops, ImageDraw, ImageOps

KEY = 0xe8700db912826b7a       # the controller picture (256x256 DXT3)
TAG_KEYBOARD_KEYS = 4 << 48    # texturedumper's set 4
S = 2                          # drawn at 512x512: twice the game's size, sharper
SIZE = 256 * S
FONT = '/usr/share/fonts/truetype/dejavu/DejaVuSansCondensed-Bold.ttf'
LINE = (255, 251, 255, 120)
MARK = (255, 251, 255, 150)
LIT = (240, 160, 30, 95)       # the keys the page names


def silhouette(im, thresh=14):
    """the drawing's own pixels: its white background flooded out from the corners"""
    w = im.copy()
    for c in [(0, 0), (im.width - 1, 0), (0, im.height - 1), (im.width - 1, im.height - 1)]:
        ImageDraw.floodfill(w, c, (255, 0, 255), thresh=thresh)
    mask = Image.new('L', im.size, 255)
    wp, mp = w.load(), mask.load()
    for y in range(im.height):
        for x in range(im.width):
            if wp[x, y] == (255, 0, 255):
                mp[x, y] = 0
    return mask


def darken(im):
    g = ImageOps.autocontrast(ImageOps.grayscale(im), cutoff=1)
    return ImageOps.colorize(ImageOps.invert(g), (14, 18, 24), (205, 212, 220)).convert('RGBA')


# --- the keyboard: Esc and the main block of the drawing (original coordinates), the F keys gone
KB_CROP = (64, 100, 880, 445)
KEYS = {  # rectangles in the drawing's own coordinates
    'ESC': (70, 107, 125, 160), '1': (124, 175, 174, 222), '2': (178, 175, 228, 222),
    'Q': (152, 228, 202, 278), 'E': (260, 228, 310, 278), 'R': (312, 228, 362, 278),
    'F': (324, 281, 374, 330), 'G': (377, 281, 427, 330), 'X': (241, 336, 291, 385), 'V': (348, 336, 398, 385),
    'SPACE': (267, 389, 608, 440),
}
TAB = (71, 228, 145, 278)     # the heartbeat sensor (the pad's Back)
BLUE_KEYS = {'TAB': TAB, 'W': (206, 228, 256, 278), 'A': (162, 281, 212, 330), 'S': (217, 281, 266, 330),
             'D': (270, 281, 320, 330)}  # movement and the heartbeat sensor, blue as the mouse's right button
BLUE = (110, 170, 230, 110)
SHIFT = (71, 336, 182, 385)
ROWS = [222, 228, 278, 281, 330, 336, 385, 389, 440]  # the rows' edges, for the gaps between them


def keyboard(path):
    src = Image.open(path).convert('RGB')
    body = src.getpixel((40, 300))
    kb = Image.new('RGB', (KB_CROP[2] - KB_CROP[0], KB_CROP[3] - KB_CROP[1]), body)
    kb.paste(src.crop(KB_CROP), (0, 0))
    d = ImageDraw.Draw(kb)
    d.rectangle([66, 0, kb.width, 64], fill=body)  # the F keys' row: only Esc stays
    px = kb.load()
    for y in range(kb.height):
        for x in range(kb.width):
            r, g, b = px[x, y]
            if r > 150 and g < 110 and b < 110:  # any red marking
                px[x, y] = body
    mask = Image.new('L', kb.size, 0)
    ImageDraw.Draw(mask).rounded_rectangle([0, 0, kb.width - 1, kb.height - 1], radius=22, fill=255)
    dark = darken(kb)
    lit = Image.new('RGBA', kb.size, (0, 0, 0, 0))
    ld = ImageDraw.Draw(lit)
    for x0, y0, x1, y1 in KEYS.values():
        ld.rounded_rectangle([x0 - KB_CROP[0] + 2, y0 - KB_CROP[1] + 2, x1 - KB_CROP[0] - 2, y1 - KB_CROP[1] - 2],
                             radius=6, fill=LIT)
    for x0, y0, x1, y1 in list(BLUE_KEYS.values()) + [SHIFT]:
        ld.rounded_rectangle([x0 - KB_CROP[0] + 2, y0 - KB_CROP[1] + 2, x1 - KB_CROP[0] - 2, y1 - KB_CROP[1] - 2],
                             radius=6, fill=BLUE if (x0, y0) != SHIFT[:2] else LIT)
    dark.alpha_composite(lit)
    dark.putalpha(mask)
    return dark


# --- the mouse, turned on its side (buttons to the right: left button above, right below), its cord cut short
MS_CROP = (190, 212, 410, 596)
MS_PARTS = {'left': (200, 215, 279, 360), 'right': (320, 215, 402, 360), 'wheel': (279, 235, 320, 340)}


def mouse(path):
    src = Image.open(path).convert('RGB')
    m = src.crop(MS_CROP)
    mask = silhouette(m)
    dark = ImageOps.colorize(ImageOps.grayscale(m), (8, 10, 14), (92, 100, 112)).convert('RGBA')
    lit = Image.new('RGBA', m.size, (0, 0, 0, 0))
    ld = ImageDraw.Draw(lit)
    o = MS_CROP
    ld.rectangle([MS_PARTS['left'][0] - o[0], MS_PARTS['left'][1] - o[1], MS_PARTS['left'][2] - o[0],
                  MS_PARTS['left'][3] - o[1]], fill=(240, 160, 30, 110))
    ld.rectangle([MS_PARTS['right'][0] - o[0], MS_PARTS['right'][1] - o[1], MS_PARTS['right'][2] - o[0],
                  MS_PARTS['right'][3] - o[1]], fill=(150, 200, 240, 110))
    w = MS_PARTS['wheel']
    ld.rounded_rectangle([w[0] - o[0], w[1] - o[1], w[2] - o[0], w[3] - o[1]], radius=18, fill=(230, 230, 235, 70))
    lit.putalpha(ImageChops.multiply(lit.getchannel('A'), mask))
    dark.alpha_composite(lit)
    dark.putalpha(mask)
    return dark.rotate(-90, expand=True)


def main():
    kb_path, ms_path, out_root = sys.argv[1:4]
    pic = Image.new('RGBA', (SIZE, SIZE), (255, 251, 255, 0))

    # mouse centred above, keyboard below (in the game's 256 units)
    ms = mouse(ms_path)
    ms_w = 120
    ms_s = ms_w * S / ms.width
    ms_img = ms.resize((round(ms.width * ms_s), round(ms.height * ms_s)), Image.LANCZOS)
    ms_x, ms_y = (SIZE - ms_img.width) // 2, 160 * S  # the mouse below
    pic.alpha_composite(ms_img, (ms_x, ms_y))

    kb = keyboard(kb_path)
    kb_w = 206
    kb_s = kb_w * S / kb.width
    kb_img = kb.resize((round(kb.width * kb_s), round(kb.height * kb_s)), Image.LANCZOS)
    kb_x, kb_y = (SIZE - kb_img.width) // 2, 56 * S   # the keyboard above
    pic.alpha_composite(kb_img, (kb_x, kb_y))

    def key_at(name):
        x0, y0, x1, y1 = KEYS[name]
        return (kb_x + ((x0 + x1) / 2 - KB_CROP[0]) * kb_s, kb_y + ((y0 + y1) / 2 - KB_CROP[1]) * kb_s)

    def mouse_at(part):
        x0, y0, x1, y1 = MS_PARTS[part]
        cx, cy = (x0 + x1) / 2 - MS_CROP[0], (y0 + y1) / 2 - MS_CROP[1]
        h = MS_CROP[3] - MS_CROP[1]
        rx, ry = h - 1 - cy, cx  # turned a quarter clockwise
        if part != 'wheel':
            rx -= 12  # towards the button's middle, not its front edge
        return (ms_x + rx * ms_s, ms_y + ry * ms_s)

    # in the game's 256 units from here
    def key(name):
        rect = KEYS.get(name) or BLUE_KEYS.get(name) or {'SHIFT': SHIFT}[name]
        x0, y0, x1, y1 = rect
        cx = (kb_x + ((x0 + x1) / 2 - KB_CROP[0]) * kb_s) / S
        cy = (kb_y + ((y0 + y1) / 2 - KB_CROP[1]) * kb_s) / S
        half_h = (y1 - y0) / 2 * kb_s / S
        return cx, cy, half_h

    def row_gap(upper_bottom, lower_top):
        return (kb_y + ((upper_bottom + lower_top) / 2 - KB_CROP[1]) * kb_s) / S

    def ms(part):
        x, y = mouse_at(part)
        return x / S, y / S

    kb_top, kb_bottom = kb_y / S, (kb_y + kb_img.height) / S
    kb_right = (kb_x + kb_img.width) / S
    ms_front = (ms_x + ms_img.width) / S - 3
    gap_qa = row_gap(278, 281)     # between the Q and A rows
    gap_az = row_gap(330, 336)     # between the A and Z rows
    gap_1q = row_gap(222, 228)     # between the numbers and the Q row
    band1, band2 = kb_top + 4, kb_top + 9  # the keyboard's top edge, right of Esc

    def into(name, frm='top'):  # a key's edge, from above or below
        cx, cy, h = key(name)
        return (cx, cy - h + 1) if frm == 'top' else (cx, cy + h - 1)

    L = 12   # the left labels' ends
    R = 242  # the right ones'
    LINE_GAP = 14.8  # a label's next line (the game's 34 pixels)
    esc, tab = key('ESC'), key('TAB')
    e, q, s_, f, x_, v = key('E'), key('Q'), key('S'), key('F'), key('X'), key('V')
    one, two, r, g = key('1'), key('2'), key('R'), key('G')
    lb, rb, wh = ms('left'), ms('right'), ms('wheel')
    sp = key('SPACE')
    l1, l2 = 44, 89  # the two left slots with lines under them
    paths = [
        # left: PAUSE, HEARTBEAT | PEEK RIGHT, PEEK LEFT, MOVE | WALK | USE ITEM | STANCE | VISION | DOOR CLOSE
        [(L, l1), (esc[0], l1), into('ESC')],
        [(L, l1 + LINE_GAP), (16.5, l1 + LINE_GAP), (16.5, tab[1]), (tab[0] - 7, tab[1])],
        [(L, l2), (e[0], l2), into('E')],
        [(L, l2 + LINE_GAP), (q[0], l2 + LINE_GAP), into('Q', 'bottom')],
        [(L, l2 + 2 * LINE_GAP), (s_[0], l2 + 2 * LINE_GAP), into('S', 'bottom')],
        [(L, 133), (17, 133), (17, key('SHIFT')[1]), (key('SHIFT')[0] - 8, key('SHIFT')[1])],
        [(L, 150), (f[0], 150), into('F', 'bottom')],
        [(L, 168), (60, 168), (60, kb_bottom + 4), (x_[0], kb_bottom + 4), into('X', 'bottom')],
        [(L, 187), (66, 187), (66, kb_bottom + 7.5), (v[0], kb_bottom + 7.5), into('V', 'bottom')],
        [(L, 204), (54, 204), (54, wh[1]), (wh[0] - 15, wh[1])],
        # right: RELOAD | SWITCH WEAPON | SWITCH ITEM | TEAM | ACTION | FIRE | DOOR OPEN | ZOOM
        [(R, 49), (r[0] - 7, 49), (r[0] - 7, r[1] - r[2] - 1), (r[0] - 7, r[1] - r[2] + 1)],
        [(R, 78.5), (kb_right + 5, 78.5), (kb_right + 5, band1), (one[0], band1), into('1')],
        [(R, 95), (kb_right + 2.5, 95), (kb_right + 2.5, band2), (two[0], band2), into('2')],
        [(R, 122), (kb_right + 4, 122), (kb_right + 4, gap_az), (g[0], gap_az), into('G', 'bottom')],
        [(R, 151), (sp[0] + 25, 151), (sp[0] + 25, sp[1] + sp[2] - 1)],
        [(R, 183), (ms_front + 18, 183), (ms_front + 18, lb[1]), (ms_front, lb[1])],
        [(R, 202), (ms_front + 24, 202), (ms_front + 24, wh[1]), (ms_front, wh[1])],
        [(R, 221), (ms_front, 221)],
    ]

    lines = Image.new('RGBA', pic.size, (0, 0, 0, 0))
    d = ImageDraw.Draw(lines)
    w = max(2, round(1.25 * S))
    for path in paths:
        pts = [(x * S, y * S) for x, y in path]
        mx, my = pts[0]
        d.rectangle([mx - 2.5 * S, my - 1.5 * S, mx + 2.5 * S, my + 1.5 * S], fill=MARK)  # the label's end
        d.line(pts, fill=LINE, width=w, joint='curve')
        tx, ty = pts[-1]
        d.rectangle([tx - 1.5 * S, ty - 1.5 * S, tx + 1.5 * S, ty + 1.5 * S], fill=MARK)  # the key's end
    pic.alpha_composite(lines)

    # what the page has no label for (Tab, WASD, Shift) is in the labels' text (video_options.cpp), not here

    folder = os.path.join(out_root, 'buttons')
    os.makedirs(folder, exist_ok=True)
    path = os.path.join(folder, '256x256_%016x_keyboard_keys_controls.png' % (KEY ^ TAG_KEYBOARD_KEYS))
    pic.save(path)
    print(path)


main()
