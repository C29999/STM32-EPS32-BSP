/* CAN1 收发与诊断实现；配置和接口约定见 bsp_can.h。 */
#include "bsp_can.h"
#include "bsp_can_irq.h"
#include "can.h"
#include <string.h>

static bsp_can_frame_t s_rx_queue[BSP_CAN_RX_CAPACITY];
static volatile uint32_t s_head;
static volatile uint32_t s_tail;
static volatile uint32_t s_count;
static volatile bool s_started;
static volatile bsp_can_stats_t s_stats;
static uint32_t s_tx_started_ms[3];
static uint32_t s_tx_tracked;
static uint32_t s_tx_cancelling;

/* 保存并关闭可屏蔽中断；退出时恢复调用前的 PRIMASK，不能无条件开中断。 */
static uint32_t can_lock(void)
{
    uint32_t saved = __get_PRIMASK();
    __disable_irq();
    return saved;
}

/* 检查经典 CAN 的 ID 和 DLC 范围；布尔标志由类型限定。 */
static bool can_frame_valid(const bsp_can_frame_t *frame)
{
    return frame != NULL && frame->dlc <= 8U &&
           frame->id <= (frame->extended ? 0x1FFFFFFFU : 0x7FFU);
}

/* HAL 的 ErrorCode 是粘滞位：消费后清软件位，防止下一次事件重复计数。调用者已串行化。 */
static void can_save_error(void)
{
    uint32_t error = HAL_CAN_GetError(&hcan1);
    s_stats.last_error = error;
    s_stats.error_history |= error;
    (void)HAL_CAN_ResetError(&hcan1);
}

bsp_can_status_t bsp_can_init(void)
{
    CAN_FilterTypeDef filter = {0};
    if (s_started) {
        return BSP_CAN_OK;
    }
    s_head = 0U;
    s_tail = 0U;
    s_count = 0U;
    s_stats = (bsp_can_stats_t){0};
    s_tx_tracked = 0U;
    s_tx_cancelling = 0U;
    filter.FilterBank = 0U;
    filter.FilterMode = CAN_FILTERMODE_IDMASK;
    filter.FilterScale = CAN_FILTERSCALE_32BIT;
    filter.FilterFIFOAssignment = CAN_FILTER_FIFO0;
    filter.FilterActivation = ENABLE;
    filter.SlaveStartFilterBank = 14U;
    /* ID 和 mask 均为0，接收所有标准/扩展、数据/远程帧。 */
    if (HAL_CAN_ConfigFilter(&hcan1, &filter) != HAL_OK || HAL_CAN_Start(&hcan1) != HAL_OK) {
        can_save_error();
        return BSP_CAN_HAL_ERROR;
    }
    s_started = true;
    if (HAL_CAN_ActivateNotification(&hcan1, CAN_IT_RX_FIFO0_MSG_PENDING |
            CAN_IT_RX_FIFO0_OVERRUN | CAN_IT_TX_MAILBOX_EMPTY | CAN_IT_ERROR |
            CAN_IT_ERROR_WARNING | CAN_IT_ERROR_PASSIVE | CAN_IT_BUSOFF |
            CAN_IT_LAST_ERROR_CODE) != HAL_OK) {
        s_started = false;
        can_save_error();
        (void)HAL_CAN_Stop(&hcan1);
        return BSP_CAN_HAL_ERROR;
    }
    return BSP_CAN_OK;
}

void bsp_can_process(void)
{
    if (!s_started) return;
    uint32_t now = HAL_GetTick();
    uint32_t saved = can_lock();
    for (uint32_t i = 0U; i < 3U; ++i) {
        uint32_t mailbox = 1UL << i; /* HAL的CAN_TX_MAILBOX0/1/2分别为1/2/4。 */
        if ((s_tx_tracked & mailbox) == 0U) continue;
        if (HAL_CAN_IsTxMessagePending(&hcan1, mailbox) == 0U) {
            s_tx_tracked &= ~mailbox;
            s_tx_cancelling &= ~mailbox;
        } else if ((s_tx_cancelling & mailbox) == 0U &&
                   (uint32_t)(now - s_tx_started_ms[i]) >= BSP_CAN_TX_TIMEOUT_MS) {
            if (HAL_CAN_AbortTxRequest(&hcan1, mailbox) == HAL_OK) {
                s_tx_cancelling |= mailbox;
                ++s_stats.tx_timeout_requests;
            } else {
                can_save_error();
            }
        }
    }
    __set_PRIMASK(saved);
}

bsp_can_status_t bsp_can_send(const bsp_can_frame_t *frame)
{
    CAN_TxHeaderTypeDef header = {0};
    uint8_t payload[8] = {0};
    uint32_t mailbox;
    bsp_can_status_t result;
    if (!can_frame_valid(frame)) {
        return BSP_CAN_INVALID_ARGUMENT;
    }
    header.IDE = frame->extended ? CAN_ID_EXT : CAN_ID_STD;
    header.StdId = frame->extended ? 0U : frame->id;
    header.ExtId = frame->extended ? frame->id : 0U;
    header.RTR = frame->remote ? CAN_RTR_REMOTE : CAN_RTR_DATA;
    header.DLC = frame->dlc;
    header.TransmitGlobalTime = DISABLE;
    if (!frame->remote) {
        memcpy(payload, frame->data, frame->dlc);
    }
    uint32_t saved = can_lock();
    if (!s_started) {
        result = BSP_CAN_NOT_READY;
    } else if (__HAL_CAN_GET_FLAG(&hcan1, CAN_FLAG_BOF)) {
        result = BSP_CAN_BUS_OFF;
    } else if (HAL_CAN_GetTxMailboxesFreeLevel(&hcan1) == 0U) {
        ++s_stats.tx_busy;
        result = BSP_CAN_BUSY;
    } else if (HAL_CAN_AddTxMessage(&hcan1, &header, payload, &mailbox) != HAL_OK) {
        can_save_error();
        result = BSP_CAN_HAL_ERROR;
    } else {
        ++s_stats.tx_submitted;
        for (uint32_t i = 0U; i < 3U; ++i) {
            if (mailbox == (1UL << i)) s_tx_started_ms[i] = HAL_GetTick();
        }
        s_tx_tracked |= mailbox;
        s_tx_cancelling &= ~mailbox;
        result = BSP_CAN_OK;
    }
    __set_PRIMASK(saved);
    return result;
}

bsp_can_status_t bsp_can_receive(bsp_can_frame_t *frame)
{
    if (frame == NULL) {
        return BSP_CAN_INVALID_ARGUMENT;
    }
    uint32_t saved = can_lock();
    bsp_can_status_t result = BSP_CAN_EMPTY;
    if (!s_started) {
        result = BSP_CAN_NOT_READY;
    } else if (s_count != 0U) {
        *frame = s_rx_queue[s_tail];
        s_tail = (s_tail + 1U) % BSP_CAN_RX_CAPACITY;
        --s_count;
        result = BSP_CAN_OK;
    }
    __set_PRIMASK(saved);
    return result;
}

bsp_can_status_t bsp_can_get_stats(bsp_can_stats_t *stats)
{
    if (stats == NULL) {
        return BSP_CAN_INVALID_ARGUMENT;
    }
    uint32_t saved = can_lock();
    *stats = s_stats;
    stats->started = s_started;
    stats->rx_queued = s_count;
    /* 初始化前不访问未赋值的外设实例。 */
    stats->esr = s_started ? hcan1.Instance->ESR : 0U;
    stats->bus_off = (stats->esr & CAN_ESR_BOFF) != 0U;
    __set_PRIMASK(saved);
    return BSP_CAN_OK;
}

void bsp_can_on_rx_pending(CAN_HandleTypeDef *hcan)
{
    if (hcan != &hcan1 || !s_started) {
        return;
    }
    /* 硬件 FIFO 深度3；限制单次处理量，剩余 pending 会再次触发中断。 */
    for (uint32_t i = 0U; i < 3U && HAL_CAN_GetRxFifoFillLevel(hcan, CAN_RX_FIFO0) != 0U; ++i) {
        CAN_RxHeaderTypeDef header = {0};
        bsp_can_frame_t frame = {0};
        uint8_t payload[8];
        if (HAL_CAN_GetRxMessage(hcan, CAN_RX_FIFO0, &header, payload) != HAL_OK) {
            ++s_stats.rx_hal_errors;
            can_save_error();
            break;
        }
        frame.extended = header.IDE == CAN_ID_EXT;
        frame.remote = header.RTR == CAN_RTR_REMOTE;
        frame.id = frame.extended ? header.ExtId : header.StdId;
        if (header.DLC > 8U || (header.IDE != CAN_ID_STD && header.IDE != CAN_ID_EXT) ||
            (header.RTR != CAN_RTR_DATA && header.RTR != CAN_RTR_REMOTE)) {
            ++s_stats.rx_invalid;
            continue;
        }
        frame.dlc = (uint8_t)header.DLC;
        if (!can_frame_valid(&frame)) {
            ++s_stats.rx_invalid;
            continue;
        }
        frame.timestamp_ms = HAL_GetTick();
        if (!frame.remote) {
            memcpy(frame.data, payload, frame.dlc);
        }
        ++s_stats.rx_received;
        if (s_count == BSP_CAN_RX_CAPACITY) {
            ++s_stats.rx_dropped;
        } else {
            s_rx_queue[s_head] = frame;
            s_head = (s_head + 1U) % BSP_CAN_RX_CAPACITY;
            ++s_count;
        }
    }
}

void bsp_can_on_tx_complete(CAN_HandleTypeDef *hcan)
{
    if (hcan == &hcan1 && s_started) {
        ++s_stats.tx_completed;
    }
}

void bsp_can_on_tx_abort(CAN_HandleTypeDef *hcan)
{
    if (hcan == &hcan1 && s_started) {
        ++s_stats.tx_aborted;
    }
}

void bsp_can_on_error(CAN_HandleTypeDef *hcan)
{
    if (hcan != &hcan1 || !s_started) {
        return;
    }
    const uint32_t error = HAL_CAN_GetError(hcan);
    ++s_stats.error_events;
    if ((error & HAL_CAN_ERROR_RX_FOV0) != 0U) {
        ++s_stats.rx_overruns;
    }
    /* 同一次 HAL IRQ 可能处理多个邮箱，按邮箱分别统计。 */
    if ((error & (HAL_CAN_ERROR_TX_ALST0 | HAL_CAN_ERROR_TX_TERR0)) != 0U) ++s_stats.tx_failed;
    if ((error & (HAL_CAN_ERROR_TX_ALST1 | HAL_CAN_ERROR_TX_TERR1)) != 0U) ++s_stats.tx_failed;
    if ((error & (HAL_CAN_ERROR_TX_ALST2 | HAL_CAN_ERROR_TX_TERR2)) != 0U) ++s_stats.tx_failed;
    can_save_error();
}
