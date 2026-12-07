/* USB-CAN 联调协议；所有测试 ID 和周期集中在 app_can_test.h。 */
#include "app_can_test.h"
#include "bsp_board.h"

volatile app_can_test_stats_t g_app_can_test;
volatile bsp_can_stats_t g_can_stats;
#if APP_CAN_TEST_ENABLED
static uint32_t s_last_status_ms;
static uint16_t s_status_sequence;

/* 编码周期状态：逐字节打包，避免结构体填充和主机字节序影响协议。 */
static void send_status(uint32_t now, const bsp_can_stats_t *stats)
{
    bsp_can_frame_t frame = {0};
    frame.id = APP_CAN_STATUS_ID;
    frame.dlc = 8U;
    frame.data[0] = 1U;
    frame.data[1] = (uint8_t)((stats->started ? 1U : 0U) |
                            (stats->bus_off ? 2U : 0U) | (stats->rx_dropped != 0U ? 4U : 0U));
    frame.data[2] = (uint8_t)s_status_sequence;
    frame.data[3] = (uint8_t)(s_status_sequence >> 8U);
    for (uint32_t i = 0U; i < 4U; ++i) {
        frame.data[4U + i] = (uint8_t)(now >> (8U * i));
    }
    ++s_status_sequence; /* 每次尝试都递增，电脑端可观察提交失败或总线丢失造成的序号间隙。 */
    g_app_can_test.last_send_status = bsp_can_send(&frame);
    if (g_app_can_test.last_send_status == BSP_CAN_OK) {
        ++g_app_can_test.status_submitted;
    } else {
        ++g_app_can_test.status_rejected;
    }
}
#endif

void app_can_test_init(void)
{
    g_app_can_test = (app_can_test_stats_t){0};
    g_app_can_test.last_send_status = BSP_CAN_NOT_READY;
    g_can_stats = (bsp_can_stats_t){0};
#if APP_CAN_TEST_ENABLED
    s_last_status_ms = bsp_board_millis();
    s_status_sequence = 0U;
#endif
}

void app_can_test_process(void)
{
    bsp_can_stats_t stats;
#if APP_CAN_TEST_ENABLED
    bsp_can_frame_t frame;
    for (uint32_t i = 0U; i < APP_CAN_RX_BUDGET; ++i) {
        if (bsp_can_receive(&frame) != BSP_CAN_OK) {
            break;
        }
        ++g_app_can_test.rx_processed;
        if (frame.extended || frame.remote || frame.id != APP_CAN_REQUEST_ID) {
            ++g_app_can_test.rx_ignored;
            continue;
        }
        frame.id = APP_CAN_REPLY_ID;
        g_app_can_test.last_send_status = bsp_can_send(&frame);
        if (g_app_can_test.last_send_status == BSP_CAN_OK) {
            ++g_app_can_test.echo_submitted;
        } else {
            ++g_app_can_test.echo_rejected;
        }
    }
    (void)bsp_can_get_stats(&stats);
    uint32_t now = bsp_board_millis();
    if ((uint32_t)(now - s_last_status_ms) >= APP_CAN_STATUS_INTERVAL_MS) {
        s_last_status_ms = now;
        send_status(now, &stats);
    }
#endif
    (void)bsp_can_get_stats(&stats);
    g_can_stats = stats;
}
