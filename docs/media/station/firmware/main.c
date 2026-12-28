// The sensor board, a Nucleo-H743ZI: a sample a second, sent over USART3.
#include "stm32h7xx.h"
#include "stm32h7xx_hal.h"

#include <stdio.h>

extern ADC_HandleTypeDef hadc1;
extern UART_HandleTypeDef huart3;

static float celsius(uint32_t raw) { return raw * 330.0f / 65535.0f - 50.0f; }

int main(void)
{
    HAL_Init();
    char line[48];
    for (;;) {
        HAL_ADC_Start(&hadc1);
        HAL_ADC_PollForConversion(&hadc1, 10);
        const int n = snprintf(line, sizeof line, "temp:%.1f\r\n", celsius(HAL_ADC_GetValue(&hadc1)));
        HAL_UART_Transmit(&huart3, (uint8_t *)line, n, 100);
        HAL_Delay(1000);
    }
}
