"""Check the Schedule C trace through the simulator's CSV interface."""
import csv
import subprocess
import sys
import tempfile
from pathlib import Path


def check_run(executable, directory, case, dims, options=()):
    path = directory / f"{case}.csv"
    command = [executable, "--case", case, "--csv", *options]
    plain = subprocess.check_output(command, text=True)
    traced = subprocess.check_output([*command, "--trace", str(path)], text=True)
    assert traced == plain, "Enabling tracing changed the simulation summary"
    summary = next(row for row in csv.DictReader(traced.splitlines()) if row["schedule"] == "C")

    with path.open(newline="") as stream:
        rows = list(csv.DictReader(stream))
    events, last_end = {}, {}
    previous_start = 0
    for row in rows:
        for key in row.keys() - {"resource", "action"}:
            row[key] = int(row[key]) if row[key] else None
        resource, start, end = row["resource"], row["start_cycle"], row["end_cycle"]
        assert previous_start <= start < end and start >= last_end.get(resource, 0), row
        last_end[resource], previous_start = end, start
        # A given tile and row group execute once, regardless of which engine or slot they use.
        kind = resource.rsplit("_", 1)[0] if resource.startswith(("engine_", "z_slot_")) else resource
        key = (kind, row["action"], row["first_feature"], row["first_row"])
        assert key not in events, key
        events[key] = row

    d, f, tile_size, group_size = dims
    last_add = 0
    for k in range(0, f, tile_size):
        width = min(tile_size, f - k)
        made = events["vector", "make_z", k, None]
        tx = events["tx", "z", k, None]
        slot = events["z_slot", "retain_z", k, None]
        for op in ("gate", "up"):
            engine, rx = events["engine", op, k, None], events["rx", op, k, None]
            assert engine["id"] == rx["id"] and engine["end_cycle"] <= rx["start_cycle"]
            assert rx["end_cycle"] <= made["start_cycle"]
        assert made["id"] == tx["id"] == slot["id"]
        assert made["feature_count"] == tx["bytes"] == slot["feature_count"] == width
        assert made["end_cycle"] <= tx["start_cycle"] and tx["end_cycle"] == slot["start_cycle"]

        last_use = 0
        for r in range(0, d, group_size):
            down = events["engine", "down", k, r]
            rx = events["rx", "down_partial", k, r]
            add = events["vector", "accumulate", k, r]
            assert slot["start_cycle"] <= down["start_cycle"] < down["end_cycle"] <= slot["end_cycle"]
            assert down["end_cycle"] <= rx["start_cycle"] and rx["end_cycle"] <= add["start_cycle"]
            assert down["id"] == rx["id"] == add["id"]
            count = min(group_size, d - r)
            assert down["row_count"] == rx["row_count"] == add["row_count"] == count
            assert down["feature_count"] == width and rx["bytes"] == 4 * count
            last_use = max(last_use, down["end_cycle"])
            last_add = max(last_add, add["end_cycle"])
        assert slot["end_cycle"] == last_use

    write = events["sram", "write", None, None]
    assert last_add <= write["start_cycle"] and write["end_cycle"] == int(summary["cycles"])
    for resource, counter in (("tx", "tx_B"), ("rx", "rx_B"), ("sram", "sram_total_B")):
        assert sum(row["bytes"] for row in rows if row["resource"] == resource) == int(summary[counter])
    return events


with tempfile.TemporaryDirectory() as tmp:
    directory = Path(tmp)
    overlap = check_run(sys.argv[1], directory, "overlap", (4, 8, 2, 2))
    gate_rx = overlap["rx", "gate", 2, None]
    down = overlap["engine", "down", 0, 0]
    assert (gate_rx["start_cycle"], gate_rx["end_cycle"]) == (41, 44)
    assert (down["start_cycle"], down["end_cycle"]) == (41, 51)
    check_run(sys.argv[1], directory, "ragged", (5, 7, 3, 2),
              ("--engines", "3", "--depth", "1", "--rx", "1", "--z-slots", "1"))
    check_run(sys.argv[1], directory, "full", (896, 4864, 128, 128))
