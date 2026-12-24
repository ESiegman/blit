/* A pin as Zephyr's STM32F1 pinctrl writes it. */
#define ACME_PORT(port) (((port) - 'A') << 6)
#define ACME_ALTERNATE 0x0
#define ACME_INPUT 0x1
#define STM32F1_PINMUX(port, line, mode) (ACME_PORT(port) | ((line) << 2) | (mode))
