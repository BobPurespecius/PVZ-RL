"""One shared actor, independent LayerNorm critic, ten task-wise PopArt heads."""

import math
import torch
import numpy as np
from torch import nn
import torch.nn.functional as F
from . import adventure_ppo as old

SEED = 122617
from .adaptive_net import stack
from .campaign_net import model


class Actor(nn.Module):
    def __init__(self):
        super().__init__()
        self.net = model()
        for key in ("pick_card", "pick_state", "pick_world", "pick_score"):
            delattr(self.net, key)
        self.net.critic = nn.Identity()
        self.move_offset = nn.Parameter(torch.zeros(10, 50))
        self.wait_offset = nn.Parameter(torch.zeros(10))

    def forward(self, t, x):
        logits, _ = self.net(*x)
        ids = F.pad(x[2], (0, 2), value=48)
        ids[:, -1] = 49
        bias = self.move_offset[t].gather(1, ids)
        return torch.cat(
            (logits[:, :1] + self.wait_offset[t, None], logits[:, 1:] + bias.repeat_interleave(54, 1)), 1
        )


class PopArt(nn.Module):
    """Running sample moments in float64. Reparameterize the output without changing raw V."""

    def __init__(self, d):
        super().__init__()
        self.head = nn.Linear(d, 10)
        for name in ("count", "mean", "m2"):
            self.register_buffer(name, torch.zeros(10, dtype=torch.float64))

    @property
    def sigma(self):
        var = self.m2 / self.count.clamp_min(1)
        return torch.where(self.count == 0, 1.0, var.clamp_min(1e-6).sqrt()).float()

    def forward(self, h, t):
        return self.head(h).gather(1, t[:, None]).squeeze(1)

    def raw(self, y, t):
        return y * self.sigma[t] + self.mean.float()[t]

    def target(self, x, t):
        return (x - self.mean.float()[t]) / self.sigma[t]

    @torch.no_grad()
    def update(self, x, t, optimizer=None):
        prev, mu = self.sigma, self.mean.float().clone()
        x = x.double()
        n = torch.bincount(t, minlength=10).double()
        center = torch.zeros_like(n).scatter_add_(0, t, x) / n.clamp_min(1)
        within = torch.zeros_like(n).scatter_add_(0, t, (x - center[t]).square())
        delta = center - self.mean
        frac = n / (self.count + n).clamp_min(1)
        self.m2.add_(within + delta.square() * self.count * frac)
        self.mean.add_(delta * frac)
        self.count.add_(n)
        scale = prev / self.sigma
        self.head.weight.mul_(scale[:, None])
        self.head.bias.mul_(prev).add_(mu - self.mean.float()).div_(self.sigma)
        if optimizer:
            for p, s in ((self.head.weight, scale[:, None]), (self.head.bias, scale)):
                state = optimizer.state.get(p, {})
                if "exp_avg" in state:
                    state["exp_avg"].mul_(s)
                    state["exp_avg_sq"].mul_(s.square())


class Critic(nn.Module):
    def __init__(self, attr):
        super().__init__()
        self.register_buffer("attr", attr.clone())
        self.emb = nn.Embedding(49, 8, padding_idx=48)
        self.grid = nn.Sequential(
            nn.Conv2d(96, 32, 3, padding=1),
            nn.GroupNorm(4, 32),
            nn.SiLU(),
            nn.Conv2d(32, 32, 3, padding=1),
            nn.GroupNorm(4, 32),
            nn.SiLU(),
            nn.Conv2d(32, 32, 3, padding=1),
            nn.SiLU(),
        )
        self.card = nn.Sequential(nn.Linear(20, 32), nn.LayerNorm(32), nn.SiLU())
        self.mix = nn.Sequential(
            nn.Linear(266, 192),
            nn.LayerNorm(192),
            nn.SiLU(),
            nn.Linear(192, 256),
            nn.LayerNorm(256),
            nn.SiLU(),
        )
        self.pop = PopArt(256)

    def forward(self, t, x):
        b, ids, deck, cd, counts, g, mask, aux = x
        z = self.grid(torch.cat((b, aux, self.emb(ids).flatten(-2)), -1).permute(0, 3, 1, 2))
        valid = mask[:, 1:541].reshape(-1, 10, 54).any(-1)
        facts = torch.stack((cd / 5000, 1 / (1 + cd / 100), counts, valid.float()), -1)
        cards = self.card(torch.cat((self.emb(deck), self.attr[deck], facts), -1))
        h = self.mix(torch.cat((z.mean(-1).flatten(1), cards.mean(1), cards.amax(1), g), 1))
        return self.pop(h, t)


def build(device="cpu", parent=None):
    """Pass the reference actor state for transfer. Without it, initialize a fresh model."""
    torch.manual_seed(SEED)
    a = Actor()
    c = Critic(a.net.attr)
    if parent is not None:
        state = parent["model"]
        a.load_state_dict({k: state[k.replace("net.", "actors.0.", 1)] for k in a.state_dict()})
        with torch.no_grad():
            c.emb.weight.copy_(a.net.plant.weight[:, :8])
            for k in ("weight", "bias"):
                getattr(c.mix[3], k).copy_(state["actors.0.critic.0." + k])
    with torch.no_grad():
        nn.init.orthogonal_(c.pop.head.weight, gain=0.01)
        nn.init.zeros_(c.pop.head.bias)
    a.to(device)
    c.to(device)
    assert sum(p.numel() for net in (a, c) for p in net.parameters()) <= 2155399
    assert not set(a.parameters()).intersection(c.parameters())
    ao = torch.optim.Adam(
        [
            dict(params=a.net.parameters(), lr=4e-6),
            dict(params=[a.move_offset, a.wait_offset], lr=0.001),
        ],
        eps=1e-5,
    )
    co = torch.optim.Adam(c.parameters(), lr=3e-4, eps=1e-5)
    return a, c, ao, co


def normalize_tasks(adv, t, valid):
    scaled = torch.zeros_like(adv)
    for i in range(10):
        m = (t == i) & valid
        s = adv[m]
        if s.numel():
            scaled[m] = (s - s.mean()) / (s.std(unbiased=False) + 1e-8)
    return scaled


def take(x, idx):
    return tuple(z[idx] for z in x)


def equal_batches(groups, cap=320):
    # Each task appears exactly once per minibatch with mean loss weight 1/10.
    # Split a permutation of each task: no replay and no truncation of long games.
    steps = min(min(map(len, groups)), math.ceil(sum(map(len, groups)) / cap))
    if not steps:
        raise ValueError("missing task")
    chunks = [torch.tensor_split(ix[torch.randperm(len(ix), device=ix.device)], steps) for ix in groups]
    for batch in zip(*chunks):
        weights = torch.cat([torch.full((len(ix),), 0.1 / len(ix), device=ix.device) for ix in batch])
        yield torch.cat(batch), weights


def cosine_table(grads):
    flat = torch.stack(grads)
    norm = flat.norm(dim=1)
    unit = flat / norm.clamp_min(1e-12)[:, None]
    cs = unit @ unit.T
    if not torch.isfinite(cs).all():
        raise RuntimeError("nonfinite gradient")
    return norm.tolist(), cs.tolist()


def gradient(loss, net):
    tensors = torch.autograd.grad(loss, tuple(net.parameters()))
    return torch.cat([g.flatten() for g in tensors]).detach()


def optimize(loss, net, opt):
    opt.zero_grad(set_to_none=True)
    loss.backward()
    mag = nn.utils.clip_grad_norm_(net.parameters(), 0.5, error_if_nonfinite=True)
    opt.step()
    return float(mag)


def conditional_logp(logits, wait_shift=None):
    """Log policy given exogenous, parameter-independent wait noise.

    A block's noise draw is recorded and reused across both PPO epochs.
    Its density cancels in the likelihood ratio. No policy state is mutated.
    """
    if wait_shift is not None:
        logits = torch.cat((logits[:, :1] + wait_shift[:, None], logits[:, 1:]), dim=1)
    return old.behavior_logp(logits)


def update(models, rows, rolls, *, decision_mask=None):
    actor, critic, ao, co = models
    dev = next(actor.parameters()).device
    if len(rows) != 25 or len(rolls) != 25:
        raise ValueError("incomplete rollout")
    actor.train()
    critic.train()
    # Pack one episode at a time to avoid duplicating the entire batch in host RAM.
    pieces = []
    labels = []
    for r, b in zip(rows, rolls):
        assert r["decisions"] == len(b["a"]) == len(b["states"])
        pieces.append(stack(b.pop("states"), dev))
        labels.extend([r["task"]] * r["decisions"])
    x = tuple(torch.cat(z) for z in zip(*pieces))
    del pieces
    t = torch.tensor(labels, device=dev)
    act = torch.as_tensor(np.concatenate([b["a"] for b in rolls]), device=dev, dtype=torch.long)
    log = torch.as_tensor(np.concatenate([b["log"] for b in rolls]), device=dev, dtype=torch.float32)
    shifts = None
    if any("wait_shift" in b for b in rolls):
        if not all(len(b["wait_shift"]) == len(b["a"]) for b in rolls):
            raise ValueError("missing per-turn exploration draw")
        shifts = torch.as_tensor(
            np.concatenate([b["wait_shift"] for b in rolls]), device=dev, dtype=torch.float32
        )
    valid = x[6].sum(1) > 1
    if not x[6].gather(1, act[:, None]).all():
        raise ValueError("bad recorded action")
    if act[~valid].any():
        raise ValueError("bad forced wait")
    if decision_mask is not None:
        valid = valid & decision_mask(x[6])
    pop = critic.pop

    def predict():
        with torch.no_grad():
            return torch.cat(
                [critic(t[ix], take(x, ix)) for ix in torch.arange(len(t), device=dev).split(512)]
            )

    # All values and lambda targets are computed before either optimizer takes a step.
    raw = pop.raw(predict(), t)
    values = raw.cpu().numpy()
    parts = []
    j = 0
    for b in rolls:
        n = len(b["a"])
        parts.append(old.gae(b["rewards"], values[j : j + n]))
        j += n
    gae, target = [torch.as_tensor(np.concatenate(items), device=dev) for items in zip(*parts)]
    adv = normalize_tasks(gae, t, valid)
    pop.update(target, t, co)
    y = pop.target(target, t)
    before = predict()
    shift = float((pop.raw(before, t) - raw).abs().max())
    if shift > 2e-4:
        raise ValueError(f"PopArt discontinuity {shift}")
    ag = [torch.where((t == i) & valid)[0] for i in range(10)]
    cg = [torch.where(t == i)[0] for i in range(10)]

    def delta(ix):
        lp = conditional_logp(actor(t[ix], take(x, ix)), None if shifts is None else shifts[ix])
        lp = lp.gather(1, act[ix, None]).flatten()
        return lp - log[ix]

    # Pre-update probes at fixed weights. Uniform within each task, up to 128 states.
    ga, gc = [], []
    max_err = 0.0
    for i in range(10):

        def probe(idx):
            return idx[torch.randperm(len(idx), device=dev)[:128]]

        ix = probe(ag[i])
        d = delta(ix)
        max_err = max(max_err, float(d.detach().abs().max()))
        ga.append(gradient(old.surrogate(d, adv[ix]), actor))
        ix = probe(cg[i])
        gc.append(gradient(F.mse_loss(critic(t[ix], take(x, ix)), y[ix]), critic))
    if max_err > 0.01:
        raise RuntimeError(f"policy changed during collection: {max_err}")
    an, cos = cosine_table(ga)
    cn, _ = cosine_table(gc)
    del ga, gc
    kl = []
    a_steps = c_steps = 0
    for _ in range(2):
        for ix, w in equal_batches(ag):
            d = delta(ix)
            ratio = d.clamp(-15, 15).exp()
            kl.append(float(((ratio.detach() - 1 - d.detach()) * w).sum()))
            if kl[-1] > old.TARGET_KL:
                break
            surrogate = torch.minimum(ratio * adv[ix], ratio.clamp(1 - old.CLIP, 1 + old.CLIP) * adv[ix])
            optimize(-(surrogate * w).sum(), actor, ao)
            a_steps += 1
        if kl[-1] > old.TARGET_KL:
            break
    if not a_steps:
        raise RuntimeError("no actor update")
    for _ in range(2):
        for ix, w in equal_batches(cg):
            error = critic(t[ix], take(x, ix)) - y[ix]
            optimize((error.square() * w).sum(), critic, co)
            c_steps += 1
    after = predict()
    rmse = lambda z: float(z.square().mean().sqrt())
    stats = []
    for i, ix in enumerate(cg):
        stats.append(
            dict(
                task=i,
                frames=len(ix),
                choices=len(ag[i]),
                mu=float(pop.mean[i]),
                sigma=float(pop.sigma[i]),
                raw_rmse=rmse(raw[ix] - target[ix]),
                norm_rmse=rmse(before[ix] - y[ix]),
                fit_rmse=rmse(pop.raw(after[ix], t[ix]) - target[ix]),
                fit_norm_rmse=rmse(after[ix] - y[ix]),
                actor_grad=an[i],
                critic_grad=cn[i],
                adv_mean=float(adv[ag[i]].mean()),
                adv_std=float(adv[ag[i]].std(unbiased=False)),
                conflict=sum(cos[i][k] < 0 for k in range(10) if k != i) / 9,
            )
        )
    return dict(
        tasks=stats,
        cosine=cos,
        popart_drift=shift,
        actor_steps=a_steps,
        critic_steps=c_steps,
        max_logp_error=max_err,
        kl=kl,
    )
