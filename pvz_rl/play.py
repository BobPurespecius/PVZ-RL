"""Run an actual game with one of the three policies on Windows x64."""

import argparse
from contextlib import closing
from .engine import Engine, EngineError
from .runtime import paths, load_sequence, load_single, start_roof
from .hybrid.arena34 import load, replay, single


def single_game(g, actor, spec):
    import torch
    from .single.balanced_rollout import match, row, task, encode, stack, reward, finish
    from .single.adventure_ppo import action_mode

    level, mult, seed = spec
    r = row(spec)
    q = match(g, seed, mult, level, r["deck"])
    idx = torch.tensor([task(level, mult)])
    actor.eval()
    with torch.inference_mode():
        while q["outcome"] == "playing":
            a = 0
            if len(q["legal"]) > 1:
                logits = actor(idx, stack([encode(q)], "cpu"))
                a = int(action_mode(logits))
            if a not in q["legal"]:
                raise RuntimeError("Illegal single action")
            nxt = g.request(f"TURN50 {a}")
            r["decisions"] += 1
            r["total"] += reward(q, nxt, 0.2)
            q = nxt
    finish(r, q)
    return q["outcome"], r["total"], r["decisions"]


def sequence_game(g, weights, seed):
    from .sequence.forecast import Forecast
    from .sequence.plan_contract_safe_rolling import SafeRollingActor
    from .five_native import _episode
    from .sequence.replan_reward import KILL_REWARD, DAMAGE_REWARD, WIN_REWARD

    actor = SafeRollingActor(weights, Forecast(weights))
    final, moves, _ = _episode(g, start_roof(g, seed), actor)
    actor.finish(final["tick"])
    total = (
        KILL_REWARD * final["kills"]
        + DAMAGE_REWARD * final["damage"]
        + WIN_REWARD * (final["outcome"] == "win")
    )
    return final["outcome"], total, len(actor.trace), moves


def replay_moves(g, spec, deck, result):
    level, mult, seed = spec
    moves = {tick: (a, sun) for tick, _, a, sun in result["moves"]}
    q = g.request(f"MATCH {seed} {mult} {level} {len(deck)} " + " ".join(map(str, deck)))
    while q["outcome"] == "playing":
        a, sun = moves.pop(q["tick"], (0, q["sun"]))
        if q["sun"] != sun or a not in q["legal"]:
            raise EngineError(f"Replay diverged at tick {q['tick']}")
        q = g.request(f"TURN50 {a}")
    if moves or any(q[n] != result[n] for n in ("tick", "outcome", "kills", "damage")):
        raise EngineError("Unexpected replay result")


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--policy", choices=("hybrid", "single", "sequence"), default="hybrid")
    p.add_argument("--assets", help="PC game folder, overrides PVZ_ASSETS")
    p.add_argument("--engine", help="optional replacement for the selected bundled executable")
    p.add_argument("--weights", help="initial, final or a checkpoint from pvz_rl.train")
    p.add_argument("--watch", action="store_true", help="show native gameplay in real time")
    p.add_argument("--level", help="world-stage, e.g. 2-7")
    p.add_argument("--mult", type=int, choices=range(1, 6))
    p.add_argument("--seed", type=int)
    args = p.parse_args()
    policy = args.policy
    tag = args.weights or "final"
    level, m, seed = {
        "hybrid": ("2-7", 5, 27122803),
        "single": ("1-4", 1, 2077496863),
        "sequence": ("5-9", 3, 2930073436),
    }[policy]
    level = args.level or level
    m = args.mult or m
    seed = args.seed if args.seed is not None else seed
    if not 0 <= seed < 2**32:
        p.error("seed must be an unsigned 32-bit integer")
    if policy == "hybrid" and args.weights:
        p.error("hybrid uses the fixed rule and ranking parameters in strategy.json")
    if policy == "sequence" and (level, m) != ("5-9", 3):
        p.error("the sequence experiment uses 5-9 with --mult 3")
    net = load()
    valid = {f"{int(k) // 10 + 1}-{int(k) % 10}": int(k) for k in net["configs"]}
    if level not in valid:
        p.error("supported levels: " + ", ".join(valid))
    spec = (valid[level], m, seed)
    exe, assets = paths(policy, args.assets, args.engine)
    print(f"{policy} | level {level} | {m}x | seed {seed}", flush=True)
    try:
        mode = "render" if args.watch and policy != "hybrid" else "fast"
        with closing(Engine(exe, assets, mode=mode)) as g:
            if policy == "hybrid":
                baseline = replay(g, net["configs"][str(spec[0])], spec)
                ranked = single(g, net, spec)
                print("rules:", baseline["outcome"], "hybrid:", ranked["outcome"])
                print("rerank interventions:", ranked["overrides"])
                for tick, a, b, *_ in ranked.get("changed", []):
                    print(f"{tick / 100:.1f}s: action {a} -> {b}")
            else:
                if policy == "single":
                    outcome, total, count = single_game(g, load_single(tag)[0], spec)
                else:
                    outcome, total, count, _ = sequence_game(g, load_sequence(tag), seed)
                print(f"{tag}: {outcome} | return {total:.5f} | decisions {count}")
        if policy == "hybrid" and args.watch:
            with closing(Engine(exe, assets, mode="render")) as viewer:
                replay_moves(viewer, spec, net["configs"][str(spec[0])]["deck"], ranked)
    except (EngineError, OSError) as exc:
        p.exit(1, f"Cannot run {exe.name}: {exc}\nCheck the runtime and PC game resources.\n")


if __name__ == "__main__":
    main()
