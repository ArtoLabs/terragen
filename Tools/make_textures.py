#!/usr/bin/env python3
"""Draws Terragen's built-in ground textures from nothing but numbers, so they carry no outside licence.

    python3 Tools/make_textures.py <output folder>

Every texture tiles. For each surface it writes:
    Name_Color.jpg    base colour
    Name_Normal.jpg   surface direction, the way Unreal reads it (green points down)
    Name_ORH.png      occlusion, roughness and height in red, green and blue
plus two helpers: Noise.png (soft patches) and Waves.png (water ripples).
"""
import sys
from concurrent.futures import ProcessPoolExecutor
from pathlib import Path

import numpy as np
from PIL import Image
from scipy import ndimage
from scipy.spatial import cKDTree

SIZE = 1024


def rgb(text):
    """'#9A9F78' as linear light"""
    c = np.array([int(text[i:i + 2], 16) for i in (1, 3, 5)]) / 255
    return np.where(c <= 0.04045, c / 12.92, ((c + 0.055) / 1.055) ** 2.4)


def fractal(rng, falloff, low=1, high=SIZE, size=SIZE, stretch=(1, 1)):
    """Tiling noise between 0 and 1. Low and high limit the number of bumps across the texture."""
    fx, fy = np.meshgrid(np.fft.fftfreq(size, 1 / size) * stretch[0], np.fft.fftfreq(size, 1 / size) * stretch[1])
    f = np.hypot(fx, fy)
    power = np.where((f >= low) & (f <= high), np.maximum(f, 1e-6) ** -falloff, 0)
    field = np.fft.ifft2(np.fft.fft2(rng.normal(size=(size, size))) * power).real
    ranks = np.interp(field, np.quantile(field, np.linspace(0, 1, 257)), np.linspace(0, 1, 257))
    return 0.5 * ranks + 0.5 * np.clip((field - field.mean()) / (5 * field.std()) + 0.5, 0, 1)


def blur(field, radius):
    return ndimage.gaussian_filter(field, radius, mode='wrap')


def step(low, high, x):
    t = np.clip((x - low) / (high - low), 0, 1)
    return t * t * (3 - 2 * t)


def cells(rng, count, squash=1.0):
    """Distance to the nearest and second nearest of some points, and which point it was. Tiles."""
    points = rng.random((count, 2))
    # Push points apart so stones have similar sizes
    for _ in range(4):
        around = np.concatenate([points + (dx, dy) for dx in (-1, 0, 1) for dy in (-1, 0, 1)])
        near = cKDTree(around).query(points, k=5)[1][:, 1:]
        points = (points - 0.18 * (around[near].mean(1) - points)) % 1
    around = np.concatenate([points + (dx, dy) for dx in (-1, 0, 1) for dy in (-1, 0, 1)])
    y, x = np.mgrid[0:SIZE, 0:SIZE] / SIZE
    warp = fractal(rng, 2, 3, 24), fractal(rng, 2, 3, 24)
    grid = np.stack([x + 0.03 * (warp[0] - 0.5), y + 0.03 * (warp[1] - 0.5)], -1).reshape(-1, 2)
    distance, index = cKDTree(around * (1, squash)).query(grid * (1, squash), k=2)
    distance = distance.reshape(SIZE, SIZE, 2) * np.sqrt(count)
    return distance[..., 0], distance[..., 1], index[:, 0].reshape(SIZE, SIZE) % count


def scatter(rng, height, color, count, length, width, palette, lift, curl=0.4, tip=0.35, shade=0.25, vein=0.0):
    """Drops flat shapes (blades, needles, leaves) onto the ground, later ones on top. Sizes in pixels."""
    palette = np.array([rgb(c) for c in palette])
    order = np.argsort(rng.random(count))
    for k in range(count):
        size, wide = length * rng.uniform(0.6, 1.3), width * rng.uniform(0.7, 1.3)
        reach = int(size / 2 + wide + 2)
        cx, cy, angle, bend = rng.random() * SIZE, rng.random() * SIZE, rng.random() * 2 * np.pi, rng.normal() * curl
        y, x = np.mgrid[-reach:reach + 1, -reach:reach + 1].astype(np.float32)
        along = (x * np.cos(angle) + y * np.sin(angle)) / (size / 2)
        across = (-x * np.sin(angle) + y * np.cos(angle)) - bend * size / 4 * (along ** 2 - 0.5)
        half = wide / 2 * np.clip(1 - np.abs(along) ** (1 / tip), 0, 1) + 1e-4
        inside = np.clip((half - np.abs(across)) + 0.5, 0, 1) * (np.abs(along) < 1)
        if inside.max() <= 0:
            continue
        ys, xs = (np.arange(-reach, reach + 1) + int(cy)) % SIZE, (np.arange(-reach, reach + 1) + int(cx)) % SIZE
        box = np.ix_(ys, xs)
        rise = lift * (0.4 + 0.6 * order[k] / count) * (1 - 0.35 * (across / half) ** 2) * (0.75 + 0.25 * along * np.sign(bend + 1e-6))
        cover = inside * (rise + 0.02 > height[box] - 0.35 * lift)
        tone = palette[rng.integers(len(palette))] * rng.uniform(1 - shade, 1 + shade)
        tone = tone * (1 - vein * np.exp(-(across / (0.12 * wide + 0.4)) ** 2))[..., None]
        color[box] = color[box] * (1 - cover[..., None]) + tone * cover[..., None]
        height[box] = height[box] * (1 - cover) + np.maximum(rise, 0.6 * height[box] + 0.4 * rise) * cover


def finish(folder, name, color, height, relief, roughness, repeat=250.0):
    """Writes one surface. Relief is the height range in cm, repeat the size of the texture on the ground in cm."""
    height = (height - height.min()) / max(np.ptp(height), 1e-6)
    texel = repeat / SIZE
    h = blur(height, 0.7) * relief
    dx = (np.roll(h, -1, 1) - np.roll(h, 1, 1)) / (2 * texel)
    dy = (np.roll(h, -1, 0) - np.roll(h, 1, 0)) / (2 * texel)
    length = np.sqrt(dx ** 2 + dy ** 2 + 1)
    normal = np.stack([-dx / length, -dy / length, 1 / length], -1) * 0.5 + 0.5
    hollow = np.clip((blur(height, 6) - height) * 1.4 + (blur(height, 22) - height) * 0.9, 0, 0.75)
    occlusion = 1 - hollow
    color = np.clip(color * (0.55 + 0.45 * occlusion)[..., None], 0, 1)
    srgb = np.where(color <= 0.0031308, color * 12.92, 1.055 * color ** (1 / 2.4) - 0.055)
    to8 = lambda a: np.clip(np.rint(a * 255), 0, 255).astype(np.uint8)
    Image.fromarray(to8(srgb)).save(folder / f'{name}_Color.jpg', quality=93, subsampling=0)
    Image.fromarray(to8(normal)).save(folder / f'{name}_Normal.jpg', quality=95, subsampling=0)
    packed = np.stack([occlusion, np.broadcast_to(roughness, height.shape), height], -1)
    Image.fromarray(to8(packed)).resize((SIZE // 2, SIZE // 2), Image.BOX).save(folder / f'{name}_ORH.png', optimize=True)


def paint(rng, base, spread, falloff=1.6, low=2):
    """A colour with gentle variation in brightness and warmth"""
    light, warm = fractal(rng, falloff, low), fractal(rng, falloff, low)
    c = rgb(base) * (1 + spread * 2 * (light[..., None] - 0.5))
    return c * (1 + np.array([0.12, 0.02, -0.14]) * (warm[..., None] - 0.5))


def meadow(folder):
    rng = np.random.default_rng(1)
    height = 0.25 * fractal(rng, 1.7, 2)
    color = paint(rng, '#6E6A4E', 0.25)
    scatter(rng, height, color, 21000, 46, 5.0, ['#7B8259', '#868B60', '#6F7A55', '#8F9068', '#99956A'], 0.8, shade=0.13)
    finish(folder, 'MeadowGrass', color, height, 2.6, 0.9 + 0.08 * height)


def forest(folder):
    rng = np.random.default_rng(2)
    height = 0.3 * fractal(rng, 1.6, 2)
    color = paint(rng, '#5E5443', 0.3)
    scatter(rng, height, color, 1500, 60, 3.2, ['#6B5F4D', '#75695A', '#574C3E'], 0.5, curl=0.2)
    scatter(rng, height, color, 4600, 36, 19, ['#7C6A50', '#8A7656', '#6C5B47', '#937F5C', '#73694C', '#66674B'], 0.8, tip=0.6, shade=0.16, vein=0.28)
    moss = step(0.62, 0.78, fractal(rng, 1.9, 2)) * step(0.3, 0.6, fractal(rng, 0.8, 20))
    color = color * (1 - 0.7 * moss[..., None]) + 0.7 * moss[..., None] * paint(rng, '#6C7550', 0.2)
    finish(folder, 'ForestFloor', color, height, 3.0, 0.88 + 0.1 * moss)


def needles(folder):
    rng = np.random.default_rng(3)
    height = 0.35 * fractal(rng, 1.7, 2)
    color = paint(rng, '#5F5645', 0.25)
    scatter(rng, height, color, 17000, 38, 2.1, ['#86704F', '#756348', '#93805E', '#665A45', '#7C7352'], 0.6, curl=0.15, shade=0.16)
    moss = step(0.42, 0.95, 0.75 * fractal(rng, 1.7, 2) + 0.25 * fractal(rng, 0.7, 30))
    tufts = fractal(rng, 0.7, 24)
    height = np.maximum(height, moss * (0.45 + 0.5 * tufts))
    color = color * (1 - 0.7 * moss[..., None]) + 0.7 * moss[..., None] * paint(rng, '#6B7157', 0.3, 0.9, 12) * (0.7 + 0.5 * tufts[..., None])
    finish(folder, 'PineNeedles', color, height, 3.0, 0.92)


def rock(folder, name, seed, base, dark, layers):
    rng = np.random.default_rng(seed)
    near, second, which = cells(rng, 26, 1.7)
    tilt = rng.random(26)[which]
    cracks = step(0.0, 0.16, second - near + 0.05 * fractal(rng, 1, 16))
    # Most cracks run out before they meet, or it would look like paving
    cracks = 1 - (1 - cracks) * step(0.4, 0.75, fractal(rng, 1.4, 2, 24))
    y = np.mgrid[0:SIZE, 0:SIZE][0] / SIZE
    bend = fractal(rng, 2.2, 1, 12)
    beds = 0.5 + 0.5 * np.sin(2 * np.pi * (layers * y + 1.6 * bend + 0.35 * tilt))
    rough = fractal(rng, 1.5, 4)
    height = 0.42 * step(0.15, 0.85, beds) + 0.2 * tilt + 0.33 * rough
    height = height * (0.45 + 0.55 * cracks)
    color = paint(rng, base, 0.22) * (0.82 + 0.3 * tilt[..., None]) * (0.85 + 0.25 * step(0.2, 0.8, beds)[..., None])
    color = color * (0.55 + 0.45 * cracks[..., None])
    lichen = step(0.7, 0.86, fractal(rng, 1.7, 5)) * step(0.35, 0.6, fractal(rng, 0.7, 40))
    color = color * (1 - 0.45 * lichen[..., None]) + 0.45 * lichen[..., None] * rgb(dark)
    finish(folder, name, color, height, 9.0, 0.82 + 0.12 * rough, 400)


def sand(folder):
    rng = np.random.default_rng(6)
    y = np.mgrid[0:SIZE, 0:SIZE][0] / SIZE
    ripples = 0.5 + 0.5 * np.sin(2 * np.pi * (14 * y + 2.2 * fractal(rng, 2.3, 1, 10)))
    fade = 0.35 + 0.65 * fractal(rng, 2, 1, 8)
    grain = fractal(rng, 0.2, 90)
    height = 0.55 * ripples * fade + 0.25 * fractal(rng, 1.8, 2) + 0.12 * grain
    color = paint(rng, '#B5A98F', 0.16) * (0.9 + 0.12 * ripples * fade)[..., None] * (0.88 + 0.24 * grain)[..., None]
    scatter(rng, height, color, 260, 13, 9, ['#A39A88', '#8E877A', '#C4BBA6', '#7D776C'], 1.0, tip=0.8, curl=0, shade=0.15)
    finish(folder, 'ShoreSand', color, height, 1.6, 0.9)


def gravel(folder):
    rng = np.random.default_rng(7)
    height, color = 0.12 * fractal(rng, 1, 8), paint(rng, '#7E7462', 0.25)
    for count, top in ((2600, 0.45), (700, 0.75), (170, 1.0)):
        near, second, which = cells(rng, count)
        keep = rng.random(count) < (1.0 if count == 2600 else 0.42)
        dome = np.sqrt(np.clip(1 - (near / (0.5 * (near + second) + 1e-6)) ** 2.4, 0, 1)) * keep[which]
        tones = np.array([rgb(c) for c in ('#9C968A', '#87827A', '#ABA08C', '#77736D', '#928672', '#8A8F8C')])
        tone = tones[rng.integers(len(tones), size=count)][which] * rng.uniform(0.85, 1.15, count)[which][..., None]
        over = step(0.12, 0.3, dome) * (dome * top > height * 0.9)
        color = color * (1 - over[..., None]) + tone * (0.92 + 0.16 * fractal(rng, 0.8, 30))[..., None] * over[..., None]
        height = np.where(over > 0, np.maximum(height, dome * top), height)
    finish(folder, 'RiverGravel', color, height, 5.0, 0.8)


def helpers(folder):
    rng = np.random.default_rng(8)
    noise = np.stack([fractal(rng, 1.3, 2, 128, 256), fractal(rng, 1.7, 1, 64, 256), fractal(rng, 0.6, 8, 128, 256)], -1)
    Image.fromarray(np.rint(noise * 255).astype(np.uint8)).save(folder / 'Noise.png', optimize=True)
    size = 512
    waves = 0.65 * fractal(rng, 2.4, 3, 40, size, (1, 1.5)) + 0.35 * fractal(rng, 1.8, 10, 90, size)
    dx, dy = (np.roll(waves, -1, 1) - np.roll(waves, 1, 1)) * 9, (np.roll(waves, -1, 0) - np.roll(waves, 1, 0)) * 9
    out = np.stack([np.clip(0.5 - dx / 2, 0, 1), np.clip(0.5 - dy / 2, 0, 1), fractal(rng, 1.1, 6, 128, size)], -1)
    Image.fromarray(np.rint(out * 255).astype(np.uint8)).save(folder / 'Waves.png', optimize=True)


JOBS = [
    (meadow,), (forest,), (needles,), (sand,), (gravel,), (helpers,),
    (rock, 'PaleRock', 4, '#918B81', '#70735F', 5), (rock, 'DarkRock', 5, '#77736E', '#878772', 7),
]

if __name__ == '__main__':
    out = Path(sys.argv[1])
    out.mkdir(parents=True, exist_ok=True)
    with ProcessPoolExecutor(max_workers=8) as pool:
        for done in [pool.submit(job[0], out, *job[1:]) for job in JOBS]:
            done.result()
