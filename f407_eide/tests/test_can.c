/* 编译真实CAN BSP，用确定的HAL替身验证队列、帧格式、发送状态及中断临界区。 */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "bsp_can.h"
#include "bsp_can_irq.h"
#include "can.h"

static CAN_TypeDef peripheral;
CAN_HandleTypeDef hcan1 = {&peripheral, 0U};
static CAN_HandleTypeDef other;
static uint32_t tick = 123U, primask, free_mailboxes = 3U, notifications;
static unsigned reinits;
static bool needs_init;
static HAL_StatusTypeDef reinit_result;
static unsigned filters, starts, stops, tx_calls;
static uint32_t pending, next_mailbox = 1U, aborted;
static HAL_StatusTypeDef abort_result;
static HAL_StatusTypeDef filter_result, start_result, notify_result, tx_result, rx_result;
static CAN_TxHeaderTypeDef sent_header;
static uint8_t sent_data[8];
static CAN_RxHeaderTypeDef incoming[512];
static unsigned incoming_head, incoming_tail;

uint32_t HAL_GetTick(void) { return tick; }
uint32_t test_get_primask(void) { return primask; }
void test_disable_irq(void) { primask = 1U; }
void test_set_primask(uint32_t value) { primask = value; }
uint32_t HAL_CAN_GetError(const CAN_HandleTypeDef *hcan) { return hcan->ErrorCode; }
HAL_StatusTypeDef HAL_CAN_ResetError(CAN_HandleTypeDef *hcan) { hcan->ErrorCode = 0U; return HAL_OK; }
HAL_StatusTypeDef HAL_CAN_Init(CAN_HandleTypeDef *hcan)
{
    assert(hcan == &hcan1 && primask == 0U);
    ++reinits;
    if (reinit_result == HAL_OK) {
        needs_init = false;
        hcan->ErrorCode = HAL_CAN_ERROR_NONE;
    }
    return reinit_result;
}
HAL_StatusTypeDef HAL_CAN_ConfigFilter(CAN_HandleTypeDef *hcan, const CAN_FilterTypeDef *f)
{
    assert(hcan == &hcan1);
    assert(f->FilterBank == 0U && f->SlaveStartFilterBank == 14U);
    assert(f->FilterMode == CAN_FILTERMODE_IDMASK && f->FilterScale == CAN_FILTERSCALE_32BIT);
    assert(f->FilterIdHigh == 0U && f->FilterIdLow == 0U);
    assert(f->FilterMaskIdHigh == 0U && f->FilterMaskIdLow == 0U);
    assert(f->FilterFIFOAssignment == CAN_FILTER_FIFO0 && f->FilterActivation == ENABLE);
    ++filters;
    return needs_init ? HAL_ERROR : filter_result;
}
HAL_StatusTypeDef HAL_CAN_Start(CAN_HandleTypeDef *hcan)
{
    assert(hcan == &hcan1);
    ++starts;
    needs_init = start_result != HAL_OK;
    return start_result;
}
HAL_StatusTypeDef HAL_CAN_Stop(CAN_HandleTypeDef *hcan) { assert(hcan == &hcan1); ++stops; return HAL_OK; }
HAL_StatusTypeDef HAL_CAN_ActivateNotification(CAN_HandleTypeDef *hcan, uint32_t mask)
{
    assert(hcan == &hcan1); notifications = mask; return notify_result;
}
uint32_t HAL_CAN_GetTxMailboxesFreeLevel(const CAN_HandleTypeDef *hcan)
{
    assert(hcan == &hcan1 && primask == 1U); return free_mailboxes;
}
HAL_StatusTypeDef HAL_CAN_AddTxMessage(CAN_HandleTypeDef *hcan, const CAN_TxHeaderTypeDef *header,
                                     const uint8_t data[], uint32_t *mailbox)
{
    assert(hcan == &hcan1 && primask == 1U);
    ++tx_calls; sent_header = *header; memcpy(sent_data, data, 8U); *mailbox = next_mailbox;
    if (tx_result == HAL_OK) pending |= next_mailbox;
    if (tx_result != HAL_OK) hcan->ErrorCode = HAL_CAN_ERROR_ACK;
    return tx_result;
}
uint32_t HAL_CAN_IsTxMessagePending(const CAN_HandleTypeDef *hcan, uint32_t mailboxes)
{
    assert(hcan == &hcan1 && primask == 1U); return pending & mailboxes;
}
HAL_StatusTypeDef HAL_CAN_AbortTxRequest(CAN_HandleTypeDef *hcan, uint32_t mailboxes)
{
    assert(hcan == &hcan1 && primask == 1U);
    if (abort_result == HAL_OK) aborted |= mailboxes;
    else hcan->ErrorCode = HAL_CAN_ERROR_ACK;
    return abort_result;
}
uint32_t HAL_CAN_GetRxFifoFillLevel(const CAN_HandleTypeDef *hcan, uint32_t fifo)
{
    assert(hcan == &hcan1 && fifo == CAN_RX_FIFO0); return incoming_head - incoming_tail;
}
HAL_StatusTypeDef HAL_CAN_GetRxMessage(CAN_HandleTypeDef *hcan, uint32_t fifo,
                                     CAN_RxHeaderTypeDef *header, uint8_t data[])
{
    assert(hcan == &hcan1 && fifo == CAN_RX_FIFO0 && incoming_tail < incoming_head);
    if (rx_result != HAL_OK) { hcan->ErrorCode = HAL_CAN_ERROR_ACK; return rx_result; }
    *header = incoming[incoming_tail++];
    memset(data, 0xA5, 8U);
    return HAL_OK;
}

/* 注入一个硬件队列项并触发回调；正常情况下每次仅一个待收帧。 */
static void inject(uint32_t id, uint32_t ide, uint32_t rtr, uint32_t dlc)
{
    assert(incoming_head < 512U);
    incoming[incoming_head++] = (CAN_RxHeaderTypeDef){id, id, ide, rtr, dlc, 0U, 0U};
    bsp_can_on_rx_pending(&hcan1);
}

/* 每次快照必须恢复原中断屏蔽值。 */
static bsp_can_stats_t stats(void)
{
    bsp_can_stats_t result;
    uint32_t saved = primask;
    assert(bsp_can_get_stats(&result) == BSP_CAN_OK && primask == saved);
    return result;
}

/* 在独立进程中验证初始化失败路径，避免通过测试后门重置驱动内部状态。 */
static void test_init_failure(const char *which)
{
    tick = UINT32_MAX - 20U;
    if (strcmp(which, "filter") == 0) filter_result = HAL_ERROR;
    else if (strcmp(which, "start") == 0) start_result = HAL_ERROR;
    else notify_result = HAL_ERROR;
    hcan1.ErrorCode = HAL_CAN_ERROR_ACK;
    assert(bsp_can_init() == BSP_CAN_HAL_ERROR);
    assert(!stats().started && stats().last_error == HAL_CAN_ERROR_ACK);
    assert(stops == (notify_result != HAL_OK ? 1U : 0U));
    assert(starts == (filter_result != HAL_OK ? 0U : 1U));
    bsp_can_frame_t frame = {0};
    assert(bsp_can_send(&frame) == BSP_CAN_NOT_READY);
    tick += BSP_CAN_START_RETRY_MS - 1U;
    bsp_can_process();
    assert(reinits == 0U);
    ++tick;
    reinit_result = HAL_ERROR;
    bsp_can_process();
    bsp_can_process();
    assert(reinits == 1U && !stats().started);
    reinit_result = filter_result = start_result = notify_result = HAL_OK;
    tick += BSP_CAN_START_RETRY_MS;
    bsp_can_process();
    assert(reinits == 2U && stats().started && (stats().error_history & HAL_CAN_ERROR_ACK));
    assert(bsp_can_send(&frame) == BSP_CAN_OK);
    inject(0x321U, CAN_ID_STD, CAN_RTR_DATA, 1U);
    assert(bsp_can_receive(&frame) == BSP_CAN_OK && frame.id == 0x321U);
    tick += BSP_CAN_START_RETRY_MS;
    bsp_can_process();
    assert(reinits == 2U);
}

static void test_send(void)
{
    bsp_can_frame_t frame = {0};
    assert(bsp_can_send(NULL) == BSP_CAN_INVALID_ARGUMENT);
    frame.id = 0x800U;
    assert(bsp_can_send(&frame) == BSP_CAN_INVALID_ARGUMENT);
    frame.extended = true; frame.id = 0x20000000U;
    assert(bsp_can_send(&frame) == BSP_CAN_INVALID_ARGUMENT);
    frame.id = 0U; frame.dlc = 9U;
    assert(bsp_can_send(&frame) == BSP_CAN_INVALID_ARGUMENT && tx_calls == 0U);
    memset(frame.data, 0x5A, 8U);
    for (unsigned ext = 0U; ext < 2U; ++ext) {
        for (unsigned remote = 0U; remote < 2U; ++remote) {
            for (unsigned len = 0U; len <= 8U; ++len) {
                frame.extended = ext != 0U; frame.remote = remote != 0U;
                frame.id = ext ? 0x1FFFFFFFU : 0x7FFU; frame.dlc = (uint8_t)len;
                primask = len % 2U;
                assert(bsp_can_send(&frame) == BSP_CAN_OK && primask == len % 2U);
                assert(sent_header.IDE == (ext ? CAN_ID_EXT : CAN_ID_STD));
                assert(sent_header.StdId == (ext ? 0U : frame.id));
                assert(sent_header.ExtId == (ext ? frame.id : 0U));
                assert(sent_header.RTR == (remote ? CAN_RTR_REMOTE : CAN_RTR_DATA));
                assert(sent_header.DLC == len && sent_header.TransmitGlobalTime == DISABLE);
                for (unsigned i = 0U; i < 8U; ++i) assert(sent_data[i] == (!remote && i < len ? 0x5AU : 0U));
            }
        }
    }
    assert(stats().tx_submitted == 36U && stats().tx_completed == 0U);
    bsp_can_on_tx_complete(&other); assert(stats().tx_completed == 0U);
    bsp_can_on_tx_complete(&hcan1); assert(stats().tx_completed == 1U);
    bsp_can_on_tx_abort(&other); bsp_can_on_tx_abort(&hcan1); assert(stats().tx_aborted == 1U);
    free_mailboxes = 0U;
    assert(bsp_can_send(&frame) == BSP_CAN_BUSY && stats().tx_busy == 1U);
    free_mailboxes = 3U; tx_result = HAL_ERROR;
    assert(bsp_can_send(&frame) == BSP_CAN_HAL_ERROR && stats().tx_submitted == 36U);
    assert(stats().last_error == HAL_CAN_ERROR_ACK && hcan1.ErrorCode == 0U);
    tx_result = HAL_OK;
}

static void test_receive(void)
{
    bsp_can_frame_t frame, before;
    memset(&frame, 0xCC, sizeof(frame)); before = frame;
    assert(bsp_can_receive(NULL) == BSP_CAN_INVALID_ARGUMENT);
    assert(bsp_can_receive(&frame) == BSP_CAN_EMPTY && memcmp(&frame, &before, sizeof(frame)) == 0);
    for (uint32_t round = 0U; round < 2U; ++round) {
        for (uint32_t i = 0U; i < BSP_CAN_RX_CAPACITY + 5U; ++i) inject(i, CAN_ID_STD, CAN_RTR_DATA, 3U);
        assert(stats().rx_queued == BSP_CAN_RX_CAPACITY);
        assert(stats().rx_dropped == (round + 1U) * 5U);
        for (uint32_t i = 0U; i < BSP_CAN_RX_CAPACITY; ++i) {
            primask = i % 2U;
            assert(bsp_can_receive(&frame) == BSP_CAN_OK && primask == i % 2U);
            assert(frame.id == i && !frame.remote && !frame.extended && frame.dlc == 3U);
            assert(frame.timestamp_ms == tick);
            for (unsigned b = 0U; b < 8U; ++b) assert(frame.data[b] == (b < 3U ? 0xA5U : 0U));
        }
        assert(bsp_can_receive(&frame) == BSP_CAN_EMPTY);
    }
    inject(0x1FFFFFFFU, CAN_ID_EXT, CAN_RTR_REMOTE, 8U);
    assert(bsp_can_receive(&frame) == BSP_CAN_OK && frame.remote && frame.extended);
    assert(frame.id == 0x1FFFFFFFU && frame.dlc == 8U);
    for (unsigned i = 0U; i < 8U; ++i) assert(frame.data[i] == 0U);
    inject(0U, CAN_ID_STD, CAN_RTR_DATA, 0U);
    assert(bsp_can_receive(&frame) == BSP_CAN_OK && frame.dlc == 0U);
    inject(0U, CAN_ID_STD, CAN_RTR_DATA, 9U);
    inject(0U, CAN_ID_STD, CAN_RTR_DATA, 256U);
    inject(0x800U, CAN_ID_STD, CAN_RTR_DATA, 1U);
    inject(0x20000000U, CAN_ID_EXT, CAN_RTR_DATA, 1U);
    inject(0U, 5U, CAN_RTR_DATA, 1U);
    inject(0U, CAN_ID_STD, 3U, 1U);
    assert(stats().rx_invalid == 6U && stats().rx_queued == 0U);
    rx_result = HAL_ERROR;
    inject(42U, CAN_ID_STD, CAN_RTR_DATA, 8U);
    assert(stats().rx_hal_errors == 1U && stats().rx_queued == 0U);
    rx_result = HAL_OK;
    /* 积压5帧，每个中断最多取3帧；其他句柄不能消费CAN1的数据。 */
    for (unsigned i = 0U; i < 4U; ++i) incoming[incoming_head++] = (CAN_RxHeaderTypeDef){43U+i,0U,0U,0U,8U,0U,0U};
    bsp_can_on_rx_pending(&other); assert(stats().rx_queued == 0U);
    bsp_can_on_rx_pending(&hcan1); assert(stats().rx_queued == 3U);
    bsp_can_on_rx_pending(&hcan1); assert(stats().rx_queued == 5U);
    for (unsigned i = 0U; i < 5U; ++i) assert(bsp_can_receive(&frame) == BSP_CAN_OK && frame.id == 42U+i);
    assert(stats().rx_received == 145U);
}

static void test_errors(void)
{
    hcan1.ErrorCode = HAL_CAN_ERROR_RX_FOV0 | HAL_CAN_ERROR_TX_ALST0 | HAL_CAN_ERROR_TX_TERR0 |
                     HAL_CAN_ERROR_TX_TERR1 | HAL_CAN_ERROR_TX_ALST2 | HAL_CAN_ERROR_BOF;
    peripheral.ESR = CAN_ESR_BOFF;
    bsp_can_on_error(&other); assert(stats().error_events == 0U);
    bsp_can_on_error(&hcan1);
    assert(stats().tx_failed == 3U && stats().rx_overruns == 1U && stats().bus_off);
    assert(hcan1.ErrorCode == 0U);
    bsp_can_frame_t frame = {0};
    assert(bsp_can_send(&frame) == BSP_CAN_BUS_OFF);
    /* ABOM清除当前BOFF后，不应被历史HAL错误位继续阻止发送。 */
    peripheral.ESR = 0U;
    assert(!stats().bus_off && (stats().error_history & HAL_CAN_ERROR_BOF) != 0U);
    assert(bsp_can_send(&frame) == BSP_CAN_OK);
    hcan1.ErrorCode = HAL_CAN_ERROR_ACK;
    bsp_can_on_error(&hcan1);
    assert(stats().tx_failed == 3U && stats().rx_overruns == 1U && stats().error_events == 2U);
    assert(stats().last_error == HAL_CAN_ERROR_ACK);
}

/* 多节点自动重发时，邮箱仍受主循环超时管理；取消请求与完成分别计数。 */
static void test_tx_timeout(void)
{
    bsp_can_frame_t frame = {0};
    pending = 0U; bsp_can_process();
    tick = UINT32_MAX - 50U;
    for (uint32_t i = 0U; i < 3U; ++i) {
        next_mailbox = 1UL << i;
        assert(bsp_can_send(&frame) == BSP_CAN_OK);
    }
    tick += 99U; primask = 1U; bsp_can_process();
    assert(aborted == 0U && primask == 1U);
    tick += 1U; primask = 0U; bsp_can_process();
    assert(aborted == 7U && stats().tx_timeout_requests == 3U && primask == 0U);
    bsp_can_process(); assert(stats().tx_timeout_requests == 3U); /* 不重复请求尚未完成的取消。 */
    pending = 0U; bsp_can_on_tx_abort(&hcan1); bsp_can_process();
    assert(stats().tx_aborted == 2U);
    /* 旧完成事件尚在排队时邮箱可能已复用；轮询只看当前硬件请求与新时间，不由旧回调清计时。 */
    next_mailbox = 1U; aborted = 0U;
    assert(bsp_can_send(&frame) == BSP_CAN_OK);
    tick += 99U; assert(bsp_can_send(&frame) == BSP_CAN_OK);
    bsp_can_on_tx_complete(&hcan1);
    tick += 1U; bsp_can_process(); assert(aborted == 0U);
    tick += 99U; abort_result = HAL_ERROR; bsp_can_process();
    assert(stats().tx_timeout_requests == 3U && stats().last_error == HAL_CAN_ERROR_ACK);
    abort_result = HAL_OK; bsp_can_process();
    assert(aborted == 1U && stats().tx_timeout_requests == 4U);
    /* 已完成的请求不应误报超时。 */
    pending = 0U; bsp_can_process(); assert(bsp_can_send(&frame) == BSP_CAN_OK);
    pending = 0U; tick += 100U; aborted = 0U; bsp_can_process();
    assert(aborted == 0U && stats().tx_timeout_requests == 4U);
}

int main(int argc, char **argv)
{
    if (argc > 1) { test_init_failure(argv[1]); puts("PASS: CAN init failure/cleanup"); return 0; }
    assert(!stats().started && bsp_can_get_stats(NULL) == BSP_CAN_INVALID_ARGUMENT);
    bsp_can_frame_t frame = {0};
    assert(bsp_can_send(&frame) == BSP_CAN_NOT_READY && bsp_can_receive(&frame) == BSP_CAN_NOT_READY);
    assert(bsp_can_init() == BSP_CAN_OK && stats().started);
    assert(notifications == (CAN_IT_TX_MAILBOX_EMPTY | CAN_IT_RX_FIFO0_MSG_PENDING | CAN_IT_RX_FIFO0_OVERRUN |
           CAN_IT_ERROR | CAN_IT_ERROR_WARNING | CAN_IT_ERROR_PASSIVE | CAN_IT_BUSOFF | CAN_IT_LAST_ERROR_CODE));
    assert(bsp_can_init() == BSP_CAN_OK && filters == 1U && starts == 1U);
    test_send(); test_receive(); test_errors(); test_tx_timeout();
    assert(bsp_can_init() == BSP_CAN_OK && stats().rx_received == 145U);
    puts("PASS: CAN frames, TX completion/busy/deadline/abort/reuse, RX ordering/overflow/wrap, PRIMASK, errors/bus-off recovery");
    return 0;
}
