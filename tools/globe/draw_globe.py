#!/usr/bin/env python3
"""Pictures of a globe map from dump_map.lua's output: both poles from straight above and the equator from two sides.

    draw_globe.py OUT.png LABEL=DUMP.json [LABEL=DUMP.json ...] [--title TEXT] [--size PIXELS]

One row per dump, each disc one hemisphere in orthographic projection. Rings stand at 30 and 60 degrees of latitude.
Prints what the picture shows in numbers: land share by belts of latitude.
"""
import argparse, json
import numpy as np
from PIL import Image, ImageDraw, ImageFont

COLOURS = {'GRASS': (92, 142, 62), 'PLAINS': (170, 158, 82), 'DESERT': (226, 204, 140), 'TUNDRA': (140, 132, 116),
           'SNOW': (240, 244, 248), 'COAST': (84, 146, 190), 'OCEAN': (32, 70, 122)}
ICE = (200, 228, 244)


def load(path):
    d = json.load(open(path))
    while 'plots' not in d:  # the host wraps what the probe returned
        d = next(v for v in (d.values() if isinstance(d, dict) else d) if isinstance(v, (dict, list)))
    if not d['globe']:
        raise SystemExit(f'{path}: a flat map, no globe')
    rows = np.array([[float(v) for v in r.split()] for r in d['plots'].split(';')])
    return d, rows


def colours(d, rows):
    terrain = {int(k): v.replace('TERRAIN_', '') for k, v in d['terrains'].items()}
    feature = {int(k): v.replace('FEATURE_', '') for k, v in d['features'].items()}
    out = np.zeros((len(rows), 3))
    for i, r in enumerate(rows):
        plot, t, f = int(r[2]), terrain.get(int(r[3]), 'OCEAN'), feature.get(int(r[4]), '')
        c = np.array(COLOURS.get(t, (255, 0, 255)), float)
        if f in ('FOREST', 'JUNGLE'):
            c = c * 0.45 + np.array((24, 74, 34)) * 0.55
        elif f == 'MARSH':
            c = c * 0.6 + np.array((60, 110, 100)) * 0.4
        elif f == 'ICE':
            c = np.array(ICE, float)
        if plot == 0:
            c = np.array((88, 80, 78), float) if t != 'SNOW' else np.array((150, 150, 156), float)
        elif plot == 1:
            c = c * 0.78
        out[i] = c
    return out


BLOCK, NEAR = 4, 14


def nearest_two(pos, p, inside):
    """The two nearest cells of every direction in the disc and the distances to them. Pixels of one small block share
    a short list of candidates, the cells nearest the block's middle."""
    pos = pos.astype('float32')
    size = inside.shape[0]
    by, bx = np.nonzero(inside)
    block = (by // BLOCK) * (size // BLOCK + 1) + bx // BLOCK
    _, of = np.unique(block, return_inverse=True)
    count = np.bincount(of)
    middle = np.stack([np.bincount(of, p[:, k]) / count for k in range(3)], 1).astype('float32')
    near = np.argpartition(-(middle @ pos.T), NEAR, axis=1)[:, :NEAR]
    cand = near[of]
    v = np.einsum('ij,ikj->ik', p.astype('float32'), pos[cand])
    order = np.argsort(-v, axis=1)[:, :2]
    return np.sqrt(np.clip(2 - 2 * np.take_along_axis(v, order, 1), 0, None)), np.take_along_axis(cand, order, 1)


SEEN = {}  # maps of one size have the same cells: look them up once per view


def disc(pos, col, right, up, toward, size):
    ax = (np.arange(size) + 0.5) / size * 2 - 1
    u, v = np.meshgrid(ax * 1.02, -ax * 1.02)
    rr = u * u + v * v
    inside = rr < 1
    w = np.sqrt(np.clip(1 - rr, 0, None))
    p = u[..., None] * right + v[..., None] * up + w[..., None] * toward
    key = (pos.tobytes(), toward.tobytes(), size)
    if key not in SEEN:
        SEEN[key] = nearest_two(pos, p[inside], inside)
    dist, idx = SEEN[key]
    c = col[idx[:, 0]].copy()
    c[dist[:, 1] - dist[:, 0] < 0.0035] *= 0.88  # the sides of the cells
    lat = np.degrees(np.arcsin(np.clip(p[inside][:, 2], -1, 1)))
    for ring in (30, 60):
        c[np.abs(np.abs(lat) - ring) < 0.18] = (220, 60, 60)
    img = np.full((size, size, 3), 18.0)
    img[inside] = c * (0.72 + 0.28 * w[inside])[:, None]
    return Image.fromarray(img.clip(0, 255).astype('uint8'))


def main():
    a = argparse.ArgumentParser()
    a.add_argument('out'); a.add_argument('dumps', nargs='+'); a.add_argument('--title', default=''); a.add_argument('--size', type=int, default=620)
    a = a.parse_args()
    s, head, gap = a.size, 62, 14
    names = ['North pole', 'South pole', 'Side', 'Other side']
    X, Y, Z = np.eye(3)
    views = [(X, Y, Z), (X, -Y, -Z), (Y, Z, X), (-Y, Z, -X)]
    top = 40 if a.title else 0
    img = Image.new('RGB', (4 * s + 5 * gap, top + len(a.dumps) * (s + head + gap)), (18, 18, 18))
    dr = ImageDraw.Draw(img)
    font = ImageFont.load_default(20)
    small = ImageFont.load_default(max(11, min(18, s // 18)))
    if a.title:
        dr.text((gap, 8), a.title, font=font, fill=(255, 255, 255))
    for n, spec in enumerate(a.dumps):
        label, path = spec.split('=', 1)
        d, rows = load(path)
        pos = rows[:, 7:10]
        col = colours(d, rows)
        land = (rows[:, 2] != 3).mean()
        y0 = top + n * (s + head + gap)
        dr.text((gap, y0 + 6), f'{label}  |  {len(rows):,} cells  |  {land:.0%} land', font=font, fill=(255, 255, 255))
        for k, (name, view) in enumerate(zip(names, views)):
            x0 = gap + k * (s + gap)
            dr.text((x0 + s / 2, y0 + 44), name, font=small, fill=(190, 190, 190), anchor='mm')
            img.paste(disc(pos, col, *view, s), (x0, y0 + head))
        lat, land = np.degrees(np.arcsin(pos[:, 2])), rows[:, 2] != 3
        belts = [(-90, -75), (-75, -60), (-60, -30), (-30, 30), (30, 60), (60, 75), (75, 90.1)]
        print(f'{label}: GP({d["globe"]},0) land {land.mean():.1%} | ' + ' '.join(f'{lo:.0f}..{hi:.0f}: {land[(lat >= lo) & (lat < hi)].mean():.0%}' for lo, hi in belts))
    img.save(a.out)


if __name__ == '__main__':
    main()
