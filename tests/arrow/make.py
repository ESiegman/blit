#!/usr/bin/env python3
"""Writes this folder's Arrow files (tests/arrowtable_test.cpp reads them):
make.py FOLDER, with pyarrow and polars."""
import datetime as d
import decimal
import sys

import polars as pl
import pyarrow as pa
import pyarrow.feather
import pyarrow.ipc as ipc

out = sys.argv[1] + "/"
dec = decimal.Decimal
types = pa.table({
    "i8": pa.array([1, -2, None], pa.int8()),
    "u64": pa.array([2**64 - 1, 0, 1], pa.uint64()),
    "f": pa.array([1.5, float("nan"), None]),
    "h": pa.array([0.5, 1, 2], pa.float16()),
    "b": pa.array([True, None, False]),
    "s": pa.array(["å", "", None]),
    "ls": pa.array(["x", "yy", None], pa.large_utf8()),
    "bin": pa.array([b"a\x00", b"", None]),
    "d": pa.array([d.date(2026, 1, 2), d.date(1969, 12, 31), None]),
    "d64": pa.array([d.date(2026, 1, 2), None, None], pa.date64()),
    "t": pa.array([d.time(1, 2, 3, 4000), None, d.time(0)], pa.time64("us")),
    "ts": pa.array([d.datetime(2026, 1, 2, 3, 4, 5, 600000), None, d.datetime(1960, 1, 1)], pa.timestamp("us")),
    "tz": pa.array([d.datetime(2026, 1, 2, tzinfo=d.timezone.utc), None, None], pa.timestamp("ms", "America/New_York")),
    "dur": pa.array([5, None, -1], pa.duration("ms")),
    "iv": pa.array([(14, 3, 3600 * 10**9), None, (0, 0, 0)], pa.month_day_nano_interval()),
    "dec": pa.array([dec("-1.05"), dec("12345678901234567890.10"), None], pa.decimal128(30, 2)),
    "dec256": pa.array([dec("0.001"), None, dec("-7")], pa.decimal256(60, 3)),
    "dic": pa.array(["red", "blue", "red"]).dictionary_encode(),
    "l": pa.array([[1, None], [], None]),
    "fl": pa.array([[1, 2], None, [5, 6]], pa.list_(pa.int32(), 2)),
    "st": pa.array([{"a": 1, "b": "x"}, None, {"a": None, "b": "z"}]),
    "m": pa.array([[("k", 1)], [], None], pa.map_(pa.utf8(), pa.int32())),
    "n": pa.nulls(3),
    "fb": pa.array([b"ab", None, b"\xff\\"], pa.binary(2)),
    "sv": pa.array(["short", "a string of more than twelve", None], pa.string_view()),
    "lv": pa.array([[1], [2, 3], None], pa.list_view(pa.int64())),
    "ree": pa.RunEndEncodedArray.from_arrays(pa.array([2, 3], pa.int32()), pa.array(["r", "q"])),
    "un": pa.UnionArray.from_dense(pa.array([0, 1, 0], pa.int8()), pa.array([0, 0, 1], pa.int32()), [pa.array([10, 20]), pa.array(["w"])]),
    "us": pa.UnionArray.from_sparse(pa.array([0, 1, 0], pa.int8()), [pa.array([10, None, 20]), pa.array(["w", "v", "u"])]),
})


def write(name, schema, batches, **options):
    with pa.OSFile(out + name, "wb") as f, ipc.new_file(f, schema, options=ipc.IpcWriteOptions(**options)) as w:
        for b in batches:
            w.write_batch(b)


write("types.arrow", types.schema, types.to_batches())
write("empty.arrow", pa.schema([("a", pa.int64())]), [])
# (Several batches, and a dictionary that grows from one to the next.)
one = pa.record_batch({"c": pa.array(["x", "y"]).dictionary_encode(), "n": [1, 2]})
two = pa.record_batch({"c": pa.DictionaryArray.from_arrays(pa.array([2, 0], pa.int32()), pa.array(["x", "y", "z"])), "n": [3, 4]})
write("pieces.arrow", one.schema, [one, two], emit_dictionary_deltas=True)
pyarrow.feather.write_feather(pa.table({"a": [1, 2]}), out + "packed.arrow", compression="zstd")
pl.DataFrame({"s": ["one", "a string of more than twelve"], "c": pl.Series(["u", "v"], dtype=pl.Categorical)}).write_ipc(out + "polars.arrow")
