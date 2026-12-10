/*********************************************************************************************************************
 * 文件名称：bsp_board.h
 * 文件说明：BSP 板级初始化与毫秒计时接口，为应用层提供统一的基础板级服务。
 * 适用工程：STM32F407 HAL 工程，配合 CubeMX 管理系统时钟、GPIO 与 HAL 时基配置。
 *
 * 功能说明：
 *   1. bsp_board_init 刷新 SystemCoreClock，将结果保存到 g_board_clock_hz，并初始化 LED 为熄灭状态。
 *   2. bsp_board_millis 封装 HAL_GetTick，为应用层的非阻塞轮询提供毫秒计数。
 *   3. g_board_clock_hz 供调试器观察当前计算得到的内核时钟频率，单位为 Hz。
 *   4. 初始化电池采样的软件状态并开始等待窗口；不在初始化中阻塞读取。
 *   5. 启动 CAN1 BSP，结果保存在 g_can_init_status；失败时继续保留LED和其他调试观察功能。
 *   6. 初始化 RS485 接收并记录 g_rs485_init_status，建立默认禁发的五路超声波管理器。
 *
 *   7. 校验并初始化七路 PWM 为无脉冲、未配置状态，记录 g_pwm_init_status。
 *
 * 依赖关系：
 *   接口实现在 bsp_board.c 中，依赖 STM32 HAL、CMSIS、LED、PWM、电池、CAN、RS485 和超声波 BSP。
 *   HAL_Init、SystemClock_Config、MX_GPIO_Init、MX_ADC1_Init、MX_CAN1_Init、MX_USART3_UART_Init
 *   以及 MX_TIM1/3/9_Init 由 CubeMX 启动流程调用，BSP 不重复配置这些外设。
 *
 * 使用方法：
 *   1. 在 main 中先完成 HAL、时钟、GPIO、ADC1、CAN1、USART3、TIM1/3/9 的 CubeMX 初始化，再调用 bsp_board_init。
 *   2. 应用层包含本文件，通过 bsp_board_millis 获取时间，以无符号减法计算经过的毫秒数。
 *   3. 调试时观察 g_board_clock_hz；该值依据寄存器和标称振荡器频率计算，不代表实测结果。
 *
 * 注意事项：
 *   本模块约定 HAL 保持默认 1 ms tick，SysTick_Handler 持续调用 HAL_IncTick。
 *   毫秒计数为 32 位无符号数，会发生回绕；暂停时基或关闭中断期间不能依赖其正常推进。
 *   bsp_board_init 仅完成当前已接入的板级软件初始化，不代表全部硬件已通过自检。
 *
 * 修改说明：
 *   时钟和 GPIO 参数在 .ioc 中修改后重新生成；新增板级外设时在 bsp_board.c 中明确初始化依赖。
 *   CubeMX 生成文件中的 BSP 调用放在 USER CODE 区域，本文件由用户维护。
 *********************************************************************************************************************/

#ifndef BSP_BOARD_H
#define BSP_BOARD_H

#include <stdint.h>
#include "bsp_can.h"
#include "bsp_pwm.h"
#include "bsp_rs485.h"

#ifdef __cplusplus
extern "C" {
#endif

/** 调试观察值：依据寄存器和标称振荡器频率计算，单位 Hz，并非实测频率。 */
extern volatile uint32_t g_board_clock_hz;
/** PWM 参数校验与零脉宽启动结果；不代表电调/舵机波形已实测。 */
extern volatile bsp_pwm_status_t g_pwm_init_status;
/** CAN BSP 初始化结果；失败时保留其他bring-up观察功能，需复位并排查。 */
extern volatile bsp_can_status_t g_can_init_status;
/** RS485 初次开启接收的结果；失败后由超声波 process 驱动恢复，当前状态见 get_stats。 */
extern volatile bsp_rs485_status_t g_rs485_init_status;

/**
 * @brief 刷新时钟、关闭 LED、初始化零脉宽 PWM、电池/CAN/RS485 和默认停止的超声波管理器。
 * @pre HAL、时钟、GPIO、ADC1、CAN1、USART3、TIM1/3/9 的 CubeMX 初始化已完成。
 * @note 仅 main 初始化阶段调用，不允许 ISR 或并发调用；不等待探头、不发送超声波请求。
 *       不把本接口作为统一重启服务：重复调用会重置电池等待及 RS485/超声波状态，
 *       而已成功启动的 CAN/PWM 保留原状态。运行中恢复须遵循各模块自己的接口约定。
 * @return 无。
 */
void bsp_board_init(void);

/**
 * @brief 读取 HAL 启动以来的毫秒计数，不阻塞。
 * @pre HAL 时基已经初始化，SysTick_Handler 持续调用 HAL_IncTick。
 * @return 32 位无符号毫秒数，约 49.7 天回绕。
 * @note 使用无符号减法比较间隔；关闭中断、暂停时基会停止计数。
 *       本接口约定 HAL 保持默认 1 ms tick，不支持运行中更改 tick 频率。
 */
uint32_t bsp_board_millis(void);

#ifdef __cplusplus
}
#endif

#endif /* BSP_BOARD_H */
