/* 验证实际F407适配层与common联动，BSP替身只负责输入输出和时间。 */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "app_can_comm.h"

static uint32_t tick;
static bsp_can_frame_t input[64], output[128];
static unsigned stats_reads;
static unsigned read_head, read_tail, writes;
static bsp_can_status_t send_result;
static bsp_can_stats_t snapshot;
void bsp_can_process(void) {}
uint32_t bsp_board_millis(void) { return tick; }
bsp_can_status_t bsp_can_get_stats(bsp_can_stats_t *stats) { ++stats_reads; *stats = snapshot; return BSP_CAN_OK; }
bsp_can_status_t bsp_can_receive(bsp_can_frame_t *frame)
{
    if (read_head == read_tail) return BSP_CAN_EMPTY;
    *frame = input[read_tail++]; return BSP_CAN_OK;
}
bsp_can_status_t bsp_can_send(const bsp_can_frame_t *frame)
{
    assert(writes < 128U); output[writes++] = *frame; return send_result;
}

static void begin_at(uint32_t now)
{
    stats_reads = 0U;
    tick = now; read_head = read_tail = writes = 0U;
    send_result = BSP_CAN_OK; snapshot = (bsp_can_stats_t){.started=true};
    app_can_comm_init();
    assert(g_app_can_comm.last_tx_status == BSP_CAN_NOT_READY && g_can_stats.started);
}

static void enqueue(const can_message_t *message)
{
    can_protocol_frame_t frame;
    assert(read_head < 64U && can_protocol_encode(message, &frame));
    input[read_head] = (bsp_can_frame_t){.id=frame.id,.dlc=frame.dlc};
    memcpy(input[read_head++].data, frame.data, 8U);
}

static void test_routing(void)
{
    begin_at(0U);
    can_message_t request = {.type=CAN_MSG_PING,.source=CAN_NODE_HOST,.destination=CAN_NODE_F407,
                            .sequence=0x42U,.length=4U,.payload={0x11U,0x22U,0x33U,0x44U}};
    enqueue(&request);
    request.source = CAN_NODE_ESP32; enqueue(&request);
    request.source = CAN_NODE_HOST; request.destination = CAN_NODE_ESP32; enqueue(&request);
    input[read_head++] = (bsp_can_frame_t){.id=0x701U,.dlc=8U};
    input[read_head] = input[0]; input[read_head++].extended = true;
    input[read_head] = input[0]; input[read_head++].remote = true;
    app_can_comm_process();
    assert(writes == 2U && output[0].id == 0x313U && output[1].id == 0x312U);
    assert(output[0].dlc == 6U && !output[0].extended && !output[0].remote);
    const uint8_t expected[] = {1U,0x42U,0x11U,0x22U,0x33U,0x44U};
    assert(memcmp(output[0].data, expected, 6U) == 0);
    assert(g_app_can_comm.rx_processed == 6U && g_app_can_comm.rx_unsupported == 2U);
    assert(stats_reads == 2U && g_can_link_stats.rx_ignored == 0U);
    tick = APP_CAN_OBSERVER_INTERVAL_MS;
    app_can_comm_process();
    assert(stats_reads == 3U);
    assert(g_can_link_stats.rx_ignored == 1U && g_can_link_stats.rx_invalid == 1U);
    app_can_comm_process(); assert(writes == 2U);
}

static void test_independent_schedule(void)
{
    begin_at(0U);
    tick = 999U; app_can_comm_process(); assert(writes == 0U);
    tick = 1000U; app_can_comm_process();
    const uint8_t heartbeat[] = {1U,0U,1U,0U,0xE8U,3U,0U,0U};
    assert(writes == 1U && output[0].id == 0x610U && output[0].dlc == 8U);
    assert(memcmp(output[0].data, heartbeat, 8U) == 0);
    tick = 2000U; app_can_comm_process();
    assert(writes == 3U && output[2].id == 0x212U && output[2].dlc == 6U);
    assert(!g_can_peers[CAN_NODE_HOST].seen && g_can_peers[CAN_NODE_ESP32].ping_state == CAN_PING_WAITING);
    can_protocol_frame_t raw = {.id=(uint16_t)output[2].id,.dlc=output[2].dlc};
    memcpy(raw.data, output[2].data, 8U);
    can_message_t reply; assert(can_protocol_decode(&raw, &reply));
    reply.type = CAN_MSG_PONG; reply.source = CAN_NODE_ESP32; reply.destination = CAN_NODE_F407;
    enqueue(&reply); tick = 2001U; app_can_comm_process();
    assert(g_can_peers[CAN_NODE_ESP32].ping_state == CAN_PING_WAITING);
    tick = 2100U; app_can_comm_process();
    assert(g_can_peers[CAN_NODE_ESP32].online && g_can_peers[CAN_NODE_ESP32].ping_state == CAN_PING_REPLIED);
    assert(!g_can_peers[CAN_NODE_HOST].online);
    begin_at(UINT32_MAX - 500U);
    tick = 498U; app_can_comm_process(); assert(writes == 0U);
    tick = 499U; app_can_comm_process(); assert(writes == 1U && output[0].id == 0x610U);
    tick = 1499U; app_can_comm_process(); assert(writes == 3U && output[2].id == 0x212U);
}

static void test_data_queue_and_budget(void)
{
    begin_at(0U);
    can_message_t message = {.type=CAN_MSG_DATA,.source=CAN_NODE_ESP32,.destination=CAN_NODE_F407,.length=1U};
    for (uint8_t i = 0U; i < 20U; ++i) { message.payload[0] = i; enqueue(&message); }
    app_can_comm_process();
    assert(read_tail == APP_CAN_RX_BUDGET && writes == 0U);
    assert(g_app_can_comm.data_received == 16U && g_app_can_comm.data_dropped == 8U);
    for (uint8_t i = 0U; i < APP_CAN_DATA_CAPACITY; ++i) {
        assert(app_can_comm_receive(&message) && message.payload[0] == i && message.source == CAN_NODE_ESP32);
    }
    can_message_t saved = message;
    assert(!app_can_comm_receive(&message) && memcmp(&saved, &message, sizeof(message)) == 0);
    assert(!app_can_comm_receive(NULL));
    app_can_comm_process();
    for (uint8_t i = 16U; i < 20U; ++i) assert(app_can_comm_receive(&message) && message.payload[0] == i);
    assert(!app_can_comm_receive(&message));
    message = (can_message_t){.type=CAN_MSG_DATA,.source=CAN_NODE_HOST,.destination=CAN_NODE_BROADCAST};
    enqueue(&message); app_can_comm_process();
    assert(app_can_comm_receive(&message) && message.source == CAN_NODE_HOST && message.length == 0U && writes == 0U);
    uint8_t payload[] = {1U,2U,3U,4U,5U,6U};
    assert(app_can_comm_send_data(CAN_NODE_ESP32, payload, 6U) == CAN_LINK_OK && output[0].id == 0x412U);
    assert(app_can_comm_send_data(CAN_NODE_HOST, payload, 0U) == CAN_LINK_OK && output[1].id == 0x413U);
    assert(app_can_comm_send_data(CAN_NODE_BROADCAST, payload, 1U) == CAN_LINK_OK && output[2].id == 0x410U);
    assert(app_can_comm_send_data(CAN_NODE_F407, payload, 1U) == CAN_LINK_INVALID);
}

/* 先只接电脑，再接入P4。P4缺席引发的重试和超时不应阻塞电脑PING。 */
static void test_host_first_then_p4(void)
{
    begin_at(0U);
    bsp_can_frame_t host = {.id=0x231U, .dlc=6U, .data={1U,42U,0x78U,0x56U,0x34U,0x12U}};
    for (tick = 1000U; tick <= 4000U; tick += 250U) {
        unsigned first = writes;
        ++host.data[1];
        input[read_head++] = host;
        app_can_comm_process();
        assert(writes > first && output[first].id == 0x313U && output[first].dlc == host.dlc);
        assert(memcmp(output[first].data, host.data, host.dlc) == 0);
        if (tick % 1000U == 0U) {
            assert(output[first + 1U].id == 0x610U && output[first + 1U].dlc == 8U);
        }
        if (tick == 3000U) {
            assert(g_can_peers[CAN_NODE_HOST].online && !g_can_peers[CAN_NODE_ESP32].seen);
            assert(g_can_link_stats.ping_retries == 2U && g_can_link_stats.ping_timeouts == 1U);
        }
    }

    /* 完成4000ms处的自动探测，同时验证电脑给P4的请求不会被F407抢答。 */
    bsp_can_frame_t pong = output[writes - 1U];
    assert(pong.id == 0x212U && pong.dlc == 6U);
    pong.id = 0x321U;
    input[read_head++] = pong;
    host.id = 0x232U;
    input[read_head++] = host;
    unsigned before = writes;
    tick = 4100U;
    app_can_comm_process();
    assert(writes == before && g_can_peers[CAN_NODE_HOST].online && g_can_peers[CAN_NODE_ESP32].online);
    assert(g_can_link_stats.ping_replied == 1U && g_can_link_stats.ping_timeouts == 1U);
}

static void test_busy_and_peer_independence(void)
{
    begin_at(0U); send_result = BSP_CAN_BUSY;
    assert(app_can_comm_ping(CAN_NODE_HOST) == CAN_LINK_OK);
    assert(app_can_comm_ping(CAN_NODE_ESP32) == CAN_LINK_OK);
    assert(app_can_comm_ping(CAN_NODE_HOST) == CAN_LINK_BUSY);
    for (tick = 250U; tick <= 750U; tick += 250U) app_can_comm_process();
    assert(writes == 6U && g_can_link_stats.tx_rejected == 6U);
    assert(g_can_peers[CAN_NODE_HOST].ping_state == CAN_PING_TIMEOUT && g_can_peers[CAN_NODE_ESP32].ping_state == CAN_PING_TIMEOUT);
    send_result = BSP_CAN_BUS_OFF;
    assert(app_can_comm_send_data(CAN_NODE_ESP32, NULL, 0U) == CAN_LINK_TX_REJECTED);
    assert(g_app_can_comm.last_tx_status == BSP_CAN_BUS_OFF);
    send_result = BSP_CAN_OK; tick = 2000U; app_can_comm_process();
    assert(g_can_peers[CAN_NODE_ESP32].ping_state == CAN_PING_WAITING && g_can_peers[CAN_NODE_HOST].ping_state == CAN_PING_TIMEOUT);
}

int main(void)
{
    assert(app_can_comm_ping(CAN_NODE_ESP32) == CAN_LINK_INVALID);
    test_routing(); test_independent_schedule(); test_host_first_then_p4();
    test_data_queue_and_budget(); test_busy_and_peer_independence();
    puts("PASS: F407 CAN adapter, host first then P4, shared routing, independent ESP32 probe, business queue/drop/wrap, RX budget, tick wrap, local busy/bus-off");
    return 0;
}
