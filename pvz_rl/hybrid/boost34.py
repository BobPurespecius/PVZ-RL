"""Select 100 scoring coefficients per level at 5x, using an 8+42 split."""

from copy import deepcopy
import numpy as np


def score(rs):
    return [
        len(rs),
        sum(r["outcome"] == "win" for r in rs),
        sum(r["strict"] for r in rs),
        *[round(sum(r[k] for r in rs) / len(rs), 3) for k in ("kills", "cleared", "wave")],
        sum(r["shovels"] for r in rs),
    ]


def metric(rs):
    n, w, c, k, t, v, h = score(rs)
    return w, t, k, c, -h


def select(prev, sp, play):
    """sp maps level ID (string) to 50 training cases. play(policy, case) returns an episode."""

    def batch(out, nets, sp, ids, lo, hi):
        return {
            level: {idx: [play(nets[level][idx], case) for case in sp[level][lo:hi]] for idx in subset}
            for level, subset in ids.items()
        }

    F = None
    if any(len(items) != 50 for items in sp.values()):
        raise ValueError("expected 50 training cases per level")
    nets = {}
    rng = np.random.default_rng(4840012)
    for l in sp:
        w = np.array(prev["configs"][l]["weights"])
        sigma = np.minimum(2.4, 0.32 + 0.20 * np.abs(w))
        nets[l] = [prev]
        for scale in [0.22, 0.38, 0.6, 0.8, 1.1]:
            step = scale * sigma * rng.normal(size=100)
            for sign in [-1, 1]:
                c = deepcopy(prev)
                c["configs"][l]["weights"] = (w + sign * step).tolist()
                nets[l].append(c)
    a = batch(F, nets, sp, {l: range(11) for l in sp}, 0, 8)
    elite = {}
    for l in sp:
        j, k = sorted(range(1, 11), key=lambda idx: metric(a[l][idx]), reverse=True)[:2]
        c = deepcopy(prev)
        c["configs"][l]["weights"] = np.mean(
            [nets[l][i]["configs"][l]["weights"] for i in [j, k]], axis=0
        ).tolist()
        nets[l].append(c)
        elite[l] = [0, j, k, 11]
    b = batch(F, nets, sp, {l: [11] for l in sp}, 0, 8)
    z = batch(F, nets, sp, elite, 8, 50)
    new = deepcopy(prev)
    record = {}
    for l in sp:
        a[l].update(b[l])
        full = {i: a[l][i] + z[l][i] for i in elite[l]}

        def good(i):
            s, t = score(full[i]), score(full[0])
            return score(z[l][i])[1] > score(z[l][0])[1] and s[1] > t[1] and s[-1] <= t[-1] + 25

        j = max([0] + [i for i in elite[l] if good(i)], key=lambda i: metric(full[i]))
        if j:
            new["configs"][l] = deepcopy(nets[l][j]["configs"][l])
        record[l] = dict(
            winner=j, train={i: score(full[i]) for i in full}, rest={i: score(z[l][i]) for i in full}
        )
    return new, record
