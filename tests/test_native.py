"""Run against real game resources with PVZ_ASSETS and PVZ_TEST_NATIVE=1."""

from contextlib import closing
import os
import unittest

from pvz_rl.engine import Engine
from pvz_rl.runtime import load_sequence, load_single, paths
from pvz_rl.play import single_game, sequence_game, replay_moves
from pvz_rl.hybrid.arena34 import load, single, replay


@unittest.skipUnless(os.getenv("PVZ_TEST_NATIVE") == "1", "set PVZ_TEST_NATIVE=1 for full games")
class TestNative(unittest.TestCase):
    def test_hybrid(self):
        net = load()
        spec = (17, 5, 27122803)
        config = net["configs"]["17"]
        with closing(Engine(*paths("hybrid"))) as game:
            base = replay(game, config, spec)
            ranked = single(game, net, spec)
        self.assertEqual((base["outcome"], ranked["outcome"]), ("breach", "win"))
        self.assertEqual(ranked["changed"][0][:3], [800, 10, 28])
        with closing(Engine(*paths("hybrid"))) as game:
            replay_moves(game, spec, config["deck"], ranked)

    def test_single(self):
        with closing(Engine(*paths("single"))) as game:
            for tag, outcome, score in [("initial", "breach", 0.49048), ("final", "win", 2.36904)]:
                actual, total, _ = single_game(game, load_single(tag)[0], (4, 1, 2077496863))
                self.assertEqual(actual, outcome)
                self.assertAlmostEqual(total, score, places=5)

    def test_sequence(self):
        with closing(Engine(*paths("sequence"))) as game:
            for tag, outcome, score in [
                ("initial", "breach", 11.04680),
                ("final", "win", 15.08016),
            ]:
                actual, total, _, moves = sequence_game(game, load_sequence(tag), 2930073436)
                self.assertEqual(actual, outcome)
                self.assertAlmostEqual(total, score, places=5)
                if tag == "final":
                    self.assertIn([60250, 417], moves)
