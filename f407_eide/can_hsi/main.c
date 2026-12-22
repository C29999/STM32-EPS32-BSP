/* Standalone CAN test. Boot after a reset, with the default 16 MHz HSI.
 * No PWM timers, UART, ADC or actuator GPIOs are configured in this build. */
#include "can.h"
#include "app_can_comm.h"
#include "bsp_board.h"

volatile uint32_t g_board_clock_hz;
volatile bsp_can_status_t g_can_init_status = BSP_CAN_NOT_READY;
volatile uint32_t g_can_test_stage;
volatile uint32_t g_can_test_fault;
volatile uint32_t g_can_test_count;
volatile uint32_t g_can_test_rejected;
static volatile uint8_t led_ticks;

static void init_led3(void)
{
    __HAL_RCC_GPIOE_CLK_ENABLE();
    HAL_GPIO_WritePin(LED_HEARTBEAT_GPIO_Port, LED_HEARTBEAT_Pin, GPIO_PIN_RESET);
    GPIO_InitTypeDef config = {
        .Pin = LED_HEARTBEAT_Pin,
        .Mode = GPIO_MODE_OUTPUT_PP,
        .Pull = GPIO_NOPULL,
        .Speed = GPIO_SPEED_FREQ_LOW
    };
    HAL_GPIO_Init(LED_HEARTBEAT_GPIO_Port, &config);
}

static void send_counter(void)
{
    /* Independent sequence for 0x410. A missing submission leaves a gap. */
    const uint32_t count = g_can_test_count++;
    bsp_can_frame_t frame = {
        .id = 0x410U, .dlc = 8U,
        .data = {1U, (uint8_t)count, 0U, 0U, 0U, 0U, 0x55U, 0xAAU}
    };
    can_protocol_write_u32(&frame.data[2], count);
    /* LED3 marks the 0x410 attempt, including a rejected submission or no ACK. */
    HAL_GPIO_WritePin(LED_HEARTBEAT_GPIO_Port, LED_HEARTBEAT_Pin, GPIO_PIN_SET);
    led_ticks = 30U;
    if (bsp_can_send(&frame) != BSP_CAN_OK) ++g_can_test_rejected;
}

uint32_t bsp_board_millis(void) { return HAL_GetTick(); }
void SysTick_Handler(void)
{
    HAL_IncTick();
    if (led_ticks && --led_ticks == 0U) {
        HAL_GPIO_WritePin(LED_HEARTBEAT_GPIO_Port, LED_HEARTBEAT_Pin, GPIO_PIN_RESET);
    }
}
void CAN1_TX_IRQHandler(void) { HAL_CAN_IRQHandler(&hcan1); }
void CAN1_RX0_IRQHandler(void) { HAL_CAN_IRQHandler(&hcan1); }
void CAN1_SCE_IRQHandler(void) { HAL_CAN_IRQHandler(&hcan1); }

void Error_Handler(void)
{
    __disable_irq();
    g_can_test_fault = 0x100U | __get_IPSR();
    for (;;) __NOP();
}

void HardFault_Handler(void) { Error_Handler(); }
void NMI_Handler(void) { Error_Handler(); }

int main(void)
{
    if (HAL_Init() != HAL_OK) Error_Handler();
    g_can_test_stage = 1;
    RCC_ClkInitTypeDef clocks = {
        .ClockType = RCC_CLOCKTYPE_SYSCLK | RCC_CLOCKTYPE_HCLK |
                     RCC_CLOCKTYPE_PCLK1 | RCC_CLOCKTYPE_PCLK2,
        .SYSCLKSource = RCC_SYSCLKSOURCE_HSI,
        .AHBCLKDivider = RCC_SYSCLK_DIV1,
        .APB1CLKDivider = RCC_HCLK_DIV1,
        .APB2CLKDivider = RCC_HCLK_DIV1,
    };
    if (!__HAL_RCC_GET_FLAG(RCC_FLAG_HSIRDY) ||
        HAL_RCC_ClockConfig(&clocks, FLASH_LATENCY_0) != HAL_OK ||
        HAL_RCC_GetPCLK1Freq() != 16000000U) Error_Handler();
    g_board_clock_hz = HAL_RCC_GetHCLKFreq();
    g_can_test_stage = 2;
    init_led3();
    MX_CAN1_Init();
    /* The normal project enables unlimited retries. Disable before CAN starts. */
    hcan1.Init.AutoRetransmission = DISABLE;
    if (HAL_CAN_Init(&hcan1) != HAL_OK) Error_Handler();
    g_can_test_stage = 3;
    g_can_init_status = bsp_can_init();
    app_can_comm_init();
    g_can_test_stage = 4;
    uint32_t previous = HAL_GetTick();
    for (;;) {
        app_can_comm_process();
        uint32_t now = HAL_GetTick();
        if ((uint32_t)(now - previous) >= 100U) {
            previous = now;
            send_counter();
        }
    }
}
