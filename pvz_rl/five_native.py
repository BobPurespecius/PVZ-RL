"""Collect a sequence episode from a board that already completed MATCH."""


def _episode(g, q, choose, transition=None):
    moves = []
    st = []
    peak = 0
    last = -1
    while q["outcome"] == "playing":
        assert not q["mowers"]
        a = choose(q)
        assert a in q["legal"]
        count = sum(z[0] == 31 for z in q["z"])
        peak = max(peak, count)
        if a or count != last or q["tick"] % 2000 == 0:
            st.append([q["tick"], q["sun"], a, q["cd"], q["plants"], q["z"]])
        last = count
        if a:
            moves.append([q["tick"], a])
        nxt = g.ask(f"TURN50 {a}")
        if transition is not None:
            transition(q, nxt)
        q = nxt

    if q["outcome"] not in ("win", "breach", "timeout") or q["mowers"]:
        raise ValueError("unexpected terminal state")
    return q, moves, st
