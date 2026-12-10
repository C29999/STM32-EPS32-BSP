/*********************************************************************************************************************
 * 文件名称：bsp_rs485.h
 * 文件说明：共享超声波总线的非阻塞 RS485 传输，封装 USART3 和 MAX3485 方向控制。
 *
 * 硬件资源：PD8/TX、PD9/RX、PD10/DE 与 /RE；高发送、低接收，五接口共享 A/B/GND，无供电脚。
 * 主要功能：单字节中断接收和有界队列、IT 发送、TC 后释放方向、发送超时、错误后恢复接收。
 * 依赖关系：STM32 HAL UART、CubeMX usart.c、board_pins.h；不使用 DMA，不重配时钟或外设。
 * 初始化顺序：HAL/时钟/GPIO/MX_USART3_UART_Init 后调用 init；主循环持续调用 process。
 * 使用方法：send 复制短帧后立即返回；receive 消费带到达时间的字节；get_stats 获取一致快照。
 * 注意事项：USART3 由本模块独占，应用不得直接调用其 HAL 收发或启用 DMA。主循环 API 不可重入；
 *           只有 bsp_rs485_irq.h 的接口用于 HAL 回调。初始化只开启接收，不会发送候选传感器命令。
 *           发送期间关闭接收；正常发送仅在 HAL IT 的 TC 回调切回接收，超时/故障则主动中止。
 * 修改方式：引脚/串口参数由 .ioc 生成，电平由 board_pins.h 管理；波特率改变需重算帧间静默时间。
 *********************************************************************************************************************/
#ifndef BSP_RS485_H
#define BSP_RS485_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

#define BSP_RS485_RX_CAPACITY 128U /* 环形队列预留一个空槽，可存 127 字节。 */
#define BSP_RS485_TX_CAPACITY 16U /* 本轮只需 8 字节请求，限制单次发送长度。 */
#define BSP_RS485_TX_TIMEOUT_MS 100U /* 9600/8N1 最长 16 字节约 17 ms，超时为软件容错值。 */
#define BSP_RS485_FRAME_GAP_MS 5U /* 9600/8N1 的 3.5 字符约 3.65 ms，向上保守取整。 */

/* 启动结果：OK 不等于线路传输完成；BUSY 可由帧间静默不足引起。 */
typedef enum { BSP_RS485_OK = 0, BSP_RS485_BUSY, BSP_RS485_NOT_READY, BSP_RS485_ARGUMENT } bsp_rs485_status_t;
/* 驱动状态：OFF 未初始化，RECOVERING 等待主循环重启接收。 */
typedef enum { BSP_RS485_OFF = 0, BSP_RS485_RECEIVING, BSP_RS485_SENDING, BSP_RS485_RECOVERING } bsp_rs485_state_t;
/* 一个已接收字节及其 ISR 完成时间；毫秒计数允许自然回绕。 */
typedef struct { uint8_t data; uint32_t received_ms; } bsp_rs485_rx_byte_t;
/* 累计计数自然回绕；get_stats 返回短临界区内取得的一致快照。 */
typedef struct {
    bsp_rs485_state_t state; /* 当前驱动状态，不代表探头在线或协议验证通过。 */
    bool bus_idle; /* 已观测到足够帧间静默；RX/TC/发送/恢复会清除，发送前仍需检查 RXNE。 */
    /* rx_bytes 包括队列满时丢弃的字节；tx_complete_count 仅统计 TC 完成，不含中止。
     * last_rx_ms / last_tx_complete_ms 分别为最近接收字节和发送完成的 HAL tick。 */
    uint32_t rx_bytes, tx_complete_count, last_rx_ms, last_tx_complete_ms;
    uint32_t last_activity_ms; /* 最近 RX、TC 或成功恢复时刻；发送前在临界区再次核对静默。 */
    uint32_t fault_count; /* UART 错误、溢出、启动失败、超时的累计事件序号；上层据此终止受损事务。 */
    /* uart_errors 为错误回调数，last_uart_error 保留最近一次 HAL 错误位掩码。
     * rx_overflows / tx_timeouts 分别累计接收队列溢出和发送超时；recovery_count
     * 累计成功重启接收的次数，包含初次 init 和主动 abort 后的恢复。 */
    uint32_t uart_errors, last_uart_error, rx_overflows, tx_timeouts, recovery_count;
} bsp_rs485_stats_t;

/**
 * @brief 清空软件队列和统计，中止旧 HAL 传输并建立单字节中断接收。
 * @pre CubeMX USART3/GPIO 初始化完成；仅主循环初始化阶段调用。
 * @return OK 或 NOT_READY；失败保留 RECOVERING，由后续 process 重试。
 * @note 重复调用同样会清空队列和统计并中止传输，不是无操作；不要用于每轮轮询。
 *       不等待串口数据，不发送探头命令。使用超声波管理器时不要单独重置底层统计。
 */
bsp_rs485_status_t bsp_rs485_init(void);
/**
 * @brief 推进发送超时、接收恢复和帧间静默判断。
 * @param now 与 HAL_GetTick 同源的本轮毫秒计数，允许 32 位回绕。
 * @pre 已 init；仅主循环频繁调用，两次服务间隔小于 2^31 ms。
 * @return 无；初始化前无操作，恢复失败后按 FRAME_GAP_MS 间隔再次尝试。
 * @note 不等待串口；当前无 DMA，HAL Abort 不等待传输完成。
 *       bsp_ultrasonic_process 已服务本接口，使用管理器时无需另设底层调度者。
 */
void bsp_rs485_process(uint32_t now);
/**
 * @brief 复制短帧并启动中断发送，正常完成后由 TC 回调释放总线。
 * @param data 非空输入，至少含 length 个可读字节；返回后调用方可复用此缓冲区。
 * @param length 发送长度，范围 1..BSP_RS485_TX_CAPACITY（当前 16 字节）。
 * @param now 与 HAL_GetTick 同源的本轮毫秒计数，用于发送期限。
 * @pre 已 init；仅主循环、由总线所有者调用；不可与超声波管理器混用发送。
 * @return OK 表示启动；BUSY 表示发送中、静默不足或 RXNE 未处理；
 *         NOT_READY 表示未就绪或 HAL 启动失败；ARGUMENT 表示输入参数非法。
 * @note 准备新发送时丢弃旧接收队列，HAL 后续失败也不会恢复这些字节。
 *       OK 不代表发送完成；应通过 tx_complete_count 的变化确认 TC 事件。
 */
bsp_rs485_status_t bsp_rs485_send(const uint8_t *data, size_t length, uint32_t now);
/**
 * @brief 非阻塞取出软件队列中的一个字节及到达时间。
 * @param byte 输出结构；空指针返回 false。
 * @pre 仅由同一主循环中的总线消费者调用；管理器使用期间不能另外消费队列。
 * @return true 表示写入一个字节；队列为空或参数非法返回 false，输出保持原值。
 * @note 短临界区内复制；received_ms 来自 RX 完成中断，不是应用消费时刻。
 */
bool bsp_rs485_receive(bsp_rs485_rx_byte_t *byte);
/**
 * @brief 复制驱动状态和累计计数，不主动推进恢复或清零统计。
 * @param stats 输出结构；空指针时无操作。
 * @pre 仅主循环调用；允许初始化前读取，此时状态为 OFF。
 * @return 无；短临界区内取得一致快照。
 * @note bus_idle 是软件观测状态；send 仍会检查 RXNE，快照不是下一次发送的许可承诺。
 */
void bsp_rs485_get_stats(bsp_rs485_stats_t *stats);
/**
 * @brief 中止当前收发并尝试恢复接收，用于总线所有者取消事务。
 * @pre 仅主循环调用；初始化前无操作，不允许其他模块中途取消管理器事务。
 * @return 无；恢复失败保留 RECOVERING，由 process 继续重试。
 * @note HAL Abort 成功后丢弃旧队列；若 Abort 失败，不能假定队列已经清空。
 *       不发送协议数据，不清累计统计；主动取消本身不增加 fault_count。
 */
void bsp_rs485_abort(void);
#ifdef __cplusplus
}
#endif
#endif /* BSP_RS485_H */
