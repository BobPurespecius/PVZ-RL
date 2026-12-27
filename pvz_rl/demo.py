"""Play a fivefold daytime game. The engine computes and renders each turn live."""

import argparse
import json
import os
import subprocess
import tempfile
import time
from contextlib import contextmanager
from pathlib import Path

import cv2 as cv
import numpy as np

from .day_view import DayView
from .engine import PIN
from .runtime import BIN, WEIGHTS, paths


def game_config(level):
    return json.loads(Path(__file__).with_name(f"day{level}.json").read_text("utf-8"))


def commands(config, level, seed):
    net = (WEIGHTS / "day-preference.txt").read_text("ascii").strip()
    yield "NET50 " + net
    for op, data in config["parameters"].items():
        yield f"{op} {data}"
    cards = " ".join(map(str, config["deck"]))
    yield f"TV_RUN {seed} {level} 5 1 6 {cards}"


@contextmanager
def engine(exe, assets):
    env = dict(os.environ, PVZ_RL="fast", SDL_AUDIODRIVER="dummy", PVZ_LIVE="1")
    env["PATH"] = str(BIN) + os.pathsep + env.get("PATH", "")
    env.pop("PVZ_RL_RECORD", None)
    with (
        tempfile.TemporaryDirectory(prefix="pvz-day-") as work,
        tempfile.TemporaryFile() as log,
        subprocess.Popen(
            [str(exe), "-resdir", str(assets), "-savedir", work],
            env=env,
            cwd=work,
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
            stderr=log,
            creationflags=subprocess.CREATE_NO_WINDOW,
        ) as game,
    ):
        try:
            yield game
        except (EOFError, BrokenPipeError, OSError) as exc:
            log.seek(0)
            raise RuntimeError(
                "Engine stopped. Check the PC GOTY resources.\n"
                + log.read().decode("utf-8", errors="replace")[-900:]
            ) from exc
        finally:
            if game.poll() is None:
                game.terminate()
                game.wait()


def message(stream):
    while True:
        line = stream.readline()
        if not line:
            raise EOFError("Native stream closed")
        name, _, payload = line.rstrip().partition(b" ")
        if name == b"PVZRL":
            reply = json.loads(payload)
            if "error" in reply:
                raise RuntimeError(reply["error"])
            return "reply", reply
        if name in (b"GRID", b"HUD", b"RANK"):
            return name.decode(), payload.decode("ascii")
        if name in (b"CARDS", b"FRAME"):
            w, h = map(int, payload.split())
            if not 0 < w <= 4096 or not 0 < h <= 4096:
                raise ValueError("Bad native viewport")
            data = stream.read(w * h * 4)
            if len(data) != w * h * 4:
                raise EOFError("Incomplete native frame")
            return name.decode(), np.frombuffer(data, np.uint8).reshape(h, w, 4)[::-1]


def run(game, level, config, seed, present):
    stream = game.stdout
    label, hello = message(stream)
    if label != "reply" or hello.get("protocol") != 1 or hello.get("upstream") != PIN:
        raise RuntimeError("Unexpected engine version")
    for cmd in commands(config, level, seed):
        game.stdin.write((cmd + "\n").encode("ascii"))
        game.stdin.flush()
        if cmd.startswith("TV_RUN "):
            break
        label, data = message(stream)
        if label != "reply" or not data.get("ok"):
            raise RuntimeError("Invalid settings for " + cmd.split()[0])
    while True:
        label, data = message(stream)
        if label == "GRID":
            values = list(map(int, data.split()))
            grid = list(zip(values[::2], values[1::2]))
        elif label == "CARDS":
            icons = cv.cvtColor(data, cv.COLOR_RGBA2RGB)
            if icons.shape[:2] != (600, 800):
                icons = cv.resize(icons, (800, 600))
            ui = DayView(grid, icons)
        elif label == "RANK":
            ui.update(data)
        elif label == "HUD":
            tick, wave, sun, *cooldowns = map(int, data.split())
        elif label == "FRAME":
            frame = ui.frame(tick, cooldowns, cv.cvtColor(data, cv.COLOR_RGBA2BGR))
            if not present(frame, tick, wave, sun, ui):
                return None
        elif label == "reply":
            if data["deck"] != config["deck"] or data["mowers"] or data["tick"] != tick:
                raise RuntimeError("Unexpected game configuration or missing final frame")
            game.stdin.write(b"QUIT\n")
            game.stdin.flush()
            if game.wait(timeout=10):
                raise RuntimeError("Engine did not exit cleanly")
            return data


class Window:
    def __init__(self, level, speed):
        self.name = f"PvZ RL   |   1-{level}   |   5x"
        self.speed = speed
        self.last_tick = 0
        self.deadline = None
        self.paused = False

    def show(self, frame, tick, wave, sun, ui):
        if self.deadline is None:
            cv.namedWindow(self.name, cv.WINDOW_NORMAL | cv.WINDOW_KEEPRATIO)
            cv.resizeWindow(self.name, 1280, 720)
            self.deadline = time.monotonic()
        self.deadline += (tick - self.last_tick) / (100 * self.speed)
        self.last_tick = tick
        cv.imshow(self.name, frame)
        while True:
            delay = (
                30
                if self.paused
                else max(1, min(30, round(1000 * (self.deadline - time.monotonic()))))
            )
            key = cv.waitKey(delay) & 255
            if key in (27, ord("q")) or cv.getWindowProperty(self.name, cv.WND_PROP_VISIBLE) < 1:
                return False
            if key == 32:
                self.paused = not self.paused
                self.deadline = time.monotonic()
            elif key in (ord("1"), ord("3"), ord("6")):
                self.speed = int(chr(key))
                self.deadline = time.monotonic()
            if not self.paused and time.monotonic() >= self.deadline:
                self.deadline = max(self.deadline, time.monotonic() - 0.10)
                return True

    def finish(self, result):
        cv.setWindowTitle(
            self.name,
            self.name + "   |   " + result["outcome"].upper() + "   |   Esc to exit",
        )
        while cv.getWindowProperty(self.name, cv.WND_PROP_VISIBLE) >= 1:
            if cv.waitKey(50) & 255 in (13, 27, 32, ord("q")):
                return


def main():
    from .game_folder import locate

    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--level", choices=("1-8", "1-9"), default="1-8")
    p.add_argument("--seed", type=int, help="override this level's demo seed")
    p.add_argument("--assets", help="folder containing main.pak and properties/")
    p.add_argument("--engine", help="optional rebuilt day-live.exe")
    p.add_argument(
        "--speed",
        type=int,
        choices=(1, 3, 6),
        default=3,
        help="display speed, default 3",
    )
    p.add_argument(
        "--headless",
        action="store_true",
        help="check every frame without opening a window",
    )
    args = p.parse_args()
    level = int(args.level[-1])
    config = game_config(level)
    seed = args.seed if args.seed is not None else config["seed"]
    if not 0 <= seed < 2**32:
        p.error("seed must be an unsigned 32-bit integer")
    assets = locate(args.assets, interactive=not args.headless)
    exe, assets = paths("day", assets, args.engine)
    print(f"Starting {args.level} | 5x wave budget | seed {seed}", flush=True)
    window = Window(level, args.speed)
    if not args.headless:
        print("Space: pause/resume   1/3/6: speed   Esc: exit", flush=True)
    try:
        with engine(exe, assets) as game:
            result = run(
                game,
                level,
                config,
                seed,
                (lambda *args: True) if args.headless else window.show,
            )
        if result:
            print(
                f"{result['outcome']} | wave {result['wave']}/{result['waves']} | kills {result['kills']} | tick {result['tick']}",
                flush=True,
            )
            if not args.headless:
                window.finish(result)
    except (OSError, RuntimeError, cv.error) as exc:
        p.exit(1, f"Game error: {exc}\n")
    finally:
        if not args.headless:
            cv.destroyAllWindows()


if __name__ == "__main__":
    main()
