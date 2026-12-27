"""Hierarchical action probabilities and the undiscounted return."""

import torch
import numpy as np

WORLDS = tuple(tuple(i for i in range(10 * w + 1, 10 * w + 10) if i > 1 and i % 5) for w in range(5))


def rotation(w, i):
    levels = WORLDS[w]
    return levels[i % len(levels)]


CLIP = 0.15
TARGET_KL = 0.018
PLAY_TEMP = 0.35

# Native plant IDs. Deck selection never depends on the seed or the opening.
WORLD_NAMES = ("白天", "黑夜", "泳池", "浓雾", "屋顶")
DECKS = (
    (1, 4, 29, 2, 17, 5, 3, 7, 20, 21),
    (1, 9, 8, 10, 11, 4, 17, 29, 2, 15),
    (1, 4, 29, 2, 17, 16, 5, 19, 20, 3),
    (9, 8, 10, 16, 24, 29, 27, 17, 2, 19),
    (1, 33, 32, 34, 39, 4, 17, 2, 20, 37),
)


def deck_for(level):
    world = (level - 1) // 10
    if not 0 <= world < len(WORLDS) or level not in WORLDS[world]:
        raise ValueError(f"unsupported level {level}")
    return list(DECKS[world])


KILL_REWARD = 0.035
DAMAGE_REWARD = 0.00004


def reward(q, nxt, weight):
    # Native counters are cumulative. Only the increment belongs to this turn.
    return (
        float(nxt["outcome"] == "win")
        + weight * (nxt["cleared"] - q["cleared"]) / q["waves"]
        + KILL_REWARD * (nxt["kills"] - q["kills"])
        + DAMAGE_REWARD * (nxt["damage"] - q["damage"])
    )


def gae(rewards, values, lam=0.99):
    # A finite undiscounted episode. Only the advantage estimator decays.
    carry = next_v = 0.0
    adv = np.empty(len(rewards), np.float32)
    for j in range(len(rewards) - 1, -1, -1):
        carry = rewards[j] + next_v - values[j] + lam * carry
        adv[j] = carry
        next_v = values[j]
    return adv, adv + np.asarray(values, np.float32)


def surrogate(delta, adv):
    ratio = delta.clamp(-15, 15).exp()
    return -torch.minimum(ratio * adv, ratio.clamp(1 - CLIP, 1 + CLIP) * adv).mean()


def choices(logits):
    # One wait, ten plant types, cob, then 54 independent shovel actions.
    # The native layout is wait | 10 x 54 plants | 54 shovels | 54 cob targets.
    targets = torch.cat((logits[:, 1:541], logits[:, 595:]), 1).reshape(-1, 11, 54)
    scores = torch.cat((logits[:, :1], targets.logsumexp(-1), logits[:, 541:595]), 1)
    return scores, targets


def action_mode(logits):
    scores, targets = choices(logits)
    pick = scores.argmax(-1)
    slot = (pick - 1).clamp(0, 10)
    cell = targets.argmax(-1).gather(1, slot[:, None]).squeeze(1)
    place = 1 + 54 * (slot + (slot == 10).long()) + cell
    return torch.where(pick == 0, 0, torch.where(pick >= 12, 541 + pick - 12, place))


def behavior_logp(logits):
    scores, targets = choices(logits)
    cat = (scores / PLAY_TEMP).log_softmax(-1)
    grouped = cat[:, 1:12, None] + (targets / PLAY_TEMP).log_softmax(-1)
    return torch.cat((cat[:, :1], grouped[:, :10].flatten(1), cat[:, 12:], grouped[:, 10]), 1)
