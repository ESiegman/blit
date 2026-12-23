# tests/trigger/litescope.vcd: LiteScope's own gateware, run by Migen's
# simulator on the samples of tests/wave/ila_one.csv, triggered by the matches
# of a script blit wrote (a sequence's "Write it out" for LiteScope):
#
#   pip install migen litex litescope      (or their repositories' archives)
#   python3 litescope_capture.py wraps_litescope.py ../../wave/ila_one.csv litescope.vcd
#
# LiteScope's driver works the matches out into masks and values, and saves
# the dump. It says which of the ILA's samples the gateware fired at, which
# is what trigseq_test expects of blit's own run of the same sequence.
import csv
import sys

from migen import *
from migen.fhdl.specials import Memory

from litescope import LiteScopeAnalyzer
from litescope.software.driver.analyzer import LiteScopeAnalyzerDriver
from litescope.software.dump.common import DumpData

script, samples, out = sys.argv[1:4]
OFFSET, LENGTH = 600, 700
PROBES = [("count", 8), ("wrap", 1), ("phase", 2), ("sum", 12), ("sw_q", 4)]

src, said = open(script).read(), {}
exec(src[src.index("MATCHES") : src.index("import argparse")], said)
rows = [(int(r[3], 16), int(r[4], 16), int(r[5], 16), int(r[6]), int(r[7], 2)) for r in list(csv.reader(open(samples)))[2:]]

# (Migen 0.9.2's simulator wants a read side on a write-only port.)
get_port = Memory.get_port


def with_read(self, *a, **k):
    p = get_port(self, *a, **k)
    if p.dat_r is None:
        p.dat_r = Signal(self.width)
    return p


Memory.get_port = with_read


class Dut(Module):
    def __init__(self):
        self.probes = [Signal(w, name=n) for n, w in PROBES]
        self.submodules.analyzer = LiteScopeAnalyzer(self.probes, 1024, samplerate=100e6, csr_csv=None)


class Register:
    def write(self, v):
        pass

    def read(self):
        return 1


class Registers:
    d = {"analyzer_trigger_enable": Register(), "analyzer_storage_enable": Register(), "analyzer_mux_value": Register()}


with open("analyzer.csv", "w") as f:
    for n, v in ("data_width", 27), ("storage_width", 27), ("depth", 1024), ("samplerate", 100000000), ("subsampler_width", 16), ("with_rle", 0), ("rle_length", 256):
        f.write("config,None,%s,%d\n" % (n, v))
    for n, w in PROBES:
        f.write("signal,0,%s,%d\n" % (n, w))
driver = LiteScopeAnalyzerDriver(Registers, "analyzer", config_csv="analyzer.csv")
for m in said["MATCHES"]:
    driver.add_trigger(cond=m)

dut = Dut()
trigger, storage = dut.analyzer.trigger, dut.analyzer.storage
stored, hits = [], []


def stimulus():
    for mask, value in driver.trigger_terms:
        yield trigger.mem_mask.storage.eq(mask)
        yield trigger.mem_value.storage.eq(value)
        yield
        yield trigger.mem_write.wr_stb.eq(1)
        yield
        yield trigger.mem_write.wr_stb.eq(0)
        yield
    yield storage.offset.storage.eq(OFFSET)
    yield storage.length.storage.eq(LENGTH)
    yield storage.enable.storage.eq(1)
    yield trigger.enable.storage.eq(1)
    while not (yield storage.armed):
        yield
    for r in rows:
        for s, v in zip(dut.probes, r):
            yield s.eq(v)
        yield
    for _ in range(8):
        yield


@passive
def watch():
    while True:
        if (yield storage.armed) and (yield trigger.source.valid):
            stored.append((yield trigger.source.data))
            if (yield trigger.source.hit):
                hits.append(len(stored) - 1)
        yield


run_simulation(dut, [stimulus(), watch()], clocks={"sys": 10, "scope": 10})
packed = []
for r in rows:
    v = at = 0
    for x, (_, w) in zip(r, PROBES):
        v |= x << at
        at += w
    packed.append(v)
if not hits:
    sys.exit("It did not fire")
first = next(i for i in range(len(stored)) if stored[i : i + 40] == packed[:40])
print("fired at sample", hits[0] - first)
driver.data = DumpData(27)
driver.data.extend(stored[hits[0] - OFFSET : hits[0] - OFFSET + LENGTH])
driver.offset = OFFSET
driver.save(out)
