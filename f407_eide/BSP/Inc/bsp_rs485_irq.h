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
/** 功能：接收完成入队并重启单字节接收；参数：HAL 句柄；返回：无。
 * 前提：HAL RX 完成回调中调用，不可在主循环手工模拟；其他实例和空指针被忽略。 */
void bsp_rs485_on_rx_complete(UART_HandleTypeDef *uart);
/** 功能：TC 后切回接收；参数：HAL 句柄；返回：无。
 * 前提：仅非 DMA 的 HAL IT TX 完成回调调用，HAL 已确认 TC；其他实例被忽略。 */
void bsp_rs485_on_tx_complete(UART_HandleTypeDef *uart);
/** 功能：记录 UART 错误、释放总线并标记恢复；参数：HAL 句柄；返回：无。
 * 前提：HAL 错误回调；恢复操作延后到主循环，不在中断中等待。 */
void bsp_rs485_on_error(UART_HandleTypeDef *uart);
#endif /* BSP_RS485_IRQ_H */
