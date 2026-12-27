"""The 12 seeded sampling rounds for 5-9. Inject the rollout provider."""

import random
from .plan_contract_fit import update

LEVEL = 49
MULT = 3


def panel(level, label, mults, low):
    rng = random.Random(f"contract/{level}/{label}")
    return list(zip(mults, rng.sample(range(low, low + 1000000), len(mults))))


def paired(rows):
    assert len(rows) % 2 == 0
    for a, b in zip(rows[::2], rows[1::2]):
        assert (a["s"], a["m"]) == (b["s"], b["m"])


def batches(rounds=12):
    parent = "initial"
    for i in range(1, rounds + 1):
        child = f"roof3_{i:03d}"
        states = panel(LEVEL, ("roof3-fit", i), [MULT] * 12, 2900000000 + i * 1000000)
        jobs = [
            (LEVEL, parent, m, seed, draw, 849000 + 100 * i + 2 * k + draw)
            for k, (m, seed) in enumerate(states)
            for draw in (0, 1)
        ]
        assert all(j[0] == LEVEL and j[2] == MULT for j in jobs)

        yield child, jobs
        parent = child


def train(network, collect, rounds=12):
    """collect(weights, job) produces one recorded game."""
    for child, jobs in batches(rounds):
        rows = [collect(network, job) for job in jobs]
        paired(rows)
        if len(rows) != 24 or not all(r["l"] == LEVEL and r["m"] == MULT for r in rows):
            raise ValueError("Expected 24 complete 5-9 games at 3x")
        network, stats = update(network, rows, epochs=8, task_weights={MULT: 1.0}, lr=0.0006)
        yield child, network, stats
