/* 主机测试替身：只模拟 BSP 使用的 HAL/CMSIS 边界，不模拟硬件时序。 */
#ifndef TEST_STM32F4XX_HAL_H
#define TEST_STM32F4XX_HAL_H
#include <stdint.h>

typedef struct { uint32_t unused; } GPIO_TypeDef;
typedef enum { GPIO_PIN_RESET = 0, GPIO_PIN_SET } GPIO_PinState;
typedef enum { HAL_OK = 0, HAL_ERROR, HAL_BUSY, HAL_TIMEOUT } HAL_StatusTypeDef;
typedef struct { uint32_t unused; } ADC_HandleTypeDef;
typedef struct { uint32_t CSR; } RCC_TypeDef;
typedef struct { uint32_t CFSR, HFSR, DFSR, AFSR, MMFAR, BFAR; } SCB_Type;
extern GPIO_TypeDef test_gpioe;
extern GPIO_TypeDef test_gpiod;
extern RCC_TypeDef test_rcc;
extern SCB_Type test_scb;
extern uint32_t SystemCoreClock;
#define GPIOE (&test_gpioe)
#define GPIOD (&test_gpiod)
#define GPIO_PIN_3 ((uint16_t)0x0008)
#define GPIO_PIN_8 ((uint16_t)0x0100)
#define GPIO_PIN_9 ((uint16_t)0x0200)
#define GPIO_PIN_10 ((uint16_t)0x0400)
#define RCC (&test_rcc)
#define SCB (&test_scb)

/* 以下接口由测试程序实现，记录调用参数供断言检查。 */
void HAL_GPIO_WritePin(GPIO_TypeDef *port, uint16_t pin, GPIO_PinState state);
void HAL_GPIO_TogglePin(GPIO_TypeDef *port, uint16_t pin);
void SystemCoreClockUpdate(void);
uint32_t HAL_GetTick(void);
HAL_StatusTypeDef HAL_ADC_Start(ADC_HandleTypeDef *adc);
HAL_StatusTypeDef HAL_ADC_PollForConversion(ADC_HandleTypeDef *adc, uint32_t timeout_ms);
uint32_t HAL_ADC_GetValue(ADC_HandleTypeDef *adc);
HAL_StatusTypeDef HAL_ADC_Stop(ADC_HandleTypeDef *adc);
void test_clear_reset_flags(void);
void test_disable_irq(void);
uint32_t test_get_ipsr(void);
void test_dsb(void);
void test_fault_nop(void);
#define __HAL_RCC_CLEAR_RESET_FLAGS() test_clear_reset_flags()
#define __disable_irq() test_disable_irq()
#define __get_IPSR() test_get_ipsr()
#define __DSB() test_dsb()
#define __NOP() test_fault_nop()

/* CAN 测试只模拟HAL接口契约，位值与本工程固定HAL头文件一致。 */
typedef struct { uint32_t ESR; } CAN_TypeDef;
typedef struct { CAN_TypeDef *Instance; uint32_t ErrorCode; } CAN_HandleTypeDef;
typedef struct {
    uint32_t StdId, ExtId, IDE, RTR, DLC, TransmitGlobalTime;
} CAN_TxHeaderTypeDef;
typedef struct {
    uint32_t StdId, ExtId, IDE, RTR, DLC, Timestamp, FilterMatchIndex;
} CAN_RxHeaderTypeDef;
typedef struct {
    uint32_t FilterIdHigh, FilterIdLow, FilterMaskIdHigh, FilterMaskIdLow;
    uint32_t FilterFIFOAssignment, FilterBank, FilterMode, FilterScale;
    uint32_t FilterActivation, SlaveStartFilterBank;
} CAN_FilterTypeDef;
#define ENABLE 1U
#define DISABLE 0U
#define CAN_ID_STD 0U
#define CAN_ID_EXT 4U
#define CAN_RTR_DATA 0U
#define CAN_RTR_REMOTE 2U
#define CAN_RX_FIFO0 0U
#define CAN_FILTER_FIFO0 0U
#define CAN_FILTERMODE_IDMASK 0U
#define CAN_FILTERSCALE_32BIT 1U
#define CAN_FLAG_BOF 0x302U
#define CAN_ESR_BOFF 4U
#define CAN_IT_TX_MAILBOX_EMPTY 1U
#define CAN_IT_RX_FIFO0_MSG_PENDING 2U
#define CAN_IT_RX_FIFO0_OVERRUN 8U
#define CAN_IT_ERROR_WARNING 0x100U
#define CAN_IT_ERROR_PASSIVE 0x200U
#define CAN_IT_BUSOFF 0x400U
#define CAN_IT_LAST_ERROR_CODE 0x800U
#define CAN_IT_ERROR 0x8000U
#define HAL_UART_ERROR_NONE 0U
#define HAL_CAN_ERROR_NONE 0U
#define HAL_CAN_ERROR_BOF 4U
#define HAL_CAN_ERROR_ACK 0x20U
#define HAL_CAN_ERROR_RX_FOV0 0x200U
#define HAL_CAN_ERROR_TX_ALST0 0x800U
#define HAL_CAN_ERROR_TX_TERR0 0x1000U
#define HAL_CAN_ERROR_TX_ALST1 0x2000U
#define HAL_CAN_ERROR_TX_TERR1 0x4000U
#define HAL_CAN_ERROR_TX_ALST2 0x8000U
#define HAL_CAN_ERROR_TX_TERR2 0x10000U
#define __HAL_CAN_GET_FLAG(handle, flag) (((handle)->Instance->ESR & CAN_ESR_BOFF) != 0U)
uint32_t test_get_primask(void);
void test_set_primask(uint32_t value);
#define __get_PRIMASK() test_get_primask()
#define __set_PRIMASK(value) test_set_primask(value)
HAL_StatusTypeDef HAL_CAN_ConfigFilter(CAN_HandleTypeDef *hcan, const CAN_FilterTypeDef *filter);
HAL_StatusTypeDef HAL_CAN_Init(CAN_HandleTypeDef *hcan);
HAL_StatusTypeDef HAL_CAN_Start(CAN_HandleTypeDef *hcan);
HAL_StatusTypeDef HAL_CAN_Stop(CAN_HandleTypeDef *hcan);
HAL_StatusTypeDef HAL_CAN_ActivateNotification(CAN_HandleTypeDef *hcan, uint32_t notifications);
HAL_StatusTypeDef HAL_CAN_AddTxMessage(CAN_HandleTypeDef *hcan, const CAN_TxHeaderTypeDef *header,
                                     const uint8_t data[], uint32_t *mailbox);
uint32_t HAL_CAN_GetTxMailboxesFreeLevel(const CAN_HandleTypeDef *hcan);
uint32_t HAL_CAN_IsTxMessagePending(const CAN_HandleTypeDef *hcan, uint32_t mailboxes);
HAL_StatusTypeDef HAL_CAN_AbortTxRequest(CAN_HandleTypeDef *hcan, uint32_t mailboxes);
uint32_t HAL_CAN_GetRxFifoFillLevel(const CAN_HandleTypeDef *hcan, uint32_t fifo);
HAL_StatusTypeDef HAL_CAN_GetRxMessage(CAN_HandleTypeDef *hcan, uint32_t fifo,
                                     CAN_RxHeaderTypeDef *header, uint8_t data[]);
uint32_t HAL_CAN_GetError(const CAN_HandleTypeDef *hcan);
HAL_StatusTypeDef HAL_CAN_ResetError(CAN_HandleTypeDef *hcan);

/* UART 测试模拟 IT 启动和 TC/RX/错误事件，不模拟真实串口位时序。 */
typedef struct { uint32_t SR; } USART_TypeDef;
typedef struct { USART_TypeDef *Instance; uint32_t ErrorCode; } UART_HandleTypeDef;
extern USART_TypeDef test_usart3;
#define USART3 (&test_usart3)
#define RESET 0U
#define UART_FLAG_RXNE 0x20U
#define __HAL_UART_GET_FLAG(uart, flag) (((uart)->Instance->SR & (flag)) != 0U)
void test_uart_clear_ore(UART_HandleTypeDef *uart);
#define __HAL_UART_CLEAR_OREFLAG(uart) test_uart_clear_ore(uart)
HAL_StatusTypeDef HAL_UART_Abort(UART_HandleTypeDef *uart);
HAL_StatusTypeDef HAL_UART_AbortReceive(UART_HandleTypeDef *uart);
HAL_StatusTypeDef HAL_UART_Receive_IT(UART_HandleTypeDef *uart, uint8_t *data, uint16_t length);
HAL_StatusTypeDef HAL_UART_Transmit_IT(UART_HandleTypeDef *uart, const uint8_t *data, uint16_t length);

/* PWM 替身：位值依据固定 F4 HAL/CMSIS；CCR 预装载与活动值由测试单独模拟。 */
typedef struct {
    uint32_t CR1, SMCR, PSC, ARR, RCR, CCMR1, CCMR2, CCER, CNT;
    uint32_t CCR[4], active[4];
} TIM_TypeDef;
typedef struct { TIM_TypeDef *Instance; } TIM_HandleTypeDef;
typedef struct { uint32_t APB1CLKDivider, APB2CLKDivider; } RCC_ClkInitTypeDef;
extern TIM_TypeDef test_tim1, test_tim3, test_tim9;
#define TIM1 (&test_tim1)
#define TIM3 (&test_tim3)
#define TIM9 (&test_tim9)
#define TIM_CHANNEL_1 0U
#define TIM_CHANNEL_2 4U
#define TIM_CHANNEL_3 8U
#define TIM_CHANNEL_4 12U
#define RCC_HCLK_DIV1 0U
#define TIM_CR1_OPM 8U
#define TIM_CR1_DIR 16U
#define TIM_CR1_CMS 96U
#define TIM_SMCR_SMS 7U
#define TIM_SMCR_ECE 0x4000U
#define TIM_CCMR1_CC1S 3U
#define TIM_CCMR1_OC1PE 8U
#define TIM_CCMR1_OC1M 0x70U
#define TIM_OCMODE_PWM1 0x60U
#define TIM_CCER_CC1P 2U
#define TIM_CCER_CC1NE 4U
#define TIM_CCER_CC1NP 8U
void HAL_RCC_GetClockConfig(RCC_ClkInitTypeDef *clocks, uint32_t *latency);
uint32_t HAL_RCC_GetPCLK1Freq(void);
uint32_t HAL_RCC_GetPCLK2Freq(void);
HAL_StatusTypeDef HAL_TIM_PWM_Start(TIM_HandleTypeDef *timer, uint32_t channel);
void test_tim_set_compare(TIM_HandleTypeDef *timer, uint32_t channel, uint32_t value);
void test_tim_preload(TIM_HandleTypeDef *timer, uint32_t channel, int enabled);
#define __HAL_TIM_SET_COMPARE(t,c,v) test_tim_set_compare(t,c,v)
#define __HAL_TIM_DISABLE_OCxPRELOAD(t,c) test_tim_preload(t,c,0)
#define __HAL_TIM_ENABLE_OCxPRELOAD(t,c) test_tim_preload(t,c,1)

#endif
