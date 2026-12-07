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
extern RCC_TypeDef test_rcc;
extern SCB_Type test_scb;
extern uint32_t SystemCoreClock;
#define GPIOE (&test_gpioe)
#define GPIO_PIN_3 ((uint16_t)0x0008)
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
#endif
