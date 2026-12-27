"""Small CPU integration tests. No game files or full checkpoints required."""

import json
import tempfile
import unittest
from pathlib import Path
import numpy as np
import torch
from pvz_rl.single import adventure_ppo as ap, balanced_ppo as one
from pvz_rl.single.balanced_rollout import schedule
from pvz_rl.single.campaign_net import encode
from pvz_rl.single.adaptive_net import stack
from pvz_rl.sequence import plan_contract_policy as policy
from pvz_rl.sequence.plan_contract_fit import update
from pvz_rl.sequence.plan_contract_roof3_train import batches
from pvz_rl.sequence.plan_contract_safe_rolling import SafeRollingActor
from pvz_rl.sequence.plan_contract_preserved_inputs import encode as encode_plans
from pvz_rl.hybrid import arena34, calibrate34, boost34, train19
from pvz_rl.sequence.rollout import collect_game
from pvz_rl.sequence import tactical
from pvz_rl.verify import RESULTS, audit

torch.set_num_threads(1)


class TestReport(unittest.TestCase):
    def test_results(self):
        audit()

    def test_single_ppo(self):
        models = one.build()
        board = json.loads((RESULTS / "opening.json").read_text(encoding="utf-8"))
        state = encode(board)
        mask = state[6]
        self.assertEqual(mask.shape, (649,))
        self.assertEqual(set(np.flatnonzero(mask)), set(board["legal"]))
        actor = models[0]
        rows = []
        rolls = []
        # A single observation repeated across tasks tests the optimizer, not gameplay.
        for level, mult, seed in schedule(1):
            task = 2 * ((level - 1) // 10) + int(mult == 5)
            with torch.no_grad():
                logp = ap.behavior_logp(actor(torch.tensor([task]), stack([state], "cpu")))[0]
            self.assertAlmostEqual(float(logp.exp().sum()), 1, places=5)
            a = int(logp.argmax())
            self.assertIn(a, board["legal"])
            rows.append(dict(task=task, decisions=2))
            rolls.append(
                dict(states=[state, state], a=[a, a], log=[float(logp[a])] * 2, rewards=[0.0, 1.0])
            )
        report = one.update(models, rows, rolls)
        self.assertLess(report["max_logp_error"], 0.01)
        self.assertGreater(report["critic_steps"], 0)
        self.assertGreater(report["actor_steps"], 0)
        adv, _ = ap.gae([0.0, 1.0], [0.0, 0.0])
        np.testing.assert_allclose(adv, [0.99, 1.0])

    def test_queued_action(self):
        q = dict(
            tick=0,
            deck=policy.DECK,
            legal=[0, 61],
            sun=150,
            cd=[0] * 8,
            wave=1,
            waves=30,
            mult=3,
            plants=[],
            lanes=list(range(5)),
            z=[],
            shovel=[],
        )
        record = np.zeros((2, 1, 96))
        record[0, 0, 0] = 1
        row = record[1, 0]
        row[:4] = [1, 61, 2, 50]
        row[16:20] = [61, 0, 169, 0.5]
        plans, x = encode_plans(q, {}, record, [(0, 0), (61, 0)], np.zeros((2, 176)))
        self.assertEqual(x.shape, (2, 389))
        self.assertEqual(plans[1].tail, ((50, 169),))
        w = weights()
        for a in w:
            a.fill(0.0)
        w[0][0, 176 + 45] = 1
        w[2][0, 0] = 1
        w[4][0, 0] = 1
        w[6][0, 0] = 1
        actor = SafeRollingActor(w, lambda q, pending: (plans, x))
        self.assertEqual(actor(q), 61)
        self.assertEqual(actor(dict(q, tick=50, legal=[0, 169], sun=125)), 169)
        self.assertEqual(actor.trace[0]["executed"], [(0, 61), (50, 169)])
        self.assertEqual(actor.calls, 1)

    def test_sequence_update(self):
        jobs = list(batches())
        self.assertEqual(len(jobs), 12)
        self.assertEqual(jobs[0][1][0], (49, "initial", 3, 2901490120, 0, 849100))
        network = weights()
        rng = np.random.default_rng(9)
        with tempfile.TemporaryDirectory() as td:
            rows = []
            for i in range(8):
                path = Path(td) / f"{i}.npz"
                x = rng.normal(size=(3, 389)).astype("f")
                p = policy.probabilities(policy.forward(x, network))
                np.savez(
                    path,
                    x=x,
                    lengths=[3],
                    ids=np.array([[0, 1, 2, -1]], dtype="i"),
                    selected=[i % 3],
                    probs=[[*p, 0.0]],
                )
                rewards = Path(td) / f"steps{i}.npz"
                np.savez(
                    rewards,
                    steps=[[0, 50, 0, i, 0, 300 * i, 0], [50, 100, i, i, 300 * i, 300 * i, i % 2]],
                )
                rows.append(dict(m=3, s=i // 2, win=i % 2, file=path, rewards=rewards, times=[0]))
            new, report = update(network, rows, device="cpu")
            self.assertEqual(report["samples"], 8)
            self.assertTrue(all(r["baseline_kind"] == "crossfit_value" for r in report["rows"]))
            self.assertLessEqual(report["kl"], 0.018)
            self.assertGreater(report["epochs"], 0)
            self.assertFalse(np.array_equal(network[0], new[0]))

    def test_recording(self):
        q = dict(
            tick=0,
            level=49,
            outcome="playing",
            mowers=0,
            kills=0,
            damage=0,
            deck=policy.DECK,
            legal=[0, 61],
            sun=150,
            cd=[0] * 8,
            wave=1,
            waves=30,
            mult=3,
            plants=[],
            lanes=list(range(5)),
            z=[],
            shovel=[],
            fog=0,
            roof=1,
            mist=[],
            geom=[],
            xy=[[0, 0]] * 54,
            night=0,
            pool=0,
        )
        record = np.zeros((2, 1, 96))
        record[0, 0, 0] = 1
        record[1, 0, :4] = [1, 61, 1, 25]
        record[1, 0, 16] = 61
        history = {}
        tactical.observe(q, history)

        class Clock:
            pairs = np.zeros((54, 8, 6))
            lanes = np.zeros((1024, 10))

        feature = tactical.projection(
            q, history, weights() + [np.zeros((25, 4))], Clock(), np.zeros((2, 26)), [(0, 0), (61, 0)]
        )
        ready = encode_plans(q, history, record, [(0, 0), (61, 0)], feature)

        class Board:
            def ask(self, cmd):
                if cmd not in ("TURN50 0", "TURN50 61"):
                    raise ValueError(cmd)
                return dict(q, tick=50, outcome="win", kills=1, damage=50)

        with tempfile.TemporaryDirectory() as td:
            row = collect_game(weights(), list(batches())[0][1][0], Board(), q, lambda *_: ready, td)
            with np.load(row["rewards"]) as archive:
                self.assertEqual(archive["steps"].tolist(), [[0, 50, 0, 1, 0, 50, 1]])

    def test_selection(self):
        def run(params, case):
            return dict(win=1, strict=1, cleared=20, kills=1, m=3, opening=[])

        seedset = dict(rounds=[([1, 2], [3, 4])], archive=[5])
        init = [np.zeros((1, 2)) for _ in range(8)]
        _, stats = train19.search(init, init, seedset, run)
        self.assertEqual(stats["incumbent"]["n"], 1)

        def play(net, case):
            return dict(outcome="win", strict=True, kills=1, cleared=20, wave=20, shovels=0)

        _, report = boost34.select(arena34.load(), {"34": list(range(50))}, play)
        self.assertEqual(report["34"]["winner"], 0)

    def test_ranking(self):
        case = json.loads((RESULTS / "night_case.json").read_text(encoding="utf8"))
        net = arena34.load()
        self.assertEqual(len(net["configs"]), 39)
        action, scores = arena34.rerank(case["event"], net, case["level"])
        self.assertEqual(case["change"][:3], [800, 10, action])
        self.assertEqual(action, 28)
        self.assertGreater(scores[2], scores[0])
        x = np.random.default_rng(10).normal(size=(40, 2, 100))
        data = [(a, [0.0, 0.0], i % 3 - 1, "test" if i % 8 == 0 else "fit", 17) for i, a in enumerate(x)]
        head, margin, metrics = calibrate34.learn(data)
        self.assertEqual(head[0].out_features, 24)
        self.assertEqual(metrics["test"]["n"], 5)


def weights():
    rng = np.random.default_rng(8)
    return [
        (rng.normal(size=s) * 0.04).astype("f")
        for s in [(128, 389), 128, (128, 128), 128, (64, 256), 64, (1, 64), 1]
    ]


if __name__ == "__main__":
    unittest.main()
