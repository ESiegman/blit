from amaranth import *
from amaranth.lib import wiring
from amaranth.lib.wiring import In, Out


class Counter(wiring.Component):
    def __init__(self, width):
        self.width = width
        super().__init__({
            "en": In(1),
            "count": Out(width),
        })

    def elaborate(self, platform):
        m = Module()
        value = Signal(self.width)
        with m.If(self.en):
            m.d.sync += value.eq(value + 1)
        m.d.comb += self.count.eq(value)
        return m


class Top(wiring.Component):
    led: Out(4)

    def elaborate(self, platform):
        m = Module()
        m.submodules.u_counter = counter = Counter(4)
        total = Signal(4)
        m.d.comb += [
            counter.en.eq(1),
            total.eq(counter.count),
            self.led.eq(total),
        ]
        return m


if __name__ == "__main__":
    from amaranth.back import verilog

    with open("top.v", "w") as f:
        f.write(verilog.convert(Top()))
