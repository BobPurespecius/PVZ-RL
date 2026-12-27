"""Render the same card order, cooldowns and placement marks as the daytime replays."""

import os
from functools import lru_cache
from pathlib import Path
from typing import NamedTuple

import cv2 as cv
import numpy as np
from PIL import Image, ImageDraw, ImageEnhance, ImageFont


class Palette(NamedTuple):
    paper: tuple
    ink: tuple
    grid: tuple
    mark: tuple
    edge: tuple
    margin: tuple
    rule: tuple
    water: tuple


DAY = Palette(
    (244, 231, 191),
    (75, 52, 31),
    (151, 122, 84),
    (167, 45, 23),
    (65, 38, 20),
    (210, 159, 125),
    (197, 181, 145),
    (158, 182, 178, 176),
)


def font(size):
    folder = Path(os.environ.get("WINDIR", "C:/Windows")) / "Fonts"
    for name in ("segoeprb.ttf", "segoepr.ttf", "segoeui.ttf", "arial.ttf"):
        if (folder / name).is_file():
            return ImageFont.truetype(str(folder / name), size)
    return ImageFont.load_default(size=size)


def atlas(rgb, count):
    a = rgb.astype(np.int16)
    out = []
    for k in range(count):
        r, c = divmod(k, 5)
        area = a[r * 300 : r * 300 + 300, c * 160 : c * 160 + 160]
        mask = np.abs(area - a[0, 0]).max(axis=2) > 2
        v = Image.fromarray(np.dstack([area, mask * 255]).astype("uint8"))
        s = v.crop(v.getbbox())
        s.thumbnail((69, 67), Image.Resampling.LANCZOS)
        out.append(s)
    return out


def center(im, s, x, y):
    im.paste(s, (x - s.width // 2, y - s.height // 2), s)


def dim(s):
    z = ImageEnhance.Color(s).enhance(0.4)
    z.putalpha(s.getchannel("A").point(lambda p: round(p * 0.64)))
    return z


def paper(count, palette=DAY):
    rng = np.random.default_rng(320)
    grain = rng.normal(0, 3, (720, 320))
    grain += cv.resize(rng.normal(0, 1.4, (26, 18)), (320, 720), interpolation=cv.INTER_CUBIC)
    x = np.arange(320)
    grain -= 28 * np.exp(-x / 7.0) + 13 * np.exp(-(319 - x) / 8.0)
    texture = np.uint8(np.clip(palette.paper + grain[:, :, None], 0, 255))
    page = Image.fromarray(texture)
    draw = ImageDraw.Draw(page)
    draw.line((0, 0, 0, 719), fill=palette.edge, width=3)
    draw.line((36, 0, 36, 719), fill=palette.margin)
    for i in range(1, count):
        y = round(i * 720 / count)
        draw.line((6, y, 315, y), fill=palette.rule)
    return page


@lru_cache(maxsize=216)
def diagram(rows, roof, cell, scheduled, palette=DAY):
    # The roof rises by a quarter tile per column up to its flat section.
    scale = 3
    w = 14 * scale
    h = (10 if rows == 5 else 9) * scale
    layer = Image.new("RGBA", (9 * w + 6 * scale, rows * h + (17 if roof else 4) * scale))
    pen = ImageDraw.Draw(layer)

    def point(row, column):
        rise = round(max(0, 5 - column) * h / 4) if roof else 0
        return column * w + 3 * scale, row * h + 2 * scale + rise

    # The two water lanes share the same outline in pool and fog games.
    if rows == 6:
        pen.rectangle([point(2, 0), point(4, 9)], fill=palette.water)
    for j in range(10):
        pen.line([point(0, j), point(rows, j)], fill=palette.grid, width=scale)
    for i in range(rows + 1):
        pen.line([point(i, j) for j in range(10)], fill=palette.grid, width=scale)
    if cell >= 0:
        r, c = divmod(cell, 9)
        assert r < rows
        vertices = [point(r, c), point(r, c + 1), point(r + 1, c + 1), point(r + 1, c)]
        if scheduled:
            pen.polygon(vertices, fill=palette.mark)
        pen.line(vertices + [vertices[0]], fill=palette.mark, width=scale * 2)
    return layer.resize((layer.width // scale, layer.height // scale), Image.Resampling.LANCZOS)


def sketch_mark(frame, corners, placed):
    # Two light pencil strokes mark a suggestion, four corners mark an actual move.
    for i, (x, y) in enumerate(corners):
        if not placed and i % 2:
            continue
        point = np.array([x, y])
        ends = [point + 0.21 * (np.array(corners[j]) - point) for j in (i - 1, (i + 1) % 4)]
        line = np.int32([ends[0], point, ends[1]])
        cv.polylines(frame, [line], False, (23, 25, 35), 4, cv.LINE_AA)
        cv.polylines(
            frame,
            [line],
            False,
            (174, 236, 255) if placed else (237, 234, 214),
            2 if placed else 1,
            cv.LINE_AA,
        )


class DayView:
    def __init__(self, grid, icons):
        self.count = 6
        self.spacing = 720 / self.count
        self.sprites = atlas(icons, self.count)
        self.muted = list(map(dim, self.sprites))
        self.grid = grid
        self.n = len(grid) // 9
        self.height = grid[9][1] - grid[0][1]
        self.dec = []
        self.palette = DAY
        self.page = paper(self.count, self.palette)
        self.numbers = font(21)
        self.seconds = font(16)
        self.roof = False
        self.cache_key = None

    def update(self, line):
        """Use the executed cell when a reranking changes the best placement."""
        v = line.split(",")
        tick, act = int(v[0]), int(v[1])
        if tick != len(self.dec) * 50 or len(v) != 3 + 2 * self.count:
            raise RuntimeError("Missing or malformed turn")
        active = (act - 1) // 54 if act else -1
        choices = [
            (k, int(v[3 + 2 * k]), float(v[4 + 2 * k]) - float(v[2])) for k in range(self.count)
        ]
        if 0 <= active < self.count:
            choices[active] = (active, (act - 1) % 54, choices[active][2])
        choices.sort(key=lambda x: (x[0] != active, x[1] < 0, -x[2], x[0]))
        self.dec.append((tick, act, choices))

    def order_page(self, i, cooldowns):
        _, action, choices = self.dec[i]
        page = self.page.copy()
        pen = ImageDraw.Draw(page)
        palette = self.palette
        for j, (slot, cell, _) in enumerate(choices):
            y = round((j + 0.5) * self.spacing)
            valid = cell >= 0
            active = bool(action and (action - 1) // 54 == slot)
            scheduled = active
            center(page, self.sprites[slot] if valid else self.muted[slot], 76, y)
            if valid:
                pen.text(
                    (20, y),
                    str(j + 1),
                    font=self.numbers,
                    anchor="mm",
                    fill=palette.mark if active else palette.ink,
                )
                center(page, diagram(self.n, self.roof, cell, scheduled, palette), 236, y)
            if cooldowns[slot]:
                pen.ellipse((118, y - 8, 134, y + 8), outline=palette.grid, width=2)
                pen.line((126, y - 5, 126, y, 130, y + 2), fill=palette.ink, width=1)
                pen.text(
                    (139, y),
                    str(cooldowns[slot]),
                    font=self.seconds,
                    anchor="lm",
                    fill=palette.ink,
                )
        return np.ascontiguousarray(np.asarray(page)[:, :, ::-1])

    def mark(self, image, cell, placed):
        x, y = self.grid[cell]
        slope = 10 if self.roof and cell % 9 < 5 else 0
        corners = []
        for dx, dy in ((6, 5), (74, 5), (74, self.height - 5), (6, self.height - 5)):
            h = y + dy + slope * (40 - dx) / 40
            corners.append((round((x + dx) * 1.2), min(712, max(106, round(1.2 * h)))))
        sketch_mark(image, corners, placed)

    def frame(self, tick, cd, src):
        i = min(tick // 50, len(self.dec) - 1)
        seconds = tuple((c + 99) // 100 for c in cd)
        if self.cache_key != (i, seconds):
            self.current_page = self.order_page(i, seconds)
            self.cache_key = (i, seconds)
        frame = np.empty((720, 1280, 3), np.uint8)
        cv.resize(src, (960, 720), dst=frame[:, :960], interpolation=cv.INTER_CUBIC)
        frame[:, 960:] = self.current_page
        recent = set()
        for when, action, _ in reversed(self.dec[max(0, i - 3) : i + 1]):
            if action and tick - when <= 125:
                cell = (action - 1) % 54
                if cell not in recent:
                    self.mark(frame, cell, True)
                    recent.add(cell)
        _, action, choices = self.dec[i]
        _, first, _ = choices[0]
        if not action and first >= 0 and first not in recent:
            self.mark(frame, first, False)
        return frame
