//! The PWM's registers, for the firmware's Rust.
use volatile_register::{RO, RW, WO};

const PWM_DUTY_OFFSET: usize = 0x08;
const PWM_CTRL_DIV_MASK: u32 = 0xff << 8;

#[repr(C)]
pub struct Pwm {
    pub ctrl: RW<u32>,
    pub period: RW<u32>,
    pub duty: RW<u32>,
    pub count: RO<u32>,
    pub status: RW<u32>,
    pub irq_set: RW<u32>,
    pub trigger: WO<u32>,
    pub periods: RO<u32>,
    pub id: RO<u32>,
}
