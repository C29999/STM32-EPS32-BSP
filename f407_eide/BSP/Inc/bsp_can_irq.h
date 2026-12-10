/*********************************************************************************************************************
 * 文件名称：bsp_can_irq.h
 * 文件说明：CAN HAL 回调与 BSP 的桥接接口，仅供 Core/can.c 的 USER CODE 区域调用。
 * 功能说明：转发 FIFO0 接收、邮箱完成/取消和错误通知；不解析应用协议，不发送回显。
 * 依赖关系：依赖 STM32F4 HAL、bsp_can.c 和 CubeMX 生成的 hcan1；其他 CAN 句柄会被忽略。
 * 使用方法：HAL_CAN_IRQHandler 调用 Core 中对应 HAL 回调，再由回调调用下列函数。
 * 初始化：先 MX_CAN1_Init，再 bsp_can_init；TX/RX0/SCE 中断使用相同抢占优先级6，防止互相嵌套。
 * 注意事项：仅由 HAL 回调调用，禁止主循环伪造事件；不阻塞、无动态内存、单次最多搬运3帧。
 * 修改说明：应用层只包含 bsp_can.h；CubeMX 重生成后检查回调与 NVIC，禁止在此加入业务逻辑。
 *********************************************************************************************************************/
#ifndef BSP_CAN_IRQ_H
#define BSP_CAN_IRQ_H
#include "stm32f4xx_hal.h"
#ifdef __cplusplus
extern "C" {
#endif
/**
 * @brief 将 FIFO0 中的有效帧搬入软件队列，单次最多处理三个硬件 FIFO 条目。
 * @param hcan HAL 回调提供的句柄；仅接受 &hcan1，空指针或其他句柄被忽略。
 * @pre 仅由 HAL_CAN_RxFifo0MsgPendingCallback 转发；BSP 成功启动后才处理。
 * @return 无；队列满时丢弃新帧并增加 rx_dropped，不覆盖队列中已有帧。
 */
void bsp_can_on_rx_pending(CAN_HandleTypeDef *hcan);
/**
 * @brief 统计任一发送邮箱的 TXOK 完成事件。
 * @param hcan HAL 回调提供的 &hcan1；其他句柄或未启动状态被忽略。
 * @pre 仅由三个 HAL_CAN_TxMailbox*CompleteCallback 转发，不能手工模拟完成事件。
 * @return 无；增加 tx_completed，邮箱跟踪由主循环 process 按硬件状态清理。
 */
void bsp_can_on_tx_complete(CAN_HandleTypeDef *hcan);
/**
 * @brief 统计任一发送邮箱实际完成的取消事件。
 * @param hcan HAL 回调提供的 &hcan1；其他句柄或未启动状态被忽略。
 * @pre 仅由三个 HAL_CAN_TxMailbox*AbortCallback 转发。
 * @return 无；增加 tx_aborted，不表示发生了新的取消请求。
 */
void bsp_can_on_tx_abort(CAN_HandleTypeDef *hcan);
/**
 * @brief 累计 FIFO 溢出、邮箱错误和 HAL 软件错误位，再清除已消费的软件错误码。
 * @param hcan HAL 回调提供的 &hcan1；其他句柄或未启动状态被忽略。
 * @pre 仅由 HAL_CAN_ErrorCallback 转发，不在此处理业务重发。
 * @return 无；不清除硬件 BOFF，不重新初始化 CAN。
 */
void bsp_can_on_error(CAN_HandleTypeDef *hcan);
#ifdef __cplusplus
}
#endif
#endif /* BSP_CAN_IRQ_H */
