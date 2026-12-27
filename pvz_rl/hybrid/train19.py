"""Independent 1-9 experiment. Evaluate proposals using a supplied full-game runner."""

import numpy as np


def rank(rows):
    return (
        sum(r["win"] for r in rows),
        sum(r["strict"] for r in rows),
        sum(10 * r["cleared"] + r["kills"] for r in rows),
    )


def stats(rows):
    return dict(
        n=len(rows),
        rank=rank(rows),
        kills=sum(r["kills"] for r in rows),
        clear=sum(r["cleared"] for r in rows),
        m3=sum(r["win"] for r in rows if r["m"] == 3),
        m4=sum(r["win"] for r in rows if r["m"] == 4),
        four=sum(r["win"] for r in rows if sorted(x[0] for x in r["opening"]) == [0] * 4),
        bucket=sum(r["win"] for r in rows if sorted(x[0] for x in r["opening"]) == [2]),
    )


def search(initial, previous, seeds, play):
    """play(weights, case) returns win, strict, cleared, kills, opening and m."""
    nets = {"P0": previous, "P1": initial}

    def batch(ex, label, tags, cases):
        return {tag: [ex(nets[tag], case) for case in cases] for tag in tags}

    readnet = nets.__getitem__
    write = nets.__setitem__

    def proposals(i, source, prev):
        w = readnet(source)
        rng = np.random.default_rng([122619, i])
        other = readnet(prev)
        bases = [0.0024, 0.002, 0.0022, 0.0014, 0.0015, 0.0014, 0.001]
        tags = []
        step = [1.0, 1.35, 0.85, 1.0, 0.75, 0.9, 0.68, 0.62, 0.5][i - 1]
        for j in range(3):
            delt = []
            for k, base in enumerate(bases):
                x = w[k]
                if j == 0:
                    if i == 1:
                        d = other[k] - x
                    else:
                        d = (x - other[k]) * 0.65 + step * base * rng.normal(size=x.shape)
                elif j == 1:
                    # Mutate complete channels/features together, independent of plant identities.
                    axis = x.shape[-1]
                    d = step * 0.18 * x * (rng.normal(size=axis) * (rng.random(axis) < 0.55))
                else:
                    d = step * 3.25 * base * rng.normal(size=x.shape)
                delt.append(np.asarray(d, dtype=x.dtype))
            for side in [1, -1]:
                prop = [(x + side * d).astype(x.dtype) for x, d in zip(w, delt)] + w[7:]
                tag = "r%02d%s" % (i, "abcdef"[len(tags)])
                write(tag, prop)
                tags.append(tag)
        return tags

    def summary(rows):
        return {k: stats(v) for k, v in rows.items()}

    ex = play
    cur = "P1"
    prev = "P0"
    spares = []
    for i, (screen, confirm) in enumerate(seeds["rounds"], 1):
        rd = f"r{i:02d}"
        names = proposals(i, cur, prev)
        sr = batch(ex, rd + "/screen", [cur] + names, screen)
        top = sorted(names, key=lambda k: rank(sr[k]), reverse=True)[:2]
        cr = batch(ex, rd + "/confirm", [cur] + top, confirm)
        best = max(cr, key=lambda k: rank(cr[k]))
        for k in top:
            if k != best:
                pair = cr[k] + sr[k]
                margin = rank(pair)[0] - rank(cr[cur] + sr[cur])[0]
                spares.append(((margin, *rank(pair)), k))

        if best != cur:
            prev, cur = cur, best
        else:
            prev = cur
    backup = max(spares)[1]
    alias = {"P1": "P1", "P0": "P0", "incumbent": cur, "challenger": backup}
    for tag, src in list(alias.items())[2:]:
        write(tag, readnet(src))
    panel = batch(ex, "archive", list(alias), seeds["archive"])
    winner = max(panel, key=lambda k: rank(panel[k]))
    return nets[winner], summary(panel)
