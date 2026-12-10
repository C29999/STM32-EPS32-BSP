#include "app_can_comm.h"
#include "bsp_board.h"
#include <stddef.h>
#include <string.h>

_Static_assert(BSP_CAN_BITRATE == CAN_PROTOCOL_BITRATE, "BSP/protocol bitrate mismatch");
volatile app_can_comm_stats_t g_app_can_comm;
volatile bsp_can_stats_t g_can_stats;
volatile can_link_stats_t g_can_link_stats;
volatile can_link_peer_t g_can_peers[CAN_NODE_COUNT];
static can_link_t s_link;
static uint32_t s_last_probe_ms;
static uint32_t s_last_observer_ms;
static can_message_t s_data[APP_CAN_DATA_CAPACITY];
static uint32_t s_head, s_tail, s_count;

/* common端口：转换为BSP帧并立即提交，默认标准数据帧；不等待硬件完成。 */
static bool send_frame(void *context, const can_protocol_frame_t *frame)
{
    (void)context;
    bsp_can_frame_t tx = {0};
    tx.id = frame->id;
    tx.dlc = frame->dlc;
    memcpy(tx.data, frame->data, frame->dlc);
    g_app_can_comm.last_tx_status = bsp_can_send(&tx);
    return g_app_can_comm.last_tx_status == BSP_CAN_OK;
}

/* 业务消息只入队，不在协议回调里执行电机/电源等有副作用操作。 */
static void on_data(void *context, const can_message_t *message)
{
    (void)context;
    ++g_app_can_comm.data_received;
    if (s_count == APP_CAN_DATA_CAPACITY) {
        ++g_app_can_comm.data_dropped;
        return;
    }
    s_data[s_head] = *message;
    s_head = (s_head + 1U) % APP_CAN_DATA_CAPACITY;
    ++s_count;
}

/* 将common状态复制给调试器；各观察量为主循环快照，不是跨线程原子视图。 */
static void update_observers(const bsp_can_stats_t *stats)
{
    g_can_link_stats = s_link.stats;
    for (uint32_t i = 0U; i < CAN_NODE_COUNT; ++i) g_can_peers[i] = s_link.peers[i];
    g_can_stats = *stats;
}

void app_can_comm_init(void)
{
    uint32_t now = bsp_board_millis();
    s_head = 0U; s_tail = 0U; s_count = 0U;
    s_last_probe_ms = now;
    s_last_observer_ms = now;
    g_app_can_comm = (app_can_comm_stats_t){0};
    g_app_can_comm.last_tx_status = BSP_CAN_NOT_READY;
    (void)can_link_init(&s_link, CAN_NODE_F407, now, send_frame, on_data, NULL);
    bsp_can_stats_t stats;
    (void)bsp_can_get_stats(&stats);
    update_observers(&stats);
}

void app_can_comm_process(void)
{
    bsp_can_process(); /* 清理等待超时的邮箱，避免无人ACK时长期占用全部发送资源。 */
    bsp_can_frame_t rx;
    for (uint32_t i = 0U; i < APP_CAN_RX_BUDGET; ++i) {
        if (bsp_can_receive(&rx) != BSP_CAN_OK) break;
        ++g_app_can_comm.rx_processed;
        if (rx.extended || rx.remote || rx.id > 0x7FFU || rx.dlc > 8U) {
            ++g_app_can_comm.rx_unsupported;
            continue;
        }
        can_protocol_frame_t frame = {.id=(uint16_t)rx.id, .dlc=rx.dlc};
        memcpy(frame.data, rx.data, rx.dlc);
        /* 传入当前本地处理时间；旧时间戳无法使过期PING重新成功。 */
        can_link_on_frame(&s_link, &frame, bsp_board_millis());
    }
    bsp_can_stats_t stats;
    (void)bsp_can_get_stats(&stats);
    uint8_t flags = (uint8_t)((stats.started ? 1U : 0U) | (stats.bus_off ? 2U : 0U) |
                             (stats.rx_dropped != 0U ? 4U : 0U));
    uint32_t now = bsp_board_millis();
    can_link_poll(&s_link, now, flags);
    if ((uint32_t)(now - s_last_probe_ms) >= APP_CAN_ESP32_PROBE_MS) {
        s_last_probe_ms = now;
        (void)can_link_ping(&s_link, CAN_NODE_ESP32, now);
    }
    if ((uint32_t)(now - s_last_observer_ms) >= APP_CAN_OBSERVER_INTERVAL_MS) {
        s_last_observer_ms = now;
        update_observers(&stats);
    }
}

can_link_result_t app_can_comm_send_data(uint8_t destination, const uint8_t *payload, uint8_t length)
{
    return can_link_send_data(&s_link, destination, payload, length);
}

can_link_result_t app_can_comm_ping(uint8_t destination)
{
    return can_link_ping(&s_link, destination, bsp_board_millis());
}

bool app_can_comm_receive(can_message_t *message)
{
    if (message == NULL || s_count == 0U) return false;
    *message = s_data[s_tail];
    s_tail = (s_tail + 1U) % APP_CAN_DATA_CAPACITY;
    --s_count;
    return true;
}
