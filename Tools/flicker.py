#!/usr/bin/env python3
"""Finds flicker in a film made with -TourFilm: frames that differ from the same view at rest.

flicker.py <folder> [pictures to make]
"""
import sys
import numpy as np
from PIL import Image

folder = sys.argv[1]
pictures = int(sys.argv[2]) if len(sys.argv) > 2 else 4
notes = np.loadtxt(folder + '/film.txt', dtype=int)
length = int((notes[:, 0] == 1).sum())
W, H = 320, 180
film = np.fromfile(folder + '/film.rgb', np.uint8).reshape(-1, H, W, 3)
assert len(film) == 2 * length, (len(film), length)
B = 10


def blocks(f):
    """Mean colour of blocks of 10 x 10, so leaves and grass in the wind don't count"""
    return f.reshape(H // B, B, W // B, B, 3).mean((1, 3))


score = np.zeros(length)
size = np.zeros(length)
rest = [blocks(film[length + i].astype(np.float32)) for i in range(length)]
for i in range(length):
    moving = blocks(film[i].astype(np.float32))
    moving *= np.median(rest[i].sum(2)) / max(np.median(moving.sum(2)), 1)  # the eye adapts at rest
    # Smoothed edges lag a little behind in motion, so the views right before and after count too
    d = np.min([np.abs(moving - r).max(2) for r in rest[max(i - 1, 0):i + 2]], 0)
    score[i], size[i] = d.max(), (d > 22).sum()
bad = size > 1  # one block is a leaf or a blade of grass
print(f'{length} frames, {bad.sum()} differ from the view at rest; most: {score.max():.0f} of 255; '
      f'largest area {size.max() / (W * H / B / B) * 100:.0f}% of the picture')
switched = notes[:length, 3] > 0
print(f'land tiles changed in {switched[1:].sum()} frames; {bad[1:][switched[1:]].sum()} of those differ')
fewest = notes[:length, 2] - np.minimum(notes[length:, 2], np.roll(notes[length:, 2], 1))
print(f'land tiles missing in motion, compared with the same view at rest: {max(-fewest.min(), 0)} at most, some in {(fewest < -2).sum()} frames')
runs = np.split(np.flatnonzero(bad), np.flatnonzero(np.diff(np.flatnonzero(bad)) > 1) + 1) if bad.any() else []
print('from frame, how many: ' + ', '.join(f'{r[0]}x{len(r)}' for r in runs[:40]))
worst = []
for i in np.argsort(-size * 1000 - score):
    if len(worst) < pictures and bad[i] and all(abs(i - w) > 5 for w in worst):
        worst.append(i)
if worst:
    # Before, the frame itself, after, at rest
    rows = [np.concatenate([film[max(i - 1, 0)], film[i], film[min(i + 1, length - 1)], film[length + i]], 1) for i in worst]
    Image.fromarray(np.concatenate(rows, 0)).resize((W * 4 * 3 // 2, H * len(rows) * 3 // 2)).save(folder + '/flicker.png')
    print('pictures (before, frame, after, at rest) of frames', *worst)
