/*********************************************************************************************************************
 * 文件名称：bsp_rs485_irq.h
 * 文件说明：USART3 HAL 回调到 RS485 BSP 的内部桥接接口。
 * 主要功能：接收字节入队、TC 完成释放 DE、错误通知；均先核对 USART3 实例及初始化状态。
 * 硬件资源：USART3、PD10；依赖 stm32f4xx_hal.h 和 bsp_rs485.c。
 * 初始化顺序：MX_USART3_UART_Init 后 bsp_rs485_init；由 usart.c 的 USER CODE 回调转发。
 * 使用方法：仅 Core 的 HAL_UART_RxCplt/TxCplt/ErrorCallback 调用；应用使用 bsp_rs485.h。
 * 注意事项：仅中断上下文，不阻塞、不解析协议；主循环与回调之间由 BSP 短临界区协调。
 * 修改方式：增加串口时保留实例分发，勿重复定义全局 HAL 回调或直接在回调中发起轮询事务。
 *********************************************************************************************************************/
#ifndef BSP_RS485_IRQ_H
#define BSP_RS485_IRQ_H
#include "stm32f4xx_hal.h"
/**
 * @brief 将本次接收字节连同 HAL tick 入队，再重挂单字节接收。
 * @param uart HAL_UART_RxCpltCallback 的句柄；空指针及非 USART3 实例被忽略。
 * @pre 仅 HAL RX 完成回调调用；BSP 已初始化且处于 RECEIVING。
 * @return 无；队列溢出或重挂失败时标记恢复，由主循环处理受损事务。
 */
void bsp_rs485_on_rx_complete(UART_HandleTypeDef *uart);
/**
 * @brief 在 TC 完成后释放 DE，记录完成时刻并重新开启接收。
 * @param uart HAL_UART_TxCpltCallback 的句柄；空指针及非 USART3 实例被忽略。
 * @pre 仅当前非 DMA 的 HAL IT TX 完成回调调用；已初始化且处于 SENDING。
 * @return 无；tx_complete_count 增加，last_tx_complete_ms 供响应超时计时。
 * @note 不得在 TXE 或 DMA 搬运完成时提前调用，须等最后停止位发完。
 */
void bsp_rs485_on_tx_complete(UART_HandleTypeDef *uart);
/**
 * @brief 保存 UART 错误位、释放发送方向并标记 RECOVERING。
 * @param uart HAL_UART_ErrorCallback 的句柄；空指针及非 USART3 实例被忽略。
 * @pre 仅 HAL 错误回调调用；BSP 已初始化。
 * @return 无；中断只记录故障，Abort 和重新接收交给主循环 process。
 */
void bsp_rs485_on_error(UART_HandleTypeDef *uart);
#endif /* BSP_RS485_IRQ_H */
