"""Batched TURN50 sampling through the campaign bridge."""

import math
import numpy as np
import torch
from . import adventure_ppo as old
from .adventure_ppo import deck_for, reward, WORLDS, rotation
from .campaign_net import encode
from .adaptive_net import stack
from .balanced_ppo import conditional_logp, update, SEED
from ..engine import Engine


def game_seeds(offset, n):
    # A permutation of uint32. Training, model selection and final panels use disjoint indices.
    return [int((2_654_435_761 * i + 651_293_471) & 0xFFFFFFFF) for i in range(offset, offset + n)]


def task(level, m):
    return 2 * ((level - 1) // 10) + int(m == 5)


def schedule(step):
    seeds = iter(game_seeds(3710000000 + 25 * (step - 1), 25))
    for w in range(5):
        for j in range(5):
            i = (step - 1) * (3 if j < 3 else 2) + (j if j < 3 else j - 3)
            # Offset each four-multiplier block so level and multiplier don't alias.
            m = 1 + (i % len(WORLDS[w]) + w + i // len(WORLDS[w])) % 4 if j < 3 else 5
            yield rotation(w, i + w + (3 if j >= 3 else 0)), m, next(seeds)


def row(spec):
    l, m, s = spec
    return dict(
        level=l,
        mult=m,
        seed=s,
        task=task(l, m),
        deck=deck_for(l),
        counts=[0] * 48,
        peak=0,
        shovels=0,
        decisions=0,
        total=0.0,
        moves=[],
        tail=[],
    )


def record(r, q, a, lp):
    if a not in q["legal"]:
        raise ValueError("illegal action")
    if 1 <= a <= 540:
        r["counts"][r["deck"][(a - 1) // 54]] += 1
    if 541 <= a <= 594:
        r["shovels"] += 1
    r["decisions"] += 1
    r["peak"] = max(r["peak"], q["sun"])
    item = [q["tick"], q["wave"], a, q["sun"], round(math.exp(lp), 7), len(q["legal"])]
    if a:
        r["moves"].append(item)
    r["tail"] = (r["tail"] + [item + [sorted(q["z"], key=lambda z: z[2])[:6]]])[-6:]


def finish(r, q):
    for k in ("outcome", "wave", "waves", "breach", "cleared", "kills", "damage", "tick", "mowers"):
        r[k] = q[k]
    r["strict"] = q["outcome"] == "win" and q["cleared"] == q["waves"]
    total = (
        float(q["outcome"] == "win")
        + 0.2 * q["cleared"] / q["waves"]
        + old.KILL_REWARD * q["kills"]
        + old.DAMAGE_REWARD * q["damage"]
    )
    if q["mowers"] or abs(r["total"] - total) > 1e-5:
        raise RuntimeError("native mismatch")


class Adventure:
    def __init__(self, executable, assets):
        self.g = Engine(executable, assets)

    def select(self, level):
        self.level = level
        return self

    def start(self, seed, mult, deck):
        return match(self.g, seed, mult, self.level, deck)

    def close(self):
        self.g.close()


def match(g, seed, mult, level, deck):
    q = g.request(f"MATCH {seed} {mult} {level} {len(deck)} " + " ".join(map(str, deck)))
    if (q["level"], q["mult"], q["mowers"], q["deck"]) != (level, mult, 0, list(deck)):
        raise ValueError("wrong adventure scenario")
    return q


class Inference:
    def __init__(self, actor, slots):
        self.actor = actor
        self.width = slots
        self.device = next(actor.parameters()).device
        self.graph = None
        self.shift = torch.zeros(slots, device=self.device)

    def compute(self):
        return conditional_logp(self.actor(self.t, self.x), self.shift)

    @torch.no_grad()
    def __call__(self, states, ids, rng, shifts=None):
        n = len(states)
        if shifts is None:
            self.shift.zero_()
        else:
            self.shift[:n].copy_(torch.tensor(shifts, dtype=torch.float32), non_blocking=True)
        x = stack(states + [states[0]] * (self.width - n), "cpu")
        t = torch.tensor(ids + [ids[0]] * (self.width - n))
        if self.device.type == "cpu":
            self.x, self.t = x, t
            logits = self.compute()
        else:
            if self.graph is None:
                self.x = tuple(v.to(self.device) for v in x)
                self.t = t.to(self.device)
                s = torch.cuda.Stream()
                s.wait_stream(torch.cuda.current_stream())
                with torch.cuda.stream(s):
                    for _ in range(4):
                        self.compute()
                torch.cuda.current_stream().wait_stream(s)
                self.graph = torch.cuda.CUDAGraph()
                with torch.cuda.graph(self.graph):
                    self.out = self.compute()
            else:
                for target, src in zip(self.x, x):
                    target.copy_(src, non_blocking=True)
                self.t.copy_(t, non_blocking=True)
            self.graph.replay()
            logits = self.out
        lp = logits[:n].cpu().numpy()
        return self.decode(lp, rng)

    def decode(self, lp, rng):
        n = len(lp)
        # Inverse CDF in float64; use the exact behavior distribution for PPO.
        cdf = np.cumsum(np.exp(lp.astype(np.float64)), axis=1)
        actions = (cdf < rng.random((n, 1)) * cdf[:, -1:]).sum(1)
        return actions.tolist(), lp[np.arange(n), actions].tolist()


class Collector:
    def __init__(self, actor, slots, *, executable, assets, history=None, inference=Inference):
        self.games = []
        try:
            for _ in range(slots):
                self.games.append(Adventure(executable, assets))
            self.agent = inference(actor, slots)
        except BaseException:
            self.close()
            raise
        self.history = history

    def close(self):
        for g in self.games:
            g.close()

    def collect(self, specs, seed, exploration=None, *, store_states=True):
        self.agent.actor.eval()
        rng = np.random.default_rng(seed)
        pending = iter(sorted(range(len(specs)), key=lambda j: specs[j][1]))
        rows = [row(s) for s in specs]
        encoders = [self.history() if self.history else encode for _ in specs]
        rolls = [dict(states=[], a=[], log=[], rewards=[]) for _ in specs]
        if exploration is not None:
            for j, b in enumerate(rolls):
                b["wait_shift"] = []
                rows[j]["explore"] = exploration.enabled[j]
                rows[j]["blocks"] = []

        def start(i):
            j = next(pending, None)
            if j is not None:
                l, m, s = specs[j]
                slots[i] = (j, self.games[i].select(l).start(s, m, rows[j]["deck"]))

        slots = {}
        for i in range(len(self.games)):
            start(i)
        while slots:
            indices = []
            states = []
            tasks = []
            shifts = []
            picked = {}
            for i, (j, q) in slots.items():
                obs = encoders[j](q)
                if store_states:
                    rolls[j]["states"].append(obs)
                if exploration is not None:
                    shift = exploration.draw(j, rows[j]["decisions"])
                    rolls[j]["wait_shift"].append(shift)
                    blocks = rows[j]["blocks"]
                    if not blocks or blocks[-1][1] != shift:
                        blocks.append([q["tick"], shift])
                    if len(q["legal"]) > 1:
                        shifts.append(shift)
                if len(q["legal"]) > 1:
                    indices.append(i)
                    states.append(obs)
                    tasks.append(rows[j]["task"])
                else:
                    picked[i] = (0, 0.0)
            if indices:
                acts, logs = self.agent(states, tasks, rng, shifts if exploration is not None else None)
                picked.update(zip(indices, zip(acts, logs)))
            # One outstanding request per board. The reader in Engine handles the reply.
            for i, (j, q) in slots.items():
                a, lp = picked[i]
                inp = self.games[i].g.proc.stdin
                inp.write(f"TURN50 {a}\n")
                inp.flush()
                record(rows[j], q, a, lp)
                rolls[j]["a"].append(a)
                rolls[j]["log"].append(lp)
            for i, (j, q) in list(slots.items()):
                nxt = self.games[i].g._reply()
                rew = reward(q, nxt, 0.2)
                rows[j]["total"] += rew
                rolls[j]["rewards"].append(rew)
                if nxt["outcome"] == "playing":
                    if nxt["tick"] != q["tick"] + 50 or nxt["mowers"]:
                        raise RuntimeError("invalid turn")
                    slots[i] = (j, nxt)
                else:
                    finish(rows[j], nxt)
                    del slots[i]
                    start(i)
        return rows, rolls


def train_round(models, step, executable, assets, slots=2):
    if not 1 <= step <= 100:
        raise ValueError("round must be in 1..100")
    torch.manual_seed(SEED + step)
    collector = Collector(models[0], slots, executable=executable, assets=assets)
    try:
        rows, rolls = collector.collect(list(schedule(step)), SEED + step)
        return rows, update(models, rows, rolls)
    finally:
        collector.close()
