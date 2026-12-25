from amaranth.sim import Simulator

from counter import Top

dut = Top()


async def bench(ctx):
    for _ in range(20):
        await ctx.tick()


sim = Simulator(dut)
sim.add_clock(1e-6)
sim.add_testbench(bench)
with sim.write_vcd("counter.vcd", "counter.gtkw"):
    sim.run()
