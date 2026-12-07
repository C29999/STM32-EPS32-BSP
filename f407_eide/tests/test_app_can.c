/* 编译真实联调App，替换BSP以检查协议、调度、拒绝策略及每轮处理上限。 */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "app_can_test.h"

static uint32_t tick;
static bsp_can_frame_t input[32], output[32];
static unsigned read_head, read_tail, writes;
static bsp_can_status_t send_result;
static bsp_can_stats_t snapshot;
uint32_t bsp_board_millis(void) { return tick; }
bsp_can_status_t bsp_can_get_stats(bsp_can_stats_t *stats) { *stats = snapshot; return BSP_CAN_OK; }
bsp_can_status_t bsp_can_receive(bsp_can_frame_t *frame)
{
    if (read_head == read_tail) return BSP_CAN_EMPTY;
    *frame = input[read_tail++]; return BSP_CAN_OK;
}
bsp_can_status_t bsp_can_send(const bsp_can_frame_t *frame)
{
    assert(writes < 32U); output[writes++] = *frame; return send_result;
}

/* 重新开始一个App场景，不依赖上个场景的观察值。 */
static void begin_at(uint32_t now)
{
    tick = now; read_head = 0U; read_tail = 0U; writes = 0U;
    send_result = BSP_CAN_OK; snapshot = (bsp_can_stats_t){0}; snapshot.started = true;
    app_can_test_init();
    assert(g_app_can_test.last_send_status == BSP_CAN_NOT_READY);
}

static void test_protocol(void)
{
    begin_at(0U);
    for (unsigned len = 0U; len <= 8U; ++len) {
        input[read_head] = (bsp_can_frame_t){0};
        input[read_head].id = APP_CAN_REQUEST_ID; input[read_head].dlc = (uint8_t)len;
        for (unsigned b = 0U; b < len; ++b) input[read_head].data[b] = (uint8_t)(len + b);
        ++read_head;
    }
    input[read_head++] = (bsp_can_frame_t){.id=APP_CAN_REQUEST_ID,.extended=true};
    input[read_head++] = (bsp_can_frame_t){.id=APP_CAN_REQUEST_ID,.remote=true};
    input[read_head++] = (bsp_can_frame_t){.id=APP_CAN_REPLY_ID};
    input[read_head++] = (bsp_can_frame_t){.id=APP_CAN_STATUS_ID};
    app_can_test_process();
    assert(writes == 9U && g_app_can_test.echo_submitted == 9U && g_app_can_test.rx_ignored == 4U);
    for (unsigned i = 0U; i < 9U; ++i) {
        assert(output[i].id == APP_CAN_REPLY_ID && !output[i].remote && !output[i].extended);
        assert(output[i].dlc == i && memcmp(output[i].data, input[i].data, i) == 0);
    }
    assert(g_app_can_test.rx_processed == 13U);
    app_can_test_process(); assert(writes == 9U); /* 无输入不会自激回显。 */
}

static void test_periodic(void)
{
    begin_at(0U); tick = 999U; app_can_test_process(); assert(writes == 0U);
    tick = 1000U; app_can_test_process();
    const uint8_t expected[] = {1U,1U,0U,0U,0xE8U,3U,0U,0U};
    assert(writes == 1U && output[0].id == APP_CAN_STATUS_ID && output[0].dlc == 8U);
    assert(!output[0].extended && !output[0].remote && memcmp(output[0].data, expected, 8U) == 0);
    app_can_test_process(); assert(writes == 1U);
    tick = 4500U; snapshot.bus_off = true; snapshot.rx_dropped = 1U;
    app_can_test_process(); assert(writes == 2U && output[1].data[1] == 7U && output[1].data[2] == 1U);
    assert(g_can_stats.bus_off && g_can_stats.rx_dropped == 1U);
    tick = 5499U; app_can_test_process(); assert(writes == 2U);
    tick = 5500U; app_can_test_process(); assert(writes == 3U);
    begin_at(UINT32_MAX - 500U);
    tick = 498U; app_can_test_process(); assert(writes == 0U);
    tick = 499U; app_can_test_process(); assert(writes == 1U);
    app_can_test_init(); tick = 1498U; app_can_test_process(); assert(writes == 1U);
    tick = 1499U; app_can_test_process(); assert(writes == 2U && output[1].data[2] == 0U);
}

static void test_refusal_and_budget(void)
{
    begin_at(0U);
    for (unsigned i = 0U; i < 20U; ++i) input[read_head++] = (bsp_can_frame_t){.id=APP_CAN_REQUEST_ID};
    send_result = BSP_CAN_BUSY;
    app_can_test_process();
    assert(read_tail == APP_CAN_RX_BUDGET && writes == APP_CAN_RX_BUDGET);
    assert(g_app_can_test.echo_submitted == 0U && g_app_can_test.echo_rejected == APP_CAN_RX_BUDGET);
    app_can_test_process(); assert(read_tail == 20U && g_app_can_test.echo_rejected == 20U);
    writes = 0U;
    tick = 1000U; send_result = BSP_CAN_BUS_OFF; app_can_test_process();
    assert(g_app_can_test.status_rejected == 1U && g_app_can_test.last_send_status == BSP_CAN_BUS_OFF);
    tick = 1001U; app_can_test_process(); assert(writes == 1U); /* 拒绝后不在每轮重试。 */
    tick = 2000U; send_result = BSP_CAN_OK; app_can_test_process();
    assert(g_app_can_test.status_submitted == 1U && output[1].data[2] == 1U);
    tick = 3000U; send_result = BSP_CAN_HAL_ERROR; app_can_test_process();
    assert(g_app_can_test.status_rejected == 2U);
}

/* 65536次尝试后序号按LE16自然回绕，避免隐式依赖平台整型大小。 */
static void test_sequence_wrap(void)
{
    begin_at(0U);
    for (uint32_t i = 0U; i <= 65536U; ++i) {
        tick += APP_CAN_STATUS_INTERVAL_MS; writes = 0U; app_can_test_process();
        assert(writes == 1U && output[0].data[2] == (uint8_t)i && output[0].data[3] == (uint8_t)(i >> 8U));
    }
}

int main(void)
{
    test_protocol(); test_periodic(); test_refusal_and_budget(); test_sequence_wrap();
    puts("PASS: CAN test protocol, ID/RTR gating, payload, periodic/tick/sequence wrap, busy/error policy, RX budget");
    return 0;
}
