"""Board encoding for all five environments."""

import json
from pathlib import Path
import numpy as np
from torch import nn
from .adaptive_net import Policy, encode as pool_encode


def encode(q):
    aux = np.zeros((6, 9, 40), np.float32)
    aux[:, :, 0] = 1
    aux[q["lanes"], :, 0] = 0
    aux.reshape(54, 40)[q["graves"], 1] = 1
    aux.reshape(54, 40)[q["mist"], 2] = 1
    aux[:, :, 3:7] = q["night"], q["fog"], q["roof"], q["waves"] / 30
    mapped = []
    for k, r, x, *rest in q["z"]:
        if k >= 8:
            aux[r, max(0, min(8, int(x))), 7 + min(32, k - 8)] += 0.5
        mapped.append([k if k < 8 else 0, r, x, *rest])
    state = pool_encode(dict(q, z=mapped))
    b = state[0]
    if not q["pool"]:
        b[:, :, 2] = 0
    # Keep aggregate health, distance and velocity for the new species without
    # also classifying them as ordinary walkers in the transferred CNN.
    b[:, :, 12] -= aux[:, :, 7:].sum(-1)
    b[:, :, 30] = state[5][2] = q["wave"] / q["waves"]
    return (*state, aux)


class AdventurePolicy(Policy):
    def __init__(self, catalog):
        super().__init__(catalog)
        self.extra = nn.Linear(40, 32, bias=False)
        self.pick_world = nn.Linear(39, 48, bias=False)
        nn.init.zeros_(self.extra.weight)
        nn.init.zeros_(self.pick_world.weight)

    def forward(self, b, ids, deck, cd, counts, g, allowed, aux=None):
        if aux is not None:
            b = b + self.extra(aux)
        return super().forward(b, ids, deck, cd, counts, g, allowed)


def model():
    catalog = json.loads(Path(__file__).with_name("catalog.json").read_text("utf-8"))
    return AdventurePolicy(catalog)
