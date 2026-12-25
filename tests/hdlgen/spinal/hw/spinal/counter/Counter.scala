package counter

import spinal.core._
import spinal.lib._

case class Counter(width: Int) extends Component {
  val io = new Bundle {
    val en = in Bool()
    val count = out UInt (width bits)
  }

  val value = Reg(UInt(width bits)) init 0
  when(io.en) {
    value := value + 1
  }
  io.count := value
}

case class Top() extends Component {
  val io = new Bundle {
    val led = out UInt (4 bits)
  }

  val uCounter = Counter(4)
  uCounter.io.en := True
  val total = CombInit(uCounter.io.count)
  io.led := total
}

object TopVerilog extends App {
  SpinalConfig(targetDirectory = "hw/gen", genLineComments = true).generateVerilog(Top())
}
