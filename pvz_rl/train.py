"""Re-run paired roof PPO or balanced multi-stage PPO from the bundled initial weights."""

import argparse
from contextlib import closing
import json
from pathlib import Path
import tempfile
import numpy as np

from .engine import Engine
from .runtime import load_sequence, load_single, paths, start_roof


def log(directory, step, stats):
    path = directory / f"round-{step:03d}.json"
    path.write_text(
        json.dumps(stats, indent=2, default=lambda x: x.item()) + "\n", encoding="utf-8"
    )
    print(
        f"round {step}: {stats['games']} games, mean return {stats['mean_return']:.5f}, "
        f"wins {stats['wins']}, KL {stats['kl']:.6f}",
        flush=True,
    )


def train_single(exe, assets, directory, rounds, slots, device):
    import torch
    from .single.balanced_rollout import train_round

    models = load_single("initial", device)
    for step in range(1, rounds + 1):
        rows, info = train_round(models, step, exe, assets, slots)
        checkpoint = directory / f"single-{step:03d}.pt"
        torch.save(
            dict(step=step, actor=models[0].state_dict(), critic=models[1].state_dict()), checkpoint
        )
        log(
            directory,
            step,
            dict(
                games=len(rows),
                wins=sum(r["strict"] for r in rows),
                decisions=sum(r["decisions"] for r in rows),
                mean_return=sum(r["total"] for r in rows) / len(rows),
                kl=info["kl"][-1],
                seeds=[r["seed"] for r in rows],
                checkpoint=checkpoint.name,
            ),
        )


def sample_sequence(g, network, job, directory):
    from .sequence.forecast import Forecast
    from .sequence.rollout import collect_game

    return collect_game(network, job, g, start_roof(g, job[3]), Forecast(network), directory)


def collect_pair(spec):
    exe, assets, network, jobs, scratch = spec
    with closing(Engine(exe, assets)) as g:
        return [sample_sequence(g, network, job, scratch) for job in jobs]


def train_sequence(exe, assets, directory, rounds, device, slots):
    from .sequence.plan_contract_roof3_train import batches, paired
    from .sequence.plan_contract_fit import update

    network = load_sequence("initial")
    for step, (_, jobs) in enumerate(batches(rounds), 1):
        rows = []
        with tempfile.TemporaryDirectory(dir=directory) as scratch:
            from concurrent.futures import ProcessPoolExecutor

            pairs = [
                (exe, assets, network, jobs[i : i + 2], scratch) for i in range(0, len(jobs), 2)
            ]
            # map retains the seed order used to fit the cross-seed baseline.
            with ProcessPoolExecutor(max_workers=slots) as pool:
                for pair in pool.map(collect_pair, pairs):
                    rows.extend(pair)
                    print(f"round {step} | games {len(rows)}/{len(jobs)}", flush=True)
            paired(rows)
            network, info = update(
                network, rows, epochs=8, task_weights={3: 1.0}, lr=0.0006, device=device
            )
        checkpoint = directory / f"sequence-{step:03d}.npz"
        np.savez(checkpoint, direct=False, **{f"w{i}": w for i, w in enumerate(network)})
        log(
            directory,
            step,
            dict(
                games=len(rows),
                wins=sum(r["win"] for r in rows),
                mean_return=sum(r["episode_return"] for r in info["rows"]) / len(rows),
                samples=info["samples"],
                kl=info["kl"],
                seeds=[r["s"] for r in rows],
                checkpoint=checkpoint.name,
            ),
        )


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("policy", choices=("single", "sequence"))
    p.add_argument("--assets")
    p.add_argument("--rounds", type=int, default=1)
    p.add_argument("--device", choices=("cpu", "cuda"), default="cpu")
    p.add_argument("--slots", type=int, choices=range(1, 5), help="parallel native games")
    p.add_argument(
        "--out", type=Path, help="new output folder, default runs/<policy>-<unique suffix>"
    )
    args = p.parse_args()
    if args.slots is None:
        args.slots = 4 if args.policy == "single" else 2
    limit = 100 if args.policy == "single" else 12
    if not 1 <= args.rounds <= limit:
        p.error(f"--rounds must be 1 to {limit}")
    exe, assets = paths(args.policy, args.assets)
    if args.device == "cuda":
        import torch

        if not torch.cuda.is_available():
            p.error("CUDA unavailable. Use --device cpu.")
    directory = args.out
    if directory is None:
        Path("runs").mkdir(exist_ok=True)
        directory = Path(tempfile.mkdtemp(prefix=args.policy + "-", dir="runs"))
    else:
        if directory.exists():
            p.error("--out must point to a new directory")
        directory.mkdir(parents=True)
    print(f"Training {args.policy} on {args.device}. Output: {directory.resolve()}", flush=True)
    if args.policy == "single":
        train_single(exe, assets, directory, args.rounds, args.slots, args.device)
    else:
        train_sequence(exe, assets, directory, args.rounds, args.device, args.slots)


if __name__ == "__main__":
    main()
