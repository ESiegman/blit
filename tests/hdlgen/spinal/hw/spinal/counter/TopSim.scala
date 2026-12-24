package counter

import spinal.core._
import spinal.core.sim._

object TopSim extends App {
  SimConfig.withVcdWave.compile(Top()).doSim { dut =>
    dut.clockDomain.forkStimulus(period = 10)
    dut.clockDomain.waitSampling(12)
    assert(dut.io.led.toInt == 11, "led is wrong")
  }
}
