#include "bsp_board.h"
#include "bsp_led.h"
#include "bsp_battery.h"
#include "stm32f4xx_hal.h"

volatile uint32_t g_board_clock_hz;

void bsp_board_init(void)
{
    /* 时钟树由 CubeMX 管理，这里只读取配置结果。 */
    SystemCoreClockUpdate();
    g_board_clock_hz = SystemCoreClock;
    bsp_led_init();
    bsp_battery_init();
}

uint32_t bsp_board_millis(void)
{
    /* App 层通过本接口计时，不直接依赖 STM32 HAL 头文件。 */
    return HAL_GetTick();
}
