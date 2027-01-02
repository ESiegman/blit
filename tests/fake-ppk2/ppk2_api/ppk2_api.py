"""A stand-in for IRNAS's ppk2-api (power.py's): a PPK2 that is not there,
with the same calls blit's helper makes. Its current is 1000 uA, and 5000
uA for the first 10 ms of every 100 ms, while D0 is high; what it is asked
is written to FAKE_PPK2_LOG. FAKE_PPK2_HIGH: the current while D0 is high,
in uA, if not 5000. FAKE_PPK2_NONE: no PPK2 is plugged in.
FAKE_PPK2_FAILS: "start", "stop" or both: that call fails, as with the PPK2
pulled out."""

import os
import time


def _log(words):
    p = os.environ.get("FAKE_PPK2_LOG")
    if p:
        with open(p, "a") as f:
            f.write(words + "\n")
    if words in os.environ.get("FAKE_PPK2_FAILS", "").split():
        raise OSError(5, "Input/output error (%s)" % words)


class PPK2_API:
    def __init__(self, port, **kwargs):
        self.port = port
        self.t0 = None
        self.n = 0  # samples given
        _log("open " + port)

    @staticmethod
    def list_devices():
        return [] if os.environ.get("FAKE_PPK2_NONE") else ["/dev/fakeppk2"]

    def get_modifiers(self):
        _log("modifiers")

    def use_ampere_meter(self):
        _log("ampere meter")

    def use_source_meter(self):
        _log("source meter")

    def set_source_voltage(self, mV):
        _log("voltage %d" % mV)

    def toggle_DUT_power(self, state):
        _log("DUT power " + state)

    def start_measuring(self):
        self.t0 = time.monotonic()
        _log("start")

    def stop_measuring(self):
        _log("stop")

    def get_data(self):
        # (As many samples as 100 kHz has made since the start: 4 bytes each.)
        if self.t0 is None:
            return b""
        due = int((time.monotonic() - self.t0) * 100000)
        k = min(due - self.n, 20000)
        if k <= 0:
            return b""
        start = self.n
        self.n += k
        return start.to_bytes(8, "little") + k.to_bytes(8, "little")

    def get_samples(self, buf):
        start, k = int.from_bytes(buf[:8], "little"), int.from_bytes(buf[8:16], "little")
        high = float(os.environ.get("FAKE_PPK2_HIGH", "5000"))
        samples, bits = [], []
        for i in range(start, start + k):
            on = i % 10000 < 1000
            samples.append(high if on else 1000.0)
            bits.append(1 if on else 0)
        return samples, bits
