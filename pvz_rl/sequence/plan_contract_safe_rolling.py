"""Due operations, timing constraints and reevaluation on observable changes."""

import numpy as np
from .plan_contract_policy import (
    ContractActor,
    new_threats,
    investment_choices,
    forward,
    TEMPERATURE,
    DECK,
)


class DuePlanActor(ContractActor):
    def __call__(self, q):
        # An operation whose deadline is this frame has already been chosen.
        # Executing it cannot delay a fresh reaction by more than one game turn.
        if self.pending and self.pending[0][0] == q["tick"]:
            _, action = self.pending[0]
            current, added = new_threats(self.threats, q)
            if added and action in q["legal"]:
                previous = self.threats
                self.threats = current
                option = self.option
                result = super().__call__(q)
                assert result == action
                option.setdefault("due_arrivals", []).append([q["tick"], added])
                if self.pending:
                    # The next observation may still interrupt the suffix.
                    self.threats = previous
                return result
        return super().__call__(q)


class SafeRollingActor(DuePlanActor):
    def __init__(self, weights, forecast, key=None):
        super().__init__(weights, forecast, key)
        self.last_sun = None
        self.ready = set()
        self.cached = None
        self.allowed = None

    def encode(self, q):
        if self.cached is not None and self.cached[0] == q["tick"]:
            _, menu, x = self.cached
            self.cached = None
            return menu, x
        return super().encode(q)

    def select_choices(self, scores):
        return investment_choices(self.candidates, scores, self.inc, self.now, DECK, self.allowed)

    def __call__(self, q):
        now = q["tick"]
        current, added = new_threats(self.threats, q)
        units = {(k, r, c) for k, r, c, hp, *_ in q["plants"] if hp > 0 and k in (1, 9, 32, 33, 37, 39)}
        lost = self.assets - units if self.assets is not None else set()
        ready = {(a - 1) // 54 for a in q["legal"] if 0 < a < 541}
        opportunity = (self.last_sun is not None and q["sun"] > self.last_sun) or bool(
            ready - self.ready
        )
        self.last_sun = q["sun"]
        self.ready = ready

        if (
            not self.pending
            or self.due
            or now >= self.pending[0][0]
            or not (added or lost or opportunity)
        ):
            self.assets = units
            return super().__call__(q)

        promised = self.pending
        menu, x = super().encode(q)
        carry = self.candidates[self.inc] if self.inc is not None else None
        best = float(max(min(30.0, p.outcome[10]) for p in self.candidates))
        deadline = float(min(30.0, carry.outcome[10])) if carry is not None else 0.0
        if carry is not None:
            assert carry.move == (0, 0) and carry.tail == promised
        safe = carry is not None and deadline + 0.5 >= best
        compatible = []
        if safe:
            for j, p in enumerate(self.candidates):
                if min(30.0, p.outcome[10]) + 0.5 < best:
                    continue
                first, replacement = p.move
                # Exact continuation, one inserted purchase, or execution of
                # the first existing commitment before its original deadline.
                if replacement:
                    continue
                if p.tail == promised or (first == promised[0][1] and p.tail == promised[1:]):
                    compatible.append(j)
            assert self.inc in compatible
        # Physical feasibility is insufficient to justify maintaining an old
        # choice. An alternative with at least three times the model's odds
        # of the best compatible plan is eligible at the observable event.
        allowed = None
        advantage = 0.0
        if safe:
            scores = forward(x, self.w[:8])
            best_compatible = max(scores[j] for j in compatible)
            threshold = best_compatible + TEMPERATURE * np.log(3.0)
            allowed = compatible + [
                j
                for j, candidate in enumerate(self.candidates)
                if j not in compatible
                and scores[j] >= threshold
                and min(30.0, candidate.outcome[10]) + 0.5 >= best
            ]
            advantage = float(scores.max() - best_compatible)
        self.option.setdefault("revalidations", []).append(
            dict(
                t=now,
                new_threats=added,
                lost_assets=sorted(lost),
                new_resource=bool(opportunity),
                accepted=bool(safe),
                carry_deadline=deadline,
                best_deadline=best,
                compatible=len(compatible),
                score_advantage=advantage,
                eligible=len(allowed) if allowed is not None else len(self.candidates),
            )
        )
        self.threats = current
        self.assets = units

        if safe and len(allowed) == 1:
            self.carried += 1
            return self.commit(q, (0, 0))

        reason = (
            ("value_update" if len(allowed) > len(compatible) else "compatible_update")
            if safe
            else "invalidated_plan"
        )
        self.close_option(now, reason)
        self.cached = (now, menu, x)
        self.allowed = allowed
        try:
            action = self.decide(q, reason, added)
            if safe:
                assert min(30.0, self.chosen.outcome[10]) + 0.5 >= best
                fresh = self.pending
                record = self.trace[-1]
                if not record["selected"][1] and (
                    fresh == promised or (action == promised[0][1] and fresh == promised[1:])
                ):
                    record["retained_commitments"] = [list(v) for v in promised]
                else:
                    selected = next(
                        j for j, candidate in enumerate(self.candidates) if candidate is self.chosen
                    )
                    assert scores[selected] >= threshold
                    record["replaced_commitments"] = [list(v) for v in promised]
                    record["replacement_score_gain"] = float(scores[selected] - best_compatible)
            return action
        finally:
            self.cached = None
            self.allowed = None
