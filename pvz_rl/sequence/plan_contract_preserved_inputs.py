"""Join tactical rows keyed by (action, replacement) with exact plan records."""

import numpy as np
from .plan_contract_policy import INPUT_SIZE as PLAN_SIZE, features, candidates

TACTICAL_SIZE = 176
INPUT_SIZE = TACTICAL_SIZE + PLAN_SIZE


def from_contract(weights):
    """Retain the current trained plan policy while adding the old input block."""
    result = [v.copy() for v in weights]
    assert result[0].shape[1] == PLAN_SIZE
    result[0] = np.pad(result[0], ((0, 0), (TACTICAL_SIZE, 0)))
    return result


def encode(q, history, records, root_menu, tactical_rows):
    """root_menu and 176-D rows must follow the native tactical adapter's order."""
    plans = candidates(q, records)
    exact = features(q, history, plans)
    index = {move: i for i, move in enumerate(root_menu)}
    assert len(index) == len(root_menu)
    assert tactical_rows.shape == (len(root_menu), TACTICAL_SIZE)
    assert all(p.move in index for p in plans)
    root = tactical_rows[[index[p.move] for p in plans]]
    # A root's tactical context belongs to each plan starting there.
    # The appended block reports the particular schedule actually chosen.
    result = np.column_stack((root, exact))
    assert result.shape == (len(plans), INPUT_SIZE) and np.isfinite(result).all()
    return plans, result
