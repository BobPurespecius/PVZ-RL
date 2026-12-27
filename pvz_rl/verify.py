"""Audit the published experiments using the standard library."""

import csv
import json
from pathlib import Path
from statistics import mean

RESULTS = Path(__file__).resolve().parents[1] / "results"


def rows(name):
    with (RESULTS / (name + ".csv")).open(encoding="utf-8", newline="") as stream:
        return list(csv.DictReader(stream))


def check(test, label):
    if not test:
        raise ValueError(label)


def total(items, key):
    return sum(int(row[key]) for row in items)


def audit():
    training = rows("training")
    for name, count, games, steps, choices in [
        ("single", 100, 2500, 864326, 864265),
        ("sequence", 12, 288, 282294, 120334),
    ]:
        part = [r for r in training if r["policy"] == name]
        check([int(r["round"]) for r in part] == list(range(1, count + 1)), name + " rounds")
        check(
            [total(part, k) for k in ("games", "steps", "choices")] == [games, steps, choices],
            name + " training",
        )
        print(f"{name}: {games} games, {steps} environment steps, {choices} choices")
    for name, end, n, digits, returns, wins in [
        ("single", 100, 100, 4, [0.8130, 0.8978], [10, 13]),
        ("sequence", 12, 16, 3, [7.297, 8.266], [0, 2]),
    ]:
        data = rows(name)
        check(len(data) == len({(r["level"], r["mult"], r["seed"]) for r in data}) == n, name + " pairs")
        if name == "sequence":
            check(all(r["level"] == "49" and r["mult"] == "3" for r in data), "roof evaluation")
            check(
                sum(float(r["return_12"]) > float(r["return_0"]) for r in data) == 12,
                "paired improvement",
            )
            check(
                [
                    total(data, k)
                    for k in ("pots_0", "planted_0", "pots_12", "planted_12", "plans_12", "followed_12")
                ]
                == [693, 484, 678, 456, 1666, 410],
                "sequence audit",
            )
        else:
            check(
                len({r["level"] for r in data}) == 39 and sum(r["mult"] == "5" for r in data) == 50,
                "single panel",
            )
        for i, j in enumerate([0, end]):
            avg = mean(float(r[f"return_{j}"]) for r in data)
            w = (
                sum(r[f"result_{j}"] == "win" for r in data)
                if name == "single"
                else total(data, f"win_{j}")
            )
            check(round(avg, digits) == returns[i] and w == wins[i], name + " independent evaluation")
            print(f"{name} round {j}: mean {avg:.{digits}f}, wins {w}/{n}")
    for mult, expected in [("3", (23, 30)), ("4", (5, 6))]:
        group = [r for r in rows("search19") if r["mult"] == mult]
        check(len(group) == 32 and (total(group, "before"), total(group, "after")) == expected, "1-9")
    results = rows("hybrid")
    check(len(results) == 1170 and sum(r["result"] == "win" for r in results) == 1081, "overall")
    hard = [r for r in results if r["mult"] == "5"]
    levels = {r["level"] for r in hard}
    check(
        len(levels) == 39
        and all(len({r["seed"] for r in hard if r["level"] == l}) == 20 for l in levels),
        "39 levels",
    )
    diff = [int(r["result"] == "win") - int(r["rules_only"] == "win") for r in hard]
    count = sum(r["result"] == "win" for r in hard)
    check(
        len(hard) == 780
        and count == 698
        and (diff.count(1), diff.count(-1), diff.count(0)) == (37, 28, 715),
        "paired reranking",
    )
    print(
        f"hybrid 5x: {count}/{len(hard)} ({count / len(hard):.2%}), rules only {count - sum(diff)}/{len(hard)}"
    )
    for world in "12345":
        group = [r for r in hard if r["level"].startswith(world + "-")]
        print("world", world, sum(r["result"] == "win" for r in group), "/", len(group))
    case = json.loads((RESULTS / "roof_case.json").read_text(encoding="utf8"))
    initial, revised = case["trace"]
    check(
        initial["planned"] == revised["prior"] == [[60800, 401]] and not initial["executed"],
        "original plan",
    )
    check(revised["executed"] == [[60250, 417]] and revised["sun"] == 150, "revised plan")
    check([round(z[-1], 2) for z in revised["options"]] == [158.91, 52.23, 121.28, 104.58], "scores")
    print("5-9 plan: cherry bomb 608.0s (3,5) -> 602.5s (5,3)")


if __name__ == "__main__":
    audit()
