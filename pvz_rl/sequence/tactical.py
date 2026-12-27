"""176-D features for first moves, including replanting and row context."""

import collections
from collections import Counter
from functools import lru_cache
from math import sqrt
import numpy as np

N = 176
PADS = (16, 33)

ROLE = {
    1: 1,
    9: 1,
    0: 2,
    8: 2,
    10: 2,
    24: 2,
    29: 2,
    32: 2,
    39: 2,
    4: 3,
    17: 3,
    12: 3,
    21: 3,
    2: 4,
    27: 4,
    23: 5,
    16: 5,
    33: 5,
    37: 5,
    31: 6,
    -1: 0,
    -2: 7,
}
GUN = {0, 8, 10, 24, 29, 32, 39}
POINTS = (
    1,
    2,
    4,
    2,
    1,
    2,
    7,
    1,
    1,
    1,
    2,
    2,
    4,
    2,
    4,
    7,
    5,
    1,
    1,
    3,
    7,
    3,
    3,
    3,
    2,
    4,
    4,
    4,
    3,
    4,
    5,
    10,
    10,
)
COST = {
    0: 100,
    1: 50,
    2: 150,
    3: 50,
    4: 25,
    5: 175,
    6: 150,
    7: 200,
    8: 0,
    9: 25,
    10: 75,
    11: 75,
    12: 75,
    13: 25,
    14: 75,
    15: 125,
    16: 25,
    17: 50,
    18: 325,
    19: 25,
    20: 125,
    21: 100,
    22: 175,
    23: 125,
    24: 0,
    25: 25,
    26: 125,
    27: 100,
    28: 125,
    29: 125,
    30: 125,
    31: 100,
    32: 100,
    33: 25,
    34: 100,
    35: 75,
    36: 50,
    37: 100,
    38: 50,
    39: 300,
    -1: 0,
    -2: 0,
}
IDS = sorted(ROLE) + [14, 18, 19]
ROLE.update({14: 4, 18: 2, 19: 3})
GUN.add(18)
INDEX = {i: j for j, i in enumerate(IDS)}


def vacant(d):
    # A legal ordinary upper placement on an actual, uncovered support.
    # Neither empty lawn nor a square blocked by ice is a free support.
    pads = used = sites = 0
    for k, r, c, *_ in d["plants"]:
        if k in PADS:
            pads |= 1 << (9 * r + c)
        else:
            used |= 1 << (9 * r + c)
    for k, m in zip(d["deck"], d["sites"], strict=True):
        if k in (1, 9, 18, 29, 32, 39):
            sites |= int(m)
    return pads & ~used & sites


@lru_cache(16)
def lut(deck):
    ret = [(-1, 0, 0, 0, 0)]
    for k in range(11):
        i = deck[k] if k < len(deck) else -2
        ret.extend((i, j // 9, j % 9, ROLE[i], COST[i]) for j in range(54))
    return ret


def observe(q, h):
    tm = q["tick"] * 0.01
    if not tm:
        h.clear()
    age = h.get("born", {})
    h["born"] = {
        (i, r, c): age.get((i, r, c), max(0.0, tm - 0.5) if i in (16, 33) else tm)
        for i, r, c, *_ in q["plants"]
    }
    prev = h.get("w", 0)
    w = q["wave"]
    cnt = Counter((k, r) for k, r, *_ in q["z"])
    seen = sum(POINTS[k] * n for (k, r), n in (cnt - h.get("count", Counter())).items())
    h.update(w=w, count=cnt, seen=seen + (h.get("seen", 0) if prev == w else 0))
    nominal = (w - 1) // 3 + 1 if w else 0
    if w and w % 10 == 0:
        nominal = nominal * 5 // 2
    h["unseen"] = max(0, nominal * q["mult"] - h["seen"]) if not q["fog"] else -1


def project(q, h, forecast=None):
    if forecast is None:
        observe(q, h)
    tm = q["tick"] * 0.01
    ps = [[] for _ in range(6)]
    zs = [[] for _ in range(6)]
    counts = Counter()
    pads = set()
    used = set()
    units = []
    umb = []
    balls = 0
    for i, r, c, hp, sleep, ready in q["plants"]:
        if i in (16, 33):
            pads.add((r, c))
            continue
        used.add((r, c))
        if sleep:
            continue
        counts[i] += 1
        ps[r].append((i, c, hp, ready, tm - h["born"][i, r, c]))
        if i == 37:
            umb.append((r, c))
        elif i in GUN or i in (1, 9, 31):
            units.append((r, c))
    for (k, r, x, body, armor, v, chill, eat), g in zip(q["z"], q["geom"], strict=True):
        if g[9]:
            balls += 1
            continue
        if k == 28 or g[10] or not g[8]:
            continue
        speed = g[7] if g[7] >= 0.035 else max(0.06, v * 0.55)
        zs[r].append((x, k, max(1, body - 90) + armor, speed, g[5] or g[6] or g[11] or k == 26, g))
    lanes = []
    focus = []
    targets = []
    for r, (p, z) in enumerate(zip(ps, zs)):
        # A launched volley has one projectile per existing adjacent/same lane.
        p = p + [unit for y in (r - 1, r + 1) if 0 <= y < len(ps) for unit in ps[y] if unit[0] == 18]
        z.sort(key=lambda u: u[0])
        shots = sum(i in GUN for i, *_ in p)
        mines = sum(i == 4 for i, *_ in p)
        wall = sum(hp for i, c, hp, *_ in p if i == 23)
        armed = sum(i == 4 and ready for i, c, hp, ready, t in p)
        if forecast is not None:
            # The DLL reports a lane mask, not individual residual HP or a victim ID.
            # Use one gap flag per lane. Never run the legacy DPS simulator as well.
            open_lane = bool(int(forecast[0, 1]) >> r & 1)
            gaps = z[:1] if open_lane else []
            targets.extend((r, x, k, g, open_lane) for x, k, hp, speed, jump, g in z)
        else:
            guns = [
                (c, 26.0 if i == 39 else 13.0, {8: 3.0, 24: 3.0, 10: 4.25}.get(i, 11.0))
                for i, c, *_ in p
                if i in GUN and i != 29
            ]
            single = [
                (c, max(0.0, 15.0 - age) if i == 4 and not ready else 0.0, i)
                for i, c, hp, ready, age in p
                if i in (4, 12, 17, 19, 21)
            ]
            gaps = []
            spent = [0.0] * len(guns)
            for x, k, hp, speed, jump, g in z:
                for j, (c, t, i) in enumerate(single):
                    dt = (x - c - 0.7) / speed
                    if dt >= t and (not jump or i in (17, 19)) and (i != 21 or k in (20, 30)):
                        hp -= 1800
                        single.pop(j)
                        break
                for j, (c, power, reach) in enumerate(guns):
                    time = max(0.0, (min(x - c - 0.8, reach)) / speed - spent[j])
                    if hp <= 0:
                        break
                    dur = min(time, hp / power)
                    hp -= dur * power
                    spent[j] += dur
                if hp > 0:
                    gaps.append((x, k, hp, speed, jump, g))
                targets.append((r, x, k, g, hp > 0))
        x, k, _, speed, jump, g = (gaps or z or [(10.0, -1, 0, 0.1, False, None)])[0]
        mass = sum(j[2] for j in gaps)
        danger = (1.0 if gaps else 0.2 if z else 0.0) * (1.0 + max(0.0, (6 - x) / 3))
        focus.append(danger)
        lanes.append((shots, mines, wall, armed, len(z), len(gaps), x, k, speed, jump, mass, danger))
    unprotected = [
        (r, c) for r, c in units if not any(abs(y - r) <= 1 and abs(x - c) <= 1 for y, x in umb)
    ]
    return lanes, targets, counts, balls, pads - used, unprotected, focus


def blast(x, y, r, t):
    # Approximate one second of visible movement before the native 115px circle / rectangle test.
    n = 0
    weight = 0.0
    for row, _, k, g, gap in t:
        if abs(row - r) > 1:
            continue
        dx = g[0] - 80 * g[7] - x
        dy = g[1] - y
        if max(0, dx, -dx - g[2]) ** 2 + max(0, dy, -dy - g[3]) ** 2 <= 115**2:
            n += 1
            weight += (1 if gap else 0.28) + 0.35 * (k in (2, 14, 16, 20, 31))
    return n, weight


def rays(x, y, r, t):
    # StarFruitFire starts 15 pixels above and left of the centre, with no forward horizontal ray.
    n = 0
    directions = set()
    for row, _, k, g, gap in t:
        dx = g[0] + g[2] / 2 - x + 15
        dy = g[1] + g[3] / 2 - y + 15
        if row == r and dx <= 25:
            d = 0
        elif abs(dx) <= g[2] * 0.5 + 10:
            d = 1 if dy < 0 else 2
        elif dx > 0 and abs(abs(dy) - dx / sqrt(3)) <= g[3] * 0.5 + g[2] * 0.29:
            d = 3 if dy < 0 else 4
        else:
            continue
        if d not in directions:
            n += 1 if gap else 0.35
            directions.add(d)
    return n


def matrix(q, h, w, *, forecast=None):
    lanes, targets, cnt, balls, free, unprotected, focus = project(q, h, forecast)
    if free and "sites" in q:
        valid = vacant(q)
        free = {(r, c) for r, c in free if valid & (1 << (9 * r + c))}
    sun = q["sun"]
    deck = tuple(q["deck"])
    lookup = lut(deck)
    nr = len(q["lanes"])
    eco = cnt[1] + cnt[9]
    power = sum(cnt[i] for i in GUN)
    progress = q["wave"] / q["waves"]
    gaps = sum(bool(j[5]) for j in lanes)
    danger = max(focus)
    cd = dict(zip(deck, q["cd"]))
    clocks = [min([1.0] + [t / 3000 for i, t in cd.items() if ROLE[i] == r]) for r in range(1, 7)]
    need = sum(j[5] for j in lanes)
    n = len(q["z"])
    common = clocks + [
        sun / 250,
        eco / 12,
        power / 12,
        cnt[23] / 5,
        cnt[4] / 5,
        max(0, 50 * gaps - sun) / 250,
        progress,
        q["mult"] / 4,
        n / 12,
        sum(bool(j[4]) for j in lanes) / nr,
        gaps / nr,
        n / 16,
        h["unseen"] / 4,
        need / 8,
        gaps / nr,
        min(u[6] for u in lanes) / 10,
    ]
    actions = q["legal"]
    x = np.zeros((len(actions), 64), np.float32)
    x[:, 14:36] = common
    x[0, 0] = 1
    x[0, 37] = 1
    x[0, 40] = sun / 200
    x[0, 57] = not gaps
    x[0, 63] = gaps / nr
    bank = min(1.5, sun / 200)
    pressure = gaps / nr
    fund = max(0, 1 - sun / 150)
    x[0, 36] = (
        w[INDEX[-1], 0] + w[INDEX[-1], 1] * bank + w[INDEX[-1], 2] * pressure + w[INDEX[-1], 3] * danger
    )
    for idx, a in enumerate(actions[1:], 1):
        i, r, c, role, cost = lookup[a]
        guns, mines, wall, armed, num, missing, pos, k, speed, jump, mass, risk = lanes[r]
        dx = pos - c - 0.75
        eta = dx / speed
        safe = eta > 4 or not num
        u, v = q["xy"][9 * r + c]
        area = 0.0
        impact = 0.0
        benefit = 0.0
        solved = None if forecast is None else max(0.0, forecast[0, 0] - forecast[idx, 0])
        if i in (1, 9):
            benefit = (
                9.3
                - 0.48 * eco
                - 1.7 * progress
                - 1.45 * danger * fund
                - 0.32 * c
                - 3 * risk
                - 6 * (not safe)
                + 0.45 * (i == 9)
            )
        elif i in (8, 24, 10):
            reach = 230 / 80 if i != 10 else 340 / 80
            contact = abs(dx - 0.72 * reach) if num else abs(c - 4)
            impact = min(num, 1) if i != 10 else num
            benefit = (
                (6.2 if not cost else 2.4)
                + 4 * risk
                - 1.08 * contact
                - 1.7 * guns
                + 1.3 * (i == 10) * (num > 1 or k == 14)
                - 6 * (dx < -0.6)
            )
        elif i in (0, 32, 39):
            impact = (
                min(num, 1)
                if i != 39
                else sum(abs(y - r) <= 1 and abs(t - pos) < 1.5 for y, t, *_ in targets)
            )
            benefit = (
                5.3
                + 4 * risk
                + min(2, mass / 600)
                - 1.25 * guns
                - 0.55 * c
                - 8 * (dx < 0.2)
                - 2.4 * fund * (not num)
                + 0.18 * eco
            )
            if i == 39:
                benefit += 1.65 * impact - 1
        elif i == 18:
            rows = range(max(0, r - 1), min(nr, r + 2))
            impact = sum(bool(lanes[y][4] and lanes[y][6] > c + 0.4) for y in rows)
            area = len(rows)
            benefit = (
                4.2
                + 1.85 * area
                + sum(
                    (1.45 * focus[y] + 0.7 * (lanes[y][0] == 0)) * (lanes[y][6] > c + 0.4) for y in rows
                )
                - 0.55 * c
                - 4 * (dx < 0)
            )
        elif i == 14:
            # Current board only. Prior chill shortens the new freeze.
            impact = sum(0.6 if j[6] else 1.0 for j in q["z"])
            area = sum(u[4] > 0 for u in lanes)
            benefit = -5 + min(7, impact) * 1.28 + min(3, area) + 2.9 * danger - 1.8 * (not safe)
        elif i == 19:
            impact = float(bool(num and -0.5 < dx < 1.25))
            benefit = -3 + impact * (11 + 3 * risk + min(mass / 350, 2) - abs(dx - 0.3) * 2)
        elif i == 4:
            impact = float(eta >= 15 and num and not jump) if solved is None else min(1.0, solved)
            benefit = (
                -5
                + impact * (14 + 2 * risk + 0.45 * min(3, mass / 250) - 0.13 * abs(eta - 18))
                - 0.75 * mines
            )
        elif i == 2:
            area, impact = blast(u, v, r, targets) if solved is None else (solved, solved)
            benefit = -4 + impact * 3.65 + 1.5 * min(2, risk) + 2 * (k == 31 and area > 0)
        elif i in (12, 17):
            impact = float(bool(num and -0.6 < dx < 1.6)) if solved is None else min(1.0, solved)
            benefit = -4 + impact * (
                10 + 3 * risk + min(mass / 350, 2) - abs(dx - 0.3) * 2 - 5 * (jump and i == 12)
            )
        elif i == 21:
            benefit = 1.4 + 2 * risk + 0.18 * c + 10 * (k == 20) - 12 * (dx < 0) - 2 * fund
        elif i == 23:
            benefit = 2 + 3 * risk + 5 * jump + guns * 0.5 - 6 * wall - abs(c - 5) * 0.7 - 9 * (dx < 0)
        elif i in (16, 33):
            # Potential for a follow-up on a currently unoccupied base, not a purchase order.
            spare = sum(y == r for y, x0 in free)
            benefit = (
                4
                + 2 * risk
                - 3.1 * spare
                - 1.65 * len(free)
                - 2.2 * fund
                - 0.43 * abs(c - (3 if i == 16 else 1))
                + 0.28 * eco
            )
            if i == 16 and 29 in deck:
                benefit += 1.4 + 1.5 * bank
        elif i == 29:
            impact = rays(u, v, r, targets)
            benefit = (
                5.5
                + 2 * impact
                + 0.4 * sum(focus)
                - 0.5 * abs(c - 3.7)
                - 0.72 * abs(r - (nr - 1) / 2)
                - 2 * (eta < 4)
                - 0.4 * guns
            )
        elif i == 31:
            for y, _, kind, g, unmet in targets:
                if kind not in (2, 26) or abs(y - r) > 2:
                    continue
                dx0 = g[0] - u + 40
                dy0 = g[1] - v + 20
                if max(0, dx0, -dx0 - g[2]) ** 2 + max(0, dy0, -dy0 - g[3]) ** 2 <= 270**2:
                    impact += 1
            benefit = 0.4 + min(impact, 2) * 5.6 - 0.5 * abs(c - 4) - 1.6 * cnt[31]
        elif i == 27:
            impact = balls
            benefit = -3 + 16 * min(1, balls) + 1.6 * balls + len(q["mist"]) / 10 + bank
        elif i == 37:
            impact = sum(abs(y - r) <= 1 and abs(x0 - c) <= 1 for y, x0 in unprotected)
            benefit = 0.85 * impact + 4 * any(z[0] in (28, 30) for z in q["z"]) - 1.3 * fund
        elif i == -2:
            benefit = -12
        else:
            raise ValueError(i)
        # Smooth bids inform the actor. No manual action selection or opening sequence.
        a0, a1, a2, a3 = w[INDEX[i]]
        bid = benefit / 12 + a0 + a1 * bank + a2 * pressure + a3 * risk
        x[idx, role] = 1
        remaining = sun - cost
        x[idx, 36:] = [
            bid,
            float(benefit > 0),
            float(num and eta >= 15 and not jump),
            cost / 175,
            remaining / 200,
            cost / 175,
            0,
            (c + 1) / 9,
            (r + 1) / nr,
            area / 8,
            not guns,
            risk / 3,
            impact / 4,
            safe,
            jump,
            dx / 9 if num else 1.0,
            guns / 5,
            num / 6,
            missing / 4,
            pos / 10,
            mass / 1600,
            not gaps,
            eta / 40 if num else 1.0,
            gaps / 6,
            wall,
            armed / 3,
            0,
            max(0, gaps - remaining // 50) / nr,
        ]
    return np.clip(x, -4, 4)


def steps(line):
    return [(int(a), float(t)) for a, t in line[10 : 10 + 2 * int(line[8])].reshape(-1, 2)]


def planned_features(q, h, base, y):
    # Shared by the native joint and tides backends. No inference or action override.
    x = base.copy()
    deck = q["deck"]
    slots = lut(tuple(deck))
    x[:, 33] = y[:, 0] / 8
    x[:, 34] = [int(v).bit_count() / len(q["lanes"]) for v in y[:, 1]]
    x[:, 57] = y[:, 3] == 0
    x[:, 59] = np.where(y[:, 3] == 0, (y[:, 6] - base[:, 39] * 175) / 300, -1)
    x[:, 25] = np.where(y[:, 3] == 0, y[:, 7] / 250, -1)
    x[:, 63] = [int(v).bit_count() / len(q["lanes"]) for v in y[:, 4]]
    x[:, 62] = (y[:, 3] > 0) & (y[:, 9] > 0)
    # Proposal, never an override. A new threat, invalid site or expired deadline cancels the old proposal.
    threat = tuple(sorted(collections.Counter((a[0], a[1]) for a in q["z"]).items()))
    now = q["tick"]
    path = steps(y[0])
    goal = None
    if path:
        a, dt = path[0]
        i, r, c, role, cost = slots[a]
        if cost > q["sun"] or q["cd"][(a - 1) // 54] > 0:
            key = (a, threat)
            if h.get("intent") != key:
                h.update(intent=key, until=now + int(dt * 100))
            left = (h["until"] - now) / 100
            if left > 0:
                goal = (a, left, cost)
                x[0, 7 + role] = 1
                x[0, 41:45] = [cost / 175, left / 12, (c + 1) / 9, (r + 1) / len(q["lanes"])]
    if h.get("intent") and threat != h["intent"][1]:
        h.pop("intent")
    # Targets not yet affordable are visible to the policy through the projected schedule.
    x = np.clip(x, -4, 4)
    return x, goal


def extend(q, menu, x, forecast):
    n = len(menu)
    arr = np.zeros((n, N), dtype="f")
    arr[:, :64] = x
    ids = np.asarray([b or a for a, b in menu])
    slot, cell = np.divmod(np.maximum(ids - 1, 0), 54)
    r, c = np.divmod(cell, 9)
    j = np.arange(n)
    plant = (ids > 0) & (ids < 541)
    arr[:, 64] = [bool(b) for a, b in menu]
    arr[j[plant], 65 + slot[plant]] = 1
    arr[j[ids > 0], 73 + r[ids > 0]] = 1
    arr[j[ids > 0], 79 + c[ids > 0]] = 1
    arr[:, 88 : 88 + len(q["deck"])] = np.minimum(2, np.asarray(q["cd"]) / 1500)
    arr[:, 96] = q["sun"] / 300
    # Counts and geometric neighbourhood use identifiers from the current deck.
    units = np.zeros((6, 9, 8), dtype="f")
    slots = {v: i for i, v in enumerate(q["deck"])}
    for k, row, col, hp, *_ in q["plants"]:
        if k in slots and hp > 0:
            units[row, col, slots[k]] = 1
    arr[:, 97:105] = units.sum((0, 1)) / 10
    arr[:, 105:113] = units.sum(1)[r] / 4
    padded = np.pad(units, ((1, 1), (1, 1), (0, 0)))
    around = sum(padded[i : i + 6, k : k + 9] for i in range(3) for k in range(3))
    arr[:, 113:121] = around[r, c] / 4
    arr[:, 121:129] = units[r, c]
    if forecast is not None:
        arr[:, 129:153] = forecast
    # Current visible threats only. No seed, absolute tick or future enemy list.
    lanes = np.zeros((6, 3), dtype="f")
    for k, row, u, hp, arm, *_ in q["z"]:
        lanes[row, 0] += 0.25
        lanes[row, 1] += max(0, hp + arm) / 3000
        lanes[row, 2] = max(lanes[row, 2], (10 - u) / 9)
    arr[:, 153:171] = lanes.ravel()
    arr[:, 171:174] = lanes[r]
    arr[:, 174] = q["sun"] / 100 % 1
    arr[:, 175] = np.minimum(1, np.min(q["cd"]) / 100)
    if not np.isfinite(arr).all():
        raise ValueError("non-finite features")
    return np.clip(arr, -4, 4)


def for_menu(q, links=None):
    # None means that the observation adapter only offers native primitive actions.
    legal = q["legal"]
    seen = set(legal)
    if links is None:
        return [(a, 0) for a in legal]
    m = [(a, 0) for a in legal if a < 541]
    masks = {i: mask for i, k, mask in q["shovel"]}
    for cell, slot in zip(*np.nonzero(links)):
        cell = int(cell)
        slot = int(slot)
        a = 541 + cell
        if a not in seen or not masks.get(cell, 0) & (1 << slot):
            continue
        if q["cd"][slot] > 50 or q["sun"] < COST[q["deck"][slot]]:
            continue
        m.append((a, 1 + 54 * slot + cell))
    return m


def projection(d, h, w, clock, y, menu):
    pos = {a: j for j, a in enumerate(d["legal"])}
    src = np.array([pos[a] for a, b in menu])
    ids = np.array([b or a for a, b in menu])
    m = y[src].copy()
    keys = ids.copy()
    pairs = np.array([bool(b) for a, b in menu])
    if pairs.any():
        slot, cell = np.divmod(ids[pairs] - 1, 54)
        v = clock.pairs[cell, slot]
        future = clock.follow[cell, slot]
        keys[pairs] = 541 + 8 * cell + slot
        assert np.all(future[:, 10] == 0.5) and np.array_equal(future[:, 11], ids[pairs])
        m[pairs] = 0
        for col, j in [(0, 2), (9, 1), (20, 3), (22, 4), (24, 5)]:
            m[pairs, col] = v[:, j]
        for j, col in enumerate([1, 2, 3, 4, 5, 6, 7, 8, 21, 23]):
            m[pairs, col] = future[:, j]
        m[pairs, 25] = clock.tail[cell, slot]
        m[pairs, 10] = ids[pairs]
        m[pairs, 11] = 0.5
    z = dict(d, legal=ids.tolist())
    base = matrix(z, h, w[8], forecast=m)
    x, _ = planned_features(z, h, base, m)
    stats = m[:, [0, 2, 3, 5, 6, 7, 8, 9, 20, 21, 22, 23, 24, 25]] / [
        4,
        8,
        4,
        8,
        300,
        300,
        4,
        6,
        2,
        2,
        3,
        3,
        25,
        6,
    ]
    lane = clock.lanes[keys].reshape(-1, 10) / 4
    data = extend(d, menu, x, np.column_stack([stats, lane]))
    # Relative outcomes retain the distinction between damaging two large
    # enemies and doing nothing even when absolute mass is outside the clip.
    data[:, 174] = np.arcsinh((m[0, 2] - m[:, 2]) / 4).clip(-4, 4)
    data[:, 175] = np.arcsinh(m[0, 20] - m[:, 20]).clip(-4, 4)
    return data
