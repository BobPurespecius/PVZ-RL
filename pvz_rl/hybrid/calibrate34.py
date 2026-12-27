"""Continuation risk, two-step returns and offline action ranking."""

import torch
from torch import nn
from torch.nn import functional as F
import numpy as np

DEV = "cpu"


def credit(k, d, w, waves, won=False):
    return 0.035 * k + 0.00004 * d + 0.2 * w / waves + float(won)


def total(r):
    return credit(r["kills"], r["damage"], r["cleared"], r["waves"], r["outcome"] == "win")


def upto(e, r):
    return credit(e[2], e[3], e[4], r["waves"])


class Continuation(nn.Module):
    def __init__(self):
        super().__init__()
        self.start = nn.Linear(60, 96)
        self.blocks = nn.ModuleList(
            [
                nn.Sequential(nn.LayerNorm(96), nn.Linear(96, 96), nn.SiLU(), nn.Linear(96, 96))
                for _ in range(2)
            ]
        )
        self.out = nn.Sequential(nn.LayerNorm(96), nn.Linear(96, 7))

    def forward(self, x):
        h = self.start(x)
        for layer in self.blocks:
            h = h + layer(h)
        y = self.out(h)
        return torch.cat([F.softplus(y[:, :1]), y[:, 1:]], 1)


def tensors(*data):
    return [torch.as_tensor(np.asarray(v), device=DEV, dtype=torch.float32) for v in data]


def readout():
    return nn.Sequential(nn.Linear(100, 24), nn.ReLU(), nn.Linear(24, 1))


def alternative(e):
    a = e[-1][0][0]
    return max(range(1, len(e[-1])), key=lambda k: ((e[-1][k][0] - 1) // 54 != (a - 1) // 54, -k))


def riskfit(games, b):
    data = []
    scales = []
    ys = []
    mask = []
    wt = []
    stage = []
    for r, z, split in games:
        v = b[r["level"], r["mult"]]
        for e in r["tape"]:
            amount = upto(e, r)
            dt = r["tick"] - e[0]
            lost = r["outcome"] != "win"
            data.append(e[6])
            stage.append(r["level"])
            scales.append([max(0.0, v - amount), total(r) - amount])
            ys.append([float(lost and dt <= k) for k in (1000, 2000, 4000, 7500)] + [float(lost)])
            mask.append(split == "test")
            # Downweight the archive, which was deliberately oversampled near failure.
            wt.append(0.055 if split == "archive" else 1.0)
    x, sc, y, mask, w = tensors(data, scales, ys, mask, wt)
    held = mask.bool()
    w[held] = 0
    ensemble = []
    states = []
    optim = []
    for k in range(3):
        torch.manual_seed(34081 + k)
        n = Continuation().to(DEV)
        opt = torch.optim.AdamW(n.parameters(), lr=0.0012, weight_decay=0.02)
        for step, i in enumerate(torch.multinomial(w, 700 * 256, replacement=True).view(700, -1)):
            out = n(x[i])
            loss = F.binary_cross_entropy_with_logits(out[:, 1:6], y[i])
            opt.zero_grad(set_to_none=True)
            loss.backward()
            nn.utils.clip_grad_norm_(n.parameters(), 1.0, error_if_nonfinite=True)
            opt.step()
        ensemble.append(n.eval())
        states.append(n.state_dict())
        optim.append(opt.state_dict())
    return ensemble


@torch.no_grad()
def risk(nets, x):
    # The short horizon receives more weight at a decision boundary.
    scores = torch.stack([n(x)[:, 1:6].sigmoid() for n in nets]).mean(0)
    return (scores * x.new_tensor([0.05, 0.1, 0.2, 0.25, 0.4])).sum(1)


def improve(games, b, nets):
    queries = []
    for r, z, s in games:
        for a in z["paths"]:
            for leaf in a["leaves"]:
                if not leaf["leaf"]:
                    leaf["id"] = len(queries)
                    queries.append(leaf["end"][6])
    prob = risk(nets, tensors(queries)[0]).tolist()
    ex = []
    targets = []
    for r, z, split in games:
        if not z["paths"]:
            continue
        peak = b[r["level"], r["mult"]]

        def add(e, idx, gap):
            p = e[-1]
            ex.append(
                ([e[6] + p[j][2:] for j in (0, idx)], [p[0][1], p[idx][1]], gap, split, r["level"])
            )

        values = []
        for a in z["paths"]:
            vals = []
            for leaf in a["leaves"]:
                if leaf["leaf"]:
                    v = total(leaf["leaf"])
                else:
                    u = upto(leaf["end"], r)
                    v = u + max(0.0, peak - u) * (1 - prob[leaf["id"]])
                vals.append(v)
            if len(vals) == 2:
                add(a["child"], alternative(a["child"]), vals[1] - vals[0])
            values.append(0.4 * vals[0] + 0.6 * max(vals))
        add(z["root"], z["paths"][1]["index"], values[1] - values[0])
        targets.append([r["level"], r["seed"], z["root"][0], *values])
    return ex


def learn(examples):
    f, p, d, s, ls = zip(*examples)
    x, p, d = tensors(f, p, d)
    test = torch.tensor([v == "test" for v in s], device=DEV)
    old = torch.tensor([v == "archive" for v in s], device=DEV)
    target = torch.tanh(d * 0.85)
    train = ~test
    weights = 0.22 + target.abs()
    weights[test] = 0.0
    weights[old] *= 0.65
    torch.manual_seed(34951)
    n = nn.Sequential(nn.Linear(100, 23), nn.ReLU(), nn.Linear(23, 1)).to(DEV)
    optimizer = torch.optim.AdamW(n.parameters(), lr=0.0022, weight_decay=0.022)
    for step, ii in enumerate(torch.multinomial(weights, 300 * 128, replacement=True).view(300, -1)):
        v = n(x[ii]).squeeze(-1)
        gap = v[:, 1] - v[:, 0]
        loss = F.smooth_l1_loss(gap, target[ii], beta=0.4) + 0.32 * v.square().mean()
        optimizer.zero_grad(set_to_none=True)
        loss.backward()
        nn.utils.clip_grad_norm_(n.parameters(), 1.0, error_if_nonfinite=True)
        optimizer.step()
    with torch.no_grad():
        y = n(x).squeeze(-1)
        diff = y[:, 1] - y[:, 0]
        # Penalize an override using a learned quantile of training drift. No fixed move or location.
        margin = float(diff[~old & train].quantile(0.945).clamp_min(0.01))
        head = readout()
        head[0].weight[:-1].copy_(n[0].weight)
        head[0].bias[:-1].copy_(n[0].bias)
        head[2].weight[:, :-1].copy_(n[2].weight)
        head[2].bias.copy_(n[2].bias)
        head[0].weight[-1].zero_()
        head[0].bias[-1] = 1.0
        head[0].weight[-1, 75] = -2.0
        head[2].weight[0, -1] = margin
        v = head(x.cpu()).squeeze(-1).tanh().to(DEV)
        measured = {}
        for name, mask in [("fit", train), ("test", test)]:
            out = (p + v * 0.65).argmax(1)
            measured[name] = dict(
                n=int(mask.sum()),
                interventions=int(out[mask].sum()),
                predicted_changes=int((target[mask] > 0.15).sum()),
                better=int(((target[mask] > 0.01) & (out[mask] > 0)).sum()),
                worse=int(((target[mask] < -0.01) & (out[mask] > 0)).sum()),
            )
    return head, margin, measured
