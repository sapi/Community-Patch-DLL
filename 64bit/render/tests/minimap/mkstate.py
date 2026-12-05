"""Ticket 5202 (epic 0377): make the recorded minimap states that c5r_minimap_compare draws and compares with step A's
texture (the EXE's own picture). Writes into a scratch folder only; nothing here or in its output goes into git (COMMON 27).

    python -I render/tests/minimap/mkstate.py --out <scratch folder> --bundle <scene library bundle of C5H-0301-HUGE_0350>
        --stock2 <0035 captures/huge/stock2> [--shots0552 <0552 shots folder>]

Per state it writes NAME.c5mm (the inputs in c5r::minimap's file form C5MM version 1, minimap-server.md 3.4), NAME.ref
(u32 width, u32 height, the stock panel's RGBA8 texels) and, where parts of the panel have no recorded inputs, NAME.mask
(one byte per texel, 1 = compared).

States (minimap-server.md 3.5):
  huge_load, huge_click1, huge_click2: the huge save at turn 350 (128 x 80, wrapping), stock2's three panels with their
    camera records. Plots (terrain class, mountains, owners, fog) from the bundle's feed.bin, its first whole plot table
    (equal to 3608's plots.json in all 10,240 plots: the same game state); players from the first row of each in its PLAYERS records; their
    colours from the bundle's database copy (PlayerColors, Colors); the box (-1, 0, 126, 79) of 2.11; the camera frame
    from each camera record on the plane z = 10.1167 (2.6). The recording has no city list (PlotRecord flags bit 4 is
    never set) and no river edge bits (recorded before 0631): city plots are taken from the load picture (the centre of
    each cluster of texels exactly equal to an owner's colour A, on a land plot of that owner), rivers are left out.
  small_revealed: 0552's Small Continents 66 x 42 stock shot after the reveal (box 11, 20 .. 49, 25; paddingX 3, drawn
    width 314). Only the fog is known: the two explored areas (the start area and the revealed 8 x 6 block) are masked
    out with one plot of margin; the rest checks the fog texture, its place on the panel and the bars.
"""
import argparse
import glob
import json
import math
import os
import sqlite3
import struct
import sys

from PIL import Image

SY = 0.8660254037844386
ROW = 64.0 * SY
HY = 64.0 / math.sqrt(3.0)
PANEL_AT = (2225, 1217)       # the panel's place in the 2554 x 1411 shots (check_panel.py, fog_check.py)


def plot_world(m, col, row):
    q = col - (row >> 1)
    return 64.0 * q + 32.0 * row + 32.0 - m['ox'], ROW * row - m['oy']


def view_rect(m, panel, box):
    """minimap-server.md 2.2 steps 1-3 (as render/src/minimap/inputs.cpp viewStep)."""
    L, Rl, Hc, Rh = box
    x0, y0 = plot_world(m, L, Rl)
    x1, y1 = plot_world(m, Hc, Rh)
    xmin, xmax, ymin, ymax = x0 - 32.0, x1 + 32.0, y0 - HY, y1 + HY
    w, h = xmax - xmin, ymax - ymin
    cx, cy = (xmin + xmax) / 2, (ymin + ymax) / 2
    a = panel[3] / panel[1]
    if w / h <= a:
        pad = h / panel[1] * 20
        if m['gw_h'] <= h + 2 * pad:
            pad = max(0.0, (m['gw_h'] - h) / 2)
        ymin, ymax = ymin - pad, ymax + pad
        xmin, xmax = cx - (ymax - ymin) * a / 2, cx + (ymax - ymin) * a / 2
    else:
        pad = w / panel[3] * 20
        if m['gw_w'] <= w + 2 * pad:
            pad = max(0.0, (m['gw_w'] - w) / 2)
        xmin, xmax = xmin - pad, xmax + pad
        ymin, ymax = cy - (xmax - xmin) / a / 2, cy + (xmax - xmin) / a / 2
    if ymax >= m['oy'] + m['gw_h'] / 2 and ymin <= m['oy'] - m['gw_h'] / 2:
        s = (ymax - ymin) / 2 - m['gw_h'] / 2
        ymin, ymax = ymin - s, ymax - s
    return xmin, ymin, xmax, ymax


def write_c5mm(path, st):
    m, panel = st['map'], st['panel']
    b = bytearray(struct.pack('<4I', 0x4D4D3543, 1, 16, 0))
    b += struct.pack('<4i', *panel)
    b += struct.pack('<iiI4f', m['w'], m['h'], 1 if m['wrap'] else 0, m['gw_w'], m['gw_h'], m['ox'], m['oy'])
    b += struct.pack('<4i', *st['box'])
    views = st.get('frame', [])
    ice = st.get('ice', b'')
    b += struct.pack('<5I', len(st['plots']), len(st['cities']), 0, len(views), len(ice) // 24)
    cols = st['colours']
    for p in range(64):
        a, bb = cols.get(p, ((0, 0, 0, 255), (0, 0, 0, 255)))
        b += bytes(a) + bytes(bb)
    for cls, flags, owner, river in st['plots']:
        b += struct.pack('<BBbB', cls, flags, owner, river)
    for plot, owner in st['cities']:
        b += struct.pack('<ii', plot, owner)
    for corners in views:
        for x, y in corners:
            b += struct.pack('<ff', x, y)
    b += ice
    if 'river' in st:   # ticket 5207: file form version 2, the River mesh after the ice
        b[4:8] = struct.pack('<I', 2)
        b += struct.pack('<II', 1, len(st['river']) // 24) + st['river']
    open(path, 'wb').write(bytes(b))


def river_triangles(path):
    """Ticket 5207: the bundle's water member (water/load<NNNN>.wtap: 16-byte header, u32 block bytes, the 320-byte
    VPShellWaterTap, 4 x u32, then the image: VPShellWaterImage, 128-byte VPShellWaterRecord records; shell_shared.h) as
    the River mesh's world triangles (system 1 draws: their VB's first two floats per vertex, R32 or R16 indices), packed
    as the C5MM river records (3 x f32 x, y). The minimap pass draws them as layer 6 (minimap-server.md 2.3)."""
    b = open(path, 'rb').read()
    tb = struct.unpack_from('<I', b, 16)[0]
    img = 16 + 4 + tb + 16
    hdr_bytes, rec_bytes, count = struct.unpack_from('<III', b, img + 8)
    recs = []
    for i in range(count):
        o = img + hdr_bytes + rec_bytes * i
        system, role, _, _, data_off, data_bytes, _ = struct.unpack_from('<4IQQQ', b, o)
        stride, cnt, fmt = struct.unpack_from('<3I', b, o + 40)
        topo, vbr, ibr, _, icount, start, base, vboff = struct.unpack_from('<6Iii', b, o + 64)
        recs.append(dict(system=system, role=role, off=img + data_off, n=data_bytes, stride=stride, fmt=fmt, topo=topo,
                         vbr=vbr, ibr=ibr, icount=icount, start=start, base=base, vboff=vboff))
    out = bytearray()
    for d in recs:
        if d['system'] != 1 or d['role'] != 6:
            continue
        vb, ib = recs[d['vbr']], recs[d['ibr']]
        e = 4 if ib['fmt'] == 42 else 2
        idx = struct.unpack_from('<%d%s' % (d['icount'], 'I' if e == 4 else 'H'), b, ib['off'] + e * d['start'])
        for k in idx:
            out += b[vb['off'] + d['vboff'] + (k + d['base']) * vb['stride']:][:8]
    return bytes(out)


def write_ref(path, img):
    w, h = img.size
    open(path, 'wb').write(struct.pack('<II', w, h) + img.convert('RGBA').tobytes())


def read_feed(path):
    """The first whole plot table with a size and every player's first row in the PLAYERS records (offline-scene-harness.md
    2.5, unit-server-scene.md 11)."""
    f = open(path, 'rb').read()
    magic, ver, hb, _ = struct.unpack_from('<4sIII', f, 0)
    if magic != b'C5FD':
        sys.exit('mkstate: %s is not a feed.bin' % path)
    off, table, players, W, H = hb, None, None, 0, 0
    while off < len(f):
        typ, nb = struct.unpack_from('<II', f, off)
        p = off + 8
        if typ == 2 and table is None:
            _, caller, gen, w, h, full = struct.unpack_from('<QIIIII', f, p)
            if full and w * h > 0:
                table = [struct.unpack_from('<bbbbhhbBBBIbbBB', f, p + 28 + 20 * i) for i in range(w * h)]
                W, H = w, h
        if typ == 6:
            _, caller, count = struct.unpack_from('<QII', f, p)
            players = players or {}
            for i in range(count):
                row = struct.unpack_from('<bbBBiiiiIiI', f, p + 16 + 32 * i)
                players.setdefault(row[0], row)
        off = p + nb
    return W, H, table, list((players or {}).values())


def ice_triangles(path):
    """The bundle's ice member (offline-scene-harness.md section 14: magic C5IC) as world triangles: each vertex's
    R16G16_SNORM position mapped from [-1, 1] into the mesh's box (Ice+0xFF1C, minimap-server.md 2.3 layer 5), packed as
    the C5MM ice records (3 x f32 x, y)."""
    b = open(path, 'rb').read()
    if b[:4] != b'C5IC':
        sys.exit('mkstate: %s is not an ice member' % path)
    _, _, vbb, ibb, cc, fb, fv = struct.unpack_from('<7I', b, 16)
    f0 = 44
    x0, y0, x1, y1 = struct.unpack_from('<4f', b, f0 + 0xFF1C - 0xFE80)
    chunks = [struct.unpack_from('<4fIIi', b, f0 + fb + 28 * i) for i in range(cc)]
    vb0 = f0 + fb + 28 * cc
    ib0 = vb0 + vbb
    nv = vbb // 8
    pos = []
    for i in range(nv):
        sx, sy = struct.unpack_from('<hh', b, vb0 + 8 * i)
        u, v = max(sx / 32767.0, -1.0), max(sy / 32767.0, -1.0)
        pos.append((x0 + (u + 1) * 0.5 * (x1 - x0), y0 + (v + 1) * 0.5 * (y1 - y0)))
    out = bytearray()
    for c in chunks:
        tri, start, base = c[4], c[5], c[6]
        idx = struct.unpack_from('<%dH' % (3 * tri), b, ib0 + 2 * start)
        for k in range(0, 3 * tri, 3):
            for j in range(3):
                out += struct.pack('<ff', *pos[base + idx[k + j]])
    return bytes(out)


def colours_from_db(db, players):
    c = sqlite3.connect('file:%s?mode=ro' % db, uri=True)
    rgba = {r[0]: r[1:] for r in c.execute('select Type, Red, Green, Blue, Alpha from Colors')}
    pc = {r[0]: (r[1], r[2]) for r in c.execute('select ID, PrimaryColor, SecondaryColor from PlayerColors')}
    out, names = {}, {}

    def byte4(name):
        r, g, b, _ = rgba[name]
        # the database's value as a float32 times 255, truncated (2.1): (255, 169, 13) for Assyria's icon, not 12
        return tuple(int(struct.unpack('<f', struct.pack('<f', v))[0] * 255) & 255 for v in (r, g, b)) + (255,)
    for row in players:
        player, team, alive, flags, colour = row[0], row[1], row[2], row[3], row[4]
        if colour not in pc:
            continue
        prim, sec = pc[colour]
        if flags & 1:     # a city-state: the two swapped (2.1)
            out[player] = (byte4(sec), byte4(prim))
            names[player] = (sec, prim)
        else:
            out[player] = (byte4(prim), byte4(sec))
            names[player] = (prim, sec)
    return out, names


def cities_from_picture(st, rect, pic):
    """City plots: the centre of each 8-connected cluster of texels exactly equal to an owner's colour A, on a land
    plot of that owner (the recording has no city list)."""
    m, panel = st['map'], st['panel']
    W, H = m['w'], m['h']
    xmin, ymin, xmax, ymax = rect
    px = pic.load()
    cities = []
    for p, (a, _) in sorted(st['colours'].items()):
        owned = {i for i, pl in enumerate(st['plots']) if pl[2] == p and pl[0] == 0}
        if not owned:
            continue
        hits = {(x, y) for y in range(panel[1]) for x in range(panel[2], panel[2] + panel[3])
                if px[x, y][:3] == a[:3]}
        seen = set()
        for start in sorted(hits):
            if start in seen:
                continue
            stack, cl = [start], []
            seen.add(start)
            while stack:
                x, y = stack.pop()
                cl.append((x, y))
                for dx in (-1, 0, 1):
                    for dy in (-1, 0, 1):
                        n = (x + dx, y + dy)
                        if n in hits and n not in seen:
                            seen.add(n)
                            stack.append(n)
            cx = sum(x + 0.5 for x, _ in cl) / len(cl)
            cy = sum(y + 0.5 for _, y in cl) / len(cl)
            wx = xmin + (cx - panel[2]) / panel[3] * (xmax - xmin)
            wy = ymax - cy / panel[1] * (ymax - ymin)
            row = int(round((wy + m['oy']) / ROW))
            best = None
            for r in (row - 1, row, row + 1):
                if not 0 <= r < H:
                    continue
                for col in range(W):
                    x, y = plot_world(m, col, r)
                    d = (x - wx) ** 2 + (y - wy) ** 2
                    if best is None or d < best[0]:
                        best = (d, r * W + col)
            if best and best[1] in owned and math.sqrt(best[0]) < 40.0:
                if (best[1], p) not in cities:
                    cities.append((best[1], p))
    return cities


def frame_from_camera(cam, z):
    """minimap-server.md 2.6: the four clip corners' rays from the eye met with z (corner order 0 near-left, 1 far-left,
    2 near-right, 3 far-right), as render/src/minimap groundCorners and server/evidence/5201/check_panel.py."""
    inv = cam['inv_views'][0]
    p = cam['proj']
    eye = inv[3][:3]
    out = []
    for nx, ny in ((-1, -1), (-1, 1), (1, -1), (1, 1)):
        v = [nx / p[0][0], ny / p[1][1], -1.0, 0.0]
        d = [sum(v[k] * inv[k][j] for k in range(4)) for j in range(3)]
        t = (z - eye[2]) / d[2]
        out.append((eye[0] + t * d[0], eye[1] + t * d[1]))
    return out


def huge_states(a):
    W, H, table, players = read_feed(os.path.join(a.bundle, 'feed.bin'))
    if (W, H) != (128, 80) or not table or not players:
        sys.exit('mkstate: the bundle feed has no 128 x 80 table and PLAYERS record')
    plots = []
    for r in table:
        terrain, ptype, owner, fow = r[0], r[1], r[6], r[8]
        cls = 1 if terrain == 5 else (2 if terrain == 6 else 0)
        flags = (1 if ptype == 0 else 0) | (2 if fow & 1 else 0)
        river = r[9] if r[13] & 4 else 0
        plots.append((cls, flags, owner if cls == 0 else -1, river))
    db = glob.glob(os.path.join(a.bundle, 'units', '*.db'))
    if not db:
        sys.exit('mkstate: no database copy in the bundle (units/*.db)')
    colours, names = colours_from_db(db[0], players)
    m = {'w': W, 'h': H, 'wrap': True, 'gw_w': 64.0 * W, 'gw_h': ROW * H, 'ox': 32.0 * W, 'oy': ROW * H / 2}
    st = {'map': m, 'panel': (320, 190, 0, 320), 'box': (-1, 0, 126, 79), 'plots': plots, 'colours': colours}
    ices = glob.glob(os.path.join(a.bundle, 'ice', '*.ice'))
    st['ice'] = ice_triangles(ices[0]) if ices else b''
    wtaps = sorted(glob.glob(os.path.join(a.bundle, 'water', '*.wtap')))
    if wtaps and not a.no_rivers:   # ticket 5207: the River mesh of the water tap (the newest load's)
        st['river'] = river_triangles(wtaps[-1])
        print('mkstate: huge: the River mesh of %s: %d triangles' % (os.path.basename(wtaps[-1]), len(st['river']) // 24))
    rect = view_rect(m, st['panel'], st['box'])
    ox, oy = PANEL_AT
    load = Image.open(os.path.join(a.stock2, 'panel_load.png')).convert('RGB').crop((ox, oy, ox + 320, oy + 190))
    st['cities'] = cities_from_picture(st, rect, load)
    print('mkstate: huge: %d players with colours, %d city plots from the load picture, %d ice triangles; rect x %.2f..%.2f'
          ' y %.2f..%.2f' % (len(colours), len(st['cities']), len(st['ice']) // 24, rect[0], rect[2], rect[1], rect[3]))
    for p in sorted(names):
        print('  player %2d: A %s %s, B %s %s' % (p, names[p][0], colours[p][0][:3], names[p][1], colours[p][1][:3]))
    for name, shot, camf in (('huge_load', 'panel_load.png', 'load_camera.json'), ('huge_click1', 'click1.png', 'click1_camera.json'),
                             ('huge_click2', 'click2.png', 'click2_camera.json')):
        cam = json.load(open(os.path.join(a.stock2, camf)))
        s2 = dict(st)
        s2['frame'] = [frame_from_camera(cam, a.water)]
        write_c5mm(os.path.join(a.out, name + '.c5mm'), s2)
        img = Image.open(os.path.join(a.stock2, shot)).convert('RGB').crop((ox, oy, ox + 320, oy + 190))
        write_ref(os.path.join(a.out, name + '.ref'), img)
        print('mkstate: wrote %s (frame corners %s)' % (name, ', '.join('%.0f,%.0f' % c for c in s2['frame'][0])))


def small_state(a):
    W, H = 66, 42
    m = {'w': W, 'h': H, 'wrap': True, 'gw_w': 64.0 * W, 'gw_h': ROW * H, 'ox': 32.0 * W, 'oy': ROW * H / 2}
    plots = [(2, 0, -1, 0)] * (W * H)
    explored = [(x, y) for x in range(42, 50) for y in range(20, 26)]
    for x, y in explored:
        plots[y * W + x] = (2, 2, -1, 0)
    st = {'map': m, 'panel': (320, 190, 3, 314), 'box': (11, 20, 49, 25), 'plots': plots, 'colours': {}, 'cities': []}
    rect = view_rect(m, st['panel'], st['box'])
    ox, oy = PANEL_AT
    img = Image.open(os.path.join(a.shots0552, 'c5h-a-s-revealed.png')).convert('RGB').crop((ox, oy, ox + 320, oy + 190))
    # mask: leave out every texel within 1.5 plots of an explored area (the revealed block; the start area 11..17 x
    # 20..25 whose explored plots were not recorded) and the panel's lowest rows below the map
    mask = bytearray(320 * 190)
    areas = [(41, 50, 19, 26), (10, 18, 19, 26)]
    xmin, ymin, xmax, ymax = rect
    for py in range(190):
        for px in range(320):
            wx = xmin + (px + 0.5 - 3) / 314 * (xmax - xmin)
            wy = ymax - (py + 0.5) / 190 * (ymax - ymin)
            row = (wy + m['oy']) / ROW
            col = (wx + m['ox'] - 32.0 - 32.0 * (int(round(row)) & 1)) / 64.0
            keep = True
            for c0, c1, r0, r1 in areas:
                if c0 - 1 <= col <= c1 + 1 and r0 - 1 <= row <= r1 + 1:
                    keep = False
            mask[py * 320 + px] = 1 if keep else 0
    write_c5mm(os.path.join(a.out, 'small_revealed.c5mm'), st)
    write_ref(os.path.join(a.out, 'small_revealed.ref'), img)
    open(os.path.join(a.out, 'small_revealed.mask'), 'wb').write(bytes(mask))
    print('mkstate: wrote small_revealed (rect x %.2f..%.2f y %.2f..%.2f, %d of 60800 texels compared)'
          % (rect[0], rect[2], rect[1], rect[3], sum(mask)))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--out', required=True)
    ap.add_argument('--bundle', required=True)
    ap.add_argument('--stock2', required=True)
    ap.add_argument('--shots0552')
    ap.add_argument('--water', type=float, default=10.1167, help='the grid water height of the huge save (2.6)')
    ap.add_argument('--no-rivers', action='store_true',
                    help='leave the water member out (file form 1 states, the stand-in river layer: 5202 to 5206)')
    a = ap.parse_args()
    os.makedirs(a.out, exist_ok=True)
    huge_states(a)
    if a.shots0552:
        small_state(a)
    print('mkstate: OK')


if __name__ == '__main__':
    main()
