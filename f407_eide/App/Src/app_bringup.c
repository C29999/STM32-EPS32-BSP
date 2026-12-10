#include "app_bringup.h"
#include "bsp_board.h"
#include "bsp_led.h"
#include "app_can_comm.h"
#include "bsp_ultrasonic.h"
#include "bsp_pwm.h"

volatile uint32_t g_heartbeat_count;
volatile bsp_battery_status_t g_battery_status;
volatile bsp_battery_sample_t g_battery_sample;
volatile uint32_t g_battery_sample_ms;
volatile uint32_t g_battery_sample_count;
static uint32_t s_last_heartbeat_ms;
static uint32_t s_last_battery_ms;
static uint32_t s_battery_sum;
static unsigned s_battery_count;

void app_bringup_init(void)
{
    bsp_led_set(false);
    g_heartbeat_count = 0U;
    s_last_heartbeat_ms = bsp_board_millis();
    s_last_battery_ms = s_last_heartbeat_ms;
    s_battery_sum = 0U;
    s_battery_count = 0U;
    g_battery_status = BSP_BATTERY_NOT_READY;
    g_battery_sample = (bsp_battery_sample_t){0};
    g_battery_sample_ms = 0U;
    g_battery_sample_count = 0U;
    app_can_comm_init();
}

/* 一轮最多执行一次 ADC 转换。组内任一点失败时丢弃部分和。 */
static void process_battery(uint32_t now)
{
    if (s_battery_count == 0U) {
        if ((uint32_t)(now - s_last_battery_ms) < APP_BATTERY_INTERVAL_MS) {
            return;
        }
        s_last_battery_ms = now;
        s_battery_sum = 0U;
    }

    uint16_t raw;
    bsp_battery_status_t status = bsp_battery_read_raw(&raw);
    if (status == BSP_BATTERY_OK) {
        s_battery_sum += raw;
        if (++s_battery_count < BSP_BATTERY_AVERAGE_COUNT) {
            return;
        }
        raw = (uint16_t)((s_battery_sum + BSP_BATTERY_AVERAGE_COUNT / 2U) / BSP_BATTERY_AVERAGE_COUNT);
        bsp_battery_sample_t sample;
        status = bsp_battery_convert_raw(raw, BSP_BATTERY_DEFAULT_REFERENCE_MV, &sample);
        if (status == BSP_BATTERY_OK) {
            g_battery_sample = sample;
            g_battery_sample_ms = bsp_board_millis();
            ++g_battery_sample_count;
        }
    }
    g_battery_status = status;
    s_battery_count = 0U;
}

void app_bringup_process(void)
{
    const uint32_t now = bsp_board_millis();
    /* 在可能有限阻塞的电池采样之前服务输出超时；不自动启用执行器。 */
    bsp_pwm_process();
    /* 优先消费CAN队列；电池采样期间CAN中断仍能继续缓存。 */
    app_can_comm_process();
    /* 默认仅维护接收与恢复；确认协议并显式 start 后才进行轮询。 */
    bsp_ultrasonic_process(bsp_board_millis());

    /* 用时间差判断到期，避免 now >= deadline 在计数回绕时失效。 */
    if ((uint32_t)(now - s_last_heartbeat_ms) >= APP_HEARTBEAT_INTERVAL_MS) {
        s_last_heartbeat_ms = now;
        bsp_led_toggle();
        ++g_heartbeat_count;
    }

    process_battery(now);
}
