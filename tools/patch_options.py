"""Adds option rows to the Video, Gameplay and Controller Options pages of Options.mgb (PAGES below).

python patch_options.py <Options.mgb in> <Options.mgb out>

Each new row is a copy of the page's last row (a B_OptionItem button of Textures_Font) under a name of its own (its
Magma id the crc32 of the name), placed under the last one, and chained to it for Up/Down. The game code
(src/game/video_options.cpp) gives each its label and value.

A BUTTONINST record: u32 type 2, u32 id, 5 bytes, u32 keyframe count, keyframes of 20 bytes (u32 frame, u32
interpolation, u32 colour, i16 x, i16 y, u32 0), 11 bytes, the link (u32 length, "Textures_Font", u8 1, u32 area),
then neighbours up, down, left, right (u8 0, or u8 1 and u32 id), u32 default and one byte.
"""
import struct
import sys
import zlib

OLD_SPACING = 30  # pixels between the rows the pages come with; the pages don't scroll, so where more rows go in
# than the panel has room for at 30 (its 8th row is the last whole one), the new ones are put closer: 27

# page, the row the new ones follow (its page's last), pixels between rows, the new rows, whether the anchor row is
# taken off the page: its place goes to the first new row and it is moved off screen, out of the Up/Down chain,
# still there for the code that finds it by name (the Video page's HeadUpDisplay, whose setting moved to Gameplay);
# then pixels the row that followed the anchor is moved down by, when the new rows go in a gap above it (it stays
# below them for Up/Down: the Controller page's GAME CONTROLS)
PAGES = [
    ('P_OptionsVideo', 'HeadUpDisplay', 27,
     ['FpsCap', 'Vsync', 'Anisotropy', 'DisplayMode', 'Resolution', 'RenderScale', 'MovieAspect'], True,
     0),
    ('P_OptionsGamePlay', 'AutoDetection', 27, ['HudDisplay', 'HudMask', 'HudScale'], False, 0),
    ('P_OptionsInput', 'YAxisSensitivity', 30, ['StickResponse', 'StickDeadZone'], False, 12),
]


def neighbours(rec, at):
    """offsets of up, down, left, right in a record whose neighbours start at at; returns (values, end)"""
    vals = []
    for _ in range(4):
        if rec[at] == 0:
            vals.append(None)
            at += 1
        else:
            vals.append(struct.unpack_from('<I', rec, at + 1)[0])
            at += 5
    return vals, at


def parse(rec):
    """splits a BUTTONINST record (from its type) into head, keyframes, middle, neighbours, tail"""
    n = struct.unpack_from('<I', rec, 13)[0]
    kf = [bytearray(rec[17 + 20 * i:37 + 20 * i]) for i in range(n)]
    at = 17 + 20 * n + 11
    ln = struct.unpack_from('<I', rec, at)[0]
    at += 4 + ln + 1 + 4
    mid = rec[17 + 20 * n:at]
    nb, end = neighbours(rec, at)
    return rec[:17], kf, mid, nb, rec[end:end + 5]


def build(head, kf, mid, nb, tail, rid=None):
    head = bytearray(head)
    if rid is not None:
        struct.pack_into('<I', head, 4, rid)
    out = bytearray(head[:13]) + struct.pack('<I', len(kf))
    for k in kf:
        out += k
    out += mid
    for v in nb:
        out += b'\x00' if v is None else b'\x01' + struct.pack('<I', v)
    return out + tail


def record_at(d, name, start):
    """offset of the BUTTONINST named name at or after start"""
    return d.find(b'\x02\x00\x00\x00' + struct.pack('<I', zlib.crc32(name.encode())), start)


def add_rows(d, page_name, anchor_name, spacing, names, hide, after_shift):
    page = d.find(struct.pack('<I', zlib.crc32(page_name.encode())))
    # the page: id, frame rate, current frame, child count
    count_at = page + 12
    anchor_id = zlib.crc32(anchor_name.encode())
    anchor = record_at(d, anchor_name, page)
    head, kf, mid, nb, tail = parse(bytes(d[anchor:]))
    old_len = len(build(head, kf, mid, nb, tail))
    ids = [zlib.crc32(n.encode()) for n in names]
    kf = [bytearray(k) for k in kf]
    first = 0 if hide else 1  # rows below the anchor, or in its place
    above = nb[0]
    after = None if hide else nb[1]  # the row that followed the anchor, now after the new rows
    rows = []
    prev = above if hide else anchor_id
    for i, rid in enumerate(ids):
        k2 = [bytearray(k) for k in kf]
        for k in k2:
            struct.pack_into('<h', k, 14, struct.unpack_from('<h', k, 14)[0] + spacing * (i + first))
        down = ids[i + 1] if i + 1 < len(ids) else after
        rows.append(build(head, k2, mid, [prev, down, None, None], tail, rid))
        prev = rid
    if hide:
        for k in kf:
            struct.pack_into('<h', k, 12, -2000)
        new_anchor = build(head, kf, mid, [None, None, None, None], tail)
    else:
        new_anchor = build(head, kf, mid, [nb[0], ids[0], nb[2], nb[3]], tail)
    d[anchor:anchor + old_len] = new_anchor + b''.join(rows)
    if hide and above is not None:
        # the row above now leads down to the first new row
        at = d.find(b'\x02\x00\x00\x00' + struct.pack('<I', above), page)
        h2, k3, m2, n2, t2 = parse(bytes(d[at:]))
        ln = len(build(h2, k3, m2, n2, t2))
        d[at:at + ln] = build(h2, k3, m2, [n2[0], ids[0], n2[2], n2[3]], t2)
    if after is not None:
        # the row that followed: up to the last new row, and down by after_shift
        at = d.find(b'\x02\x00\x00\x00' + struct.pack('<I', after), page)
        h2, k3, m2, n2, t2 = parse(bytes(d[at:]))
        ln = len(build(h2, k3, m2, n2, t2))
        k3 = [bytearray(k) for k in k3]
        for k in k3:
            struct.pack_into('<h', k, 14, struct.unpack_from('<h', k, 14)[0] + after_shift)
        d[at:at + ln] = build(h2, k3, m2, [ids[-1], n2[1], n2[2], n2[3]], t2)
    struct.pack_into('<I', d, count_at, struct.unpack_from('<I', d, count_at)[0] + len(ids))
    print(page_name, 'rows', names, 'hidden' if hide else '')

def main():
    src, dst = sys.argv[1], sys.argv[2]
    d = bytearray(open(src, 'rb').read())
    for page_name, anchor_name, spacing, names, hide, after_shift in PAGES:
        add_rows(d, page_name, anchor_name, spacing, names, hide, after_shift)
    open(dst, 'wb').write(d)
    print('size', len(d))

main()
