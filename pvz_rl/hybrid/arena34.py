"""Frozen policy evaluation through the TV_PARAMS, NET34 and TV_RUN commands."""

import json
from pathlib import Path
import numpy as np


def load():
    return json.loads(Path(__file__).with_name("strategy.json").read_text("utf-8"))


def fmt(values):
    return " ".join(format(float(v), ".15g") for v in values)


def replay(g, c, spec, detail=1, branch=None, until=-1, net=None):
    l, m, s = spec
    assert len(c["deck"]) == 10 and len(c["weights"]) == 100 and (l - 1) // 10 + 1 == c["world"]
    if not g.request("TV_PARAMS " + str(c["family"]) + " " + fmt(c["weights"]))["ok"]:
        raise RuntimeError("the engine refused the stage parameters")
    if net is not None:
        if not g.request("NET34 " + net)["ok"]:
            raise RuntimeError("the engine refused the reranker")
        detail |= 8
    suffix = ""
    if branch is not None:
        detail |= 4
        suffix = f" {until} {len(branch)}" + "".join(f" {t} {a}" for t, a in branch)
    r = g.request(f"TV_RUN {s} {l} {m} {detail}" + suffix)
    assert not r["mowers"] and (r["outcome"] != "playing" or r["tick"] == until)
    r.update(seed=s, level=l, mult=m, strict=r["outcome"] == "win" and r["cleared"] == r["waves"])
    return r


def policy_line(net, l):
    return str(net["gain"][str(l)]) + " " + net["network"]


def single(g, net, sp, trace=1):
    l, m, s = sp
    return replay(g, net["configs"][str(l)], sp, trace, net=policy_line(net, l))


def rerank(event, net, level):
    """Score one logged [time,..., board60, actions] using the deployed 24-unit head."""
    rows = event[-1]
    if not 1 <= len(rows) <= 3:
        raise ValueError("expected the native shortlist (one to three actions)")
    weights = np.fromstring(net["network"], sep=" ")
    w = weights[1:].reshape(24, 102)
    x = np.array([event[6] + a[2:] for a in rows])
    logits = np.maximum(0, x @ w[:, :100].T + w[:, 100]) @ w[:, 101] + weights[0]
    scale = net["gain"][str(level)] if len(rows) > 1 else 0.0
    corrected = np.array([a[1] for a in rows]) + scale * np.tanh(logits)
    return rows[int(corrected.argmax())][0], corrected
