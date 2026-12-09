/*
 * 文件说明：把逻辑亮灭转换成板级 GPIO 电平；引脚与极性集中在 board_pins.h。
 * 本模块不保存 LED 状态副本、不安排闪烁周期，心跳调度由 App 负责。
 */
#include "bsp_led.h"
#include "board_pins.h"

/** 仅写入灭灯电平；可重复调用，不重新配置 GPIO。 */
void bsp_led_init(void)
{
    /* GPIO 时钟、模式与初始电平已由 MX_GPIO_Init 配置。 */
    bsp_led_set(false);
}

/** 按逻辑状态输出，避免应用层依赖 LED 是高电平还是低电平点亮。 */
void bsp_led_set(bool on)
{
    /* 在这一层完成逻辑亮灭与板级有效电平之间的转换。 */
    HAL_GPIO_WritePin(BOARD_LED_GPIO_PORT, BOARD_LED_GPIO_PIN,
                      on ? BOARD_LED_ON_STATE : BOARD_LED_OFF_STATE);
}

/** 根据 GPIO 当前输出翻转；调用方需保证没有其他上下文同时修改该引脚。 */
void bsp_led_toggle(void)
{
    /* 单一调用上下文约束见头文件。 */
    HAL_GPIO_TogglePin(BOARD_LED_GPIO_PORT, BOARD_LED_GPIO_PIN);
}
