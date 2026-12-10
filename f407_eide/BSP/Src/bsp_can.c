/*
 * 文件说明：CAN1 收发与诊断实现，配置和公开接口约定见 bsp_can.h。
 * 接收路径：FIFO0 -> HAL 回调 -> 软件帧队列 -> 主循环 receive；业务协议由 App 解析。
 * 发送路径：send 提交硬件邮箱 -> 中断统计完成/失败 -> process 回收跟踪或请求超时取消。
 * 主循环访问共享状态时保存并关闭可屏蔽中断；CAN 各中断同优先级，不互相抢占。
 */
#include "bsp_can.h"
#include "bsp_can_irq.h"
#include "can.h"
#include <string.h>

/* 用独立 count 区分空/满，因此全部 64 个槽都可用，不需要预留空槽。 */
static bsp_can_frame_t s_rx_queue[BSP_CAN_RX_CAPACITY];
static volatile uint32_t s_head;  /* 中断下一次入队的位置。 */
static volatile uint32_t s_tail;  /* 主循环下一次出队的位置。 */
static volatile uint32_t s_count; /* 已缓存帧数；中断增加、主循环在临界区内减少。 */
static volatile bool s_started;
static bool s_retry_pending;
static uint32_t s_start_failed_ms;
static volatile bsp_can_stats_t s_stats;
static uint32_t s_tx_started_ms[3]; /* 各硬件邮箱最近一次提交的 tick。 */
static uint32_t s_tx_tracked;       /* 位 0..2：主循环仍需检查的邮箱。 */
static uint32_t s_tx_cancelling;    /* 位 0..2：已请求取消，等待硬件结束，避免重复请求。 */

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

/* 使用 CubeMX 已配置的控制器；通知开启后回调即可开始收帧。 */
static bool can_start(void)
{
    CAN_FilterTypeDef filter = {0};
    /* Start 超时会使 HAL 进入 ERROR。重试时沿用原参数重新进入初始化模式。 */
    if (s_retry_pending && HAL_CAN_Init(&hcan1) != HAL_OK) {
        can_save_error();
        return false;
    }
    filter.FilterBank = 0U;
    filter.FilterMode = CAN_FILTERMODE_IDMASK;
    filter.FilterScale = CAN_FILTERSCALE_32BIT;
    filter.FilterFIFOAssignment = CAN_FILTER_FIFO0;
    filter.FilterActivation = ENABLE;
    filter.SlaveStartFilterBank = 14U;
    /* ID 和 mask 均为0，接收所有标准/扩展、数据/远程帧。 */
    if (HAL_CAN_ConfigFilter(&hcan1, &filter) != HAL_OK || HAL_CAN_Start(&hcan1) != HAL_OK) {
        can_save_error();
        return false;
    }
    /* 先标记已启动，使通知开启后立即到来的 HAL 回调能够处理；通知失败则回滚。 */
    s_started = true;
    if (HAL_CAN_ActivateNotification(&hcan1, CAN_IT_RX_FIFO0_MSG_PENDING |
            CAN_IT_RX_FIFO0_OVERRUN | CAN_IT_TX_MAILBOX_EMPTY | CAN_IT_ERROR |
            CAN_IT_ERROR_WARNING | CAN_IT_ERROR_PASSIVE | CAN_IT_BUSOFF |
            CAN_IT_LAST_ERROR_CODE) != HAL_OK) {
        s_started = false;
        can_save_error();
        if (HAL_CAN_Stop(&hcan1) != HAL_OK) {
            can_save_error();
        }
        return false;
    }
    return true;
}

/** 首次启动及失败重试共用入口，保留历史错误与启动后收到的帧。 */
bsp_can_status_t bsp_can_init(void)
{
    if (s_started || can_start()) {
        s_retry_pending = false;
        return BSP_CAN_OK;
    }
    s_start_failed_ms = HAL_GetTick();
    s_retry_pending = true;
    return BSP_CAN_HAL_ERROR;
}

/** 检查有限的三个邮箱；超时只发起异步取消，不在主循环等待 ACK 或取消完成。 */
void bsp_can_process(void)
{
    uint32_t now = HAL_GetTick();
    if (!s_started) {
        if (s_retry_pending && (uint32_t)(now - s_start_failed_ms) >= BSP_CAN_START_RETRY_MS) {
            (void)bsp_can_init();
        }
        return;
    }
    uint32_t saved = can_lock();
    for (uint32_t i = 0U; i < 3U; ++i) {
        uint32_t mailbox = 1UL << i; /* HAL的CAN_TX_MAILBOX0/1/2分别为1/2/4。 */
        if ((s_tx_tracked & mailbox) == 0U) continue;
        if (HAL_CAN_IsTxMessagePending(&hcan1, mailbox) == 0U) {
            /* 成功、失败或取消均可能让邮箱空闲；具体原因由 HAL 回调累计统计。 */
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

/** 复制帧数据并提交邮箱；返回 OK 后调用方可复用 frame，送达结果需另看统计或应用应答。 */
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
        /* 远程帧只有请求长度，不能把调用方 data 当作有效负载发出。 */
        memcpy(payload, frame->data, frame->dlc);
    }
    /* 空闲检查、提交和跟踪更新放在同一临界区，避免完成中断穿插修改共享统计。 */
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
        /* 邮箱可能已被复用：每次成功提交都重置该邮箱的起点和旧取消标记。 */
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

/** 按 FIFO 顺序复制最早一帧；未就绪或队列为空时保留调用方原值。 */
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

/** 在同一短临界区复制累计值及当前队列/总线状态，避免组合出不同时刻的字段。 */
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

/** HAL FIFO0 回调入口：验证帧头后入队，处理量有界，不执行应用协议或回复发送。 */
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
            /* 保留先到帧的顺序，丢弃本次新帧；rx_received 仍包含这次有效接收。 */
            ++s_stats.rx_dropped;
        } else {
            s_rx_queue[s_head] = frame;
            s_head = (s_head + 1U) % BSP_CAN_RX_CAPACITY;
            ++s_count;
        }
    }
}

/** 任一邮箱 TXOK 的统一计数入口；邮箱跟踪位由主循环按硬件 pending 状态清理。 */
void bsp_can_on_tx_complete(CAN_HandleTypeDef *hcan)
{
    if (hcan == &hcan1 && s_started) {
        ++s_stats.tx_completed;
    }
}

/** 统计真正完成的取消；超时取消请求可能与正常发送完成竞争，二者计数不必相等。 */
void bsp_can_on_tx_abort(CAN_HandleTypeDef *hcan)
{
    if (hcan == &hcan1 && s_started) {
        ++s_stats.tx_aborted;
    }
}

/** 分别记录接收溢出、各邮箱错误和累计错误位；不在错误回调内重启控制器。 */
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
