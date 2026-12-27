"""Sequence selection and queue execution. The forecast provider owns board history."""

from collections import Counter
from dataclasses import dataclass
import numpy as np

CARRY_KEY = 1021
DECK = [1, 33, 32, 4, 37, 39, 17, 2]
COST = {1: 50, 33: 25, 32: 100, 4: 25, 37: 100, 39: 300, 17: 50, 2: 150}
ROLE = {
    1: 1,
    9: 1,
    0: 2,
    8: 2,
    10: 2,
    24: 2,
    29: 2,
    32: 2,
    39: 2,
    4: 3,
    17: 3,
    12: 3,
    21: 3,
    2: 4,
    27: 4,
    23: 5,
    16: 5,
    33: 5,
    37: 5,
    31: 6,
    -1: 0,
    -2: 7,
}
GUN = {0, 8, 10, 24, 29, 32, 39}
INPUT_SIZE = 213
TEMPERATURE = 12.0
UNIFORM_EXPLORATION = 0.15
MAX_CHOICES = 4


@dataclass
class Candidate:
    move: tuple
    tail: tuple
    schedule: tuple
    outcome: np.ndarray
    incumbent: bool = False


def candidates(q, records, carry_key=CARRY_KEY):
    legal = set(q["legal"])
    masks = {cell: mask for cell, _, mask in q["shovel"]}
    now = q["tick"]
    unique = {}
    for key, variant in zip(*np.nonzero(records[:, :, 0])):
        row = records[key, variant].copy()
        root = int(row[1])
        n = int(row[2])
        assert root in legal and 0 <= n <= 5
        steps = tuple((now + int(round(row[17 + 2 * j] * 100)), int(row[16 + 2 * j])) for j in range(n))
        assert all(
            when >= now and (when - now) % 50 == 0 and 1 <= a <= 54 * len(q["deck"]) for when, a in steps
        )
        assert all(a[0] < b[0] for a, b in zip(steps, steps[1:]))
        assert sum(COST[q["deck"][(a - 1) // 54]] for _, a in steps) == round(row[3])
        if root >= 541:
            assert n == 1 and steps[0][0] == now + 50
            _, plant = steps[0]
            slot, cell = divmod(plant - 1, 54)
            assert cell == root - 541 and masks.get(cell, 0) & (1 << slot)
            assert q["cd"][slot] <= 50 and q["sun"] >= COST[q["deck"][slot]]
            move = (root, plant)
            tail = ()
            schedule = ((now, root),) + steps
        elif root:
            assert n and steps[0] == (now, root)
            move = (root, 0)
            tail = steps[1:]
            schedule = steps
        else:
            assert not steps or steps[0][0] > now
            move = (0, 0)
            tail = steps
            schedule = steps
        item = Candidate(move, tail, schedule, row, key == carry_key)
        tag = (item.move, item.tail)
        if tag not in unique or item.incumbent:
            unique[tag] = item
    assert (0, 0) in {p.move for p in unique.values()}
    # The root-only idle row defines the common, no-purchase counterfactual.
    wait = unique.pop(((0, 0), ()))
    return [wait, *unique.values()]


def current_facts(q, h):
    """Current observations shared identically by short and long plans."""
    deck = q["deck"]
    nr = len(q["lanes"])
    cd = np.asarray(q["cd"], dtype=float)
    plants = np.zeros((6, 8), dtype=float)
    threats = np.zeros((6, 3), dtype=float)
    slots = {card: i for i, card in enumerate(deck)}
    kinds = Counter()
    for k, row, col, hp, *_ in q["plants"]:
        if hp <= 0:
            continue
        kinds[k] += 1
        if k in slots:
            plants[row, slots[k]] += 1
    for k, row, x, hp, armor, *_ in q["z"]:
        threats[row, 0] += 0.25
        threats[row, 1] += max(0, hp + armor) / 3000
        threats[row, 2] = max(threats[row, 2], (10 - x) / 9)
    roles = np.array([ROLE[k] for k in deck])
    clocks = [min(1.0, min(cd[roles == r], default=3000.0) / 3000.0) for r in range(1, 7)]
    active = threats[:nr, 0] > 0
    shooter = np.zeros(nr, dtype=bool)
    for k, row, col, hp, *_ in q["plants"]:
        if hp > 0 and k in GUN:
            shooter[row] = True
    gaps = int((active & ~shooter).sum())
    eco = kinds[1] + kinds[9]
    power = sum(kinds[k] for k in GUN)
    sun = q["sun"]
    n = len(q["z"])
    shared = clocks + [
        sun / 250,
        eco / 12,
        power / 12,
        kinds[23] / 5,
        kinds[4] / 5,
        max(0, 50 * gaps - sun) / 250,
        q["wave"] / max(1, q["waves"]),
        q["mult"] / 4,
        n / 12,
        active.sum() / nr,
        gaps / nr,
        n / 16,
        h.get("unseen", 0) / 4,
        gaps / 8,
        gaps / nr,
        min((z[2] for z in q["z"]), default=10.0) / 10,
    ]
    return np.asarray(shared), plants, threats, roles


def features(q, h, plans):
    """The same fixed-dimensional representation for every actual plan."""
    common, plants, threats, roles = current_facts(q, h)
    x = np.zeros((len(plans), INPUT_SIZE), dtype=np.float32)
    nr = len(q["lanes"])
    now = q["tick"]
    deck = q["deck"]
    sun = q["sun"]
    x[:, 14:36] = common
    x[:, 88 : 88 + len(deck)] = np.minimum(2, np.asarray(q["cd"]) / 1500)
    x[:, 96] = sun / 300
    x[:, 97:105] = plants.sum(0) / 10
    x[:, 155:173] = threats.ravel()
    baseline = plans[0].outcome
    for j, plan in enumerate(plans):
        row = plan.outcome
        f = x[j]
        n = int(row[2])
        lane = row[42:90].reshape(6, 8)
        actions = [(when, a) for when, a in plan.schedule if 1 <= a < 541]
        assert len(actions) == n
        f[0] = float(not n)
        cumulative = 0.0
        for step, (when, a) in enumerate(actions):
            slot, cell = divmod(a - 1, 54)
            r, c = divmod(cell, 9)
            card = deck[slot]
            role = roles[slot]
            cost = COST[card]
            cumulative += cost
            f[role] += 1 / max(n, 1)
            if when > now:
                f[7 + role] += 1 / max(n, 1)
            f[65 + slot] += 1 / max(n, 1)
            f[73 + r] += 1 / max(n, 1)
            f[79 + c] += 1 / max(n, 1)
            f[43] += (c + 1) / (9 * max(n, 1))
            f[44] += (r + 1) / (nr * max(n, 1))
            offset = 176 + 7 * step
            f[offset : offset + 7] = (
                (when - now) / 3000,
                (card + 1) / 48,
                (slot + 1) / 10,
                (r + 1) / 6,
                (c + 1) / 9,
                cost / 300,
                cumulative / 600,
            )
        f[25] = max(0.0, row[3] - sun) / 250
        f[33] = row[5] / 8
        f[34] = np.count_nonzero(lane[:nr, 0]) / nr
        # The former per-card heuristic bid is deliberately absent. Every
        # quantity below comes from the executed option or the public state.
        f[36] = (baseline[9] - row[9]) / 12
        f[37] = float(row[10] >= 30)
        f[38] = min(1.0, row[10] / 30)
        f[39] = row[3] / 175
        f[40] = row[12] / 200
        if n:
            f[41] = COST[deck[(actions[0][1] - 1) // 54]] / 175
            f[42] = (actions[0][0] - now) / 1200
        f[45] = n / 5
        f[46:54] = row[34:42] / 15
        f[54] = row[11] / 300
        f[55] = row[13] / 100
        f[56] = lane[:nr, 5].sum() / 12
        f[57] = float(row[5] == 0)
        f[58] = lane[:nr, 6].sum() / 10
        f[59] = row[3] / 300
        f[60] = lane[:nr, 7].sum() / 5
        f[61] = row[4] / 30
        f[62] = float(row[10] < 30)
        f[63] = f[34]
        f[64] = float(bool(plan.move[1]))
        f[105:111] = lane[:, 0] / 4
        f[111:117] = lane[:, 1] / 3000
        f[117:123] = np.minimum(1.0, lane[:, 2] / 30)
        f[123:129] = lane[:, 5] / 4
        f[129:143] = np.array(
            [
                row[5],
                row[6],
                row[5],
                row[6],
                row[3],
                max(0.0, row[3] - sun),
                row[2],
                row[9],
                row[7],
                row[7],
                row[8],
                row[8],
                min(30.0, row[10]),
                row[9],
            ]
        ) / np.array([4, 8, 4, 8, 300, 300, 4, 6, 2, 2, 3, 3, 25, 6])
        f[143:149] = lane[:, 3] / 4
        f[149:155] = lane[:, 4] / 4
        f[173] = float(plan.incumbent)
        f[174] = np.arcsinh((baseline[6] - row[6]) / 4)
        f[175] = np.arcsinh(baseline[7] - row[7])
        f[211] = n / 5
        f[212] = float(plan.incumbent)
    assert np.isfinite(x).all()
    return np.clip(x, -4, 4)


def probabilities(logits):
    scaled = np.asarray(logits, dtype=np.float64) / TEMPERATURE
    mass = np.exp(scaled - scaled.max())
    return (1.0 - UNIFORM_EXPLORATION) * mass / mass.sum() + UNIFORM_EXPLORATION / len(mass)


def investment_choices(plans, scores, incumbent, now, deck, allowed=None):
    ranked = sorted(
        range(len(plans)) if allowed is None else allowed,
        key=lambda j: (float(scores[j]), j == incumbent, -j),
        reverse=True,
    )

    def defense(j):
        p = plans[j].outcome
        return (-min(p[10], 30.0), p[9], p[3], p[4])

    def economy(j):
        p = plans[j].outcome
        lanes = p[42:90].reshape(6, 8)
        return (-min(p[10], 30.0), -lanes[:, 5].sum(), -p[13], -p[11], p[4])

    def sustained(j):
        p = plans[j].outcome
        lanes = p[42:90].reshape(6, 8)
        return (-min(p[10], 30.0), -lanes[:, 4].sum(), -lanes[:, 7].sum(), p[9], p[3])

    investments = [
        j
        for j in ranked
        if any(
            t > now and 0 < a < 541 and deck[(a - 1) // 54] in (32, 39, 37) for t, a in plans[j].schedule
        )
    ]
    capital = min(investments, key=sustained) if investments else None
    choices = [ranked[0]]
    for j in (min(ranked, key=defense), min(ranked, key=economy), capital, incumbent, *ranked):
        if j not in ranked:
            continue
        if j is not None and j not in choices:
            choices.append(j)
        if len(choices) == MAX_CHOICES:
            break
    return choices


def new_threats(old, q):
    current = Counter((int(z[0]), int(z[1])) for z in q["z"])
    added = current - old if old is not None else Counter()
    return current, [[k, r, n] for (k, r), n in sorted(added.items())]


def identity(q):
    # Read only visible events. A crossing into another cell matters even
    # if the set of enemy types has remained constant.
    plants = tuple(sorted((p[0], p[1], p[2], p[4], p[5]) for p in q["plants"] if p[3] > 0))
    enemies = tuple(sorted((z[0], z[1], int(np.floor(z[2])), bool(z[6]), bool(z[7])) for z in q["z"]))
    return q["wave"], q["sun"], tuple(c <= 1 for c in q["cd"]), plants, enemies


def forward(x, weights):
    a, b, c, d, e, f, g, h = weights[:8]
    hidden = np.maximum(np.maximum(x @ a.T + b, 0) @ c.T + d, 0)
    pooled = hidden.max(0)
    joint = np.maximum(hidden @ e[:, :128].T + e[:, 128:] @ pooled + f, 0)
    return (joint @ g.T + h).ravel()


class ContractActor:
    """Supply forecast(q, pending) -> (Candidate list, [N,389] features)."""

    def __init__(self, weights, forecast, key=None):
        self.w, self.forecast = weights, forecast
        self.rng = None if key is None else np.random.default_rng(key)
        self.threats = self.assets = self.due = self.option = None
        self.pending = ()
        self.idle = False
        self.chosen = None
        self.h = getattr(forecast, "h", {})
        self.calls = self.carried = 0
        self.pairs, self.trace, self.audit, self.samples = [], [], [], []

    def observe_only(self, q):
        if hasattr(self.forecast, "observe"):
            self.forecast.observe(q)

    def encode(self, q):
        if list(q["deck"]) != DECK:
            raise ValueError("This encoder requires the 5-9 sequence deck")
        self.now = q["tick"]
        self.candidates, x = self.forecast(q, self.pending)
        self.menu = [p.move for p in self.candidates]
        self.plans = [p.tail for p in self.candidates]
        self.inc = next((i for i, p in enumerate(self.candidates) if p.incumbent), None)
        return self.menu, x

    def commit(self, q, pick):
        a, b = pick
        if a not in q["legal"]:
            raise ValueError((q["tick"], a))
        if a:
            self.h.pop("intent", None)
        if b:
            assert a >= 541 and (b - 1) % 54 == a - 541 and 0 < b < 541
            self.due = (q["tick"] + 50, b)
            self.pairs.append([q["tick"], a, b])
        return a

    def close_option(self, t, reason, new=None):
        if self.option is None:
            return
        self.option["end"] = t
        self.option["termination"] = reason
        if new:
            self.option["interrupting_threats"] = new
        self.option = None

    def pick(self, q, menu, x, choices, p):
        return 0 if self.rng is None else int(self.rng.choice(len(choices), p=p))

    def decide(self, q, reason, added):
        now = q["tick"]
        menu, x = self.encode(q)
        scores = forward(x, self.w[:8])
        choices = self.select_choices(scores)
        p = probabilities(scores[choices])
        index = self.pick(q, menu, x, choices, p)
        match = self.candidates[choices[index]]
        first, replacement = match.move
        self.calls += 1
        if self.rng is not None and len(choices) > 1:
            self.samples.append((x, choices, index, p.copy()))
        record = dict(
            t=now,
            reason=reason,
            sun=q["sun"],
            cd=q["cd"],
            prior=self.pending,
            new_threats=added,
            incumbent=self.inc,
            selected=match.move,
            tail=match.tail,
            options=[(menu[j], self.plans[j], float(scores[j])) for j in choices],
            selected_index=index,
            probabilities=p.tolist(),
            planned=list(match.schedule),
            executed=[(now, first)] if first else [],
        )
        r = match.outcome
        # Log the exact same schedule and outcome used to form the network row.
        record["expected"] = dict(
            plant_count=int(r[2]),
            cost=int(r[3]),
            end=r[4],
            breach=r[10],
            sun_after=r[12],
            sun_30=r[11],
            income_delta=r[13],
            risk=r[9],
            lane=r[42:90].reshape(6, 8).tolist(),
        )
        self.option = record
        self.trace.append(record)
        self.pending = match.tail
        self.idle = not match.schedule
        self.idle_key = identity(q)
        self.idle_until = now + 200
        self.chosen = match
        action = self.commit(q, match.move)
        if not self.pending and not self.due and first:
            self.close_option(now, "complete")
        return action

    def __call__(self, q):
        t = q["tick"]
        current, added = new_threats(self.threats, q)
        self.threats = current

        # Shovel-and-replant is one paid option. Finish the second operation
        # if the native state still permits it.
        if self.due:
            when, a = self.due
            assert when == t
            self.due = None
            if a in q["legal"]:
                self.observe_only(q)
                self.option["executed"].append((t, a))
                self.close_option(t, "complete")
                self.idle = False
                return self.commit(q, (a, 0))
            self.audit.append([t, a])
            self.close_option(t, "illegal_replacement")
            self.pending = ()
            self.idle = False
            return self.decide(q, "illegal_replacement", added)

        if self.pending:
            when, a = self.pending[0]
            assert t <= when
            if added:
                # A new visible attacker is an actual interruption. The
                # still-valid original suffix remains a selectable alternative.
                self.close_option(t, "new_threat", added)
                return self.decide(q, "new_threat", added)
            if t == when and a not in q["legal"]:
                self.close_option(t, "illegal_due_action")
                self.pending = ()
                return self.decide(q, "illegal_due_action", added)
            self.observe_only(q)
            self.carried += 1
            if t < when:
                return self.commit(q, (0, 0))
            # Execute the chosen operation without another network decision.
            self.pending = self.pending[1:]
            self.option["executed"].append((t, a))
            action = self.commit(q, (a, 0))
            if not self.pending:
                self.close_option(t, "complete")
            return action

        # Empty wait has no delayed deployments. Re-evaluate it at an actual
        # observable change or a short idle interval.
        if self.idle and not added and identity(q) == self.idle_key and t < self.idle_until:
            self.observe_only(q)
            self.carried += 1
            return self.commit(q, (0, 0))
        if self.option is not None:
            self.close_option(t, "idle_recheck", added)
        self.idle = False
        return self.decide(q, "new_threat" if added else "new", added)

    def finish(self, t):
        self.close_option(t, "terminal")
