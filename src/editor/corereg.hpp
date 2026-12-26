#pragma once
// A board's core, decoded (milestone 18): its status registers as the
// debugger names them (xPSR, CONTROL, PRIMASK, BASEPRI, FAULTMASK; RISC-V's
// mstatus and mcause) put into words, and the Cortex-M core's own
// peripherals (SCB, SysTick, NVIC, MPU) at the architecture's fixed
// addresses, as a "Core" group of the Peripherals tab, which needs no
// vendor SVD: NVIC's interrupts named from the chip's SVD where there is one.
// Knows no window and no debugger.
#include <string>
#include <string_view>

#include "common.hpp"

namespace blit {

struct Svd;

// A register's value in words, "" for one not known: "xpsr" 0x21000003
// is "nzCvq T · HardFault (3)". Names as the debugger gives them, in any case.
std::string core_reg_words(std::string_view name, u64 value);

// The kind of Cortex-M the SVD's <cpu> names (CM0, CM0PLUS, CM3, CM4,
// CM7, CM23, CM33, CM55, CM85, ...): its architecture, 6, 7 or 8 (8 for
// v8-M and v8.1-M); 7 where it names none.
int core_cm_arch(std::string_view cpu);

// Whether that <cpu> is a Cortex-M ("CM4", "ARMV8MML", "SC300").
bool core_is_cm(std::string_view cpu);

// The Cortex-M core's peripherals added to an SVD (a chip's, or an empty
// one), group "Core": SCB, SysTick, NVIC and MPU for the architecture its
// <cpu> says, NVIC's lines named from its interrupts, their priorities as
// wide as its nvicPrioBits. A chip's own NVIC gives way to this one (it
// names no interrupts); its SCB, SysTick and MPU, where it has them, stay.
void core_peripherals(Svd* svd);

}  // namespace blit
