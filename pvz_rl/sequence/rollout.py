"""Connect a board + forecast adapter to one paired Monte Carlo rollout."""

from pathlib import Path
import numpy as np
from ..five_native import _episode
from .plan_contract_safe_rolling import SafeRollingActor
from .plan_contract_policy import MAX_CHOICES


def collect_game(network, job, engine, board, forecast, output):
    """board is the initial observation of the MATCH associated with job."""
    l, tag, m, s, draw, key = job
    if board["tick"] != 0 or board["level"] != l or board["mult"] != m:
        raise ValueError("wrong initial observation")
    out = Path(output) / tag
    out.mkdir(parents=True, exist_ok=True)
    path = out / f"{m}_{s}_{draw}.json"
    ctrl = SafeRollingActor(network, forecast, key=key)
    record = []

    def observe(before, after):
        for name in ("kills", "damage"):
            assert after[name] >= before[name] >= 0, (name, before["tick"], before[name], after[name])
        record.append(
            [
                before["tick"],
                after["tick"],
                before["kills"],
                after["kills"],
                before["damage"],
                after["damage"],
                int(after["outcome"] == "win"),
            ]
        )

    final, _, _ = _episode(engine, board, ctrl, observe)
    ctrl.finish(final["tick"])
    if draw < 0:
        return dict(l=l, m=m, s=s, win=int(final["outcome"] == "win"), trace=ctrl.trace)
    samples = ctrl.samples
    inputs, lengths, ids, selected, probs = [], [], [], [], []
    for x, options, j, p in samples:
        inputs.append(x)
        lengths.append(len(x))
        ids.append(options + [-1] * (MAX_CHOICES - len(options)))
        selected.append(j)
        probs.append(list(p) + [0.0] * (MAX_CHOICES - len(p)))
    arr = path.with_suffix(".npz")
    np.savez_compressed(
        arr,
        x=np.concatenate(inputs) if inputs else np.zeros((0, ctrl.w[0].shape[1]), "f"),
        lengths=np.array(lengths, "i"),
        ids=np.array(ids, "i").reshape(-1, MAX_CHOICES),
        selected=np.array(selected, "i"),
        probs=np.array(probs, "f").reshape(-1, MAX_CHOICES),
    )

    times = [row["t"] for row in ctrl.trace if len(row["options"]) > 1]
    if not times or len(times) != len(samples):
        raise ValueError("decision/sample mismatch")
    rewards = out / f"{m}_{s}_{draw}.reward.npz"
    np.savez_compressed(rewards, steps=np.asarray(record, dtype=np.int64))
    return dict(
        l=l, m=m, s=s, win=int(final["outcome"] == "win"), file=arr, rewards=rewards, times=times
    )
