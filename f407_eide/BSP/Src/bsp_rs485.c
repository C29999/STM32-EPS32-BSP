/*
 * 文件说明：USART3 半双工 RS485 传输层，只处理字节和方向，协议解析由超声波层负责。
 * 状态路径：init/recover -> RECEIVING -> send -> SENDING -> TC 回调 -> RECEIVING；
 *           发送超时、UART 错误或队列溢出 -> RECOVERING -> process 重启接收。
 * 接收回调负责入队，主循环负责出队；主循环操作与中断共享状态时恢复原 PRIMASK。
 */
#include "bsp_rs485.h"
#include "bsp_rs485_irq.h"
#include "board_pins.h"
#include "usart.h"
#include <string.h>

static volatile bsp_rs485_stats_t s_stats;
/* head==tail 表示空，预留一个槽判满，因此 128 个数组元素实际缓存最多 127 字节。 */
static bsp_rs485_rx_byte_t s_rx[BSP_RS485_RX_CAPACITY];
static volatile uint16_t s_head, s_tail;
/* HAL 异步操作持有缓冲区地址，必须使用静态存储，不能传入已返回函数的栈内存。 */
static uint8_t s_rx_byte, s_tx[BSP_RS485_TX_CAPACITY];
static uint32_t s_tx_started_ms, s_last_recovery_ms;
/* retry_delayed 在恢复失败后限制重试频率；新故障允许主循环立即尝试一次恢复。 */
static volatile bool s_initialized, s_retry_delayed;

/* now 可比刚发生的 ISR 时间戳早一个 tick；半周期外差值不作已到期处理。 */
static bool elapsed(uint32_t now, uint32_t since, uint32_t duration)
{
    const uint32_t age = now - since;
    return age <= INT32_MAX && age >= duration;
}

/* 调用方持有短临界区或处于 USART3 中断。仅改变收发器方向，不改 GPIO 配置。 */
static void direction(bool transmit)
{
    HAL_GPIO_WritePin(BOARD_RS485_DE_GPIO_PORT, BOARD_RS485_DE_GPIO_PIN,
                     transmit ? BOARD_RS485_TX_STATE : BOARD_RS485_RX_STATE);
}

/* 中断或临界区内标记故障；主循环恢复前不再接纳接收数据。 */
static void fault(void)
{
    ++s_stats.fault_count;
    s_stats.state = BSP_RS485_RECOVERING;
    s_stats.bus_idle = false;
    s_retry_delayed = false;
    direction(false);
}

/* 无 DMA 时 Abort 只关闭中断并复位 HAL 状态，无硬件等待；调用方持有临界区。 */
static bool recover(uint32_t now)
{
    s_last_recovery_ms = now;
    s_retry_delayed = true;
    s_stats.bus_idle = false;
    direction(false);
    if (HAL_UART_Abort(&huart3) != HAL_OK) { return false; }
    __HAL_UART_CLEAR_OREFLAG(&huart3); /* SR/DR 读取同时清除残留接收/错误状态。 */
    /* 故障后剩余字节可能属于残帧；丢弃旧队列，再为新事务重新挂接单字节接收。 */
    s_tail = s_head;
    if (HAL_UART_Receive_IT(&huart3, &s_rx_byte, 1U) != HAL_OK) { return false; }
    s_stats.state = BSP_RS485_RECEIVING;
    s_stats.last_activity_ms = now;
    ++s_stats.recovery_count;
    s_retry_delayed = false;
    return true;
}

/** 重置软件队列和统计并尝试开启接收；失败保留 RECOVERING，交给 process 继续恢复。 */
bsp_rs485_status_t bsp_rs485_init(void)
{
    const uint32_t mask = __get_PRIMASK();
    __disable_irq();
    s_stats = (bsp_rs485_stats_t){0};
    s_head = 0U; s_tail = 0U;
    s_initialized = true; s_retry_delayed = false;
    s_stats.state = BSP_RS485_RECOVERING;
    const bool ready = recover(HAL_GetTick());
    if (!ready) { ++s_stats.fault_count; }
    __set_PRIMASK(mask);
    return ready ? BSP_RS485_OK : BSP_RS485_NOT_READY;
}

/** 主循环服务发送期限、失败重试和总线静默锁存；不读取或解析协议内容。 */
void bsp_rs485_process(uint32_t now)
{
    if (!s_initialized) { return; }
    const uint32_t mask = __get_PRIMASK();
    __disable_irq();
    if (s_stats.state == BSP_RS485_SENDING && elapsed(now, s_tx_started_ms, BSP_RS485_TX_TIMEOUT_MS)) {
        ++s_stats.tx_timeouts;
        fault();
        s_retry_delayed = false;
    }
    if (s_stats.state == BSP_RS485_RECOVERING &&
        (!s_retry_delayed || elapsed(now, s_last_recovery_ms, BSP_RS485_FRAME_GAP_MS))) {
        (void)recover(now);
    }
    /* 静默一旦满足就锁存，避免很久没有流量后历史时间戳跨半周期而再次封锁发送。 */
    if (s_stats.state == BSP_RS485_RECEIVING &&
        elapsed(now, s_stats.last_activity_ms, BSP_RS485_FRAME_GAP_MS)) {
        s_stats.bus_idle = true;
    }
    __set_PRIMASK(mask);
}

/** 只接受一笔在途发送；复制数据后切向 TX，最终由 TC 回调释放总线。 */
bsp_rs485_status_t bsp_rs485_send(const uint8_t *data, size_t length, uint32_t now)
{
    if (data == NULL || length == 0U || length > sizeof(s_tx)) { return BSP_RS485_ARGUMENT; }
    const uint32_t mask = __get_PRIMASK();
    __disable_irq();
    bsp_rs485_status_t result = BSP_RS485_NOT_READY;
    if (s_stats.state == BSP_RS485_SENDING) { result = BSP_RS485_BUSY; }
    else if (s_initialized && s_stats.state == BSP_RS485_RECEIVING &&
             ((!s_stats.bus_idle && !elapsed(now, s_stats.last_activity_ms, BSP_RS485_FRAME_GAP_MS)) ||
              __HAL_UART_GET_FLAG(&huart3, UART_FLAG_RXNE) != RESET)) {
        /* ISR 可能在上层快照后入队；未处理的 RXNE 也必须先接收，不能抢占总线。 */
        result = BSP_RS485_BUSY;
    } else if (s_initialized && s_stats.state == BSP_RS485_RECEIVING) {
        /* 接受新请求时丢弃旧接收数据，并关闭本机 RX，避免把自身发送回显当作响应。 */
        memcpy(s_tx, data, length);
        s_tail = s_head;
        if (HAL_UART_AbortReceive(&huart3) == HAL_OK) {
            __HAL_UART_CLEAR_OREFLAG(&huart3);
            direction(true);
            s_stats.state = BSP_RS485_SENDING;
            s_stats.bus_idle = false;
            s_tx_started_ms = now;
            if (HAL_UART_Transmit_IT(&huart3, s_tx, (uint16_t)length) == HAL_OK) { result = BSP_RS485_OK; }
            else { fault(); }
        } else { fault(); }
    }
    __set_PRIMASK(mask);
    return result;
}

/** 取出一个带 ISR 时间戳的字节；无数据或输出为空时不改写调用方内容。 */
bool bsp_rs485_receive(bsp_rs485_rx_byte_t *byte)
{
    if (byte == NULL) { return false; }
    const uint32_t mask = __get_PRIMASK();
    __disable_irq();
    const bool available = s_tail != s_head;
    if (available) {
        *byte = s_rx[s_tail];
        s_tail = (uint16_t)((s_tail + 1U) % BSP_RS485_RX_CAPACITY);
    }
    __set_PRIMASK(mask);
    return available;
}

/** 只复制一致快照，不主动执行超时检查、恢复或清零统计。 */
void bsp_rs485_get_stats(bsp_rs485_stats_t *stats)
{
    if (stats == NULL) { return; }
    const uint32_t mask = __get_PRIMASK();
    __disable_irq();
    *stats = s_stats;
    __set_PRIMASK(mask);
}

/** 由总线所有者取消当前事务；主动取消本身不累计 fault_count，恢复失败则留待重试。 */
void bsp_rs485_abort(void)
{
    if (!s_initialized) { return; }
    const uint32_t mask = __get_PRIMASK();
    __disable_irq();
    s_stats.state = BSP_RS485_RECOVERING;
    direction(false);
    (void)recover(HAL_GetTick());
    __set_PRIMASK(mask);
}

/** HAL 单字节接收完成入口；先复制当前字节，再重挂同一缓冲区接收下一个字节。 */
void bsp_rs485_on_rx_complete(UART_HandleTypeDef *uart)
{
    if (uart == NULL || uart->Instance != USART3 || !s_initialized || s_stats.state != BSP_RS485_RECEIVING) { return; }
    /* HAL 先派发 RXNE，再调用 ErrorCallback。重新挂接会清掉本次错误位。 */
    if (uart->ErrorCode != HAL_UART_ERROR_NONE) { return; }
    const uint32_t now = HAL_GetTick();
    const uint16_t next = (uint16_t)((s_head + 1U) % BSP_RS485_RX_CAPACITY);
    ++s_stats.rx_bytes;
    s_stats.last_rx_ms = now;
    s_stats.last_activity_ms = now;
    s_stats.bus_idle = false;
    if (next == s_tail) {
        /* 丢字节会破坏整帧边界，故转入恢复并通知上层放弃事务，不继续拼接残帧。 */
        ++s_stats.rx_overflows;
        fault();
        return;
    }
    s_rx[s_head] = (bsp_rs485_rx_byte_t){s_rx_byte, now};
    s_head = next;
    if (HAL_UART_Receive_IT(&huart3, &s_rx_byte, 1U) != HAL_OK) { fault(); }
}

/** HAL 确认最后一字节发送完成后才切回接收，并记录上层响应计时使用的 TC 时刻。 */
void bsp_rs485_on_tx_complete(UART_HandleTypeDef *uart)
{
    if (uart == NULL || uart->Instance != USART3 || !s_initialized || s_stats.state != BSP_RS485_SENDING) { return; }
    /* 固定 HAL v1.8.6 的 IT 路径在 UART_EndTransmit_IT/TC 调用这里，最后停止位已发送。 */
    direction(false);
    s_stats.last_tx_complete_ms = HAL_GetTick();
    s_stats.last_activity_ms = s_stats.last_tx_complete_ms;
    s_stats.bus_idle = false;
    ++s_stats.tx_complete_count;
    s_stats.state = BSP_RS485_RECEIVING;
    __HAL_UART_CLEAR_OREFLAG(&huart3);
    if (HAL_UART_Receive_IT(&huart3, &s_rx_byte, 1U) != HAL_OK) { fault(); }
}

/** 中断只保存错误并标记恢复；HAL Abort 和接收重启由后续主循环服务完成。 */
void bsp_rs485_on_error(UART_HandleTypeDef *uart)
{
    if (uart == NULL || uart->Instance != USART3 || !s_initialized) { return; }
    ++s_stats.uart_errors;
    s_stats.last_uart_error = uart->ErrorCode;
    s_retry_delayed = false;
    fault();
}
