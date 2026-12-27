"""Monte Carlo return from a sequence decision through the end of the game."""

import numpy as np

WIN_REWARD = 1.0
KILL_REWARD = 0.035
DAMAGE_REWARD = 0.00004


def reward_to_go(path):
    with np.load(path) as z:
        values = z["steps"]
    rewards = (
        KILL_REWARD * (values[:, 3] - values[:, 2])
        + DAMAGE_REWARD * (values[:, 5] - values[:, 4])
        + WIN_REWARD * values[:, 6]
    )
    assert np.all(rewards >= 0)
    return values[:, 0], np.cumsum(rewards[::-1])[::-1]


def own_values(ticks, returns, times):
    i = np.searchsorted(ticks, times, side="left")
    result = np.r_[returns, 0.0][i]
    return result
