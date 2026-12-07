/*********************************************************************************************************************
 * 文件名称：bsp_led.h
 * 文件说明：BSP 心跳 LED 控制接口，向应用层提供初始化、设置亮灭和翻转状态的操作。
 * 适用工程：STM32F407 HAL 工程，LED 的 GPIO 配置由 CubeMX 维护。
 *
 * 功能说明：
 *   1. bsp_led_init 将 LED 设置为熄灭状态，可重复调用。
 *   2. bsp_led_set 使用 true / false 表示点亮 / 熄灭，驱动内部转换为对应的 GPIO 输出电平。
 *   3. bsp_led_toggle 翻转 LED 当前输出状态；闪烁周期由应用层安排。
 *
 * 依赖关系：
 *   接口实现在 bsp_led.c 中，通过 HAL_GPIO_WritePin 和 HAL_GPIO_TogglePin 控制 GPIO。
 *   board_pins.h 提供端口、引脚和亮灭电平，并映射 CubeMX 在 main.h 中生成的 LED_HEARTBEAT 标签。
 *   当前配置使用 PE3，高电平点亮、低电平熄灭，具体引脚与有效电平以 board_pins.h 为准。
 *
 * 使用方法：
 *   1. 在 CubeMX 中配置 LED GPIO，并依次完成 HAL_Init、SystemClock_Config、MX_GPIO_Init。
 *   2. 调用 bsp_led_init；若已调用 bsp_board_init，其中会完成 LED 初始化。
 *   3. 在主循环中调用 bsp_led_set(true)、bsp_led_set(false) 或 bsp_led_toggle 控制 LED。
 *
 * 注意事项：
 *   本模块只控制 LED 输出状态，GPIO 时钟、模式和初始电平由 MX_GPIO_Init 配置。
 *   当前约定仅主循环控制 LED；翻转操作包含读改写过程，不得与中断或其他任务并发操作同一 LED。
 *   模块内部不包含延时，心跳闪烁可由应用层结合 bsp_board_millis 实现非阻塞定时。
 *
 * 修改说明：
 *   调整引脚时更新 .ioc 和 board_pins.h 中的映射；调整 LED 接法时同步核对有效电平。
 *   应用层继续使用本文件提供的逻辑接口，驱动实现和引脚配置由 BSP 统一维护。
 *********************************************************************************************************************/

#ifndef BSP_LED_H
#define BSP_LED_H

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief 将心跳 LED 置为熄灭状态，可重复调用。
 * @pre 已完成 HAL_Init、SystemClock_Config 和 MX_GPIO_Init。
 * @note GPIO 配置归 CubeMX 所有；本接口只设置逻辑状态。仅主循环调用。
 * @return 无。
 */
void bsp_led_init(void);

/**
 * @brief 设置心跳 LED，调用者不需要关心有效电平。
 * @param on true 点亮，false 熄灭。
 * @pre 已完成 MX_GPIO_Init；仅主循环调用。
 * @return 无。
 */
void bsp_led_set(bool on);

/**
 * @brief 翻转心跳 LED 当前输出状态。
 * @pre 已完成 MX_GPIO_Init；仅主循环调用。
 * @note HAL 翻转含读改写过程，不得与 ISR 或其他任务并发控制同一 LED。
 * @return 无。
 */
void bsp_led_toggle(void);

#ifdef __cplusplus
}
#endif

#endif /* BSP_LED_H */
