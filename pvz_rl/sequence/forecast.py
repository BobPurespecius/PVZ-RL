"""Convert the observable roof state and queued operations to native forecasts."""

import ctypes as ct
from math import ceil
from functools import lru_cache
import json
from pathlib import Path

import numpy as np

from . import tactical
from .plan_contract_policy import DECK
from .plan_contract_preserved_inputs import encode

ROOT = Path(__file__).resolve().parents[2]
CARDS = json.loads((ROOT / "pvz_rl/single/catalog.json").read_text("utf8"))
KEYS = "tick wave waves sun deck cd legal plants lanes z geom xy graves mist pool roof night fog mult flight shovel sites".split()


@lru_cache(maxsize=1)
def solver():
    f = ct.CDLL(str(ROOT / "runtime/win-x64/roof_rolling.dll")).solve_layers
    P, I = ct.c_void_p, ct.c_int
    f.argtypes = [P, P, P, I, P, I, P, I, P, P, P, P]
    f.restype = I
    return f


def suffix(path, t, legal):
    if not path or path[0][0] < t:
        return None
    a = path[0][1] if path[0][0] == t else 0
    if a not in legal:
        return None
    return a, path[1:] if a else path


def argument(state, t):
    buf = np.zeros(56, dtype="d")
    buf[0] = -1
    if state is not None:
        root, tail = state
        pack = int
        buf[:2] = pack(root), len(tail)
        for i, (when, a) in enumerate(tail):
            assert when >= t + 50 and (when - t) % 50 == 0
            buf[2 + 2 * i : 4 + 2 * i] = pack(a), (when - t) / 100
    return buf


class VisibleClock:
    """Identify a visible launch by reversing its (x,y+z) motion to the source tile."""

    def __init__(self):
        self.last = {}

    def see(self, d):
        t = d["tick"]
        plants = {(k, r, c) for k, r, c, *_ in d["plants"] if k in (32, 39)}
        self.last = {k: v for k, v in self.last.items() if k in plants and 0 < t - v <= 500}
        for r, x, _, _, y, z, vz, acc, vx, damage in d["flight"]:
            if damage not in (40, 80) or vx <= 0:
                continue
            for key in plants:
                kind, row, col = key
                if row != r or (kind == 39) != (damage == 80):
                    continue
                sx, sy = d["xy"][9 * row + col]
                age = round((40 + 80 * x - (sx - 40 + (25 if damage == 80 else 5))) / vx)
                if not 0 <= age < 155:
                    continue
                dy = y + z - (sy - 45 - (46 if damage == 80 else 12))
                if abs(dy - age * vz + 0.5 * acc * age * (age - 1)) > 0.15:
                    continue
                self.last[key] = t - age
        self.wait = {
            9 * r + c: max(0.01, (v + 293 - t) / 100.0)
            for (k, r, c), v in self.last.items()
            if t - v <= 300
        }

    def inputs(self, args):
        n = args[3]
        if not n or not self.wait:
            return args, None
        ps = (
            np.ctypeslib.as_array((ct.c_double * (5 * n)).from_address(args[2]))
            .copy()
            .reshape(n, 5)
        )
        for row in ps:
            if row[0] in (32, 39) and row[1] in self.wait:
                row[3] = -self.wait[row[1]]
        return (*args[:2], ps.ctypes.data, *args[3:]), ps


def track_roof(d, h):
    assert d["roof"] and not d["pool"]
    now = d["tick"] / 100
    # Track concurrent vehicles separately by lane, health and monotonic movement.
    # Only immutable entries cross a branch. Remaining rounds are estimated.
    old = list(h.get("roof_tracks", ()))
    tracks = []
    clock = []
    d["roof4"] = True
    balls = [v for v in d["flight"] if v[9] == -75]
    d["roof_event"] = bool(balls)
    for z, g in zip(d["z"], d["geom"], strict=True):
        k, r, x, hp = z[:4]
        if k not in (23, 28, 30):
            clock.append([0, 0])
            continue
        if k != 23:
            d["roof_event"] = True
        key = (k, r, g[23] if k == 28 else -1)
        match = min(
            (
                (abs(p[1] - x) + abs(p[2] - hp) / 3000 + abs(j) * 1e-6, j)
                for j, p in enumerate(old)
                if p[0] == key and -0.2 <= p[1] - x <= 0.7 and p[2] >= hp
            ),
            default=(0, None),
        )[1]
        started = now
        used = 0
        was = False
        if match is not None:
            _, _, _, started, used, was = old.pop(match)
        active = bool(g[22])
        if k == 23:
            # No access to the sampled fuse. Only project a pop after the
            # visible walking animation stops without biting or freezing.
            active = bool(g[7] < 0.001 and not z[7] and not g[20])
            if not was:
                started = now
            if active:
                d["roof_event"] = True
            clock.append([max(0.01, 1.1 - (now - started)) if active else -1, 0])
        elif k == 28:
            clock.append([max(-10.0, 3.75 - (now - started)), 0])
        else:
            if active and not was:
                started = now
            elapsed = now - started
            if was and not active:
                used = min(20, used + max(1, int((elapsed + 2.1) // 3)))
            fired = int((elapsed + 2.1) // 3) if active else 0
            # If an observed ball is already in flight the matching shot is spent.
            if (
                active
                and any(v[0] == r and v[1] > x - 3 for v in balls)
                and elapsed - 3 * fired > 0.35
            ):
                fired += 1
            clock.append(
                [max(0.0, 0.9 + 3 * fired - elapsed) if active else 0.9, max(0, 20 - used - fired)]
            )
        tracks.append((key, x, hp, started, used, active))
    h["roof_tracks"] = tuple(tracks)
    d["roof_clock"] = clock


def watch(d, h):
    """Only public packets. A rising squash leaves the plant list before its hit."""
    track_roof(d, h)
    t = d["tick"]
    old = h.get("aims", {}) if t else {}
    active = {}
    air = []
    for kind, r, c, *_ in d["plants"]:
        if kind != 17:
            continue
        center = d["xy"][9 * r + c][0]
        targets = []
        for z, b in zip(d["z"], d["geom"]):
            if z[1] != r or z[0] == 28 or b[25] or b[9] or b[17] or b[19]:
                continue
            x = b[0]
            w = b[2]
            overlap = min(center + 25, x + w) - max(center - 20, x)
            if x + w >= center - 20 and overlap >= (-110 if z[7] else -70):
                targets.append((overlap, x + w * 0.5 - (0 if z[7] or b[22] else 24 * b[7])))
        if targets:
            first = old.get((r, c), (t, 0))[0]
            active[r, c] = (first, max(targets)[1])
    for (r, c), (start, aim) in old.items():
        if (
            (r, c) not in active
            and 50 <= t - start <= 150
            and not any(k == 17 and u == r and v == c for k, u, v, *_ in d["plants"])
        ):
            # Last observed aim. The exact phase of an animation is hidden.
            air.append((r, aim, t + 30))
    air.extend(v for v in h.get("landings", ()) if t and v[2] > t)
    h["aims"] = active
    h["landings"] = tuple(air)
    d["pending_squash"] = tuple((r, x, (end - t) / 100) for r, x, end in air)


def unpack(h, legal, y, width):
    # The two outputs are independent. A support can buy time AND allow a
    # subsequent placement. Never require the beam to choose a specific top.
    h["support_local"] = {}
    h["support_windows"] = {}
    h["support_options"] = {}
    for a, row in zip(legal, y, strict=True):
        if not 0 < a < 541 or not row[width + 2] and not row[width]:
            continue
        eta, delay, expiry, local = map(float, row[width : width + 4])
        if delay > 0:
            h["support_windows"][a] = (eta, delay)
        if local:
            h["support_local"][a] = int(local)
        h["support_options"][a] = (
            expiry,
            tuple((i, float(t)) for i, t in enumerate(row[width + 4 :]) if t > 0 and t < expiry),
        )
    return y[:, :width].copy()


def plans(d, h, fn):
    pending = d["pending_squash"]
    if pending:
        d = dict(
            d, flight=d["flight"] + [[r, x, t, 0, 0, 0, 0, 0, 0, -1800] for r, x, t in pending]
        )
    ps = []
    now = d["tick"] / 100
    for i, r, c, hp, sleep, ready in d["plants"]:
        if sleep:
            continue
        age = max(0, now - h["born"].get((i, r, c), now))
        ps.append(
            (
                {37: 0, 23: 1, 4: 2, 17: 2, 19: 2, 2: 2}.get(i, 3),
                [i, 9 * r + c, hp, 0 if ready else max(0.5, 15.9 - age), age],
            )
        )
    ps = np.array([v for _, v in sorted(ps, key=lambda x: x[0])], np.float64)
    deck = d["deck"]
    nr = len(d["lanes"])
    data = [nr, len(deck), d["sun"], len(d["flight"])]
    for i, cd in zip(deck, d["cd"], strict=True):
        _, cost, reload, *_ = CARDS[i]
        data.extend([i, cost, cd / 100, ceil((reload + 1) / 50) * 0.5])
    sh = np.full((54, 2), [-1, 0], np.float64)
    for cell, kind, mask in d["shovel"]:
        sh[cell] = kind, mask
    assert all(len(v) == 10 for v in d["flight"])
    data.extend(x for v in d["xy"] for x in v)
    data.extend(sh.ravel())
    data.extend(x for v in d["flight"] for x in v)
    data.append(min(10.87, 5.62 + now * 0.013))
    b = np.array(data, np.float64)
    m = np.array(d["sites"], np.uint64)
    order = sorted(range(len(d["z"])), key=lambda j: d["z"][j][2])
    z = np.array([d["z"][j] + d["geom"][j] for j in order], np.float64)
    a = np.asarray(d["legal"], np.int32)
    assert all(len(v) == 34 for v in z) and all(0 <= x <= 432 or 541 <= x < 541 + 9 * nr for x in a)
    out = np.zeros((len(a), 38), np.float64)
    b = np.r_[b, np.asarray([d["roof_clock"][j] for j in order], dtype=np.float64).ravel()]
    rc = fn(
        b.ctypes.data,
        m.ctypes.data,
        ps.ctypes.data,
        len(ps),
        z.ctypes.data,
        len(z),
        a.ctypes.data,
        len(a),
        out.ctypes.data,
    )
    if rc or not np.isfinite(out).all():
        raise RuntimeError((rc, d["tick"]))
    return unpack(h, d["legal"], out, 26)


class Forecast:
    """One adapter per game. The native interface expects contiguous float64 arrays."""

    def __init__(self, weights):
        self.weights = weights
        self.h = {}
        self.calls = 0
        self.clock = VisibleClock()
        self.records = np.zeros((1022, 4, 96), dtype=np.float64)
        # solve_layers writes four adjacent views through one output pointer.
        self.memory = np.zeros(7 * 54 * 8 + (541 + 8 * 54) * 10 + 54 * 8 * 12)
        split = 7 * 54 * 8 + (541 + 8 * 54) * 10
        self.pairs = self.memory[: 6 * 54 * 8].reshape(54, 8, 6)
        self.tail = self.memory[6 * 54 * 8 : 7 * 54 * 8].reshape(54, 8)
        self.lanes = self.memory[7 * 54 * 8 : split].reshape(-1, 2, 5)
        self.follow = self.memory[split:].reshape(54, 8, 12)

    def observe(self, q):
        if q["level"] != 49 or q["mowers"] or q["deck"] != DECK:
            raise ValueError("Expected a 5-9 episode with the sequence deck")
        d = {k: q[k] for k in KEYS}
        tactical.observe(d, self.h)
        watch(d, self.h)
        self.ages = {k: (q["tick"] - v[0]) * 0.01 for k, v in self.h["aims"].items()}
        self.clock.see(d)
        return d

    def __call__(self, q, pending):
        d = self.observe(q)
        self.argument = argument(suffix(pending, q["tick"], q["legal"]), q["tick"])
        forecast = plans(d, self.h, self.solve)
        menu = tactical.for_menu(q, self.pairs[:, :, 0])
        # Site masks constrain the native forecast. The original root encoder
        # counts every unoccupied support, including temporarily blocked tiles.
        d.pop("sites")
        rows = tactical.projection(d, self.h, self.weights, self, forecast, menu)
        return encode(q, self.h, self.records, menu, rows)

    def solve(self, *args):
        self.records.fill(0.0)
        self.pairs.fill(0.0)
        self.tail.fill(np.nan)
        self.lanes.fill(np.nan)
        self.follow.fill(np.nan)
        self.calls += 1
        args, keep = self.clock.inputs(args)
        if args[3]:
            v = np.ctypeslib.as_array((ct.c_double * (args[3] * 5)).from_address(args[2])).reshape(
                -1, 5
            )
            for unit in v:
                if unit[0] == 17:
                    unit[3] = -self.ages.get(divmod(int(unit[1]), 9), 0.0)
        return solver()(
            *args, self.pairs.ctypes.data, self.argument.ctypes.data, self.records.ctypes.data
        )
