"""Cross-fitted ridge baseline, excluding both draws of the target seed."""

import numpy as np
from .replan_reward import reward_to_go, own_values


def state_features(file, network):
    with np.load(file) as z:
        x, n = z["x"], z["lengths"]
    offset = n.cumsum() - n
    hidden = np.maximum(np.maximum(x @ network[0].T + network[1], 0) @ network[2].T + network[3], 0)
    maximum = np.maximum.reduceat(hidden, offset, axis=0)
    mean = np.add.reduceat(hidden, offset, axis=0) / n[:, None]
    return np.column_stack((maximum, mean))


def estimate(training, features):
    x = np.concatenate([v["features"] for v in training], axis=0)
    y = np.concatenate([v["own"] for v in training], axis=0)
    mean = x.mean(0)
    scale = np.maximum(x.std(0), 0.01)
    x = np.column_stack((np.ones(len(x)), np.clip((x - mean) / scale, -8, 8)))
    penalty = np.eye(x.shape[1]) * (0.02 * len(x))
    penalty[0, 0] = 0
    w = np.linalg.solve(x.T @ x + penalty, x.T @ y)
    query = np.column_stack((np.ones(len(features)), np.clip((features - mean) / scale, -8, 8)))
    return np.clip(query @ w, 0.0, 30.0)


def crossfit_prepare(network, rows):
    """Each row describes one game. Neighboring rows share multiplier and seed."""
    if len(rows) % 2 or any((a["m"], a["s"]) != (b["m"], b["s"]) for a, b in zip(rows[::2], rows[1::2])):
        raise ValueError("Pair each training seed's two draws")
    tapes = [reward_to_go(r["rewards"]) for r in rows]
    buffer = []
    for i, r in enumerate(rows):
        file = r["file"]
        times = np.asarray(r["times"], dtype=np.int64)
        pooled = state_features(file, network)
        assert len(times) == len(pooled)
        features = np.column_stack((pooled, times / 80000.0))
        buffer.append(
            dict(
                row=r,
                draw=i % 2,
                file=file,
                times=times,
                features=features,
                own=own_values(*tapes[i], times),
                paired=own_values(*tapes[i ^ 1], times),
                episode_return=float(tapes[i][1][0]),
                paired_return=float(tapes[i ^ 1][1][0]),
            )
        )
    files, advantages, info = [], [], []
    errors = {"paired": [], "value": []}
    for b in buffer:
        row = b["row"]
        m, s = row["m"], row["s"]
        others = [v for v in buffer if v["row"]["m"] == m and v["row"]["s"] != s]
        baseline = b["paired"]
        kind = "paired"
        if len({v["row"]["s"] for v in others}) >= 3:
            baseline = estimate(others, b["features"])
            errors["paired"].append(b["own"] - b["paired"])
            errors["value"].append(b["own"] - baseline)
            kind = "crossfit_value"
        adv = b["own"] - baseline
        files.append(b["file"])
        advantages.append(adv.astype("float32"))
        info.append(
            dict(
                seed=s,
                mult=m,
                draw=b["draw"],
                win=row["win"],
                episode_return=b["episode_return"],
                paired_return=b["paired_return"],
                choices=len(adv),
                signal=int((abs(adv) > 1e-7).sum()),
                baseline_kind=kind,
            )
        )
    return files, advantages, info
