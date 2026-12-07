#include "bsp_led.h"
#include "board_pins.h"

void bsp_led_init(void)
{
    /* GPIO 时钟、模式与初始电平已由 MX_GPIO_Init 配置。 */
    bsp_led_set(false);
}

void bsp_led_set(bool on)
{
    /* 在这一层完成逻辑亮灭与板级有效电平之间的转换。 */
    HAL_GPIO_WritePin(BOARD_LED_GPIO_PORT, BOARD_LED_GPIO_PIN,
                      on ? BOARD_LED_ON_STATE : BOARD_LED_OFF_STATE);
}

void bsp_led_toggle(void)
{
    /* 单一调用上下文约束见头文件。 */
    HAL_GPIO_TogglePin(BOARD_LED_GPIO_PORT, BOARD_LED_GPIO_PIN);
}
