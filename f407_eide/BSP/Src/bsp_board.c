/*
 * 文件说明：串联各 BSP 的启动步骤；外设寄存器配置已由 main 中的 MX_*_Init 完成。
 * 阅读入口：bsp_board_init 建立初始状态，App 随后通过各模块的 process 推进周期服务。
 * CAN、RS485 和 PWM 的初始化结果分别保留，便于某一模块失败时继续观察其他模块。
 */
#include "bsp_board.h"
#include "bsp_led.h"
#include "bsp_pwm.h"
#include "bsp_battery.h"
#include "bsp_can.h"
#include "bsp_ultrasonic.h"
#include "stm32f4xx_hal.h"

/* 供调试器观察；这些值只记录启动结果，不随运行中的恢复或故障自动刷新。 */
volatile uint32_t g_board_clock_hz;
volatile bsp_pwm_status_t g_pwm_init_status;
volatile bsp_can_status_t g_can_init_status;
volatile bsp_rs485_status_t g_rs485_init_status;

/** 建立灭灯、零脉宽、采样等待和总线接收状态；调用前提详见 bsp_board.h。 */
void bsp_board_init(void)
{
    /* 时钟树由 CubeMX 管理，这里只读取配置结果。 */
    SystemCoreClockUpdate();
    g_board_clock_hz = SystemCoreClock;
    bsp_led_init();
    /* CubeMX 已完成 TIM 初始化；仅启用零脉宽，设备配置和启动由应用显式完成。 */
    g_pwm_init_status = bsp_pwm_init();
    /* 电池只记录等待起点；CAN/RS485 各自保存结果，不因一路失败跳过其余初始化。 */
    bsp_battery_init();
    g_can_init_status = bsp_can_init();
    g_rs485_init_status = bsp_rs485_init();
    /* 只接收和建立停止状态；实际探头协议确认前禁止自动轮询。 */
    bsp_ultrasonic_init(HAL_GetTick());
}

/** 透传 HAL tick，不在 BSP 内维护第二套计数器；间隔计算由调用方处理回绕。 */
uint32_t bsp_board_millis(void)
{
    /* App 层通过本接口计时，不直接依赖 STM32 HAL 头文件。 */
    return HAL_GetTick();
}
