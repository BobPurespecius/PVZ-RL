"""PPO objective, gradient clipping and KL-based line search."""

import numpy as np
from . import replan_reward_value as value
from .plan_contract_policy import TEMPERATURE, UNIFORM_EXPLORATION


def update(network, rows, epochs=8, task_weights=None, lr=0.0006, device=None):
    import torch
    import torch.nn.functional as F

    torch.set_num_threads(2)
    device = device or ("cuda" if torch.cuda.is_available() else "cpu")
    params = [torch.nn.Parameter(torch.as_tensor(w, device=device).clone()) for w in network[:8]]
    files, advantages, info = value.crossfit_prepare(network, rows)
    groups = sorted({r["m"] for r in rows})
    counts = {m: sum(len(a) for a, r in zip(advantages, rows) if r["m"] == m) for m in groups}
    rms = {
        m: max(
            0.1,
            float(
                np.sqrt(
                    np.mean(np.concatenate([a for a, r in zip(advantages, rows) if r["m"] == m]) ** 2)
                )
            ),
        )
        for m in groups
    }
    total = sum(counts.values())
    if task_weights is None:
        task_weights = {m: 1.0 / len(groups) for m in groups}
    assert set(task_weights) == set(groups) and abs(sum(task_weights.values()) - 1.0) < 1e-6
    credits = [a / rms[r["m"]] * task_weights[r["m"]] / counts[r["m"]] for a, r in zip(advantages, rows)]

    def batches(file, credit):
        with np.load(file) as z:
            x, n, ids, chosen, old = (z[k] for k in ("x", "lengths", "ids", "selected", "probs"))
        offset = n.cumsum() - n
        for i in range(0, len(n), 64):
            j = min(i + 64, len(n))
            lo, hi = int(offset[i]), int(offset[j - 1] + n[j - 1])
            yield tuple(
                torch.as_tensor(v, device=device)
                for v in (x[lo:hi], n[i:j], ids[i:j], chosen[i:j], old[i:j], credit[i:j])
            )

    def predict(batch):
        x, n, ids, *_ = batch
        a, b, c, d, e, f, g, h = params
        z = F.relu(F.linear(F.relu(F.linear(x, a, b)), c, d))
        pooled = torch.segment_reduce(z, "max", lengths=n.long())
        pos = (n.cumsum(0) - n)[:, None] + ids.clamp_min(0)
        logits = F.linear(
            F.relu(F.linear(z[pos], e[:, :128], f) + F.linear(pooled, e[:, 128:])[:, None, :]), g, h
        ).squeeze(-1)
        mask = ids >= 0
        logits = logits.masked_fill(~mask, -torch.inf)
        return (1.0 - UNIFORM_EXPLORATION) * F.softmax(
            logits / TEMPERATURE, dim=1
        ) + UNIFORM_EXPLORATION * mask / mask.sum(1, keepdim=True)

    def divergence():
        total_kl = 0.0
        with torch.no_grad():
            for f, credit in zip(files, credits):
                for batch in batches(f, credit):
                    old = batch[4]
                    new = predict(batch)
                    total_kl += float(
                        (old * (old.clamp_min(1e-9).log() - new.clamp_min(1e-9).log())).sum()
                    )
        return total_kl / total

    optimizer = torch.optim.Adam(params, lr=lr)
    error = 0.0
    accepted = 0
    kl = 0.0
    norm = 0.0
    for epoch in range(epochs):
        optimizer.zero_grad()
        for file, credit in zip(files, credits):
            for batch in batches(file, credit):
                chosen, old, adv = batch[3:]
                p = predict(batch)
                if epoch == 0:
                    error = max(error, float((p.detach() - old).abs().max()))
                i = chosen[:, None].long()
                ratio = p.gather(1, i).squeeze(1) / old.gather(1, i).squeeze(1).clamp_min(1e-9)
                loss = -torch.minimum(ratio * adv, ratio.clamp(0.85, 1.15) * adv).sum()
                loss.backward()
        assert error < 1e-4, error
        norm = float(torch.nn.utils.clip_grad_norm_(params, 1.0))
        before = [p.detach().clone() for p in params]
        optimizer.step()
        kl = divergence()
        if kl > 0.018:
            after = [p.detach().clone() for p in params]
            for shrink in (0.5, 0.25, 0.125, 0.0625, 0.0):
                with torch.no_grad():
                    for p, a, b in zip(params, before, after):
                        p.copy_(a + shrink * (b - a))
                kl = divergence()
                if kl <= 0.018:
                    accepted += int(shrink > 0.0)
                    break
            break
        accepted += 1

    updated = [p.detach().cpu().numpy() for p in params] + network[8:]

    return updated, dict(
        rows=info, samples=total, epochs=accepted, kl=kl, probability_error=error, gradient=norm
    )
