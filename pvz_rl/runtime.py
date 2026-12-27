"""Locate the packaged x64 bridges, the checkpoints and the user's PC assets."""

import os
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
BIN = ROOT / "runtime" / "win-x64"
WEIGHTS = ROOT / "weights"
ENGINES = {
    "day": "day-live.exe",
    "hybrid": "arena34.exe",
    "single": "pvz-adventure-fixed.exe",
    "sequence": "tides.exe",
}


def paths(policy, assets=None, engine=None):
    if sys.platform != "win32" or sys.maxsize <= 2**32:
        raise SystemExit(
            "Native games require 64-bit Windows. For offline results use python -m pvz_rl.verify"
        )
    source = Path(assets or os.getenv("PVZ_ASSETS") or ROOT / "assets").expanduser().resolve()
    if not ((source / "main.pak").is_file() and (source / "properties").is_dir()):
        raise SystemExit(
            f"Missing main.pak or properties/ in {source}\n"
            r"Point --assets or $env:PVZ_ASSETS to the PC game folder containing both."
        )
    exe = Path(engine).resolve() if engine else BIN / ENGINES[policy]
    for p in [exe, BIN / "SDL3.dll", BIN / "SDL3_mixer.dll"] + (
        [BIN / "roof_rolling.dll"] if policy == "sequence" else []
    ):
        if not p.is_file():
            raise SystemExit(f"Missing runtime file: {p}. Extract the entire release.")
    return exe, source


def checkpoint(policy, tag):
    ext = "pt" if policy == "single" else "npz"
    file = WEIGHTS / f"{policy}-{tag}.{ext}" if str(tag) in ("initial", "final") else Path(tag)
    if not file.is_file():
        raise SystemExit(f"Missing {policy} weights: {file}")
    return file


def load_single(tag, device="cpu"):
    import torch

    from .single.balanced_ppo import build

    torch.set_num_threads(2)
    data = torch.load(checkpoint("single", tag), map_location="cpu", weights_only=True)
    models = build(device)
    for net, key in zip(models[:2], ("actor", "critic")):
        net.load_state_dict(data[key])
    return models


def load_sequence(tag):
    import numpy as np

    with np.load(checkpoint("sequence", tag), allow_pickle=False) as z:
        weights = [z[f"w{i}"] for i in range(9)]
    if weights[0].shape != (128, 389) or not all(np.isfinite(w).all() for w in weights):
        raise ValueError("Invalid sequence checkpoint")
    return weights


def start_roof(g, seed):
    from .sequence.plan_contract_policy import DECK

    q = g.request(f"MATCH {seed} 3 49 8 " + " ".join(map(str, DECK)))
    if (q["level"], q["mult"], q["mowers"], q["deck"], q["tick"]) != (
        49,
        3,
        0,
        DECK,
        0,
    ):
        raise RuntimeError("Unexpected roof match")
    return q
