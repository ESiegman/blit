#include "main.h"

void blink(void) {
    HAL_GPIO_TogglePin(LED_GPIO_Port, LED_Pin);
    if (HAL_GPIO_ReadPin(GPIOA, GPIO_PIN_5)) HAL_Delay(100);
}
