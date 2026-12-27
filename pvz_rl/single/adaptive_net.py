"""Slot-equivariant native pool policy. Only visible state and the native legal mask enter the actor."""

import numpy as np
import torch
from torch import nn
from torch.nn import functional as F

PAD = 48
BASE = np.zeros((6, 9, 32), np.float32)
BASE[:, :, 0] = np.arange(9)[None, :] / 8
BASE[:, :, 1] = np.arange(6)[:, None] / 5
BASE[2:4, :, 2] = 1
BASE[:, :, 3] = np.minimum(BASE[:, :, 1], 1 - BASE[:, :, 1])
BASE[:, :, 4] = 1
BASE[:, :, 5] = 1


def encode(q):
    b = BASE.copy()
    ids = np.full((6, 9, 3), PAD, np.int64)
    for k, r, c, hp, sleep, ready in q["plants"]:
        if not 0 <= k < 48:
            continue
        layer = 1 if k in (16, 33) else 2 if k in (30, 35) else 0
        ids[r, c, layer] = k
        b[r, c, 6 + layer] = hp
        b[r, c, 9] = max(sleep, b[r, c, 9])
        b[r, c, 10] = max(ready, b[r, c, 10])
        b[r, :, 11] += 0.125
    for k, r, x, hp, armor, v, cold, eating in q["z"]:
        c = max(0, min(8, int(x)))
        z = b[r, c]
        z[12 + k] += 0.5
        z[20] += hp / 600
        z[21] += armor / 1000
        z[22] = max(z[22], v)
        z[23] += cold
        z[24] += eating
        z[25] = x - c
        b[r, :, 4] = np.minimum(b[r, :, 4], x / 10)
        b[r, :, 5] = np.minimum(b[r, :, 5], max(0.0, x) / (max(0.04, v) * 55.0))
        b[r, :, 26] += (hp + armor) / 2000
        b[r, :, 27] += 0.2
        b[r, :, 28] += np.maximum(0, 1.0 - np.abs(BASE[r, :, 0] * 8 + 0.5 - x) / 2.0)
    b[:, :, 29] = q["sun"] / 250
    b[:, :, 30] = q["wave"] / 20
    b[:, :, 31] = q["mult"] / 5
    deck = np.full(10, PAD, np.int64)
    deck[: len(q["deck"])] = q["deck"]
    cd = np.zeros(10, np.float32)
    cd[: len(q["cd"])] = q["cd"]
    allowed = np.zeros(649, bool)
    allowed[q["legal"]] = True
    counts = (
        np.bincount([p[0] for p in q["plants"] if 0 <= p[0] < 48], minlength=49)[deck].astype(np.float32)
        / 10
    )
    g = np.array(
        [
            q["sun"] / 250,
            q["mult"] / 5,
            q["wave"] / 20,
            q["tick"] / 60000,
            len(q["z"]) / 20,
            len(q["plants"]) / 54,
            b[:, :, 4].min(),
            b[:, :, 5].min(),
            b[:, :, 20:22].sum() / 10,
            1.0,
        ],
        np.float32,
    )
    return b, ids, deck, cd, counts, g, allowed


def stack(states, device):
    return tuple(torch.from_numpy(np.stack(x)).to(device) for x in zip(*states))


class Residual(nn.Module):
    def __init__(self, n):
        super().__init__()
        self.net = nn.Sequential(
            nn.Conv2d(n, n, 3, padding=1),
            nn.GroupNorm(8, n),
            nn.SiLU(),
            nn.Conv2d(n, n, 3, padding=1),
            nn.GroupNorm(8, n),
        )

    def forward(self, x):
        return F.silu(x + self.net(x))


def mlp(d, h, o):
    return nn.Sequential(nn.Linear(d, h), nn.SiLU(), nn.Linear(h, o))


class Policy(nn.Module):
    def __init__(self, catalog):
        super().__init__()
        attrs = torch.zeros(49, 8)
        for k, cost, cool, rate, category in catalog:
            attrs[k] = torch.tensor(
                [
                    cost / 250,
                    cool / 5000,
                    rate / 2500,
                    category,
                    rate > 0,
                    k >= 40,
                    k in (16, 19, 24, 43),
                    k in (8, 9, 10, 12, 13, 14, 15, 24, 31, 42),
                ]
            )
        self.register_buffer("attr", attrs)
        self.plant = nn.Embedding(49, 32, padding_idx=PAD)
        self.terrain = nn.Sequential(
            nn.Conv2d(128, 96, 3, padding=1), nn.SiLU(), Residual(96), Residual(96), Residual(96)
        )
        self.zones = nn.Linear(96, 192)
        self.info = mlp(10, 128, 192)
        self.card = mlp(46, 192, 192)
        self.mix = nn.TransformerEncoder(
            nn.TransformerEncoderLayer(
                192, 6, 512, dropout=0.0, batch_first=True, norm_first=True, activation="gelu"
            ),
            3,
            norm=nn.LayerNorm(192),
            enable_nested_tensor=False,
        )
        self.cell = mlp(288, 192, 128)
        self.query = nn.Linear(192, 128)
        self.kind = mlp(192, 96, 1)
        self.tools = mlp(192, 192, 384)
        self.wait = mlp(192, 96, 1)
        self.critic = mlp(192, 256, 1)
        self.pick_card = mlp(40, 192, 128)
        self.pick_state = mlp(130, 192, 128)
        self.pick_score = mlp(384, 128, 1)

    def forward(self, b, ids, deck, cd, counts, g, allowed):
        n = len(deck)
        tag = self.plant(ids).flatten(-2)
        x = self.terrain(torch.cat((b, tag), -1).permute(0, 3, 1, 2)).permute(0, 2, 3, 1)
        lanes = self.zones(x.mean(2))
        avail = allowed[:, 1:].reshape(n, 12, 54)
        valid = avail.any(-1)
        attr = self.attr[deck]
        balance = g[:, 0, None] - attr[:, :, 0]
        state = torch.stack(
            (
                cd / 5000,
                1.0 / (1.0 + cd / 100),
                counts,
                balance,
                (balance >= 0).float(),
                valid[:, :10].float(),
            ),
            dim=-1,
        )
        cards = self.card(torch.cat((self.plant(deck), attr, state), -1))
        tokens = torch.cat((self.info(g)[:, None, :], lanes, cards), 1)
        mask = F.pad(deck == PAD, (7, 0), value=False)
        h = self.mix(tokens, src_key_padding_mask=mask)
        glob = h[:, 0]
        keys = self.cell(torch.cat((x, h[:, 1:7, None, :].expand(-1, -1, 9, -1)), dim=-1)).reshape(
            n, 54, 128
        )
        units = torch.cat((h[:, 7:], self.tools(glob).reshape(n, 2, 192)), 1)
        logits = torch.bmm(self.query(units), keys.transpose(1, 2)) / 11.314
        # Normalize per card so a card with many empty cells does not win by count.
        loc = F.log_softmax(logits.masked_fill(~avail, -1e8), dim=-1)
        logits = (self.kind(units) + loc).masked_fill(~avail, -1e8)
        return torch.cat((self.wait(glob), logits.flatten(1)), 1), self.critic(glob).squeeze(1)
