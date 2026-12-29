#!/usr/bin/env python3
"""Models Terragen's built-in trees, bushes, grass and rocks, each with its own lighter detail levels.

    python3 Tools/make_meshes.py <output folder>

Colours are painted on the vertices, so these need no textures and cost next to nothing to draw. The alpha channel
holds how far the wind moves a point. Units are cm, Z is up.
Files are read by the TerragenDev commandlet: see ReadMesh in Source/TerragenDev/Private/TerragenContent.cpp.
"""
import struct
import sys
from pathlib import Path

import numpy as np

UP = np.array([0, 0, 1.0])


def rgb(text):
    return np.array([int(text[i:i + 2], 16) for i in (1, 3, 5)]) / 255


def unit(v):
    v = np.asarray(v, float)
    return v / np.maximum(np.linalg.norm(v, axis=-1, keepdims=True), 1e-9)


class Shape:
    """Triangles with a normal, colour and sway for every corner"""

    def __init__(self):
        self.p, self.n, self.c, self.i = [], [], [], []
        self.count = 0

    def add(self, points, normals, colors, sway, triangles):
        points = np.atleast_2d(points).astype(float)
        k = len(points)
        colors = np.broadcast_to(colors, (k, 3))
        self.p.append(points)
        self.n.append(unit(np.broadcast_to(normals, (k, 3))))
        self.c.append(np.concatenate([np.clip(colors, 0, 1), np.broadcast_to(np.reshape(sway, (-1, 1)), (k, 1))], 1))
        self.i.append(np.asarray(triangles).reshape(-1, 3) + self.count)
        self.count += k

    def bytes(self):
        p, n, c, i = (np.concatenate(x) for x in (self.p, self.n, self.c, self.i))
        return struct.pack('<ii', len(p), len(i)) + p.astype('<f4').tobytes() + n.astype('<f4').tobytes() \
            + np.rint(np.clip(c, 0, 1) * 255).astype(np.uint8).tobytes() + i.astype('<i4').tobytes()


def ball(level):
    """Points and triangles of a round ball made of 20 * 4^level triangles"""
    g = (1 + 5 ** 0.5) / 2
    p = [(-1, g, 0), (1, g, 0), (-1, -g, 0), (1, -g, 0), (0, -1, g), (0, 1, g), (0, -1, -g), (0, 1, -g), (g, 0, -1), (g, 0, 1), (-g, 0, -1), (-g, 0, 1)]
    p = [tuple(unit(x)) for x in p]
    t = [(0, 11, 5), (0, 5, 1), (0, 1, 7), (0, 7, 10), (0, 10, 11), (1, 5, 9), (5, 11, 4), (11, 10, 2), (10, 7, 6), (7, 1, 8),
         (3, 9, 4), (3, 4, 2), (3, 2, 6), (3, 6, 8), (3, 8, 9), (4, 9, 5), (2, 4, 11), (6, 2, 10), (8, 6, 7), (9, 8, 1)]
    for _ in range(level):
        middle, split = {}, []

        def half(a, b):
            key = (min(a, b), max(a, b))
            if key not in middle:
                middle[key] = len(p)
                p.append(tuple(unit(np.add(p[a], p[b]))))
            return middle[key]
        for a, b, c in t:
            ab, bc, ca = half(a, b), half(b, c), half(c, a)
            split += [(a, ab, ca), (b, bc, ab), (c, ca, bc), (ab, bc, ca)]
        t = split
    return np.array(p), np.array(t)


def tube(shape, path, radii, sides, color, sway, dark=1.0):
    """A bent, tapering pipe: trunks and branches"""
    path = np.asarray(path, float)
    along = unit(np.gradient(path, axis=0))
    angle = np.arange(sides) * 2 * np.pi / sides
    points, normals, colors, sways = [], [], [], []
    for k in range(len(path)):
        a = unit(np.cross(along[k], [0.13, 0.97, 0.21]))
        b = np.cross(along[k], a)
        out = np.cos(angle)[:, None] * a + np.sin(angle)[:, None] * b
        points.append(path[k] + out * radii[k])
        normals.append(out)
        colors.append(np.tile(color * np.interp(k / (len(path) - 1), [0, 0.12, 1], [0.7, 1, dark]), (sides, 1)))
        sways.append(np.full(sides, sway[k]))
    t = []
    for k in range(len(path) - 1):
        for s in range(sides):
            a, b, c, d = k * sides + s, k * sides + (s + 1) % sides, (k + 1) * sides + s, (k + 1) * sides + (s + 1) % sides
            t += [(a, c, b), (b, c, d)]
    shape.add(np.concatenate(points), np.concatenate(normals), np.concatenate(colors), np.concatenate(sways), t)


def leaf(shape, at, normal, heading, length, width, color, sway, shading):
    """A pointed leaf of two triangles, folded a little along the middle"""
    normal, side = unit(normal), unit(np.cross(normal, heading))
    ahead = np.cross(side, normal)
    p = np.array([at - ahead * length / 2, at + side * width / 2 - normal * width * 0.18, at + ahead * length / 2, at - side * width / 2 - normal * width * 0.18])
    shape.add(p, shading, np.array([0.86, 1, 1.1, 1])[:, None] * color, sway, [(0, 1, 2), (0, 2, 3)])


def frond(shape, bone, side, width, teeth, normal, color, sway, forward=0.0, dark=0.6):
    """One solid saw-edged branch. bone(u) is its spine from 0 to 1, width(u) how far the teeth reach to each side."""
    p, c, w, t = [], [], [], []
    for q in range(teeth):
        u0, u1 = q / teeth, (q + 1) / teeth
        ut = min(1, u0 + 0.72 / teeth)
        for sign in (-1, 1):
            m = len(p)
            p += [bone(u0), bone(u1), bone(ut + forward / teeth) + side * sign * width(ut), bone(u0) + side * sign * width(u0) * 0.5]
            c += [dark + (1 - dark) * 0.6 * u0, dark + (1 - dark) * 0.6 * u1, 1.12, dark + (1 - dark) * 0.5]
            w += [u0, u1, min(1, ut + 0.15), u0]
            t += [(m, m + 1, m + 2), (m, m + 2, m + 3)] if sign < 0 else [(m, m + 2, m + 1), (m, m + 3, m + 2)]
    shape.add(np.array(p), normal, np.array(c)[:, None] * color, sway(np.array(w)), t)


def foliage(shape, rng, blobs, count, size, palette, core_level, center, spread, sway=(0.45, 1.0), leaves=3, core=0.62, bottom=0.68):
    """Leaves over the surface of a cloud of balls, with dark balls inside so the sky does not show through"""
    centers, radii = np.array([b[0] for b in blobs], float), np.array([b[1] for b in blobs], float)
    low, high = (centers[:, 2] - radii).min(), (centers[:, 2] + radii).max()

    def light(p):
        inner = np.clip(np.linalg.norm((p - center) / spread, axis=-1), 0, 1)
        return (bottom + (1 - bottom) * np.clip((p[..., 2] - low) / (high - low), 0, 1)) * (0.72 + 0.28 * inner)
    if core_level is not None:
        bp, bt = ball(core_level)
        for c, r in zip(centers, radii):
            bumps = np.sin(bp @ [4.1, 2.3, 3.7] + c[0]) * np.sin(bp @ [-2.9, 4.7, 1.9] + c[1])
            p = c + bp * r * (0.8 + 0.09 * bumps)[:, None]
            shape.add(p, unit(bp + 0.5 * (p - center) / spread), palette[0] * core * light(p)[:, None] * 1.5, sway[0], bt[:, ::-1])
    weights = radii ** 2 / (radii ** 2).sum()
    for _ in range(count):
        b = rng.choice(len(radii), p=weights)
        d = unit(rng.normal(size=3) + 0.8 * unit(centers[b] - center + 1e-3) + [0, 0, 0.25])
        at = centers[b] + d * radii[b] * rng.uniform(0.8, 1.06)
        # Leaves buried in a neighbouring ball would never be seen
        if any(np.linalg.norm(at - centers[k]) < radii[k] * 0.78 for k in range(len(radii)) if k != b):
            continue
        shading = unit(0.8 * d + 0.5 * (at - center) / spread + 0.2 * UP)
        color = palette[rng.integers(len(palette))] * rng.uniform(0.9, 1.1) * light(at)
        turn = unit(np.cross(d, rng.normal(size=3)))
        for k in range(leaves):
            a = (k - (leaves - 1) / 2) * 0.95
            heading = turn * np.cos(a) + np.cross(d, turn) * np.sin(a)
            leaf(shape, at + heading * size * 0.42 * (leaves > 1), d + rng.normal(size=3) * 0.35, heading, size * rng.uniform(0.85, 1.15), size * 0.55, color, rng.uniform(*sway), shading)


def curve(rng, height, lean, points):
    t = np.linspace(0, 1, points)
    side = unit([*rng.normal(size=2), 0])
    return np.stack([side[0] * lean * t ** 1.6, side[1] * lean * t ** 1.6, t * height], 1)


def broadleaf(seed, height, crown, trunk, palette, bark):
    """A round-crowned tree at four levels of detail"""
    palette, bark = [rgb(c) for c in palette], rgb(bark)
    rng = np.random.default_rng(seed)
    stem = curve(rng, height * 0.72, height * 0.06, 7)
    top = stem[-1]
    blobs, tips = [], []
    for k in range(9):
        a = k * 2.4 + rng.uniform(-0.3, 0.3)
        level = rng.uniform(0.42, 0.92) if k else 0.98
        out = crown * (0.62 - 0.45 * abs(level - 0.55)) * (0 if k == 0 else 1)
        c = np.array([np.cos(a) * out + top[0] * level, np.sin(a) * out + top[1] * level, height * level - crown * 0.32])
        blobs.append((c, crown * rng.uniform(0.34, 0.46)))
        tips.append(c)
    center = np.mean([b[0] for b in blobs], 0)
    spread = np.array([crown, crown, height * 0.38])
    out = []
    for sides, rings, limbs, count, size, leaves, core in ((8, 7, 7, 640, 43, 3, 1), (6, 4, 4, 620, 70, 1, 0), (4, 3, 0, 180, 118, 1, 0), (3, 2, 0, 28, 215, 1, 0)):
        r = np.random.default_rng(seed + 100)
        s = Shape()
        path = stem[np.linspace(0, 6, rings).round().astype(int)]
        t = path[:, 2] / stem[-1, 2]
        tube(s, path, trunk * (1 - 0.72 * t) + trunk * 0.7 * np.exp(-t * 26), sides, bark, 0.3 * t ** 1.5, 0.6)
        for k in range(1, 1 + limbs):
            begin = stem[2 + k % 3]
            tube(s, [begin, (begin + tips[k]) / 2 + UP * crown * 0.04, tips[k]], [trunk * 0.38, trunk * 0.24, trunk * 0.08], 4 if sides > 6 else 3, bark * 0.8, [0.12, 0.25, 0.4], 0.6)
        foliage(s, r, blobs if len(out) < 3 else blobs[:1] + blobs[2:8:2], count, size, palette, core, center, spread, leaves=leaves)
        out.append(s)
    return out, ('capsule', trunk * 1.15, height * 0.45)


def pine(seed, height, reach, trunk, palette, bark, bare=0.12, ragged=0.15):
    """A conifer: rings of drooping, saw-edged branches"""
    palette, bark = [rgb(c) for c in palette], rgb(bark)
    rng = np.random.default_rng(seed)
    stem = curve(rng, height, height * 0.03, 6)
    out = []
    for sides, rings, around, teeth, cones in ((7, 20, 10, 4, 8), (5, 13, 8, 2, 6), (4, 9, 6, 1, 5), (3, 0, 0, 0, 5)):
        r = np.random.default_rng(seed + 50)
        s = Shape()
        path = stem[[0, 1, 3, 5]] if sides > 3 else stem[[0, 5]]
        t = path[:, 2] / height
        tube(s, path, trunk * (1 - 0.93 * t) + trunk * 0.5 * np.exp(-t * 30), sides, bark, 0.35 * t ** 1.5, 0.5)
        where = lambda level: np.array([np.interp(level, stem[:, 2] / height, stem[:, k]) for k in range(3)])
        # A dark inner cone keeps the sky from showing through
        layers = 3 if sides > 3 else 4
        for k in range(layers):
            low, high = bare + (1 - bare) * k / layers, min(1, bare + (1 - bare) * (k + 1.55) / layers)
            wide = reach * (1 - (k / layers) ** 1.15) * (0.3 if sides > 3 else 0.86)
            a = np.arange(cones) * 2 * np.pi / cones + k
            ring = where(low) + np.stack([np.cos(a), np.sin(a), 0 * a], 1) * wide
            tip = where(high)
            p = np.concatenate([ring, [tip]])
            n = unit(np.concatenate([np.stack([np.cos(a), np.sin(a), 0 * a + 0.35], 1), [UP]]))
            c = palette[0] * np.r_[np.full(cones, 0.5 if sides > 3 else 0.72), 0.65 if sides > 3 else 1.0][:, None]
            s.add(p, n, c, np.r_[np.full(cones, 0.25 + 0.3 * low), 0.35 + 0.3 * high], [(k2, (k2 + 1) % cones, cones) for k2 in range(cones)])
        for ring in range(rings):
            level = bare + (0.985 - bare) * (ring / (rings - 1)) ** 0.92
            long = reach * ((1 - level) / (1 - bare)) ** 0.85 + reach * 0.07
            for k in range(around if level < 0.9 else 5):
                a = 2 * np.pi * k / around + ring * 2.4 + r.uniform(-0.25, 0.25)
                d = np.array([np.cos(a), np.sin(a), 0])
                side = np.array([-d[1], d[0], 0])
                size = long * r.uniform(1 - ragged * 2, 1 + ragged)
                begin = where(level) + UP * r.uniform(-0.02, 0.02) * height
                color = palette[r.integers(len(palette))] * r.uniform(0.88, 1.12) * (0.78 + 0.3 * level)
                bone = lambda u: begin + d * size * u + UP * size * (0.10 * u - 0.42 * u * u)
                broad = size * {4: 0.34, 2: 0.4, 1: 0.44}[teeth]
                frond(s, bone, side, lambda u: broad * (1 - 0.8 * u) * min(1, 0.55 + 2.2 * u), teeth, unit(0.55 * d + 0.85 * UP), color,
                      lambda w: (0.25 + 0.5 * w) * (0.5 + 0.5 * level), 0.5, 0.58)
        out.append(s)
    return out, ('capsule', trunk * 1.1, height * 0.5)


def bush(seed, size, palette, squash=0.75, leaf_size=15):
    palette = [rgb(c) for c in palette]
    rng = np.random.default_rng(seed)
    blobs = [(np.array([0, 0, size * 0.42 * squash]), size * 0.42)]
    for k in range(5):
        a = k * 1.26 + rng.uniform(-0.3, 0.3)
        blobs.append((np.array([np.cos(a) * size * 0.34, np.sin(a) * size * 0.34, size * rng.uniform(0.2, 0.42) * squash]), size * rng.uniform(0.24, 0.34)))
    out = []
    for count, scale, leaves, core in ((300, 1.2, 3, 1), (240, 2.0, 1, 0), (80, 3.3, 1, 0), (16, 5.6, 1, 0)):
        s = Shape()
        foliage(s, np.random.default_rng(seed + 9), blobs if core else blobs[:4], count, leaf_size * scale, palette, core, np.array([0, 0, size * 0.25]), np.array([size * 0.6, size * 0.6, size * 0.6]), (0.15, 0.4), leaves, 0.55, 0.62)
        out.append(s)
    return out, None


def grass(seed, height, radius, palette, blades, heads=None):
    """A tuft of bent blades. Heads adds a few small flowers."""
    palette = [rgb(c) for c in palette]
    out = []
    for share, wide, segments in ((1, 1, 2), (0.45, 1.9, 1), (0.2, 3.4, 1)):
        rng = np.random.default_rng(seed)
        s = Shape()
        for _ in range(max(3, int(blades * share))):
            a, b = rng.uniform(0, 2 * np.pi, 2)
            root = np.array([np.cos(a), np.sin(a), 0]) * radius * rng.random() ** 0.6
            lean = np.array([np.cos(b), np.sin(b), 0]) * rng.uniform(0.15, 0.6) + unit(root + 1e-3) * 0.35
            tall, w = height * rng.uniform(0.55, 1.1), wide * height * 0.028
            side = unit(np.cross(lean, UP)) * w
            color = palette[rng.integers(len(palette))] * rng.uniform(0.9, 1.1)
            at = lambda u: root + lean * tall * u ** 1.8 + UP * tall * (u - 0.16 * u * u)
            n = unit(UP + 0.45 * unit(root + 1e-3) + 0.2 * lean)
            if segments == 2:
                p = [at(0) - side, at(0) + side, at(0.55) - side * 0.75, at(0.55) + side * 0.75, at(1)]
                s.add(p, n, np.array([0.5, 0.5, 0.88, 0.88, 1.15])[:, None] * color, [0, 0, 0.35, 0.35, 1], [(0, 2, 1), (1, 2, 3), (2, 4, 3)])
            else:
                s.add([at(0) - side, at(0) + side, at(1)], n, np.array([0.55, 0.55, 1.1])[:, None] * color, [0, 0, 1], [(0, 2, 1)])
        if heads:
            for _ in range(max(2, int(6 * share))):
                a = rng.uniform(0, 2 * np.pi)
                foot = np.array([np.cos(a), np.sin(a), 0]) * radius * rng.random() ** 0.5
                top = foot * 1.25 + UP * height * rng.uniform(0.75, 1.15)
                r = height * 0.075 * (1 + 0.6 * (share < 1))
                s.add([foot - [0.35, 0, 0], foot + [0.35, 0, 0], top], UP, palette[0] * 0.8, [0, 0, 0.8], [(0, 2, 1)])
                ring = np.array([[np.cos(q), np.sin(q), 0.25] for q in np.arange(5) * 2 * np.pi / 5]) * r
                s.add(np.concatenate([[top], top + ring]), UP, np.r_[0.75, np.ones(5)][:, None] * rgb(heads[rng.integers(len(heads))]), 0.8, [(0, k + 1, (k + 1) % 5 + 1) for k in range(5)])
        out.append(s)
    return out, None


def fern(seed, size, palette):
    palette = [rgb(c) for c in palette]
    out = []
    for fronds, teeth in ((11, 7), (9, 3), (7, 1)):
        rng = np.random.default_rng(seed)
        s = Shape()
        for k in range(fronds):
            a = 2 * np.pi * k / fronds + rng.uniform(-0.25, 0.25)
            d, side = np.array([np.cos(a), np.sin(a), 0]), np.array([-np.sin(a), np.cos(a), 0])
            long, rise = size * rng.uniform(0.75, 1.1), rng.uniform(0.85, 1.25)
            bone = lambda u: d * long * (0.06 + 0.9 * u) + UP * long * rise * (1.15 * u - 0.95 * u * u)
            color = palette[rng.integers(len(palette))] * rng.uniform(0.88, 1.12)
            broad = long * {7: 0.2, 3: 0.22, 1: 0.2}[teeth]
            frond(s, bone, side, lambda u: broad * np.sin(np.pi * min(0.97, 0.12 + 0.84 * u)) ** 0.7, teeth, unit(UP + 0.35 * d), color, lambda w: 0.8 * w, 0.35, 0.5)
        out.append(s)
    return out, None


def lump(points, rng, size, cuts):
    """Turns a ball into a boulder: uneven, then sliced by flat faces"""
    h = np.ones(len(points))
    for k in range(5):
        w = rng.normal(size=3) * (1.2 + k * 1.1)
        h += 0.16 / (1 + k * 0.7) * np.sin(points @ w + rng.uniform(0, 6))
    p = points * h[:, None]
    for _ in range(cuts):
        n, d = unit(rng.normal(size=3)), rng.uniform(0.62, 0.92)
        p = p - np.maximum(p @ n - d, 0)[:, None] * n
    return p * size


def crisp_normals(points, triangles, angle=38):
    """A normal for each triangle corner: smooth over gentle bends, sharp over edges"""
    corners = points[triangles]
    face = np.cross(corners[:, 1] - corners[:, 0], corners[:, 2] - corners[:, 0])
    flat = unit(face)
    around = [[] for _ in points]
    for k, tri in enumerate(triangles):
        for v in tri:
            around[v].append(k)
    out = np.empty((len(triangles), 3, 3))
    for k, tri in enumerate(triangles):
        for c, v in enumerate(tri):
            near = np.array(around[v])
            out[k, c] = unit(face[near[flat[near] @ flat[k] > np.cos(np.radians(angle))]].sum(0))
    return out


def boulder(seed, size, tint, moss, levels=(3, 2, 1, 0), stones=1):
    """Colours tint the rock texture, with 0.5 leaving it as it is. Alpha is the amount of moss."""
    out, hull = [], None
    for level in levels:
        rng = np.random.default_rng(seed)
        bp, bt = ball(level)
        s = Shape()
        for k in range(stones):
            scale = np.array(size) * (1 if k == 0 else rng.uniform(0.35, 0.75))
            away = np.zeros(3) if k == 0 else np.array([*(unit(rng.normal(size=2)) * size[0] * rng.uniform(1.1, 2.2)), 0])
            p = lump(bp, rng, scale, 12) + away
            p[:, 2] += scale[2] * 0.6
            n = crisp_normals(p, bt).reshape(-1, 3)
            p2 = p[bt].reshape(-1, 3)
            rise = np.clip(p2[:, 2] / (scale[2] * 1.4), 0, 1)
            tone = tint * (0.5 + 0.55 * rise) * (1 + 0.12 * np.sin(p2 @ [0.07, 0.045, 0.1] + seed))
            grow = moss * np.clip((n[:, 2] - 0.55) * 3, 0, 1) * np.clip(0.75 + 0.6 * np.sin(p2 @ [0.05, -0.06, 0.03]), 0, 1)
            s.add(p2, n, np.repeat(tone[:, None], 3, 1), grow, np.arange(len(p2)).reshape(-1, 3)[:, ::-1])
            if k == 0 and level == min(levels):
                hull = p
        out.append(s)
    return out, ('hull', hull) if max(size) > 30 else None


# Which material a mesh uses. Everything else is painted.
MATERIAL = {'BoulderA': 1, 'BoulderB': 1, 'Pebbles': 1, 'DarkBoulder': 2}
LEAF = ['#74815A', '#7F8A60', '#6B7954', '#8A8F63']
NEEDLE = ['#5C6B56', '#66755E', '#53624F']
MESHES = {
    'BroadleafTreeA': lambda: broadleaf(11, 900, 300, 19, LEAF, '#7B6D5E'),
    'BroadleafTreeB': lambda: broadleaf(23, 1150, 270, 22, LEAF[:3], '#75695C'),
    'BroadleafTreeC': lambda: broadleaf(37, 560, 190, 11, ['#83895F', '#8F9267', '#78815A'], '#857667'),
    'PineTreeA': lambda: pine(5, 1300, 230, 18, NEEDLE, '#76675A'),
    'PineTreeB': lambda: pine(8, 950, 200, 15, NEEDLE, '#7B6D5E', 0.08, 0.2),
    'PineTreeC': lambda: pine(13, 480, 130, 8, ['#6A7A62', '#738269', '#61705A'], '#7B6D5E', 0.05),
    'LeafyBush': lambda: bush(3, 135, LEAF),
    'LowShrub': lambda: bush(6, 85, ['#717B5C', '#7D7E62', '#686F55'], 0.6, 11),
    'GrassTuft': lambda: grass(1, 36, 30, ['#7C8653', '#878C5B', '#717D4C', '#929160'], 28),
    'DryGrassTuft': lambda: grass(2, 44, 27, ['#9A9466', '#A69D6E', '#8C865B', '#828456'], 22),
    'MeadowFlowers': lambda: grass(4, 38, 30, ['#7C8653', '#717D4C', '#878C5B'], 16, ['#C9C3A8', '#B9A878', '#A79BAE']),
    'Fern': lambda: fern(5, 62, ['#6F7D57', '#7B875F', '#667450']),
    'BoulderA': lambda: boulder(4, (95, 78, 62), 0.5, 0.6),
    'BoulderB': lambda: boulder(9, (58, 66, 40), 0.48, 0.45),
    'DarkBoulder': lambda: boulder(15, (120, 88, 84), 0.52, 0.5),
    'Pebbles': lambda: boulder(21, (13, 11, 7), 0.5, 0, (1, 0), 4),
}


def write(folder, name, shapes, collision):
    with open(folder / f'{name}.mesh', 'wb') as f:
        f.write(struct.pack('<i', len(shapes)) + b''.join(s.bytes() for s in shapes))
        kind = collision[0] if collision else None
        if kind == 'capsule':
            f.write(struct.pack('<iff', 1, collision[1], collision[2]))
        elif kind == 'hull':
            f.write(struct.pack('<ii', 2, len(collision[1])) + collision[1].astype('<f4').tobytes())
        else:
            f.write(struct.pack('<i', 0))
        f.write(struct.pack('<i', MATERIAL.get(name, 0)))


if __name__ == '__main__':
    out = Path(sys.argv[1])
    out.mkdir(parents=True, exist_ok=True)
    for name, make in MESHES.items():
        shapes, collision = make()
        write(out, name, shapes, collision)
        print(f'{name:16}', ' '.join(f'{sum(len(i) for i in s.i):6}' for s in shapes), 'triangles')
