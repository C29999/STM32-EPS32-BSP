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
/** @brief FIFO0 消息回调入口；hcan 为 HAL 提供的句柄。无返回值。 */
void bsp_can_on_rx_pending(CAN_HandleTypeDef *hcan);
/** @brief 任一邮箱发送成功回调入口；只统计本板 CAN1。无返回值。 */
void bsp_can_on_tx_complete(CAN_HandleTypeDef *hcan);
/** @brief 任一邮箱取消完成回调入口。无返回值。 */
void bsp_can_on_tx_abort(CAN_HandleTypeDef *hcan);
/** @brief 读取、累计并清除 HAL 软件错误码；不清除硬件 BOFF。无返回值。 */
void bsp_can_on_error(CAN_HandleTypeDef *hcan);
#ifdef __cplusplus
}
#endif
#endif /* BSP_CAN_IRQ_H */
