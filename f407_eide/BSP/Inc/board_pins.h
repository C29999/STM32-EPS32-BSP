/*********************************************************************************************************************
 * 文件名称：board_pins.h
 * 文件说明：BSP 板级引脚配置，统一管理硬件引脚映射及器件的有效电平。
 * 适用工程：STM32 HAL 工程，配合 f407_bringup.ioc 由 CubeMX 维护底层 GPIO 配置。
 *
 * 功能说明：
 *   1. 将 CubeMX 在 main.h 中生成的引脚标签映射为 BSP 使用的 BOARD_LED_* 宏。
 *   2. 定义心跳 LED 的点亮、熄灭电平，供 bsp_led.c 将逻辑亮灭转换为 GPIO 电平。
 *   3. 本文件仅提供配置，不执行 GPIO 初始化；LED 的 GPIO 时钟、模式和初始电平由 MX_GPIO_Init 配置。
 *   4. 定义电池 ADC 引脚和前端电阻参数；PC0 模拟模式由 MX_ADC1_Init 内的 MSP 初始化配置。
 *   5. CAN1 引脚由 main.h 的 CAN_RX/CAN_TX 标签提供，PD0/PD1 AF9 由 MX_CAN1_Init 配置。
 *   6. USART3 的 PD8/TX、PD9/RX 由 MX_USART3_UART_Init 配置，PD10 控制 MAX3485 的 DE 与 /RE。
 *      先完成 GPIO/USART3 初始化再调用 bsp_rs485_init；五接口共享 A/B/GND，接口不提供探头电源。
 *
 *   7. PWM1～5 与 SERVO1～2 的引脚、定时器通道映射供 bsp_pwm 使用；先完成 MX_TIM1/3/9_Init。
 *      默认 CCR=0；设备确认、脉宽范围、超时和启停约定见 bsp_pwm.h。
 *
 * 硬件连接：
 *   心跳 LED 使用 PE3（LQFP100 第 2 脚），经 R642 接 D642 阳极，阴极接 GND，高电平点亮。
 *   原理图依据：prototype-check-20261205/schematic.json；上板前需核对实际装配是否一致。
 *   电池采样：BAT_ADC 接 PC0（LQFP100 第 15 脚）/ ADC1_IN10，BAT_SENSE_EN 由 U4 自动控制。
 *   分压链：R11+R10 -> BAT_DIV，R9 接地；U3 后经 R12+R13 到 PC0，R14 为 ADC 端下拉。
 *
 * 使用方法：
 *   1. 在 CubeMX 中将 LED 引脚配置为 GPIO 输出，用户标签设置为 LED_HEARTBEAT。
 *   2. 保存 f407_bringup.ioc 并生成代码，由 main.h 提供端口和引脚宏。
 *   3. BSP 驱动包含本文件，通过下方宏访问 LED；先调用 MX_GPIO_Init，再调用 bsp_led_init。
 *
 * 修改说明：
 *   调整物理引脚时修改 .ioc；调整用户标签时同步更新下方映射；调整 LED 接法时核对亮灭电平。
 *   本文件属于用户维护的 BSP 配置，底层 GPIO 初始化参数统一在 CubeMX 中维护。
 *********************************************************************************************************************/

#ifndef BOARD_PINS_H
#define BOARD_PINS_H

#include "main.h"

#define BOARD_LED_GPIO_PORT LED_HEARTBEAT_GPIO_Port /* 心跳 LED 的 GPIO 端口，使用 CubeMX 标签，当前为 GPIOE。 */
#define BOARD_LED_GPIO_PIN  LED_HEARTBEAT_Pin       /* 心跳 LED 的 GPIO 引脚，使用 CubeMX 标签，当前为 PE3。 */
#define BOARD_LED_ON_STATE  GPIO_PIN_SET           /* 心跳 LED 点亮时的输出电平：高电平。 */
#define BOARD_LED_OFF_STATE GPIO_PIN_RESET         /* 心跳 LED 熄灭时的输出电平：低电平。 */

/* 方向脚与有效电平集中管理；GPIO 的上电初始低电平由 .ioc 维护。 */
#define BOARD_RS485_DE_GPIO_PORT USONIC_DE_GPIO_Port
#define BOARD_RS485_DE_GPIO_PIN  USONIC_DE_Pin
#define BOARD_RS485_TX_STATE GPIO_PIN_SET   /* DE=1、/RE=1：发送，关闭本机接收。 */
#define BOARD_RS485_RX_STATE GPIO_PIN_RESET /* DE=0、/RE=0：释放总线并接收。 */

#define BOARD_BATTERY_GPIO_PORT BAT_ADC_GPIO_Port /* 电池 ADC 端口，CubeMX 标签对应 GPIOC。 */
#define BOARD_BATTERY_GPIO_PIN  BAT_ADC_Pin       /* 电池 ADC 引脚，CubeMX 标签对应 PC0。 */

/* 打样前网表的标称电阻值；计入 ADC 端负载，忽略 TMUX1511 小量导通电阻，实板需标定。 */
#define BOARD_BATTERY_R_TOP_OHM    136200U /* R11 + R10：68.1k + 68.1k。 */
#define BOARD_BATTERY_R_BOTTOM_OHM  10000U /* R9：BAT_DIV 至 GND 的下臂电阻。 */
#define BOARD_BATTERY_R_SERIES_OHM   1000U /* R12 + R13：模拟开关之后的 1k + 0 欧。 */
#define BOARD_BATTERY_R_LOAD_OHM   100000U /* R14：BAT_ADC 至 GND，必须计入换算。 */


/* PWM1～5 对应推进器，SERVO1～2 对应舵机。模式/极性/频率由 .ioc 维护：高有效 PWM1。
 * 使用 TIMER/CHANNEL 宏的实现需包含 tim.h；这里不初始化、不改写 GPIO。 */
#define BOARD_PWM1_GPIO_PORT PWM1_GPIO_Port
#define BOARD_PWM1_GPIO_PIN  PWM1_Pin
#define BOARD_PWM1_TIMER     (&htim1)
#define BOARD_PWM1_CHANNEL   TIM_CHANNEL_1
#define BOARD_PWM2_GPIO_PORT PWM2_GPIO_Port
#define BOARD_PWM2_GPIO_PIN  PWM2_Pin
#define BOARD_PWM2_TIMER     (&htim1)
#define BOARD_PWM2_CHANNEL   TIM_CHANNEL_2
#define BOARD_PWM3_GPIO_PORT PWM3_GPIO_Port
#define BOARD_PWM3_GPIO_PIN  PWM3_Pin
#define BOARD_PWM3_TIMER     (&htim1)
#define BOARD_PWM3_CHANNEL   TIM_CHANNEL_3
#define BOARD_PWM4_GPIO_PORT PWM4_GPIO_Port
#define BOARD_PWM4_GPIO_PIN  PWM4_Pin
#define BOARD_PWM4_TIMER     (&htim1)
#define BOARD_PWM4_CHANNEL   TIM_CHANNEL_4
#define BOARD_PWM5_GPIO_PORT PWM5_GPIO_Port
#define BOARD_PWM5_GPIO_PIN  PWM5_Pin
#define BOARD_PWM5_TIMER     (&htim9)
#define BOARD_PWM5_CHANNEL   TIM_CHANNEL_1
#define BOARD_SERVO1_GPIO_PORT SERVO1_GPIO_Port
#define BOARD_SERVO1_GPIO_PIN  SERVO1_Pin
#define BOARD_SERVO1_TIMER     (&htim3)
#define BOARD_SERVO1_CHANNEL   TIM_CHANNEL_1
#define BOARD_SERVO2_GPIO_PORT SERVO2_GPIO_Port
#define BOARD_SERVO2_GPIO_PIN  SERVO2_Pin
#define BOARD_SERVO2_TIMER     (&htim3)
#define BOARD_SERVO2_CHANNEL   TIM_CHANNEL_2

#endif /* BOARD_PINS_H */
