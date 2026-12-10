#ifndef APP_BRINGUP_H
#define APP_BRINGUP_H

#include <stdint.h>
#include "bsp_battery.h"

#ifdef __cplusplus
extern "C" {
#endif

/** LED 每 500 ms 翻转一次，完整亮灭周期约 1 s。 */
#define APP_HEARTBEAT_INTERVAL_MS 500U

/** 每 1000ms 尝试采集一组电池电压；调度不补采历史周期。 */
#define APP_BATTERY_INTERVAL_MS 1000U

/** 调试观察值：翻转次数，单位不是秒；32 位无符号计数自然回绕。 */
extern volatile uint32_t g_heartbeat_count;

/** 调试观察值：最近一组已结束的读取状态；仅 OK 表示该次尝试成功。 */
extern volatile bsp_battery_status_t g_battery_status;
/** 最近一组成功数据；失败时保留旧值，需结合 status、sample_ms 和 sample_count 判断有效性。 */
extern volatile bsp_battery_sample_t g_battery_sample;
/** 最近一组成功数据的完成时间，HAL 毫秒 tick；允许自然回绕。 */
extern volatile uint32_t g_battery_sample_ms;
/** 成功采样组数，允许自然回绕；初始化后为 0。 */
extern volatile uint32_t g_battery_sample_count;

/**
 * @brief 关闭LED，清零心跳、电池与CAN联调观察数据，并建立各周期起点。
 * @pre bsp_board_init 已完成，HAL 毫秒时基正在运行。
 * @note 可在主循环重复调用以重新开始计时；第一次翻转在 500 ms 后。
 * @return 无。
 */
void app_bringup_init(void);

/**
 * @brief 执行一次bring-up：处理CAN和超声波状态机，到期时翻转LED或采集电池电压。
 * @pre app_bringup_init 已执行；仅主循环调用，不允许并发。
 * @note 主循环应频繁调用。延迟超过周期时只翻转一次，从当前时刻重计，
 *       不补闪。无符号差可跨 tick 回绕，两次调用间隔必须小于 2^31 ms。
 *       本 App 不自动启动超声波轮询；启用条件见 bsp_ultrasonic.h。
 *       每轮维护 PWM 命令超时；不自动配置或启动推进器/舵机，不以电脑心跳刷新控制期限。
 *       电池每轮最多读取一个原始值，16 次成功后发布均值，单次轮询超时参数为 5ms；心跳调度不使用阻塞延时。
 *       CAN接收中断在电池采样期间继续缓存；软件队列有限，满载能力需上板验证。
 * @return 无。执行期间不调用 HAL_Delay，不允许在 ISR 中调用。
 */
void app_bringup_process(void);

#ifdef __cplusplus
}
#endif

#endif /* APP_BRINGUP_H */
