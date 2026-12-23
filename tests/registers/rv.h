// The board's registers as RISC-V vendors' headers have them
// (tests/drive/registers.py): offsets from a base, a macro that takes one.
typedef unsigned int u32;
#define REG32(address) (*(volatile u32*)(address))

#define GPIO_CTRL_ADDR 0x10012000UL
#define GPIO_REG(offset) REG32(GPIO_CTRL_ADDR + (offset))
#define GPIO_OUTPUT_EN 0x08
#define GPIO_OUTPUT_VAL 0x0C

#define RCU 0x80002000UL
#define RCU_RSTSCK REG32(RCU + 0x24U)
#define RCU_RSTSCK_SWRSTF (1u << 28)
