"""Viewer protocol and optional end-to-end checks for the six-card launchers."""

import io
import os
import tempfile
import unittest
from pathlib import Path

from pvz_rl import demo
from pvz_rl.game_folder import locate, steam_games, usable


class DayTest(unittest.TestCase):
    def test_native_framing(self):
        pixels = bytes([10, 13, 0, 255, 26, 15, 14, 255])
        stream = io.BytesIO(b"FRAME 1 2\n" + pixels + b"HUD 12 0 50\n")
        tag, frame = demo.message(stream)
        self.assertEqual(tag, "FRAME")
        self.assertEqual(frame[0, 0].tolist(), [26, 15, 14, 255])
        self.assertEqual(demo.message(stream), ("HUD", "12 0 50"))
        with self.assertRaises(EOFError):
            demo.message(io.BytesIO(b"FRAME 800 600\n" + pixels))

    def test_level_and_seed(self):
        for level in (8, 9):
            config = demo.game_config(level)
            cards = config["deck"]
            self.assertEqual(len(set(cards)), 6)
            self.assertTrue(all(0 <= card < level - 1 for card in cards))
            for seed in (0, 2**32 - 1):
                cmds = list(demo.commands(config, level, seed))
                self.assertEqual(
                    cmds[-1].split(),
                    ["TV_RUN", str(seed), str(level), "5", "1", "6", *map(str, cards)],
                )
                self.assertEqual(sum(s.startswith("TV_RUN ") for s in cmds), 1)

    def test_secondary_library(self):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            library = root / "Games Two"
            (root / "steamapps").mkdir()
            path = str(library).replace("\\", "\\\\")
            (root / "steamapps/libraryfolders.vdf").write_text(f'"path" "{path}"', "utf-8")
            target = library / "steamapps/common/GOTY"
            target.mkdir(parents=True)
            (library / "steamapps/appmanifest_3590.acf").write_text('"installdir" "GOTY"', "utf-8")
            (target / "main.pak").touch()
            self.assertFalse(usable(target))
            (target / "properties").mkdir()
            self.assertEqual([p for p in steam_games(root) if usable(p)], [target])

    @unittest.skipUnless(os.getenv("PVZ_TEST_NATIVE") == "1", "requires PC game assets")
    def test_full_games(self):
        for level, expected in [(8, (35528, 76, 43)), (9, (60533, 222, 79))]:
            with self.subTest(level=level):
                self.check_game(level, expected)

    def check_game(self, level, expected):
        config = demo.game_config(level)
        frames = []
        actions = []

        def check(frame, tick, wave, sun, ui):
            self.assertEqual(frame.shape, (720, 1280, 3))
            frames.append(tick)
            if level == 8 and tick == 12324:
                self.assertEqual((wave, ui.dec[-1][:2]), (4, (12300, 274)))
            actions[:] = [(t, a) for t, a, _ in ui.dec if a]
            return True

        with demo.engine(*demo.paths("day", locate())) as game:
            result = demo.run(game, level, config, config["seed"], check)
        self.assertEqual(result["outcome"], "win")
        self.assertEqual(result["waves"], result["cleared"])
        self.assertEqual((result["tick"], result["kills"], len(result["moves"])), expected)
        self.assertEqual(frames, [*range(0, result["tick"], 12), result["tick"]])
        self.assertEqual(actions, [(t, a) for t, _, a, _ in result["moves"]])
